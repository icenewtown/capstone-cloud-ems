"""Short-lived receive-only MQTT smoke test for the configured EMS account."""

import logging
import os
import time

from mqtt_transport import create_client


def required(name: str) -> str:
    value = os.environ.get(name, "").strip()
    if not value:
        raise RuntimeError(f"Missing environment variable: {name}")
    return value


def main() -> None:
    logging.basicConfig(
        level=os.environ.get("LOG_LEVEL", "INFO").upper(),
        format="%(asctime)s %(levelname)s %(message)s",
    )
    client = create_client(required("MQTT_CLIENT_ID"))
    connected = False
    subacks = 0

    def on_connect(client, userdata, flags, reason_code, properties):
        nonlocal connected
        if reason_code.is_failure:
            logging.error("CONNACK rejected: %s", reason_code)
            return
        connected = True
        logging.info("CONNACK accepted; subscribing to telemetry, ack, and status")
        for topic in (
            "capstone/v1/+/telemetry",
            "capstone/v1/+/ack",
            "capstone/v1/+/status",
        ):
            client.subscribe(topic, qos=1)

    def on_subscribe(client, userdata, mid, reason_codes, properties):
        nonlocal subacks
        subacks += 1
        logging.info("SUBACK: %s", reason_codes)

    def on_message(client, userdata, message):
        logging.info("Received topic=%s payload_bytes=%d", message.topic, len(message.payload))

    client.on_connect = on_connect
    client.on_subscribe = on_subscribe
    client.on_message = on_message
    client.connect_async(
        required("MQTT_HOST"), int(os.environ.get("MQTT_PORT", "8883")), 30
    )
    client.loop_start()
    duration_s = float(os.environ.get("MQTT_PROBE_DURATION_S", "60"))
    deadline = time.monotonic() + duration_s
    try:
        while time.monotonic() < deadline:
            time.sleep(0.25)
    except KeyboardInterrupt:
        logging.info("Probe stopped by operator")
    finally:
        client.loop_stop()
        client.disconnect()
    if not connected:
        raise SystemExit("No successful MQTT CONNACK during probe window")
    if subacks < 3:
        raise SystemExit(f"Only {subacks}/3 MQTT SUBACK responses received")


if __name__ == "__main__":
    main()
