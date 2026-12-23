#ifndef OTA_BOOT_INFO_HPP
#define OTA_BOOT_INFO_HPP

/* ---------------------------------------------------------------------------
 * boot_info.hpp — how the bootloader tells the application what it did.
 *
 * Both programs link the same RAM, so they agree on a small struct at a
 * fixed address: the last 16 bytes of SRAM, which both linker scripts keep
 * out of .bss and the stack (see linker/sections.ld, RAM_RESERVED).
 *
 * SRAM keeps its contents across a *reset* (NVIC_SystemReset, watchdog,
 * reset button) but not across a power cycle. After power-on the magic is
 * random garbage, so the app treats it as "no information". That is all
 * this mailbox is for: reporting, e.g. publishing "updated to v6" on MQTT.
 *
 * Why not the RTC backup registers? They survive power loss only with a
 * battery on VBAT, which the Nucleo ties to VDD, and they need backup-
 * domain unlocking. Plain RAM is simpler and enough for a report.
 * ------------------------------------------------------------------------- */

#include <stdint.h>

struct BootInfo {
    uint32_t magic;          /* BOOT_INFO_MAGIC when valid                    */
    uint8_t  update;         /* BootUpdate (lib/ota/boot_logic.hpp)           */
    uint8_t  reserved[3];
    uint32_t new_version;    /* when update == APPLIED                        */
    uint32_t boot_count;     /* resets since the last power-on                */
};
static_assert(sizeof(BootInfo) == 16, "BootInfo must fit the reserved RAM");

static constexpr uint32_t BOOT_INFO_MAGIC = 0xB007B007u;
static constexpr uint32_t BOOT_INFO_ADDR  = 0x2001FFF0u;   /* 0x20000000 + 128 KB − 16 */

inline BootInfo *boot_info() { return reinterpret_cast<BootInfo *>(BOOT_INFO_ADDR); }

#endif /* OTA_BOOT_INFO_HPP */
