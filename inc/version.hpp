#ifndef VERSION_HPP
#define VERSION_HPP

/* ---------------------------------------------------------------------------
 * version.hpp — the firmware version, one integer.
 *
 * OTA compares versions as plain integers: a trigger is only accepted if
 * its version is GREATER than FW_VERSION (no downgrades, no re-flashing
 * the same build). Set it from the command line:
 *
 *     make OTA=1 FW_VERSION=7
 *
 * The value ends up in three places that must agree: the FirmwareHeader in
 * flash (src/fw_header.cpp), the MQTT heartbeat, and the file name that
 * tools/fw_patch.py writes (openpane_v7.bin).
 * ------------------------------------------------------------------------- */

#ifndef FW_VERSION
#define FW_VERSION 6
#endif

#endif /* VERSION_HPP */
