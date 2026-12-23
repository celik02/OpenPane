/* Phase 4 / Layer 1 — HTTP request building, streaming response parsing,
 * and the full CIPSTART/CIPSEND/+IPD exchange against the fake ESP8266. */
#include "doctest.h"
#include "net/http.hpp"
#include "net/http_client.hpp"
#include "fake_transport.hpp"
#include <string>

TEST_CASE("GET request format")
{
    char req[256];
    size_t n = http_build_get(req, sizeof req, "example.com", "/a?b=1");
    std::string r(req, n);
    CHECK(r.rfind("GET /a?b=1 HTTP/1.0\r\n", 0) == 0);
    CHECK(r.find("Host: example.com\r\n") != std::string::npos);
    CHECK(r.find("Connection: close\r\n") != std::string::npos);
    CHECK(r.substr(r.size() - 4) == "\r\n\r\n");
}

TEST_CASE("URL encoding")
{
    char out[64];
    http_url_encode(out, sizeof out, "New York,US");
    CHECK(std::string(out) == "New%20York%2CUS");
    http_url_encode(out, sizeof out, "a-b_c.d~e");
    CHECK(std::string(out) == "a-b_c.d~e");
}

TEST_CASE("Content-Length body, fed one byte at a time")
{
    std::string raw = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                      "content-length: 13\r\n\r\n{\"temp\":21.5}";
    char body[64];
    HttpResponse r(body, sizeof body);
    for (char c : raw) r.feed(reinterpret_cast<const uint8_t *>(&c), 1);
    CHECK(r.complete());
    CHECK(r.status() == 200);
    CHECK(r.content_length() == 13);
    CHECK(std::string(r.body()) == "{\"temp\":21.5}");
}

TEST_CASE("chunked body with extensions, split across feeds")
{
    char body[64];
    HttpResponse r(body, sizeof body);
    r.feed("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5;x=y\r\nHel");
    r.feed("lo\r\n7\r\n, world\r");
    r.feed("\n0\r\n\r\n");
    CHECK(r.chunked());
    CHECK(r.complete());
    CHECK(std::string(r.body()) == "Hello, world");
}

TEST_CASE("read-until-close body completes on finish()")
{
    char body[32];
    HttpResponse r(body, sizeof body);
    r.feed("HTTP/1.0 200 OK\r\nServer: x\r\n\r\npartial");
    CHECK_FALSE(r.complete());
    r.finish();
    CHECK(r.complete());
    CHECK(std::string(r.body()) == "partial");
}

TEST_CASE("errors: early close, oversized body, garbage status")
{
    char body[8];
    HttpResponse a(body, sizeof body);
    a.feed("HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\nabc");
    a.finish();
    CHECK(a.failed());

    char small[8];
    HttpResponse b(small, sizeof small);
    b.feed("HTTP/1.1 200 OK\r\nContent-Length: 12\r\n\r\n0123456789AB");
    CHECK(b.complete());
    CHECK(b.overflow());
    CHECK(b.body_len() == 7);          /* cap - 1, NUL-terminated */

    char c_body[8];
    HttpResponse c(c_body, sizeof c_body);
    c.feed("SSH-2.0-OpenSSH\r\n");
    CHECK(c.failed());
}

TEST_CASE("full HTTP GET through AT commands with +IPD split in two packets")
{
    FakeTransport t;
    t.on("AT+CIPSTART=\"TCP\",\"api.test\",80", "CONNECT\r\n\r\nOK\r\n");
    t.on("AT+CIPSEND=", "\r\nOK\r\n> ");
    /* The IPD payload deliberately contains "\r\nOK\r\n"-like text to prove
     * it is counted out, not parsed as AT lines. */
    std::string http = "HTTP/1.1 200 OK\r\nContent-Length: 17\r\n\r\n{\"ok\":\"\r\nOK\r\n\"}  ";
    std::string p1 = http.substr(0, 30), p2 = http.substr(30);
    t.on("Connection: close\r\n\r\n",
         "\r\nRecv 99 bytes\r\n\r\nSEND OK\r\n\r\n+IPD," + std::to_string(p1.size()) + ":" + p1 +
         "\r\n+IPD," + std::to_string(p2.size()) + ":" + p2 + "CLOSED\r\n");

    AtEngine at(t);
    char body[64];
    HttpResponse resp(body, sizeof body);
    HttpError e = http_get(at, "api.test", 80, "/x", resp, 5000);
    CHECK(e == HttpError::NONE);
    CHECK(resp.status() == 200);
    CHECK(std::string(resp.body()) == "{\"ok\":\"\r\nOK\r\n\"}  ");
    CHECK(t.written.find("GET /x HTTP/1.0") != std::string::npos);
}

TEST_CASE("connect failure is reported")
{
    FakeTransport t;
    t.on("AT+CIPSTART", "\r\nERROR\r\nCLOSED\r\n");
    t.on("AT+CIPCLOSE", "\r\nERROR\r\n");
    t.on("AT+CIPSTART", "\r\nERROR\r\n");
    AtEngine at(t);
    char body[16];
    HttpResponse resp(body, sizeof body);
    CHECK(http_get(at, "down.test", 80, "/", resp, 1000) == HttpError::CONNECT);
}
