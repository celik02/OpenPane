#ifndef DRIVERS_GPIO_HPP
#define DRIVERS_GPIO_HPP

/* ---------------------------------------------------------------------------
 * gpio.hpp — tiny register-level GPIO helpers (header-only, all inline).
 *
 * Each pin has 2 bits in MODER (00 input, 01 output, 10 alternate function,
 * 11 analog), 2 bits in PUPDR (00 none, 01 pull-up, 10 pull-down), 2 bits in
 * OSPEEDR, and 4 bits of alternate-function number in AFR[0] (pins 0-7) or
 * AFR[1] (pins 8-15). Reference: RM0390 §7.4.
 *
 * BSRR sets or resets pins atomically (no read-modify-write), so it is safe
 * to use from tasks and ISRs at the same time — prefer it over ODR ^= ….
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include "stm32f4xx.h"

enum class Pull : uint8_t { NONE = 0, UP = 1, DOWN = 2 };

inline void gpio_clock_enable(GPIO_TypeDef *port)
{
    /* GPIOA..GPIOH are 0x400 apart and their enable bits are 0..7 in AHB1ENR. */
    uint32_t index = (reinterpret_cast<uint32_t>(port) - GPIOA_BASE) / 0x400U;
    RCC->AHB1ENR |= (1U << index);
    (void)RCC->AHB1ENR;   /* read back: tiny delay before the port is accessed */
}

inline void gpio_output(GPIO_TypeDef *port, uint8_t pin)
{
    gpio_clock_enable(port);
    port->MODER   = (port->MODER   & ~(3U << (pin * 2))) | (1U << (pin * 2));
    port->OTYPER &= ~(1U << pin);                                   /* push-pull */
    port->OSPEEDR = (port->OSPEEDR & ~(3U << (pin * 2))) | (2U << (pin * 2));  /* fast */
}

inline void gpio_input(GPIO_TypeDef *port, uint8_t pin, Pull pull = Pull::NONE)
{
    gpio_clock_enable(port);
    port->MODER &= ~(3U << (pin * 2));
    port->PUPDR  = (port->PUPDR & ~(3U << (pin * 2))) | (uint32_t(pull) << (pin * 2));
}

inline void gpio_alternate(GPIO_TypeDef *port, uint8_t pin, uint8_t af)
{
    gpio_clock_enable(port);
    port->MODER   = (port->MODER & ~(3U << (pin * 2))) | (2U << (pin * 2));
    port->OSPEEDR = (port->OSPEEDR & ~(3U << (pin * 2))) | (3U << (pin * 2));  /* very high */
    volatile uint32_t &afr = port->AFR[pin >> 3];
    uint32_t shift = (pin & 7U) * 4U;
    afr = (afr & ~(0xFU << shift)) | (uint32_t(af) << shift);
}

inline void gpio_set(GPIO_TypeDef *port, uint8_t pin)   { port->BSRR = (1U << pin); }
inline void gpio_clear(GPIO_TypeDef *port, uint8_t pin) { port->BSRR = (1U << (pin + 16)); }
inline void gpio_write(GPIO_TypeDef *port, uint8_t pin, bool v)
{
    v ? gpio_set(port, pin) : gpio_clear(port, pin);
}
inline bool gpio_read(GPIO_TypeDef *port, uint8_t pin) { return (port->IDR >> pin) & 1U; }

#endif /* DRIVERS_GPIO_HPP */
