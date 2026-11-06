#!/usr/bin/env python3
"""Capstone2 PC simulator: telemetry, validated commands and mock ACKs.

Requires Python >= 3.10 and paho-mqtt==2.1.0. Run one process per device.
Only use with the team's agreed device mapping, account permissions and an
isolated test receiver with real control disabled. The simulated flag alone
does not stop an EMS from using these values. Passwords are prompted, not saved.
"""

import argparse
from collections import deque
from datetime import datetime, timezone
import getpass
import json
from pathlib import Path
import queue
import ssl
import sys
import threading
import time
import uuid

import paho.mqtt.client as mqtt

from command_handler import CommandHandler, MAX_COMMAND_BYTES, utc_timestamp


HOST = "120.55.184.134"
PORT = 8883
LOG_DIR = Path(__file__).resolve().parent / "logs"
PROFILES = {
    "esp32-001": {"soc_pct": 80.0, "pgen_w": 300.0, "pload_w": 100.0},
    "esp32-002-pc-test": {"soc_pct": 20.0, "pgen_w": 0.0, "pload_w": 200.0},
}


def make_payload(device_id, sequence, now=None, boot_id=None):
    now = now or datetime.now(timezone.utc)
    payload = {
        "schema_version": 1,
        "device_id": device_id,
        "sequence": sequence,
        "timestamp_utc": now.isoformat(timespec="milliseconds").replace("+00:00", "Z"),
        "soc_pct": PROFILES[device_id]["soc_pct"],
        "vbus_v": 48.0,
        "ibat_a": 0.0,
        "pgen_w": PROFILES[device_id]["pgen_w"],
        "pload_w": PROFILES[device_id]["pload_w"],
        "faults": [],
        "simulated": True,
        "test": "three_node_dryrun",
    }
    if boot_id is not None:
        payload["boot_id"] = boot_id
    return payload


def parser():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--device", required=True, choices=sorted(PROFILES))
    p.add_argument("--ca", type=Path, default=Path(__file__).resolve().parent / "ca.crt")
    p.add_argument("--seconds", type=int, default=300,
                   help="Publish duration after login. Use 0 to run until Ctrl+C (default 300).")
    p.add_argument("--test-only", action="store_true", help="Confirm this run is authorized simulation with real control disabled.")
    return p


def main(argv=None):
    args = parser().parse_args(argv)
    if not args.test_only:
        print("STOP: confirm test isolation and disabled real control, then add --test-only.")
        return 2
    if not args.ca.is_file():
        print(f"CA FILE NOT FOUND: {args.ca.resolve()}")
        return 2
    if args.seconds < 0:
        print("--seconds must be 0 or positive")
        return 2

    device = args.device
    root = f"capstone/v1/{device}"
    telemetry_topic = root + "/telemetry"
    command_topic = root + "/command"
    ack_topic = root + "/ack"
    status_topic = root + "/status"
    state = CommandHandler(device)
    client_id = f"pcsim-{device}-{uuid.uuid4().hex[:10]}"
    print(f"MOCK SIMULATOR | device={device} | boot_id={state.boot_id}", flush=True)
    if args.seconds == 0:
        print("Continuous mode. Press Ctrl+C to stop.", flush=True)
    print(f"SUBSCRIBE {command_topic} | PUBLISH {ack_topic}", flush=True)
    print(f"Broker={HOST}:{PORT} TLS identity verification ON | client_id={client_id}", flush=True)
    print("Enter the MQTT password for THIS username, not the ESP32-002 device password.", flush=True)
    password = getpass.getpass(f"Password for {device}: ")
    if not password:
        print("Empty password; stopped")
        return 2

    ready = threading.Event()
    startup_done = threading.Event()
    failed = threading.Event()
    status_due = threading.Event()
    incoming = queue.Queue(maxsize=4)
    pending_acks = deque()
    client = mqtt.Client(
        callback_api_version=mqtt.CallbackAPIVersion.VERSION2,
        client_id=client_id,
        clean_session=True,
        protocol=mqtt.MQTTv311,
    )
    client.username_pw_set(device, password)
    del password
    client.tls_set_context(ssl.create_default_context(cafile=str(args.ca.resolve())))
    client.connect_timeout = 10.0
    client.reconnect_delay_set(min_delay=1, max_delay=10)
    client.max_queued_messages_set(1)
    client.will_set(status_topic, json.dumps(state.status("offline")), qos=0, retain=True)

    log_dir = LOG_DIR
    log_dir.mkdir(exist_ok=True)
    stamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    log_path = log_dir / f"{device}-{stamp}-{uuid.uuid4().hex[:6]}.jsonl"
    print(f"LOCAL EVIDENCE LOG: {log_path}", flush=True)
    print("Keep Windows time synchronized. Confirm telemetry and ACKs at the receiver.", flush=True)
    started_loop = False
    published = 0
    exit_code = 0
    log_lock = threading.Lock()

    with log_path.open("x", encoding="utf-8") as log:
        def record(event, **fields):
            row = {"time_utc": utc_timestamp(), "device_id": device, "event": event, **fields}
            with log_lock:
                log.write(json.dumps(row, separators=(",", ":"), allow_nan=False) + "\n")
                log.flush()

        def on_connect(c, userdata, flags, reason_code, properties):
            ready.clear()
            state.set_connected(False)
            if reason_code.is_failure:
                print(f"LOGIN REJECTED: {reason_code}", flush=True)
                record("login_rejected", reason=str(reason_code))
                failed.set()
                startup_done.set()
                return
            rc, mid = c.subscribe(command_topic, qos=1)
            record("subscribe_requested", topic=command_topic, mid=mid, rc=int(rc))
            if rc != mqtt.MQTT_ERR_SUCCESS:
                failed.set()
                startup_done.set()

        def on_subscribe(c, userdata, mid, reason_codes, properties):
            if not reason_codes or any(code.is_failure for code in reason_codes):
                print(f"COMMAND SUBSCRIPTION REJECTED: check read permission for {command_topic}", flush=True)
                record("subscription_rejected", topic=command_topic, codes=[str(code) for code in reason_codes])
                failed.set()
            else:
                state.set_connected(True)
                ready.set()
                status_due.set()
                print(f"COMMAND SUBSCRIBED device={device} topic={command_topic}", flush=True)
                record("subscribed", topic=command_topic, codes=[str(code) for code in reason_codes])
            startup_done.set()

        def on_disconnect(c, userdata, flags, reason_code, properties):
            ready.clear()
            state.set_connected(False)
            dropped = 0
            while True:
                try:
                    incoming.get_nowait()
                    dropped += 1
                except queue.Empty:
                    break
            record("disconnected", reason=str(reason_code), discarded_commands=dropped)
            if reason_code.is_failure:
                print(f"DISCONNECTED: {reason_code}; mock target cleared; reconnecting", flush=True)

        def on_message(c, userdata, msg):
            if msg.topic != command_topic:
                return
            # Keep queue storage bounded even when an oversized packet arrives.
            raw = msg.payload[:MAX_COMMAND_BYTES + 1]
            try:
                incoming.put_nowait((raw, bool(msg.retain)))
            except queue.Full:
                record("command_dropped", topic=msg.topic, reason="input_queue_full")
                print("COMMAND QUEUE FULL: not applied; missing ACK means unknown", flush=True)

        def publish_local(topic, payload, retain=False):
            data = json.dumps(payload, separators=(",", ":"), allow_nan=False)
            try:
                info = client.publish(topic, data, qos=0, retain=retain)
                if info.rc != mqtt.MQTT_ERR_SUCCESS:
                    return False
                # Main thread only: network callbacks must remain free to run.
                info.wait_for_publish(timeout=0.2)
                return info.is_published()
            except (RuntimeError, ValueError):
                return False

        client.on_connect = on_connect
        client.on_subscribe = on_subscribe
        client.on_disconnect = on_disconnect
        client.on_message = on_message
        try:
            client.connect(HOST, PORT, keepalive=30)
            client.loop_start()
            started_loop = True
            if not startup_done.wait(20) or failed.is_set():
                print("LOGIN/SUBSCRIPTION FAILED: check network, account and command topic permissions", flush=True)
                return 1

            last_sequence = 0
            deadline = time.monotonic() + args.seconds if args.seconds > 0 else None
            next_telemetry = time.monotonic()
            next_status = time.monotonic()
            next_ack_attempt = 0.0
            while not failed.is_set() and (deadline is None or time.monotonic() < deadline):
                state.tick()
                if ready.is_set() and client.is_connected():
                    # Reserve an ACK queue slot before applying any new command.
                    if len(pending_acks) < 8:
                        try:
                            raw, retain = incoming.get_nowait()
                        except queue.Empty:
                            pass
                        else:
                            record("command_received", topic=command_topic, retain=retain,
                                   payload=raw.decode("utf-8", errors="replace"))
                            ack = state.handle(raw, retain=retain)
                            pending_acks.append(ack)
                            status_due.set()
                            record("command_result", payload=ack)
                            print(f"COMMAND id={ack['command_id']} result={ack['result']} "
                                  f"reason={ack['reason']} mock_count={ack['mock_apply_count']}", flush=True)

                    if pending_acks and time.monotonic() >= next_ack_attempt:
                        ack = pending_acks[0]
                        written = publish_local(ack_topic, ack)
                        record("ack_publish", topic=ack_topic, qos=0, retain=False,
                               local_write_ok=written, payload=ack)
                        if written:
                            pending_acks.popleft()
                            next_ack_attempt = 0.0
                        else:
                            # Retry the same ACK, never reapply the command.
                            next_ack_attempt = time.monotonic() + 1.0

                    if time.monotonic() >= next_telemetry:
                        next_telemetry = time.monotonic() + 1.0
                        last_sequence = max(last_sequence + 1, time.time_ns() // 1_000_000)
                        payload = make_payload(device, last_sequence, boot_id=state.boot_id)
                        written = publish_local(telemetry_topic, payload)
                        if written:
                            state.note_telemetry(last_sequence)
                            published += 1
                        record("telemetry_publish", topic=telemetry_topic, qos=0, retain=False,
                               local_write_ok=written, payload=payload)
                        print(f"SIM TELEMETRY device={device} seq={last_sequence} "
                              f"write={'OK' if written else 'FAIL'}", flush=True)

                    if status_due.is_set() or time.monotonic() >= next_status:
                        status_due.clear()
                        next_status = time.monotonic() + 15.0
                        payload = state.status()
                        written = publish_local(status_topic, payload, retain=True)
                        record("status_publish", topic=status_topic, qos=0, retain=True,
                               local_write_ok=written, payload=payload)
                time.sleep(0.02)
            if failed.is_set():
                exit_code = 1
        except KeyboardInterrupt:
            print("Stopped by Ctrl+C", flush=True)
        except ssl.SSLCertVerificationError:
            print("TLS VERIFICATION FAILED: check CA, server identity and Windows time.", flush=True)
            exit_code = 1
        except (OSError, RuntimeError, ValueError) as exc:
            print(f"ERROR {type(exc).__name__}: {exc}", flush=True)
            exit_code = 1
        finally:
            state.set_connected(False)
            if client.is_connected():
                publish_local(status_topic, state.status("offline"), retain=True)
            client.disconnect()
            if started_loop:
                client.loop_stop()
            print(f"SUMMARY device={device} telemetry_writes_ok={published} "
                  f"mock_apply_count={state.mock_apply_count} pending_acks={len(pending_acks)}", flush=True)
    return exit_code


if __name__ == "__main__":
    sys.exit(main())
