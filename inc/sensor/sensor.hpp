#ifndef SENSOR_SENSOR_HPP
#define SENSOR_SENSOR_HPP

/* ---------------------------------------------------------------------------
 * sensor.hpp — sensor task and the latest reading.
 *
 * The sensor task owns I2C1 (and ADC1 for the fallback). At start it probes
 * for a BME280 at 0x76 / 0x77 (chip-id register 0xD0 = 0x60). If none is
 * found it falls back to the STM32's internal temperature sensor, so the
 * MQTT pipeline can be tested with no extra hardware.
 * ------------------------------------------------------------------------- */

#include "sensor/sensor_data.hpp"

SensorData sensor_latest(void);     /* copy under a mutex */
void       sensor_task(void *);     /* ≥ 384 words of stack */

#ifndef SENSOR_PERIOD_MS
#define SENSOR_PERIOD_MS 5000U
#endif

#endif /* SENSOR_SENSOR_HPP */
