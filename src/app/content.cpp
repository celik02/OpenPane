/* ---------------------------------------------------------------------------
 * content.cpp — see content.hpp.
 * ------------------------------------------------------------------------- */

#include "app/content.hpp"
#include "rtos.hpp"
#include "sync.hpp"
#include <string.h>

static Mutex        content_mutex;
static ContentModel content;
static Semaphore    sem_content_ready(0, 1);   /* binary: many updates → one wake */

void content_set_weather(const WeatherData &w)
{
    {
        LockGuard g(content_mutex);
        content.weather       = w;
        content.weather_tick  = kernel_ticks();
        content.fetches_ok    = content.fetches_ok + 1;
        content.last_error[0] = '\0';
    }
    sem_content_ready.signal();
}

void content_set_error(const char *msg)
{
    {
        LockGuard g(content_mutex);
        strncpy(content.last_error, msg, sizeof content.last_error - 1);
        content.last_error[sizeof content.last_error - 1] = '\0';
        content.fetches_failed = content.fetches_failed + 1;
    }
    sem_content_ready.signal();
}

ContentModel content_snapshot(void)
{
    LockGuard g(content_mutex);
    return content;
}

bool content_wait_changed(uint32_t timeout_ms) { return sem_content_ready.wait(timeout_ms); }
