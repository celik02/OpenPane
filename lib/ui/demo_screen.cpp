/* ---------------------------------------------------------------------------
 * demo_screen.cpp — the Phase 2 validation screen.
 *
 * Note how this function knows nothing about bands: it draws the whole
 * screen every time and the Canvas throws away what is outside its band.
 * ------------------------------------------------------------------------- */

#include "ui/demo_screen.hpp"
#include "fonts/fonts.hpp"
#include <stdio.h>

void draw_demo_screen(Canvas &c, const DemoModel &m)
{
    const int W = panel::WIDTH;

    /* Header bar: white text on a black band. */
    c.fill_rect(0, 0, W, 56, Color::BLACK);
    c.text(20, 12, "OpenPane", mono28b, Color::WHITE);
    c.text_aligned(W - 20, 18, "Phase 2 - SPI + DMA", mono20, Color::WHITE, Align::RIGHT);
    c.fill_rect(0, 56, W, 6, Color::RED);

    /* Big live number in red. */
    char buf[48];
    snprintf(buf, sizeof buf, "%lu", static_cast<unsigned long>(m.frame));
    c.text(40, 90, buf, mono64b, Color::RED);
    c.text(40, 172, "frames drawn", mono20, Color::BLACK);

    snprintf(buf, sizeof buf, "uptime %lus", static_cast<unsigned long>(m.uptime_s));
    c.text(40, 205, buf, mono20, Color::BLACK);

    /* Shape test pattern on the right. */
    c.rect(420, 90, 340, 150, Color::BLACK);
    c.fill_circle(500, 165, 45, Color::RED);
    c.circle(500, 165, 55, Color::BLACK);
    c.line(580, 100, 750, 230, Color::BLACK);
    c.line(580, 230, 750, 100, Color::RED);
    c.fill_rect(640, 140, 40, 40, Color::BLACK);

    /* Font sampler — also shows band boundaries are seamless: text here
     * straddles the 240/300 band edges. */
    c.text(40, 262, "mono14: The quick brown fox jumps over the lazy dog 0123456789", mono14, Color::BLACK);
    c.text(40, 290, "mono20: ABCDEFGHIJKLM abcdefghijklm !@#$%", mono20, Color::BLACK);
    c.text(40, 322, "mono28b: Hello e-paper", mono28b, Color::RED);

    /* Footer. */
    c.hline(0, 430, W, Color::BLACK);
    c.text(20, 444, "800x480 BWR - 8 bands x 60 rows - ping-pong DMA", mono14, Color::BLACK);
    c.text_aligned(W - 20, 440, m.wifi, mono20, Color::BLACK, Align::RIGHT);

    /* Border to check that nothing is off by one at the screen edges. */
    c.rect(0, 0, W, panel::HEIGHT, Color::BLACK);
}
