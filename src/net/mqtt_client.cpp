/* ---------------------------------------------------------------------------
 * mqtt_client.cpp — see mqtt.hpp and lib/net/mqtt_at.hpp.
 * ------------------------------------------------------------------------- */

#include "net/mqtt.hpp"
#include "net/mqtt_at.hpp"
#include "logger.hpp"
#include <string.h>

static bool ok(AtEngine &at, const char *cmd, uint32_t timeout_ms)
{
    AtStatus st = at.command(cmd, timeout_ms);
    if (st != AtStatus::OK)
        log_printf("[mqtt] %s -> %s\r\n", cmd, at_status_name(st));
    return st == AtStatus::OK;
}

bool mqtt_connect(AtEngine &at, const char *host, uint16_t port, const char *device_id)
{
    char cmd[192], state_topic[64], cmd_topic[64], ota_topic[64], client_id[48];
    mqtt_topic(state_topic, sizeof state_topic, device_id, "state");
    mqtt_topic(cmd_topic, sizeof cmd_topic, device_id, "cmd");
    mqtt_topic(ota_topic, sizeof ota_topic, device_id, "ota");
    strncpy(client_id, "openpane-", sizeof client_id);
    strncat(client_id, device_id, sizeof client_id - strlen(client_id) - 1);

    /* A stale session from before a reconnect makes USERCFG fail; clean it. */
    at.command("AT+MQTTCLEAN=0", 2000);

    if (!mqtt_build_usercfg(cmd, sizeof cmd, client_id, "", "") || !ok(at, cmd, 2000))
        return false;
    /* keepalive 60 s; LWT: broker publishes "offline" (retained) if we vanish */
    if (!mqtt_build_conncfg(cmd, sizeof cmd, 60, state_topic, "offline") || !ok(at, cmd, 2000))
        return false;
    if (!mqtt_build_conn(cmd, sizeof cmd, host, port) || !ok(at, cmd, 10000))
        return false;
    if (!mqtt_build_sub(cmd, sizeof cmd, cmd_topic, 1) || !ok(at, cmd, 5000))
        return false;
    /* Phase 6: firmware update triggers (src/ota/ota.cpp) */
    if (!mqtt_build_sub(cmd, sizeof cmd, ota_topic, 1) || !ok(at, cmd, 5000))
        return false;

    log_printf("[mqtt] connected to %s:%u, listening on %s\r\n", host,
               static_cast<unsigned>(port), cmd_topic);
    return mqtt_publish(at, state_topic, "online", true);
}

bool mqtt_publish(AtEngine &at, const char *topic, const char *payload, bool retain)
{
    char cmd[128];
    size_t len = strlen(payload);
    if (!mqtt_build_pubraw(cmd, sizeof cmd, topic, len, 0, retain))
        return false;

    /* PUBRAW instead of PUB: the payload is sent raw after the '>' prompt,
     * so JSON quotes and commas need no escaping. */
    at.write_raw(reinterpret_cast<const uint8_t *>(cmd), strlen(cmd));
    at.write_raw(reinterpret_cast<const uint8_t *>("\r\n"), 2);
    if (at.wait_prompt(3000) != AtStatus::OK)
        return false;
    at.write_raw(reinterpret_cast<const uint8_t *>(payload), len);

    char line[32];
    if (at.wait_for("+MQTTPUB:", 5000, line, sizeof line) != AtStatus::OK)
        return false;
    return strcmp(line, "+MQTTPUB:OK") == 0;
}

void mqtt_disconnect(AtEngine &at) { at.command("AT+MQTTCLEAN=0", 2000); }
