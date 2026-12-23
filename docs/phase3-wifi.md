# Phase 3 — WiFi with the ESP8266 (AT firmware)

Goal: the STM32 joins a WiFi network, gets an IP address, pings 8.8.8.8
and resolves a DNS name. If the link drops, it reconnects without a reboot.

| Layer | Files | Host-tested |
| --- | --- | --- |
| RX ring buffer | [lib/ring_buffer.hpp](../lib/ring_buffer.hpp) | ✓ |
| USART1 driver (IRQ RX, DMA TX) | [src/drivers/usart1.cpp](../src/drivers/usart1.cpp) | |
| AT engine | [lib/net/at_engine.hpp](../lib/net/at_engine.hpp), [.cpp](../lib/net/at_engine.cpp) | ✓ (fake ESP) |
| ESP8266 command builders and parsers | [lib/net/esp_at.hpp](../lib/net/esp_at.hpp), [.cpp](../lib/net/esp_at.cpp) | ✓ |
| Backoff | [lib/backoff.hpp](../lib/backoff.hpp) | ✓ |
| Hardware glue | [src/net/esp8266.cpp](../src/net/esp8266.cpp) | |
| WiFi manager / net task | [src/net/net_task.cpp](../src/net/net_task.cpp), [inc/net/wifi.hpp](../inc/net/wifi.hpp) | |
| Credentials | `inc/secrets.h` (gitignored), template in [inc/secrets.example.h](../inc/secrets.example.h) | |

---

## 1. Wiring and power

```
ESP-01 / ESP8266        NUCLEO-F446RE
────────────────        ─────────────
TX   ─────────────────► PA10  USART1_RX (AF7)
RX   ◄───────────────── PA9   USART1_TX (AF7)
CH_PD/EN ◄───────────── PA8   GPIO out (LOW = off/reset)
VCC, CH_PD pull-up ──── separate 3.3 V LDO (≥ 500 mA) + 470 µF capacitor
GND ─────────────────── common GND with the Nucleo
```

**Power matters most.** The ESP8266 pulls ~300 mA spikes when it
transmits. The Nucleo's 3V3 pin cannot supply that cleanly. The result is
random resets, "ready" appearing mid-command, or garbage on RX. Use a
separate regulator and a bulk capacitor.

The ESP8266 is 3.3 V only. The STM32's pins are 3.3 V too, so no level
shifting is needed.

## 2. Credentials

```bash
cp inc/secrets.example.h inc/secrets.h   # then edit
```

`inc/secrets.h` is in `.gitignore`. Without it the build falls back to the
example file and prints a `#warning`.

## 3. USART1: interrupt RX into a ring buffer

At 115200 baud a byte arrives every 87 µs. The net task might be in the
middle of `snprintf`, or descheduled for a whole tick (1 ms = 11 bytes). So
every byte is grabbed in an interrupt and stored:

```
ESP TX ──► USART1 DR ──RXNE IRQ──► RingBuffer<2048> ──pop──► AtEngine
                          │
                          └── sem_rx.signal()   (wakes a blocked reader)
```

* **Ring buffer** (`lib/ring_buffer.hpp`): single producer (ISR), single
  consumer (task). It needs no locks, because each side writes only its own
  index. Indices are free-running 32-bit counters, so `head - tail` is the
  fill level even across wrap-around, and all N slots can be used.
* **`usart1_read_byte(timeout)`**: pop. If the buffer is empty, block on
  `sem_rx` with a timeout. The semaphore is binary, so it may be set from a
  byte already consumed; the loop just checks again.
* **Overrun (ORE)**: if a byte arrives before DR was read, the hardware
  sets ORE. ORE is cleared by reading SR then DR, which the ISR always does.
  If it didn't, the interrupt would refire forever and lock up the system.
* The RX IRQ priority is 5, the most urgent level that may still call the
  kernel.

**TX uses DMA2 Stream 7, Channel 4.** As with SPI, DMA-complete fires
when the last byte *entered* DR. The driver then waits for USART `TC`
(stop bit sent). A mutex makes `usart1_write` safe to call from more than
one task, though only the net task uses it.

## 4. The AT protocol

```
→ AT+CWJAP="home","secret"\r\n
← WIFI CONNECTED                ┐
← WIFI GOT IP                   │ informational lines
←                               ┘ (blank lines are ignored)
← OK                            ← final result
```

* Every command ends with exactly **one final line**: `OK`, `ERROR`,
  `FAIL`, `SEND OK` or `SEND FAIL`.
* `busy p...` means the module is still working on something. Wait and
  retry (`cmd()` in net_task does this up to 3 times).
* **URCs** (unsolicited result codes) can arrive at any time:
  `WIFI DISCONNECT`, `CLOSED`, `+IPD,…` (Phase 4).
* `AT+CIPSEND` answers with `> ` and **no newline**. A naive line reader
  would wait forever, so `LineReader` reports a lone `>` at the start of a
  line as `PROMPT` straight away.

## 5. The engine's layers

```
AtEngine::command("AT+CIFSR", 3000, handler)
   │  write "AT+CIFSR\r\n"
   │  loop until deadline:
   │     byte ← transport.read_byte(remaining)
   │     LineReader.feed(byte) → LINE / PROMPT / NONE
   │     at_classify(line)
   │        final?  → return OK / ERROR / FAIL / BUSY
   │        URC?    → urc handler
   │        else    → handler(line)   e.g. parse "+CIFSR:STAIP,\"…\""
   └─ deadline passed → TIMEOUT
```

`AtTransport` is an abstract class with three methods: `write`,
`read_byte(timeout)` and `now_ms`. The firmware implements it with USART1
(`Esp8266Transport`). The tests implement it with `FakeTransport`
([tests/fake_transport.hpp](../tests/fake_transport.hpp)), a scripted
fake ESP8266:

```cpp
FakeTransport t;
t.on("AT+CWJAP", "+CWJAP:3\r\n\r\nFAIL\r\n");   // when this is sent, reply that
AtEngine e(t);
CHECK(e.command("AT+CWJAP=\"x\",\"y\"", 20000) == AtStatus::FAIL);
```

The fake's clock jumps forward on empty reads, so timeout paths run in
microseconds. This is the main payoff of keeping the parser portable:
error paths can be tested without breaking real hardware.

## 6. ESP8266 commands used

| Command | Purpose | Interesting reply |
| --- | --- | --- |
| `AT` | alive? | `OK` |
| `ATE0` | turn off echo | |
| `AT+CWMODE=1` | station (client) mode | |
| `AT+CWAUTOCONN=0` | don't auto-join at boot; the firmware decides | |
| `AT+CWJAP="ssid","pwd"` | join | `+CWJAP:<1..4>` + `FAIL` on error |
| `AT+CIFSR` | own IP | `+CIFSR:STAIP,"192.168.1.42"` |
| `AT+PING="8.8.8.8"` | reachability | `+23` (AT 1.x) or `+PING:23` (2.x) |
| `AT+CIPDOMAIN="example.com"` | DNS | `+CIPDOMAIN:93.184.216.34` |
| `AT+CIPSTATUS` | link check | `STATUS:5` = no AP |

**Escaping**: inside quoted AT parameters, `"`, `,` and `\` must be
preceded by `\`. A password containing a comma otherwise fails in confusing
ways. `esp_escape()` handles this and is tested.

## 7. The WiFi manager (`net_task`)

```
RESETTING ──ok──► JOINING ──ok──► CONNECTED ──(WIFI DISCONNECT | STATUS:5)──┐
   ▲  │fail          │fail                                                  │
   │  ▼              ▼                                                      │
   └─ BACKOFF ◄──────┴──────────────────────────────────────────────────────┘
       wait 2 s, 4 s, 8 s … 120 s (±20 % jitter); hard reset after 3 failures
```

* **Single owner.** Only `net_task` talks to the ESP8266, so commands
  never interleave on the UART. Other tasks read `wifi_status()`, which is
  copied under a mutex.
* **Exponential backoff** (`lib/backoff.hpp`) avoids hammering the AP.
  **Jitter** stops many devices from retrying in lockstep after a router
  reboot.
* **While connected**, the task calls `at.poll(10000)` (sleeping on the RX
  semaphore and handling URCs) and then `AT+CIPSTATUS`.

## 8. Validation

Serial console after boot (with real credentials):

```
[net] joining "home"...
[net] ping 8.8.8.8: 18 ms
[net] DNS example.com -> 93.184.215.14
[net] connected, IP 192.168.1.42
[status] tick=… wifi=connected rxdrop=0 free: …
```

* LD2 blinks fast (100 ms) while disconnected and slowly (1 s) once
  connected.
* The e-paper footer shows `WiFi 192.168.1.42  ping 18ms` on the next
  refresh.
* **Reconnect test**: power-cycle the router. Expect `[net] URC: WIFI
  DISCONNECT`, `link lost`, growing `retry in … ms`, then a reconnect, all
  without a reboot. The status task keeps printing throughout.
* `rxdrop` in the status line should stay 0. If it grows, the net task
  is not draining the ring buffer fast enough.

## 9. Troubleshooting

| Symptom | Likely cause |
| --- | --- |
| "module not answering AT" | TX/RX swapped, wrong baud (some modules ship at 9600 or 74880), EN low |
| random `ready` lines mid-session | brown-out reset: fix the power supply |
| `+CWJAP:3` | SSID not found: 2.4 GHz only, check spelling/escaping |
| `+CWJAP:2` | wrong password |
| `ERROR` on `AT+PING` | old firmware without PING: the join still counts |
