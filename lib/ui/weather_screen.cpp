/* ---------------------------------------------------------------------------
 * weather_screen.cpp — layout (800 × 480):
 *
 *   ┌────────────────────────────────────────────────────────────────┐
 *   │ CITY (black bar, white text)                         Wed 14:05 │ 0-60
 *   ├──────────────────────────────┬─────────────────────────────────┤
 *   │                              │                                 │
 *   │   [icon]        21.6 °C      │  feels like   19.8 °C           │
 *   │                 (red, big)   │  min / max    17.0 / 23.4       │ 60-330
 *   │   light rain                 │  humidity     72 %              │
 *   │                              │  wind         4.1 m/s           │
 *   │                              │  pressure     1013 hPa          │
 *   ├──────────────────────────────┴─────────────────────────────────┤
 *   │ INDOOR  22.4 C  41 %  1006 hPa      (only if a sensor reports) │ 345-405
 *   ├────────────────────────────────────────────────────────────────┤
 *   │ status                                         updated 14:05   │ 430-480
 *   └────────────────────────────────────────────────────────────────┘
 * ------------------------------------------------------------------------- */

#include "ui/weather_screen.hpp"
#include "fonts/fonts.hpp"
#include <stdio.h>
#include <string.h>

/* ---- Icons: built from circles and lines only -------------------------- */

static void cloud(Canvas &c, int cx, int cy, int r, Color fill)
{
    /* Three overlapping discs + a flat base, outlined then filled. */
    for (int pass = 0; pass < 2; ++pass) {
        int grow = pass == 0 ? 3 : 0;
        Color col = pass == 0 ? Color::BLACK : fill;
        c.fill_circle(cx - r / 2, cy, r / 2 + grow, col);
        c.fill_circle(cx + r / 3, cy - r / 4, r * 2 / 3 + grow, col);
        c.fill_circle(cx + r, cy + r / 6, r / 3 + grow, col);
        c.fill_rect(cx - r / 2, cy, r + r / 2, r / 2 + grow, col);
    }
}

static void sun(Canvas &c, int cx, int cy, int r)
{
    c.fill_circle(cx, cy, r / 2, Color::RED);
    /* 8 rays: precomputed unit vectors × 1000 (cos/sin of k·45°). */
    static const int dx[8] = {1000, 707, 0, -707, -1000, -707, 0, 707};
    static const int dy[8] = {0, 707, 1000, 707, 0, -707, -1000, -707};
    for (int k = 0; k < 8; ++k) {
        int x0 = cx + dx[k] * (r * 6 / 10) / 1000, y0 = cy + dy[k] * (r * 6 / 10) / 1000;
        int x1 = cx + dx[k] * r / 1000,            y1 = cy + dy[k] * r / 1000;
        for (int w = -1; w <= 1; ++w)
            c.line(x0 + w, y0, x1 + w, y1, Color::RED);
    }
}

void draw_sky_icon(Canvas &c, int cx, int cy, int r, Sky sky)
{
    switch (sky) {
    case Sky::CLEAR:
        sun(c, cx, cy, r);
        break;
    case Sky::FEW_CLOUDS:
        sun(c, cx - r / 3, cy - r / 3, r * 2 / 3);
        cloud(c, cx + r / 6, cy + r / 4, r * 2 / 3, Color::WHITE);
        break;
    case Sky::CLOUDS:
        cloud(c, cx - r / 4, cy - r / 6, r * 3 / 4, Color::WHITE);
        break;
    case Sky::RAIN:
    case Sky::THUNDER:
        cloud(c, cx - r / 4, cy - r / 3, r * 3 / 4, Color::WHITE);
        for (int i = -1; i <= 1; ++i)
            c.line(cx + i * r / 3, cy + r / 3, cx + i * r / 3 - r / 6, cy + r * 3 / 4,
                   sky == Sky::THUNDER && i == 0 ? Color::RED : Color::BLACK);
        break;
    case Sky::SNOW:
        cloud(c, cx - r / 4, cy - r / 3, r * 3 / 4, Color::WHITE);
        for (int i = -1; i <= 1; ++i)
            c.fill_circle(cx + i * r / 3, cy + r * 2 / 3, 4, Color::BLACK);
        break;
    case Sky::MIST:
        for (int i = 0; i < 4; ++i)
            c.fill_rect(cx - r, cy - r / 2 + i * r / 3, 2 * r - (i & 1) * r / 2, 5, Color::BLACK);
        break;
    case Sky::UNKNOWN:
        c.circle(cx, cy, r / 2, Color::BLACK);
        c.text_aligned(cx, cy - mono28b.height / 2, "?", mono28b, Color::BLACK, Align::CENTER);
        break;
    }
}

/* "°" is not in the (ASCII-only) fonts: draw it as a small ring. */
static int degree_c(Canvas &c, int x, int y, const Font &f, Color col)
{
    int r = f.height / 10 + 2;
    c.circle(x + r, y + r + 2, r, col);
    c.circle(x + r, y + r + 2, r - 1, col);
    return c.text(x + 2 * r + 2, y, "C", f, col);
}

static void row(Canvas &c, int y, const char *label, const char *value)
{
    c.text(430, y, label, mono20, Color::BLACK);
    c.text(600, y, value, mono20, Color::BLACK);
}

void draw_weather_screen(Canvas &c, const WeatherScreenModel &m)
{
    const int W = panel::WIDTH;
    const WeatherData &w = m.weather;
    char buf[48], a[12], b[12];

    /* Header */
    c.fill_rect(0, 0, W, 60, Color::BLACK);
    c.text(20, 13, w.valid ? w.city : "OpenPane", mono28b, Color::WHITE);
    if (w.valid && w.dt) {
        char hhmm[6];
        format_hhmm(hhmm, w.dt, w.tz_offset_s);
        c.text_aligned(W - 20, 18, hhmm, mono20, Color::WHITE, Align::RIGHT);
    }

    if (!w.valid) {
        /* Offline / first-boot screen: still useful information. */
        c.text_aligned(W / 2, 180, "Waiting for weather data", mono28b, Color::BLACK, Align::CENTER);
        c.text_aligned(W / 2, 230, m.status, mono20, Color::RED, Align::CENTER);
    } else {
        /* Left: icon, big temperature, description */
        draw_sky_icon(c, 110, 150, 70, sky_from_icon(w.icon));

        /* mono64b only has ' '..'9', which covers "-", "." and digits. */
        format_c10(buf, sizeof buf, w.temp_c10);
        int x = c.text(200, 100, buf, mono64b, Color::RED);
        degree_c(c, x + 4, 104, mono28b, Color::RED);

        c.text(40, 250, w.description, mono28b, Color::BLACK);

        /* Divider + right-hand detail table */
        c.vline(400, 80, 230, Color::BLACK);
        format_c10(a, sizeof a, w.feels_c10);
        snprintf(buf, sizeof buf, "%s C", a);
        row(c, 95, "feels like", buf);
        format_c10(a, sizeof a, w.min_c10);
        format_c10(b, sizeof b, w.max_c10);
        snprintf(buf, sizeof buf, "%s / %s", a, b);
        row(c, 135, "min / max", buf);
        snprintf(buf, sizeof buf, "%ld %%", static_cast<long>(w.humidity));
        row(c, 175, "humidity", buf);
        format_c10(a, sizeof a, w.wind_ms10);
        snprintf(buf, sizeof buf, "%s m/s", a);
        row(c, 215, "wind", buf);
        snprintf(buf, sizeof buf, "%ld hPa", static_cast<long>(w.pressure_hpa));
        row(c, 255, "pressure", buf);
    }

    /* Indoor sensor strip (Phase 5) */
    if (m.indoor[0]) {
        c.fill_rect(20, 345, W - 40, 60, Color::BLACK);
        c.text(40, 358, "INDOOR", mono28b, Color::RED);
        c.text(200, 362, m.indoor, mono28b, Color::WHITE);
    }

    /* Status bar */
    c.hline(0, 430, W, Color::BLACK);
    c.text(20, 444, m.status, mono20, Color::BLACK);
    c.text_aligned(W - 20, 444, m.updated, mono20, Color::BLACK, Align::RIGHT);
}
