#ifndef WEATHER_HPP
#define WEATHER_HPP

/* ---------------------------------------------------------------------------
 * weather.hpp — the weather model and the OpenWeatherMap "current weather"
 * adapter. All values are integers (×10 where a decimal matters).
 *
 * API (plain HTTP works):
 *   http://api.openweathermap.org/data/2.5/weather?q=<city>&units=metric&appid=<key>
 *
 * Fields used from the reply:
 *   name                     → city
 *   main.temp / feels_like   → temp_c10, feels_c10        (°C × 10)
 *   main.temp_min / temp_max → min_c10, max_c10
 *   main.humidity            → humidity                   (%)
 *   main.pressure            → pressure_hpa
 *   wind.speed               → wind_ms10                  (m/s × 10)
 *   weather[0].description   → description ("light rain")
 *   weather[0].icon          → icon ("10d": rain, day)
 *   dt, timezone             → observation time (UTC) and offset (s)
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include <stddef.h>

struct WeatherData {
    bool     valid;
    char     city[32];
    int32_t  temp_c10;
    int32_t  feels_c10;
    int32_t  min_c10;
    int32_t  max_c10;
    int32_t  humidity;
    int32_t  pressure_hpa;
    int32_t  wind_ms10;
    char     description[48];
    char     icon[4];
    uint32_t dt;            /* UTC seconds since 1970 */
    int32_t  tz_offset_s;   /* local = UTC + offset   */
};

/* Parse an OpenWeatherMap current-weather JSON body. Required fields:
 * name, main.temp, main.humidity, weather[0].description. Others default
 * to 0 / "". Returns false (and valid=false) if a required field is missing. */
bool weather_parse_owm(const char *json, WeatherData *out);

/* True if anything that is shown on screen differs. The observation time
 * `dt` alone changing is NOT a reason to spend a 26 s e-paper refresh. */
bool weather_display_differs(const WeatherData &a, const WeatherData &b);

/* "/data/2.5/weather?q=<city-urlencoded>&units=metric&appid=<key>" */
size_t weather_owm_path(char *out, size_t cap, const char *city, const char *api_key);

/* "21.6" from 216, "-0.4" from -4. Returns out. */
char *format_c10(char *out, size_t cap, int32_t v10);

/* Local "HH:MM" for a UTC epoch + offset. out must hold 6 bytes. */
void format_hhmm(char out[6], uint32_t utc_epoch, int32_t tz_offset_s);

/* Coarse condition from the OWM icon code, used to pick a drawing. */
enum class Sky : uint8_t { UNKNOWN, CLEAR, FEW_CLOUDS, CLOUDS, RAIN, THUNDER, SNOW, MIST };
Sky sky_from_icon(const char *icon);

#endif /* WEATHER_HPP */
