#ifndef SECRETS_H
#define SECRETS_H

/* ---------------------------------------------------------------------------
 * secrets.example.h — template for inc/secrets.h (which is gitignored).
 *
 *   cp inc/secrets.example.h inc/secrets.h
 *   # then edit inc/secrets.h with your real values
 *
 * Never commit secrets.h. If it is missing the build falls back to this
 * file (see src/net/net_task.cpp) and the device simply fails to join.
 * ------------------------------------------------------------------------- */

#define WIFI_SSID     "your-network"
#define WIFI_PASSWORD "your-password"

/* Phase 4 — OpenWeatherMap (free key: https://openweathermap.org/api) */
#define OWM_API_KEY   "your-openweathermap-key"
#define WEATHER_CITY  "London,GB"

#endif /* SECRETS_H */
