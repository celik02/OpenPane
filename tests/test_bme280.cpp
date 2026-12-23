/* Phase 5 / Layer 1 — BME280 compensation against Bosch's worked example
 * (BMP280/BME280 datasheets: same T and P formulas). */
#include "doctest.h"
#include "sensor/bme280_comp.hpp"

static Bme280Calib datasheet_calib()
{
    Bme280Calib c{};
    c.dig_T1 = 27504; c.dig_T2 = 26435; c.dig_T3 = -1000;
    c.dig_P1 = 36477; c.dig_P2 = -10685; c.dig_P3 = 3024; c.dig_P4 = 2855;
    c.dig_P5 = 140;   c.dig_P6 = -7;     c.dig_P7 = 15500; c.dig_P8 = -14600; c.dig_P9 = 6000;
    return c;
}

TEST_CASE("temperature: adc 519888 → 25.08 °C, t_fine 128422")
{
    int32_t t_fine = 0;
    CHECK(bme280_temp_c100(datasheet_calib(), 519888, &t_fine) == 2508);
    CHECK(t_fine == 128422);
}

TEST_CASE("pressure: adc 415148 → 100653 Pa")
{
    int32_t t_fine;
    Bme280Calib c = datasheet_calib();
    bme280_temp_c100(c, 519888, &t_fine);
    uint32_t q = bme280_press_q24_8(c, 415148, t_fine);
    double pa = q / 256.0;
    CHECK(pa == doctest::Approx(100653.27).epsilon(0.00002));
}

TEST_CASE("pressure guards against an all-zero calibration")
{
    Bme280Calib zero{};
    CHECK(bme280_press_q24_8(zero, 415148, 128422) == 0);
}

TEST_CASE("calibration bytes decode, including the nibble-packed H4/H5")
{
    uint8_t b1[26] = {0x70, 0x6B, 0x43, 0x67, 0x18, 0xFC};   /* T1=27504 T2=26435 T3=-1000 */
    b1[25] = 75;                                             /* H1 */
    /* H2=362 (0x016A), H3=0, H4=0x137=311, H5=0x032=50, H6=30
     *   0xE4 = 0x13, 0xE5 = (H5 low nibble 2)<<4 | (H4 low nibble 7) = 0x27, 0xE6 = 0x03 */
    uint8_t b2[7] = {0x6A, 0x01, 0x00, 0x13, 0x27, 0x03, 30};
    Bme280Calib c;
    bme280_parse_calib(b1, b2, &c);
    CHECK(c.dig_T1 == 27504);
    CHECK(c.dig_T2 == 26435);
    CHECK(c.dig_T3 == -1000);
    CHECK(c.dig_H1 == 75);
    CHECK(c.dig_H2 == 362);
    CHECK(c.dig_H4 == 311);
    CHECK(c.dig_H5 == 50);
    CHECK(c.dig_H6 == 30);
}

TEST_CASE("negative H4 decodes with the sign from the high byte")
{
    uint8_t b1[26] = {};
    uint8_t b2[7]  = {0, 0, 0, 0xFF, 0x0E, 0, 0};   /* H4 = 0xFFE = -2 */
    Bme280Calib c;
    bme280_parse_calib(b1, b2, &c);
    CHECK(c.dig_H4 == -2);
}

TEST_CASE("humidity is clamped to 0..100 %RH")
{
    Bme280Calib c{};
    c.dig_H1 = 75; c.dig_H2 = 362; c.dig_H3 = 0; c.dig_H4 = 311; c.dig_H5 = 50; c.dig_H6 = 30;
    for (int32_t adc : {0, 20000, 30000, 40000, 65535}) {
        uint32_t h = bme280_hum_q22_10(c, adc, 128422);
        CAPTURE(adc);
        CHECK(h <= 100u * 1024u);
    }
    /* more raw counts → more humidity */
    CHECK(bme280_hum_q22_10(c, 30000, 128422) > bme280_hum_q22_10(c, 20000, 128422));
}

TEST_CASE("internal temperature sensor two-point calibration")
{
    CHECK(internal_temp_c100(940, 940, 1200) == 3000);    /* at CAL1 → 30 °C  */
    CHECK(internal_temp_c100(1200, 940, 1200) == 11000);  /* at CAL2 → 110 °C */
    CHECK(internal_temp_c100(1070, 940, 1200) == 7000);   /* halfway → 70 °C  */
    CHECK(internal_temp_c100(1000, 0, 0) == 0);           /* bad calibration  */
}
