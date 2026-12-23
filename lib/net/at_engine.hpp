#ifndef NET_AT_ENGINE_HPP
#define NET_AT_ENGINE_HPP

/* ---------------------------------------------------------------------------
 * at_engine.hpp — send AT commands to an ESP8266 and parse what comes back.
 *
 * The ESP8266 "AT firmware" speaks a line-based text protocol over UART:
 *
 *     → AT+CWJAP="home","secret"\r\n
 *     ← WIFI CONNECTED\r\n                 informational line
 *     ← WIFI GOT IP\r\n                    informational line
 *     ←\r\n
 *     ← OK\r\n                             FINAL result: command finished
 *
 * Every command ends with exactly one final result line: OK, ERROR, FAIL,
 * SEND OK or SEND FAIL. Anything before it is part of the response.
 * Lines can also arrive when no command is running — "WIFI DISCONNECT",
 * "+IPD,…", "CLOSED". Those are *unsolicited result codes* (URCs) and are
 * handed to a separate callback.
 *
 * Layers (all portable, all host-tested in tests/test_at_engine.cpp):
 *
 *   AtTransport   abstract byte pipe: write(), read_byte(timeout), now_ms()
 *                 → firmware: USART1 + ring buffer (src/net/esp8266.cpp)
 *                 → tests:    a scripted fake ESP8266
 *   LineReader    bytes → complete lines ('\r\n' stripped), plus the bare
 *                 '>' prompt that AT+CIPSEND prints without a newline
 *   +IPD mode     "+IPD,<len>:" is followed by <len> RAW bytes with no
 *                 line ending; the engine switches to counting bytes and
 *                 feeds them to an IpdSink (Phase 4, HTTP)
 *   at_classify   line text → AtLine kind
 *   AtEngine      command(): send, collect lines until final, apply timeout
 *
 * One task must own the engine (the net task). It is not thread-safe, and
 * interleaving two commands on one UART would garble both.
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include <stddef.h>

/* ---- Transport ---------------------------------------------------------- */

class AtTransport {
public:
    virtual void     write(const uint8_t *data, size_t len) = 0;
    /* Next received byte, or -1 if none arrived within timeout_ms. */
    virtual int      read_byte(uint32_t timeout_ms) = 0;
    virtual uint32_t now_ms() = 0;
protected:
    ~AtTransport() = default;
};

/* ---- Line assembly ------------------------------------------------------ */

class LineReader {
public:
    static constexpr size_t MAX_LINE = 256;

    enum class Event : uint8_t {
        NONE,     /* need more bytes                                  */
        LINE,     /* line() holds a complete, non-empty line          */
        PROMPT,   /* a lone '>' arrived: module waits for raw data    */
    };

    /* Feed one byte. After a LINE or PROMPT event, read line() and then
     * call reset() before feeding the next byte. */
    Event feed(char c);

    const char *line()   const { return buf_; }
    size_t      length() const { return len_; }
    bool        truncated() const { return truncated_; }
    void        reset() { len_ = 0; buf_[0] = '\0'; truncated_ = false; }

private:
    char   buf_[MAX_LINE + 1] = {};
    size_t len_       = 0;
    bool   truncated_ = false;
};

/* ---- Line classification ------------------------------------------------ */

enum class AtLine : uint8_t {
    OTHER,             /* data line, e.g. "+CIFSR:STAIP,\"192.168.1.7\"" */
    OK, ERROR, FAIL, SEND_OK, SEND_FAIL,   /* final results               */
    BUSY,              /* "busy p..." / "busy s..." — module occupied      */
    READY,             /* "ready" — boot finished                          */
    WIFI_CONNECTED, WIFI_GOT_IP, WIFI_DISCONNECT,
    CLOSED,            /* "CLOSED" or "<id>,CLOSED" — TCP link closed      */
    IPD,               /* "+IPD,…" — incoming network data (Phase 4)       */
    MQTT,              /* "+MQTTSUBRECV:…", "+MQTT(DIS)CONNECTED:…" (Ph. 5) */
};

AtLine at_classify(const char *line);
bool   at_is_final(AtLine kind);
bool   at_is_urc(AtLine kind);

/* ---- Engine ------------------------------------------------------------- */

enum class AtStatus : uint8_t { OK, ERROR, FAIL, TIMEOUT, BUSY };
const char *at_status_name(AtStatus s);

class AtEngine {
public:
    using LineHandler = void (*)(const char *line, AtLine kind, void *ctx);
    /* Receives raw network payload from "+IPD,<len>:<payload>" in chunks. */
    using IpdSink     = void (*)(const uint8_t *data, size_t len, void *ctx);

    explicit AtEngine(AtTransport &t) : t_(t) {}

    /* Asynchronous lines (WIFI DISCONNECT, CLOSED, +IPD …) go here, both
     * while a command runs and from poll(). */
    void set_urc_handler(LineHandler h, void *ctx) { urc_ = h; urc_ctx_ = ctx; }

    /* Where +IPD payload bytes go (Phase 4). Without a sink they are
     * read and discarded, so they can never be mistaken for AT lines. */
    void set_ipd_sink(IpdSink s, void *ctx) { ipd_ = s; ipd_ctx_ = ctx; }

    /* Send `cmd` + "\r\n" and wait for its final result line.
     * Every non-final line of the response is passed to on_line (if set).
     * "busy p…" makes the call return BUSY so the caller can retry later. */
    AtStatus command(const char *cmd, uint32_t timeout_ms,
                     LineHandler on_line = nullptr, void *ctx = nullptr);

    /* Wait until a line *containing* `text` arrives (e.g. "ready" after a
     * reset). Lines before it go to the URC handler. If line_out is given,
     * the matching line is copied there (e.g. to tell "+MQTTPUB:OK" from
     * "+MQTTPUB:FAIL"). */
    AtStatus wait_for(const char *text, uint32_t timeout_ms,
                      char *line_out = nullptr, size_t line_cap = 0);

    /* Wait for the '>' prompt (after AT+CIPSEND=n). */
    AtStatus wait_prompt(uint32_t timeout_ms);

    /* Write raw bytes (payload after '>' prompt). */
    void write_raw(const uint8_t *data, size_t len) { t_.write(data, len); }

    /* Process incoming URCs for up to timeout_ms (returns early on none). */
    void poll(uint32_t timeout_ms);

    /* Discard any partially received line and pending bytes. */
    void flush_input();

    AtTransport &transport() { return t_; }

protected:
    /* Read bytes until the LineReader produces an event or the deadline
     * passes (then NONE). */
    LineReader::Event next_event(uint32_t deadline);
    uint32_t          remaining(uint32_t deadline);
    /* If the partial line is a complete "+IPD,…:" header, read the payload
     * that follows and hand it to the sink. Returns true if it did. */
    bool              try_consume_ipd(uint32_t deadline);

    AtTransport &t_;
    LineReader   reader_;
    LineHandler  urc_     = nullptr;
    void        *urc_ctx_ = nullptr;
    IpdSink      ipd_     = nullptr;
    void        *ipd_ctx_ = nullptr;

    void dispatch_urc(const char *line, AtLine kind)
    {
        if (urc_)
            urc_(line, kind, urc_ctx_);
    }
};

#endif /* NET_AT_ENGINE_HPP */
