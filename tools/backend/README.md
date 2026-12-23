# OpenPane backend (Phases 5–6)

Small PC-side tools for the MQTT pipeline:

```
STM32 ──USART1──► ESP8266 ──WiFi──► Mosquitto broker ──► subscriber.py / dashboard.py
                                         ▲
                       send_command.py ──┘  (openpane/<dev>/cmd)
```

## Topics

| Topic | Direction | Payload | Notes |
| --- | --- | --- | --- |
| `openpane/<dev>/sensor` | device → PC | `{"t":22.41,"h":41.2,"p":1006.53,"src":"bme280","up":123}` | every 10 s |
| `openpane/<dev>/state`  | device → PC | `online` / JSON heartbeat / `offline` | retained; `offline` is the Last Will |
| `openpane/<dev>/cmd`    | PC → device | `refresh`, `weather` | QoS 1 |
| `openpane/<dev>/ota`    | PC → device | `{"version":7,"host":"…","port":8000,"path":"/openpane_v7.bin","size":64308,"crc":"0x…"}` | Phase 6, QoS 1, not retained |
| `openpane/<dev>/ota/status` | device → PC | `{"ver":6,"status":"downloading"}` → `ok` → (reboot) `applied v7`, or an error | retained |

## Setup

```bash
cd tools/backend
python3 -m venv .venv && source .venv/bin/activate
pip install -r requirements.txt

# broker: either Docker …
docker compose up -d
# … or Homebrew
brew install mosquitto && mosquitto -c mosquitto.conf -v
```

Put the PC's LAN IP into `MQTT_HOST` in `inc/secrets.h` and reflash.

## Use

```bash
python3 subscriber.py --host localhost                 # live table
python3 subscriber.py --csv readings.csv               # + log to CSV
python3 dashboard.py --device dev1                     # live plot
python3 send_command.py --device dev1 refresh          # repaint e-paper now
mosquitto_sub -h localhost -t 'openpane/#' -v          # raw view (Phase 5 validation)
```

No hardware yet? `python3 fake_device.py --device fake1` publishes the same
topics and payloads as the firmware.

## Firmware update (Phase 6)

```bash
make OTA=1 FW_VERSION=7                                   # from the repo root
python3 ota_publish.py --device dev1 ../../build/ota/openpane_v7.bin
```

`ota_publish.py` checks the image header and CRC, serves the file over HTTP
on port 8000, sends the trigger and prints the device's progress until it
reports `applied v7`. The device must be able to reach your PC on that port
(firewall!). `fake_device.py` simulates the device side of this too. See
[docs/phase6-ota.md](../../docs/phase6-ota.md).

## Robustness checks

1. Stop the broker for two minutes, then start it again. The device logs
   `[mqtt] broker connection lost` and reconnects within 30 s. Other tasks
   carry on (`[status]` keeps printing).
2. Pull the ESP8266's power. The broker publishes the retained Last Will
   `offline` on `openpane/<dev>/state` after about 1.5× the keepalive (60 s).
3. If publishing stalls for 60 s while MQTT reports connected, the firmware
   watchdog resets the module (`[net] watchdog: …`).
