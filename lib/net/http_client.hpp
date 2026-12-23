#ifndef NET_HTTP_CLIENT_HPP
#define NET_HTTP_CLIENT_HPP

/* ---------------------------------------------------------------------------
 * http_client.hpp — one plain-HTTP GET through the ESP8266's TCP stack.
 *
 *   → AT+CIPSTART="TCP","api.openweathermap.org",80     ← CONNECT, OK
 *   → AT+CIPSEND=<n>                                    ← OK, "> "
 *   → GET /data/2.5/weather?… HTTP/1.0 …               ← SEND OK
 *                                                       ← +IPD,512:HTTP/1.1 200 OK…
 *                                                       ← +IPD,87:…rest of body
 *                                                       ← CLOSED
 *
 * Portable (uses only AtEngine), so the full exchange is unit-tested with
 * the fake ESP8266 in tests/test_http.cpp.
 *
 * Plain HTTP only: the ESP8266 AT firmware's TLS is weak and the STM32 has
 * no TLS stack. For HTTPS-only APIs, see the home-server idea in the
 * architecture diagram (the server fetches over HTTPS, the device over HTTP).
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include "net/at_engine.hpp"
#include "net/http.hpp"

enum class HttpError : uint8_t {
    NONE, CONNECT, SEND, TIMEOUT, INCOMPLETE, TOO_BIG, BAD_REQUEST,
};
const char *http_error_name(HttpError e);

HttpError http_get(AtEngine &at, const char *host, uint16_t port, const char *path,
                   HttpResponse &resp, uint32_t timeout_ms);

#endif /* NET_HTTP_CLIENT_HPP */
