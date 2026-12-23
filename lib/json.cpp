/* ---------------------------------------------------------------------------
 * json.cpp — see json.hpp. A recursive-descent *skipper*: it can step over
 * any JSON value, and descends only into the members the path asks for.
 * ------------------------------------------------------------------------- */

#include "json.hpp"
#include <string.h>

namespace {

const char *skip_ws(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
        ++p;
    return p;
}

/* p at '"'. Returns pointer just past the closing quote, or nullptr. */
const char *skip_string(const char *p)
{
    ++p;
    while (*p && *p != '"') {
        if (*p == '\\') {
            ++p;
            if (!*p)
                return nullptr;
        }
        ++p;
    }
    return *p == '"' ? p + 1 : nullptr;
}

const char *skip_value(const char *p, int depth);

const char *skip_container(const char *p, int depth, char close)
{
    if (depth > JSON_MAX_DEPTH)
        return nullptr;
    p = skip_ws(p + 1);
    if (*p == close)
        return p + 1;
    while (true) {
        if (close == '}') {             /* object member: "key" : value */
            if (*p != '"' || !(p = skip_string(p)))
                return nullptr;
            p = skip_ws(p);
            if (*p != ':')
                return nullptr;
            p = skip_ws(p + 1);
        }
        if (!(p = skip_value(p, depth + 1)))
            return nullptr;
        p = skip_ws(p);
        if (*p == close)
            return p + 1;
        if (*p != ',')
            return nullptr;
        p = skip_ws(p + 1);
    }
}

const char *skip_literal(const char *p, const char *word)
{
    size_t n = strlen(word);
    return strncmp(p, word, n) == 0 ? p + n : nullptr;
}

const char *skip_number(const char *p)
{
    const char *s = p;
    if (*p == '-')
        ++p;
    while ((*p >= '0' && *p <= '9') || *p == '.' || *p == 'e' || *p == 'E' || *p == '+' || *p == '-')
        ++p;
    return p > s ? p : nullptr;
}

const char *skip_value(const char *p, int depth)
{
    p = skip_ws(p);
    switch (*p) {
    case '"': return skip_string(p);
    case '{': return skip_container(p, depth, '}');
    case '[': return skip_container(p, depth, ']');
    case 't': return skip_literal(p, "true");
    case 'f': return skip_literal(p, "false");
    case 'n': return skip_literal(p, "null");
    default:  return (*p == '-' || (*p >= '0' && *p <= '9')) ? skip_number(p) : nullptr;
    }
}

/* Find member `key` (key_len chars) in the object at p ('{').
 * Returns pointer to its value, or nullptr. */
const char *object_member(const char *p, const char *key, size_t key_len)
{
    p = skip_ws(p);
    if (*p != '{')
        return nullptr;
    p = skip_ws(p + 1);
    if (*p == '}')
        return nullptr;
    while (true) {
        if (*p != '"')
            return nullptr;
        const char *k   = p + 1;
        const char *end = skip_string(p);
        if (!end)
            return nullptr;
        size_t klen = static_cast<size_t>(end - 1 - k);
        p = skip_ws(end);
        if (*p != ':')
            return nullptr;
        p = skip_ws(p + 1);
        if (klen == key_len && strncmp(k, key, key_len) == 0)
            return p;
        if (!(p = skip_value(p, 1)))
            return nullptr;
        p = skip_ws(p);
        if (*p != ',')
            return nullptr;   /* '}' → not found, anything else → malformed */
        p = skip_ws(p + 1);
    }
}

/* Element `index` of the array at p ('['), or nullptr. */
const char *array_element(const char *p, uint32_t index)
{
    p = skip_ws(p);
    if (*p != '[')
        return nullptr;
    p = skip_ws(p + 1);
    if (*p == ']')
        return nullptr;
    for (uint32_t i = 0;; ++i) {
        if (i == index)
            return p;
        if (!(p = skip_value(p, 1)))
            return nullptr;
        p = skip_ws(p);
        if (*p != ',')
            return nullptr;
        p = skip_ws(p + 1);
    }
}

} // namespace

bool json_find(const char *json, const char *path, JsonSpan *out)
{
    const char *v = skip_ws(json);
    const char *s = path;
    while (*s) {
        if (*s == '[') {
            uint32_t idx = 0;
            ++s;
            if (*s < '0' || *s > '9')
                return false;
            while (*s >= '0' && *s <= '9')
                idx = idx * 10 + static_cast<uint32_t>(*s++ - '0');
            if (*s++ != ']')
                return false;
            v = array_element(v, idx);
        } else {
            const char *k = s;
            while (*s && *s != '.' && *s != '[')
                ++s;
            v = object_member(v, k, static_cast<size_t>(s - k));
        }
        if (!v)
            return false;
        if (*s == '.')
            ++s;
    }
    const char *end = skip_value(v, 0);
    if (!end)
        return false;
    out->start = v;
    out->len   = static_cast<size_t>(end - v);
    return true;
}

bool json_get_string(const char *json, const char *path, char *out, size_t cap)
{
    if (cap == 0)
        return false;
    out[0] = '\0';
    JsonSpan sp;
    if (!json_find(json, path, &sp) || sp.start[0] != '"')
        return false;

    const char *p   = sp.start + 1;
    const char *end = sp.start + sp.len - 1;   /* closing quote */
    size_t n = 0;
    while (p < end) {
        char c = *p++;
        if (c == '\\') {
            char e = *p++;
            switch (e) {
            case 'n': c = '\n'; break;
            case 't': c = '\t'; break;
            case 'r': c = '\r'; break;
            case 'b': c = '\b'; break;
            case 'f': c = '\f'; break;
            case 'u': {
                uint32_t cp = 0;
                for (int i = 0; i < 4; ++i, ++p) {
                    char h = *p;
                    cp <<= 4;
                    if (h >= '0' && h <= '9')      cp |= static_cast<uint32_t>(h - '0');
                    else if (h >= 'a' && h <= 'f') cp |= static_cast<uint32_t>(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F') cp |= static_cast<uint32_t>(h - 'A' + 10);
                    else return false;
                }
                c = cp < 0x80 ? static_cast<char>(cp) : '?';   /* fonts are ASCII only */
                break;
            }
            default: c = e; break;   /* \" \\ \/ */
            }
        }
        if (n + 1 >= cap) {
            out[n] = '\0';
            return false;            /* did not fit */
        }
        out[n++] = c;
    }
    out[n] = '\0';
    return true;
}

bool json_get_fixed(const char *json, const char *path, int decimals, int32_t *out)
{
    JsonSpan sp;
    if (!json_find(json, path, &sp))
        return false;
    const char *p   = sp.start;
    const char *end = sp.start + sp.len;
    bool neg = false;
    if (*p == '-') { neg = true; ++p; }
    if (p >= end || *p < '0' || *p > '9')
        return false;

    int64_t v = 0;
    while (p < end && *p >= '0' && *p <= '9') {
        v = v * 10 + (*p++ - '0');
        if (v > 0x7FFFFFFF) return false;
    }
    int  frac_digits = 0;
    bool round_up    = false;
    if (p < end && *p == '.') {
        ++p;
        if (p >= end || *p < '0' || *p > '9')
            return false;
        while (p < end && *p >= '0' && *p <= '9') {
            if (frac_digits < decimals) {
                v = v * 10 + (*p - '0');
                ++frac_digits;
            } else if (frac_digits == decimals) {
                round_up = (*p >= '5');   /* first dropped digit decides */
                ++frac_digits;
            }
            ++p;
        }
    }
    if (p != end)
        return false;                    /* exponent or junk */
    for (int i = frac_digits; i < decimals; ++i)
        v *= 10;
    if (round_up)
        ++v;
    if (v > 0x7FFFFFFF)
        return false;
    *out = static_cast<int32_t>(neg ? -v : v);
    return true;
}

bool json_get_int(const char *json, const char *path, int32_t *out)
{
    JsonSpan sp;
    if (!json_find(json, path, &sp))
        return false;
    for (size_t i = 0; i < sp.len; ++i)
        if (sp.start[i] == '.' || sp.start[i] == 'e' || sp.start[i] == 'E')
            return false;
    return json_get_fixed(json, path, 0, out);
}

bool json_get_bool(const char *json, const char *path, bool *out)
{
    JsonSpan sp;
    if (!json_find(json, path, &sp))
        return false;
    if (sp.len == 4 && strncmp(sp.start, "true", 4) == 0)  { *out = true;  return true; }
    if (sp.len == 5 && strncmp(sp.start, "false", 5) == 0) { *out = false; return true; }
    return false;
}
