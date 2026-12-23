#ifndef DRIVERS_USART1_HPP
#define DRIVERS_USART1_HPP

/* ---------------------------------------------------------------------------
 * usart1.hpp — UART link to the ESP8266.
 *
 *   PA9   USART1_TX  AF7   → ESP8266 RX
 *   PA10  USART1_RX  AF7   ← ESP8266 TX
 *
 * RX: interrupt per byte → lock-free ring buffer → semaphore wakes the
 *     reader. Nothing is lost while the net task is busy, up to the ring
 *     size (2 KB ≈ 180 ms of continuous data at 115200 baud).
 * TX: DMA2 Stream 7 Channel 4 (USART1_TX, RM0390 Table 29). The caller
 *     blocks on a semaphore until the last byte has been shifted out.
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include <stddef.h>

void usart1_init(uint32_t baud);

/* Send `len` bytes; returns when they are all on the wire. Task context. */
void usart1_write(const uint8_t *data, size_t len);

/* Next received byte, or -1 if nothing arrives within timeout_ms.
 * timeout_ms = 0 polls without blocking. Task context. */
int  usart1_read_byte(uint32_t timeout_ms);

/* Discard everything in the RX buffer. */
void usart1_flush_rx(void);

/* Bytes dropped because the ring buffer was full, and hardware overruns
 * (a byte arrived before the previous one was read from DR). */
uint32_t usart1_rx_dropped(void);
uint32_t usart1_rx_overruns(void);

#endif /* DRIVERS_USART1_HPP */
