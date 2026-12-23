#ifndef NET_HTTP_HPP
#define NET_HTTP_HPP

/* ---------------------------------------------------------------------------
 * http.hpp — build an HTTP GET request and parse the response *as a stream*.
 *
 * The response arrives in arbitrary pieces (+IPD packets of ≤ 1460 bytes,
 * split anywhere — even in the middle of "\r\n"). HttpResponse is a state
 * machine that accepts any split:
 *
 *   STATUS_LINE ─► HEADERS ─┬─► BODY_LENGTH  (Content-Length: N)
 *                           ├─► BODY_CHUNKED (Transfer-Encoding: chunked)
 *                           └─► BODY_CLOSE   (neither: body ends at close)
 *                                    │
 *                                    ▼
 *                                  DONE
 *
 * The body is copied into a caller-provided buffer and NUL-terminated so
 * the JSON parser can read it directly. If it does not fit, overflow() is
 * set and the excess is dropped.
 *
 * We send HTTP/1.0 requests with "Connection: close": servers then avoid
 * chunked encoding and close the socket when done, which is the simplest
 * possible framing. Chunked decoding is still implemented because some
 * servers ignore the hint.
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include <stddef.h>

/* "GET <path> HTTP/1.0\r\nHost: <host>\r\n…\r\n\r\n". Returns length or 0. */
size_t http_build_get(char *out, size_t cap, const char *host, const char *path);

/* Percent-encode a query value (RFC 3986 unreserved set kept as is).
 * Returns length or 0 if it does not fit. */
size_t http_url_encode(char *out, size_t cap, const char *in);

class HttpResponse {
public:
    HttpResponse(char *body_buf, size_t body_cap);

    /* Streaming mode (Phase 6, firmware download): body bytes go to `sink`
     * instead of the buffer, so a 190 KB image needs no 190 KB of RAM.
     * The buffer may then be nullptr / 0. */
    using BodySink = void (*)(const uint8_t *data, size_t len, void *ctx);
    void set_body_sink(BodySink sink, void *ctx) { sink_ = sink; sink_ctx_ = ctx; }
    uint32_t body_total() const { return body_total_; }   /* bytes seen, either mode */

    void feed(const uint8_t *data, size_t len);
    void feed(const char *s);                 /* convenience for tests */
    /* The connection closed. Completes a read-until-close body. */
    void finish();

    int         status()      const { return status_; }
    bool        complete()    const { return state_ == State::DONE; }
    bool        failed()      const { return state_ == State::ERROR; }
    bool        overflow()    const { return overflow_; }
    bool        chunked()     const { return chunked_; }
    int32_t     content_length() const { return content_length_; }
    const char *body()        const { return body_; }
    size_t      body_len()    const { return body_len_; }

private:
    enum class State : uint8_t {
        STATUS_LINE, HEADERS, BODY_LENGTH, BODY_CLOSE,
        CHUNK_SIZE, CHUNK_DATA, CHUNK_DATA_END, CHUNK_TRAILER, DONE, ERROR,
    };

    void on_line();                  /* a complete header-area line */
    void append_body(char c);

    BodySink sink_       = nullptr;
    void    *sink_ctx_   = nullptr;
    uint32_t body_total_ = 0;

    char    *body_;
    size_t   body_cap_;
    size_t   body_len_ = 0;
    bool     overflow_ = false;

    State    state_          = State::STATUS_LINE;
    int      status_         = 0;
    int32_t  content_length_ = -1;    /* -1 = not given */
    uint32_t remaining_      = 0;     /* body / chunk bytes still expected */
    bool     chunked_        = false;

    char     line_[128];
    size_t   line_len_ = 0;
};

#endif /* NET_HTTP_HPP */
