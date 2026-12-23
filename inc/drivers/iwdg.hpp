#ifndef DRIVERS_IWDG_HPP
#define DRIVERS_IWDG_HPP

/* ---------------------------------------------------------------------------
 * iwdg.hpp — independent watchdog (RM0390 §20).
 *
 * The IWDG runs from the 32 kHz LSI oscillator, independent of the main
 * clock. Once started it can NOT be stopped (only a reset does that). If
 * nobody writes the reload key within the timeout, it resets the MCU.
 *
 *   LSI 32 kHz / 256 = 125 Hz  →  reload 4095  →  ~32.8 s timeout
 *
 * 32 s is long on purpose: a flash sector erase stalls the CPU for up to
 * 4 s, and the e-paper refresh blocks a task for ~26 s (but not the
 * kicker, the status task, which runs every second).
 *
 * It is frozen while a debugger halts the core (DBGMCU), so breakpoints
 * do not cause resets.
 * ------------------------------------------------------------------------- */

void iwdg_start(void);
void iwdg_kick(void);
bool iwdg_caused_last_reset(void);   /* read once at boot, before iwdg_start */

#endif /* DRIVERS_IWDG_HPP */
