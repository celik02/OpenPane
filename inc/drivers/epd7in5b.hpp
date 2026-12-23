#ifndef DRIVERS_EPD7IN5B_HPP
#define DRIVERS_EPD7IN5B_HPP

/* ---------------------------------------------------------------------------
 * epd7in5b.hpp — Waveshare 7.5" e-Paper HAT (B) V2, 800×480, black/white/red.
 * Controller: UC8179-class. Sequence follows Waveshare's EPD_7in5b_V2.c
 * reference driver; confirm against the V2 specification PDF.
 *
 * Wiring (NUCLEO-F446RE ↔ HAT):
 *
 *   HAT pin   MCU pin   Direction   Meaning
 *   VCC       3V3       —           3.3 V supply
 *   GND       GND       —
 *   DIN       PB15      out         SPI2 MOSI (AF5)
 *   CLK       PB13      out         SPI2 SCK  (AF5)
 *   CS        PB12      out         chip select, active LOW
 *   DC        PB1       out         0 = command byte, 1 = data byte
 *   RST       PB2       out         reset, active LOW
 *   BUSY      PB14      in          LOW while the controller is busy
 *   PWR       PB10      out         HIGH = panel power on (newer HAT revs)
 *
 * All functions are blocking from the caller's point of view but *sleep*
 * (task_delay / semaphore) rather than spin, so they must be called from a
 * task, after scheduler_start().
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include "graphics.hpp"

/* Power on, hardware reset and send the init sequence. Must be called again
 * after epd_sleep() (deep sleep can only be left via reset). */
bool epd_init(void);

/* Start sending one plane: issues 0x10 (BW) or 0x13 (red) and leaves CS low
 * and DC high so the following DMA bytes are taken as image data. */
void epd_begin_plane(Plane p);
/* Queue one band (DMA). Returns at once; call epd_wait_data() before
 * touching `data` again or before starting the next band. */
void epd_send_data_dma(const uint8_t *data, uint16_t len);
void epd_wait_data(void);
void epd_end_plane(void);

/* Display refresh (0x12). Takes ~15-26 s for this panel; sleeps meanwhile.
 * Returns false if BUSY never released (timeout). */
bool epd_refresh(void);

/* Deep sleep: lowest power, the image stays on screen without power. */
void epd_sleep(void);

#endif /* DRIVERS_EPD7IN5B_HPP */
