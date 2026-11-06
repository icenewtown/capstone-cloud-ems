import json
from pathlib import Path
import sys
import unittest
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from command_handler import CommandHandler, utc_timestamp


NOW = 1_793_750_400_000
DEVICES = ("esp32-001", "esp32-002-pc-test")


def command(device=DEVICES[0], **changes):
    value = {
        "schema_version": 1, "device_id": device, "command_id": "cmd-test-1",
        "issued_at_utc": utc_timestamp(NOW), "expires_at_utc": utc_timestamp(NOW + 15_000),
        "mode": "NORMAL", "action": "CHARGE", "target_power_w": 100.0,
    }
    value.update(changes)
    return value


class CommandTests(unittest.TestCase):
    def setUp(self):
        self.state = CommandHandler(DEVICES[0], NOW - 1000)
        self.state.set_connected(True)

    def send(self, value=None, **options):
        if value is None:
            value = command()
        raw = json.dumps(value).encode() if isinstance(value, dict) else value
        options.setdefault("now_ms", NOW)
        options.setdefault("monotonic_now", 100.0)
        return self.state.handle(raw, **options)

    def test_both_devices_have_separate_topics_identity_and_cache(self):
        boots = set()
        for device in DEVICES:
            state = CommandHandler(device, NOW - 1000)
            state.set_connected(True)
            raw = json.dumps(command(device)).encode()
            a = state.handle(raw, now_ms=NOW, monotonic_now=100)
            b = state.handle(raw, now_ms=NOW, monotonic_now=101)
            self.assertEqual((a["device_id"], a["result"], b["result"]), (device, "accepted", "duplicate"))
            self.assertEqual(b["mock_apply_count"], 1)
            self.assertEqual(b["original_result"], "accepted")
            boots.add(a["boot_id"])
        self.assertEqual(len(boots), 2)

    def test_duplicate_after_expiry_returns_history_without_reactivating(self):
        self.assertEqual(self.send()["result"], "accepted")
        ack = self.send(now_ms=NOW + 16_000, monotonic_now=116)
        self.assertEqual((ack["result"], ack["mock_apply_count"]), ("duplicate", 1))
        self.assertFalse(self.state.mock_active)

    def test_control_conflicts_do_not_apply(self):
        self.send()
        changes = [
            {"action": "DISCHARGE"}, {"target_power_w": 101},
            {"issued_at_utc": utc_timestamp(NOW + 1)},
            {"expires_at_utc": utc_timestamp(NOW + 14_000)},
        ]
        for change in changes:
            with self.subTest(change=change):
                ack = self.send(command(**change))
                self.assertEqual(ack["reason"], "command_id_conflict")
                self.assertEqual(ack["mock_apply_count"], 1)

    def test_order_and_numeric_spelling_are_not_control_changes(self):
        self.send()
        obj = dict(reversed(list(command(target_power_w=100).items())))
        obj["trading_price_token_per_Wh"] = 2.0
        obj["source_sequences"] = {"other-node": 42}
        self.assertEqual(self.send(obj)["result"], "duplicate")

    def test_ack_is_correlated_and_never_claims_hardware_application(self):
        a = self.send()
        b = self.send()
        self.assertEqual(a["command_id"], "cmd-test-1")
        self.assertEqual((a["ack_sequence"], b["ack_sequence"]), (1, 2))
        self.assertEqual(a["execution_mode"], "mock")
        self.assertIs(a["controller_applied"], False)
        self.assertIs(a["simulated"], True)
        self.assertIsNone(a["reason"])

    def test_strict_json_and_size_limits(self):
        bad = [b'{"schema_version":', b'[]', b'{}{}', b'\xff',
               b'{"a":1,"a":2}', b'{"a":NaN}', b'{"a":Infinity}',
               b'{"\\u0061":1}', b'{"a":{"b":{"c":{"d":{}}}}}']
        for raw in bad:
            with self.subTest(raw=raw):
                a = self.send(raw)
                self.assertEqual((a["result"], a["reason"]), ("rejected", "invalid_json"))
                self.assertIsNone(a["command_id"])
        for raw in (b'', b'x' * 1025):
            self.assertEqual(self.send(raw)["reason"], "payload_size")
        self.assertEqual(self.state.mock_apply_count, 0)

    def test_field_validation(self):
        cases = [
            ({"command_id": "bad id"}, "invalid_command_id"),
            ({"schema_version": True}, "unsupported_schema"),
            ({"schema_version": 1.0}, "unsupported_schema"),
            ({"device_id": DEVICES[1]}, "wrong_device"),
            ({"mode": "AUTO"}, "invalid_mode"),
            ({"action": "STOP"}, "invalid_action"),
            ({"target_power_w": True}, "invalid_power"),
            ({"target_power_w": "100"}, "invalid_power"),
            ({"target_power_w": -1}, "power_out_of_range"),
            ({"target_power_w": 301}, "power_out_of_range"),
            ({"target_power_w": 10**500}, "power_out_of_range"),
            ({"extra": 1}, "unknown_field"),
            ({"issued_at_utc": "2026-02-30T00:00:00Z"}, "invalid_timestamp"),
            ({"issued_at_utc": "2026-11-04T12:00:00+00:00"}, "invalid_timestamp"),
            ({"expires_at_utc": utc_timestamp(NOW)}, "invalid_ttl"),
            ({"expires_at_utc": utc_timestamp(NOW + 30_001)}, "invalid_ttl"),
            ({"target_boot_id": "previous-boot"}, "wrong_boot"),
            ({"source_sequences": {DEVICES[0]: True}}, "invalid_source_sequences"),
            ({"source_sequences": {DEVICES[0]: 2**53}}, "invalid_source_sequences"),
            ({"source_sequences": {DEVICES[0]: 42}}, "source_not_this_boot"),
            ({"trading_price_token_per_Wh": -1}, "invalid_price"),
            ({"trading_price_token_per_Wh": False}, "invalid_price"),
        ]
        for fields, reason in cases:
            with self.subTest(fields=fields):
                self.assertEqual(self.send(command(**fields))["reason"], reason)
        self.assertEqual(self.state.mock_apply_count, 0)

    def test_nonfinite_exponent_rejected_without_crashing(self):
        raw = json.dumps(command()).replace('100.0', '1e999').encode()
        self.assertEqual(self.send(raw)["reason"], "power_out_of_range")

    def test_new_expired_future_and_before_boot_commands(self):
        self.assertEqual(self.send(now_ms=NOW + 15_000)["reason"], "expired")
        self.assertEqual(self.send(now_ms=NOW - 1001)["reason"], "issued_in_future")
        self.state.boot_barrier_ms = NOW + 1
        self.assertEqual(self.send()["reason"], "before_boot_sync")

    def test_power_and_future_skew_boundaries(self):
        for power in (0, 300):
            self.state = CommandHandler(DEVICES[0], NOW - 1000)
            self.state.set_connected(True)
            self.assertEqual(self.send(command(target_power_w=power), now_ms=NOW - 1000)["result"], "accepted")

    def test_wrong_boot_and_retained_commands_do_not_apply(self):
        self.assertEqual(self.send(command(target_boot_id=self.state.boot_id), retain=True)["reason"], "retained_command")
        self.assertEqual(self.state.mock_apply_count, 0)
        self.assertEqual(self.send(command(target_boot_id=self.state.boot_id))["result"], "accepted")

    def test_source_range_and_source_conflict(self):
        self.state.note_telemetry(100)
        self.state.note_telemetry(110)
        value = command(source_sequences={DEVICES[0]: 105})
        self.assertEqual(self.send(value)["result"], "accepted")
        value["source_sequences"][DEVICES[0]] = 106
        self.assertEqual(self.send(value)["reason"], "command_id_conflict")
        value["source_sequences"][DEVICES[0]] = 111
        self.assertEqual(self.send(value)["reason"], "source_not_this_boot")

    def test_reconnect_keeps_cache_and_does_not_reactivate_target(self):
        self.send()
        self.state.set_connected(False)
        self.assertFalse(self.state.mock_active)
        self.state.set_connected(True)
        self.assertEqual(self.send()["result"], "duplicate")
        self.assertFalse(self.state.mock_active)

    def test_restart_rejects_previous_boot_and_unbound_old_command(self):
        old_boot = self.state.boot_id
        self.send()
        self.state = CommandHandler(DEVICES[0], NOW + 1)
        self.state.set_connected(True)
        self.assertEqual(self.send(command(target_boot_id=old_boot), now_ms=NOW + 2)["reason"], "wrong_boot")
        self.assertEqual(self.send(now_ms=NOW + 2)["reason"], "before_boot_sync")

    def test_cache_expiry_does_not_allow_old_target_to_be_reapplied(self):
        self.send()
        self.assertEqual(self.send(now_ms=NOW + 61_000, monotonic_now=161)["reason"], "expired")
        self.assertEqual(self.state.mock_apply_count, 1)

    def test_cache_full_refuses_new_target_without_eviction(self):
        for i in range(128):
            obj = command(command_id=f"cmd-{i}", issued_at_utc=utc_timestamp(NOW + i))
            self.assertEqual(self.send(obj, now_ms=NOW + i)["result"], "accepted")
        obj = command(command_id="overflow", issued_at_utc=utc_timestamp(NOW + 129))
        self.assertEqual(self.send(obj, now_ms=NOW + 129)["reason"], "dedup_cache_full")
        self.assertEqual(self.state.mock_apply_count, 128)
        self.assertEqual(self.send(command(command_id="cmd-0"))["result"], "duplicate")

    def test_older_new_id_does_not_overwrite_target(self):
        self.send()
        self.assertEqual(self.send(command(command_id="same-time"))["reason"], "out_of_order")

    def test_rejected_command_does_not_poison_id_cache(self):
        self.send(command(target_power_w=301))
        self.assertEqual(self.send()["result"], "accepted")

    def test_concurrent_duplicates_only_apply_once(self):
        with ThreadPoolExecutor(max_workers=8) as pool:
            acks = list(pool.map(lambda _: self.send(), range(32)))
        self.assertEqual(sum(a["result"] == "accepted" for a in acks), 1)
        self.assertEqual(self.state.mock_apply_count, 1)
        self.assertEqual(len({a["ack_sequence"] for a in acks}), 32)

    def test_monotonic_deadline_survives_wall_clock_rollback(self):
        self.send()
        self.state.tick(NOW - 10_000, 115)
        self.assertFalse(self.state.mock_active)


if __name__ == "__main__":
    unittest.main()
