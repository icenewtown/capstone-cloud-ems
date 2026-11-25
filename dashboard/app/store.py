"""Small durable event and command store; one SQLite connection per operation."""

from contextlib import contextmanager
from datetime import datetime, timedelta, timezone
import json
import math
from pathlib import Path
import sqlite3


def utc_now() -> str:
    return datetime.now(timezone.utc).isoformat(timespec="milliseconds").replace("+00:00", "Z")


class Store:
    def __init__(self, path: Path):
        self.path = path
        path.parent.mkdir(parents=True, exist_ok=True)
        with self.connection() as db:
            db.executescript("""
                CREATE TABLE IF NOT EXISTS events (
                    id INTEGER PRIMARY KEY,
                    event_key TEXT NOT NULL UNIQUE,
                    device_id TEXT NOT NULL,
                    kind TEXT NOT NULL,
                    received_utc TEXT NOT NULL,
                    payload TEXT NOT NULL
                );
                CREATE INDEX IF NOT EXISTS events_lookup
                    ON events(device_id, kind, id DESC);
                CREATE TABLE IF NOT EXISTS commands (
                    command_id TEXT PRIMARY KEY,
                    idempotency_key TEXT NOT NULL UNIQUE,
                    device_id TEXT NOT NULL,
                    issued_by TEXT NOT NULL,
                    mode TEXT NOT NULL,
                    target_power_w REAL NOT NULL,
                    status TEXT NOT NULL,
                    reason TEXT,
                    created_utc TEXT NOT NULL,
                    updated_utc TEXT NOT NULL,
                    ack_json TEXT
                );
                CREATE INDEX IF NOT EXISTS commands_recent
                    ON commands(created_utc DESC);
            """)

    @contextmanager
    def connection(self):
        db = sqlite3.connect(self.path, timeout=5)
        db.row_factory = sqlite3.Row
        db.execute("PRAGMA journal_mode=WAL")
        db.execute("PRAGMA busy_timeout=5000")
        try:
            yield db
            db.commit()
        finally:
            db.close()

    def put_event(self, key: str, device_id: str, kind: str, payload: dict) -> bool:
        with self.connection() as db:
            cur = db.execute(
                "INSERT OR IGNORE INTO events(event_key,device_id,kind,received_utc,payload) "
                "VALUES(?,?,?,?,?)",
                (key, device_id, kind, utc_now(), json.dumps(payload, separators=(",", ":"))),
            )
            return cur.rowcount == 1

    def latest(self, device_id: str, kind: str) -> dict | None:
        with self.connection() as db:
            row = db.execute(
                "SELECT received_utc,payload FROM events WHERE device_id=? AND kind=? "
                "ORDER BY id DESC LIMIT 1", (device_id, kind)
            ).fetchone()
        return {"received_utc": row["received_utc"], "payload": json.loads(row["payload"])} if row else None

    def history(self, device_id: str, since: str, limit: int = 1200) -> list[dict]:
        with self.connection() as db:
            count = db.execute(
                "SELECT COUNT(*) FROM events WHERE device_id=? AND kind='telemetry' "
                "AND received_utc>=?", (device_id, since)
            ).fetchone()[0]
            stride = max(1, math.ceil(count / limit))
            rows = db.execute(
                "WITH ranked AS (SELECT received_utc,payload,ROW_NUMBER() OVER (ORDER BY id) rn "
                "FROM events WHERE device_id=? AND kind='telemetry' AND received_utc>=?) "
                "SELECT received_utc,payload FROM ranked WHERE rn % ? = 0 ORDER BY rn",
                (device_id, since, stride)
            ).fetchall()
        return [{"received_utc": row["received_utc"], "payload": json.loads(row["payload"])}
                for row in rows]

    def create_command(self, command: dict, user: str, key: str) -> bool:
        now = utc_now()
        with self.connection() as db:
            cur = db.execute(
                "INSERT OR IGNORE INTO commands VALUES(?,?,?,?,?,?,?,?,?,?,?)",
                (command["command_id"], key, command["device_id"], user,
                 command["mode"], command["target_power_w"], "queued", None,
                 now, now, None),
            )
            return cur.rowcount == 1

    def command_by_key(self, key: str) -> dict | None:
        with self.connection() as db:
            row = db.execute("SELECT * FROM commands WHERE idempotency_key=?", (key,)).fetchone()
        return dict(row) if row else None

    def command_by_id(self, command_id: str) -> dict | None:
        with self.connection() as db:
            row = db.execute("SELECT * FROM commands WHERE command_id=?", (command_id,)).fetchone()
        return dict(row) if row else None

    def update_command(self, command_id: str, status: str, reason: str | None = None,
                       ack: dict | None = None) -> bool:
        if status not in {"published", "publish_failed", "publish_unknown", "rejected",
                          "accepted", "applied", "verified_output"}:
            raise ValueError("Invalid command status")
        with self.connection() as db:
            row = db.execute("SELECT status FROM commands WHERE command_id=?", (command_id,)).fetchone()
            if row is None:
                return False
            old = row["status"]
            if old in {"publish_failed", "rejected", "verified_output"}:
                return False
            if status == "published" and old != "queued":
                return False
            if status == "publish_failed" and old != "queued":
                return False
            if status == "publish_unknown" and old != "queued":
                return False
            if status == "rejected" and old not in {"queued", "published", "publish_unknown",
                                                     "accepted", "timed_out"}:
                return False
            if status == "accepted" and old not in {"queued", "published", "publish_unknown",
                                                     "timed_out"}:
                return False
            if status == "applied" and old not in {"queued", "published", "publish_unknown",
                                                    "accepted", "timed_out"}:
                return False
            if status == "verified_output" and old not in {"applied", "output_unverified"}:
                return False
            cur = db.execute(
                "UPDATE commands SET status=?,reason=?,updated_utc=?,ack_json=COALESCE(?,ack_json) "
                "WHERE command_id=?", (status, reason, utc_now(),
                                       json.dumps(ack) if ack is not None else None, command_id)
            )
            return cur.rowcount == 1

    def expire_commands(self) -> None:
        now = datetime.now(timezone.utc)
        sent_cutoff = (now - timedelta(seconds=10)).isoformat(timespec="milliseconds").replace("+00:00", "Z")
        output_cutoff = (now - timedelta(seconds=20)).isoformat(timespec="milliseconds").replace("+00:00", "Z")
        with self.connection() as db:
            db.execute(
                "UPDATE commands SET status='timed_out',reason='no_stm32_ack',updated_utc=? "
                "WHERE created_utc<? AND status IN ('queued','published','publish_unknown','accepted')",
                (utc_now(), sent_cutoff))
            db.execute(
                "UPDATE commands SET status='output_unverified',reason='no_verified_output',updated_utc=? "
                "WHERE updated_utc<? AND status='applied'", (utc_now(), output_cutoff))

    def recent_commands(self, limit: int = 30) -> list[dict]:
        with self.connection() as db:
            rows = db.execute("SELECT * FROM commands ORDER BY created_utc DESC LIMIT ?", (limit,)).fetchall()
        result = []
        for row in rows:
            item = dict(row)
            item["ack"] = json.loads(item.pop("ack_json")) if item["ack_json"] else None
            result.append(item)
        return result

    def unresolved_command_exists(self) -> bool:
        """An unknown command is cleared only by a later verified STOP."""
        with self.connection() as db:
            cleared = db.execute(
                "SELECT MAX(created_utc) FROM commands WHERE mode='STOP' AND status='verified_output'"
            ).fetchone()[0]
            row = db.execute(
                "SELECT 1 FROM commands WHERE status IN "
                "('queued','published','publish_unknown','accepted','applied',"
                "'timed_out','output_unverified') AND (? IS NULL OR created_utc>?) LIMIT 1",
                (cleared, cleared)
            ).fetchone()
        return row is not None

    def prune(self, retention_days: int) -> None:
        cutoff = (datetime.now(timezone.utc) - timedelta(days=retention_days)).isoformat().replace("+00:00", "Z")
        with self.connection() as db:
            db.execute("DELETE FROM events WHERE received_utc<?", (cutoff,))
