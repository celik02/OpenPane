/* Phase 4 / Layer 2 — JSON path lookup on a real OpenWeatherMap reply. */
#include "doctest.h"
#include "json.hpp"
#include <string>

static const char *OWM = R"({"coord":{"lon":-0.1257,"lat":51.5085},
 "weather":[{"id":500,"main":"Rain","description":"light rain","icon":"10d"},
            {"id":701,"main":"Mist","description":"mist","icon":"50d"}],
 "base":"stations",
 "main":{"temp":11.57,"feels_like":10.93,"temp_min":10.2,"temp_max":12.75,
         "pressure":1012,"humidity":81},
 "visibility":10000,"wind":{"speed":4.63,"deg":250},"clouds":{"all":75},
 "dt":1734876000,"sys":{"country":"GB","sunrise":1734854542},
 "timezone":0,"id":2643743,"name":"London","cod":200})";

TEST_CASE("strings, nested objects and array elements")
{
    char s[32];
    CHECK(json_get_string(OWM, "name", s, sizeof s));
    CHECK(std::string(s) == "London");
    CHECK(json_get_string(OWM, "weather[0].description", s, sizeof s));
    CHECK(std::string(s) == "light rain");
    CHECK(json_get_string(OWM, "weather[1].main", s, sizeof s));
    CHECK(std::string(s) == "Mist");
    CHECK(json_get_string(OWM, "sys.country", s, sizeof s));
    CHECK(std::string(s) == "GB");
}

TEST_CASE("fixed-point numbers round half away from zero")
{
    int32_t v;
    CHECK(json_get_fixed(OWM, "main.temp", 1, &v));     CHECK(v == 116);   /* 11.57 */
    CHECK(json_get_fixed(OWM, "main.temp_max", 1, &v)); CHECK(v == 128);   /* 12.75 */
    CHECK(json_get_fixed(OWM, "main.temp_min", 2, &v)); CHECK(v == 1020);  /* 10.2 → pad */
    CHECK(json_get_fixed(OWM, "coord.lon", 2, &v));     CHECK(v == -13);   /* -0.1257 */
    CHECK(json_get_fixed(OWM, "main.pressure", 1, &v)); CHECK(v == 10120);
    CHECK(json_get_fixed("{\"t\":-3.25}", "t", 1, &v)); CHECK(v == -33);
    CHECK(json_get_fixed("{\"t\":0.04}", "t", 1, &v));  CHECK(v == 0);
}

TEST_CASE("integers reject fractions")
{
    int32_t v;
    CHECK(json_get_int(OWM, "main.humidity", &v)); CHECK(v == 81);
    CHECK(json_get_int(OWM, "dt", &v));            CHECK(v == 1734876000);
    CHECK_FALSE(json_get_int(OWM, "main.temp", &v));
}

TEST_CASE("missing keys and wrong types")
{
    char s[16];
    int32_t v;
    CHECK_FALSE(json_get_string(OWM, "main.nope", s, sizeof s));
    CHECK_FALSE(json_get_string(OWM, "weather[5].main", s, sizeof s));
    CHECK_FALSE(json_get_string(OWM, "main.temp", s, sizeof s));      /* number, not string */
    CHECK_FALSE(json_get_fixed(OWM, "name", 1, &v));                  /* string, not number */
    CHECK_FALSE(json_get_string(OWM, "weather.0", s, sizeof s));
}

TEST_CASE("keys only match whole names at the right level")
{
    /* "temp" must not match "temp_min", and a nested "name" must not be
     * found when looking for the top-level one. */
    const char *j = R"({"inner":{"name":"wrong"},"temp_min":1,"temp":2,"name":"right"})";
    char s[16];
    int32_t v;
    CHECK(json_get_string(j, "name", s, sizeof s));
    CHECK(std::string(s) == "right");
    CHECK(json_get_int(j, "temp", &v));
    CHECK(v == 2);
}

TEST_CASE("escapes are decoded; too-small buffers fail cleanly")
{
    /* JSON text: {"s":"a\"b\\c\/d\nAé"} — written with explicit
     * escapes because compilers turn é inside a raw string into the
     * real UTF-8 character. */
    const char *j = "{\"s\":\"a\\\"b\\\\c\\/d\\n\\" "u0041\\" "u00e9\"}";
    char s[32];
    CHECK(json_get_string(j, "s", s, sizeof s));
    CHECK(std::string(s) == "a\"b\\c/d\nA?");
    char tiny[3];
    CHECK_FALSE(json_get_string(OWM, "name", tiny, sizeof tiny));
    CHECK(tiny[2] == '\0');
}

TEST_CASE("bools, nulls and whitespace")
{
    const char *j = " { \"a\" : true , \"b\":false, \"c\" : null, \"d\" : [ 1 , 2 ] } ";
    bool b;
    CHECK(json_get_bool(j, "a", &b)); CHECK(b);
    CHECK(json_get_bool(j, "b", &b)); CHECK_FALSE(b);
    int32_t v;
    CHECK(json_get_int(j, "d[1]", &v)); CHECK(v == 2);
    JsonSpan sp;
    CHECK(json_find(j, "c", &sp)); CHECK(sp.len == 4);
}

TEST_CASE("malformed or truncated JSON never crashes")
{
    char s[16];
    const char *bad[] = {"", "{", "{\"a\":", "{\"a\":\"unterminated", "[1,2", "{\"a\" 1}",
                         "{\"a\":tru}", "{\"a\":{\"b\":[1,{\"c\":}]}}"};
    for (const char *j : bad) {
        CAPTURE(j);
        CHECK_FALSE(json_get_string(j, "a.b", s, sizeof s));
    }
}

TEST_CASE("nesting deeper than JSON_MAX_DEPTH is rejected")
{
    std::string deep = "{\"a\":";
    for (int i = 0; i < 40; ++i) deep += "[";
    for (int i = 0; i < 40; ++i) deep += "]";
    deep += ",\"b\":1}";
    int32_t v;
    CHECK_FALSE(json_get_int(deep.c_str(), "b", &v));
}
