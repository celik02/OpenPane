#ifndef UI_WEATHER_SCREEN_HPP
#define UI_WEATHER_SCREEN_HPP

/* Phase 4 weather screen. Pure drawing from a WeatherScreenModel; the app
 * fills the model under its mutex in Scene::prepare(). */

#include "graphics.hpp"
#include "weather.hpp"

struct WeatherScreenModel {
    WeatherData weather;
    char        status[64];   /* bottom-left: WiFi / last error           */
    char        updated[24];  /* bottom-right: "updated 14:05"            */
    char        indoor[64];   /* Phase 5: local sensor line, "" = hidden  */
};

void draw_weather_screen(Canvas &c, const WeatherScreenModel &m);

/* Weather icon centred at (cx, cy), roughly 2r × 2r. */
void draw_sky_icon(Canvas &c, int cx, int cy, int r, Sky sky);

#endif
