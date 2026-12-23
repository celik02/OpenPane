#!/usr/bin/env python3
"""
fake_device.py — pretend to be an OpenPane board, for testing the backend
without hardware. Publishes the same topics and JSON shape as the firmware
(src/net/net_task.cpp) and answers commands by printing them.

    python3 fake_device.py --device fake1
"""
import json
import math
import random
import time

from common import base_args, make_client


def main() -> None:
    ap = base_args(__doc__)
    ap.add_argument("--period", type=float, default=10.0, help="seconds between readings")
    args = ap.parse_args()
    dev = "fake1" if args.device == "+" else args.device
    base = f"openpane/{dev}"

    client = make_client(f"openpane-{dev}")
    # Same Last Will as the firmware: the broker announces "offline" for us.
    client.will_set(f"{base}/state", "offline", qos=0, retain=True)
    client.on_message = lambda _c, _u, m: print(f"command received: {m.payload.decode()}")
    client.connect(args.host, args.port, keepalive=60)
    client.subscribe(f"{base}/cmd", qos=1)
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
