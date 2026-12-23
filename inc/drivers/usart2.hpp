#ifndef DRIVERS_USART2_HPP
#define DRIVERS_USART2_HPP

/* ---------------------------------------------------------------------------
 * usart2.hpp — debug console on USART2 (PA2 TX / PA3 RX, AF7), which the
 * NUCLEO routes to the ST-LINK virtual COM port. Polled TX only.
 *
 * printf() ends up here: newlib → _write() → __io_putchar() → usart2_putc().
 * ------------------------------------------------------------------------- */

#include <stdint.h>

void usart2_init(uint32_t baud);
void usart2_putc(char c);

#endif /* DRIVERS_USART2_HPP */
