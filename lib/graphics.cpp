/* ---------------------------------------------------------------------------
 * graphics.cpp — see graphics.hpp. Algorithms are the textbook integer ones
 * (Bresenham line, midpoint circle) so no floating point is needed.
 * ------------------------------------------------------------------------- */

#include "graphics.hpp"
#include <string.h>

Canvas::Canvas(uint8_t *buf, int16_t y0, int16_t rows, Plane plane, int16_t width)
    : buf_(buf), y0_(y0), rows_(rows), width_(width),
      row_bytes_(static_cast<int16_t>((width + 7) / 8)), plane_(plane)
{
}

void Canvas::clear()
{
    uint8_t paper = (plane_ == Plane::BW) ? panel::BW_PAPER_BYTE : panel::RED_PAPER_BYTE;
    memset(buf_, paper, static_cast<size_t>(rows_) * row_bytes_);
}

bool Canvas::bit_for(Color c) const
{
    if (plane_ == Plane::BW)
        return c == Color::BLACK ? panel::BW_INK : !panel::BW_INK;
    return c == Color::RED ? panel::RED_INK : !panel::RED_INK;
}

void Canvas::write_bit(int x, int y, bool value)
{
    /* Clip: anything outside the screen width or this band is ignored. */
    if (x < 0 || x >= width_ || y < y0_ || y >= y0_ + rows_)
        return;
    uint8_t *byte = buf_ + (y - y0_) * row_bytes_ + (x >> 3);
    uint8_t  mask = static_cast<uint8_t>(0x80u >> (x & 7));   /* MSB = leftmost */
    if (value)
        *byte |= mask;
    else
        *byte &= static_cast<uint8_t>(~mask);
}

bool Canvas::bit(int x, int y) const
{
    if (x < 0 || x >= width_ || y < y0_ || y >= y0_ + rows_)
        return false;
    return buf_[(y - y0_) * row_bytes_ + (x >> 3)] & (0x80u >> (x & 7));
}

void Canvas::pixel(int x, int y, Color c) { write_bit(x, y, bit_for(c)); }

void Canvas::hline(int x, int y, int w, Color c)
{
    if (!contains_row(y))   /* cheap reject: most lines miss most bands */
        return;
    for (int i = 0; i < w; ++i)
        pixel(x + i, y, c);
}

void Canvas::vline(int x, int y, int h, Color c)
{
    for (int i = 0; i < h; ++i)
        pixel(x, y + i, c);
}

void Canvas::line(int x0, int y0, int x1, int y1, Color c)
{
    /* Bresenham: step one pixel along the major axis each iteration and
     * keep an integer error term that says when to step the minor axis. */
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0;   /* negative */
    int sx = x0 < x1 ? 1 : -1;
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    while (true) {
        pixel(x0, y0, c);
        if (x0 == x1 && y0 == y1)
            break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void Canvas::rect(int x, int y, int w, int h, Color c)
{
    if (w <= 0 || h <= 0)
        return;
    hline(x, y, w, c);
    hline(x, y + h - 1, w, c);
    vline(x, y, h, c);
    vline(x + w - 1, y, h, c);
}

void Canvas::fill_rect(int x, int y, int w, int h, Color c)
{
    /* Only iterate over the rows that intersect this band. */
    int top = y > y0_ ? y : y0_;
    int bot = (y + h) < (y0_ + rows_) ? (y + h) : (y0_ + rows_);
    for (int row = top; row < bot; ++row)
        hline(x, row, w, c);
}

void Canvas::circle(int cx, int cy, int r, Color c)
{
    /* Midpoint circle: compute one octant, mirror it eight ways. */
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        pixel(cx + x, cy + y, c); pixel(cx - x, cy + y, c);
        pixel(cx + x, cy - y, c); pixel(cx - x, cy - y, c);
        pixel(cx + y, cy + x, c); pixel(cx - y, cy + x, c);
        pixel(cx + y, cy - x, c); pixel(cx - y, cy - x, c);
        ++y;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            --x;
            err += 2 * (y - x) + 1;
        }
    }
}

void Canvas::fill_circle(int cx, int cy, int r, Color c)
{
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        hline(cx - x, cy + y, 2 * x + 1, c);
        hline(cx - x, cy - y, 2 * x + 1, c);
        hline(cx - y, cy + x, 2 * y + 1, c);
        hline(cx - y, cy - x, 2 * y + 1, c);
        ++y;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            --x;
            err += 2 * (y - x) + 1;
        }
    }
}

int Canvas::glyph(int x, int y, char ch, const Font &f, Color c, int scale)
{
    const uint8_t *g = f.glyph(ch);
    int h = f.height * scale;
    /* Skip glyphs that do not touch this band at all — this is the hot path
     * when the same text is drawn 8 times (once per band). */
    if (g && y + h > y0_ && y < y0_ + rows_) {
        for (int row = 0; row < f.height; ++row) {
            const uint8_t *bits = g + row * f.row_bytes;
            for (int col = 0; col < f.width; ++col) {
                if (bits[col >> 3] & (0x80u >> (col & 7))) {
                    if (scale == 1)
                        pixel(x + col, y + row, c);
                    else
                        fill_rect(x + col * scale, y + row * scale, scale, scale, c);
                }
            }
        }
    }
    return x + f.width * scale;
}

int Canvas::text(int x, int y, const char *s, const Font &f, Color c, int scale)
{
    while (*s)
        x = glyph(x, y, *s++, f, c, scale);
    return x;
}

int Canvas::text_width(const char *s, const Font &f, int scale)
{
    return static_cast<int>(strlen(s)) * f.width * scale;
}

int Canvas::text_aligned(int x, int y, const char *s, const Font &f, Color c,
                         Align a, int scale)
{
    int w = text_width(s, f, scale);
    if (a == Align::CENTER)
        x -= w / 2;
    else if (a == Align::RIGHT)
        x -= w;
    return text(x, y, s, f, c, scale);
}
