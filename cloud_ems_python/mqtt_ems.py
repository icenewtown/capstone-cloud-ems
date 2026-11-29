"""MQTT adapter for the existing EMS decision model.

This process consumes device telemetry and runs the already validated EMS
functions. Command publication is disabled by default until the firmware team
confirms power sign, command mode, and per-device power limits.
"""

from __future__ import annotations

from dataclasses import dataclass
from datetime import datetime, timedelta, timezone
import json
import logging
from logging.handlers import RotatingFileHandler
import math
import os
import threading
import time
import uuid

import paho.mqtt.client as mqtt

import config
from mqtt_transport import create_client
from ems import (
    Node,
    calculate_surplus,
    calculate_total_demand,
    calculate_total_supply,
    check_eligibility,
    classify_role,
    dc_bus_protection,
    matching_engine,
    pricing_engine,
)


LOG = logging.getLogger("cloud_ems.mqtt")
REQUIRED_TELEMETRY = {
    "schema_version", "device_id", "sequence", "timestamp_utc", "soc_pct",
    "vbus_v", "ibat_a", "pgen_w", "pload_w", "faults",
}


def env_required(name: str) -> str:
    value = os.environ.get(name, "").strip()
    if not value:
        raise RuntimeError(f"Required environment variable is missing: {name}")
    return value


def parse_device_map(raw: str) -> dict[str, int]:
    """Parse `1:esp32-001,2:esp32-002,...` into device ID -> model node ID."""
    result: dict[str, int] = {}
    for entry in raw.split(","):
        node_id, device_id = entry.strip().split(":", 1)
        result[device_id.strip()] = int(node_id.strip())
    expected = set(range(1, config.NUM_NODES + 1))
    if set(result.values()) != expected or len(result) != config.NUM_NODES:
        raise RuntimeError(
            f"MQTT_DEVICE_ID_MAP must map exactly node IDs {sorted(expected)}"
        )
    return result


def parse_utc(value: str) -> datetime:
    parsed = datetime.fromisoformat(value.replace("Z", "+00:00"))
    if parsed.tzinfo is None:
        raise ValueError("timestamp_utc must include a timezone")
    return parsed.astimezone(timezone.utc)


def finite_number(payload: dict, name: str) -> float:
    value = payload[name]
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise ValueError(f"{name} must be numeric")
    value = float(value)
    if not math.isfinite(value):
        raise ValueError(f"{name} must be finite")
    return value


@dataclass(frozen=True)
class Telemetry:
    device_id: str
    node_id: int
    sequence: int
    timestamp: datetime
    received_monotonic: float
    soc_pct: float
    vbus_v: float
    ibat_a: float
    pgen_w: float
    pload_w: float
    faults: tuple
    boot_id: str | None = None
    simulated: bool | None = None


@dataclass(frozen=True)
class DeviceStatus:
    boot_id: str | None
    timestamp: datetime | None
    received_monotonic: float
    reason: str


@dataclass
class PendingCommand:
    device_id: str
    command_id: str
    issued_at_utc: datetime
    expires_at_utc: datetime
    published_monotonic: float
    expected_boot_id: str | None
    action: str
    target_power_w: float
    state: str = "pending"
    updated_monotonic: float = 0.0


class EMSMqttService:
    def __init__(self) -> None:
        self.host = env_required("MQTT_HOST")
        self.port = int(os.environ.get("MQTT_PORT", "8883"))
        self.username = env_required("MQTT_USERNAME")
        self.password = env_required("MQTT_PASSWORD")
        self.ca_file = env_required("MQTT_TLS_CA_FILE")
        self.client_id = env_required("MQTT_CLIENT_ID")
        self.device_to_node = parse_device_map(env_required("MQTT_DEVICE_ID_MAP"))
        self.node_to_device = {node: device for device, node in self.device_to_node.items()}
        self.control_interval_s = float(
            os.environ.get("MQTT_CONTROL_INTERVAL_S", str(config.DT_S))
        )
        self.stale_after_s = float(os.environ.get("MQTT_STALE_AFTER_S", "5"))
        self.status_stale_after_s = float(os.environ.get("MQTT_STATUS_STALE_AFTER_S", "20"))
        self.future_skew_s = float(os.environ.get("MQTT_MAX_FUTURE_SKEW_S", "30"))
        self.commands_enabled = os.environ.get("MQTT_COMMANDS_ENABLED", "false").lower() in {
            "1", "true", "yes",
        }
        self.max_command_power_w = float(
            os.environ.get("MQTT_MAX_COMMAND_POWER_W", "0")
        )
        if self.control_interval_s <= 0 or self.stale_after_s <= 0 or self.status_stale_after_s <= 0:
            raise RuntimeError("MQTT control, telemetry, and status intervals must be positive")
        if not math.isclose(self.control_interval_s, config.DT_S):
            raise RuntimeError(
                "MQTT_CONTROL_INTERVAL_S must match the validated EMS DT_S; "
                "change both only after revalidating the model"
            )
        if self.commands_enabled and self.max_command_power_w <= 0:
            raise RuntimeError(
                "Set MQTT_MAX_COMMAND_POWER_W before enabling command publication"
            )

        self.telemetry: dict[str, Telemetry] = {}
        self.device_status: dict[str, DeviceStatus] = {}
        self.broker_connected = False
        self.lock = threading.Lock()
        self.command_lock = threading.RLock()
        self.pending_commands: dict[tuple[str, str], PendingCommand] = {}
        self.device_boot_ids: dict[str, str] = {}
        self.client = create_client(self.client_id)
        self.client.on_connect = self.on_connect
        self.client.on_subscribe = self.on_subscribe
        self.client.on_disconnect = self.on_disconnect
        self.client.on_message = self.on_message
        self._last_suppression = None

    def on_connect(self, client, userdata, flags, reason_code, properties) -> None:
        if reason_code.is_failure:
            LOG.error("Broker rejected MQTT connection: %s", reason_code)
            return
        with self.lock:
            self.telemetry.clear()
            self.device_status.clear()
            self.broker_connected = True
        LOG.info("Connected to broker; subscribing to mapped device telemetry, ack, and status")
        for device_id in sorted(self.device_to_node):
            for suffix in ("telemetry", "ack", "status"):
                topic = f"capstone/v1/{device_id}/{suffix}"
                result, _mid = client.subscribe(topic, qos=1)
                if result != mqtt.MQTT_ERR_SUCCESS:
                    LOG.error("Could not subscribe to %s (rc=%s)", topic, result)

    def on_disconnect(self, client, userdata, disconnect_flags, reason_code, properties) -> None:
        with self.lock:
            self.broker_connected = False
            self.telemetry.clear()
            self.device_status.clear()
        if reason_code.is_failure:
            LOG.warning("Broker connection dropped: %s", reason_code)

    def on_subscribe(self, client, userdata, mid, reason_code_list, properties) -> None:
        if any(code.is_failure for code in reason_code_list):
            LOG.error("Broker rejected one or more subscriptions: %s", reason_code_list)
        else:
            LOG.info("Broker accepted subscriptions: %s", reason_code_list)

    def _record_status(self, device_id: str, payload: dict | None) -> None:
        received = time.monotonic()
        timestamp = None
        boot_id = None
        reason = "invalid_status"
        if isinstance(payload, dict):
            value = payload.get("boot_id")
            if isinstance(value, str) and 0 < len(value) <= 64:
                boot_id = value
            if payload.get("state") == "offline":
                reason = "offline"
            elif payload.get("device_id") != device_id:
                reason = "device_mismatch"
            elif type(payload.get("schema_version")) is not int or payload["schema_version"] != 1:
                reason = "schema_mismatch"
            elif payload.get("state") != "online":
                reason = "not_online"
            elif boot_id is None:
                reason = "missing_boot_id"
            else:
                try:
                    timestamp = parse_utc(payload["timestamp_utc"])
                except (KeyError, AttributeError, TypeError, ValueError):
                    reason = "invalid_timestamp"
                else:
                    age_s = (datetime.now(timezone.utc) - timestamp).total_seconds()
                    if age_s > self.status_stale_after_s or age_s < -self.future_skew_s:
                        reason = "status_timestamp_out_of_range"
                    elif payload.get("execution_mode") != "real":
                        reason = "not_real_mode"
                    elif payload.get("simulated") is not False:
                        reason = "simulated_or_unknown_status"
                    elif payload.get("hardware_control_ready") is not True:
                        reason = "hardware_not_ready"
                    elif payload.get("stm32_uart_link_fresh") is not True:
                        reason = "board_link_not_fresh"
                    elif payload.get("stm32_measurement_fresh") is not True:
                        reason = "board_measurement_not_fresh"
                    elif payload.get("stm32_power_armed") is not True:
                        reason = "power_stage_locked"
                    elif type(payload.get("stm32_fault_mask")) is not int or payload["stm32_fault_mask"] != 0:
                        reason = "board_fault_or_unknown"
                    else:
                        reason = "ready"
        with self.lock:
            self.device_status[device_id] = DeviceStatus(boot_id, timestamp, received, reason)
        LOG.info("Device status: device=%s control_readiness=%s", device_id, reason)

    def on_message(self, client, userdata, message) -> None:
        self._expire_pending_commands()
        if not message.topic.endswith("/telemetry"):
            topic_parts = message.topic.split("/")
            if len(topic_parts) != 4 or topic_parts[:2] != ["capstone", "v1"] or topic_parts[3] not in {"ack", "status"}:
                LOG.warning("Ignoring message on unexpected topic %s", message.topic)
                return
            topic_device = topic_parts[2]
            if topic_device not in self.device_to_node:
                LOG.warning("Ignoring message for unmapped device %s", topic_device)
                return
            try:
                payload = json.loads(message.payload.decode("utf-8"))
            except (UnicodeDecodeError, json.JSONDecodeError):
                LOG.warning("Ignoring invalid JSON on %s", message.topic)
                if topic_parts[3] == "status":
                    self._record_status(topic_device, None)
                return
            if not isinstance(payload, dict):
                LOG.warning("Ignoring non-object JSON on %s", message.topic)
                if topic_parts[3] == "status":
                    self._record_status(topic_device, None)
                return
            if payload.get("device_id") not in (None, topic_device):
                LOG.warning("Ignoring device payload/topic mismatch on %s", message.topic)
                if topic_parts[3] == "status":
                    self._record_status(topic_device, None)
                return
            if topic_parts[3] == "ack":
                self._handle_ack(topic_device, payload)
            else:
                self._record_status(topic_device, payload)
                boot_id = payload.get("boot_id")
                if isinstance(boot_id, str) and 0 < len(boot_id) <= 64 and payload.get("state") == "online":
                    with self.command_lock:
                        self.device_boot_ids[topic_device] = boot_id
                LOG.info(
                    "Device status received: topic=%s boot_id=%s payload_bytes=%d",
                    message.topic,
                    boot_id if isinstance(boot_id, str) else "unknown",
                    len(message.payload),
                )
            return
        try:
            payload = json.loads(message.payload.decode("utf-8"))
            if not isinstance(payload, dict):
                raise ValueError("payload must be a JSON object")
            missing = REQUIRED_TELEMETRY - payload.keys()
            if missing:
                raise ValueError(f"missing fields: {sorted(missing)}")
            topic_parts = message.topic.split("/")
            if len(topic_parts) != 4 or topic_parts[:2] != ["capstone", "v1"]:
                raise ValueError("unexpected telemetry topic")
            device_id = topic_parts[2]
            if payload["device_id"] != device_id:
                raise ValueError("device_id does not match topic")
            node_id = self.device_to_node.get(device_id)
            if node_id is None:
                raise ValueError("device_id is not in MQTT_DEVICE_ID_MAP")
            if payload["schema_version"] != 1:
                raise ValueError("unsupported schema_version")
            sequence = payload["sequence"]
            if isinstance(sequence, bool) or not isinstance(sequence, int) or sequence < 0:
                raise ValueError("sequence must be a non-negative integer")
            timestamp = parse_utc(payload["timestamp_utc"])
            age_s = (datetime.now(timezone.utc) - timestamp).total_seconds()
            if age_s > self.stale_after_s:
                raise ValueError(f"telemetry is expired ({age_s:.3f}s old)")
            if age_s < -self.future_skew_s:
                raise ValueError(f"timestamp is too far in the future ({-age_s:.3f}s)")
            soc_pct = finite_number(payload, "soc_pct")
            if not 0 <= soc_pct <= 100:
                raise ValueError("soc_pct must be between 0 and 100")
            faults = payload["faults"]
            if not isinstance(faults, list) or any(not isinstance(fault, str) for fault in faults):
                raise ValueError("faults must be a list of strings")
            boot_id = payload.get("boot_id")
            if boot_id is not None and (not isinstance(boot_id, str) or not 0 < len(boot_id) <= 64):
                raise ValueError("boot_id must be a non-empty string of at most 64 characters")
            simulated = payload.get("simulated")
            if simulated is not None and type(simulated) is not bool:
                raise ValueError("simulated must be boolean")
            item = Telemetry(
                device_id=device_id,
                node_id=node_id,
                sequence=sequence,
                timestamp=timestamp,
                received_monotonic=time.monotonic(),
                soc_pct=soc_pct,
                vbus_v=finite_number(payload, "vbus_v"),
                ibat_a=finite_number(payload, "ibat_a"),
                pgen_w=finite_number(payload, "pgen_w"),
                pload_w=finite_number(payload, "pload_w"),
                faults=tuple(faults),
                boot_id=boot_id,
                simulated=simulated,
            )
            with self.lock:
                previous = self.telemetry.get(device_id)
                if previous and sequence <= previous.sequence:
                    LOG.warning("Ignoring duplicate or out-of-order sample from %s", device_id)
                    return
                self.telemetry[device_id] = item
        except (UnicodeDecodeError, json.JSONDecodeError, KeyError, TypeError, ValueError) as exc:
            LOG.warning("Ignoring invalid telemetry on %s: %s", message.topic, exc)

    def _handle_ack(self, topic_device: str, payload: dict) -> None:
        device_id = payload.get("device_id")
        command_id = payload.get("command_id")
        result = payload.get("result")
        boot_id = payload.get("boot_id")
        if device_id != topic_device:
            LOG.warning(
                "COMMAND_ACK_UNMATCHED %s",
                json.dumps({"reason": "missing_or_mismatched_device_id", "topic_device": topic_device}),
            )
            return
        if not isinstance(command_id, str) or not command_id:
            LOG.warning(
                "COMMAND_ACK_UNMATCHED %s",
                json.dumps({"device_id": device_id, "command_id": command_id, "reason": "missing_command_id", "result": result}),
            )
            return
        if result not in {"accepted", "rejected", "duplicate"}:
            LOG.warning(
                "COMMAND_ACK_UNMATCHED %s",
                json.dumps({"device_id": device_id, "command_id": command_id, "reason": "invalid_result", "result": result}),
            )
            return
        if not isinstance(boot_id, str) or not boot_id:
            LOG.warning(
                "COMMAND_ACK_UNMATCHED %s",
                json.dumps({"device_id": device_id, "command_id": command_id, "reason": "missing_boot_id", "result": result}),
            )
            return

        key = (device_id, command_id)
        now_mono = time.monotonic()
        with self.command_lock:
            pending = self.pending_commands.get(key)
            if pending is None:
                LOG.info(
                    "COMMAND_ACK_UNMATCHED %s",
                    json.dumps({
                        "device_id": device_id,
                        "command_id": command_id,
                        "boot_id": boot_id,
                        "result": result,
                        "reason": "no_pending_command",
                    }, separators=(",", ":"), sort_keys=True),
                )
                return

            was_timed_out = pending.state == "unknown_timeout"
            if pending.expected_boot_id and boot_id != pending.expected_boot_id:
                pending.state = "unknown_boot_mismatch"
                pending.updated_monotonic = now_mono
                LOG.warning(
                    "COMMAND_ACK %s",
                    json.dumps({
                        "device_id": device_id,
                        "command_id": command_id,
                        "state": pending.state,
                        "expected_boot_id": pending.expected_boot_id,
                        "ack_boot_id": boot_id,
                        "result": result,
                    }, separators=(",", ":"), sort_keys=True),
                )
                return
            if result == "duplicate" and payload.get("original_result") != "accepted":
                pending.state = "unknown_invalid_duplicate_ack"
                pending.updated_monotonic = now_mono
                LOG.error(
                    "COMMAND_ACK %s",
                    json.dumps({
                        "device_id": device_id,
                        "command_id": command_id,
                        "state": pending.state,
                        "boot_id": boot_id,
                        "result": result,
                        "original_result": payload.get("original_result"),
                    }, separators=(",", ":"), sort_keys=True),
                )
                return

            pending.state = result
            pending.updated_monotonic = now_mono
            LOG.info(
                "COMMAND_ACK %s",
                json.dumps({
                    "device_id": device_id,
                    "command_id": command_id,
                    "state": pending.state,
                    "boot_id": boot_id,
                    "ack_sequence": payload.get("ack_sequence"),
                    "result": result,
                    "reason": payload.get("reason"),
                    "original_result": payload.get("original_result"),
                    "execution_mode": payload.get("execution_mode"),
                    "simulated": payload.get("simulated"),
                    "controller_applied": payload.get("controller_applied"),
                    "late_after_timeout": was_timed_out,
                }, separators=(",", ":"), sort_keys=True),
            )

    def _expire_pending_commands(self) -> None:
        now_utc = datetime.now(timezone.utc)
        now_mono = time.monotonic()
        with self.command_lock:
            expired = []
            for key, pending in self.pending_commands.items():
                if pending.state == "pending" and now_utc >= pending.expires_at_utc:
                    pending.state = "unknown_timeout"
                    pending.updated_monotonic = now_mono
                    expired.append(pending)
            for pending in expired:
                LOG.warning(
                    "COMMAND_ACK %s",
                    json.dumps({
                        "device_id": pending.device_id,
                        "command_id": pending.command_id,
                        "state": pending.state,
                        "reason": "ack_timeout_or_unknown",
                        "action": pending.action,
                        "target_power_w": pending.target_power_w,
                    }, separators=(",", ":"), sort_keys=True),
                )
            for key, pending in list(self.pending_commands.items()):
                if (
                    pending.state != "pending"
                    and pending.updated_monotonic
                    and now_mono - pending.updated_monotonic > 300
                ):
                    del self.pending_commands[key]

    def _register_pending_command(self, command: dict) -> bool:
        device_id = command["device_id"]
        command_id = command["command_id"]
        key = (device_id, command_id)
        issued = parse_utc(command["issued_at_utc"])
        expires = parse_utc(command["expires_at_utc"])
        now_mono = time.monotonic()
        with self.command_lock:
            self._expire_pending_commands()
            if key in self.pending_commands:
                LOG.error("Refusing to publish duplicate pending command %s for %s", command_id, device_id)
                return False
            if sum(item.state == "pending" for item in self.pending_commands.values()) >= 256:
                LOG.error("Pending command table is full; suppressing command %s for %s", command_id, device_id)
                return False
            expected_boot_id = command.get("target_boot_id") or self.device_boot_ids.get(device_id)
            self.pending_commands[key] = PendingCommand(
                device_id=device_id,
                command_id=command_id,
                issued_at_utc=issued,
                expires_at_utc=expires,
                published_monotonic=now_mono,
                expected_boot_id=expected_boot_id,
                action=command["action"],
                target_power_w=float(command["target_power_w"]),
                updated_monotonic=now_mono,
            )
        LOG.info(
            "COMMAND_PENDING %s",
            json.dumps({
                "device_id": device_id,
                "command_id": command_id,
                "issued_at_utc": command["issued_at_utc"],
                "expires_at_utc": command["expires_at_utc"],
                "expected_boot_id": expected_boot_id,
                "action": command["action"],
                "target_power_w": command["target_power_w"],
                "source_sequences": command.get("source_sequences", {}),
            }, separators=(",", ":"), sort_keys=True),
        )
        return True

    def make_nodes(self, snapshot: dict[str, Telemetry]) -> list[Node]:
        nodes = []
        for node_id in range(1, config.NUM_NODES + 1):
            device_id = self.node_to_device[node_id]
            item = snapshot[device_id]
            node = Node(
                ID=node_id,
                SOC=item.soc_pct,
                Energy_Wh=config.BATTERY_CAPACITY_WH * item.soc_pct / 100.0,
                Generation=item.pgen_w,
                Load=item.pload_w,
                Vbus=item.vbus_v,
                Ibat=item.ibat_a,
            )
            nodes.append(node)
        return nodes

    def compute_commands(self, snapshot: dict[str, Telemetry]) -> list[dict]:
        nodes = self.make_nodes(snapshot)
        device_faults = {
            item.device_id: list(item.faults)
            for item in snapshot.values() if item.faults
        }
        fault_free = not device_faults
        allowed, status = dc_bus_protection(nodes, config)
        classify_role(nodes, config)
        calculate_surplus(nodes)
        sellers, buyers = check_eligibility(nodes)
        supply = calculate_total_supply(nodes, sellers, config)
        demand = calculate_total_demand(nodes, buyers, config)
        trades, _unused, _deficit, unmet_demand = matching_engine(
            nodes, sellers, buyers, config
        )
        price = pricing_engine(demand, supply, config)
        nodes_by_id = {node.ID: node for node in nodes}

        energy_by_node: dict[int, float] = {}
        for trade in trades:
            energy = float(trade["TransferEnergy_Wh"])
            energy_by_node[trade["SellerID"]] = energy_by_node.get(trade["SellerID"], 0.0) + energy
            energy_by_node[trade["BuyerID"]] = energy_by_node.get(trade["BuyerID"], 0.0) + energy
        now = datetime.now(timezone.utc)
        snapshot_token = ",".join(
            f"{device}:{snapshot[device].boot_id}:{snapshot[device].sequence}"
            for device in sorted(snapshot)
        )
        commands = []
        gate_reasons = []
        if not fault_free:
            gate_reasons.append("device_fault")
        if not allowed:
            gate_reasons.append("dc_bus_" + status.lower())
        if not gate_reasons:
            for node_id, energy_wh in energy_by_node.items():
                power_w = energy_wh * 3600.0 / self.control_interval_s
                if power_w > self.max_command_power_w > 0:
                    gate_reasons.append("configured_power_limit")
                    LOG.error(
                        "Computed %.3f W exceeds configured limit %.3f W; suppressing all commands",
                        power_w, self.max_command_power_w,
                    )
                    commands = []
                    break
                role = nodes_by_id[node_id].Role
                command = {
                    "schema_version": 1,
                    "device_id": self.node_to_device[node_id],
                    "command_id": str(uuid.uuid5(
                        uuid.NAMESPACE_URL,
                        f"cloud-ems:{self.node_to_device[node_id]}:{snapshot_token}",
                    )),
                    "issued_at_utc": now.isoformat().replace("+00:00", "Z"),
                    "expires_at_utc": (now + timedelta(seconds=self.control_interval_s * 2)).isoformat().replace("+00:00", "Z"),
                    "mode": "NORMAL",
                    "action": "DISCHARGE" if role == "Seller" else "CHARGE",
                    "target_power_w": round(power_w, 6),
                    "trading_price_token_per_Wh": price,
                    "source_sequences": {device: item.sequence for device, item in snapshot.items()},
                }
                with self.command_lock:
                    target_boot_id = self.device_boot_ids.get(command["device_id"])
                if target_boot_id:
                    command["target_boot_id"] = target_boot_id
                commands.append(command)

        audit = {
            "event": "decision",
            "timestamp_utc": now.isoformat().replace("+00:00", "Z"),
            "safe": not gate_reasons,
            "suppression_reasons": gate_reasons,
            "inputs": [
                {
                    "device_id": item.device_id,
                    "node_id": item.node_id,
                    "sequence": item.sequence,
                    "timestamp_utc": item.timestamp.isoformat().replace("+00:00", "Z"),
                    "soc_pct": item.soc_pct,
                    "vbus_v": item.vbus_v,
                    "ibat_a": item.ibat_a,
                    "pgen_w": item.pgen_w,
                    "pload_w": item.pload_w,
                    "faults": list(item.faults),
                }
                for item in sorted(snapshot.values(), key=lambda value: value.node_id)
            ],
            "roles": {str(node.ID): node.Role for node in nodes},
            "surplus_w": {str(node.ID): node.Surplus for node in nodes},
            "eligible_sellers": sellers,
            "eligible_buyers": buyers,
            "support": {
                "dc_bus_status": status,
                "dc_bus_safe": allowed,
                "vbus_min_v": min(node.Vbus for node in nodes),
                "vbus_max_v": max(node.Vbus for node in nodes),
                "device_faults": device_faults,
                "supply_Wh": supply,
                "demand_Wh": demand,
                "unmet_demand_Wh": unmet_demand,
                "matched_trade_count": len(trades),
            },
            "trades": trades,
            "price_token_per_Wh": price,
            "proposed_commands": commands,
            "commands_enabled": self.commands_enabled,
        }
        LOG.info("DECISION_AUDIT %s", json.dumps(audit, separators=(",", ":"), sort_keys=True))
        return commands

    def _suppress_once(self, key: str, message: str, *args) -> None:
        if key != self._last_suppression:
            LOG.warning(message, *args)
            self._last_suppression = key

    def command_blockers(self, snapshot: dict[str, Telemetry],
                         statuses: dict[str, DeviceStatus],
                         broker_connected: bool) -> list[str]:
        """Require current, explicitly real board evidence before MQTT control."""
        reasons = []
        if not broker_connected:
            reasons.append("broker_disconnected")
        now_monotonic = time.monotonic()
        now_utc = datetime.now(timezone.utc)
        for device_id in sorted(snapshot):
            sample = snapshot[device_id]
            if sample.simulated is not False:
                reasons.append(f"{device_id}:simulated_or_unknown_telemetry")
            if not sample.boot_id:
                reasons.append(f"{device_id}:missing_telemetry_boot_id")
            status = statuses.get(device_id)
            if status is None:
                reasons.append(f"{device_id}:missing_status")
                continue
            if status.reason != "ready":
                reasons.append(f"{device_id}:{status.reason}")
                continue
            if now_monotonic - status.received_monotonic > self.status_stale_after_s:
                reasons.append(f"{device_id}:status_receive_expired")
            if status.timestamp is None or not (-self.future_skew_s <=
                    (now_utc - status.timestamp).total_seconds() <= self.status_stale_after_s):
                reasons.append(f"{device_id}:status_timestamp_expired")
            if status.boot_id != sample.boot_id:
                reasons.append(f"{device_id}:boot_id_mismatch")
        return reasons

    def process_snapshot(self) -> None:
        self._expire_pending_commands()
        with self.lock:
            snapshot = dict(self.telemetry)
            statuses = dict(self.device_status)
            broker_connected = self.broker_connected
        missing = set(self.device_to_node) - set(snapshot)
        if missing:
            self._suppress_once("missing:" + ",".join(sorted(missing)), "Waiting for telemetry from mapped devices: %s", sorted(missing))
            return
        now = time.monotonic()
        stale = [
            device for device, item in snapshot.items()
            if now - item.received_monotonic > self.stale_after_s
        ]
        if stale:
            self._suppress_once("stale:" + ",".join(sorted(stale)), "Telemetry expired for devices: %s; no decision emitted", sorted(stale))
            return
        if self.commands_enabled:
            blockers = self.command_blockers(snapshot, statuses, broker_connected)
            if blockers:
                key = "control:" + ",".join(blockers)
                self._suppress_once(key, "Command publication blocked: %s", blockers)
                return
        self._last_suppression = None
        signature = tuple(
            (device, snapshot[device].boot_id, snapshot[device].sequence)
            for device in sorted(snapshot)
        )
        if signature == getattr(self, "last_decision_signature", None):
            return
        commands = self.compute_commands(snapshot)
        if not commands:
            self.last_decision_signature = signature
            return
        for command in commands:
            if not self.commands_enabled:
                LOG.info("DRY RUN command: %s", json.dumps(command, separators=(",", ":")))
                continue
            with self.lock:
                current_statuses = dict(self.device_status)
                connected = self.broker_connected
            blockers = self.command_blockers(snapshot, current_statuses, connected)
            if blockers:
                self._suppress_once("control:" + ",".join(blockers),
                                    "Command publication blocked before send: %s", blockers)
                return
            if not command.get("target_boot_id"):
                LOG.warning(
                    "COMMAND_SUPPRESSED_MISSING_BOOT_ID device=%s command_id=%s",
                    command["device_id"], command["command_id"],
                )
                return
            if not self._register_pending_command(command):
                return
            topic = f"capstone/v1/{command['device_id']}/command"
            info = self.client.publish(
                topic,
                json.dumps(command, separators=(",", ":")),
                qos=1,
                retain=False,
            )
            if info.rc != mqtt.MQTT_ERR_SUCCESS:
                with self.command_lock:
                    pending = self.pending_commands.get((command["device_id"], command["command_id"]))
                    if pending is not None:
                        pending.state = "publish_failed"
                        pending.updated_monotonic = time.monotonic()
                LOG.error("Command publish failed for %s (rc=%s)", command["device_id"], info.rc)
                return
            try:
                info.wait_for_publish(timeout=self.control_interval_s * 2)
            except RuntimeError as exc:
                LOG.error("Command PUBACK wait failed for %s: %s", topic, exc)
                return
            if not info.is_published():
                LOG.error("Command PUBACK timed out for %s", topic)
                return
            LOG.info("MQTT QoS1 PUBACK for command %s on %s (ACL delivery not proven by MQTT 3.1.1)", command["command_id"], topic)
        self.last_decision_signature = signature

    def run(self) -> None:
        connect_host = os.environ.get("MQTT_CONNECT_HOST", self.host).strip()
        LOG.info(
            "Starting MQTT client for %s:%d (TCP route=%s; TLS hostname verification enabled)",
            self.host, self.port, connect_host,
        )
        self.client.connect_async(self.host, self.port, keepalive=30)
        self.client.loop_start()
        try:
            while True:
                self.process_snapshot()
                time.sleep(self.control_interval_s)
        finally:
            self.client.loop_stop()
            self.client.disconnect()


def main() -> None:
    log_format = "%(asctime)s %(levelname)s %(name)s %(message)s"
    handlers: list[logging.Handler] = [logging.StreamHandler()]
    log_file = os.environ.get("EMS_LOG_FILE", "/app/logs/ems.log").strip()
    if log_file:
        os.makedirs(os.path.dirname(log_file) or ".", exist_ok=True)
        handlers.append(RotatingFileHandler(log_file, maxBytes=10_000_000, backupCount=3))
    logging.basicConfig(
        level=os.environ.get("LOG_LEVEL", "INFO").upper(),
        format=log_format,
        handlers=handlers,
    )
    EMSMqttService().run()


if __name__ == "__main__":
    main()
