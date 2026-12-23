#ifndef OTA_OTA_HPP
#define OTA_OTA_HPP

/* ---------------------------------------------------------------------------
 * ota.hpp — firmware update, application side (runs inside net_task).
 *
 *   PC: tools/ota_publish.py
 *      ├─ serves openpane_v7.bin over HTTP
 *      └─ publishes openpane/<dev>/ota  {"version":7,"host":…,"crc":"0x…"}
 *
 *   device:
 *      on_urc()  ──► ota_on_message()      parse + policy, latch request
 *      net_task  ──► ota_pending()?  ──► ota_download()
 *                      erase slot B → HTTP GET, body streamed into flash
 *                      → verify size/header/CRC → write metadata (last)
 *                ──► ota_reboot()          wait for the display, reset
 *      bootloader ─► copy B → A, verify, jump      (bootloader/main.cpp)
 *      new app   ──► ota_boot_summary()    "applied v7" → MQTT ota/status
 *
 * Deviation from the architecture diagram: there is no separate ota_task.
 * The download needs the ESP8266, and net_task is its single owner, so the
 * download runs there. This avoids a second task fighting over the AT
 * channel.
 * ------------------------------------------------------------------------- */

#include <stddef.h>
#include "net/at_engine.hpp"
#include "ota/ota_writer.hpp"

/* Called from the MQTT URC handler (inside another AT command): parses the
 * trigger and remembers it, nothing else. Returns a short reason string
 * for the log/status topic ("accepted", "downgrade", …). */
const char *ota_on_message(const char *payload);
bool        ota_pending(void);

/* Do the download. On OK the bootloader is armed; call ota_reboot(). */
OtaResult   ota_download(AtEngine &at);

/* Wait (bounded) until the panel is not mid-refresh, then reset. */
[[noreturn]] void ota_reboot(void);

/* What the bootloader reported for this boot, e.g. "applied v7",
 * "rejected", or "" if nothing happened. Valid after ota_boot_init(). */
void        ota_boot_init(void);
const char *ota_boot_summary(void);

#endif /* OTA_OTA_HPP */
