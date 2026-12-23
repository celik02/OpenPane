/* ---------------------------------------------------------------------------
 * ota_writer.cpp — see ota_writer.hpp.
 * ------------------------------------------------------------------------- */

#include "ota/ota_writer.hpp"
#include <string.h>

const char *ota_result_name(OtaResult r)
{
    switch (r) {
    case OtaResult::OK:               return "ok";
    case OtaResult::FLASH_ERROR:      return "flash error";
    case OtaResult::SIZE_MISMATCH:    return "size mismatch";
    case OtaResult::BAD_HEADER:       return "bad image header";
    case OtaResult::CRC_MISMATCH:     return "CRC mismatch";
    case OtaResult::VERSION_MISMATCH: return "version mismatch";
    case OtaResult::DOWNLOAD_FAILED:  return "download failed";
    }
    return "?";
}

bool OtaWriter::begin(const OtaRequest &req)
{
    req_         = req;
    written_     = 0;
    pending_len_ = 0;
    error_       = false;
    active_      = true;
    for (uint8_t s : ota::SLOT_B_SECTORS) {
        if (!flash_.erase_sector(s)) {
            error_ = true;
            return false;
        }
    }
    return true;
}

bool OtaWriter::flush_word()
{
    /* STM32F4 programs 32 bits at a time (PSIZE = x32 at 3.3 V); collect 4
     * bytes, little-endian, exactly as they appear in the .bin file. */
    uint32_t w = 0xFFFFFFFFu;
    memcpy(&w, pending_, pending_len_);   /* a short final word keeps 0xFF padding */
    /* written_ already counts these bytes: the word starts at the last one, rounded down */
    uint32_t addr = ota::SLOT_B_ADDR + ((written_ - 1) & ~3u);
    pending_len_ = 0;
    if (!flash_.program_word(addr, w)) {
        error_ = true;
        return false;
    }
    return true;
}

bool OtaWriter::write(const uint8_t *data, size_t len)
{
    if (!active_ || error_)
        return false;
    for (size_t i = 0; i < len; ++i) {
        if (written_ >= req_.size || written_ >= ota::SLOT_B_SIZE) {
            error_ = true;                 /* server sent more than announced */
            return false;
        }
        pending_[pending_len_++] = data[i];
        ++written_;
        if (pending_len_ == 4 && !flush_word())
            return false;
    }
    return true;
}

OtaResult OtaWriter::finish()
{
    active_ = false;
    if (pending_len_ && !flush_word())
        return OtaResult::FLASH_ERROR;
    if (error_)
        return OtaResult::FLASH_ERROR;
    if (written_ != req_.size)
        return OtaResult::SIZE_MISMATCH;

    /* Verify what is actually IN FLASH (not what we meant to write): this
     * also catches a flash programming fault. */
    const uint8_t *img = flash_.map(ota::SLOT_B_ADDR);
    FwCheck chk = fw_check_image(img, ota::SLOT_A_SIZE);
    if (chk == FwCheck::BAD_CRC)
        return OtaResult::CRC_MISMATCH;
    if (chk != FwCheck::OK)
        return OtaResult::BAD_HEADER;

    FirmwareHeader h;
    memcpy(&h, img + ota::HEADER_OFFSET, sizeof h);
    if (h.image_size != req_.size)
        return OtaResult::SIZE_MISMATCH;
    if (h.crc32 != req_.crc)
        return OtaResult::CRC_MISMATCH;    /* image is self-consistent but not the one announced */
    if (h.fw_version != req_.version)
        return OtaResult::VERSION_MISMATCH;

    /* Arm the bootloader: metadata goes in LAST. */
    OtaMetadata m;
    ota_meta_fill(&m, ota::SLOT_B_ADDR, h.image_size, h.crc32, h.fw_version);
    if (!flash_.erase_sector(ota::METADATA_SECTOR))
        return OtaResult::FLASH_ERROR;
    const uint32_t *words = reinterpret_cast<const uint32_t *>(&m);
    for (size_t i = 0; i < sizeof m / 4; ++i)
        if (!flash_.program_word(ota::METADATA_ADDR + i * 4, words[i]))
            return OtaResult::FLASH_ERROR;
    return OtaResult::OK;
}
