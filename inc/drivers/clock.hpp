#ifndef DRIVERS_CLOCK_HPP
#define DRIVERS_CLOCK_HPP

/* ---------------------------------------------------------------------------
 * clock.hpp — system clock tree setup (register level, no HAL).
 *
 * After reset the STM32F446 runs from the 16 MHz internal RC (HSI).
 * clock_init_84mhz() switches SYSCLK to the PLL:
 *
 *   HSI 16 MHz ──/M=16──► 1 MHz ──×N=336──► VCO 336 MHz ──/P=4──► 84 MHz SYSCLK
 *                                                     └──/Q=7──► 48 MHz (USB/SDIO)
 *
 *   AHB  (HCLK)  = 84 MHz   (/1)  core, SysTick, DMA, GPIO
 *   APB1 (PCLK1) = 42 MHz   (/2)  max 45 MHz: USART2, SPI2, I2C1, TIM2-7
 *   APB2 (PCLK2) = 84 MHz   (/1)  max 90 MHz: USART1, SPI1, ADC
 *
 * Why HSI and not HSE? On the NUCLEO-F446RE the 8 MHz HSE comes from the
 * ST-LINK's MCO output only if solder bridges are set a certain way. HSI
 * always works. Its ±1 % accuracy is fine for UART at 115200.
 * ------------------------------------------------------------------------- */

#include <stdint.h>

void     clock_init_84mhz(void);
uint32_t clock_hclk_hz(void);
uint32_t clock_pclk1_hz(void);
uint32_t clock_pclk2_hz(void);

#endif /* DRIVERS_CLOCK_HPP */
