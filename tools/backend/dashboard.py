#!/usr/bin/env python3
"""
dashboard.py — live plot of temperature and humidity from MQTT.

    python3 dashboard.py --host 192.168.1.10 --device dev1

A deliberately small "dashboard": matplotlib redraws once a second from a
rolling buffer filled by the MQTT callback thread. For a production-style
setup, use Node-RED or InfluxDB + Grafana fed from the same topics.
"""
import json
import threading
import time
from collections import deque

import matplotlib.pyplot as plt
from matplotlib.animation import FuncAnimation

from common import base_args, make_client


def main() -> None:
    ap = base_args(__doc__)
    ap.add_argument("--points", type=int, default=360, help="samples kept on screen")
    args = ap.parse_args()

    lock = threading.Lock()
    ts, temps, hums = (deque(maxlen=args.points) for _ in range(3))
    t0 = time.time()

    def on_message(_c, _u, msg):
        try:
            d = json.loads(msg.payload)
        except json.JSONDecodeError:
            return
        with lock:
            ts.append((time.time() - t0) / 60)
            temps.append(d.get("t"))
            hums.append(d.get("h"))

    client = make_client("openpane-dashboard")
    client.on_message = on_message
    client.connect(args.host, args.port)
    client.subscribe(f"openpane/{args.device}/sensor")
    client.loop_start()

    fig, (ax_t, ax_h) = plt.subplots(2, 1, sharex=True, figsize=(9, 6))
    fig.suptitle(f"OpenPane — openpane/{args.device}/sensor")
    (line_t,) = ax_t.plot([], [], color="tab:red")
    (line_h,) = ax_h.plot([], [], color="tab:blue")
    ax_t.set_ylabel("°C")
    ax_h.set_ylabel("%RH")
    ax_h.set_xlabel("minutes")

    def update(_frame):
        with lock:
            x, yt, yh = list(ts), list(temps), list(hums)
        line_t.set_data(x, yt)
        line_h.set_data(x, yh)
        for ax in (ax_t, ax_h):
            ax.relim()
            ax.autoscale_view()
        return line_t, line_h

    _anim = FuncAnimation(fig, update, interval=1000, cache_frame_data=False)
    plt.show()
    client.loop_stop()


if __name__ == "__main__":
    main()
