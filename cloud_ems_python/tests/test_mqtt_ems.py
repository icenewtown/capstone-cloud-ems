import json
import os
import time
import unittest
from datetime import datetime, timedelta, timezone
from types import SimpleNamespace
from unittest.mock import patch

from mqtt_ems import EMSMqttService, Telemetry


class FakeMessage:
    def __init__(self, topic, payload):
        self.topic = topic
        self.payload = payload


class FakeClient:
    def __init__(self):
        self.subscriptions = []

    def subscribe(self, topic, qos):
        self.subscriptions.append((topic, qos))
        return 0, len(self.subscriptions)


class MqttEmsChecks(unittest.TestCase):
    def setUp(self):
        self.environment = patch.dict(os.environ, {
            "MQTT_HOST": "120.55.184.134",
            "MQTT_USERNAME": "unit-test",
            "MQTT_PASSWORD": "unit-test",
            "MQTT_TLS_CA_FILE": "/app/ca.crt",
            "MQTT_CLIENT_ID": "ems-unit-test",
            "MQTT_DEVICE_ID_MAP": "1:node-a,2:node-b,3:node-c",
            "MQTT_CONTROL_INTERVAL_S": "1",
            "MQTT_STALE_AFTER_S": "5",
            "MQTT_MAX_FUTURE_SKEW_S": "30",
            "MQTT_COMMANDS_ENABLED": "false",
        })
        self.environment.start()
        self.service = EMSMqttService()

    def tearDown(self):
        self.environment.stop()

    def telemetry_payload(self, device_id="node-a", age_s=0):
        timestamp = datetime.now(timezone.utc) - timedelta(seconds=age_s)
        return {
            "schema_version": 1,
            "device_id": device_id,
            "sequence": 1,
            "timestamp_utc": timestamp.isoformat().replace("+00:00", "Z"),
            "soc_pct": 80.0,
            "vbus_v": 48.0,
            "ibat_a": -2.0,
            "pgen_w": 100.0,
            "pload_w": 50.0,
            "faults": [],
        }

    def test_invalid_json_and_expired_telemetry_are_ignored(self):
        topic = "capstone/v1/node-a/telemetry"
        self.service.on_message(None, None, FakeMessage(topic, b"not-json"))
        expired = self.telemetry_payload(age_s=10)
        self.service.on_message(None, None, FakeMessage(topic, json.dumps(expired).encode()))
        self.assertNotIn("node-a", self.service.telemetry)

    def test_valid_contract_payload_is_parsed(self):
        topic = "capstone/v1/node-a/telemetry"
        payload = self.telemetry_payload()
        self.service.on_message(None, None, FakeMessage(topic, json.dumps(payload).encode()))
        self.assertEqual(self.service.telemetry["node-a"].soc_pct, 80.0)

    def test_fresh_three_node_data_runs_existing_trade_rules(self):
        now = datetime.now(timezone.utc)
        values = {
            "node-a": (80.0, 300.0, 100.0),
            "node-b": (20.0, 100.0, 200.0),
            "node-c": (50.0, 50.0, 50.0),
        }
        snapshot = {}
        for node_id, (device_id, (soc, generation, load)) in enumerate(values.items(), start=1):
            snapshot[device_id] = Telemetry(
                device_id=device_id,
                node_id=node_id,
                sequence=1,
                timestamp=now,
                received_monotonic=time.monotonic(),
                soc_pct=soc,
                vbus_v=48.0,
                ibat_a=0.0,
                pgen_w=generation,
                pload_w=load,
                faults=(),
            )
        commands = self.service.compute_commands(snapshot)
        self.assertEqual({item["action"] for item in commands}, {"CHARGE", "DISCHARGE"})
        self.assertEqual(self.service.commands_enabled, False)

    def test_fault_or_unsafe_dc_bus_suppresses_all_proposals(self):
        now = datetime.now(timezone.utc)
        values = [
            (80.0, 300.0, 100.0, 48.0, ()),
            (20.0, 100.0, 200.0, 48.0, ()),
            (50.0, 50.0, 50.0, 48.0, ()),
        ]

        def make_snapshot(rows):
            return {
                f"node-{letter}": Telemetry(
                    device_id=f"node-{letter}",
                    node_id=index,
                    sequence=1,
                    timestamp=now,
                    received_monotonic=time.monotonic(),
                    soc_pct=row[0],
                    vbus_v=row[3],
                    ibat_a=0.0,
                    pgen_w=row[1],
                    pload_w=row[2],
                    faults=row[4],
                )
                for index, (letter, row) in enumerate(zip(("a", "b", "c"), rows), start=1)
            }

        faulted = list(values)
        faulted[1] = (*faulted[1][:4], ("overcurrent",))
        self.assertEqual(self.service.compute_commands(make_snapshot(faulted)), [])
        low_bus = list(values)
        low_bus[2] = (*low_bus[2][:3], 44.0, low_bus[2][4])
        self.assertEqual(self.service.compute_commands(make_snapshot(low_bus)), [])

    def test_reconnect_callback_resubscribes_exact_mapped_topics(self):
        client = FakeClient()
        success = SimpleNamespace(is_failure=False)
        self.service.on_connect(client, None, None, success, None)
        first = list(client.subscriptions)
        self.service.on_connect(client, None, None, success, None)
        self.assertEqual(len(first), 9)
        self.assertEqual(client.subscriptions[9:], first)
        self.assertTrue(all(qos == 1 for _, qos in first))


if __name__ == "__main__":
    unittest.main()
