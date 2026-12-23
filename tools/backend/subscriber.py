#!/usr/bin/env python3
"""
subscriber.py — print OpenPane telemetry as it arrives, optionally log CSV.

    python3 subscriber.py --host 192.168.1.10
    python3 subscriber.py --csv readings.csv

Subscribes to openpane/<device>/sensor and openpane/<device>/state.
The device publishes JSON like  {"t":22.41,"h":41.2,"p":1006.53,"src":"bme280","up":123}
"""
import csv
import json
import sys
from datetime import datetime

from common import base_args, make_client


def main() -> None:
    ap = base_args(__doc__)
    ap.add_argument("--csv", help="append sensor readings to this CSV file")
    args = ap.parse_args()

    writer = None
    if args.csv:
        f = open(args.csv, "a", newline="")
        writer = csv.writer(f)
        if f.tell() == 0:
            writer.writerow(["time", "device", "t", "h", "p", "src", "up"])

    def on_connect(client, _userdata, _flags, reason_code, _props):
        print(f"connected to {args.host}:{args.port} ({reason_code})")
        client.subscribe(f"openpane/{args.device}/sensor")
        client.subscribe(f"openpane/{args.device}/state")

    def on_message(_client, _userdata, msg):
        now = datetime.now().strftime("%H:%M:%S")
        device = msg.topic.split("/")[1]
        text = msg.payload.decode(errors="replace")
        if msg.topic.endswith("/state"):
            print(f"{now}  {device:8} STATE  {text}{'  (retained)' if msg.retain else ''}")
            return
        try:
            d = json.loads(text)
        except json.JSONDecodeError:
            print(f"{now}  {device:8} bad JSON: {text!r}", file=sys.stderr)
            return
        print(f"{now}  {device:8} {d.get('t', '?'):>7} °C  {d.get('h', '?'):>5} %  "
              f"{d.get('p', '?'):>8} hPa  [{d.get('src')}] up {d.get('up')} s")
        if writer:
            writer.writerow([datetime.now().isoformat(timespec="seconds"), device,
                             d.get("t"), d.get("h"), d.get("p"), d.get("src"), d.get("up")])
            f.flush()

    client = make_client("openpane-subscriber")
    client.on_connect = on_connect
    client.on_message = on_message
    client.connect(args.host, args.port, keepalive=60)
    try:
        client.loop_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
