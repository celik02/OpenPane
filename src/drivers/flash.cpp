/* ---------------------------------------------------------------------------
 * flash.cpp — see flash.hpp. Reference: RM0390 §3.6 "Flash memory
 * operations" (erase and program sequences), §3.8 "Flash interface
 * registers".
 *
 * Every operation follows the same pattern:
 *
 *   1. unlock CR   (two magic keys into KEYR, in this order)
 *   2. wait !BSY, clear stale error flags in SR
 *   3. set the operation bits in CR (+ PSIZE = x32, valid at 2.7–3.6 V)
 *   4. start it   (STRT for erase, a word store for program)
 *   5. wait !BSY, check the error flags
 *   6. clear the operation bit, lock CR again
 * ------------------------------------------------------------------------- */

#include "drivers/flash.hpp"
#include "stm32f4xx.h"

static constexpr uint32_t KEY1 = 0x45670123u;   /* RM0390 §3.7.2 */
static constexpr uint32_t KEY2 = 0xCDEF89ABu;

static constexpr uint32_t SR_ERRORS = FLASH_SR_OPERR | FLASH_SR_WRPERR | FLASH_SR_PGAERR |
                                      FLASH_SR_PGPERR | FLASH_SR_PGSERR | FLASH_SR_RDERR;

static constexpr uint32_t PSIZE_X32 = FLASH_CR_PSIZE_1;   /* PSIZE = 10 */

static void unlock(void)
{
    if (FLASH->CR & FLASH_CR_LOCK) {
        FLASH->KEYR = KEY1;
        FLASH->KEYR = KEY2;   /* a wrong key locks CR until the next reset */
    }
}

static void lock(void) { FLASH->CR |= FLASH_CR_LOCK; }

static void wait_idle(void)
{
    while (FLASH->SR & FLASH_SR_BSY) {}
}

/* The ART accelerator caches flash contents. After an erase, the data
 * cache may still hold the OLD bytes of the erased area, and the
 * instruction cache may hold old code (the bootloader overwrites slot A
 * and then jumps into it). RM0390 §3.5.2: a cache may only be reset while
 * it is disabled. */
static void flush_caches(void)
{
    uint32_t acr = FLASH->ACR;
    FLASH->ACR = acr & ~(FLASH_ACR_DCEN | FLASH_ACR_ICEN);
    FLASH->ACR = (acr & ~(FLASH_ACR_DCEN | FLASH_ACR_ICEN)) | FLASH_ACR_DCRST | FLASH_ACR_ICRST;
    FLASH->ACR = acr & ~(FLASH_ACR_DCRST | FLASH_ACR_ICRST);   /* restore enables */
}

bool FlashIoStm32::erase_sector(uint8_t sector)
{
    if (sector < 2 || sector > 7)
        return false;            /* bootloader sectors are never erased */

    unlock();
    wait_idle();
    FLASH->SR = SR_ERRORS;       /* error flags are cleared by writing 1 */

    FLASH->CR = PSIZE_X32 | FLASH_CR_SER | (static_cast<uint32_t>(sector) << FLASH_CR_SNB_Pos);
    FLASH->CR |= FLASH_CR_STRT;
    wait_idle();                 /* CPU stalls here for up to a few seconds */

    last_error_ = FLASH->SR & SR_ERRORS;
    FLASH->CR &= ~(FLASH_CR_SER | FLASH_CR_SNB);
    lock();
    flush_caches();
    return last_error_ == 0;
}

bool FlashIoStm32::program_word(uint32_t addr, uint32_t value)
{
    if ((addr & 3u) || addr < 0x08008000u || addr >= 0x08080000u)
        return false;            /* misaligned, bootloader area, or outside flash */

    volatile uint32_t *p = reinterpret_cast<volatile uint32_t *>(addr);
    if (*p != 0xFFFFFFFFu)
        return false;            /* NOR flash can only clear bits: erase first */

    unlock();
    wait_idle();
    FLASH->SR = SR_ERRORS;

    FLASH->CR = PSIZE_X32 | FLASH_CR_PG;
    *p = value;                  /* the store itself starts programming */
    __DSB();
    wait_idle();

    last_error_ = FLASH->SR & SR_ERRORS;
    FLASH->CR &= ~FLASH_CR_PG;
    lock();
    flush_caches();              /* the data cache may still hold 0xFFFFFFFF */
    return last_error_ == 0 && *p == value;   /* read back to be sure */
}
