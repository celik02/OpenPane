/* Phase 4 — weather model and formatting. */
#include "doctest.h"
#include "weather.hpp"
#include <string>

static const char *OWM = R"({"weather":[{"description":"light rain","icon":"10d"}],
 "main":{"temp":-0.45,"feels_like":-3.1,"temp_min":-1.0,"temp_max":0.9,"pressure":1012,"humidity":93},
 "wind":{"speed":4.63},"dt":1734876000,"timezone":3600,"name":"Berlin"})";

TEST_CASE("parse an OpenWeatherMap reply")
{
    WeatherData w;
    REQUIRE(weather_parse_owm(OWM, &w));
    CHECK(w.valid);
    CHECK(std::string(w.city) == "Berlin");
    CHECK(w.temp_c10 == -5);         /* -0.45 → -0.5 (half away from zero) */
    CHECK(w.feels_c10 == -31);
    CHECK(w.humidity == 93);
    CHECK(w.wind_ms10 == 46);
    CHECK(w.pressure_hpa == 1012);
    CHECK(std::string(w.icon) == "10d");
    CHECK(sky_from_icon(w.icon) == Sky::RAIN);
    CHECK(w.tz_offset_s == 3600);
}

TEST_CASE("missing required field → invalid")
{
    WeatherData w;
    CHECK_FALSE(weather_parse_owm(R"({"name":"X","main":{"temp":1}})", &w));
    CHECK_FALSE(w.valid);
    CHECK_FALSE(weather_parse_owm(R"({"cod":401,"message":"Invalid API key"})", &w));
}

TEST_CASE("only visible changes count as different")
{
    WeatherData a, b;
    weather_parse_owm(OWM, &a);
    b = a;
    b.dt += 600;                        /* new observation, same numbers */
    CHECK_FALSE(weather_display_differs(a, b));
    b.temp_c10 += 1;
    CHECK(weather_display_differs(a, b));
}

TEST_CASE("formatting helpers")
{
    char s[16];
    CHECK(std::string(format_c10(s, sizeof s, 216)) == "21.6");
    CHECK(std::string(format_c10(s, sizeof s, -4)) == "-0.4");   /* the classic sign bug */
    CHECK(std::string(format_c10(s, sizeof s, 0)) == "0.0");
    char hm[6];
    format_hhmm(hm, 1734876000, 0);     CHECK(std::string(hm) == "14:00");
    format_hhmm(hm, 1734876000, 3600);  CHECK(std::string(hm) == "15:00");
    format_hhmm(hm, 1734876000, -18000 * 3); CHECK(std::string(hm) == "23:00");
}

TEST_CASE("request path encodes the city")
{
    char p[160];
    REQUIRE(weather_owm_path(p, sizeof p, "Sao Paulo,BR", "KEY"));
    CHECK(std::string(p) == "/data/2.5/weather?q=Sao%20Paulo%2CBR&units=metric&appid=KEY");
}
