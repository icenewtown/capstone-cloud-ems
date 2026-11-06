"""Device-scoped command validation and in-memory mock control. No hardware I/O."""

from dataclasses import dataclass
from datetime import datetime, timezone
import json
import math
import re
import threading
import time
import uuid


MAX_COMMAND_BYTES = 1024
MAX_TTL_MS = 30_000
MAX_JSON_INTEGER = 2**53 - 1
MOCK_MAX_POWER_W = 300.0
CACHE_SECONDS = 60.0
CACHE_CAPACITY = 128
FIRMWARE = "capstone-pc-ack-mock-v1"
IDENTIFIER = re.compile(r"[A-Za-z0-9_.:\-]{1,64}\Z")
UTC_PATTERN = re.compile(r"20[2-9][0-9]-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}(?:\.\d{1,6})?Z\Z", re.ASCII)
ALLOWED_FIELDS = {
    "schema_version", "device_id", "command_id", "issued_at_utc", "expires_at_utc",
    "mode", "action", "target_power_w", "target_boot_id", "source_sequences",
    "trading_price_token_per_Wh",
}


def utc_ms():
    return time.time_ns() // 1_000_000


def utc_timestamp(value=None):
    value = utc_ms() if value is None else value
    return datetime.fromtimestamp(value / 1000, timezone.utc).isoformat(timespec="milliseconds").replace("+00:00", "Z")


class CommandError(ValueError):
    def __init__(self, reason, command_id=None):
        super().__init__(reason)
        self.reason = reason
        self.command_id = command_id


def identifier(value):
    return isinstance(value, str) and IDENTIFIER.fullmatch(value) is not None


def finite_number(value):
    if type(value) not in (int, float):
        return False
    try:
        return math.isfinite(value)
    except OverflowError:
        return False


def parse_utc(value):
    if not isinstance(value, str) or not UTC_PATTERN.fullmatch(value):
        raise ValueError("Expected UTC timestamp ending in Z")
    parsed = datetime.fromisoformat(value[:-1] + "+00:00")
    if not 2024 <= parsed.year <= 2099:
        raise ValueError("Timestamp year out of range")
    delta = parsed - datetime(1970, 1, 1, tzinfo=timezone.utc)
    return delta.days * 86_400_000 + delta.seconds * 1000 + delta.microseconds // 1000


def _pairs(pairs):
    obj = {}
    for key, value in pairs:
        if key in obj or not 1 <= len(key) <= 64 or any(not 32 <= ord(c) <= 126 for c in key):
            raise ValueError("Duplicate or invalid object key")
        obj[key] = value
    return obj


def _no_constant(value):
    raise ValueError("Non-standard JSON constant: " + value)


def _check_depth(value, depth=1):
    if isinstance(value, (dict, list)):
        if depth > 4 or len(value) > 16:
            raise ValueError("JSON structure limit")
        for child in value.values() if isinstance(value, dict) else value:
            _check_depth(child, depth + 1)


def _check_key_spelling(text):
    # Check string tokens, so escaped quotes inside values cannot look like keys.
    pos = 0
    while pos < len(text):
        if text[pos] != '"':
            pos += 1
            continue
        start = pos
        _, pos = json.decoder.scanstring(text, pos + 1, True)
        after = pos
        while after < len(text) and text[after] in " \t\r\n":
            after += 1
        if after < len(text) and text[after] == ":" and "\\" in text[start:pos]:
            raise ValueError("Escaped object keys are not allowed")


def strict_json(raw):
    if not raw or len(raw) > MAX_COMMAND_BYTES:
        raise CommandError("payload_size")
    try:
        text = raw.decode("utf-8")
        obj = json.loads(text, object_pairs_hook=_pairs, parse_constant=_no_constant)
        if not isinstance(obj, dict):
            raise ValueError("Command must be an object")
        _check_depth(obj)
        _check_key_spelling(text)
        return obj
    except (ValueError, UnicodeError, RecursionError) as exc:
        raise CommandError("invalid_json") from exc


@dataclass(frozen=True)
class Command:
    command_id: str
    action: str
    power: float
    issued: int
    expires: int
    has_source: bool
    source: int | None

    @property
    def fingerprint(self):
        return self.action, self.power, self.issued, self.expires, self.has_source, self.source


class CommandHandler:
    """Serialize state changes; retain accepted IDs across MQTT reconnects."""

    def __init__(self, device, boot_barrier_ms=None):
        self.device = device
        self.boot_id = uuid.uuid4().hex
        self.boot_barrier_ms = utc_ms() if boot_barrier_ms is None else boot_barrier_ms
        self._lock = threading.RLock()
        self.connected = False
        self.first_sequence = 0
        self.last_sequence = 0
        self.ack_sequence = 0
        self.mock_apply_count = 0
        self.mock_active = False
        self.mock_action = None
        self.mock_power = 0.0
        self.mock_expires_ms = 0
        self.mock_deadline = 0.0
        self.accepted = {}
        self.last_accepted_issued_ms = 0

    def set_connected(self, value):
        with self._lock:
            self.connected = value
            if not value:
                self.mock_active = False

    def note_telemetry(self, sequence):
        with self._lock:
            if not self.first_sequence:
                self.first_sequence = sequence
            self.last_sequence = sequence

    def tick(self, now_ms=None, monotonic_now=None):
        with self._lock:
            now = utc_ms() if now_ms is None else now_ms
            tick = time.monotonic() if monotonic_now is None else monotonic_now
            if self.mock_active and (not self.connected or now >= self.mock_expires_ms or tick >= self.mock_deadline):
                self.mock_active = False

    def status(self, state="online"):
        with self._lock:
            self.tick()
            return {
                "schema_version": 1, "device_id": self.device, "state": state,
                "timestamp_utc": utc_timestamp(), "boot_id": self.boot_id,
                "firmware": FIRMWARE, "command_handling": "validate_ack_mock",
                "execution_mode": "mock", "simulated": True, "controller_applied": False,
                "mock_max_power_w": MOCK_MAX_POWER_W, "mock_apply_count": self.mock_apply_count,
                "mock_active": self.mock_active, "mock_action": self.mock_action,
                "mock_target_power_w": self.mock_power,
            }

    def _parse(self, raw):
        obj = strict_json(raw)
        cid = obj.get("command_id")
        if not identifier(cid):
            raise CommandError("invalid_command_id")

        def reject(reason):
            raise CommandError(reason, cid)

        if obj.keys() - ALLOWED_FIELDS:
            reject("unknown_field")
        if type(obj.get("schema_version")) is not int or obj["schema_version"] != 1:
            reject("unsupported_schema")
        if obj.get("device_id") != self.device:
            reject("wrong_device")
        if obj.get("mode") != "NORMAL":
            reject("invalid_mode")
        if obj.get("action") not in ("CHARGE", "DISCHARGE"):
            reject("invalid_action")
        power = obj.get("target_power_w")
        if type(power) not in (int, float):
            reject("invalid_power")
        if not finite_number(power) or not 0 <= power <= MOCK_MAX_POWER_W:
            reject("power_out_of_range")
        try:
            issued = parse_utc(obj.get("issued_at_utc"))
            expires = parse_utc(obj.get("expires_at_utc"))
        except ValueError:
            reject("invalid_timestamp")
        boot = obj.get("target_boot_id")
        if boot is not None and boot != self.boot_id:
            reject("wrong_boot")
        sources = obj.get("source_sequences")
        has_source = False
        source = None
        if sources is not None:
            if not isinstance(sources, dict):
                reject("invalid_source_sequences")
            for key, value in sources.items():
                if not identifier(key) or type(value) is not int or not 0 <= value <= MAX_JSON_INTEGER:
                    reject("invalid_source_sequences")
            has_source = self.device in sources
            if has_source:
                source = sources[self.device]
                if not self.first_sequence or not self.first_sequence <= source <= self.last_sequence:
                    reject("source_not_this_boot")
        price = obj.get("trading_price_token_per_Wh")
        if price is not None and (not finite_number(price) or price < 0):
            reject("invalid_price")
        if not 0 < expires - issued <= MAX_TTL_MS:
            reject("invalid_ttl")
        return Command(cid, obj["action"], float(power), issued, expires, has_source, source)

    def _ack(self, cid, result, reason, now, command=None):
        self.ack_sequence += 1
        ack = {
            "schema_version": 1, "device_id": self.device, "command_id": cid,
            "timestamp_utc": utc_timestamp(now), "boot_id": self.boot_id,
            "ack_sequence": self.ack_sequence, "result": result, "reason": reason,
            "execution_mode": "mock", "simulated": True, "controller_applied": False,
            "mock_apply_count": self.mock_apply_count,
        }
        if result == "duplicate":
            ack["original_result"] = "accepted"
        if result == "accepted":
            ack.update(action=command.action, target_power_w=command.power)
        return ack

    def handle(self, raw, retain=False, now_ms=None, monotonic_now=None):
        with self._lock:
            now = utc_ms() if now_ms is None else now_ms
            tick = time.monotonic() if monotonic_now is None else monotonic_now
            self.tick(now, tick)
            try:
                command = self._parse(raw)
            except CommandError as exc:
                return self._ack(exc.command_id, "rejected", exc.reason, now)
            cid = command.command_id

            def rejected(reason):
                return self._ack(cid, "rejected", reason, now)

            if retain:
                return rejected("retained_command")
            if not self.connected:
                return rejected("not_connected")
            if now <= 0 or self.boot_barrier_ms <= 0:
                return rejected("clock_unavailable")
            if command.issued > now + 1000:
                return rejected("issued_in_future")
            for key, (_, accepted_at) in list(self.accepted.items()):
                if tick - accepted_at > CACHE_SECONDS:
                    del self.accepted[key]
            key = (self.device, cid)
            previous = self.accepted.get(key)
            if previous is not None:
                if previous[0] == command.fingerprint:
                    return self._ack(cid, "duplicate", "already_accepted", now)
                return rejected("command_id_conflict")
            if now >= command.expires:
                return rejected("expired")
            if command.issued < self.boot_barrier_ms:
                return rejected("before_boot_sync")
            if command.issued <= self.last_accepted_issued_ms:
                return rejected("out_of_order")
            if len(self.accepted) >= CACHE_CAPACITY:
                return rejected("dedup_cache_full")

            # Cache and simulated application are one locked, in-memory commit.
            self.accepted[key] = (command.fingerprint, tick)
            self.last_accepted_issued_ms = command.issued
            self.mock_apply_count += 1
            self.mock_active = True
            self.mock_action = command.action
            self.mock_power = command.power
            self.mock_expires_ms = command.expires
            self.mock_deadline = tick + (command.expires - now) / 1000
            return self._ack(cid, "accepted", None, now, command)
