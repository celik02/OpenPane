#ifndef DRIVERS_FLASH_HPP
#define DRIVERS_FLASH_HPP

/* ---------------------------------------------------------------------------
 * flash.hpp — internal flash erase/program (RM0390 §3.5–3.6).
 *
 * Implements the FlashIo interface from lib/ota/flash_io.hpp, so the same
 * OtaWriter / boot_decide code that the host tests run against FakeFlash
 * runs against real flash here.
 *
 * No RTOS dependency: the bootloader uses this file too.
 *
 * IMPORTANT — the CPU stalls while flash is busy. The F446 has a single
 * flash bank, and code runs from that bank, so every instruction fetch
 * (including interrupt handlers) waits until an erase finishes:
 *
 *     erase 16 KB sector   ~0.25 s     erase 128 KB sector   ~1–2 s (max 4 s)
 *     program one word     ~16 µs
 *
 * During a multi-second erase, SysTick and UART interrupts are delayed, so
 * received bytes are lost. That is why the OTA code erases slot B BEFORE
 * it opens the HTTP connection. Programming a word (16 µs) is shorter than
 * one UART byte time at 115200 baud (87 µs), so writing during the
 * download is safe.
 * ------------------------------------------------------------------------- */

#include "ota/flash_io.hpp"

class FlashIoStm32 : public FlashIo {
public:
    /* Sectors 0-1 hold the bootloader and are refused, so a bug in the app
     * can never brick the board. */
    bool           erase_sector(uint8_t sector) override;
    bool           program_word(uint32_t addr, uint32_t value) override;
    const uint8_t *map(uint32_t addr) override { return reinterpret_cast<const uint8_t *>(addr); }

    /* FLASH->SR error bits from the last failed operation (0 = none). */
    uint32_t last_error() const { return last_error_; }

private:
    uint32_t last_error_ = 0;
};

#endif /* DRIVERS_FLASH_HPP */
