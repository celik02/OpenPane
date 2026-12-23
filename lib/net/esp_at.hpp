#ifndef NET_ESP_AT_HPP
#define NET_ESP_AT_HPP

/* ---------------------------------------------------------------------------
 * esp_at.hpp — build ESP8266 AT command strings and parse their answers.
 *
 * Pure string functions (no I/O), so every quirk is pinned down by tests in
 * tests/test_esp_at.cpp. Reference: Espressif "ESP8266 AT Instruction Set"
 * (v1.x non-OS firmware) and "ESP-AT User Guide" (v2.x) — where the two
 * differ (e.g. ping output) both forms are accepted.
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include <stddef.h>

/* AT+CWJAP="<ssid>","<password>"
 * In AT strings the characters  "  ,  \  must be escaped with a backslash.
 * Returns the command length, or 0 if it does not fit in `out`. */
size_t esp_build_cwjap(char *out, size_t cap, const char *ssid, const char *password);

/* Copy `in` to `out`, escaping " , \ — returns length or 0 if too small. */
size_t esp_escape(char *out, size_t cap, const char *in);

/* +CIFSR:STAIP,"192.168.1.42"  → "192.168.1.42". False for other lines
 * and for the "0.0.0.0" an unconnected station reports. */
bool esp_parse_cifsr_ip(const char *line, char *ip_out, size_t cap);

/* AT+PING reply: "+23" (AT 1.x) or "+PING:23" (AT 2.x) → 23 ms. */
bool esp_parse_ping_ms(const char *line, uint32_t *ms_out);

/* AT+CIPSTATUS reply: "STATUS:2" → 2.
 *   2 = got IP, 3 = TCP connected, 4 = TCP disconnected, 5 = no WiFi */
bool esp_parse_cipstatus(const char *line, int *status_out);

/* AT+CIPDOMAIN="example.com" reply: +CIPDOMAIN:93.184.216.34
 * (some versions quote the address) → "93.184.216.34". */
bool esp_parse_cipdomain(const char *line, char *ip_out, size_t cap);

/* AT+CWJAP failure: "+CWJAP:<code>" → code.
 *   1 timeout, 2 wrong password, 3 AP not found, 4 connect failed */
bool esp_parse_cwjap_error(const char *line, int *code_out);
const char *esp_cwjap_error_name(int code);

#endif /* NET_ESP_AT_HPP */
