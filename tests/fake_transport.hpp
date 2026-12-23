#ifndef TESTS_FAKE_TRANSPORT_HPP
#define TESTS_FAKE_TRANSPORT_HPP

/* A scripted stand-in for the ESP8266 + UART, used by the AT engine tests.
 *
 *   FakeTransport t;
 *   t.on("AT+CWJAP", "WIFI CONNECTED\r\nWIFI GOT IP\r\n\r\nOK\r\n");
 *   engine.command("AT+CWJAP=...", 1000);   // the fake "replies"
 *   CHECK(t.written == "AT+CWJAP=...\r\n");
 *
 * Time is simulated: a read with nothing to return advances the clock by
 * the full timeout, so timeout paths run instantly. */

#include "net/at_engine.hpp"
#include <string>
#include <vector>
#include <utility>

class FakeTransport : public AtTransport {
public:
    std::string written;          /* everything the engine sent  */
    std::string rx;               /* bytes waiting to be "received" */
    size_t      rx_pos = 0;
    uint32_t    clock  = 0;

    /* When a write contains `trigger`, queue `reply` for reception. */
    void on(const std::string &trigger, const std::string &reply)
    {
        rules_.push_back({trigger, reply});
    }
    void inject(const std::string &bytes) { rx += bytes; }

    void write(const uint8_t *d, size_t n) override
    {
        std::string chunk(reinterpret_cast<const char *>(d), n);
        written += chunk;
        pending_ += chunk;
        /* Commands end with \r\n — match rules once a full line was sent;
         * raw payloads (after '>') are matched immediately. */
        for (auto it = rules_.begin(); it != rules_.end(); ++it) {
            if (pending_.find(it->first) != std::string::npos) {
                rx += it->second;
                rules_.erase(it);
                pending_.clear();
                break;
            }
        }
        if (pending_.size() >= 2 && pending_.compare(pending_.size() - 2, 2, "\r\n") == 0)
            pending_.clear();
    }

    int read_byte(uint32_t timeout_ms) override
    {
        if (rx_pos < rx.size()) {
            clock += 1;   /* bytes take a little time */
            return static_cast<uint8_t>(rx[rx_pos++]);
        }
        clock += timeout_ms;
        return -1;
    }

    uint32_t now_ms() override { return clock; }

private:
    std::vector<std::pair<std::string, std::string>> rules_;
    std::string pending_;
};

#endif
