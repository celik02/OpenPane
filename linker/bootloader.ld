/* ---------------------------------------------------------------------------
 * bootloader.ld — the bootloader (make bootloader): sectors 0-1, 32 KB.
 * It must never grow into sector 2 (OTA metadata); the linker enforces it.
 * ------------------------------------------------------------------------- */
MEMORY
{
RAM (xrw)      : ORIGIN = 0x20000000, LENGTH = 128K - 16   /* top 16 B: BootInfo */
FLASH (rx)     : ORIGIN = 0x08000000, LENGTH = 32K
}

INCLUDE sections.ld
