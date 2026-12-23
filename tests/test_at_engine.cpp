/* Phase 3 / Layer 2 — AT engine against a scripted fake ESP8266. */
#include "doctest.h"
#include "fake_transport.hpp"
#include <string>
#include <vector>

namespace {
struct Collector {
    std::vector<std::string> lines;
    static void cb(const char *line, AtLine, void *ctx)
    {
        static_cast<Collector *>(ctx)->lines.push_back(line);
    }
};
} // namespace

TEST_CASE("LineReader: CRLF stripped, blank lines skipped, prompt detected")
{
    LineReader r;
    std::string got;
    for (char c : std::string("\r\nOK\r\n")) {
        if (r.feed(c) == LineReader::Event::LINE) { got = r.line(); r.reset(); }
    }
    CHECK(got == "OK");
    CHECK(r.feed('>') == LineReader::Event::PROMPT);
    r.reset();
    /* '>' in the middle of a line is ordinary text */
    r.feed('a');
    CHECK(r.feed('>') == LineReader::Event::NONE);
}

TEST_CASE("LineReader: overlong lines are truncated, not overflowed")
{
    LineReader r;
    for (size_t i = 0; i < LineReader::MAX_LINE + 50; ++i) r.feed('x');
    CHECK(r.feed('\n') == LineReader::Event::LINE);
    CHECK(r.length() == LineReader::MAX_LINE);
    CHECK(r.truncated());
}

TEST_CASE("classification of common lines")
{
    CHECK(at_classify("OK") == AtLine::OK);
    CHECK(at_classify("ERROR") == AtLine::ERROR);
    CHECK(at_classify("SEND OK") == AtLine::SEND_OK);
    CHECK(at_classify("busy p...") == AtLine::BUSY);
    CHECK(at_classify("WIFI DISCONNECT") == AtLine::WIFI_DISCONNECT);
    CHECK(at_classify("CLOSED") == AtLine::CLOSED);
    CHECK(at_classify("0,CLOSED") == AtLine::CLOSED);
    CHECK(at_classify("NOT CLOSED") == AtLine::OTHER);
    CHECK(at_classify("+IPD,5:hello") == AtLine::IPD);
    CHECK(at_classify("+CIFSR:STAIP,\"1.2.3.4\"") == AtLine::OTHER);
    CHECK(at_classify("+MQTTSUBRECV:0,\"t\",1,x") == AtLine::MQTT);
    CHECK(at_classify("+MQTTDISCONNECTED:0") == AtLine::MQTT);
    CHECK(at_is_urc(AtLine::MQTT));
}

TEST_CASE("simple command: AT → OK, and the exact bytes sent")
{
    FakeTransport t;
    t.on("AT\r\n", "\r\nOK\r\n");
    AtEngine e(t);
    CHECK(e.command("AT", 1000) == AtStatus::OK);
    CHECK(t.written == "AT\r\n");
}

TEST_CASE("echo of the command is ignored")
{
    FakeTransport t;
    t.on("ATE0\r\n", "ATE0\r\n\r\nOK\r\n");
    AtEngine e(t);
    CHECK(e.command("ATE0", 1000) == AtStatus::OK);
}

TEST_CASE("multi-line response: data lines reach the handler, final ends it")
{
    FakeTransport t;
    t.on("AT+CIFSR", "+CIFSR:STAIP,\"192.168.1.42\"\r\n+CIFSR:STAMAC,\"aa\"\r\n\r\nOK\r\n");
    AtEngine e(t);
    Collector c;
    CHECK(e.command("AT+CIFSR", 1000, Collector::cb, &c) == AtStatus::OK);
    REQUIRE(c.lines.size() == 2);
    CHECK(c.lines[0] == "+CIFSR:STAIP,\"192.168.1.42\"");
}

TEST_CASE("CWJAP failure: +CWJAP:<code> then FAIL")
{
    FakeTransport t;
    t.on("AT+CWJAP", "+CWJAP:3\r\n\r\nFAIL\r\n");
    AtEngine e(t);
    Collector c;
    CHECK(e.command("AT+CWJAP=\"x\",\"y\"", 20000, Collector::cb, &c) == AtStatus::FAIL);
    CHECK(c.lines.at(0) == "+CWJAP:3");
}

TEST_CASE("ERROR and busy results")
{
    FakeTransport t;
    t.on("AT+BAD", "\r\nERROR\r\n");
    t.on("AT+SLOW", "busy p...\r\n");
    AtEngine e(t);
    CHECK(e.command("AT+BAD", 1000) == AtStatus::ERROR);
    CHECK(e.command("AT+SLOW", 1000) == AtStatus::BUSY);
}

TEST_CASE("timeout when the module never answers")
{
    FakeTransport t;
    AtEngine e(t);
    uint32_t before = t.now_ms();
    CHECK(e.command("AT", 500) == AtStatus::TIMEOUT);
    CHECK(t.now_ms() - before >= 500);
}

TEST_CASE("URCs during a command go to both the URC and line handlers")
{
    FakeTransport t;
    t.on("AT+CWJAP", "WIFI CONNECTED\r\nWIFI GOT IP\r\n\r\nOK\r\n");
    AtEngine e(t);
    Collector urcs, lines;
    e.set_urc_handler(Collector::cb, &urcs);
    CHECK(e.command("AT+CWJAP=\"a\",\"b\"", 20000, Collector::cb, &lines) == AtStatus::OK);
    CHECK(urcs.lines.size() == 2);
    CHECK(lines.lines.size() == 2);
}

TEST_CASE("poll() delivers unsolicited lines between commands")
{
    FakeTransport t;
    t.inject("WIFI DISCONNECT\r\n");
    AtEngine e(t);
    Collector urcs;
    e.set_urc_handler(Collector::cb, &urcs);
    e.poll(100);
    REQUIRE(urcs.lines.size() == 1);
    CHECK(urcs.lines[0] == "WIFI DISCONNECT");
}

TEST_CASE("wait_for skips boot noise until the marker")
{
    FakeTransport t;
    t.inject("\xff\xfe garbage at 74880 baud\r\nAi-Thinker\r\nready\r\n");
    AtEngine e(t);
    CHECK(e.wait_for("ready", 5000) == AtStatus::OK);
}

TEST_CASE("wait_prompt sees '>' without a newline")
{
    FakeTransport t;
    t.on("AT+CIPSEND=5", "\r\nOK\r\n> ");
    AtEngine e(t);
    t.write(reinterpret_cast<const uint8_t *>("AT+CIPSEND=5\r\n"), 14);
    CHECK(e.wait_prompt(1000) == AtStatus::OK);
}

TEST_CASE("an MQTT message arriving during another command reaches the URC handler")
{
    FakeTransport t;
    t.on("AT+CIPSTATUS", "+MQTTSUBRECV:0,\"openpane/d/cmd\",7,refresh\r\nSTATUS:2\r\n\r\nOK\r\n");
    AtEngine e(t);
    Collector urcs;
    e.set_urc_handler(Collector::cb, &urcs);
    CHECK(e.command("AT+CIPSTATUS", 1000) == AtStatus::OK);
    REQUIRE(urcs.lines.size() == 1);
    CHECK(urcs.lines[0].find("refresh") != std::string::npos);
}

TEST_CASE("wait_for can return the matching line")
{
    FakeTransport t;
    t.inject("noise\r\n+MQTTPUB:FAIL\r\n");
    AtEngine e(t);
    char line[32];
    CHECK(e.wait_for("+MQTTPUB:", 1000, line, sizeof line) == AtStatus::OK);
    CHECK(std::string(line) == "+MQTTPUB:FAIL");
}
