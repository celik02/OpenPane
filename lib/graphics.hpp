#ifndef GRAPHICS_HPP
#define GRAPHICS_HPP

/* ---------------------------------------------------------------------------
 * graphics.hpp — 2D drawing into one *band* of one *plane* of the panel.
 *
 * A Canvas is a window onto rows [y0, y0 + rows) of the full 800×480 screen,
 * for one colour plane (BW or RED). All drawing calls take FULL-SCREEN
 * coordinates; anything outside the band is clipped away silently.
 *
 * That makes banded rendering trivial: the same scene function is called
 * once per band and per plane, and each call only "sees" the pixels that
 * fall into its band:
 *
 *     for plane in {BW, RED}:
 *         for band in 0..7:
 *             Canvas c(buf, band * 60, 60, plane);
 *             c.clear();
 *             draw_scene(c);      // draws everything; Canvas keeps only its rows
 *             send(buf);
 *
 * Colour handling: the scene says BLACK / RED / WHITE; the Canvas turns that
 * into the right bit for its plane (see panel.hpp for the polarities):
 *
 *               BW plane bit   RED plane bit
 *     WHITE         1 (paper)       0
 *     BLACK         0 (ink)         0
 *     RED           1               1 (ink)
 *
 * Portable: pure C++, no hardware — tested in tests/test_graphics.cpp and
 * rendered to a PNG on the PC by tools/preview (make preview).
 * ------------------------------------------------------------------------- */

#include <stdint.h>
#include "font.hpp"
#include "panel.hpp"

enum class Color : uint8_t { WHITE, BLACK, RED };
enum class Plane : uint8_t { BW, RED };

enum class Align : uint8_t { LEFT, CENTER, RIGHT };

class Canvas {
public:
    /* buf must hold rows * ROW_BYTES bytes. */
    Canvas(uint8_t *buf, int16_t y0, int16_t rows, Plane plane,
           int16_t width = panel::WIDTH);

    void clear();                                    /* fill with paper     */

    void pixel(int x, int y, Color c);
    void hline(int x, int y, int w, Color c);
    void vline(int x, int y, int h, Color c);
    void line(int x0, int y0, int x1, int y1, Color c);   /* Bresenham */
    void rect(int x, int y, int w, int h, Color c);       /* outline   */
    void fill_rect(int x, int y, int w, int h, Color c);
    void circle(int cx, int cy, int r, Color c);          /* midpoint  */
    void fill_circle(int cx, int cy, int r, Color c);

    /* Draw one glyph / a string with its top-left corner at (x, y).
     * `scale` enlarges each font pixel to scale×scale screen pixels.
     * Characters missing from the font advance the cursor but draw nothing.
     * Returns the x coordinate just after the last character. */
    int  glyph(int x, int y, char ch, const Font &f, Color c, int scale = 1);
    int  text(int x, int y, const char *s, const Font &f, Color c, int scale = 1);
    /* Text positioned relative to `x` (left edge, centre or right edge). */
    int  text_aligned(int x, int y, const char *s, const Font &f, Color c,
                      Align a, int scale = 1);

    /* Read back a pixel's bit as stored in this plane (true = bit set).
     * Mainly for tests. Coordinates outside the band return false. */
    bool bit(int x, int y) const;

    bool    contains_row(int y) const { return y >= y0_ && y < y0_ + rows_; }
    int16_t y0()    const { return y0_; }
    int16_t rows()  const { return rows_; }
    int16_t width() const { return width_; }
    Plane   plane() const { return plane_; }

    static int text_width(const char *s, const Font &f, int scale = 1);

private:
    void write_bit(int x, int y, bool value);
    /* Which bit value (or "leave alone") colour c means for this plane. */
    bool bit_for(Color c) const;

    uint8_t *buf_;
    int16_t  y0_, rows_, width_, row_bytes_;
    Plane    plane_;
};

#endif /* GRAPHICS_HPP */
