/* ---------------------------------------------------------------------------
 * sensor_data.cpp — see sensor_data.hpp.
 * ------------------------------------------------------------------------- */

#include "sensor/sensor_data.hpp"
#include <stdio.h>

const char *sensor_source_name(SensorSource s)
{
    switch (s) {
    case SensorSource::BME280:   return "bme280";
    case SensorSource::INTERNAL: return "internal";
    default:                     return "none";
    }
}

size_t sensor_to_json(char *out, size_t cap, const SensorData &d, uint32_t uptime_s)
{
    /* temperature: 0.01 °C → "-3.05" */
    int32_t  t   = d.temp_c100;
    uint32_t ta  = static_cast<uint32_t>(t < 0 ? -t : t);
    /* humidity: ×1024 → one decimal, rounded: (h*10 + 512) / 1024 */
    uint32_t h10 = (d.hum_x1024 * 10 + 512) / 1024;
    /* pressure: Pa×256 → hPa with two decimals = Pa / 100 → (p/256) */
    uint32_t pa  = (d.press_pa_x256 + 128) / 256;

    int n = snprintf(out, cap,
                     "{\"t\":%s%lu.%02lu,\"h\":%lu.%lu,\"p\":%lu.%02lu,\"src\":\"%s\",\"up\":%lu}",
                     t < 0 ? "-" : "", static_cast<unsigned long>(ta / 100),
                     static_cast<unsigned long>(ta % 100), static_cast<unsigned long>(h10 / 10),
                     static_cast<unsigned long>(h10 % 10), static_cast<unsigned long>(pa / 100),
                     static_cast<unsigned long>(pa % 100), sensor_source_name(d.source),
                     static_cast<unsigned long>(uptime_s));
    return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}
