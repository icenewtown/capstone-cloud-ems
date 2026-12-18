"""Safety and provenance checks; no broker or physical board is touched."""

from dataclasses import replace
from datetime import datetime, timezone
import json
from pathlib import Path
import tempfile
import time
import unittest
from unittest.mock import patch

from fastapi.testclient import TestClient

from app.auth import password_hash, read_session
from app.config import Settings
from app.core import DashboardCore
from app.diagnostics import diagnostic_node
from app.mqtt_link import BrokerLink
from app.main import create_app
from app.store import Store


def now() -> str:
    return datetime.now(timezone.utc).isoformat(timespec="milliseconds").replace("+00:00", "Z")


class DashboardTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        root = Path(self.temp.name)
        self.settings = replace(
            Settings.from_env(), data_dir=root, operators_file=root / "operators.json",
            session_secret="test-only-session-secret-0123456789", controls_enabled=False,
            max_charge_w=5, secure_cookie=False,
        )
        self.store = Store(root / "dashboard.db")
        self.core = DashboardCore(self.settings, self.store)
        self.device = self.settings.control_device_id

    def tearDown(self):
        self.temp.cleanup()

    def ingest(self, kind: str, **fields):
        payload = {"schema_version": 1, "device_id": self.device,
                   "timestamp_utc": now(), "boot_id": "boot-1", **fields}
        return self.core.ingest(f"capstone/v1/{self.device}/{kind}", json.dumps(payload).encode())

    def status(self, **changes):
        data = {"sequence": int(time.time_ns()), "state": "online", "execution_mode": "real",
                "simulated": False, "hardware_control_ready": True,
                "stm32_uart_link_fresh": True, "stm32_measurement_fresh": True,
                "stm32_power_armed": True, "stm32_fault_mask": 0}
        return self.ingest("status", **(data | changes))

    def telemetry(self, **changes):
        data = {"sequence": int(time.time_ns()), "simulated": False,
                "measurement_validated": True, "measurement_source": "stm32",
                "validated_fields": ["vbat_v", "ibat_a"], "vbat_v": 11.4,
                "ibat_a": 0.3, "soc_pct": 95, "pgen_w": 20}
        return self.ingest("telemetry", **(data | changes))

    def test_real_measurements_need_field_provenance(self):
        self.status()
        self.telemetry(validated_fields=["vbat_v"])
        node = self.core.snapshot()["nodes"][1]
        self.assertEqual(node["quality"], "verified_live")
        self.assertEqual(node["measurement"], {"vbat_v": 11.4})
        self.assertEqual(len(self.core.history(self.device, 10)), 1)
        self.telemetry(sequence=int(time.time_ns()), measurement_source="esp32_estimate")
        self.assertEqual(self.core.snapshot()["nodes"][1]["quality"], "no_verified_measurement")
        self.status(stm32_fault_mask=0x10001)
        self.assertEqual(self.core.history(self.device, 10), [])
        self.assertEqual(self.core.control_blocker(), "server_control_disabled")

    def test_retained_or_simulated_status_cannot_unlock(self):
        self.status(simulated=True)
        self.telemetry()
        self.assertNotEqual(self.core.snapshot()["nodes"][1]["quality"], "verified_live")
        self.assertEqual(self.core.history(self.device, 10), [])

    def test_ack_requires_actual_stm32_and_does_not_regress(self):
        self.status()
        command = {"command_id": "cmd-1", "device_id": self.device, "mode": "STOP",
                   "target_power_w": 0}
        self.assertTrue(self.store.create_command(command, "tester", "unique-key-01"))
        time.sleep(0.01)
        self.ingest("ack", command_id="cmd-1", result="applied", source="esp32",
                    simulated=False, controller_applied=True)
        self.assertEqual(self.store.command_by_id("cmd-1")["status"], "queued")
        self.ingest("ack", ack_sequence=2, command_id="cmd-1", result="applied",
                    source="stm32", simulated=False, controller_applied=True)
        self.assertEqual(self.store.command_by_id("cmd-1")["status"], "applied")
        self.ingest("ack", ack_sequence=3, command_id="cmd-1", result="rejected",
                    source="stm32", simulated=False, reason="late_duplicate")
        self.assertEqual(self.store.command_by_id("cmd-1")["status"], "applied")

    def test_operator_api_requires_origin_csrf_and_stays_locked(self):
        self.settings.operators_file.write_text(
            json.dumps({"tester": password_hash("very-long-test-password")}), encoding="utf-8")
        with TestClient(create_app(self.settings, start_mqtt=False)) as client:
            self.assertEqual(client.get("/api/operator/readiness").status_code, 401)
            self.assertEqual(client.post("/api/login", json={"username": "tester",
                "password": "very-long-test-password"}).status_code, 403)
            login = client.post("/api/login", headers={"Origin": "http://testserver"},
                json={"username": "tester", "password": "very-long-test-password"})
            self.assertEqual(login.status_code, 200)
            csrf = login.json()["csrf"]
            body = {"device_id": self.device, "mode": "STOP", "target_power_w": 0,
                    "idempotency_key": "test-key-123", "confirmed": True}
            self.assertEqual(client.post("/api/operator/command", json=body,
                headers={"Origin": "http://testserver"}).status_code, 403)
            blocked = client.post("/api/operator/command", json=body,
                headers={"Origin": "http://testserver", "X-CSRF-Token": csrf})
            self.assertEqual(blocked.status_code, 423)
            self.assertEqual(blocked.json()["detail"], "server_control_disabled")

    def test_stop_can_publish_when_board_not_ready_but_charge_cannot(self):
        settings = replace(self.settings, controls_enabled=True)
        settings.operators_file.write_text(
            json.dumps({"tester": password_hash("very-long-test-password")}), encoding="utf-8")
        app = create_app(settings, start_mqtt=False)
        published = []
        app.state.broker.publish = lambda device, payload: published.append(payload) or "published"
        with TestClient(app) as client:
            session = client.post("/api/login", headers={"Origin": "http://testserver"},
                json={"username": "tester", "password": "very-long-test-password"}).json()
            headers = {"Origin": "http://testserver", "X-CSRF-Token": session["csrf"]}
            stop = {"device_id": self.device, "mode": "STOP", "target_power_w": 0,
                    "idempotency_key": "stop-key-123", "confirmed": True}
            result = client.post("/api/operator/command", headers=headers, json=stop)
            self.assertEqual(result.status_code, 200)
            self.assertEqual(result.json()["status"], "published")
            self.assertEqual(client.post("/api/operator/command", headers=headers,
                json=stop).json()["command_id"], result.json()["command_id"])
            charge = stop | {"mode": "CHARGE", "target_power_w": 1,
                             "idempotency_key": "charge-key-123"}
            self.assertEqual(client.post("/api/operator/command", headers=headers,
                json=charge).status_code, 423)
            self.assertEqual(len(published), 1)

    def test_publish_timeout_blocks_charge_until_verified_stop(self):
        core = DashboardCore(replace(self.settings, controls_enabled=True), self.store)
        self.status()
        self.telemetry()
        self.assertIsNone(core.control_blocker())
        charge = {"command_id": "uncertain-charge", "device_id": self.device,
                  "mode": "CHARGE", "target_power_w": 1}
        self.store.create_command(charge, "tester", "charge-unknown-1")
        self.store.update_command(charge["command_id"], "publish_unknown", "mqtt_puback_timeout")
        self.assertEqual(core.control_blocker(), "previous_command_unresolved")
        with self.store.connection() as db:
            db.execute("UPDATE commands SET created_utc='2026-01-01T00:00:00.000Z' "
                       "WHERE command_id='uncertain-charge'")
        self.store.expire_commands()
        self.assertEqual(self.store.command_by_id("uncertain-charge")["status"], "timed_out")
        self.assertEqual(core.control_blocker(), "previous_command_unresolved")
        stop = {"command_id": "confirmed-stop", "device_id": self.device,
                "mode": "STOP", "target_power_w": 0}
        self.store.create_command(stop, "tester", "stop-confirmed-1")
        self.store.update_command(stop["command_id"], "applied")
        self.store.update_command(stop["command_id"], "verified_output")
        self.assertIsNone(core.control_blocker())

    def test_stop_requires_disarmed_board_and_new_zero_output(self):
        self.status()
        stop = {"command_id": "stop-actual", "device_id": self.device,
                "mode": "STOP", "target_power_w": 0}
        self.store.create_command(stop, "tester", "stop-actual-key")
        time.sleep(0.01)
        self.ingest("ack", command_id="stop-actual", result="applied", source="stm32",
                    simulated=False, controller_applied=True)
        self.assertEqual(self.store.command_by_id("stop-actual")["status"], "applied")
        time.sleep(0.01)
        self.telemetry(active_command_id="stop-actual", measured_charge_power_w=0.02,
                       validated_fields=["vbat_v", "ibat_a", "measured_charge_power_w"])
        self.assertEqual(self.store.command_by_id("stop-actual")["status"], "applied")
        self.status(stm32_power_armed=False, stm32_fault_mask=0x10001)
        time.sleep(0.01)
        self.telemetry(active_command_id="stop-actual", measured_charge_power_w=0.02,
                       validated_fields=["vbat_v", "ibat_a", "measured_charge_power_w"])
        self.assertEqual(self.store.command_by_id("stop-actual")["status"], "verified_output")

    def test_login_rate_limit(self):
        with TestClient(create_app(self.settings, start_mqtt=False)) as client:
            for _ in range(5):
                self.assertEqual(client.post("/api/login", headers={"Origin": "http://testserver"},
                    json={"username": "tester", "password": "wrong"}).status_code, 401)
            self.assertEqual(client.post("/api/login", headers={"Origin": "http://testserver"},
                json={"username": "tester", "password": "wrong"}).status_code, 429)

    def test_malformed_session_fails_closed(self):
        self.assertIsNone(read_session(self.settings.session_secret, "a.%%%"))

    def test_diagnostic_status_is_visible_without_promoting_it_to_validated_telemetry(self):
        self.status(execution_mode="diagnostic", stm32_power_armed=False,
                    stm32_hv_mv=17781, stm32_lv_mv=11946, stm32_load_ma=-25,
                    stm32_battery_temp_cC=2320, wifi_password="must-not-be-returned")
        event = self.store.latest(self.device, "status")
        node = diagnostic_node(event, 20)
        self.assertEqual(node["connection"], "online")
        self.assertEqual(node["measurement"]["solar_v"], 17.781)
        self.assertEqual(node["measurement"]["load_a"], -0.025)
        self.assertEqual(node["measurement"]["battery_temp_c"], 23.2)
        self.assertNotIn("wifi_password", json.dumps(node))
        self.assertNotEqual(self.core.snapshot()["nodes"][1]["quality"], "verified_live")
        self.assertEqual(self.core.control_blocker(), "server_control_disabled")

    def test_stale_cached_simulated_or_disconnected_diagnostics_hide_measurements(self):
        base = {"timestamp_utc": now(), "state": "online", "simulated": False,
                "_mqtt_retained": False, "stm32_uart_link_fresh": True,
                "stm32_measurement_fresh": True, "stm32_hv_mv": 17000}
        for changes in [{"_mqtt_retained": True}, {"simulated": True},
                        {"timestamp_utc": "2026-01-01T00:00:00Z"},
                        {"stm32_uart_link_fresh": False}, {"stm32_measurement_fresh": False}]:
            with self.subTest(changes=changes):
                result = diagnostic_node({"payload": base | changes, "received_utc": now()}, 20)
                self.assertIsNone(result["measurement"])

    def test_readonly_mqtt_client_never_publishes(self):
        broker = BrokerLink(self.settings, self.core)
        broker._started = True
        with patch.object(broker.client, "publish") as publish:
            self.assertEqual(broker.publish(self.device, {"mode": "STOP"}), "not_sent")
            publish.assert_not_called()

    def test_measurement_fault_does_not_hide_a_fresh_fault_report(self):
        self.status(execution_mode="diagnostic", stm32_measurement_fresh=False,
                    stm32_fault_mask=65536, stm32_power_armed=False)
        node = diagnostic_node(self.store.latest(self.device, "status"), 20)
        self.assertIsNone(node["measurement"])
        self.assertEqual(node["fault_mask"], 65536)
        self.assertIs(node["power_armed"], False)

    def test_timestamp_free_offline_lwt_invalidates_previous_live_state(self):
        self.status()
        self.telemetry()
        self.assertEqual(self.core.snapshot()["nodes"][1]["quality"], "verified_live")
        payload = {"schema_version": 1, "device_id": self.device, "state": "offline"}
        self.assertTrue(self.core.ingest(f"capstone/v1/{self.device}/status",
                                        json.dumps(payload).encode(), retained=True))
        node = diagnostic_node(self.store.latest(self.device, "status"), 20)
        self.assertEqual(node["connection"], "offline")
        self.assertIsNone(node["measurement"])
        self.assertIsNone(self.core.snapshot()["nodes"][1]["measurement"])

    def test_archived_experiments_are_public_and_do_not_become_live_telemetry(self):
        with TestClient(create_app(self.settings, start_mqtt=False)) as client:
            response = client.get("/api/public/experiments")
            self.assertEqual(response.status_code, 200)
            report = response.json()
            # Nginx serves this exact file to the public UI, without the backend
            # wrapper. Both delivery paths must satisfy the same render contract.
            static_report = json.loads((Path(__file__).resolve().parents[1] /
                                        "app/data/experiments.json").read_text(encoding="utf-8"))
            self.assertIs(static_report.get("available"), True)
            self.assertEqual(static_report, report)
            self.assertEqual(report["source_kind"], "archived_physical_measurements")
            self.assertEqual(report["report_date"], "2026-11-27")
            self.assertFalse(report["stage1_complete"])
            self.assertTrue(report["outputs_off_on_completion"])
            rows = report["comparison"]["rows"]
            self.assertEqual(sum(r["unique_frames"] for r in rows), 20)
            for row in rows:
                self.assertAlmostEqual(row["error_mv"], 1000 * (row["mqtt_mean_v"] - row["meter_v"]))
                self.assertLessEqual(abs(row["error_mv"]), 150)
            snapshot = client.get("/api/public/snapshot").json()
            self.assertTrue(all(n["quality"] != "verified_live" for n in snapshot["nodes"]))
            self.assertFalse(client.get("/health").json()["control_enabled"])


if __name__ == "__main__":
    unittest.main()
