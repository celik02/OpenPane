/* ---------------------------------------------------------------------------
 * app_slot_a.ld — the application as an OTA image (make OTA=1).
 *
 * Linked to run from slot A (sectors 4-5). The bootloader at 0x08000000
 * jumps here; the app then points SCB->VTOR at its own vector table.
 * Updates are downloaded into slot B and COPIED to slot A by the
 * bootloader, so there is only ever one link address for the app.
 * See lib/ota/ota_format.hpp for the full flash map.
 * ------------------------------------------------------------------------- */
MEMORY
{
RAM (xrw)      : ORIGIN = 0x20000000, LENGTH = 128K - 16   /* top 16 B: BootInfo */
FLASH (rx)     : ORIGIN = 0x08010000, LENGTH = 192K
}

INCLUDE sections.ld
