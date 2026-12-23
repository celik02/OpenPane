/* ---------------------------------------------------------------------------
 * sensor_task.cpp — BME280 over I2C1, or the internal temperature sensor.
 *
 * BME280 in "forced mode": each reading we write ctrl_meas with mode=01,
 * the chip measures once (≈ 10 ms with ×1 oversampling) and goes back to
 * sleep. That keeps self-heating negligible (sensor_to_json reports it).
 * ------------------------------------------------------------------------- */

#include "sensor/sensor.hpp"
#include "sensor/bme280_comp.hpp"
#include "drivers/i2c1.hpp"
#include "logger.hpp"
#include "rtos.hpp"
#include "sync.hpp"
#include "stm32f4xx.h"

/* BME280 registers */
static constexpr uint8_t REG_CALIB1    = 0x88;   /* 26 bytes            */
static constexpr uint8_t REG_ID        = 0xD0;   /* reads 0x60          */
static constexpr uint8_t REG_RESET     = 0xE0;   /* write 0xB6          */
static constexpr uint8_t REG_CALIB2    = 0xE1;   /* 7 bytes             */
static constexpr uint8_t REG_CTRL_HUM  = 0xF2;
static constexpr uint8_t REG_STATUS    = 0xF3;
static constexpr uint8_t REG_CTRL_MEAS = 0xF4;
static constexpr uint8_t REG_DATA      = 0xF7;   /* 8 bytes: P, T, H    */

/* Internal sensor calibration in system memory (DS10693 §6.3.22). */
static const volatile uint16_t *const TS_CAL1 = reinterpret_cast<const volatile uint16_t *>(0x1FFF7A2C);
static const volatile uint16_t *const TS_CAL2 = reinterpret_cast<const volatile uint16_t *>(0x1FFF7A2E);

static Mutex       data_mutex;
static SensorData  latest{};
static Bme280Calib calib;
static uint8_t     bme_addr = 0;

SensorData sensor_latest(void)
{
    LockGuard g(data_mutex);
    return latest;
}

static bool bme280_probe(void)
{
    static const uint8_t addrs[] = {0x76, 0x77};   /* SDO tied low / high */
    for (uint8_t addr : addrs) {
        uint8_t id = 0;
        if (i2c1_read_reg(addr, REG_ID, &id, 1) && id == 0x60) {
            bme_addr = addr;
            uint8_t rst = 0xB6;
            i2c1_write_reg(addr, REG_RESET, &rst, 1);
            task_delay(5);                                 /* NVM copy after reset */
            uint8_t b1[26], b2[7];
            if (!i2c1_read_reg(addr, REG_CALIB1, b1, sizeof b1) ||
                !i2c1_read_reg(addr, REG_CALIB2, b2, sizeof b2))
                return false;
            bme280_parse_calib(b1, b2, &calib);
            uint8_t hum = 0x01;                            /* humidity ×1 oversampling */
            i2c1_write_reg(addr, REG_CTRL_HUM, &hum, 1);   /* takes effect on next ctrl_meas */
            return true;
        }
    }
    return false;
}

static bool bme280_read(SensorData *d)
{
    /* osrs_t=001 (×1), osrs_p=001 (×1), mode=01 (forced) → 0b001_001_01 */
    uint8_t meas = 0x25;
    if (!i2c1_write_reg(bme_addr, REG_CTRL_MEAS, &meas, 1))
        return false;
    task_delay(12);                        /* max conversion time at ×1 ≈ 9.3 ms */
    uint8_t st = 0;
    for (int i = 0; i < 5 && i2c1_read_reg(bme_addr, REG_STATUS, &st, 1) && (st & 0x08); ++i)
        task_delay(2);                     /* bit 3 = measuring */

    uint8_t r[8];
    if (!i2c1_read_reg(bme_addr, REG_DATA, r, sizeof r))
        return false;
    int32_t adc_P = (r[0] << 12) | (r[1] << 4) | (r[2] >> 4);   /* 20-bit */
    int32_t adc_T = (r[3] << 12) | (r[4] << 4) | (r[5] >> 4);   /* 20-bit */
    int32_t adc_H = (r[6] << 8) | r[7];                         /* 16-bit */

    int32_t t_fine;
    d->source        = SensorSource::BME280;
    d->temp_c100     = bme280_temp_c100(calib, adc_T, &t_fine);
    d->press_pa_x256 = bme280_press_q24_8(calib, adc_P, t_fine);
    d->hum_x1024     = bme280_hum_q22_10(calib, adc_H, t_fine);
    return true;
}

static void adc_temp_init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_ADC1EN;
    ADC->CCR |= ADC_CCR_TSVREFE;               /* power the temperature sensor   */
    ADC->CCR  = (ADC->CCR & ~ADC_CCR_ADCPRE) | ADC_CCR_ADCPRE_0;   /* PCLK2/4 = 21 MHz */
    ADC1->SMPR1 |= (7U << ADC_SMPR1_SMP18_Pos); /* 480 cycles: sensor needs ≥ 10 µs */
    ADC1->SQR3   = 18;                          /* channel 18 = temperature sensor */
    ADC1->CR2    = ADC_CR2_ADON;
}

static bool adc_temp_read(SensorData *d)
{
    ADC1->CR2 |= ADC_CR2_SWSTART;
    uint32_t start = kernel_ticks();
    while (!(ADC1->SR & ADC_SR_EOC))
        if (kernel_ticks() - start > 5)
            return false;
    uint16_t raw = static_cast<uint16_t>(ADC1->DR);
    d->source        = SensorSource::INTERNAL;
    d->temp_c100     = internal_temp_c100(raw, *TS_CAL1, *TS_CAL2);
    d->hum_x1024     = 0;
    d->press_pa_x256 = 0;
    return true;
}

void sensor_task(void *)
{
    i2c1_init();
    bool have_bme = bme280_probe();
    if (have_bme) {
        log_printf("[sensor] BME280 at 0x%02X\r\n", bme_addr);
    } else {
        log_printf("[sensor] no BME280 found, using internal temperature sensor\r\n");
        adc_temp_init();
    }

    while (true) {
        SensorData d{};
        bool ok = have_bme ? bme280_read(&d) : adc_temp_read(&d);
        if (ok) {
            d.tick = kernel_ticks();
            LockGuard g(data_mutex);
            latest = d;
        } else {
            log_printf("[sensor] read failed\r\n");
        }
        task_delay(SENSOR_PERIOD_MS);
    }
}
