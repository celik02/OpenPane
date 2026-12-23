/* ---------------------------------------------------------------------------
 * clock.cpp — PLL configuration. Reference: RM0390 §6 (RCC), §3.4 (flash
 * wait states), DS10693 (max bus frequencies).
 * ------------------------------------------------------------------------- */

#include "drivers/clock.hpp"
#include "stm32f4xx.h"

extern "C" const uint8_t AHBPrescTable[16];  /* defined in system_stm32f4xx.c */
extern "C" const uint8_t APBPrescTable[8];

void clock_init_84mhz(void)
{
    /* 1. Make sure HSI is on and stable (it is after reset, but be explicit). */
    RCC->CR |= RCC_CR_HSION;
    while (!(RCC->CR & RCC_CR_HSIRDY)) {}

    /* 2. Power interface clock + voltage scale. Scale 3 supports up to
     *    120 MHz, which covers 84 MHz and saves a little power. */
    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    PWR->CR = (PWR->CR & ~PWR_CR_VOS) | PWR_CR_VOS_0;   /* VOS = 01 → scale 3 */

    /* 3. Flash wait states BEFORE raising the clock. At 3.3 V, 84 MHz needs
     *    2 WS (RM0390 Table 5: 60 < HCLK ≤ 90 MHz). Running faster than the
     *    flash can deliver gives random hard faults. Enable the prefetch
     *    buffer and instruction/data caches (ART accelerator) as well. */
    FLASH->ACR = FLASH_ACR_LATENCY_2WS | FLASH_ACR_PRFTEN | FLASH_ACR_ICEN | FLASH_ACR_DCEN;
    while ((FLASH->ACR & FLASH_ACR_LATENCY) != FLASH_ACR_LATENCY_2WS) {}

    /* 4. Bus prescalers BEFORE switching: APB1 must never exceed 45 MHz. */
    RCC->CFGR = (RCC->CFGR & ~(RCC_CFGR_HPRE | RCC_CFGR_PPRE1 | RCC_CFGR_PPRE2))
              | RCC_CFGR_HPRE_DIV1
              | RCC_CFGR_PPRE1_DIV2
              | RCC_CFGR_PPRE2_DIV1;

    /* 5. Configure the main PLL (it must be off while its config changes).
     *    PLLP field encoding: 00=/2, 01=/4, 10=/6, 11=/8 → /4 is 01. */
    RCC->CR &= ~RCC_CR_PLLON;
    while (RCC->CR & RCC_CR_PLLRDY) {}

    RCC->PLLCFGR = (16U  << RCC_PLLCFGR_PLLM_Pos)
                 | (336U << RCC_PLLCFGR_PLLN_Pos)
                 | (1U   << RCC_PLLCFGR_PLLP_Pos)        /* /4 */
                 | (7U   << RCC_PLLCFGR_PLLQ_Pos)
                 | (2U   << RCC_PLLCFGR_PLLR_Pos)        /* unused, must be ≥ 2 */
                 | RCC_PLLCFGR_PLLSRC_HSI;

    RCC->CR |= RCC_CR_PLLON;
    while (!(RCC->CR & RCC_CR_PLLRDY)) {}

    /* 6. Switch SYSCLK to the PLL and wait until the hardware confirms. */
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | RCC_CFGR_SW_PLL;
    while ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL) {}

    /* 7. Recompute the CMSIS SystemCoreClock variable from the registers.
     *    SysTick_Config() and every baud-rate calculation read it. */
    SystemCoreClockUpdate();
}

uint32_t clock_hclk_hz(void)
{
    return SystemCoreClock;   /* SystemCoreClock already is HCLK */
}

uint32_t clock_pclk1_hz(void)
{
    uint32_t ppre1 = (RCC->CFGR & RCC_CFGR_PPRE1) >> RCC_CFGR_PPRE1_Pos;
    return SystemCoreClock >> APBPrescTable[ppre1];
}

uint32_t clock_pclk2_hz(void)
{
    uint32_t ppre2 = (RCC->CFGR & RCC_CFGR_PPRE2) >> RCC_CFGR_PPRE2_Pos;
    return SystemCoreClock >> APBPrescTable[ppre2];
}
