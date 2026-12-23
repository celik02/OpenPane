/* Phase 3 / Layer 2 — ESP8266 command building and reply parsing. */
#include "doctest.h"
#include "net/esp_at.hpp"
#include <string.h>

TEST_CASE("CWJAP escapes quote, comma and backslash")
{
    char out[128];
    size_t n = esp_build_cwjap(out, sizeof out, "my,net", "pa\"ss\\1");
    CHECK(n == strlen(out));
    CHECK(std::string(out) == "AT+CWJAP=\"my\\,net\",\"pa\\\"ss\\\\1\"");
}

TEST_CASE("CWJAP with plain credentials and an open network")
{
    char out[64];
    esp_build_cwjap(out, sizeof out, "home", "secret");
    CHECK(std::string(out) == "AT+CWJAP=\"home\",\"secret\"");
    esp_build_cwjap(out, sizeof out, "cafe", "");
    CHECK(std::string(out) == "AT+CWJAP=\"cafe\",\"\"");
}

TEST_CASE("CWJAP reports overflow instead of truncating")
{
    char out[16];
    CHECK(esp_build_cwjap(out, sizeof out, "a-long-ssid", "a-long-password") == 0);
}

TEST_CASE("CIFSR station IP")
{
    char ip[16];
    CHECK(esp_parse_cifsr_ip("+CIFSR:STAIP,\"192.168.1.42\"", ip, sizeof ip));
    CHECK(std::string(ip) == "192.168.1.42");
    CHECK_FALSE(esp_parse_cifsr_ip("+CIFSR:STAMAC,\"5c:cf:7f:00:00:01\"", ip, sizeof ip));
    CHECK_FALSE(esp_parse_cifsr_ip("+CIFSR:STAIP,\"0.0.0.0\"", ip, sizeof ip));
    char tiny[4];
    CHECK_FALSE(esp_parse_cifsr_ip("+CIFSR:STAIP,\"192.168.1.42\"", tiny, sizeof tiny));
}

TEST_CASE("PING in both firmware dialects")
{
    uint32_t ms = 0;
    CHECK(esp_parse_ping_ms("+23", &ms));       CHECK(ms == 23);
    CHECK(esp_parse_ping_ms("+PING:105", &ms)); CHECK(ms == 105);
    CHECK_FALSE(esp_parse_ping_ms("+timeout", &ms));
    CHECK_FALSE(esp_parse_ping_ms("+CIFSR:STAIP", &ms));
    CHECK_FALSE(esp_parse_ping_ms("23", &ms));
}

TEST_CASE("CIPSTATUS, CIPDOMAIN, CWJAP error")
{
    int st = 0;
    CHECK(esp_parse_cipstatus("STATUS:5", &st)); CHECK(st == 5);
    CHECK_FALSE(esp_parse_cipstatus("+CIPSTATUS:0,\"TCP\"", &st));

    char ip[16];
    CHECK(esp_parse_cipdomain("+CIPDOMAIN:93.184.216.34", ip, sizeof ip));
    CHECK(std::string(ip) == "93.184.216.34");
    CHECK(esp_parse_cipdomain("+CIPDOMAIN:\"1.2.3.4\"", ip, sizeof ip));
    CHECK(std::string(ip) == "1.2.3.4");

    int code = 0;
    CHECK(esp_parse_cwjap_error("+CWJAP:2", &code)); CHECK(code == 2);
    CHECK(std::string(esp_cwjap_error_name(code)) == "wrong password");
    CHECK_FALSE(esp_parse_cwjap_error("+CWJAP:\"home\",\"aa:bb\",6,-60", &code));
}
