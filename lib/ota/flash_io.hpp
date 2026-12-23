#ifndef OTA_FLASH_IO_HPP
#define OTA_FLASH_IO_HPP

/* ---------------------------------------------------------------------------
 * flash_io.hpp — the three flash operations OTA needs, as an interface.
 *
 *   firmware:   FlashIoStm32 (src/drivers/flash.cpp) — real registers
 *   tests:      FakeFlash    (tests/fake_flash.hpp)  — a RAM array that
 *               behaves like NOR flash (erase → 0xFF, program only on
 *               erased words) and can simulate a power cut
 *
 * Because the OTA writer and the bootloader's decision logic only talk to
 * this interface, the whole update path — including "power lost in the
 * middle of copying" — runs as unit tests on the PC.
 * ------------------------------------------------------------------------- */

#include <stdint.h>

class FlashIo {
public:
    virtual bool           erase_sector(uint8_t sector) = 0;
    /* addr must be 4-byte aligned and the word must be erased (0xFFFFFFFF). */
    virtual bool           program_word(uint32_t addr, uint32_t value) = 0;
    /* Read access: flash is memory-mapped on the MCU, so just a pointer. */
    virtual const uint8_t *map(uint32_t addr) = 0;
protected:
    ~FlashIo() = default;
};

#endif /* OTA_FLASH_IO_HPP */
