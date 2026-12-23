/* ---------------------------------------------------------------------------
 * epd7in5b.cpp — Waveshare 7.5" (B) V2 driver on SPI2.
 *
 * Every transaction is: CS low → DC selects command/data → bytes → CS high.
 * Commands used (UC8179 naming):
 *
 *   0x01 PWR   power setting           0x00 PSR   panel setting
 *   0x04 PON   power on                0x61 TRES  resolution
 *   0x06 BTST  booster soft start      0x50 CDI   VCOM & data interval
 *   0x10 DTM1  BW plane data           0x60 TCON  timing (non-overlap)
 *   0x13 DTM2  red plane data          0x15 DSPI  dual-SPI off
 *   0x12 DRF   display refresh         0x71 FLG   get status (used by busy poll)
 *   0x02 POF   power off               0x07 DSLP  deep sleep (check code 0xA5)
 * ------------------------------------------------------------------------- */

#include "drivers/epd7in5b.hpp"
#include "drivers/gpio.hpp"
#include "drivers/spi2.hpp"
#include "rtos.hpp"

namespace {

GPIO_TypeDef *const PORT = GPIOB;
constexpr uint8_t PIN_CS   = 12;
constexpr uint8_t PIN_DC   = 1;
constexpr uint8_t PIN_RST  = 2;
constexpr uint8_t PIN_BUSY = 14;
constexpr uint8_t PIN_PWR  = 10;

constexpr uint32_t BUSY_TIMEOUT_MS = 40000;   /* full refresh is ~26 s */

void cs(bool level) { gpio_write(PORT, PIN_CS, level); }
void dc(bool level) { gpio_write(PORT, PIN_DC, level); }

void command(uint8_t c)
{
    dc(false);
    cs(false);
    spi2_write_byte(c);
    cs(true);
}

void data(uint8_t d)
{
    dc(true);
    cs(false);
    spi2_write_byte(d);
    cs(true);
}

void command_with_data(uint8_t c, const uint8_t *d, uint8_t n)
{
    command(c);
    for (uint8_t i = 0; i < n; ++i)
        data(d[i]);
}

/* BUSY is LOW while the controller works. Waveshare's V2 code re-issues
 * 0x71 (get status) while polling; some panels only update BUSY after it.
 * We poll every 20 ms with task_delay, so other tasks keep running during
 * the long refresh — this is the "CPU free during refresh" requirement. */
bool wait_busy(void)
{
    uint32_t start = kernel_ticks();
    while (true) {
        command(0x71);
        if (gpio_read(PORT, PIN_BUSY))
            return true;
        if (kernel_ticks() - start > BUSY_TIMEOUT_MS)
            return false;
        task_delay(20);
    }
}

void hardware_reset(void)
{
    gpio_set(PORT, PIN_RST);
    task_delay(20);
    gpio_clear(PORT, PIN_RST);   /* ≥ 2 ms low */
    task_delay(4);
    gpio_set(PORT, PIN_RST);
    task_delay(20);
}

} // namespace

bool epd_init(void)
{
    gpio_output(PORT, PIN_CS);
    gpio_output(PORT, PIN_DC);
    gpio_output(PORT, PIN_RST);
    gpio_output(PORT, PIN_PWR);
    gpio_input(PORT, PIN_BUSY, Pull::NONE);
    cs(true);

    gpio_set(PORT, PIN_PWR);
    task_delay(10);
    hardware_reset();

    static const uint8_t pwr[]  = {0x07, 0x07, 0x3F, 0x3F};   /* VGH/VGL ±20 V, VDH/VDL ±15 V */
    static const uint8_t btst[] = {0x17, 0x17, 0x28, 0x17};   /* booster soft start          */
    command_with_data(0x01, pwr, sizeof pwr);
    command_with_data(0x06, btst, sizeof btst);

    command(0x04);                                            /* power on */
    task_delay(100);
    if (!wait_busy())
        return false;

    static const uint8_t psr[]  = {0x0F};                     /* KWR mode, LUT from OTP, scan up/right */
    static const uint8_t tres[] = {0x03, 0x20, 0x01, 0xE0};   /* 0x0320 = 800, 0x01E0 = 480 */
    static const uint8_t dspi[] = {0x00};
    static const uint8_t cdi[]  = {0x11, 0x07};               /* border + data polarity      */
    static const uint8_t tcon[] = {0x22};
    command_with_data(0x00, psr,  sizeof psr);
    command_with_data(0x61, tres, sizeof tres);
    command_with_data(0x15, dspi, sizeof dspi);
    command_with_data(0x50, cdi,  sizeof cdi);
    command_with_data(0x60, tcon, sizeof tcon);
    return true;
}

void epd_begin_plane(Plane p)
{
    command(p == Plane::BW ? 0x10 : 0x13);
    dc(true);
    cs(false);   /* stays low for all bands of this plane */
}

void epd_send_data_dma(const uint8_t *buf, uint16_t len) { spi2_write_dma(buf, len); }
void epd_wait_data(void)                                 { spi2_dma_wait(); }
void epd_end_plane(void)                                 { cs(true); }

bool epd_refresh(void)
{
    command(0x12);
    task_delay(100);
    return wait_busy();
}

void epd_sleep(void)
{
    command(0x02);          /* power off the charge pumps */
    wait_busy();
    static const uint8_t check[] = {0xA5};
    command_with_data(0x07, check, sizeof check);
}
