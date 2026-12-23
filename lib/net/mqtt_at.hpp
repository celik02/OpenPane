#ifndef NET_MQTT_AT_HPP
#define NET_MQTT_AT_HPP

/* ---------------------------------------------------------------------------
 * mqtt_at.hpp — MQTT through the ESP8266's built-in client (ESP-AT ≥ 2.x).
 *
 * We do not implement the MQTT wire protocol ourselves: ESP-AT firmware
 * 2.x contains an MQTT client and exposes it as AT commands. (The older
 * 1.7 "non-OS" AT firmware does NOT have these — flash ESP-AT 2.2 for
 * ESP8266 if AT+MQTTUSERCFG answers ERROR.)
 *
 *   AT+MQTTUSERCFG=0,1,"<client_id>","<user>","<pass>",0,0,""   scheme 1 = TCP
 *   AT+MQTTCONNCFG=0,<keepalive>,0,"<lwt_topic>","<lwt_msg>",0,1
 *   AT+MQTTCONN=0,"<host>",<port>,0                              reconnect = 0
 *       (we turn the module's own auto-reconnect OFF: net_task owns the
 *       reconnect policy, so there is exactly one place that decides)
 *   AT+MQTTSUB=0,"<topic>",<qos>
 *   AT+MQTTPUBRAW=0,"<topic>",<len>,<qos>,<retain>   → '>' → payload → +MQTTPUB:OK
 *
 * URCs:
 *   +MQTTCONNECTED:0,…        +MQTTDISCONNECTED:0
 *   +MQTTSUBRECV:0,"<topic>",<len>,<data>
 *
 * Builders return the command length or 0 if it would not fit; the parser
 * splits +MQTTSUBRECV using <len>, so payloads may contain commas.
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include <stddef.h>

size_t mqtt_build_usercfg(char *out, size_t cap, const char *client_id,
                          const char *user, const char *pass);
size_t mqtt_build_conncfg(char *out, size_t cap, uint16_t keepalive_s,
                          const char *lwt_topic, const char *lwt_msg);
size_t mqtt_build_conn(char *out, size_t cap, const char *host, uint16_t port);
size_t mqtt_build_sub(char *out, size_t cap, const char *topic, uint8_t qos);
size_t mqtt_build_pubraw(char *out, size_t cap, const char *topic, size_t len,
                         uint8_t qos, bool retain);

struct MqttMessage {
    char   topic[64];
    char   payload[200];   /* NUL-terminated, truncated if longer (OTA trigger ≈ 110) */
    size_t payload_len;    /* length announced by the module       */
};

/* +MQTTSUBRECV:0,"openpane/dev1/cmd",7,refresh  → topic, payload */
bool mqtt_parse_subrecv(const char *line, MqttMessage *out);

bool mqtt_is_disconnected_urc(const char *line);   /* +MQTTDISCONNECTED: */

/* ---- Topic layout (from the architecture diagram) ----
 *   openpane/<dev>/sensor   telemetry (JSON)            device → server
 *   openpane/<dev>/state    heartbeat, retained, + LWT  device → server
 *   openpane/<dev>/cmd      "refresh", "weather", …     server → device
 */
size_t mqtt_topic(char *out, size_t cap, const char *device, const char *leaf);

#endif /* NET_MQTT_AT_HPP */
