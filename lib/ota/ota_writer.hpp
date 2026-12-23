#ifndef OTA_WRITER_HPP
#define OTA_WRITER_HPP

/* ---------------------------------------------------------------------------
 * ota_writer.hpp — stream a downloaded image into slot B, verify it, and
 * arm the bootloader.
 *
 *   OtaWriter w(flash);
 *   w.begin(request);              // erase slot B (≈ 2-4 s, CPU stalls!)
 *   w.write(chunk, n);  …          // as HTTP body bytes arrive
 *   OtaResult r = w.finish();      // size, header, CRC → write OtaMetadata
 *
 * Nothing tells the bootloader to act until finish() has verified the whole
 * image and written the metadata *last*. A power cut at any earlier point
 * leaves slot A untouched and the metadata sector blank: the device simply
 * boots the old firmware again.
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include <stddef.h>
#include "ota/flash_io.hpp"
#include "ota/ota_format.hpp"

enum class OtaResult : uint8_t {
    OK, FLASH_ERROR, SIZE_MISMATCH, BAD_HEADER, CRC_MISMATCH, VERSION_MISMATCH,
    DOWNLOAD_FAILED,   /* HTTP error / not 200 (set by the caller, src/ota/ota.cpp) */
};
const char *ota_result_name(OtaResult r);

class OtaWriter {
public:
    explicit OtaWriter(FlashIo &f) : flash_(f) {}

    bool      begin(const OtaRequest &req);
    bool      write(const uint8_t *data, size_t len);
    OtaResult finish();

    uint32_t  written()  const { return written_; }
    bool      active()   const { return active_; }

private:
    bool flush_word();

    FlashIo   &flash_;
    OtaRequest req_{};
    uint32_t   written_ = 0;
    uint8_t    pending_[4];
    uint8_t    pending_len_ = 0;
    bool       active_ = false;
    bool       error_  = false;
};

#endif /* OTA_WRITER_HPP */
