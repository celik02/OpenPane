#!/usr/bin/env python3
"""
fake_device.py — pretend to be an OpenPane board, for testing the backend
without hardware. Publishes the same topics and JSON shape as the firmware
(src/net/net_task.cpp) and answers commands by printing them.

It also plays the device side of an OTA update (Phase 6): it accepts a
trigger on openpane/<dev>/ota only for a higher version, downloads the
image over HTTP, checks size and CRC like src/ota/ota.cpp does, and
reports "downloading" → "ok" → "applied v<N>" on openpane/<dev>/ota/status.

    python3 fake_device.py --device fake1
    python3 ota_publish.py --device fake1 ../../build/ota/openpane_v7.bin
"""
import json
import math
import random
import threading
import time
import urllib.request

from ota_publish import read_header

from common import base_args, make_client


def main() -> None:
    ap = base_args(__doc__)
    ap.add_argument("--period", type=float, default=10.0, help="seconds between readings")
    ap.add_argument("--fw-version", type=int, default=6, help="firmware version to pretend to run")
    args = ap.parse_args()
    dev = "fake1" if args.device == "+" else args.device
    base = f"openpane/{dev}"

    client = make_client(f"openpane-{dev}")
    # Same Last Will as the firmware: the broker announces "offline" for us.
    client.will_set(f"{base}/state", "offline", qos=0, retain=True)
    state = {"version": args.fw_version, "busy": False}

    def report(status: str) -> None:
        body = json.dumps({"ver": state["version"], "status": status}, separators=(",", ":"))
        client.publish(f"{base}/ota/status", body, qos=1, retain=True)
        print(f"ota status: {status}")

    def do_ota(req: dict) -> None:
        report("downloading")
        try:
            url = f"http://{req['host']}:{req['port']}{req['path']}"
            data = urllib.request.urlopen(url, timeout=60).read()
            if len(data) != req["size"]:
                return report("size mismatch")
            version, _size, crc = read_header(data)   # exits on a bad header
            if crc != int(req["crc"], 16) or version != req["version"]:
                return report("CRC mismatch")
        except (OSError, SystemExit, KeyError, ValueError) as e:
            return report(f"download failed: {e}")
        finally:
            state["busy"] = False
        report("ok")
        time.sleep(2)                                 # "reboot"
        state["version"] = req["version"]
        report(f"applied v{req['version']}")

    def on_message(_c, _u, m):
        text = m.payload.decode(errors="replace")
        if not m.topic.endswith("/ota"):
            print(f"command received: {text}")
            return
        try:
            req = json.loads(text)
        except ValueError:
            return report("bad JSON")
        if req.get("version", 0) <= state["version"]:
            return report("downgrade")
        if state["busy"]:
            return
        state["busy"] = True
        # Never block the MQTT network thread with a download.
        threading.Thread(target=do_ota, args=(req,), daemon=True).start()

    client.on_message = on_message
    client.connect(args.host, args.port, keepalive=60)
    client.subscribe(f"{base}/cmd", qos=1)
    client.subscribe(f"{base}/ota", qos=1)
    client.loop_start()
    client.publish(f"{base}/state", "online", retain=True)

    start = time.time()
    try:
        while True:
            up = int(time.time() - start)
            reading = {
                "t": round(21.5 + 1.5 * math.sin(up / 300) + random.uniform(-0.05, 0.05), 2),
                "h": round(42 + 3 * math.cos(up / 400), 1),
                "p": round(1008 + random.uniform(-0.3, 0.3), 2),
                "src": "fake",
                "up": up,
            }
            client.publish(f"{base}/sensor", json.dumps(reading, separators=(",", ":")))
            print("published", reading)
            time.sleep(args.period)
    except KeyboardInterrupt:
        client.publish(f"{base}/state", "offline", retain=True).wait_for_publish()
        client.loop_stop()


if __name__ == "__main__":
    main()
