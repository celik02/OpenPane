#ifndef OTA_FORMAT_HPP
#define OTA_FORMAT_HPP

/* ---------------------------------------------------------------------------
 * ota_format.hpp — everything the app, the bootloader and the PC tools must
 * agree on for over-the-air updates. Portable; host-tested.
 *
 * Flash map (STM32F446RE, 512 KB, sectors from RM0390 Table 4):
 *
 *   0x0800_0000  sector 0-1   32 KB   bootloader
 *   0x0800_8000  sector 2     16 KB   OtaMetadata ("an update is waiting")
 *   0x0800_C000  sector 3     16 KB   reserved (config store, later)
 *   0x0801_0000  sector 4-5  192 KB   SLOT A — the app that runs
 *   0x0804_0000  sector 6-7  256 KB   SLOT B — download staging area
 *
 * Every image is linked for slot A. A new image is downloaded into slot B,
 * then the bootloader verifies it and copies B → A. Slot B never executes,
 * so one linker script (linker/app_slot_a.ld) is enough.
 *
 * Image layout (as linked for slot A):
 *
 *   +0x000  vector table (initial SP, Reset_Handler, …)
 *   +0x200  FirmwareHeader   ← section .fw_header, fixed offset
 *   +…      code, rodata, .data init values
 *
 * tools/fw_patch.py fills image_size and crc32 into the header after
 * linking. The CRC covers the whole image with the crc32 field read as 0.
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include <stddef.h>

namespace ota {

constexpr uint32_t BOOTLOADER_ADDR = 0x08000000u;
constexpr uint32_t METADATA_ADDR   = 0x08008000u;
constexpr uint32_t SLOT_A_ADDR     = 0x08010000u;
constexpr uint32_t SLOT_A_SIZE     = 192u * 1024u;
constexpr uint32_t SLOT_B_ADDR     = 0x08040000u;
constexpr uint32_t SLOT_B_SIZE     = 256u * 1024u;

constexpr uint8_t  METADATA_SECTOR = 2;
constexpr uint8_t  SLOT_A_SECTORS[] = {4, 5};
constexpr uint8_t  SLOT_B_SECTORS[] = {6, 7};

constexpr uint32_t HEADER_OFFSET   = 0x200u;
constexpr uint32_t FW_MAGIC        = 0x5746504Fu;   /* "OPFW" little-endian */
constexpr uint32_t META_MAGIC      = 0x4D41544Fu;   /* "OTAM" */

} // namespace ota

/* Placed at image offset 0x200 by the linker (section .fw_header).
 * Field order is ABI: tools/fw_patch.py packs the same layout. */
struct FirmwareHeader {
    uint32_t magic;          /* ota::FW_MAGIC                            */
    uint32_t header_version; /* 1                                        */
    uint32_t fw_version;     /* monotonically increasing build number    */
    uint32_t image_size;     /* bytes from slot start; patched post-link */
    uint32_t crc32;          /* over image_size bytes, this field = 0    */
    char     build[16];      /* e.g. "2026-12-22", informational         */
    uint32_t reserved[3];
};
static_assert(sizeof(FirmwareHeader) == 48, "FirmwareHeader layout is ABI");
constexpr size_t FW_HEADER_CRC_OFFSET = ota::HEADER_OFFSET + offsetof(FirmwareHeader, crc32);

/* Written to the metadata sector by the app after a verified download;
 * cleared by the bootloader once the copy is done. */
struct OtaMetadata {
    uint32_t magic;          /* ota::META_MAGIC when an update is pending */
    uint32_t src_addr;       /* slot B                                     */
    uint32_t image_size;
    uint32_t image_crc;      /* must equal the image header's crc32       */
    uint32_t fw_version;
    uint32_t meta_crc;       /* CRC of the 20 bytes above                 */
};
static_assert(sizeof(OtaMetadata) == 24, "OtaMetadata layout is ABI");

/* CRC of an image with the header's crc32 field treated as zero.
 * Works on any memory — a host buffer in tests, flash on the device. */
uint32_t fw_image_crc(const uint8_t *image, uint32_t size);

/* Header sanity: magic, version, size within slot A, CRC matches. */
enum class FwCheck : uint8_t { OK, NO_HEADER, BAD_SIZE, BAD_CRC };
FwCheck     fw_check_image(const uint8_t *image, uint32_t max_size);
const char *fw_check_name(FwCheck c);

void ota_meta_fill(OtaMetadata *m, uint32_t src, uint32_t size, uint32_t crc, uint32_t version);
bool ota_meta_valid(const OtaMetadata &m);

/* ---- MQTT trigger (openpane/<dev>/ota) ------------------------------------
 *   {"version":6,"host":"192.168.1.10","port":8000,
 *    "path":"/openpane_v6.bin","size":61234,"crc":"0x1a2b3c4d"}
 * crc is a hex STRING because JSON numbers above 2^31 do not fit int32. */
struct OtaRequest {
    uint32_t version;
    char     host[40];
    uint16_t port;
    char     path[64];
    uint32_t size;
    uint32_t crc;
};

enum class OtaReject : uint8_t { OK, BAD_JSON, DOWNGRADE, TOO_BIG };
OtaReject   ota_parse_request(const char *json, uint32_t current_version, OtaRequest *out);
const char *ota_reject_name(OtaReject r);

#endif /* OTA_FORMAT_HPP */
