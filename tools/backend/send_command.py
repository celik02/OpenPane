#!/usr/bin/env python3
"""
send_command.py — send a command to a device.

    python3 send_command.py --device dev1 refresh    # repaint the e-paper now
    python3 send_command.py --device dev1 weather    # fetch weather now

The device subscribes to openpane/<device>/cmd (QoS 1).
"""
from common import base_args, make_client


def main() -> None:
    ap = base_args(__doc__)
    ap.add_argument("command", help="refresh | weather")
    args = ap.parse_args()
    if args.device == "+":
        ap.error("--device is required for commands")

    client = make_client("openpane-cmd")
    client.connect(args.host, args.port)
    client.loop_start()
    info = client.publish(f"openpane/{args.device}/cmd", args.command, qos=1)
    info.wait_for_publish(timeout=5)
    client.loop_stop()
    client.disconnect()
    print(f"sent '{args.command}' to openpane/{args.device}/cmd")


if __name__ == "__main__":
    main()
