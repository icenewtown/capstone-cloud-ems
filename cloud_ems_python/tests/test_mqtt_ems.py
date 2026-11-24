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
        self.publications = []

    def subscribe(self, topic, qos):
        self.subscriptions.append((topic, qos))
        return 0, len(self.subscriptions)

    def publish(self, topic, payload, qos, retain):
        self.publications.append((topic, json.loads(payload), qos, retain))
        return SimpleNamespace(rc=0, wait_for_publish=lambda timeout: None,
                               is_published=lambda: True)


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
            "MQTT_STATUS_STALE_AFTER_S": "20",
            "MQTT_MAX_FUTURE_SKEW_S": "30",
            "MQTT_COMMANDS_ENABLED": "false",
        })
        self.environment.start()
        with patch("mqtt_ems.create_client", return_value=FakeClient()):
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

    def send_json(self, device_id, suffix, payload):
        self.service.on_message(None, None, FakeMessage(
            f"capstone/v1/{device_id}/{suffix}", json.dumps(payload).encode()))

    def status_payload(self, device_id):
        return {
            "schema_version": 1,
            "device_id": device_id,
            "state": "online",
            "timestamp_utc": datetime.now(timezone.utc).isoformat().replace("+00:00", "Z"),
            "boot_id": "boot-1",
            "execution_mode": "real",
            "simulated": False,
            "hardware_control_ready": True,
            "stm32_uart_link_fresh": True,
            "stm32_measurement_fresh": True,
            "stm32_power_armed": True,
            "stm32_fault_mask": 0,
        }

    def send_trade_telemetry(self, simulated=False, sequence=1):
        values = {
            "node-a": (80.0, 300.0, 100.0),
            "node-b": (20.0, 100.0, 200.0),
            "node-c": (50.0, 50.0, 50.0),
        }
        for device_id, (soc, generation, load) in values.items():
            payload = self.telemetry_payload(device_id)
            payload.update(sequence=sequence, soc_pct=soc, pgen_w=generation, pload_w=load,
                           simulated=simulated, boot_id="boot-1")
            self.send_json(device_id, "telemetry", payload)

    def enable_publish_test(self):
        self.service.commands_enabled = True
        self.service.max_command_power_w = 1_000_000
        self.service.client = FakeClient()
        self.service.broker_connected = True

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

    def test_mock_and_diagnostic_status_cannot_publish_power_commands(self):
        self.enable_publish_test()
        self.send_trade_telemetry(simulated=True)
        for device_id in ("node-a", "node-b", "node-c"):
            status = self.status_payload(device_id)
            status.update(execution_mode="mock", simulated=True,
                          hardware_control_ready=False)
            self.send_json(device_id, "status", status)
        self.service.process_snapshot()
        self.assertEqual(self.service.client.publications, [])

        self.send_trade_telemetry(simulated=False, sequence=2)
        for device_id in ("node-a", "node-b", "node-c"):
            status = self.status_payload(device_id)
            status.update(execution_mode="diagnostic", hardware_control_ready=False,
                          stm32_power_armed=False)
            self.send_json(device_id, "status", status)
        self.service.process_snapshot()
        self.assertEqual(self.service.client.publications, [])

    def test_ready_status_must_match_fresh_telemetry_and_survive_reconnect(self):
        self.enable_publish_test()
        self.send_trade_telemetry()
        self.service.process_snapshot()
        self.assertEqual(self.service.client.publications, [])

        for device_id in ("node-a", "node-b", "node-c"):
            status = self.status_payload(device_id)
            if device_id == "node-b":
                status["boot_id"] = "different-boot"
            self.send_json(device_id, "status", status)
        self.service.process_snapshot()
        self.assertEqual(self.service.client.publications, [])

        self.send_json("node-b", "status", self.status_payload("node-b"))
        self.service.process_snapshot()
        self.assertEqual({entry[1]["action"] for entry in self.service.client.publications},
                         {"CHARGE", "DISCHARGE"})
        self.assertTrue(all(qos == 1 and retain is False
                            for _, _, qos, retain in self.service.client.publications))

        self.service.client.publications.clear()
        self.service.on_disconnect(None, None, None, SimpleNamespace(is_failure=False), None)
        self.assertEqual(self.service.telemetry, {})
        self.assertEqual(self.service.device_status, {})
        self.service.process_snapshot()
        self.assertEqual(self.service.client.publications, [])

    def test_expired_or_faulted_status_blocks_publish(self):
        self.enable_publish_test()
        self.send_trade_telemetry()
        for device_id in ("node-a", "node-b", "node-c"):
            self.send_json(device_id, "status", self.status_payload(device_id))
        faulted = self.status_payload("node-b")
        faulted["stm32_fault_mask"] = 1
        self.send_json("node-b", "status", faulted)
        self.service.process_snapshot()
        self.assertEqual(self.service.client.publications, [])

        self.send_json("node-b", "status", self.status_payload("node-b"))
        stale = self.status_payload("node-c")
        stale["timestamp_utc"] = (datetime.now(timezone.utc) - timedelta(seconds=25)).isoformat()
        self.send_json("node-c", "status", stale)
        self.service.process_snapshot()
        self.assertEqual(self.service.client.publications, [])


if __name__ == "__main__":
    unittest.main()
