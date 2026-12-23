/* ---------------------------------------------------------------------------
 * iwdg.cpp — see iwdg.hpp. Key values: RM0390 §20.4.1 (IWDG_KR).
 * ------------------------------------------------------------------------- */

#include "drivers/iwdg.hpp"
#include "stm32f4xx.h"

static constexpr uint32_t KEY_ENABLE = 0xCCCCu;   /* start the watchdog (also starts LSI) */
static constexpr uint32_t KEY_ACCESS = 0x5555u;   /* unlock PR and RLR                    */
static constexpr uint32_t KEY_RELOAD = 0xAAAAu;   /* "I'm alive": reload the counter       */

bool iwdg_caused_last_reset(void)
{
    bool iwdg = (RCC->CSR & RCC_CSR_IWDGRSTF) != 0;
    RCC->CSR |= RCC_CSR_RMVF;                      /* clear all reset flags for next time */
    return iwdg;
}

void iwdg_start(void)
{
    DBGMCU->APB1FZ |= DBGMCU_APB1_FZ_DBG_IWDG_STOP;   /* freeze on debugger halt */

    IWDG->KR = KEY_ENABLE;
    IWDG->KR = KEY_ACCESS;
    IWDG->PR  = 6;                                  /* prescaler /256 */
    IWDG->RLR = 4095;                               /* max: ~32.8 s   */
    while (IWDG->SR & (IWDG_SR_PVU | IWDG_SR_RVU)) {}   /* values reach the LSI domain */
    IWDG->KR = KEY_RELOAD;
}

void iwdg_kick(void) { IWDG->KR = KEY_RELOAD; }
