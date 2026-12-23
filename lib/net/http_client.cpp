/* ---------------------------------------------------------------------------
 * http_client.cpp — see http_client.hpp.
 * ------------------------------------------------------------------------- */

#include "net/http_client.hpp"
#include <stdio.h>
#include <string.h>

const char *http_error_name(HttpError e)
{
    switch (e) {
    case HttpError::NONE:        return "ok";
    case HttpError::CONNECT:     return "connect failed";
    case HttpError::SEND:        return "send failed";
    case HttpError::TIMEOUT:     return "timeout";
    case HttpError::INCOMPLETE:  return "incomplete response";
    case HttpError::TOO_BIG:     return "response too big";
    case HttpError::BAD_REQUEST: return "request too long";
    }
    return "?";
}

static void feed_response(const uint8_t *data, size_t len, void *ctx)
{
    static_cast<HttpResponse *>(ctx)->feed(data, len);
}

HttpError http_get(AtEngine &at, const char *host, uint16_t port, const char *path,
                   HttpResponse &resp, uint32_t timeout_ms)
{
    char request[512];
    size_t req_len = http_build_get(request, sizeof request, host, path);
    if (!req_len)
        return HttpError::BAD_REQUEST;

    char cmd[160];
    snprintf(cmd, sizeof cmd, "AT+CIPSTART=\"TCP\",\"%s\",%u", host, static_cast<unsigned>(port));

    /* Route +IPD payload into the response parser for the duration. */
    at.set_ipd_sink(feed_response, &resp);
    HttpError err = HttpError::NONE;

    AtStatus st = at.command(cmd, 10000);
    if (st != AtStatus::OK) {
        /* "ALREADY CONNECTED" + ERROR after a previous failure: close and retry once. */
        at.command("AT+CIPCLOSE", 2000);
        st = at.command(cmd, 10000);
    }
    if (st != AtStatus::OK) {
        err = HttpError::CONNECT;
    } else {
        snprintf(cmd, sizeof cmd, "AT+CIPSEND=%u", static_cast<unsigned>(req_len));
        at.write_raw(reinterpret_cast<const uint8_t *>(cmd), strlen(cmd));
        at.write_raw(reinterpret_cast<const uint8_t *>("\r\n"), 2);
        if (at.wait_prompt(5000) != AtStatus::OK) {
            err = HttpError::SEND;
        } else {
            at.write_raw(reinterpret_cast<const uint8_t *>(request), req_len);
            if (at.wait_for("SEND OK", 5000) != AtStatus::OK) {
                err = HttpError::SEND;
            } else {
                /* Response bytes arrive as +IPD and go to the sink while we
                 * wait for the server to close the connection. */
                bool closed = at.wait_for("CLOSED", timeout_ms) == AtStatus::OK;
                if (closed)
                    resp.finish();
                if (!resp.complete())
                    err = closed ? HttpError::INCOMPLETE : HttpError::TIMEOUT;
                if (!closed)
                    at.command("AT+CIPCLOSE", 2000);
            }
        }
    }

    at.set_ipd_sink(nullptr, nullptr);
    if (err == HttpError::NONE && resp.overflow())
        err = HttpError::TOO_BIG;
    return err;
}
