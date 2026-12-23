/* ---------------------------------------------------------------------------
 * weather.cpp — see weather.hpp.
 * ------------------------------------------------------------------------- */

#include "weather.hpp"
#include "json.hpp"
#include "net/http.hpp"
#include <stdio.h>
#include <string.h>

bool weather_parse_owm(const char *json, WeatherData *w)
{
    memset(w, 0, sizeof *w);
    bool ok = json_get_string(json, "name", w->city, sizeof w->city)
           && json_get_fixed(json, "main.temp", 1, &w->temp_c10)
           && json_get_int(json, "main.humidity", &w->humidity)
           && json_get_string(json, "weather[0].description", w->description, sizeof w->description);
    if (!ok)
        return false;

    /* Optional fields: keep going if any is missing. */
    json_get_fixed(json, "main.feels_like", 1, &w->feels_c10);
    json_get_fixed(json, "main.temp_min", 1, &w->min_c10);
    json_get_fixed(json, "main.temp_max", 1, &w->max_c10);
    json_get_int(json, "main.pressure", &w->pressure_hpa);
    json_get_fixed(json, "wind.speed", 1, &w->wind_ms10);
    json_get_string(json, "weather[0].icon", w->icon, sizeof w->icon);
    int32_t v;
    if (json_get_int(json, "dt", &v))       w->dt = static_cast<uint32_t>(v);
    if (json_get_int(json, "timezone", &v)) w->tz_offset_s = v;

    w->valid = true;
    return true;
}

bool weather_display_differs(const WeatherData &a, const WeatherData &b)
{
    return a.valid != b.valid || a.temp_c10 != b.temp_c10 || a.feels_c10 != b.feels_c10 ||
           a.min_c10 != b.min_c10 || a.max_c10 != b.max_c10 || a.humidity != b.humidity ||
           a.wind_ms10 != b.wind_ms10 || a.pressure_hpa != b.pressure_hpa ||
           strcmp(a.city, b.city) != 0 || strcmp(a.description, b.description) != 0 ||
           strcmp(a.icon, b.icon) != 0;
}

size_t weather_owm_path(char *out, size_t cap, const char *city, const char *api_key)
{
    char q[96];
    if (!http_url_encode(q, sizeof q, city))
        return 0;
    int n = snprintf(out, cap, "/data/2.5/weather?q=%s&units=metric&appid=%s", q, api_key);
    return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

char *format_c10(char *out, size_t cap, int32_t v10)
{
    /* Careful with -0.4: integer division of -4 by 10 is 0, which would
     * print "0.4" — so handle the sign separately. */
    const char *sign = v10 < 0 ? "-" : "";
    uint32_t a = static_cast<uint32_t>(v10 < 0 ? -v10 : v10);
    snprintf(out, cap, "%s%lu.%lu", sign, static_cast<unsigned long>(a / 10),
             static_cast<unsigned long>(a % 10));
    return out;
}

void format_hhmm(char out[6], uint32_t utc_epoch, int32_t tz_offset_s)
{
    int64_t local = static_cast<int64_t>(utc_epoch) + tz_offset_s;
    int64_t sec_of_day = local % 86400;
    if (sec_of_day < 0)
        sec_of_day += 86400;
    int h = static_cast<int>(sec_of_day / 3600);          /* 0..23 */
    int m = static_cast<int>((sec_of_day / 60) % 60);     /* 0..59 */
    out[0] = static_cast<char>('0' + h / 10);
    out[1] = static_cast<char>('0' + h % 10);
    out[2] = ':';
    out[3] = static_cast<char>('0' + m / 10);
    out[4] = static_cast<char>('0' + m % 10);
    out[5] = '\0';
}

Sky sky_from_icon(const char *icon)
{
    if (strlen(icon) < 2)
        return Sky::UNKNOWN;
    int code = (icon[0] - '0') * 10 + (icon[1] - '0');
    switch (code) {
    case 1:  return Sky::CLEAR;
    case 2:  return Sky::FEW_CLOUDS;
    case 3:
    case 4:  return Sky::CLOUDS;
    case 9:
    case 10: return Sky::RAIN;
    case 11: return Sky::THUNDER;
    case 13: return Sky::SNOW;
    case 50: return Sky::MIST;
    default: return Sky::UNKNOWN;
    }
}
