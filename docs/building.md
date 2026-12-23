# Building, Testing and Flashing

## Firmware

```bash
make                     # → build/dashboard.elf / .hex / .bin
make flash               # program over ST-LINK with OpenOCD
```

If `arm-none-eabi-g++` is not on your PATH, point the Makefile at it:

```bash
make TOOLCHAIN_DIR=/path/to/arm-gnu-toolchain-14.2.rel1-darwin-arm64-arm-none-eabi/bin/
```

Official toolchain downloads: <https://developer.arm.com/downloads/-/arm-gnu-toolchain-downloads>
(on macOS: `brew install --cask gcc-arm-embedded`).

The link step prints RAM / FLASH usage (`--print-memory-usage`). Keep an eye
on RAM: the e-paper band buffers, task stacks and network buffers all live
in the 128 KB of SRAM.

### With the bootloader (Phase 6)

```bash
make bootloader               # → build/boot/bootloader.elf (0x08000000, 32 KB)
make OTA=1                    # → build/ota/dashboard.bin linked for slot A (0x08010000), patched
make flash-ota                # first install: bootloader + app + erase OTA metadata
make OTA=1 FW_VERSION=7       # → build/ota/openpane_v7.bin to push over the air
```

Plain `make` / `make flash` still produce a standalone image at
`0x08000000` that runs without the bootloader. Flashing it overwrites the
bootloader. Details: [phase6-ota.md](phase6-ota.md) §9.

## Host unit tests

```bash
make test
```

* Uses the host compiler (`clang++` by default, override with `HOST_CXX=g++`).
* Compiles every `tests/test_*.cpp` plus the portable sources in `lib/`.
* Runs with AddressSanitizer and UndefinedBehaviorSanitizer, so an
  out-of-bounds write in a parser fails the test run instead of corrupting
  memory silently.
* Useful doctest options:
  `build/host-tests/run_tests -tc="*wrap*"` (run matching cases),
  `-s` (show passing assertions), `-d` (durations).

### Writing a new test

```cpp
// tests/test_something.cpp
#include "doctest.h"
#include "something.hpp"      // from lib/

TEST_CASE("describes the behaviour") {
    CHECK(add(2, 2) == 4);
}
```

No registration needed: the Makefile picks up every `tests/test_*.cpp`.
If the code under test has a `.cpp` in `lib/`, add it to `LIB_SOURCES` in
the Makefile so both the firmware and the tests compile it.

## Serial console

USART2 → ST-LINK virtual COM port, 115200 8N1.

```bash
ls /dev/tty.usbmodem*
screen /dev/tty.usbmodem1103 115200      # quit: Ctrl-A then K
```

## Debugging

See the "Flashing & Debugging" section of the README for OpenOCD + GDB.
On a fault, the firmware prints CFSR/HFSR/PC; translate the PC with:

```bash
arm-none-eabi-addr2line -e build/dashboard.elf 0x0800XXXX
```
