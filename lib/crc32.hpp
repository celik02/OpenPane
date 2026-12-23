#ifndef CRC32_HPP
#define CRC32_HPP

/* ---------------------------------------------------------------------------
 * crc32.hpp — CRC-32 (IEEE 802.3, the one used by zip, PNG, Ethernet and
 * Python's zlib.crc32), computed incrementally so large images can be
 * checked in chunks straight from flash.
 *
 *   uint32_t c = crc32_update(CRC32_INIT, data, len);   // repeat per chunk
 *   uint32_t crc = crc32_final(c);
 *   // or one-shot: crc32(data, len)
 *
 * Parameters: polynomial 0x04C11DB7, reflected (table uses 0xEDB88320),
 * init 0xFFFFFFFF, final XOR 0xFFFFFFFF. Check value: "123456789" → 0xCBF43926.
 *
 * Note: the STM32's hardware CRC unit uses the same polynomial but is NOT
 * reflected and has no final XOR, so its results differ from zlib's. We use
 * this software version so the PC (tools/fw_patch.py) and the device agree
 * with no bit-twiddling. A 256-entry table (1 KB of flash) makes it fast:
 * one table lookup per byte.
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include <stddef.h>

constexpr uint32_t CRC32_INIT = 0xFFFFFFFFu;

uint32_t crc32_update(uint32_t state, const void *data, size_t len);
inline uint32_t crc32_final(uint32_t state) { return state ^ 0xFFFFFFFFu; }
inline uint32_t crc32(const void *data, size_t len)
{
    return crc32_final(crc32_update(CRC32_INIT, data, len));
}

#endif /* CRC32_HPP */
