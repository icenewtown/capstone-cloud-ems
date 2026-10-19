"""Publish a harmless message within the configured scratch ACL and observe it.

Both publisher and subscriber use separate MQTT client IDs and TLS connections.
The topic is derived from MQTT_SCRATCH_TOPIC so this cannot target command or
device telemetry topics.
"""

import json
import logging
import os
import threading
import time
import uuid

from mqtt_transport import create_client


LOG = logging.getLogger("cloud_ems.mqtt_selftest")


def required(name: str) -> str:
    value = os.environ.get(name, "").strip()
    if not value:
        raise RuntimeError(f"Required environment variable is missing: {name}")
    return value


def main() -> None:
    logging.basicConfig(
        level=os.environ.get("LOG_LEVEL", "INFO").upper(),
        format="%(asctime)s %(levelname)s %(message)s",
    )
    scratch_filter = required("MQTT_SCRATCH_TOPIC")
    if not scratch_filter.endswith("/#") or "+" in scratch_filter:
        raise RuntimeError("MQTT_SCRATCH_TOPIC must be a single-prefix wildcard ending in /#")
    prefix = scratch_filter[:-2].rstrip("/")
    if not prefix.startswith("capstone/dev/"):
        raise RuntimeError("Refusing to publish outside the configured capstone/dev scratch namespace")

    token = uuid.uuid4().hex
    topic = f"{prefix}/codex-two-way-{token}"
    payload = json.dumps(
        {"schema_version": 1, "test": "ems-two-way-smoke", "nonce": token},
        separators=(",", ":"),
    ).encode("utf-8")
    received = threading.Event()
    subscribed = threading.Event()
    connected = threading.Event()
    received_payload: list[bytes] = []

    subscriber = create_client(f"ems-selftest-sub-{token[:16]}")
    publisher = create_client(f"ems-selftest-pub-{token[:16]}")

    def on_subscriber_connect(client, userdata, flags, reason_code, properties):
        if reason_code.is_failure:
            LOG.error("Subscriber CONNACK rejected: %s", reason_code)
            return
        connected.set()
        result, _mid = client.subscribe(topic, qos=1)
        if result != 0:
            LOG.error("Scratch subscribe request failed (rc=%s)", result)

    def on_subscribe(client, userdata, mid, reason_codes, properties):
        if any(code.is_failure for code in reason_codes):
            LOG.error("Scratch SUBACK rejected: %s", reason_codes)
            return
        subscribed.set()

    def on_message(client, userdata, message):
        received_payload.append(message.payload)
        received.set()

    subscriber.on_connect = on_subscriber_connect
    subscriber.on_subscribe = on_subscribe
    subscriber.on_message = on_message
    host = required("MQTT_HOST")
    port = int(os.environ.get("MQTT_PORT", "8883"))
    subscriber.connect(host, port, keepalive=30)
    subscriber.loop_start()
    try:
        if not connected.wait(10):
            raise RuntimeError("Subscriber did not connect within 10 seconds")
        if not subscribed.wait(10):
            raise RuntimeError("Broker did not grant the scratch-topic subscription")

        publisher.connect(host, port, keepalive=30)
        publisher.loop_start()
        info = publisher.publish(topic, payload, qos=1, retain=False)
        if info.rc != 0:
            raise RuntimeError(f"Scratch publish request failed (rc={info.rc})")
        info.wait_for_publish(timeout=10)
        if not info.is_published():
            raise RuntimeError("Scratch publish did not receive PUBACK within 10 seconds")
        if not received.wait(10):
            raise RuntimeError("Independent subscriber did not receive the scratch message")
        if received_payload[-1] != payload:
            raise RuntimeError("Subscriber received a payload different from the published test payload")
        LOG.info("PASS TLS/auth, scratch SUBACK, PUBACK, and independent receive; topic=%s", topic)
    finally:
        if publisher.is_connected():
            publisher.disconnect()
        publisher.loop_stop()
        if subscriber.is_connected():
            subscriber.disconnect()
        subscriber.loop_stop()
        time.sleep(0.1)


if __name__ == "__main__":
    main()
