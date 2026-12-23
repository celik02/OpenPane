/* ---------------------------------------------------------------------------
 * bme280_comp.cpp — Bosch reference compensation, transcribed with comments.
 * Variable names follow the datasheet so you can compare line by line.
 *
 * One deliberate difference: the datasheet writes `x << n` where x can be
 * negative. Left-shifting a negative signed integer is undefined behaviour
 * in C++ before C++20 (UBSan in `make test` flags it), so those shifts are
 * written as multiplications by 2^n — same result, defined behaviour.
 * Right shifts of negative values are implementation-defined; GCC and
 * Clang do arithmetic shifts, which is what Bosch assumes.
 * ------------------------------------------------------------------------- */

#include "sensor/bme280_comp.hpp"
#include <stdint.h>

static uint16_t u16le(const uint8_t *p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
static int16_t  s16le(const uint8_t *p) { return static_cast<int16_t>(u16le(p)); }

void bme280_parse_calib(const uint8_t b1[26], const uint8_t b2[7], Bme280Calib *c)
{
    c->dig_T1 = u16le(b1 + 0);
    c->dig_T2 = s16le(b1 + 2);
    c->dig_T3 = s16le(b1 + 4);
    c->dig_P1 = u16le(b1 + 6);
    c->dig_P2 = s16le(b1 + 8);
    c->dig_P3 = s16le(b1 + 10);
    c->dig_P4 = s16le(b1 + 12);
    c->dig_P5 = s16le(b1 + 14);
    c->dig_P6 = s16le(b1 + 16);
    c->dig_P7 = s16le(b1 + 18);
    c->dig_P8 = s16le(b1 + 20);
    c->dig_P9 = s16le(b1 + 22);
    /* b1[24] (0xA0) is unused; b1[25] = 0xA1 */
    c->dig_H1 = b1[25];

    c->dig_H2 = s16le(b2 + 0);                                  /* 0xE1/0xE2 */
    c->dig_H3 = b2[2];                                          /* 0xE3      */
    /* 0xE4 = H4[11:4], 0xE5[3:0] = H4[3:0]
     * 0xE5[7:4] = H5[3:0], 0xE6 = H5[11:4]   — 12-bit signed values */
    c->dig_H4 = static_cast<int16_t>((static_cast<int8_t>(b2[3]) * 16) | (b2[4] & 0x0F));
    c->dig_H5 = static_cast<int16_t>((static_cast<int8_t>(b2[5]) * 16) | (b2[4] >> 4));
    c->dig_H6 = static_cast<int8_t>(b2[6]);                     /* 0xE7      */
}

int32_t bme280_temp_c100(const Bme280Calib &c, int32_t adc_T, int32_t *t_fine)
{
    int32_t var1 = ((((adc_T >> 3) - (static_cast<int32_t>(c.dig_T1) * 2))) *
                    static_cast<int32_t>(c.dig_T2)) >> 11;
    int32_t var2 = (((((adc_T >> 4) - static_cast<int32_t>(c.dig_T1)) *
                      ((adc_T >> 4) - static_cast<int32_t>(c.dig_T1))) >> 12) *
                    static_cast<int32_t>(c.dig_T3)) >> 14;
    *t_fine = var1 + var2;
    return (*t_fine * 5 + 128) >> 8;
}

uint32_t bme280_press_q24_8(const Bme280Calib &c, int32_t adc_P, int32_t t_fine)
{
    int64_t var1 = static_cast<int64_t>(t_fine) - 128000;
    int64_t var2 = var1 * var1 * static_cast<int64_t>(c.dig_P6);
    var2 = var2 + var1 * static_cast<int64_t>(c.dig_P5) * (INT64_C(1) << 17);
    var2 = var2 + static_cast<int64_t>(c.dig_P4) * (INT64_C(1) << 35);
    var1 = ((var1 * var1 * static_cast<int64_t>(c.dig_P3)) >> 8) +
           var1 * static_cast<int64_t>(c.dig_P2) * (INT64_C(1) << 12);
    var1 = (((static_cast<int64_t>(1) << 47) + var1)) * static_cast<int64_t>(c.dig_P1) >> 33;
    if (var1 == 0)
        return 0;   /* avoid division by zero (uncalibrated / no sensor) */
    int64_t p = 1048576 - adc_P;
    p = ((p * (INT64_C(1) << 31) - var2) * 3125) / var1;
    var1 = (static_cast<int64_t>(c.dig_P9) * (p >> 13) * (p >> 13)) >> 25;
    var2 = (static_cast<int64_t>(c.dig_P8) * p) >> 19;
    p = ((p + var1 + var2) >> 8) + static_cast<int64_t>(c.dig_P7) * 16;
    return static_cast<uint32_t>(p);
}

uint32_t bme280_hum_q22_10(const Bme280Calib &c, int32_t adc_H, int32_t t_fine)
{
    int32_t v = t_fine - 76800;
    v = (((((adc_H * 16384) - (static_cast<int32_t>(c.dig_H4) * 1048576) -
            (static_cast<int32_t>(c.dig_H5) * v)) + 16384) >> 15) *
         (((((((v * static_cast<int32_t>(c.dig_H6)) >> 10) *
              (((v * static_cast<int32_t>(c.dig_H3)) >> 11) + 32768)) >> 10) + 2097152) *
               static_cast<int32_t>(c.dig_H2) + 8192) >> 14));
    v = v - (((((v >> 15) * (v >> 15)) >> 7) * static_cast<int32_t>(c.dig_H1)) >> 4);
    v = v < 0 ? 0 : v;                    /* clamp to 0 … 100 %RH */
    v = v > 419430400 ? 419430400 : v;
    return static_cast<uint32_t>(v >> 12);
}

int32_t internal_temp_c100(uint16_t raw, uint16_t cal1, uint16_t cal2)
{
    if (cal2 <= cal1)
        return 0;
    return 3000 + (static_cast<int32_t>(raw) - cal1) * (11000 - 3000) / (cal2 - cal1);
}
