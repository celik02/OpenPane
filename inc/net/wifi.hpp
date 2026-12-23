#ifndef NET_WIFI_HPP
#define NET_WIFI_HPP

/* ---------------------------------------------------------------------------
 * wifi.hpp — WiFi status shared between the net task (writer) and anyone
 * else (readers: display status bar, LED task, MQTT later).
 *
 * The net task is the ONLY code that talks to the ESP8266. Other tasks never
 * send AT commands; they read this snapshot (mutex-protected inside).
 * ------------------------------------------------------------------------- */

#include <stdint.h>

enum class WifiState : uint8_t {
    OFF,          /* module not initialised yet                       */
    RESETTING,    /* hard reset + basic AT setup                      */
    JOINING,      /* AT+CWJAP in progress                             */
    CONNECTED,    /* joined and has an IP address                     */
    BACKOFF,      /* last attempt failed; waiting before the next one */
};

struct WifiStatus {
    WifiState state;
    char      ip[16];          /* dotted quad, "" if none                 */
    uint32_t  ping_ms;         /* last successful ping to 8.8.8.8         */
    uint32_t  connects;        /* successful joins since boot             */
    uint32_t  failures;        /* failed joins since boot                 */
    uint32_t  connected_since; /* kernel_ticks() at the last join         */
};

bool        wifi_is_connected(void);
WifiStatus  wifi_status(void);            /* copy taken under the mutex   */
const char *wifi_state_name(WifiState s);

/* True while the MQTT session is established (Phase 5). */
bool        mqtt_is_up(void);

/* Net task entry point; create with ≥ 768 words of stack. */
void net_task(void *);

#endif /* NET_WIFI_HPP */
