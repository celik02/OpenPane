#ifndef PANEL_HPP
#define PANEL_HPP

/* ---------------------------------------------------------------------------
 * panel.hpp — geometry and pixel format of the Waveshare 7.5" e-Paper (B) V2.
 *
 *   800 × 480 pixels, three colours: white, black, red.
 *   The controller (UC8179-class) keeps two 1-bit planes in its own RAM:
 *
 *     command 0x10  "old/BW" plane   bit 1 = white, 0 = black
 *     command 0x13  "new/red" plane  bit 1 = red,   0 = not red
 *
 *   Red wins: where the red bit is 1 the pixel is red whatever BW says.
 *   Bytes are row-major, MSB = leftmost pixel, 100 bytes per row.
 *
 *   !! These polarities follow Waveshare's EPD_7in5b_V2 reference code.
 *   !! If your panel shows an inverted image, swap BW_INK / BW_PAPER
 *   !! (and/or RED_INK / RED_PAPER) — nothing else needs to change.
 *
 * Why bands? A full frame is 800×480/8 = 48 000 bytes per plane, 96 KB for
 * both, out of 128 KB SRAM in total. Instead we render a horizontal strip
 * (a "band") of BAND_ROWS rows at a time into a small buffer, stream it to
 * the panel, and reuse the buffer for the next strip. Two band buffers let
 * the CPU draw band N+1 while DMA sends band N ("ping-pong").
 * ------------------------------------------------------------------------- */

#include <stdint.h>

namespace panel {

constexpr uint16_t WIDTH         = 800;
constexpr uint16_t HEIGHT        = 480;
constexpr uint16_t ROW_BYTES     = WIDTH / 8;               /* 100     */
constexpr uint16_t BAND_ROWS     = 60;                      /* divides 480 evenly */
constexpr uint16_t BAND_COUNT    = HEIGHT / BAND_ROWS;      /* 8       */
constexpr uint32_t BAND_BYTES    = uint32_t(ROW_BYTES) * BAND_ROWS;  /* 6000 */
constexpr uint32_t PLANE_BYTES   = uint32_t(ROW_BYTES) * HEIGHT;     /* 48000 */

static_assert(HEIGHT % BAND_ROWS == 0, "bands must tile the screen exactly");

/* Fill bytes for an empty (all paper) plane, and per-bit ink values. */
constexpr uint8_t BW_PAPER_BYTE  = 0xFF;   /* all white  */
constexpr uint8_t RED_PAPER_BYTE = 0x00;   /* no red     */
constexpr bool    BW_INK         = false;  /* black = 0  */
constexpr bool    RED_INK        = true;   /* red   = 1  */

} // namespace panel

#endif /* PANEL_HPP */
