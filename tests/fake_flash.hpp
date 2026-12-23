#ifndef TESTS_FAKE_FLASH_HPP
#define TESTS_FAKE_FLASH_HPP

/* NOR-flash simulator for the STM32F446's 512 KB, with its real sector map.
 *   erase_sector → all 0xFF;  program_word → only allowed on erased words.
 * `fail_after_programs` simulates a power cut: after N more word writes,
 * every flash operation fails (as if the MCU had died at that moment). */

#include "ota/flash_io.hpp"
#include <vector>
#include <cstring>

class FakeFlash : public FlashIo {
public:
    static constexpr uint32_t BASE = 0x08000000u;
    std::vector<uint8_t> mem = std::vector<uint8_t>(512 * 1024, 0xFF);
    int  fail_after_programs = -1;   /* -1 = never */
    int  erases = 0, programs = 0;

    static void sector_range(uint8_t s, uint32_t *start, uint32_t *len)
    {
        /* RM0390 Table 4: 4×16 KB, 1×64 KB, 3×128 KB */
        static const uint32_t starts[] = {0x0000, 0x4000, 0x8000, 0xC000, 0x10000, 0x20000, 0x40000, 0x60000};
        static const uint32_t lens[]   = {0x4000, 0x4000, 0x4000, 0x4000, 0x10000, 0x20000, 0x20000, 0x20000};
        *start = starts[s];
        *len   = lens[s];
    }

    bool dead() const { return fail_after_programs == 0; }

    bool erase_sector(uint8_t s) override
    {
        if (dead() || s > 7) return false;
        uint32_t st, len;
        sector_range(s, &st, &len);
        std::memset(&mem[st], 0xFF, len);
        ++erases;
        return true;
    }

    bool program_word(uint32_t addr, uint32_t v) override
    {
        if (dead() || (addr & 3) || addr < BASE || addr + 4 > BASE + mem.size()) return false;
        uint32_t old;
        std::memcpy(&old, &mem[addr - BASE], 4);
        if (old != 0xFFFFFFFFu) return false;          /* must erase first */
        std::memcpy(&mem[addr - BASE], &v, 4);
        ++programs;
        if (fail_after_programs > 0) --fail_after_programs;
        return true;
    }

    const uint8_t *map(uint32_t addr) override { return &mem[addr - BASE]; }

    void place(uint32_t addr, const std::vector<uint8_t> &img)
    {
        std::memcpy(&mem[addr - BASE], img.data(), img.size());
    }
};

#endif
