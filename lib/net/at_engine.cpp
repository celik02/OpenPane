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
           k == AtLine::IPD || k == AtLine::READY;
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
    }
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

AtStatus AtEngine::wait_for(const char *text, uint32_t timeout_ms)
{
    reader_.reset();
    uint32_t deadline = t_.now_ms() + timeout_ms;
    while (true) {
        LineReader::Event ev = next_event(deadline);
        if (ev == LineReader::Event::NONE)
            return AtStatus::TIMEOUT;
        if (ev == LineReader::Event::LINE) {
            bool hit = strstr(reader_.line(), text) != nullptr;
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
