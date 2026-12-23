/* ---------------------------------------------------------------------------
 * esp_at.cpp — see esp_at.hpp.
 * ------------------------------------------------------------------------- */

#include "net/esp_at.hpp"
#include <stdio.h>
#include <string.h>

static bool starts_with(const char *s, const char *p) { return strncmp(s, p, strlen(p)) == 0; }

/* Parse a run of decimal digits. Returns pointer past them, or nullptr if
 * there were none (or the value overflowed 32 bits). */
static const char *parse_u32(const char *s, uint32_t *out)
{
    uint32_t v = 0;
    const char *start = s;
    while (*s >= '0' && *s <= '9') {
        uint32_t d = static_cast<uint32_t>(*s - '0');
        if (v > (0xFFFFFFFFu - d) / 10)
            return nullptr;
        v = v * 10 + d;
        ++s;
    }
    if (s == start)
        return nullptr;
    *out = v;
    return s;
}

/* Copy the next token, stripping surrounding quotes, up to end-of-string. */
static bool copy_unquoted(const char *s, char *out, size_t cap)
{
    if (*s == '"')
        ++s;
    size_t n = 0;
    while (s[n] && s[n] != '"')
        ++n;
    if (n == 0 || n + 1 > cap)
        return false;
    memcpy(out, s, n);
    out[n] = '\0';
    return true;
}

size_t esp_escape(char *out, size_t cap, const char *in)
{
    size_t n = 0;
    for (; *in; ++in) {
        bool special = (*in == '"' || *in == ',' || *in == '\\');
        size_t need = special ? 2 : 1;
        if (n + need + 1 > cap)
            return 0;
        if (special)
            out[n++] = '\\';
        out[n++] = *in;
    }
    if (cap == 0)
        return 0;
    out[n] = '\0';
    return n;
}

size_t esp_build_cwjap(char *out, size_t cap, const char *ssid, const char *password)
{
    char s[100], p[140];
    if ((*ssid && !esp_escape(s, sizeof s, ssid)) || (*password && !esp_escape(p, sizeof p, password)))
        return 0;
    if (!*ssid) s[0] = '\0';
    if (!*password) p[0] = '\0';
    int n = snprintf(out, cap, "AT+CWJAP=\"%s\",\"%s\"", s, p);
    return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

bool esp_parse_cifsr_ip(const char *line, char *ip_out, size_t cap)
{
    if (!starts_with(line, "+CIFSR:STAIP,"))
        return false;
    if (!copy_unquoted(line + strlen("+CIFSR:STAIP,"), ip_out, cap))
        return false;
    return strcmp(ip_out, "0.0.0.0") != 0;
}

bool esp_parse_ping_ms(const char *line, uint32_t *ms_out)
{
    const char *p;
    if (starts_with(line, "+PING:"))
        p = line + 6;
    else if (line[0] == '+')
        p = line + 1;
    else
        return false;
    const char *end = parse_u32(p, ms_out);
    return end && *end == '\0';
}

bool esp_parse_cipstatus(const char *line, int *status_out)
{
    uint32_t v;
    if (!starts_with(line, "STATUS:"))
        return false;
    if (!parse_u32(line + 7, &v))
        return false;
    *status_out = static_cast<int>(v);
    return true;
}

bool esp_parse_cipdomain(const char *line, char *ip_out, size_t cap)
{
    if (!starts_with(line, "+CIPDOMAIN:"))
        return false;
    return copy_unquoted(line + strlen("+CIPDOMAIN:"), ip_out, cap);
}

bool esp_parse_cwjap_error(const char *line, int *code_out)
{
    uint32_t v;
    if (!starts_with(line, "+CWJAP:"))
        return false;
    const char *end = parse_u32(line + 7, &v);
    if (!end || *end != '\0')   /* "+CWJAP:"ssid",…" (a query answer) is not an error */
        return false;
    *code_out = static_cast<int>(v);
    return true;
}

const char *esp_cwjap_error_name(int code)
{
    switch (code) {
    case 1: return "timeout";
    case 2: return "wrong password";
    case 3: return "AP not found";
    case 4: return "connect failed";
    default: return "unknown";
    }
}
