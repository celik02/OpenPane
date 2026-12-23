#ifndef LOGGER_HPP
#define LOGGER_HPP

/* ---------------------------------------------------------------------------
 * logger.hpp — thread-safe printf for tasks.
 *
 * printf() from several tasks at once interleaves characters, because a
 * 40-character line takes ~3.5 ms at 115200 baud and the scheduler switches
 * tasks every 1 ms. log_printf() wraps the call in a Mutex so each line
 * comes out whole.
 *
 * Phase 1 validation ("garbled without mutex, clean with mutex"):
 *   make clean && make DEMO_NO_MUTEX=1   → logger skips the mutex
 *   make clean && make                   → normal, clean output
 *
 * Task context only — never call from an ISR (it may block).
 * ------------------------------------------------------------------------- */

void log_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif /* LOGGER_HPP */
