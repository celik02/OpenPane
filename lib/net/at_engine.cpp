/* ---------------------------------------------------------------------------
 * at_engine.cpp — see at_engine.hpp.
 * ------------------------------------------------------------------------- */

#include "net/at_engine.hpp"
#include <string.h>

/* ---- LineReader ----------------------------------------------------------*/

LineReader::Event LineReader::feed(char c)
{
    if (c == '\n') {
        /* End of line. Strip the '\r' that precedes it, ignore empty lines
         * (the ESP sends a blank line before most final results). */
        if (len_ > 0 && buf_[len_ - 1] == '\r')
            --len_;
        buf_[len_] = '\0';
        if (len_ == 0) {
            truncated_ = false;
            return Event::NONE;
        }
        return Event::LINE;   /* caller reads line(), then we restart below */
    }

    if (len_ == 0 && c == '>') {
        /* AT+CIPSEND answers with "> " and no newline: report it at once,
         * otherwise we would wait forever for a '\n' that never comes. */
        return Event::PROMPT;
    }

    if (len_ < MAX_LINE) {
        buf_[len_++] = c;
        buf_[len_]   = '\0';
    } else {
        truncated_ = true;   /* keep consuming until '\n', drop the excess */
    }
    return Event::NONE;
}

/* ---- Classification ------------------------------------------------------*/

static bool starts_with(const char *s, const char *prefix)
{
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

AtLine at_classify(const char *line)
{
    if (strcmp(line, "OK") == 0)              return AtLine::OK;
    if (strcmp(line, "ERROR") == 0)           return AtLine::ERROR;
    if (strcmp(line, "FAIL") == 0)            return AtLine::FAIL;
    if (strcmp(line, "SEND OK") == 0)         return AtLine::SEND_OK;
    if (strcmp(line, "SEND FAIL") == 0)       return AtLine::SEND_FAIL;
    if (starts_with(line, "busy "))           return AtLine::BUSY;
    if (strcmp(line, "ready") == 0)           return AtLine::READY;
    if (strcmp(line, "WIFI CONNECTED") == 0)  return AtLine::WIFI_CONNECTED;
    if (strcmp(line, "WIFI GOT IP") == 0)     return AtLine::WIFI_GOT_IP;
    if (strcmp(line, "WIFI DISCONNECT") == 0) return AtLine::WIFI_DISCONNECT;
    if (starts_with(line, "+IPD,"))           return AtLine::IPD;
    if (starts_with(line, "+MQTTSUBRECV:") || starts_with(line, "+MQTTDISCONNECTED:") ||
        starts_with(line, "+MQTTCONNECTED:"))
        return AtLine::MQTT;
    /* "CLOSED" (single connection) or "0,CLOSED" (multi connection) */
    const char *closed = strstr(line, "CLOSED");
    if (closed && strcmp(closed, "CLOSED") == 0 && (closed == line || closed[-1] == ','))
        return AtLine::CLOSED;
    return AtLine::OTHER;
}

bool at_is_final(AtLine k)
{
    return k == AtLine::OK || k == AtLine::ERROR || k == AtLine::FAIL ||
           k == AtLine::SEND_OK || k == AtLine::SEND_FAIL;
}

bool at_is_urc(AtLine k)
{
    return k == AtLine::WIFI_CONNECTED || k == AtLine::WIFI_GOT_IP ||
           k == AtLine::WIFI_DISCONNECT || k == AtLine::CLOSED ||
           k == AtLine::IPD || k == AtLine::READY || k == AtLine::MQTT;
}

const char *at_status_name(AtStatus s)
{
    switch (s) {
    case AtStatus::OK:      return "OK";
    case AtStatus::ERROR:   return "ERROR";
    case AtStatus::FAIL:    return "FAIL";
    case AtStatus::TIMEOUT: return "TIMEOUT";
    case AtStatus::BUSY:    return "BUSY";
    }
    return "?";
}

/* ---- Engine --------------------------------------------------------------*/

uint32_t AtEngine::remaining(uint32_t deadline)
{
    /* Wrap-safe: same signed-difference trick as tick_reached(). */
    int32_t left = static_cast<int32_t>(deadline - t_.now_ms());
    return left > 0 ? static_cast<uint32_t>(left) : 0;
}

LineReader::Event AtEngine::next_event(uint32_t deadline)
{
    while (true) {
        uint32_t left = remaining(deadline);
        if (left == 0)
            return LineReader::Event::NONE;
        int b = t_.read_byte(left);
        if (b < 0)
            return LineReader::Event::NONE;          /* timed out */
        LineReader::Event ev = reader_.feed(static_cast<char>(b));
        if (ev != LineReader::Event::NONE)
            return ev;
        if (b == ':' && try_consume_ipd(deadline))
            continue;   /* payload swallowed; keep looking for lines */
    }
}

/* "+IPD,<len>:"           single connection (AT+CIPMUX=0)
 * "+IPD,<id>,<len>:"      multiple connections (AT+CIPMUX=1)
 * The payload that follows is binary-safe: it may contain "\r\n", "OK",
 * anything — so it must be counted out, never parsed as lines. */
bool AtEngine::try_consume_ipd(uint32_t deadline)
{
    const char *l = reader_.line();
    size_t      n = reader_.length();
    if (n < 7 || strncmp(l, "+IPD,", 5) != 0 || l[n - 1] != ':')
        return false;

    /* The length is the last comma-separated field before ':'. */
    const char *p = l + n - 2;
    while (p > l + 4 && *p != ',')
        --p;
    uint32_t len = 0;
    for (const char *q = p + 1; q < l + n - 1; ++q) {
        if (*q < '0' || *q > '9')
            return false;
        len = len * 10 + static_cast<uint32_t>(*q - '0');
    }
    reader_.reset();

    uint8_t chunk[64];
    size_t  used = 0;
    while (len > 0) {
        uint32_t left = remaining(deadline);
        int b = left ? t_.read_byte(left) : -1;
        if (b < 0)
            break;   /* timed out mid-payload; deliver what we have */
        chunk[used++] = static_cast<uint8_t>(b);
        --len;
        if (used == sizeof chunk || len == 0) {
            if (ipd_)
                ipd_(chunk, used, ipd_ctx_);
            used = 0;
        }
    }
    if (used && ipd_)
        ipd_(chunk, used, ipd_ctx_);
    return true;
}

AtStatus AtEngine::command(const char *cmd, uint32_t timeout_ms,
                           LineHandler on_line, void *ctx)
{
    reader_.reset();
    t_.write(reinterpret_cast<const uint8_t *>(cmd), strlen(cmd));
    t_.write(reinterpret_cast<const uint8_t *>("\r\n"), 2);

    uint32_t deadline = t_.now_ms() + timeout_ms;
    while (true) {
        LineReader::Event ev = next_event(deadline);
        if (ev == LineReader::Event::NONE)
            return AtStatus::TIMEOUT;
        if (ev == LineReader::Event::PROMPT) {
            reader_.reset();
            continue;   /* only meaningful to wait_prompt() */
        }

        const char *line = reader_.line();
        AtLine kind = at_classify(line);

        /* Echo: if ATE0 was not sent yet, the module repeats our command. */
        if (strcmp(line, cmd) == 0) {
            reader_.reset();
            continue;
        }

        AtStatus result = AtStatus::OK;
        bool     done   = true;
        switch (kind) {
        case AtLine::OK:
        case AtLine::SEND_OK:   result = AtStatus::OK;    break;
        case AtLine::ERROR:
        case AtLine::SEND_FAIL: result = AtStatus::ERROR; break;
        case AtLine::FAIL:      result = AtStatus::FAIL;  break;
        case AtLine::BUSY:      result = AtStatus::BUSY;  break;
        default:
            done = false;
            if (at_is_urc(kind))
                dispatch_urc(line, kind);
            if (on_line)
                on_line(line, kind, ctx);
            break;
        }
        reader_.reset();
        if (done)
            return result;
    }
}

AtStatus AtEngine::wait_for(const char *text, uint32_t timeout_ms, char *line_out, size_t line_cap)
{
    reader_.reset();
    uint32_t deadline = t_.now_ms() + timeout_ms;
    while (true) {
        LineReader::Event ev = next_event(deadline);
        if (ev == LineReader::Event::NONE)
            return AtStatus::TIMEOUT;
        if (ev == LineReader::Event::LINE) {
            bool hit = strstr(reader_.line(), text) != nullptr;
            if (hit && line_out && line_cap) {
                strncpy(line_out, reader_.line(), line_cap - 1);
                line_out[line_cap - 1] = '\0';
            }
            if (!hit) {
                AtLine kind = at_classify(reader_.line());
                if (at_is_urc(kind))
                    dispatch_urc(reader_.line(), kind);
            }
            reader_.reset();
            if (hit)
                return AtStatus::OK;
        } else {
            reader_.reset();
        }
    }
}

AtStatus AtEngine::wait_prompt(uint32_t timeout_ms)
{
    reader_.reset();
    uint32_t deadline = t_.now_ms() + timeout_ms;
    while (true) {
        LineReader::Event ev = next_event(deadline);
        if (ev == LineReader::Event::NONE)
            return AtStatus::TIMEOUT;
        if (ev == LineReader::Event::PROMPT) {
            reader_.reset();
            return AtStatus::OK;
        }
        AtLine kind = at_classify(reader_.line());
        reader_.reset();
        if (kind == AtLine::ERROR || kind == AtLine::FAIL)
            return AtStatus::ERROR;
        if (kind == AtLine::BUSY)
            return AtStatus::BUSY;
        /* "OK" before the prompt is normal for CIPSEND; keep waiting. */
    }
}

void AtEngine::poll(uint32_t timeout_ms)
{
    uint32_t deadline = t_.now_ms() + timeout_ms;
    while (true) {
        LineReader::Event ev = next_event(deadline);
        if (ev == LineReader::Event::NONE)
            return;
        if (ev == LineReader::Event::LINE) {
            AtLine kind = at_classify(reader_.line());
            dispatch_urc(reader_.line(), kind);   /* everything is unsolicited here */
        }
        reader_.reset();
    }
}

void AtEngine::flush_input()
{
    reader_.reset();
    while (t_.read_byte(0) >= 0) {}
}
