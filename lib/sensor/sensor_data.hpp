#ifndef SENSOR_SENSOR_DATA_HPP
#define SENSOR_SENSOR_DATA_HPP

/* ---------------------------------------------------------------------------
 * sensor_data.hpp — one sensor reading and its JSON encoding for MQTT.
 *
 *   {"t":22.41,"h":41.2,"p":1013.25,"src":"bme280","up":123}
 *
 * Fixed-point in, decimal text out — no floats anywhere.
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include <stddef.h>

enum class SensorSource : uint8_t { NONE, BME280, INTERNAL };

struct SensorData {
    SensorSource source;
    int32_t      temp_c100;      /* 0.01 °C                       */
    uint32_t     hum_x1024;      /* %RH × 1024 (0 if unavailable)  */
    uint32_t     press_pa_x256;  /* Pa × 256   (0 if unavailable)  */
    uint32_t     tick;           /* kernel_ticks() when read       */
};

const char *sensor_source_name(SensorSource s);

/* JSON payload; `uptime_s` is added as "up". Returns length or 0. */
size_t sensor_to_json(char *out, size_t cap, const SensorData &d, uint32_t uptime_s);

#endif
