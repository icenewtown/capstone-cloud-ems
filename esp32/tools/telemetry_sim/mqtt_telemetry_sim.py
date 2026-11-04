#!/usr/bin/env python3
# 代码编号：PC-01 | 用途：电脑模拟节点遥测发布器；不运行在 ESP32 上
# 原始位置：mqtt_telemetry_sim.py
# 文件说明见 esp32/docs/CODE_INDEX.md；UART 交接见 esp32/docs/UART_HANDOFF.md。
"""Capstone2 PC simulated telemetry publisher; no command/control functions.

Requires Python >= 3.10 and paho-mqtt==2.1.0. Run one process per device.
Only use with the team's agreed device mapping, account permissions and an
isolated test receiver with real control disabled. The simulated flag alone
does not stop an EMS from using these values. Passwords are prompted, not saved.
"""

import argparse
from datetime import datetime, timezone
import getpass
import json
from pathlib import Path
import ssl
import sys
import threading
import time
import uuid

import paho.mqtt.client as mqtt


HOST = "120.55.184.134"
PORT = 8883
PROFILES = {
    "esp32-001": {"soc_pct": 80.0, "pgen_w": 300.0, "pload_w": 100.0},
    "esp32-002-pc-test": {"soc_pct": 20.0, "pgen_w": 0.0, "pload_w": 200.0},
}


def make_payload(device_id, sequence, now=None):
    now = now or datetime.now(timezone.utc)
    return {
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


def parser():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--device", required=True, choices=sorted(PROFILES))
    p.add_argument("--ca", type=Path, default=Path("ca.crt"))
    p.add_argument("--seconds", type=int, default=300, help="Publish duration after login (default 300 seconds).")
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
    if args.seconds <= 0:
        print("--seconds must be positive")
        return 2

    device = args.device
    topic = f"capstone/v1/{device}/telemetry"
    client_id = f"pcsim-{device}-{uuid.uuid4().hex[:10]}"
    print(f"SIMULATED DATA ONLY | device={device} | topic={topic}", flush=True)
    print(f"Broker={HOST}:{PORT} TLS identity verification ON | client_id={client_id}", flush=True)
    print("Enter the MQTT password for THIS username, not the ESP32-002 device password.", flush=True)
    password = getpass.getpass(f"Password for {device}: ")
    if not password:
        print("Empty password; stopped")
        return 2

    ready = threading.Event()
    rejected = threading.Event()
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

    def on_connect(c, userdata, flags, reason_code, properties):
        if reason_code.is_failure:
            print(f"LOGIN REJECTED: {reason_code}", flush=True)
            rejected.set()
            ready.set()
            c.disconnect()
        else:
            print(f"CONNECTED device={device}; publishing own telemetry only", flush=True)
            ready.set()

    def on_disconnect(c, userdata, flags, reason_code, properties):
        if reason_code.is_failure:
            print(f"DISCONNECTED: {reason_code}; samples skipped until reconnection", flush=True)

    client.on_connect = on_connect
    client.on_disconnect = on_disconnect
    started_loop = False
    published = 0
    skipped = 0
    exit_code = 0
    try:
        client.connect(HOST, PORT, keepalive=30)
        client.loop_start()
        started_loop = True
        if not ready.wait(20):
            print("LOGIN TIMEOUT: check network, whitelist and broker", flush=True)
            return 1
        if rejected.is_set():
            return 1

        log_dir = Path("logs")
        log_dir.mkdir(exist_ok=True)
        stamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ")
        log_path = log_dir / f"{device}-{stamp}-{uuid.uuid4().hex[:6]}.jsonl"
        print(f"LOCAL EVIDENCE LOG: {log_path.resolve()}", flush=True)
        print("Local write OK does not prove EMS acceptance. Check TELEMETRY_ACCEPTED at EMS.", flush=True)
        print("Sequence uses UTC epoch milliseconds (large integers are expected). Keep Windows time correct.", flush=True)
        last_sequence = 0
        deadline = time.monotonic() + args.seconds
        next_tick = time.monotonic()
        with log_path.open("x", encoding="utf-8") as log:
            while time.monotonic() < deadline:
                pause = next_tick - time.monotonic()
                if pause > 0:
                    time.sleep(min(pause, max(0.0, deadline - time.monotonic())))
                if time.monotonic() >= deadline:
                    break
                # No burst/catch-up delivery of stale historical samples.
                next_tick = time.monotonic() + 1.0
                if not client.is_connected():
                    skipped += 1
                    print("SKIP: not connected", flush=True)
                    continue
                last_sequence = max(last_sequence + 1, time.time_ns() // 1_000_000)
                payload = make_payload(device, last_sequence)
                encoded = json.dumps(payload, separators=(",", ":"), allow_nan=False)
                info = client.publish(topic, encoded, qos=0, retain=False)
                written = False
                if info.rc == mqtt.MQTT_ERR_SUCCESS:
                    info.wait_for_publish(timeout=3.0)
                    written = info.is_published()
                record = {"topic": topic, "qos": 0, "retain": False, "local_write_ok": written, "payload": payload}
                log.write(json.dumps(record, separators=(",", ":")) + "\n")
                log.flush()
                print(f"SIM TELEMETRY device={device} seq={last_sequence} write={'OK' if written else 'FAIL'}", flush=True)
                if not written:
                    print("Stopped after failed write. Check connectivity before restarting.", flush=True)
                    exit_code = 1
                    break
                published += 1
    except KeyboardInterrupt:
        print("Stopped by Ctrl+C", flush=True)
    except ssl.SSLCertVerificationError:
        print("TLS VERIFICATION FAILED: check CA, server identity and Windows time. Do not disable verification.", flush=True)
        exit_code = 1
    except (OSError, RuntimeError, ValueError) as exc:
        print(f"ERROR {type(exc).__name__}: {exc}", flush=True)
        exit_code = 1
    finally:
        client.disconnect()
        if started_loop:
            client.loop_stop()
        print(f"SUMMARY device={device} local_writes_ok={published} disconnected_skips={skipped}", flush=True)
    return exit_code


if __name__ == "__main__":
    sys.exit(main())
