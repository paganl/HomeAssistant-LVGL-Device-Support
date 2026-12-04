#!/usr/bin/env python3
"""Pretend to be a panel so the hub can be tried without hardware.

    pip install paho-mqtt
    python tools/fake_panel.py --host homeassistant.local --user panel --password secret

It connects with a last-will, announces itself with a hello and prints every
message the hub sends to the panel's own prefix.
"""

from __future__ import annotations

import argparse
import json

import paho.mqtt.client as mqtt


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--host", default="localhost")
    parser.add_argument("--port", type=int, default=1883)
    parser.add_argument("--user")
    parser.add_argument("--password")
    parser.add_argument("--base-topic", default="lvgl")
    parser.add_argument("--panel-id", default="sim-0001")
    parser.add_argument(
        "--set-target",
        nargs=2,
        metavar=("KEY", "TEMPERATURE"),
        help="after connecting, send a climate set_target intent for this zone key",
    )
    args = parser.parse_args()

    prefix = f"{args.base_topic}/panel/{args.panel_id}"
    hello = {
        "contract": 1,
        "hw": "simulator",
        "fw": "0.0.1",
        "screen": [800, 480],
        "pages": ["climate", "music", "lights", "energy", "ev", "winder"],
        "languages": ["en", "nl"],
        "config_rev": None,
    }

    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=args.panel_id)
    if args.user:
        client.username_pw_set(args.user, args.password)
    client.will_set(f"{prefix}/status", "offline", qos=1, retain=True)

    def on_connect(client, userdata, flags, reason_code, properties):
        print(f"connected: {reason_code}")
        client.subscribe(f"{prefix}/#", qos=1)
        client.publish(f"{prefix}/status", "online", qos=1, retain=True)
        client.publish(f"{prefix}/hello", json.dumps(hello), qos=1)
        if args.set_target:
            intent = {
                "id": "fake-1",
                "page": "climate",
                "action": "set_target",
                "key": args.set_target[0],
                "value": float(args.set_target[1]),
            }
            client.publish(f"{prefix}/cmd", json.dumps(intent), qos=1)

    def on_message(client, userdata, msg):
        print(f"{msg.topic}: {msg.payload.decode(errors='replace')}")

    client.on_connect = on_connect
    client.on_message = on_message
    client.connect(args.host, args.port)
    try:
        client.loop_forever()
    except KeyboardInterrupt:
        client.publish(
            f"{prefix}/status", "offline", qos=1, retain=True
        ).wait_for_publish()
        client.disconnect()


if __name__ == "__main__":
    main()
