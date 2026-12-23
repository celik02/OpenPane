#ifndef SENSOR_BME280_COMP_HPP
#define SENSOR_BME280_COMP_HPP

/* ---------------------------------------------------------------------------
 * bme280_comp.hpp — turn raw BME280 ADC readings into physical units.
 *
 * The sensor does NOT output °C or Pa. It outputs raw 20-bit (T, P) and
 * 16-bit (H) ADC values; each chip is individually calibrated at the factory
 * and stores 18 trimming coefficients (dig_T1 … dig_H6) in its NVM. These
 * integer formulas from the Bosch datasheet (BST-BME280-DS002, §4.2.3 and
 * §8.2) combine the two. They are pure arithmetic → unit-tested on the PC
 * against the worked example from the datasheet.
 *
 * Order matters: temperature must be computed first because it produces
 * t_fine, a high-resolution temperature that the pressure and humidity
 * formulas use to correct for temperature drift.
 * ------------------------------------------------------------------------- */

#include <stdint.h>

struct Bme280Calib {
    uint16_t dig_T1; int16_t dig_T2, dig_T3;
    uint16_t dig_P1; int16_t dig_P2, dig_P3, dig_P4, dig_P5, dig_P6, dig_P7, dig_P8, dig_P9;
    uint8_t  dig_H1; int16_t dig_H2; uint8_t dig_H3; int16_t dig_H4, dig_H5; int8_t dig_H6;
};

/* Decode the two calibration blocks read from the chip:
 *   reg 0x88..0xA1 (26 bytes) and reg 0xE1..0xE7 (7 bytes).
 * H4/H5 are 12-bit values packed across nibbles — the classic place to
 * get it wrong. */
void bme280_parse_calib(const uint8_t b1[26], const uint8_t b2[7], Bme280Calib *c);

/* Temperature in 0.01 °C (2508 = 25.08 °C). Sets *t_fine. */
int32_t  bme280_temp_c100(const Bme280Calib &c, int32_t adc_T, int32_t *t_fine);

/* Pressure in Pa as Q24.8 (divide by 256): uses 64-bit math. 0 on error. */
uint32_t bme280_press_q24_8(const Bme280Calib &c, int32_t adc_P, int32_t t_fine);

/* Relative humidity in %RH as Q22.10 (divide by 1024). */
uint32_t bme280_hum_q22_10(const Bme280Calib &c, int32_t adc_H, int32_t t_fine);

/* ---- Internal temperature sensor (fallback when no BME280 is fitted) ----
 * STM32F446 factory calibration (RM0390 / DS10693 Table 74):
 *   TS_CAL1 = ADC reading at 30 °C,  TS_CAL2 = at 110 °C, both at VDDA = 3.3 V.
 * T = 30 + (raw − CAL1) × (110 − 30) / (CAL2 − CAL1), returned in 0.01 °C.
 * Accuracy is only ±1–2 °C and it measures the *die*, which is warmer than
 * the room — fine as a demo data source, not as a thermometer. */
int32_t internal_temp_c100(uint16_t raw, uint16_t ts_cal1, uint16_t ts_cal2);

#endif /* SENSOR_BME280_COMP_HPP */
