"""Shared helpers for the OpenPane backend scripts."""
import argparse

import paho.mqtt.client as mqtt


def base_args(description: str) -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(description=description)
    ap.add_argument("--host", default="localhost", help="MQTT broker host")
    ap.add_argument("--port", type=int, default=1883)
    ap.add_argument("--device", default="+", help="device id, '+' = all devices")
    return ap


def make_client(client_id: str) -> mqtt.Client:
    # paho-mqtt 2.x requires choosing the callback API version explicitly.
    return mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=client_id)
