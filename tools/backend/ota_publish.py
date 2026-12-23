#!/usr/bin/env python3
"""
ota_publish.py — push a firmware update to a device (Phase 6).

    make OTA=1 FW_VERSION=7
    python3 ota_publish.py --device dev1 ../../build/ota/openpane_v7.bin

What it does:
  1. reads the image and checks its FirmwareHeader (magic, size, CRC),
     exactly like the device will;
  2. serves the file over plain HTTP on --http-port (default 8000);
  3. publishes the trigger on openpane/<device>/ota (QoS 1, NOT retained):
       {"version":7,"host":"192.168.1.10","port":8000,
        "path":"/openpane_v7.bin","size":64260,"crc":"0x1A8A3495"}
  4. prints what the device reports on openpane/<device>/ota/status until
     it says "applied v7" (after its reboot) or something fails.

The device must be able to reach THIS computer at --serve-ip (auto-detected:
the address of the interface that routes to the broker).
"""
import functools
import http.server
import json
import os
import socket
import struct
import sys
import threading
import time
import zlib

from common import base_args, make_client

HEADER_OFFSET = 0x200
FW_MAGIC = 0x5746504F
CRC_FIELD = HEADER_OFFSET + 16


def read_header(data: bytes) -> tuple[int, int, int]:
    """Return (version, size, crc) after the same checks the device does."""
    magic, hver, version, size, crc = struct.unpack_from("<5I", data, HEADER_OFFSET)
    if magic != FW_MAGIC or hver != 1:
        sys.exit("no OpenPane firmware header — build with `make OTA=1`")
    if size != len(data):
        sys.exit(f"header says {size} bytes, file has {len(data)} — run tools/fw_patch.py")
    calc = zlib.crc32(data[:CRC_FIELD] + b"\0\0\0\0" + data[CRC_FIELD + 4:]) & 0xFFFFFFFF
    if calc != crc:
        sys.exit(f"CRC mismatch: header 0x{crc:08X}, computed 0x{calc:08X}")
    return version, size, crc


def local_ip_towards(host: str) -> str:
    # A UDP "connect" sends nothing; it only asks the OS which interface
    # (and so which source address) it would use to reach `host`.
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.connect((host if host != "localhost" else "8.8.8.8", 9))
        return s.getsockname()[0]


class QuietHandler(http.server.SimpleHTTPRequestHandler):
    # SimpleHTTPRequestHandler speaks HTTP/1.0 and sends Content-Length,
    # then closes the connection — exactly what the device expects.
    def log_message(self, fmt, *args):
        print(f"[http] {self.client_address[0]} {fmt % args}")


def main() -> None:
    ap = base_args(__doc__)
    ap.add_argument("image", help="patched image, e.g. build/ota/openpane_v7.bin")
    ap.add_argument("--http-port", type=int, default=8000)
    ap.add_argument("--serve-ip", help="address the device uses to reach this PC")
    ap.add_argument("--timeout", type=int, default=300, help="seconds to wait for the result")
    args = ap.parse_args()
    if args.device == "+":
        ap.error("--device is required")

    data = open(args.image, "rb").read()
    version, size, crc = read_header(data)
    directory, name = os.path.split(os.path.abspath(args.image))
    serve_ip = args.serve_ip or local_ip_towards(args.host)

    handler = functools.partial(QuietHandler, directory=directory)
    httpd = http.server.ThreadingHTTPServer(("0.0.0.0", args.http_port), handler)
    threading.Thread(target=httpd.serve_forever, daemon=True).start()
    print(f"[http] serving {name} ({size} bytes) at http://{serve_ip}:{args.http_port}/{name}")

    done = threading.Event()
    triggered = threading.Event()
    status_topic = f"openpane/{args.device}/ota/status"

    def on_message(_c, _u, msg):
        text = msg.payload.decode(errors="replace")
        if msg.retain and not triggered.is_set():
            print(f"[device] (last run) {text}")
            return                 # retained result of an earlier update
        print(f"[device] {text}")
        try:
            status = json.loads(text).get("status", "")
        except ValueError:
            return
        if status == f"applied v{version}":
            print("update complete")
            done.set()
        elif status not in ("downloading", "ok") and not status.startswith("applied"):
            print(f"update failed: {status}")
            done.set()

    client = make_client("openpane-ota")
    client.on_message = on_message
    client.connect(args.host, args.port)
    client.loop_start()
    client.subscribe(status_topic, qos=1)
    time.sleep(0.5)        # let retained status messages arrive before triggering

    trigger = {"version": version, "host": serve_ip, "port": args.http_port,
               "path": f"/{name}", "size": size, "crc": f"0x{crc:08X}"}
    payload = json.dumps(trigger, separators=(",", ":"))
    triggered.set()
    client.publish(f"openpane/{args.device}/ota", payload, qos=1).wait_for_publish(timeout=5)
    print(f"[mqtt] trigger sent: {payload}")

    if not done.wait(args.timeout):
        print(f"no result after {args.timeout} s — check the device console")
    client.loop_stop()
    client.disconnect()
    httpd.shutdown()


if __name__ == "__main__":
    main()
