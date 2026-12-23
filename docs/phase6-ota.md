# Phase 6 — Over-the-Air Firmware Update

Goal: push a new firmware image from the PC. The device downloads it over
WiFi, writes it to flash, verifies it, reboots and runs it. If anything
goes wrong (bad download, power cut, corrupted flash) it keeps running
the old firmware or finishes the update on the next boot. It never ends
up bricked.

```
PC                                       device
──                                       ──────
make OTA=1 FW_VERSION=7
  └─ fw_patch.py → openpane_v7.bin
ota_publish.py
  ├─ HTTP server :8000  ◄──── GET ────── net_task: ota_download()
  └─ MQTT openpane/dev1/ota ──────────►    erase slot B, stream body → flash,
                                           verify, write metadata (last)
                         ◄── ota/status ─  "downloading", "ok"
                                         ota_reboot() → NVIC_SystemReset
                                         bootloader: verify B → copy B→A → verify A
                                         app v7 boots
                         ◄── ota/status ─  "applied v7"
```

| Piece | Files | Host-tested |
| --- | --- | --- |
| CRC-32 (zlib-compatible) | [lib/crc32.cpp](../lib/crc32.cpp) | ✓ |
| Flash map, header, metadata, trigger JSON | [lib/ota/ota_format.hpp](../lib/ota/ota_format.hpp), [.cpp](../lib/ota/ota_format.cpp) | ✓ |
| Flash interface | [lib/ota/flash_io.hpp](../lib/ota/flash_io.hpp) | (FakeFlash) |
| Download → slot B writer | [lib/ota/ota_writer.cpp](../lib/ota/ota_writer.cpp) | ✓ |
| Bootloader decision table | [lib/ota/boot_logic.cpp](../lib/ota/boot_logic.cpp) | ✓ incl. power cuts |
| HTTP body sink (streaming) | [lib/net/http.cpp](../lib/net/http.cpp) | ✓ end to end over fake ESP |
| Flash driver (registers) | [src/drivers/flash.cpp](../src/drivers/flash.cpp) | |
| Watchdog | [src/drivers/iwdg.cpp](../src/drivers/iwdg.cpp) | |
| App-side OTA | [src/ota/ota.cpp](../src/ota/ota.cpp), [src/net/net_task.cpp](../src/net/net_task.cpp) | |
| Bootloader | [bootloader/main.cpp](../bootloader/main.cpp) | |
| Linker scripts | [linker/sections.ld](../linker/sections.ld), [app_slot_a.ld](../linker/app_slot_a.ld), [bootloader.ld](../linker/bootloader.ld) | objdump |
| Post-build patch | [tools/fw_patch.py](../tools/fw_patch.py) | cross-checked with C++ |
| PC side | [tools/backend/ota_publish.py](../tools/backend/ota_publish.py), [fake_device.py](../tools/backend/fake_device.py) | |

---

## 1. Flash map

The STM32F446's sectors are **not uniform** (RM0390 Table 4), and that
decides the whole layout:

```
0x0800_0000  sector 0  16 KB ┐ BOOTLOADER (32 KB)   never erased by the app
0x0800_4000  sector 1  16 KB ┘
0x0800_8000  sector 2  16 KB   OTA METADATA         "an update is waiting"
0x0800_C000  sector 3  16 KB   (reserved: settings later)
0x0801_0000  sector 4  64 KB ┐ SLOT A (192 KB)      the app that RUNS
0x0802_0000  sector 5 128 KB ┘
0x0804_0000  sector 6 128 KB ┐ SLOT B (256 KB)      download staging
0x0806_0000  sector 7 128 KB ┘
```

* The erase unit is a **sector**. You cannot erase "just the metadata"
  inside a 128 KB sector, so the metadata gets its own small 16 KB sector.
* The bootloader fits in the two 16 KB sectors at the bottom, where the
  CPU starts after reset (the vector table at `0x08000000`).
* Slot A is 192 KB, the current app is ~63 KB, so there is plenty of room.

## 2. Copy B → A instead of "boot whichever slot is newer"

There are two classic A/B designs:

| | **copy (this project)** | **swap/execute-in-place** |
| --- | --- | --- |
| app linked for | one address (slot A) | both slots (two builds) or position-independent |
| bootloader | verifies, copies B→A | picks a slot, sets VTOR |
| rollback | ✗ old image is overwritten | ✓ old slot still there |
| complexity | low | higher (two link addresses, PIC, or a swap with scratch) |

The roadmap's design is "erase slot A → copy slot B → slot A", and that is
implemented here. There is **no rollback** to the previous version after
the copy. Instead, safety comes from **verifying before anything
irreversible happens**:

1. The app checks the downloaded image (size, header, CRC, matches the
   announced version/CRC) **before** writing the metadata.
2. The bootloader checks slot B **again** before erasing slot A (flash can
   go bad, metadata could be stale).
3. The metadata is cleared only after slot A is verified, so an
   interrupted copy is simply repeated.

So a broken download can never replace working firmware. A *working but
buggy* new version (e.g. one that crashes later) cannot be rolled back.
You would push a fixed v8. The roadmap item `app_slot_b.ld` is not needed
for the same reason: slot B is never executed.

## 3. Image format — `FirmwareHeader` at offset 0x200

The bootloader has to verify an image without knowing anything about it.
So each image carries a header at a fixed place: offset `0x200`, directly
after the 113-word vector table.

```
offset  field            set by
0x200   magic "OPFW"     src/fw_header.cpp (compiler)
0x204   header_version 1 compiler
0x208   fw_version       compiler (-DFW_VERSION=…)
0x20C   image_size       tools/fw_patch.py  ← the linker can't know these
0x210   crc32            tools/fw_patch.py
0x214   build[16]        __DATE__
```

* **Placement**: `linker/sections.ld` puts `. = 0x200; KEEP(*(.fw_header))`
  inside `.isr_vector`. Inside an output section, `.` is an offset, so the
  header lands at image + 0x200 whatever the image's link address is. The
  gap is part of the section and is zero-filled, so it is the same in the
  `.bin` and on the chip.
* **CRC over itself?** The CRC covers the whole image, *including* the
  header, with the `crc32` field treated as zero. `fw_patch.py`
  (`zlib.crc32`) and `fw_image_crc()` (C++) do the same thing, and the
  host test plus a cross-check of the real binary confirm it.
* **Why CRC-32 and not SHA-256?** CRC catches transmission and flash
  errors, which is the job here. It is **not** a security measure: anyone
  who can publish to the MQTT topic can push firmware. See §10.

## 4. Metadata — "the bootloader should act"

```cpp
struct OtaMetadata { magic, src_addr, image_size, image_crc, fw_version, meta_crc };
```

* Erased flash reads `0xFFFFFFFF`, so a blank sector fails the magic check.
  That means "no update".
* `meta_crc` protects against a **torn write**: power lost after 3 of the 6
  words. A half-written struct fails its CRC and is ignored (tested).
* It is always written **last**, after the image is verified.

## 5. Writing flash (RM0390 §3.6)

```
unlock:  KEYR ← 0x45670123, KEYR ← 0xCDEF89AB
erase:   CR = PSIZE_x32 | SER | SNB=n;  CR |= STRT;  wait !BSY
program: CR = PSIZE_x32 | PG;  *(uint32_t*)addr = word;  wait !BSY
check:   SR & (PGSERR | PGPERR | PGAERR | WRPERR | OPERR | RDERR)
lock:    CR |= LOCK
```

Things that surprise people:

* **NOR flash only clears bits.** Programming turns 1s into 0s. To get a
  1 back you must erase the whole sector. `program_word` refuses a word
  that isn't `0xFFFFFFFF`, and so does `FakeFlash`, so the tests catch the
  mistake too.
* **The CPU stalls during an erase.** There is one flash bank and the code
  runs from it. Erasing 128 KB takes 1–2 s (max 4 s), and during that time
  *no instruction executes*, not even interrupt handlers. UART bytes from
  the ESP8266 would be lost. So `ota_download()` erases slot B **before**
  opening the HTTP connection. Programming one word takes ~16 µs, less
  than one UART byte (87 µs), so writing during the download is fine.
* **The ART cache.** The flash accelerator caches data and instructions.
  After an erase or program, a read could return stale cached bytes, and
  the bootloader would jump into stale code. `flush_caches()` resets both
  caches (they must be disabled while being reset, §3.5.2).
* **The bootloader protects itself.** The driver refuses to erase sectors
  0–1 or program below `0x08008000`. A bug in the app cannot brick the
  board.

## 6. The download (app side)

```
on_urc (inside some AT command)       net_task loop
───────────────────────────────       ─────────────
+MQTTSUBRECV:0,"…/ota",108,{…}
  → ota_on_message()                  ota_pending()? → run_ota()
      parse JSON, version > FW_VERSION?    publish "downloading"
      size ≤ 192 KB?                       ota_download():
      → latch request                        writer.begin()   erase slot B (2–4 s)
                                             http_get(…, body_sink)
                                               +IPD bytes → HttpResponse → sink
                                               → OtaWriter::write → 32-bit words
                                             writer.finish()  verify → metadata
                                           publish "ok" / error
                                           mqtt_disconnect, ota_reboot()
```

* **No RAM buffer.** `HttpResponse` normally collects the body in a 2 KB
  buffer. With `set_body_sink()` every body byte goes straight to the
  writer instead, so a 190 KB image needs about 4 bytes of buffering.
* **`+IPD` is binary-safe.** The image contains `\r\n`, `OK`, NULs and
  anything else. The engine counts `+IPD,<n>:` bytes instead of parsing
  them (Phase 4). `tests/test_ota.cpp` pushes a real binary image through
  the fake ESP8266 in 1460-byte segments and checks that it lands in slot B
  intact.
* **Trigger policy** (`ota_parse_request`): version must be **greater**
  than the running one (no downgrade, no reinstall); size must fit slot A;
  `crc` is a hex string because JSON integers above 2³¹ don't fit int32.
* **Why no `ota_task`?** The diagram has one, but the ESP8266 has exactly
  one owner (net_task). A second task issuing AT commands would need
  locking around every exchange. Running the download inside net_task
  keeps the single-owner rule. Other tasks keep running during the
  download; only MQTT publishing pauses.
* **Graceful reboot**: `ota_reboot()` waits (up to 60 s) for
  `display_is_busy()` to clear, so the panel is never reset in the middle
  of a refresh.

## 7. The bootloader

[bootloader/main.cpp](../bootloader/main.cpp), ~4 KB:

```
uart_init (HSI 16 MHz, polled)
boot_decide(flash)            ← the same code the unit tests exercise
write BootInfo (RAM mailbox)
slot A valid && vectors plausible?
  yes → deinit UART/GPIO, VTOR = 0x08010000, MSP = vt[0], jump vt[1]
  no  → copy failed? reset and retry (max 5 boots)
        else print reason, blink LD2 fast forever
```

**The jump**, step by step. At reset the hardware loads MSP from word 0 of
the vector table and jumps to word 1. The bootloader does the same thing
by hand:

```cpp
SCB->VTOR = 0x08010000;                 // app's interrupts → app's handlers
__asm("msr msp, %0; bx %1" :: "r"(vt[0]), "r"(vt[1]));
```

MSP and the branch are set in **one** asm block. Once MSP changes, the
compiler must not touch the old stack again.

The app sets `SCB->VTOR = g_pfnVectors` again first thing in `main()`.
That way the same code also works without the bootloader (plain `make`)
and when a debugger starts the `.elf` directly.

**Decision table** (`boot_decide`, every row is a unit test):

| metadata | slot B | copy | result |
| --- | --- | --- | --- |
| blank | – | – | NONE → boot A |
| valid | bad CRC / mismatch | – | REJECTED, metadata cleared → boot A (old) |
| valid | ok | ok, A verifies | APPLIED, metadata cleared → boot A (new) |
| valid | ok | power cut / fail | COPY_FAILED, metadata **kept** → next boot repeats |

## 8. BootInfo mailbox and the watchdog

* **BootInfo** ([inc/ota/boot_info.hpp](../inc/ota/boot_info.hpp)): 16
  bytes at the top of SRAM (`0x2001FFF0`). Both linker scripts end RAM 16
  bytes early, so neither program's stack or `.bss` touches it. SRAM keeps
  its contents across a reset, so the bootloader can leave a note
  ("applied v7") that the app publishes on `openpane/<dev>/ota/status`.
  After power-on the magic is garbage, which means "nothing to report".
  The roadmap suggested RTC backup registers. They only beat RAM when a
  battery is on VBAT, which the Nucleo doesn't have, so RAM is simpler.
* **IWDG** ([src/drivers/iwdg.cpp](../src/drivers/iwdg.cpp)): ~32.8 s
  (LSI 32 kHz / 256, reload 4095). It is kicked by the status task every
  second, and by the OTA sink every 16 KB. If the scheduler stops, the
  board resets. 32 s is long on purpose: it must survive a 4 s erase. It
  freezes when the debugger halts the core. The boot log shows
  `! last reset was caused by the watchdog` when it fired.

## 9. Build, flash, update

```bash
# one-time install over ST-LINK: bootloader + v6 in slot A, metadata erased
make flash-ota

# later: build v7 and push it over WiFi
make OTA=1 FW_VERSION=7                     # → build/ota/openpane_v7.bin
cd tools/backend
python3 ota_publish.py --device dev1 ../../build/ota/openpane_v7.bin
```

| Command | Output |
| --- | --- |
| `make` | plain app at `0x08000000` (no bootloader needed, as in Phases 1–5) |
| `make OTA=1 [FW_VERSION=n]` | `build/ota/dashboard.{elf,bin}` for slot A, patched → `openpane_vN.bin` |
| `make bootloader` | `build/boot/bootloader.{elf,bin}` |
| `make flash-ota` | bootloader + patched app + erase metadata (first install) |

> Flash the **patched `.bin`** to slot A, not the `.elf`. The `.elf` still
> has `image_size = crc32 = 0`, and the bootloader would refuse it ("bad
> image size").

The Makefile remembers the last `FW_VERSION` in `build/ota/fw_version` and
rebuilds the objects that embed it when it changes. Changing a `-D`
value touches no file, so make would not notice otherwise.

**No hardware?** `python3 fake_device.py --device fake1 --fw-version 6`
plays the device side (version check, HTTP download, CRC check, status
messages), so `ota_publish.py` can be tried against a local broker.

Expected console output of a successful update (written from the code,
not captured from hardware; timings are estimates):

```
[ota] trigger: accepted
[ota] v6 -> v7: http://192.168.1.10:8000/openpane_v7.bin (64308 bytes, crc 0xB23E4611)
[ota] erasing slot B...
[ota] erased in 2140 ms, downloading
[ota] 16384 / 64308 bytes
…
[ota] GET -> ok, HTTP 200, 64308 bytes in 7600 ms
[ota] verify: ok
[ota] rebooting into the bootloader

[boot] OpenPane bootloader
[boot] update applied: v7
[boot] starting v7 (boot #2)

OpenPane v7 booting — SYSCLK 84000000 Hz, vectors at 0x08010000
[ota] bootloader: applied v7
```

## 10. Validation and what was not verified here

Host-verified (`make test`, 109 cases):

* CRC check value, header offsets match the Python tool
* Download in odd-sized chunks, odd total size (padding)
* Bit flip in transit → never armed; truncated / oversized → rejected
* Valid image that isn't the announced one → rejected
* Slot B corrupted after arming → REJECTED, old firmware kept
* **Power cut halfway through the copy → next boot completes it**
* Power cut during download → metadata never written, old image boots
* Full binary download through the fake ESP8266 into slot B
* `fw_patch.py` output verified by the C++ checker (real 64 KB image)
* `objdump -h`: app at `0x08010000`, header at `0x08010200`, bootloader in
  32 KB; the linker refuses overlaps by construction

**Needs the board** (could not be done in this environment):

1. `make flash-ota`, then check the console shows the bootloader → app
   hand-off.
2. Push v7 with `ota_publish.py` and watch the log above.
3. Push v7 again → `downgrade` on `ota/status`.
4. Pull the power during the download → v6 boots, no update applied.
5. Pull the power while `[boot]` is copying → next boot prints `update
   applied`.
6. Serve a corrupted file (edit one byte after patching) → `CRC mismatch`,
   device keeps running v6.
7. `[status]` keeps printing during the download (other tasks run).

Security caveat: there is **no authentication**. Anyone who can publish
to the broker can flash the device. Real products sign images (e.g.
Ed25519 over the image hash) and check the signature in the bootloader.
That would be the next step, together with TLS on MQTT.
