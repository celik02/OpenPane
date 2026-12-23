/* Phase 2 / Layer 3 — Canvas drawing, clipping and plane encoding. */
#include "doctest.h"
#include "graphics.hpp"
#include "fonts/fonts.hpp"
#include <string.h>

namespace {
/* A small 16-row band starting at screen row 100. */
struct Band {
    uint8_t buf[16 * panel::ROW_BYTES];
    Canvas  bw{buf, 100, 16, Plane::BW};
};
struct RedBand {
    uint8_t buf[16 * panel::ROW_BYTES];
    Canvas  red{buf, 100, 16, Plane::RED};
};
} // namespace

TEST_CASE("clear fills the BW plane with white and the RED plane with no-red")
{
    Band b;    b.bw.clear();
    RedBand r; r.red.clear();
    for (uint8_t v : b.buf) CHECK(v == panel::BW_PAPER_BYTE);
    for (uint8_t v : r.buf) CHECK(v == panel::RED_PAPER_BYTE);
}

TEST_CASE("pixel uses MSB-first bit order within a row")
{
    Band b; b.bw.clear();
    b.bw.pixel(0, 100, Color::BLACK);
    b.bw.pixel(9, 100, Color::BLACK);
    CHECK(b.buf[0] == 0x7F);              /* bit 7 cleared = leftmost pixel black */
    CHECK(b.buf[1] == 0xBF);              /* x=9 → byte 1, bit 6                  */
    b.bw.pixel(799, 101, Color::BLACK);
    CHECK(b.buf[panel::ROW_BYTES + 99] == 0xFE);
}

TEST_CASE("colour → bit mapping per plane")
{
    Band b;    b.bw.clear();
    RedBand r; r.red.clear();
    for (Canvas *c : {&b.bw, &r.red}) {
        c->pixel(1, 100, Color::BLACK);
        c->pixel(2, 100, Color::RED);
        c->pixel(3, 100, Color::WHITE);
    }
    /* BW plane: black = 0, red and white = 1 */
    CHECK(b.bw.bit(1, 100) == panel::BW_INK);
    CHECK(b.bw.bit(2, 100) == !panel::BW_INK);
    CHECK(b.bw.bit(3, 100) == !panel::BW_INK);
    /* RED plane: only red = 1 */
    CHECK(r.red.bit(1, 100) == !panel::RED_INK);
    CHECK(r.red.bit(2, 100) == panel::RED_INK);
    CHECK(r.red.bit(3, 100) == !panel::RED_INK);
}

TEST_CASE("drawing outside the band or screen is clipped without touching memory")
{
    /* Surround the buffer with guard bytes; ASan would also catch overruns. */
    uint8_t mem[16 * panel::ROW_BYTES + 2];
    memset(mem, 0x5A, sizeof mem);
    Canvas c(mem + 1, 100, 16, Plane::BW);
    c.clear();
    c.pixel(-1, 105, Color::BLACK);
    c.pixel(800, 105, Color::BLACK);
    c.pixel(10, 99, Color::BLACK);
    c.pixel(10, 116, Color::BLACK);
    c.fill_rect(-50, 0, 1000, 1000, Color::BLACK);   /* covers everything */
    CHECK(mem[0] == 0x5A);
    CHECK(mem[sizeof mem - 1] == 0x5A);
    for (size_t i = 1; i < sizeof mem - 1; ++i) CHECK(mem[i] == 0x00);
}

TEST_CASE("a shape spanning two bands is split seamlessly")
{
    uint8_t a[16 * panel::ROW_BYTES], bb[16 * panel::ROW_BYTES];
    Canvas top(a, 0, 16, Plane::BW), bot(bb, 16, 16, Plane::BW);
    top.clear(); bot.clear();
    for (Canvas *c : {&top, &bot})
        c->vline(5, 10, 12, Color::BLACK);             /* rows 10..21 */
    for (int y = 0; y < 32; ++y) {
        bool expect_black = (y >= 10 && y <= 21);
        const Canvas &c = (y < 16) ? top : bot;
        CAPTURE(y);
        CHECK((c.bit(5, y) == panel::BW_INK) == expect_black);
    }
}

TEST_CASE("line endpoints are both drawn (Bresenham)")
{
    Band b; b.bw.clear();
    b.bw.line(10, 101, 30, 110, Color::BLACK);
    CHECK(b.bw.bit(10, 101) == panel::BW_INK);
    CHECK(b.bw.bit(30, 110) == panel::BW_INK);
    /* exactly one pixel per column for a shallow line */
    for (int x = 10; x <= 30; ++x) {
        int n = 0;
        for (int y = 100; y < 116; ++y) n += (b.bw.bit(x, y) == panel::BW_INK);
        CAPTURE(x);
        CHECK(n == 1);
    }
}

TEST_CASE("rect outline leaves the interior untouched")
{
    Band b; b.bw.clear();
    b.bw.rect(20, 102, 10, 6, Color::BLACK);
    CHECK(b.bw.bit(20, 102) == panel::BW_INK);
    CHECK(b.bw.bit(29, 107) == panel::BW_INK);
    CHECK(b.bw.bit(25, 104) != panel::BW_INK);
}

TEST_CASE("text advances by the font width and reports widths")
{
    Band b; b.bw.clear();
    int end = b.bw.text(0, 100, "AB", mono14, Color::BLACK);
    CHECK(end == 2 * mono14.width);
    CHECK(Canvas::text_width("hello", mono20) == 5 * mono20.width);
    CHECK(Canvas::text_width("hi", mono20, 3) == 2 * mono20.width * 3);
}

TEST_CASE("glyph actually puts ink down, and space does not")
{
    uint8_t buf[40 * panel::ROW_BYTES];
    Canvas c(buf, 0, 40, Plane::BW);
    c.clear();
    c.glyph(0, 0, ' ', mono14, Color::BLACK);
    int ink = 0;
    for (int y = 0; y < mono14.height; ++y)
        for (int x = 0; x < mono14.width; ++x) ink += (c.bit(x, y) == panel::BW_INK);
    CHECK(ink == 0);
    c.glyph(0, 0, 'W', mono14, Color::BLACK);
    for (int y = 0; y < mono14.height; ++y)
        for (int x = 0; x < mono14.width; ++x) ink += (c.bit(x, y) == panel::BW_INK);
    CHECK(ink > 10);
}

TEST_CASE("characters outside a trimmed font are skipped but still advance")
{
    CHECK(mono64b.has('7'));
    CHECK_FALSE(mono64b.has('A'));
    uint8_t buf[80 * panel::ROW_BYTES];
    Canvas c(buf, 0, 80, Plane::BW);
    c.clear();
    CHECK(c.text(0, 0, "A", mono64b, Color::BLACK) == mono64b.width);
    for (uint8_t v : buf) CHECK(v == panel::BW_PAPER_BYTE);
}

TEST_CASE("right and centre alignment")
{
    Band b; b.bw.clear();
    int end = b.bw.text_aligned(400, 100, "abcd", mono14, Color::BLACK, Align::RIGHT);
    CHECK(end == 400);
    end = b.bw.text_aligned(400, 100, "abcd", mono14, Color::BLACK, Align::CENTER);
    CHECK(end == 400 + 2 * mono14.width);
}
