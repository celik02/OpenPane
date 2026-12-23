/* ---------------------------------------------------------------------------
 * weather_app.cpp — app_task for Phase 4: decides WHEN the panel refreshes.
 *
 *   1. wait for sem_content_ready (net_task fetched something)
 *   2. compare the new weather with what is currently on the panel
 *   3. only if something visible changed → display_request_refresh()
 *
 * A full refresh of this panel takes ~26 s, flashes the screen and wears
 * it, so "same numbers, newer timestamp" must not trigger one.
 * ------------------------------------------------------------------------- */

#include "app/content.hpp"
#include "display/display.hpp"
#include "net/wifi.hpp"
#include "sensor/sensor.hpp"
#include "ui/weather_screen.hpp"
#include "logger.hpp"
#include "rtos.hpp"
#include <stdio.h>
#include <string.h>

class WeatherScene : public Scene {
public:
    void prepare() override
    {
        ContentModel c = content_snapshot();
        WifiStatus   w = wifi_status();
        model_.weather = c.weather;

        if (c.last_error[0])
            snprintf(model_.status, sizeof model_.status, "! %s", c.last_error);
        else if (w.state == WifiState::CONNECTED)
            snprintf(model_.status, sizeof model_.status, "WiFi %s  MQTT %s", w.ip,
                     mqtt_is_up() ? "up" : "down");
        else
            snprintf(model_.status, sizeof model_.status, "WiFi %s", wifi_state_name(w.state));

        if (c.weather.valid && c.weather.dt) {
            char hhmm[6];
            format_hhmm(hhmm, c.weather.dt, c.weather.tz_offset_s);
            snprintf(model_.updated, sizeof model_.updated, "updated %s", hhmm);
        } else {
            model_.updated[0] = '\0';
        }

        /* Indoor line from the local sensor (hidden until a reading exists). */
        SensorData sd = sensor_latest();
        char t[12];
        format_c10(t, sizeof t, sd.temp_c100 / 10);     /* 0.01 °C → 0.1 °C */
        if (sd.source == SensorSource::BME280) {
            uint32_t h10 = (sd.hum_x1024 * 10 + 512) / 1024;
            snprintf(model_.indoor, sizeof model_.indoor, "%s C   %lu.%lu %%   %lu hPa", t,
                     static_cast<unsigned long>(h10 / 10), static_cast<unsigned long>(h10 % 10),
                     static_cast<unsigned long>(sd.press_pa_x256 / 25600));
        } else if (sd.source == SensorSource::INTERNAL) {
            snprintf(model_.indoor, sizeof model_.indoor, "MCU die %s C", t);
        } else {
            model_.indoor[0] = '\0';
        }
    }
    void draw(Canvas &c) override { draw_weather_screen(c, model_); }

private:
    WeatherScreenModel model_{};
};

static WeatherScene scene;

void app_task(void *)
{
    display_set_scene(&scene);
    display_request_refresh();          /* boot screen: "Waiting for weather data" */

    WeatherData shown{};                /* what the panel currently displays */
    while (true) {
        content_wait_changed(WAIT_FOREVER);
        ContentModel c = content_snapshot();
        if (!c.weather.valid)
            continue;                   /* errors alone do not repaint */

        if (weather_display_differs(c.weather, shown)) {
            log_printf("[app] weather changed -> refresh\r\n");
            shown = c.weather;
            display_request_refresh();
        } else {
            log_printf("[app] weather unchanged, no refresh\r\n");
        }
    }
}
