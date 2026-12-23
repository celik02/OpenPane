/* ---------------------------------------------------------------------------
 * mqtt_at.cpp — see mqtt_at.hpp.
 * ------------------------------------------------------------------------- */

#include "net/mqtt_at.hpp"
#include "net/esp_at.hpp"
#include <stdio.h>
#include <string.h>

static size_t finish(int n, size_t cap)
{
    return (n > 0 && static_cast<size_t>(n) < cap) ? static_cast<size_t>(n) : 0;
}

size_t mqtt_build_usercfg(char *out, size_t cap, const char *client_id,
                          const char *user, const char *pass)
{
    char id[48], u[48], p[64];
    /* esp_escape returns 0 for an empty input too; treat "" as valid. */
    if ((*client_id && !esp_escape(id, sizeof id, client_id)) ||
        (*user && !esp_escape(u, sizeof u, user)) || (*pass && !esp_escape(p, sizeof p, pass)))
        return 0;
    if (!*client_id) id[0] = '\0';
    if (!*user) u[0] = '\0';
    if (!*pass) p[0] = '\0';
    return finish(snprintf(out, cap, "AT+MQTTUSERCFG=0,1,\"%s\",\"%s\",\"%s\",0,0,\"\"", id, u, p), cap);
}

size_t mqtt_build_conncfg(char *out, size_t cap, uint16_t keepalive_s,
                          const char *lwt_topic, const char *lwt_msg)
{
    /* LWT ("last will"): the BROKER publishes lwt_msg on lwt_topic if the
     * device vanishes without disconnecting — e.g. power loss. Retained, so
     * dashboards see "offline" even if they subscribe later. */
    return finish(snprintf(out, cap, "AT+MQTTCONNCFG=0,%u,0,\"%s\",\"%s\",0,1",
                           static_cast<unsigned>(keepalive_s), lwt_topic, lwt_msg), cap);
}

size_t mqtt_build_conn(char *out, size_t cap, const char *host, uint16_t port)
{
    return finish(snprintf(out, cap, "AT+MQTTCONN=0,\"%s\",%u,0", host,
                           static_cast<unsigned>(port)), cap);
}

size_t mqtt_build_sub(char *out, size_t cap, const char *topic, uint8_t qos)
{
    return finish(snprintf(out, cap, "AT+MQTTSUB=0,\"%s\",%u", topic, qos), cap);
}

size_t mqtt_build_pubraw(char *out, size_t cap, const char *topic, size_t len,
                         uint8_t qos, bool retain)
{
    return finish(snprintf(out, cap, "AT+MQTTPUBRAW=0,\"%s\",%u,%u,%u", topic,
                           static_cast<unsigned>(len), qos, retain ? 1u : 0u), cap);
}

bool mqtt_parse_subrecv(const char *line, MqttMessage *m)
{
    static const char prefix[] = "+MQTTSUBRECV:";
    if (strncmp(line, prefix, sizeof prefix - 1) != 0)
        return false;
    const char *p = line + sizeof prefix - 1;

    /* <link_id>, */
    while (*p >= '0' && *p <= '9')
        ++p;
    if (*p++ != ',' || *p++ != '"')
        return false;

    /* "<topic>", */
    const char *t_end = strchr(p, '"');
    if (!t_end)
        return false;
    size_t tlen = static_cast<size_t>(t_end - p);
    if (tlen >= sizeof m->topic)
        return false;
    memcpy(m->topic, p, tlen);
    m->topic[tlen] = '\0';
    p = t_end + 1;
    if (*p++ != ',')
        return false;

    /* <len>, */
    size_t len = 0;
    if (*p < '0' || *p > '9')
        return false;
    while (*p >= '0' && *p <= '9')
        len = len * 10 + static_cast<size_t>(*p++ - '0');
    if (*p++ != ',')
        return false;

    /* <data> — exactly len bytes (may contain commas or quotes) */
    size_t avail = strlen(p);
    size_t take  = len < avail ? len : avail;
    if (take >= sizeof m->payload)
        take = sizeof m->payload - 1;
    memcpy(m->payload, p, take);
    m->payload[take] = '\0';
    m->payload_len   = len;
    return true;
}

bool mqtt_is_disconnected_urc(const char *line)
{
    return strncmp(line, "+MQTTDISCONNECTED:", 18) == 0;
}

size_t mqtt_topic(char *out, size_t cap, const char *device, const char *leaf)
{
    return finish(snprintf(out, cap, "openpane/%s/%s", device, leaf), cap);
}
