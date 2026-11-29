import os
import unittest
from datetime import datetime, timedelta, timezone
from unittest.mock import patch

from mqtt_ems import EMSMqttService


class AckCorrelationChecks(unittest.TestCase):
    def setUp(self):
        self.env = patch.dict(os.environ, {
            "MQTT_HOST": "localhost", "MQTT_USERNAME": "test", "MQTT_PASSWORD": "test",
            "MQTT_TLS_CA_FILE": "/app/ca.crt", "MQTT_CLIENT_ID": "ack-test",
            "MQTT_DEVICE_ID_MAP": "1:node-a,2:node-b,3:node-c",
            "MQTT_CONTROL_INTERVAL_S": "1", "MQTT_COMMANDS_ENABLED": "false",
        })
        self.env.start()
        with patch("mqtt_ems.create_client"):
            self.svc = EMSMqttService()
        now = datetime.now(timezone.utc)
        self.command = {
            "device_id": "node-a", "command_id": "cmd-1", "action": "CHARGE",
            "target_power_w": 0, "target_boot_id": "boot-a",
            "issued_at_utc": now.isoformat(),
            "expires_at_utc": (now + timedelta(seconds=30)).isoformat(),
        }

    def tearDown(self):
        self.env.stop()

    def test_matching_ack_updates_pending_state(self):
        self.assertTrue(self.svc._register_pending_command(self.command))
        self.svc._handle_ack("node-a", {"device_id": "node-a", "command_id": "cmd-1", "boot_id": "boot-a", "result": "accepted"})
        self.assertEqual(self.svc.pending_commands[("node-a", "cmd-1")].state, "accepted")

    def test_wrong_boot_id_does_not_count_as_accepted(self):
        self.assertTrue(self.svc._register_pending_command(self.command))
        self.svc._handle_ack("node-a", {"device_id": "node-a", "command_id": "cmd-1", "boot_id": "other", "result": "accepted"})
        self.assertEqual(self.svc.pending_commands[("node-a", "cmd-1")].state, "unknown_boot_mismatch")

    def test_unknown_command_does_not_create_success(self):
        self.svc._handle_ack("node-a", {"device_id": "node-a", "command_id": "unknown", "boot_id": "boot-a", "result": "accepted"})
        self.assertEqual(self.svc.pending_commands, {})

class DecisionToAckChecks(AckCorrelationChecks):
    def test_three_node_decision_publishes_and_correlates_ack(self):
        import json
        import time
        from types import SimpleNamespace
        from mqtt_ems import Telemetry, DeviceStatus

        published = []
        class PublishInfo:
            rc = 0
            def wait_for_publish(self, timeout): pass
            def is_published(self): return True
        class Client:
            def publish(self, topic, payload, qos, retain):
                published.append((topic, json.loads(payload)))
                return PublishInfo()
        self.svc.client = Client()
        self.svc.commands_enabled = True
        self.svc.max_command_power_w = 500
        self.svc.broker_connected = True
        self.svc.device_boot_ids = {name: 'boot-' + name for name in ('node-a', 'node-b', 'node-c')}
        now = datetime.now(timezone.utc)
        for i, (name, soc, pgen, pload) in enumerate((
            ('node-a', 80, 300, 100), ('node-b', 20, 100, 200), ('node-c', 50, 50, 50)), 1):
            self.svc.telemetry[name] = Telemetry(
                device_id=name, node_id=i, sequence=1, timestamp=now,
                received_monotonic=time.monotonic(), soc_pct=soc, vbus_v=48,
                ibat_a=0, pgen_w=pgen, pload_w=pload, faults=(),
                boot_id="boot-" + name, simulated=False)
            self.svc.device_status[name] = DeviceStatus(
                boot_id="boot-" + name, timestamp=now,
                received_monotonic=time.monotonic(), reason="ready")
        self.svc.process_snapshot()
        self.assertEqual(len(published), 2)
        for topic, command in published:
            self.assertEqual(topic, 'capstone/v1/' + command['device_id'] + '/command')
            self.assertEqual(self.svc.pending_commands[(command['device_id'], command['command_id'])].state, 'pending')
            self.svc._handle_ack(command['device_id'], {
                'device_id': command['device_id'], 'command_id': command['command_id'],
                'boot_id': command['target_boot_id'], 'result': 'accepted'})
            self.assertEqual(self.svc.pending_commands[(command['device_id'], command['command_id'])].state, 'accepted')

class CompletedCapacityChecks(AckCorrelationChecks):
    def test_completed_acks_do_not_exhaust_pending_capacity(self):
        for index in range(256):
            command = dict(self.command, command_id=f'completed-{index}')
            self.assertTrue(self.svc._register_pending_command(command))
            self.svc._handle_ack('node-a', {
                'device_id': 'node-a', 'command_id': command['command_id'],
                'boot_id': 'boot-a', 'result': 'accepted'})
        self.assertTrue(self.svc._register_pending_command(dict(self.command, command_id='next-command')))
