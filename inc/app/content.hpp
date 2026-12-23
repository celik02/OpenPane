#ifndef APP_CONTENT_HPP
#define APP_CONTENT_HPP

/* ---------------------------------------------------------------------------
 * content.hpp — ContentModel: everything the screens show that comes from
 * the network. Written by net_task, read by app_task / the display Scene.
 *
 *   net_task ──content_set_weather()──► [ContentModel + mutex]
 *                         └── signals sem_content_ready ──► app_task wakes
 *
 * Readers take a full copy (content_snapshot) so they never hold the mutex
 * while drawing.
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include "weather.hpp"

struct ContentModel {
    WeatherData weather;
    uint32_t    weather_tick;     /* kernel_ticks() of the last good fetch */
    uint32_t    fetches_ok;
    uint32_t    fetches_failed;
    char        last_error[48];   /* "" when the last fetch succeeded      */
};

void         content_set_weather(const WeatherData &w);
void         content_set_error(const char *msg);
ContentModel content_snapshot(void);

/* Blocks until the content changed (or timeout). Returns false on timeout. */
bool         content_wait_changed(uint32_t timeout_ms);

#endif /* APP_CONTENT_HPP */
