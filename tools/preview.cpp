/* ---------------------------------------------------------------------------
 * preview.cpp — render a UI screen on the PC, exactly as the firmware does.
 *
 *   make preview   → build/preview-*.ppm  (open with Preview / GIMP)
 *   build/host-tests/preview <demo|weather|offline> <out.ppm>
 *
 * It runs the same band loop as display_task: for each plane and each band,
 * clear a 6 KB buffer, call the scene function, then copy the band into a
 * full-size plane. Finally both planes are combined into an RGB image using
 * the panel's rule (red bit wins, else BW bit picks white/black).
 *
 * If the preview looks right, the panel will too — except for polarity,
 * which only the real hardware can confirm (see lib/panel.hpp).
 * ------------------------------------------------------------------------- */

#include <stdio.h>
#include <string.h>
#include <initializer_list>
#include "graphics.hpp"
#include "ui/demo_screen.hpp"
#include "ui/weather_screen.hpp"

static uint8_t bw_plane[panel::PLANE_BYTES];
static uint8_t red_plane[panel::PLANE_BYTES];

static void draw(Canvas &c, const char *screen)
{
    static DemoModel demo{3725, 42, "WiFi 192.168.1.42  ping 18ms"};
    static WeatherScreenModel weather = [] {
        WeatherScreenModel m{};
        m.weather = {true, "Berlin", -5, -31, -10, 9, 93, 1012, 46, "light rain", "10d",
                     1734876000, 3600};
        snprintf(m.status, sizeof m.status, "WiFi 192.168.1.42");
        snprintf(m.updated, sizeof m.updated, "updated 15:00");
        snprintf(m.indoor, sizeof m.indoor, "22.4 C   41.2 %%   1006 hPa");
        return m;
    }();
    static WeatherScreenModel offline = [] {
        WeatherScreenModel m{};
        snprintf(m.status, sizeof m.status, "WiFi joining...");
        return m;
    }();

    if (strcmp(screen, "weather") == 0)      draw_weather_screen(c, weather);
    else if (strcmp(screen, "offline") == 0) draw_weather_screen(c, offline);
    else                                     draw_demo_screen(c, demo);
}

int main(int argc, char **argv)
{
    const char *screen = argc > 1 ? argv[1] : "demo";
    const char *out    = argc > 2 ? argv[2] : "build/preview.ppm";

    uint8_t band[panel::BAND_BYTES];
    for (Plane p : {Plane::BW, Plane::RED}) {
        uint8_t *dst = (p == Plane::BW) ? bw_plane : red_plane;
        for (int b = 0; b < panel::BAND_COUNT; ++b) {
            Canvas c(band, b * panel::BAND_ROWS, panel::BAND_ROWS, p);
            c.clear();
            draw(c, screen);
            memcpy(dst + b * panel::BAND_BYTES, band, panel::BAND_BYTES);
        }
    }

    FILE *f = fopen(out, "wb");
    if (!f) { perror(out); return 1; }
    fprintf(f, "P6\n%d %d\n255\n", panel::WIDTH, panel::HEIGHT);
    for (int y = 0; y < panel::HEIGHT; ++y) {
        for (int x = 0; x < panel::WIDTH; ++x) {
            size_t  i    = y * panel::ROW_BYTES + x / 8;
            uint8_t mask = 0x80 >> (x % 8);
            bool red   = ((red_plane[i] & mask) != 0) == panel::RED_INK;
            bool black = ((bw_plane[i]  & mask) != 0) == panel::BW_INK;
            uint8_t rgb[3];
            if (red)        { rgb[0] = 200; rgb[1] = 20;  rgb[2] = 20;  }
            else if (black) { rgb[0] = 20;  rgb[1] = 20;  rgb[2] = 20;  }
            else            { rgb[0] = 235; rgb[1] = 232; rgb[2] = 222; }
            fwrite(rgb, 1, 3, f);
        }
    }
    fclose(f);
    printf("wrote %s\n", out);
    return 0;
}
