#ifndef OTA_BOOT_LOGIC_HPP
#define OTA_BOOT_LOGIC_HPP

/* ---------------------------------------------------------------------------
 * boot_logic.hpp — what the bootloader decides at every reset. Portable,
 * so the decision table is unit-tested (tests/test_ota.cpp), including a
 * simulated power cut halfway through the copy.
 *
 *   metadata valid?
 *     no  ──────────────────────────────────────────────┐
 *     yes → slot B image valid (header + CRC = metadata)?│
 *             no  → clear metadata, report REJECTED ─────┤
 *             yes → erase A, copy B→A, verify A          │
 *                     ok   → clear metadata, APPLIED ────┤
 *                     fail → keep metadata (retry next   │
 *                            boot), COPY_FAILED          │
 *                                                        ▼
 *                               slot A image valid? → BOOT_A
 *                                                 no → NO_IMAGE (stay in bootloader)
 *
 * Power cut during the copy: the metadata is still there, slot B is still
 * intact, so the next boot simply repeats the copy. That is why metadata is
 * cleared only after slot A has been verified.
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include "ota/flash_io.hpp"
#include "ota/ota_format.hpp"

enum class BootUpdate : uint8_t { NONE, APPLIED, REJECTED, COPY_FAILED };

struct BootDecision {
    BootUpdate update;
    FwCheck    slot_a;          /* OK → jump to slot A                     */
    uint32_t   new_version;     /* when APPLIED                            */
};

BootDecision boot_decide(FlashIo &flash);

#endif /* OTA_BOOT_LOGIC_HPP */
