#ifndef JSON_HPP
#define JSON_HPP

/* ---------------------------------------------------------------------------
 * json.hpp — minimal read-only JSON lookup by path. No allocation, no
 * floating point, no DOM: every call scans the text from the start.
 *
 *   const char *j = "{\"main\":{\"temp\":21.57},\"weather\":[{\"description\":\"rain\"}]}";
 *
 *   int32_t t10;
 *   json_get_fixed(j, "main.temp", 1, &t10);            // 216  (21.57 → 21.6 × 10)
 *   char d[32];
 *   json_get_string(j, "weather[0].description", d, sizeof d);   // "rain"
 *
 * Path syntax:  key            top-level member
 *               a.b.c          nested objects
 *               list[2]        array element (0-based)
 *               list[0].name   mix freely
 *
 * Why scan-per-lookup? A weather reply is ~500 bytes and we read ~8 fields
 * every 10 minutes. Re-scanning is microseconds; building a tree would need
 * a heap or a big static pool. Simple beats clever here.
 *
 * Why fixed point? The Cortex-M4F has an FPU, but printf("%f") drags in a
 * large chunk of newlib and floats are easy to misuse for display values.
 * "21.57" with decimals=1 becomes the integer 216; show it as 21.6.
 *
 * Limitations (documented, tested): keys containing escape sequences are
 * not matched; numbers with exponents are rejected by json_get_fixed;
 * nesting is limited to JSON_MAX_DEPTH levels; \uXXXX outside ASCII
 * decodes to '?'.
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include <stddef.h>

#define JSON_MAX_DEPTH 16

struct JsonSpan {
    const char *start;   /* first character of the value ('"', '{', digit, …) */
    size_t      len;     /* length of the raw value text                       */
};

/* Locate the raw value at `path`. False if missing or the JSON is malformed. */
bool json_find(const char *json, const char *path, JsonSpan *out);

/* String value with escapes decoded. False if missing, not a string, or it
 * does not fit (out is always NUL-terminated when cap > 0). */
bool json_get_string(const char *json, const char *path, char *out, size_t cap);

/* Integer value (no fraction allowed). */
bool json_get_int(const char *json, const char *path, int32_t *out);

/* Number scaled by 10^decimals and rounded half away from zero:
 *   "21.57", 1 → 216     "-3.25", 1 → -33     "7", 2 → 700 */
bool json_get_fixed(const char *json, const char *path, int decimals, int32_t *out);

bool json_get_bool(const char *json, const char *path, bool *out);

/* The roadmap's names, kept as thin wrappers. */
inline bool find_json_string(const char *json, const char *key, char *out, size_t max)
{
    return json_get_string(json, key, out, max);
}
inline bool find_json_number(const char *json, const char *key, int32_t *out)
{
    return json_get_int(json, key, out);
}

#endif /* JSON_HPP */
