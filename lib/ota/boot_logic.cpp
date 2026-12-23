/* ---------------------------------------------------------------------------
 * boot_logic.cpp — see boot_logic.hpp.
 * ------------------------------------------------------------------------- */

#include "ota/boot_logic.hpp"
#include <string.h>

static bool clear_metadata(FlashIo &f) { return f.erase_sector(ota::METADATA_SECTOR); }

static bool copy_b_to_a(FlashIo &f, uint32_t size)
{
    for (uint8_t s : ota::SLOT_A_SECTORS)
        if (!f.erase_sector(s))
            return false;
    const uint8_t *src = f.map(ota::SLOT_B_ADDR);
    for (uint32_t off = 0; off < size; off += 4) {
        uint32_t w = 0xFFFFFFFFu;
        uint32_t n = (size - off) < 4 ? (size - off) : 4;
        memcpy(&w, src + off, n);
        if (!f.program_word(ota::SLOT_A_ADDR + off, w))
            return false;
    }
    return true;
}

BootDecision boot_decide(FlashIo &f)
{
    BootDecision d{BootUpdate::NONE, FwCheck::NO_HEADER, 0};

    OtaMetadata m;
    memcpy(&m, f.map(ota::METADATA_ADDR), sizeof m);
    if (ota_meta_valid(m)) {
        const uint8_t *b = f.map(ota::SLOT_B_ADDR);
        FirmwareHeader hb;
        memcpy(&hb, b + ota::HEADER_OFFSET, sizeof hb);
        bool b_ok = fw_check_image(b, ota::SLOT_A_SIZE) == FwCheck::OK &&
                    hb.crc32 == m.image_crc && hb.image_size == m.image_size;
        if (!b_ok) {
            clear_metadata(f);
            d.update = BootUpdate::REJECTED;
        } else if (copy_b_to_a(f, m.image_size) &&
                   fw_check_image(f.map(ota::SLOT_A_ADDR), ota::SLOT_A_SIZE) == FwCheck::OK) {
            clear_metadata(f);
            d.update      = BootUpdate::APPLIED;
            d.new_version = m.fw_version;
        } else {
            d.update = BootUpdate::COPY_FAILED;   /* metadata kept → retried next boot */
        }
    }

    d.slot_a = fw_check_image(f.map(ota::SLOT_A_ADDR), ota::SLOT_A_SIZE);
    return d;
}
