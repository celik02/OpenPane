/* ---------------------------------------------------------------------------
 * fw_header.cpp — the FirmwareHeader instance at image offset 0x200.
 *
 * linker/sections.ld places the ".fw_header" input section right after the
 * vector table. image_size and crc32 are left at 0 here because the linker
 * cannot know them; tools/fw_patch.py fills them in on the .bin afterwards
 * (make OTA=1 does this automatically).
 *
 * `used` stops the compiler from dropping an object nothing references;
 * KEEP() in the linker script stops --gc-sections from dropping it.
 * ------------------------------------------------------------------------- */

#include "ota/ota_format.hpp"
#include "version.hpp"

extern "C" __attribute__((section(".fw_header"), used))
const FirmwareHeader fw_header = {
    ota::FW_MAGIC,
    1,               /* header_version */
    FW_VERSION,
    0,               /* image_size — patched by tools/fw_patch.py */
    0,               /* crc32      — patched by tools/fw_patch.py */
    __DATE__,        /* "Dec 22 2026": 11 chars + NUL, fits build[16] */
    {0, 0, 0},
};
