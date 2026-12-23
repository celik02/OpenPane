#ifndef NET_MQTT_HPP
#define NET_MQTT_HPP

/* ---------------------------------------------------------------------------
 * mqtt.hpp — MQTT session on top of the AT engine (runs inside net_task).
 *
 *   mqtt_connect()     USERCFG → CONNCFG (LWT) → CONN → SUB cmd + ota topics
 *                      → publish retained "online" state
 *   mqtt_publish()     PUBRAW: '>' prompt, raw payload, wait +MQTTPUB:OK
 *
 * Only net_task calls these (it owns the ESP8266).
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include "net/at_engine.hpp"

bool mqtt_connect(AtEngine &at, const char *host, uint16_t port, const char *device_id);
bool mqtt_publish(AtEngine &at, const char *topic, const char *payload, bool retain);
void mqtt_disconnect(AtEngine &at);

#endif /* NET_MQTT_HPP */
