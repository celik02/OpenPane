#ifndef DRIVERS_SPI2_HPP
#define DRIVERS_SPI2_HPP

/* ---------------------------------------------------------------------------
 * spi2.hpp — SPI2 master, transmit-only, with optional DMA.
 *
 *   PB13  SCK   AF5
 *   PB15  MOSI  AF5
 *   (no MISO: the e-paper panel is write-only)
 *
 * Why SPI2 and not SPI1? SPI1's SCK on PA5 is wired to the green LED LD2 on
 * the NUCLEO board. SPI2 is free on the morpho header.
 *
 * DMA: SPI2_TX is served by DMA1 Stream 4, Channel 0 (RM0390 Table 28).
 *
 * Usage
 *   spi2_init();
 *   spi2_write_byte(0x12);                 // polling, for short commands
 *   spi2_write_dma(buf, len);              // returns immediately
 *   spi2_dma_wait();                       // task blocks (no CPU) until done
 *
 * Chip select is NOT handled here (the display driver owns its CS pin).
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include <stddef.h>

void spi2_init(void);

/* Polling transfer: send one byte, return after it has fully left the
 * shift register (so CS / DC may change right after). */
void spi2_write_byte(uint8_t b);
void spi2_write(const uint8_t *data, size_t len);

/* DMA transfer: start sending `len` (≤ 65535) bytes from `data` and return
 * immediately. `data` must stay valid until spi2_dma_wait() returns. */
void spi2_write_dma(const uint8_t *data, uint16_t len);

/* Block the calling task until the DMA transfer has completed *and* the
 * last byte has left the SPI shift register. */
void spi2_dma_wait(void);

#endif /* DRIVERS_SPI2_HPP */
