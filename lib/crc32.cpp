/* ---------------------------------------------------------------------------
 * crc32.cpp — table-driven CRC-32. The table is generated at compile time
 * (constexpr), so it lands in flash as const data with no init code.
 * ------------------------------------------------------------------------- */

#include "crc32.hpp"

namespace {

struct Table {
    uint32_t v[256];
    constexpr Table() : v()
    {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            v[i] = c;
        }
    }
};

constexpr Table table;

} // namespace

uint32_t crc32_update(uint32_t c, const void *data, size_t len)
{
    const uint8_t *p = static_cast<const uint8_t *>(data);
    while (len--)
        c = table.v[(c ^ *p++) & 0xFF] ^ (c >> 8);
    return c;
}
