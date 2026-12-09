"""MQTT input validation and the public/control state model."""

from collections import deque
from datetime import datetime, timezone
import hashlib
import json
import math
import re
from threading import Lock

from .config import Settings
from .store import Store


TOPIC = re.compile(r"^capstone/v1/([A-Za-z0-9_-]+)/(status|telemetry|ack)$")
MEASUREMENTS = {
    "vbus_v": (0, 100),
    "vsolar_v": (0, 60),
    "vbat_v": (0, 30),
    "ibat_a": (-30, 30),
    "idcdc_a": (-30, 30),
    "battery_temp_c": (-40, 100),
}


def validated_measurements(payload: dict) -> dict:
    """Only expose individually validated board measurements, never estimates."""
    declared = payload.get("validated_fields")
    if not isinstance(declared, list) or payload.get("measurement_source") != "stm32":
        return {}
    allowed = set(declared)
    return {key: number for key, (low, high) in MEASUREMENTS.items()
            if key in allowed and type(number := payload.get(key)) in (int, float)
            and math.isfinite(number) and low <= number <= high}


def parse_utc(value: object) -> datetime | None:
    if not isinstance(value, str):
        return None
    try:
        result = datetime.fromisoformat(value.replace("Z", "+00:00"))
        return result.astimezone(timezone.utc) if result.tzinfo else None
    except ValueError:
        return None


def age_seconds(value: object) -> float:
    stamp = parse_utc(value)
    return (datetime.now(timezone.utc) - stamp).total_seconds() if stamp else math.inf


def fresh(event: dict | None, max_age: int) -> bool:
    if not event:
        return False
    return (-2 <= age_seconds(event["payload"].get("timestamp_utc")) <= max_age and
            0 <= age_seconds(event["received_utc"]) <= max_age)


class DashboardCore:
    def __init__(self, settings: Settings, store: Store):
        self.settings = settings
        self.store = store
        self._ingested = 0
        self._series_lock = Lock()
        self._live_series: dict[str, deque[dict]] = {
            d: deque(maxlen=180) for d in settings.device_ids
        }
        self._hw_cache: dict[str, dict] = {}

    def live_series_for(self, device_id: str) -> list[dict]:
        with self._series_lock:
            buf = self._live_series.get(device_id)
            return list(buf) if buf else []

    def _record_live_point(self, device_id: str, kind: str, payload: dict) -> None:
        if payload.get("_mqtt_retained") is not False:
            return
        ts = payload.get("timestamp_utc")
        if not isinstance(ts, str):
            return
        if kind == "status" and payload.get("stm32_measurement_fresh") is True:
            lv = payload.get("stm32_lv_mv")
            hv = payload.get("stm32_hv_mv")
            armed = payload.get("stm32_power_armed") is True
            vbat = round(float(lv) / 1000.0, 3) if type(lv) in (int, float) and math.isfinite(lv) else None
            vsol = round(float(hv) / 1000.0, 3) if type(hv) in (int, float) and math.isfinite(hv) else None
            with self._series_lock:
                self._hw_cache[device_id] = {
                    "t": ts,
                    "vsolar_v": vsol,
                    "vbat_v": vbat,
                    "power_armed": armed,
                }
                buf = self._live_series.setdefault(device_id, deque(maxlen=180))
                # Only append a status-only point if no telemetry point arrived within 3 s
                recent_tel = bool(buf and buf[-1].get("pgen_w") is not None and abs(age_seconds(buf[-1]["t"])) <= 3.0)
                if not recent_tel and vbat is not None:
                    duty_est = round(min(max((vbat / vsol) * 100.0, 0.0), 100.0), 1) if (armed and vsol and vsol > 1.0) else 0.0
                    buf.append({
                        "t": ts,
                        "vbus_v": vbat,
                        "vsolar_v": vsol,
                        "pgen_w": None,
                        "pload_w": None,
                        "soc_pct": None,
                        "duty_est_pct": duty_est,
                        "armed": armed,
                    })
        elif kind == "telemetry":
            vbus = payload.get("vbus_v")
            pgen = payload.get("pgen_w")
            pload = payload.get("pload_w")
            soc = payload.get("soc_pct")
            vsol = payload.get("vsolar_v")
            if type(vbus) in (int, float) and math.isfinite(vbus):
                vbus_f = round(float(vbus), 3)
                pgen_f = round(float(pgen), 3) if type(pgen) in (int, float) and math.isfinite(pgen) else None
                pload_f = round(float(pload), 3) if type(pload) in (int, float) and math.isfinite(pload) else None
                soc_f = round(float(soc), 2) if type(soc) in (int, float) and math.isfinite(soc) else None
                vsol_f = round(float(vsol), 3) if type(vsol) in (int, float) and math.isfinite(vsol) else None
                with self._series_lock:
                    cached_hw = self._hw_cache.get(device_id)
                    armed = bool(pgen_f is not None and pgen_f > 0.2)
                    if cached_hw and abs(age_seconds(cached_hw.get("t"))) <= 15.0:
                        if vsol_f is None:
                            vsol_f = cached_hw.get("vsolar_v")
                        armed = bool(cached_hw.get("power_armed")) or armed
                    duty_est = (
                        round(min(max((vbus_f / vsol_f) * 100.0, 0.0), 100.0), 1)
                        if (armed and vsol_f is not None and vsol_f > 1.0)
                        else 0.0
                    )
                    pt = {
                        "t": ts,
                        "vbus_v": vbus_f,
                        "pgen_w": pgen_f,
                        "pload_w": pload_f,
                        "soc_pct": soc_f,
                        "vsolar_v": vsol_f,
                        "duty_est_pct": duty_est,
                        "armed": armed,
                    }
                    self._live_series.setdefault(device_id, deque(maxlen=180)).append(pt)

    def ingest(self, topic: str, raw: bytes, retained: bool = False) -> bool:
        match = TOPIC.fullmatch(topic)
        if not match or len(raw) > 8192:
            return False
        device_id, kind = match.groups()
        if device_id not in self.settings.device_ids:
            return False
        try:
            payload = json.loads(raw)
        except (UnicodeError, ValueError):
            return False
        if (not isinstance(payload, dict) or payload.get("device_id") != device_id or
                type(payload.get("schema_version")) is not int or
                payload["schema_version"] != 1):
            return False
        if kind in {"status", "telemetry"} and not parse_utc(payload.get("timestamp_utc")):
            # Offline LWT messages can omit a device timestamp. They can only
            # invalidate freshness, never establish a live measurement.
            if not (kind == "status" and payload.get("state") == "offline"):
                return False
        if kind == "ack" and not isinstance(payload.get("command_id"), str):
            return False
        payload["_mqtt_retained"] = retained
        sequence = payload.get("ack_sequence" if kind == "ack" else "sequence")
        boot = payload.get("boot_id")
        if isinstance(sequence, int) and isinstance(boot, str) and boot:
            key = f"{device_id}:{kind}:{boot}:{sequence}"
        else:
            key = hashlib.sha256(topic.encode() + raw).hexdigest()
        inserted = self.store.put_event(key, device_id, kind, payload)
        if inserted and kind in {"telemetry", "status"}:
            self._record_live_point(device_id, kind, payload)
        if inserted and kind == "ack":
            command_id = payload["command_id"]
            command = self.store.command_by_id(command_id)
            ack_time = parse_utc(payload.get("timestamp_utc"))
            created = parse_utc(command["created_utc"]) if command else None
            status = self.store.latest(device_id, "status")
            current_boot = status["payload"].get("boot_id") if status else None
            if (command and command["device_id"] == device_id and
                    ack_time and created and created <= ack_time <= datetime.now(timezone.utc) and
                    0 <= age_seconds(payload["timestamp_utc"]) <= 30 and
                    payload.get("boot_id") and payload.get("boot_id") == current_boot and
                    fresh(status, self.settings.status_stale_s) and
                    payload.get("_mqtt_retained") is False and
                    payload.get("source") == "stm32" and payload.get("simulated") is False):
                result = payload.get("result")
                reason = payload.get("reason")
                reason = reason[:120] if isinstance(reason, str) else None
                if result == "rejected":
                    self.store.update_command(command_id, "rejected", reason, payload)
                elif result == "accepted":
                    self.store.update_command(command_id, "accepted", reason, payload)
                elif result == "applied" and payload.get("controller_applied") is True:
                    self.store.update_command(command_id, "applied", reason, payload)
        if inserted and kind == "telemetry":
            command_id = payload.get("active_command_id")
            if (isinstance(command_id, str) and payload.get("simulated") is False and
                    payload.get("measurement_validated") is True):
                command = self.store.command_by_id(command_id)
                measured = payload.get("measured_charge_power_w")
                ack = json.loads(command["ack_json"]) if command and command["ack_json"] else None
                ack_time = parse_utc(ack.get("timestamp_utc")) if ack else None
                telemetry_time = parse_utc(payload.get("timestamp_utc"))
                status = self.store.latest(device_id, "status")
                state = status["payload"] if status else {}
                if (command and command["device_id"] == device_id and
                        command["status"] in {"applied", "output_unverified"} and
                        ack_time and telemetry_time and
                        telemetry_time > ack_time and fresh(status, self.settings.status_stale_s) and
                        fresh({"payload": payload, "received_utc": datetime.now(timezone.utc).isoformat()},
                              self.settings.telemetry_stale_s) and
                        payload.get("_mqtt_retained") is False and
                        state.get("_mqtt_retained") is False and
                        state.get("state") == "online" and
                        state.get("execution_mode") == "real" and
                        state.get("simulated") is False and
                        state.get("boot_id") == payload.get("boot_id") == ack.get("boot_id") and
                        state.get("stm32_measurement_fresh") is True and
                        payload.get("measurement_source") == "stm32" and
                        isinstance(payload.get("validated_fields"), list) and
                        "measured_charge_power_w" in payload["validated_fields"] and
                        type(measured) in (int, float) and math.isfinite(measured) and
                        payload.get("boot_id")):
                    target = command["target_power_w"]
                    if command["mode"] == "STOP":
                        verified = state.get("stm32_power_armed") is False and abs(measured) <= 0.1
                    else:
                        tolerance = max(0.5, target * 0.1)
                        verified = (state.get("stm32_power_armed") is True and
                                    type(state.get("stm32_fault_mask")) is int and
                                    state["stm32_fault_mask"] == 0 and
                                    abs(measured - target) <= tolerance)
                    if verified:
                        self.store.update_command(command_id, "verified_output")
        if inserted:
            self._ingested += 1
            if self._ingested % 1000 == 0:
                self.store.prune(self.settings.retention_days)
        return inserted

    def _node(self, device_id: str) -> dict:
        status = self.store.latest(device_id, "status")
        telemetry = self.store.latest(device_id, "telemetry")
        state = status["payload"] if status else {}
        live_status = (fresh(status, self.settings.status_stale_s) and
                       state.get("state") == "online" and
                       state.get("_mqtt_retained") is False)
        verified_status = (live_status and state.get("simulated") is False and
                           state.get("execution_mode") == "real" and
                           state.get("stm32_uart_link_fresh") is True)
        measurement = None
        measurement_time = None
        if telemetry:
            data = telemetry["payload"]
            if (verified_status and fresh(telemetry, self.settings.telemetry_stale_s) and
                    data.get("simulated") is False and
                    data.get("measurement_validated") is True and
                    data.get("boot_id") == state.get("boot_id") and
                    state.get("stm32_measurement_fresh") is True and
                    type(state.get("stm32_fault_mask")) is int and
                    state["stm32_fault_mask"] == 0):
                values = validated_measurements(data)
                if values:
                    measurement = values
                    measurement_time = data["timestamp_utc"]
        if measurement:
            quality = "verified_live"
        elif verified_status:
            quality = "no_verified_measurement"
        elif live_status:
            quality = "diagnostic_or_simulated"
        elif status:
            quality = "stale_or_offline"
        else:
            quality = "pending_validation"
        return {
            "device_id": device_id,
            "quality": quality,
            "state": state.get("state") if live_status else "unknown",
            "status_time_utc": state.get("timestamp_utc") if live_status else None,
            "status_received_utc": status["received_utc"] if status else None,
            "fault_mask": state.get("stm32_fault_mask") if verified_status else None,
            "power_armed": state.get("stm32_power_armed") if verified_status else None,
            "measurement": measurement,
            "measurement_time_utc": measurement_time,
        }

    def snapshot(self) -> dict:
        return {
            "server_time_utc": datetime.now(timezone.utc).isoformat().replace("+00:00", "Z"),
            "control_device_id": self.settings.control_device_id,
            "nodes": [self._node(device_id) for device_id in self.settings.device_ids],
        }

    def control_blocker(self) -> str | None:
        s = self.settings
        if not s.controls_enabled or s.max_charge_w <= 0:
            return "server_control_disabled"
        self.store.expire_commands()
        if self.store.unresolved_command_exists():
            return "previous_command_unresolved"
        status = self.store.latest(s.control_device_id, "status")
        telemetry = self.store.latest(s.control_device_id, "telemetry")
        if not fresh(status, s.status_stale_s) or status["payload"].get("_mqtt_retained") is not False:
            return "status_stale"
        p = status["payload"]
        for key, expected, reason in (
            ("state", "online", "offline"),
            ("execution_mode", "real", "not_real_mode"),
            ("simulated", False, "simulated_status"),
            ("hardware_control_ready", True, "hardware_not_ready"),
            ("stm32_uart_link_fresh", True, "board_link_stale"),
            ("stm32_measurement_fresh", True, "measurement_stale"),
            ("stm32_power_armed", True, "power_stage_locked"),
            ("stm32_fault_mask", 0, "board_fault"),
        ):
            if p.get(key) != expected or (key == "stm32_fault_mask" and type(p.get(key)) is not int):
                return reason
        if not p.get("boot_id") or not fresh(telemetry, s.telemetry_stale_s):
            return "telemetry_stale"
        q = telemetry["payload"]
        values = validated_measurements(q)
        if (q.get("simulated") is not False or q.get("measurement_validated") is not True or
                q.get("boot_id") != p["boot_id"] or
                not {"vbat_v", "ibat_a"}.issubset(values)):
            return "telemetry_unverified"
        return None

    def history(self, device_id: str, minutes: int) -> list[dict]:
        if device_id not in self.settings.device_ids:
            return []
        status = self.store.latest(device_id, "status")
        state = status["payload"] if status else {}
        if (not fresh(status, self.settings.status_stale_s) or
                state.get("_mqtt_retained") is not False or
                state.get("state") != "online" or
                state.get("simulated") is not False or
                state.get("execution_mode") != "real" or
                state.get("stm32_uart_link_fresh") is not True or
                state.get("stm32_measurement_fresh") is not True or
                state.get("stm32_fault_mask") != 0 or
                type(state.get("stm32_fault_mask")) is not int or
                not state.get("boot_id")):
            return []
        from datetime import timedelta
        cutoff = (datetime.now(timezone.utc) - timedelta(minutes=minutes)).isoformat().replace("+00:00", "Z")
        rows = self.store.history(device_id, cutoff)
        result = []
        for row in rows:
            p = row["payload"]
            if (p.get("simulated") is not False or p.get("measurement_validated") is not True or
                    p.get("boot_id") != state["boot_id"] or
                    not parse_utc(p.get("timestamp_utc")) or
                    abs((parse_utc(p["timestamp_utc"]) - parse_utc(row["received_utc"])).total_seconds()) > 20):
                continue
            values = validated_measurements(p)
            if values:
                result.append({"timestamp_utc": p.get("timestamp_utc"), "values": values})
        return result
