/* ---------------------------------------------------------------------------
 * net_task.cpp — owns the ESP8266.
 *   Phase 3: join WiFi and stay joined.
 *   Phase 4: while connected, GET the weather every WEATHER_REFRESH_MS and
 *            publish it to the ContentModel.
 *
 * State machine:
 *
 *          ┌───────────┐  reset ok   ┌─────────┐  CWJAP ok  ┌───────────┐
 *   boot ─►│ RESETTING │────────────►│ JOINING │───────────►│ CONNECTED │
 *          └───────────┘             └─────────┘            └───────────┘
 *             ▲    │ fail                 │ fail                  │ WIFI DISCONNECT
 *             │    ▼                      ▼                       │ or CIPSTATUS=5
 *             │  ┌─────────┐  wait backoff.next()                 │
 *             └──┤ BACKOFF │◄─────────────────────────────────────┘
 *    3 failures  └─────────┘──► JOINING (otherwise)
 *    in a row
 *
 * Backoff doubles from 2 s up to 2 min, with ±20 % jitter. After 3 failed
 * joins in a row we also hard-reset the module, in case it is wedged.
 * ------------------------------------------------------------------------- */

#include "net/wifi.hpp"
#include "net/esp8266.hpp"
#include "net/esp_at.hpp"
#include "net/http_client.hpp"
#include "app/content.hpp"
#include "weather.hpp"
#include "backoff.hpp"
#include "logger.hpp"
#include "rtos.hpp"
#include "sync.hpp"
#include <stdio.h>
#include <string.h>

#if __has_include("secrets.h")
#include "secrets.h"
#else
#warning "inc/secrets.h not found — using inc/secrets.example.h (copy and edit it)"
#include "secrets.example.h"
#endif

#ifndef WEATHER_REFRESH_MS
#define WEATHER_REFRESH_MS (10U * 60U * 1000U)   /* OWM updates ~every 10 min */
#endif
static constexpr const char *WEATHER_HOST = "api.openweathermap.org";

/* ---- Shared status -------------------------------------------------------*/

static Mutex      status_mutex;
static WifiStatus status = {WifiState::OFF, "", 0, 0, 0, 0};

static void set_state(WifiState s)
{
    LockGuard g(status_mutex);
    status.state = s;
    if (s != WifiState::CONNECTED)
        status.ip[0] = '\0';
}

bool wifi_is_connected(void)
{
    LockGuard g(status_mutex);
    return status.state == WifiState::CONNECTED;
}

WifiStatus wifi_status(void)
{
    LockGuard g(status_mutex);
    return status;
}

const char *wifi_state_name(WifiState s)
{
    switch (s) {
    case WifiState::OFF:       return "off";
    case WifiState::RESETTING: return "resetting";
    case WifiState::JOINING:   return "joining";
    case WifiState::CONNECTED: return "connected";
    case WifiState::BACKOFF:   return "backoff";
    }
    return "?";
}

/* ---- AT helpers ----------------------------------------------------------*/

static Esp8266Transport transport;
static AtEngine         at(transport);
static volatile bool    link_lost = false;

/* Unsolicited lines: we only care about losing the AP here. */
static void on_urc(const char *line, AtLine kind, void *)
{
    if (kind == AtLine::WIFI_DISCONNECT) {
        link_lost = true;
        log_printf("[net] URC: %s\r\n", line);
    }
}

/* Send a command, retrying a few times if the module says "busy". */
static AtStatus cmd(const char *c, uint32_t timeout_ms,
                    AtEngine::LineHandler h = nullptr, void *ctx = nullptr)
{
    AtStatus st = AtStatus::BUSY;
    for (int attempt = 0; attempt < 3 && st == AtStatus::BUSY; ++attempt) {
        st = at.command(c, timeout_ms, h, ctx);
        if (st == AtStatus::BUSY)
            task_delay(500);
    }
    if (st != AtStatus::OK)
        log_printf("[net] %s -> %s\r\n", c, at_status_name(st));
    return st;
}

static bool module_reset(void)
{
    set_state(WifiState::RESETTING);
    esp8266_hard_reset();
    if (at.wait_for("ready", 5000) != AtStatus::OK)
        log_printf("[net] no 'ready' after reset (continuing anyway)\r\n");
    at.flush_input();

    /* AT may need a couple of tries right after boot. */
    bool alive = false;
    for (int i = 0; i < 5 && !alive; ++i)
        alive = at.command("AT", 500) == AtStatus::OK;
    if (!alive) {
        log_printf("[net] module not answering AT — check wiring/power/baud\r\n");
        return false;
    }
    return cmd("ATE0", 1000) == AtStatus::OK            /* no echo                    */
        && cmd("AT+CWMODE=1", 2000) == AtStatus::OK     /* station mode               */
        && cmd("AT+CWAUTOCONN=0", 2000) == AtStatus::OK  /* we decide when to join   */
        && cmd("AT+CIPMUX=0", 2000) == AtStatus::OK;     /* one TCP link at a time  */
}

static void collect_ip(const char *line, AtLine, void *ctx)
{
    esp_parse_cifsr_ip(line, static_cast<char *>(ctx), 16);
}

static void collect_ping(const char *line, AtLine, void *ctx)
{
    esp_parse_ping_ms(line, static_cast<uint32_t *>(ctx));
}

static void collect_cwjap_err(const char *line, AtLine, void *ctx)
{
    esp_parse_cwjap_error(line, static_cast<int *>(ctx));
}

static void collect_domain(const char *line, AtLine, void *ctx)
{
    esp_parse_cipdomain(line, static_cast<char *>(ctx), 16);
}

static void collect_status(const char *line, AtLine, void *ctx)
{
    esp_parse_cipstatus(line, static_cast<int *>(ctx));
}

static bool join(void)
{
    set_state(WifiState::JOINING);
    char c[192];
    if (!esp_build_cwjap(c, sizeof c, WIFI_SSID, WIFI_PASSWORD)) {
        log_printf("[net] SSID/password too long\r\n");
        return false;
    }
    log_printf("[net] joining \"%s\"...\r\n", WIFI_SSID);

    int err = 0;
    if (cmd(c, 20000, collect_cwjap_err, &err) != AtStatus::OK) {
        if (err)
            log_printf("[net] join failed: %s\r\n", esp_cwjap_error_name(err));
        return false;
    }

    char ip[16] = "";
    cmd("AT+CIFSR", 3000, collect_ip, ip);

    /* Phase 3 validation: reach the internet (ping) and resolve a name. */
    uint32_t ping = 0;
    if (cmd("AT+PING=\"8.8.8.8\"", 5000, collect_ping, &ping) == AtStatus::OK)
        log_printf("[net] ping 8.8.8.8: %lu ms\r\n", ping);
    char resolved[16] = "";
    if (cmd("AT+CIPDOMAIN=\"example.com\"", 5000, collect_domain, resolved) == AtStatus::OK)
        log_printf("[net] DNS example.com -> %s\r\n", resolved);

    {
        LockGuard g(status_mutex);
        status.state = WifiState::CONNECTED;
        strncpy(status.ip, ip, sizeof status.ip - 1);
        status.ip[sizeof status.ip - 1] = '\0';
        status.ping_ms         = ping;
        status.connects        = status.connects + 1;
        status.connected_since = kernel_ticks();
    }
    log_printf("[net] connected, IP %s\r\n", ip[0] ? ip : "?");
    return true;
}

/* Returns false once the link is gone. */
static bool still_connected(void)
{
    if (link_lost)
        return false;
    int st = -1;
    if (cmd("AT+CIPSTATUS", 2000, collect_status, &st) != AtStatus::OK)
        return false;          /* module not answering → treat as lost */
    return st != 5;            /* 5 = station not connected to an AP   */
}

/* ---- Weather (Phase 4) ---------------------------------------------------*/

static char http_body[2048];   /* OWM replies are ~500-700 bytes */

static void fetch_weather(void)
{
    char path[192];
    if (!weather_owm_path(path, sizeof path, WEATHER_CITY, OWM_API_KEY)) {
        content_set_error("weather path too long");
        return;
    }

    HttpResponse resp(http_body, sizeof http_body);
    uint32_t  t0  = kernel_ticks();
    HttpError err = http_get(at, WEATHER_HOST, 80, path, resp, 15000);
    log_printf("[net] GET %s -> %s, HTTP %d, %u bytes, %lu ms\r\n", WEATHER_HOST,
               http_error_name(err), resp.status(), static_cast<unsigned>(resp.body_len()),
               kernel_ticks() - t0);

    if (err != HttpError::NONE) {
        content_set_error(http_error_name(err));
        return;
    }
    /* Phase 4 Layer 1 validation: show the raw JSON (first 300 chars). */
    log_printf("[net] body: %.300s\r\n", resp.body());

    if (resp.status() != 200) {
        char msg[32];
        snprintf(msg, sizeof msg, "weather HTTP %d", resp.status());   /* 401 = bad API key */
        content_set_error(msg);
        return;
    }

    WeatherData w;
    if (!weather_parse_owm(resp.body(), &w)) {
        content_set_error("weather JSON parse failed");
        return;
    }
    char t[12];
    log_printf("[net] %s: %s C, %ld%%, %s\r\n", w.city, format_c10(t, sizeof t, w.temp_c10),
               static_cast<long>(w.humidity), w.description);
    content_set_weather(w);
}

/* ---- Task ----------------------------------------------------------------*/

void net_task(void *)
{
    esp8266_hw_init();
    at.set_urc_handler(on_urc, nullptr);

    Backoff backoff(2000, 120000, 20, kernel_ticks() | 1);
    int     fails_in_row = 0;
    bool    need_reset   = true;

    while (true) {
        if (need_reset) {
            if (!module_reset()) {
                set_state(WifiState::BACKOFF);
                task_delay(backoff.next());
                continue;
            }
            need_reset = false;
        }

        link_lost = false;
        if (join()) {
            backoff.reset();
            fails_in_row = 0;

            /* Connected: fetch weather when due, otherwise check the link
             * every 10 s and handle URCs meanwhile. */
            uint32_t next_fetch = kernel_ticks();     /* fetch right away */
            while (true) {
                if (tick_reached(kernel_ticks(), next_fetch)) {
                    fetch_weather();
                    next_fetch = kernel_ticks() + WEATHER_REFRESH_MS;
                }
                at.poll(10000);
                if (!still_connected())
                    break;
            }
            log_printf("[net] link lost\r\n");
        } else {
            LockGuard g(status_mutex);
            status.failures = status.failures + 1;
        }

        if (++fails_in_row >= 3) {
            need_reset   = true;
            fails_in_row = 0;
        }
        set_state(WifiState::BACKOFF);
        uint32_t wait = backoff.next();
        log_printf("[net] retry in %lu ms\r\n", wait);
        task_delay(wait);
    }
}
