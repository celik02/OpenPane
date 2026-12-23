/* ---------------------------------------------------------------------------
 * http.cpp — see http.hpp.
 * ------------------------------------------------------------------------- */

#include "net/http.hpp"
#include <stdio.h>
#include <string.h>

size_t http_build_get(char *out, size_t cap, const char *host, const char *path)
{
    int n = snprintf(out, cap,
                     "GET %s HTTP/1.0\r\n"
                     "Host: %s\r\n"
                     "User-Agent: OpenPane/0.4\r\n"
                     "Accept: application/json\r\n"
                     "Connection: close\r\n"
                     "\r\n",
                     path, host);
    return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

size_t http_url_encode(char *out, size_t cap, const char *in)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t n = 0;
    for (; *in; ++in) {
        unsigned char c = static_cast<unsigned char>(*in);
        bool plain = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                     c == '-' || c == '_' || c == '.' || c == '~';
        size_t need = plain ? 1 : 3;
        if (n + need + 1 > cap)
            return 0;
        if (plain) {
            out[n++] = static_cast<char>(c);
        } else {
            out[n++] = '%';
            out[n++] = hex[c >> 4];
            out[n++] = hex[c & 0xF];
        }
    }
    if (cap == 0)
        return 0;
    out[n] = '\0';
    return n;
}

/* ---- Response parser ------------------------------------------------------*/

static bool header_is(const char *line, const char *name)
{
    /* Header names are case-insensitive ("content-length", "Content-Length"). */
    size_t n = strlen(name);
    for (size_t i = 0; i < n; ++i) {
        char a = line[i], b = name[i];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a + 32);
        if (a != b)
            return false;
    }
    return line[n] == ':';
}

static const char *header_value(const char *line)
{
    const char *v = strchr(line, ':') + 1;
    while (*v == ' ' || *v == '\t')
        ++v;
    return v;
}

HttpResponse::HttpResponse(char *body_buf, size_t body_cap)
    : body_(body_buf), body_cap_(body_cap)
{
    if (body_cap_)
        body_[0] = '\0';
}

void HttpResponse::append_body(char c)
{
    ++body_total_;
    if (sink_) {
        uint8_t b = static_cast<uint8_t>(c);
        sink_(&b, 1, sink_ctx_);   /* byte-wise keeps the state machine simple;
                                      the OTA writer batches into words itself */
        return;
    }
    if (body_len_ + 1 < body_cap_) {
        body_[body_len_++] = c;
        body_[body_len_]   = '\0';
    } else {
        overflow_ = true;
    }
}

void HttpResponse::on_line()
{
    line_[line_len_] = '\0';
    switch (state_) {
    case State::STATUS_LINE: {
        /* "HTTP/1.1 200 OK" */
        int major, minor, code;
        if (sscanf(line_, "HTTP/%d.%d %d", &major, &minor, &code) == 3) {
            status_ = code;
            state_  = State::HEADERS;
        } else {
            state_ = State::ERROR;
        }
        break;
    }
    case State::HEADERS: {
        if (line_len_ == 0) {                         /* blank line: body starts */
            if (chunked_)
                state_ = State::CHUNK_SIZE;
            else if (content_length_ >= 0) {
                remaining_ = static_cast<uint32_t>(content_length_);
                state_     = remaining_ ? State::BODY_LENGTH : State::DONE;
            } else
                state_ = State::BODY_CLOSE;
        } else if (header_is(line_, "content-length")) {
            int32_t v = 0;
            for (const char *q = header_value(line_); *q >= '0' && *q <= '9'; ++q)
                v = v * 10 + (*q - '0');
            content_length_ = v;
        } else if (header_is(line_, "transfer-encoding")) {
            chunked_ = strstr(header_value(line_), "chunked") != nullptr;
        }
        break;
    }
    case State::CHUNK_SIZE: {
        /* "1a3" or "1a3;ext=…" in hex; 0 = last chunk */
        uint32_t size = 0;
        const char *p = line_;
        bool any = false;
        for (;; ++p) {
            char c = *p;
            uint32_t d;
            if (c >= '0' && c <= '9')      d = static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') d = static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') d = static_cast<uint32_t>(c - 'A' + 10);
            else break;
            size = size * 16 + d;
            any  = true;
        }
        if (!any) { state_ = State::ERROR; break; }
        remaining_ = size;
        state_     = size ? State::CHUNK_DATA : State::CHUNK_TRAILER;
        break;
    }
    case State::CHUNK_DATA_END:
        state_ = line_len_ == 0 ? State::CHUNK_SIZE : State::ERROR;
        break;
    case State::CHUNK_TRAILER:
        if (line_len_ == 0)
            state_ = State::DONE;
        break;
    default:
        break;
    }
    line_len_ = 0;
}

void HttpResponse::feed(const uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len; ++i) {
        char c = static_cast<char>(data[i]);
        switch (state_) {
        case State::BODY_LENGTH:
            append_body(c);
            if (--remaining_ == 0)
                state_ = State::DONE;
            break;
        case State::BODY_CLOSE:
            append_body(c);
            break;
        case State::CHUNK_DATA:
            append_body(c);
            if (--remaining_ == 0)
                state_ = State::CHUNK_DATA_END;   /* expect the CRLF after data */
            break;
        case State::DONE:
        case State::ERROR:
            return;
        default:
            /* Line-oriented states: collect until LF, drop CR. */
            if (c == '\n') {
                on_line();
            } else if (c != '\r') {
                if (line_len_ < sizeof line_ - 1)
                    line_[line_len_++] = c;   /* long header lines are truncated */
            }
            break;
        }
    }
}

void HttpResponse::feed(const char *s) { feed(reinterpret_cast<const uint8_t *>(s), strlen(s)); }

void HttpResponse::finish()
{
    if (state_ == State::BODY_CLOSE)
        state_ = State::DONE;
    else if (state_ != State::DONE)
        state_ = State::ERROR;      /* closed before the body was complete */
}
