/* ---------------------------------------------------------------------------
 * logger.cpp — see logger.hpp.
 * ------------------------------------------------------------------------- */

#include "logger.hpp"
#include "sync.hpp"
#include <stdarg.h>
#include <stdio.h>

static Mutex log_mutex;

void log_printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);

#ifndef DEMO_NO_MUTEX
    LockGuard guard(log_mutex);
#endif
    /* stdout is line-buffered (_isatty() returns 1), so vprintf may hold the
     * text until a '\n'. fflush makes sure the whole line goes out while we
     * still own the mutex. */
    vprintf(fmt, ap);
    fflush(stdout);

    va_end(ap);
}
