# Phase 5 — Sensor, MQTT and a PC Backend

Goal: the STM32 reads a sensor and publishes the readings over MQTT, and a
PC shows them live. The same MQTT link carries commands back to the device.

```
sensor_task (I2C1) ─► SensorData ─► net_task ─AT+MQTTPUBRAW─► ESP8266 ─► Mosquitto
                                       ▲                                    │
                                       └──── +MQTTSUBRECV (cmd) ◄───────────┤
                                                                            ▼
                                            subscriber.py · dashboard.py · send_command.py
```

| Piece | Files | Host-tested |
| --- | --- | --- |
| BME280 compensation + internal sensor maths | [lib/sensor/bme280_comp.cpp](../lib/sensor/bme280_comp.cpp) | ✓ (datasheet example) |
| Sensor JSON payload | [lib/sensor/sensor_data.cpp](../lib/sensor/sensor_data.cpp) | ✓ |
| I2C1 driver | [src/drivers/i2c1.cpp](../src/drivers/i2c1.cpp) | |
| Sensor task (BME280 / ADC fallback) | [src/sensor/sensor_task.cpp](../src/sensor/sensor_task.cpp) | |
| MQTT AT builders + URC parser | [lib/net/mqtt_at.cpp](../lib/net/mqtt_at.cpp) | ✓ |
| MQTT session | [src/net/mqtt_client.cpp](../src/net/mqtt_client.cpp) | |
| Scheduling, commands, watchdog | [src/net/net_task.cpp](../src/net/net_task.cpp) | |
| PC backend | [tools/backend/](../tools/backend/README.md) | |

---

## 1. Sensor: BME280 on I2C1, with a fallback

```
BME280 breakout     NUCLEO
VIN  ─────────────  3V3
GND  ─────────────  GND
SCL  ─────────────  PB8  (AF4, open-drain)
SDA  ─────────────  PB9  (AF4, open-drain)
SDO  ─── GND → address 0x76  (to 3V3 → 0x77; both are probed)
```

If no BME280 answers with chip-id `0x60`, the sensor task falls back to the
STM32's **internal temperature sensor** (ADC1 channel 18). You can test the
whole MQTT pipeline with no extra parts. It measures the die temperature,
which runs warmer than the room.

### I2C on the STM32F4 (RM0390 §24)

The F4 I2C block is driven by events, and the order of register accesses
is part of the protocol:

* `ADDR` is cleared by reading **SR1 then SR2**.
* The ACK/NACK for a byte is decided *before* you read the previous byte.
  That is why there are three receive procedures (1 byte, 2 bytes with
  `POS`, N bytes with `BTF`), and `i2c1_read_reg()` follows them exactly.
* Every wait has a 10 ms timeout. A missing sensor (NACK → `AF`) returns
  `false` instead of hanging the task.

Timing at PCLK1 = 42 MHz, standard mode 100 kHz:
`CCR = 42 MHz / (2 × 100 kHz) = 210`, `TRISE = 42 + 1`.

### Compensation (the interesting part)

The BME280 does not output degrees. It outputs raw ADC counts plus 18
per-chip calibration constants stored in its NVM. Bosch's integer formulas
combine them, temperature first, because it produces `t_fine`, which the
pressure and humidity formulas use.

`tests/test_bme280.cpp` checks the code against the datasheet's worked
example: `adc_T = 519888 → 25.08 °C`, `adc_P = 415148 → 100653.27 Pa`.

Two traps the tests guard against:

* **H4/H5 are 12-bit values packed across nibbles** of registers
  0xE4–0xE6. They are the most common source of wrong humidity readings.
* **Undefined behaviour**: the datasheet left-shifts negative numbers.
  UBSan in `make test` flagged it, and the code now multiplies by 2ⁿ
  instead, with the same result.

Forced mode: each reading triggers one conversion (~10 ms), then the chip
sleeps. That keeps self-heating negligible.

## 2. MQTT through the ESP8266

ESP-AT firmware **2.x** contains an MQTT client, so we drive it with AT
commands instead of implementing the MQTT wire protocol.

> The older ESP8266 "non-OS AT 1.7" firmware has no MQTT commands. If
> `AT+MQTTUSERCFG` returns `ERROR`, flash ESP-AT 2.2 for ESP8266 with
> esptool. Plain AT, HTTP and WiFi keep working with either firmware.

### Connect sequence — `mqtt_connect()`

```
AT+MQTTCLEAN=0                                   (drop a stale session, ignore error)
AT+MQTTUSERCFG=0,1,"openpane-dev1","","",0,0,""  scheme 1 = MQTT over TCP
AT+MQTTCONNCFG=0,60,0,"openpane/dev1/state","offline",0,1   keepalive + Last Will
AT+MQTTCONN=0,"192.168.1.10",1883,0              reconnect = 0 (we own reconnects)
AT+MQTTSUB=0,"openpane/dev1/cmd",1
AT+MQTTPUBRAW=0,"openpane/dev1/state",6,0,1  → > → online → +MQTTPUB:OK   (retained)
```

* **Last Will**: if the device disappears without a clean disconnect
  (power cut, crash), the *broker* publishes `offline` on the state topic.
  Retained, so a dashboard that subscribes later still sees it.
* **PUBRAW instead of PUB**: the payload goes raw after a `>` prompt, so
  JSON quotes and commas need no escaping.
* **Auto-reconnect off**: two layers (module and firmware) both
  reconnecting would fight each other. The net task is the only place that
  decides.

### Receiving commands

Messages arrive as URCs, possibly in the middle of another command:

```
+MQTTSUBRECV:0,"openpane/dev1/cmd",7,refresh
```

The engine now classifies `+MQTT…` lines as `AtLine::MQTT` and always sends
them to the URC handler (tested: a message arriving during `AT+CIPSTATUS`).
`mqtt_parse_subrecv()` splits on the announced `<len>`, so payloads may
contain commas.

The handler runs **inside** whatever AT call is in progress, so it must not
send AT commands itself. It only sets flags or signals semaphores:

| Command | Effect |
| --- | --- |
| `refresh` | `display_request_refresh()` |
| `weather` | `force_fetch = true` → net loop fetches immediately |

## 3. One loop, many jobs — the net task scheduler

```
while connected:
    weather due?   → fetch_weather()                 every 10 min (or forced)
    MQTT down?     → mqtt_connect()                  retry every 30 s
    sensor due?    → publish openpane/dev/sensor     every 10 s
    state due?     → publish openpane/dev/state      every 60 s (retained)
    watchdog       → nothing published for 60 s? → reset the ESP8266
    at.poll(1000)  → handle URCs (commands, disconnects) for up to 1 s
    every 10 s     → AT+CIPSTATUS link check
```

Each job keeps a "next due" tick and is compared with `tick_reached()`, so
it is wrap-safe. A single owner and a single loop means no two AT
exchanges can ever interleave.

## 4. The PC side — `tools/backend/`

See [tools/backend/README.md](../tools/backend/README.md). Quick version:

```bash
cd tools/backend && pip install -r requirements.txt
docker compose up -d                      # Mosquitto on :1883
python3 subscriber.py                     # live table (+ --csv log)
python3 dashboard.py --device dev1        # live matplotlib plot
python3 send_command.py --device dev1 refresh
python3 fake_device.py                    # no hardware? simulate one
```

## 5. On the device

* The weather screen gains an **INDOOR** strip (BME280: temperature,
  humidity, pressure; fallback: MCU die temperature).
* The status bar shows `WiFi <ip>  MQTT up/down`, and so does the
  `[status]` line on the console.

## 6. Validation

1. `mosquitto_sub -h localhost -t 'openpane/#' -v` shows `sensor` messages
   every 10 s and a retained `state` heartbeat.
2. Compare temperature and humidity with a reference thermometer. Expect
   ±1 °C, ±3 %RH.
3. `send_command.py … refresh` makes the panel repaint (after the 180 s
   rate limit).
4. **Broker restart**: `[mqtt] broker connection lost`, then a reconnect
   within 30 s, with no reboot.
5. **WiFi loss**: Phase 3 reconnect logic, then MQTT reconnects too.
6. During all of this, `[status]` keeps printing once a second, LD2 keeps
   blinking, and the display still refreshes: the other tasks are
   unaffected.

## 7. Not done here / ideas

* TLS to the broker (ESP-AT supports scheme 2–5) would need certificates
  flashed into the module.
* The heartbeat could include RSSI (`AT+CWJAP?` reports it).
* InfluxDB + Grafana or Node-RED can subscribe to the same topics with no
  firmware change.
* The Python tools were syntax-checked but not run against a live broker
  in this environment.
