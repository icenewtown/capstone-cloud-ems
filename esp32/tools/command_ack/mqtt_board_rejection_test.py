"""Observe or send one 1 W command to a power-locked STM32 through ESP32.

This is a manual diagnostic. It requires the board rejection-test firmware,
an authorized MQTT publisher, and a local password file outside Git.
"""

import argparse
from datetime import datetime, timedelta, timezone
import json
from pathlib import Path
import queue
import time
import uuid

import paho.mqtt.client as mqtt

ROOT = "capstone/v1/esp32-002"


def utc_text(value):
    return value.isoformat(timespec="milliseconds").replace("+00:00", "Z")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--password-file", type=Path, required=True)
    parser.add_argument("--ca", type=Path, default=Path(__file__).resolve().parents[2] / "certs" / "ca.crt")
    parser.add_argument("--username", default="ems")
    parser.add_argument("--observe-only", action="store_true")
    parser.add_argument("--observe-link-drop", action="store_true")
    parser.add_argument("--clock-offset-seconds", type=float, default=0.0,
                        help="Reference UTC minus local UTC, measured just before running")
    args = parser.parse_args()
    password = args.password_file.read_text(encoding="utf-8").strip()
    if not password or not args.ca.is_file():
        raise RuntimeError("Local MQTT password or CA certificate missing")

    messages = queue.Queue()
    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2,
                         client_id="cap2-board-check-" + uuid.uuid4().hex[:12],
                         protocol=mqtt.MQTTv311)
    client.username_pw_set(args.username, password)
    client.tls_set(ca_certs=str(args.ca.resolve()))

    def on_connect(connected, _userdata, _flags, reason, _properties):
        if reason.is_failure:
            messages.put(("connect_error", str(reason)))
            return
        for suffix in ("status", "ack"):
            rc, _mid = connected.subscribe(ROOT + "/" + suffix, qos=1)
            if rc != mqtt.MQTT_ERR_SUCCESS:
                messages.put(("subscribe_error", suffix))

    def on_subscribe(_client, _userdata, _mid, codes, _properties):
        if any(code.is_failure for code in codes):
            messages.put(("subscribe_error", "broker denied"))

    def on_message(_client, _userdata, message):
        try:
            payload = json.loads(message.payload)
        except (ValueError, UnicodeDecodeError):
            return
        if isinstance(payload, dict) and payload.get("device_id") == "esp32-002":
            messages.put((message.topic.rsplit("/", 1)[-1], payload))

    client.on_connect = on_connect
    client.on_subscribe = on_subscribe
    client.on_message = on_message
    client.connect("120.55.184.134", 8883, keepalive=30)
    client.loop_start()
    try:
        deadline = time.monotonic() + 30
        status = None
        last_status = None
        while time.monotonic() < deadline:
            try:
                kind, payload = messages.get(timeout=0.5)
            except queue.Empty:
                continue
            if kind.endswith("error"):
                raise RuntimeError(f"MQTT {kind}: {payload}")
            if kind != "status":
                continue
            last_status = payload
            if (payload.get("firmware") == "capstone-board-rejection-test-v1"
                    and payload.get("command_handling") == "stm32_rejection_test"
                    and payload.get("execution_mode") == "diagnostic"
                    and payload.get("stm32_uart_link_fresh") is True
                    and payload.get("stm32_power_armed") is False
                    and payload.get("hardware_control_ready") is False):
                timestamp = datetime.fromisoformat(payload["timestamp_utc"].replace("Z", "+00:00"))
                reference_now = datetime.now(timezone.utc) + timedelta(seconds=args.clock_offset_seconds)
                if abs((reference_now - timestamp).total_seconds()) < 30:
                    status = payload
                    break
        if status is None:
            if last_status:
                print("LAST_STATUS firmware={} handling={} link={} armed={} ready={} timestamp={} status_seq={} frame_seq={} host_utc={}".format(
                    last_status.get("firmware"), last_status.get("command_handling"),
                    last_status.get("stm32_uart_link_fresh"),
                    last_status.get("stm32_power_armed"),
                    last_status.get("hardware_control_ready"),
                    last_status.get("timestamp_utc"), last_status.get("sequence"),
                    last_status.get("stm32_frame_sequence"),
                    utc_text(datetime.now(timezone.utc))), flush=True)
            raise RuntimeError("No fresh locked board status at Broker")
        print("STATUS_OK boot_id={} frame={} fault=0x{:08X}".format(
            status["boot_id"], status["stm32_frame_sequence"],
            status["stm32_fault_mask"]), flush=True)
        if args.observe_link_drop:
            print("LINK_DROP_READY", flush=True)
            initial_sequence = status["sequence"]
            saw_stale = False
            deadline = time.monotonic() + 30
            while time.monotonic() < deadline:
                try:
                    kind, payload = messages.get(timeout=0.5)
                except queue.Empty:
                    continue
                if (kind != "status" or payload.get("boot_id") != status["boot_id"]
                        or payload.get("sequence", 0) <= initial_sequence):
                    continue
                fresh = payload.get("stm32_uart_link_fresh")
                if fresh is False and not saw_stale:
                    saw_stale = True
                    print("LINK_STALE_REPORTED", flush=True)
                elif fresh is True and saw_stale:
                    print("LINK_RECOVERED_REPORTED", flush=True)
                    return
            raise RuntimeError("Did not observe both link stale and recovery")
        if args.observe_only:
            return

        now = datetime.now(timezone.utc) + timedelta(seconds=args.clock_offset_seconds)
        command_id = "board-check-" + uuid.uuid4().hex[:12]
        command = {
            "schema_version": 1,
            "device_id": "esp32-002",
            "command_id": command_id,
            "issued_at_utc": utc_text(now),
            "expires_at_utc": utc_text(now + timedelta(seconds=5)),
            "mode": "NORMAL",
            "action": "CHARGE",
            "target_power_w": 1.0,
            "target_boot_id": status["boot_id"],
        }
        info = client.publish(ROOT + "/command", json.dumps(command, separators=(",", ":")),
                              qos=1, retain=False)
        info.wait_for_publish(timeout=5)
        if not info.is_published():
            raise RuntimeError("Broker did not PUBACK the command")
        print(f"COMMAND_PUBLISHED id={command_id} retain=false", flush=True)
        deadline = time.monotonic() + 8
        while time.monotonic() < deadline:
            try:
                kind, payload = messages.get(timeout=0.5)
            except queue.Empty:
                continue
            if kind == "ack" and payload.get("command_id") == command_id:
                print("ACK id={} result={} reason={} source={} fault={} armed={} applied={}".format(
                    command_id, payload.get("result"), payload.get("reason"),
                    payload.get("source"), payload.get("stm32_fault_mask"),
                    payload.get("stm32_power_armed"), payload.get("controller_applied")), flush=True)
                if not (payload.get("result") == "rejected"
                        and payload.get("reason") == "hardware_locked"
                        and payload.get("source") == "stm32"
                        and payload.get("simulated") is False
                        and payload.get("controller_applied") is False
                        and payload.get("stm32_power_armed") is False):
                    raise RuntimeError("Received ACK is not an STM32 hardware-lock rejection")
                print("BOARD_REJECTION_PATH_OK", flush=True)
                return
        raise RuntimeError("No correlated STM32 ACK; command outcome unknown")
    finally:
        client.disconnect()
        client.loop_stop()


if __name__ == "__main__":
    main()
