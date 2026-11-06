"""Exercise real Paho callbacks over loopback; never contact the team broker."""

import contextlib
import io
import json
from pathlib import Path
import socket
import struct
import sys
import tempfile
import threading
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import mqtt_telemetry_sim as simulator
from command_handler import utc_ms, utc_timestamp


def packet(header, body):
    length = len(body)
    encoded = bytearray([header])
    while True:
        byte = length % 128
        length //= 128
        encoded.append(byte | (128 if length else 0))
        if not length:
            break
    return bytes(encoded) + body


def string(value):
    raw = value.encode()
    return struct.pack("!H", len(raw)) + raw


def exact(sock, size):
    result = b""
    while len(result) < size:
        part = sock.recv(size - len(result))
        if not part:
            raise EOFError("Local MQTT connection closed")
        result += part
    return result


def read_packet(sock):
    header = exact(sock, 1)[0]
    size = 0
    shift = 0
    while True:
        byte = exact(sock, 1)[0]
        size += (byte & 127) << shift
        if not byte & 128:
            break
        shift += 7
    return header, exact(sock, size)


class MqttFlowTests(unittest.TestCase):
    def run_node(self, device, refuse_subscription=False):
        errors = []
        received_acks = []
        observed = set()
        listener = socket.socket()
        listener.bind(("127.0.0.1", 0))
        listener.listen(1)
        listener.settimeout(5)
        port = listener.getsockname()[1]
        root = f"capstone/v1/{device}"

        def broker():
            try:
                with listener, listener.accept()[0] as conn:
                    conn.settimeout(5)
                    header, body = read_packet(conn)
                    self.assertEqual(header >> 4, 1)  # CONNECT
                    self.assertIn(device.encode(), body)
                    conn.sendall(b"\x20\x02\x00\x00")
                    cases = None
                    current = 0

                    def send_case():
                        raw = cases[current][0]
                        payload = string(root + "/command") + struct.pack("!H", current + 1) + raw
                        conn.sendall(packet(0x32, payload))  # QoS 1, non-retained

                    while True:
                        header, body = read_packet(conn)
                        kind = header >> 4
                        if kind == 8:  # SUBSCRIBE
                            self.assertEqual(body[2:], string(root + "/command") + b"\x01")
                            code = b"\x80" if refuse_subscription else b"\x01"
                            conn.sendall(packet(0x90, body[:2] + code))
                        elif kind == 3:  # PUBLISH
                            n = struct.unpack("!H", body[:2])[0]
                            topic = body[2:2 + n].decode()
                            self.assertEqual((header >> 1) & 3, 0)
                            obj = json.loads(body[2 + n:])
                            self.assertEqual(obj["device_id"], device)
                            self.assertTrue(topic.startswith(root + "/"))
                            observed.add(topic.rsplit("/", 1)[1])
                            self.assertEqual(bool(header & 1), topic.endswith("/status"))
                            if topic.endswith("/telemetry") and cases is None:
                                now = utc_ms()
                                valid = {
                                    "schema_version": 1, "device_id": device, "command_id": "local-flow-1",
                                    "issued_at_utc": utc_timestamp(now), "expires_at_utc": utc_timestamp(now + 15_000),
                                    "mode": "NORMAL", "action": "CHARGE", "target_power_w": 100,
                                    "target_boot_id": obj["boot_id"],
                                }
                                encode = lambda value: json.dumps(value).encode()
                                expired = dict(valid, command_id="expired", issued_at_utc=utc_timestamp(now - 20_000),
                                               expires_at_utc=utc_timestamp(now - 5000))
                                cases = [
                                    (encode(valid), "accepted", None),
                                    (encode(valid), "duplicate", "already_accepted"),
                                    (encode(dict(valid, target_power_w=101)), "rejected", "command_id_conflict"),
                                    (encode(expired), "rejected", "expired"),
                                    (encode(dict(valid, device_id="another-device")), "rejected", "wrong_device"),
                                    (encode(dict(valid, target_power_w=301)), "rejected", "power_out_of_range"),
                                    (b'{"schema_version":', "rejected", "invalid_json"),
                                ]
                                send_case()
                            elif topic.endswith("/ack"):
                                self.assertIsNotNone(cases)
                                self.assertEqual((obj["result"], obj["reason"]), cases[current][1:])
                                self.assertEqual(obj["mock_apply_count"], 1)
                                self.assertEqual(obj["ack_sequence"], current + 1)
                                self.assertIs(obj["controller_applied"], False)
                                received_acks.append(obj)
                                current += 1
                                if current < len(cases):
                                    send_case()
                        elif kind == 12:
                            conn.sendall(b"\xd0\x00")
                        elif kind == 14:
                            break
            except Exception as exc:
                errors.append(exc)

        thread = threading.Thread(target=broker, daemon=True)
        thread.start()
        real_client = simulator.mqtt.Client

        def local_client(*args, **kwargs):
            client = real_client(*args, **kwargs)
            original_connect = client.connect
            client.tls_set_context = lambda context: None
            client.connect = lambda host, remote_port, keepalive: original_connect("127.0.0.1", port, keepalive)
            return client

        output = io.StringIO()
        try:
            with tempfile.TemporaryDirectory(prefix="capstone-local-mqtt-") as test_dir, \
                 patch.object(simulator, "LOG_DIR", Path(test_dir)), \
                 patch.object(simulator.mqtt, "Client", side_effect=local_client), \
                 patch.object(simulator.getpass, "getpass", return_value="local-test-only"), \
                 contextlib.redirect_stdout(output):
                result = simulator.main(["--device", device, "--seconds", "2", "--test-only"])
        finally:
            thread.join(6)
            listener.close()
        self.assertFalse(thread.is_alive(), output.getvalue())
        self.assertFalse(errors, f"Local broker errors: {errors!r}\n{output.getvalue()}")
        if refuse_subscription:
            self.assertEqual(result, 1)
            self.assertEqual(received_acks, [])
            self.assertNotIn("telemetry", observed)
        else:
            self.assertEqual(result, 0, output.getvalue())
            self.assertEqual(len(received_acks), 7, output.getvalue())
            self.assertEqual(observed, {"telemetry", "status", "ack"})

    def test_real_paho_subscribe_command_ack_flow_for_both_devices(self):
        for device in ("esp32-001", "esp32-002-pc-test"):
            with self.subTest(device=device):
                self.run_node(device)

    def test_subscription_denied_stops_before_telemetry_or_commands(self):
        self.run_node("esp32-001", refuse_subscription=True)


if __name__ == "__main__":
    unittest.main()
