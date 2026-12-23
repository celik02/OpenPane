# Phase 2 — E-Paper Display via SPI + DMA

Goal: draw text and graphics on the Waveshare 7.5" (B) panel from a
dedicated task, while every other task keeps running on time.

| Layer | Files |
| --- | --- |
| GPIO helpers | [inc/drivers/gpio.hpp](../inc/drivers/gpio.hpp) |
| SPI2 + DMA1 Stream 4 | [inc/drivers/spi2.hpp](../inc/drivers/spi2.hpp), [src/drivers/spi2.cpp](../src/drivers/spi2.cpp) |
| Panel driver | [inc/drivers/epd7in5b.hpp](../inc/drivers/epd7in5b.hpp), [src/drivers/epd7in5b.cpp](../src/drivers/epd7in5b.cpp) |
| Panel format | [lib/panel.hpp](../lib/panel.hpp) |
| Graphics | [lib/graphics.hpp](../lib/graphics.hpp), [lib/graphics.cpp](../lib/graphics.cpp) |
| Fonts | [lib/font.hpp](../lib/font.hpp), [lib/fonts/](../lib/fonts/), [tools/gen_font.py](../tools/gen_font.py) |
| Display service | [inc/display/display.hpp](../inc/display/display.hpp), [src/display/display.cpp](../src/display/display.cpp) |
| Demo screen | [lib/ui/demo_screen.cpp](../lib/ui/demo_screen.cpp) |
| PC preview | [tools/preview.cpp](../tools/preview.cpp) (`make preview`) |

---

## 1. Wiring

```
 Waveshare HAT          NUCLEO-F446RE (morpho / Arduino headers)
 ─────────────          ───────────────────────────────────────
 VCC  ───────────────── 3V3
 GND  ───────────────── GND
 DIN  ───────────────── PB15  SPI2_MOSI  (AF5)
 CLK  ───────────────── PB13  SPI2_SCK   (AF5)
 CS   ───────────────── PB12  GPIO out, active low
 DC   ───────────────── PB1   GPIO out   (0 = command, 1 = data)
 RST  ───────────────── PB2   GPIO out, active low
 BUSY ───────────────── PB14  GPIO in    (LOW = busy)
 PWR  ───────────────── PB10  GPIO out   (HIGH = panel powered; newer HAT revs)
```

Set the HAT's interface switch to **4-line SPI**. Check every pin against
UM1724 (the Nucleo-64 user manual) before powering up. PB13–PB15 are on
CN10 of the morpho header.

## 2. SPI2 in polling mode — `spi2_write_byte()`

Configuration in `spi2_init()` (RM0390 §26.3.3, "Configuring the SPI in
master mode"):

| Field | Value | Why |
| --- | --- | --- |
| `MSTR` | 1 | we generate the clock |
| `BR` | `011` → PCLK1/16 = 2.6 MHz | conservative for bring-up |
| `CPOL/CPHA` | 0/0 (mode 0) | panel samples on rising edge, clock idles low |
| `SSM/SSI` | 1/1 | CS is a GPIO; tell SPI its NSS input is high to avoid MODF |
| `DFF` | 0 | 8-bit frames, MSB first |

Two status flags matter:

* **TXE**: the data register is empty, so you can write the next byte.
  The previous byte may still be shifting out.
* **BSY**: the shifter is still busy. Wait for `TXE=1` **and** `BSY=0`
  before you change CS or DC, or the last byte is cut short.

Commands are sent with polling (a few bytes each). Image data uses DMA.

## 3. DMA — `spi2_write_dma()` and `DMA1_Stream4_IRQHandler`

From RM0390 Table 28 (DMA1 request mapping): **SPI2_TX = Stream 4,
Channel 0.**

```
 memory (band buffer) ──DMA1 S4──► SPI2->DR ──► MOSI
                          ▲
                          └── request each time SPI2 sets TXE (CR2.TXDMAEN)
```

To start a transfer:

1. Clear `EN` and wait until it reads 0. A stream can only be configured
   while it is off.
2. Clear all stream-4 flags in `HIFCR`. Streams 4–7 use the *high*
   registers. A leftover flag stops the stream from starting.
3. Set `PAR = &SPI2->DR`, `M0AR = buffer`, `NDTR = length`.
4. Set `CR` to: `CHSEL=0`, `DIR=01` (memory→peripheral), `MINC`, byte sizes,
   `TCIE`, `TEIE`.
5. Set `EN = 1`.

When the transfer completes, the ISR clears the flag and calls
`sem_dma_done.signal()`. The waiting task becomes READY. The ISR runs at
priority 6, which is in the kernel-aware range (≥ 5), so calling the
semaphore from it is allowed (see Phase 1 §7).

**TC is not the end of the transfer.** DMA "transfer complete" means the
last byte was *written into DR*. That byte still needs ~3 µs to shift out.
`spi2_dma_wait()` therefore also waits for `TXE && !BSY`.

## 4. The panel driver — `epd7in5b.cpp`

The sequence comes from Waveshare's `EPD_7in5b_V2.c`:

```
reset (RST low ≥ 2 ms)
0x01 power setting    07 07 3F 3F
0x06 booster          17 17 28 17
0x04 power on         → wait BUSY high
0x00 panel setting    0F            (KWR = black/white/red mode)
0x61 resolution       03 20 01 E0   (800 × 480)
0x15 dual SPI         00
0x50 VCOM/data intvl  11 07
0x60 TCON             22
0x10 + 48000 bytes    BW plane
0x13 + 48000 bytes    red plane
0x12 refresh          → wait BUSY high (~15–26 s)
0x02 power off, 0x07 A5 deep sleep
```

**BUSY without burning CPU.** `wait_busy()` checks the pin, then calls
`task_delay(20)`. During the long refresh the display task is BLOCKED almost
all the time, so status, blink and idle run normally. You can see this in
the `[status]` lines: the idle count keeps growing during refresh.

**Deep sleep.** After every frame the panel goes into deep sleep. The image
stays visible because e-paper holds it without power. The only way out of
deep sleep is a reset, so `epd_init()` runs again before each frame.

## 5. Framebuffer problem → banded rendering

```
full frame, both planes = 800 × 480 / 8 × 2 = 96 000 bytes
SRAM                                        = 131 072 bytes total
```

That leaves too little for stacks, network buffers and JSON. Instead:

* The screen is split into **8 bands of 60 rows**. One band of one plane is
  60 × 100 B = 6000 B.
* The scene function is called **once per band per plane** (16 times per
  frame) and draws *everything* every time. The `Canvas` silently drops
  pixels outside its band.
* **Two** band buffers (12 KB) let the CPU render band N+1 while DMA sends
  band N:

```
CPU:  R0 ─ R1 ─────── R2 ─────── R3 …
DMA:       D0 ─────── D1 ─────── D2 …
buf:  A    B          A          B
```

`send_plane()` in `display.cpp` is only 15 lines. Read it with this diagram
next to it.

**Cost.** Each band re-runs the whole scene, but `hline`, `fill_rect` and
`glyph` reject off-band work early, so the cost is close to drawing once.

## 6. Pixel format and colours — `lib/panel.hpp`

| Scene colour | BW plane bit (0x10) | Red plane bit (0x13) |
| --- | --- | --- |
| WHITE | 1 | 0 |
| BLACK | 0 | 0 |
| RED | 1 | 1 |

The scene says `Color::BLACK` / `RED` / `WHITE`, and the Canvas writes the
right bit for its plane. If the panel shows an inverted image, swap the
polarity constants in `panel.hpp`. Nothing else needs to change.

## 7. Graphics and fonts

* `Canvas`: pixel, hline/vline, Bresenham line, rect/fill_rect, midpoint
  circle/fill_circle, glyph/text (with integer scaling and alignment). All
  integer math, all clipping. Tested in `tests/test_graphics.cpp`.
* Fonts are **generated** from DejaVu Sans Mono by `tools/gen_font.py`: 1 bit
  per pixel, row-major, MSB = leftmost. They are `const`, so they live in
  flash. The 64 px digit font keeps only `' '..'9'` to save ~26 KB of flash
  (`--last 0x39`).

| Font | Cell | Use |
| --- | --- | --- |
| `mono14` | 8×17 | status bar, small text |
| `mono20` | 12×24 | body text |
| `mono28b` | 17×33 | headings |
| `mono64b` | 39×76 | big temperature digits |

## 8. The display service and Scene

```cpp
class DemoScene : public Scene {
    void prepare() override { LockGuard g(model_mutex); snap_ = model; }
    void draw(Canvas &c) override { draw_demo_screen(c, snap_); }
};
display_set_scene(&scene);
display_request_refresh();
```

* `prepare()` runs once per frame and copies the shared model under its
  mutex. `draw()` then runs 16 times on a consistent snapshot without
  holding any lock. That covers what the roadmap's "protect framebuffer with
  the mutex" item was for: the band buffers belong to the display task
  alone, so they need no mutex. The *model* is what needs one.
* `sem_refresh` is binary, so five requests during a refresh become one
  refresh, not five.
* Refreshes are rate-limited to `DISPLAY_MIN_REFRESH_MS` (180 s, as
  Waveshare recommends).

## 9. Preview on the PC

```bash
make preview && open build/preview.ppm
```

`tools/preview.cpp` runs the exact band loop from `display.cpp` and
combines the two planes into an RGB image. Use it to design screens without
flashing anything.

## 10. Validation checklist

1. **SPI bytes.** Put a logic analyzer on SCK/MOSI/CS/DC. The first bytes
   after reset should be `01 07 07 3F 3F`, `06 17 17 28 17`, `04`.
2. **DMA.** During `0x10`/`0x13` you should see 8 bursts of 6000 bytes,
   each with a short gap where the next band is rendered.
3. **BUSY.** It goes low after `0x04` and `0x12`, then high again.
4. **Image.** It should match `make preview`.
5. **No starvation.** `[status]` prints every 1000 ms and LD2 blinks
   steadily during the refresh.

`[display] frame N: data X ms, refresh Y ms` is printed for every frame.
Expect data ≈ 300–400 ms at 2.6 MHz and refresh ≈ 15–26 s.

## 11. Next steps

* Raise SPI to PCLK1/4 (10.5 MHz) once the wiring is proven.
* Partial refresh is possible on some revisions, but avoid it for the red
  plane.
* Route BUSY to EXTI and signal a semaphore instead of polling every 20 ms.
