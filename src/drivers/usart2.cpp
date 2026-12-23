/* ---------------------------------------------------------------------------
 * usart2.cpp — console UART. Reference: RM0390 §25 (USART), §7 (GPIO).
 * ------------------------------------------------------------------------- */

#include "drivers/usart2.hpp"
#include "drivers/clock.hpp"
#include "stm32f4xx.h"

void usart2_init(uint32_t baud)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;
    RCC->APB1ENR |= RCC_APB1ENR_USART2EN;

    /* PA2 = TX, PA3 = RX → alternate function 7 (USART1..3). Each pin has a
     * 4-bit field in AFR[0] (pins 0-7) and a 2-bit mode field in MODER. */
    GPIOA->AFR[0] = (GPIOA->AFR[0] & ~((0xFU << (2 * 4)) | (0xFU << (3 * 4))))
                  | (7U << (2 * 4)) | (7U << (3 * 4));
    GPIOA->MODER  = (GPIOA->MODER & ~((3U << (2 * 2)) | (3U << (3 * 2))))
                  | (2U << (2 * 2)) | (2U << (3 * 2));   /* 10 = alternate function */

    /* Baud rate with 16× oversampling: USARTDIV = f_pclk / baud, and BRR holds
     * USARTDIV in 12.4 fixed point — which is numerically just
     * round(f_pclk / baud). At 42 MHz / 115200 → 364.6 → 365 (0x16D),
     * giving 115068 baud, 0.11 % error. Adding baud/2 rounds to nearest. */
    uint32_t pclk = clock_pclk1_hz();
    USART2->CR1 = 0;
    USART2->BRR = (pclk + baud / 2U) / baud;
    USART2->CR1 = USART_CR1_TE | USART_CR1_RE | USART_CR1_UE;   /* 8N1 */
}

void usart2_putc(char c)
{
    /* TXE = transmit data register empty: the previous byte moved to the
     * shift register, so DR can take the next one. */
    while (!(USART2->SR & USART_SR_TXE)) {}
    USART2->DR = static_cast<uint8_t>(c);
}
