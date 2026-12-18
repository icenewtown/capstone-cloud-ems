"""Runtime configuration. Secrets are supplied at runtime, never in Git."""

from dataclasses import dataclass
import os
from pathlib import Path


def _flag(name: str, default: bool = False) -> bool:
    return os.getenv(name, str(default)).lower() in {"1", "true", "yes"}


@dataclass(frozen=True)
class Settings:
    data_dir: Path
    simulation_csv: Path
    device_ids: tuple[str, ...]
    control_device_id: str
    mqtt_host: str
    mqtt_port: int
    mqtt_ca_file: str
    mqtt_username: str
    mqtt_password: str
    controls_enabled: bool
    max_charge_w: float
    status_stale_s: int
    telemetry_stale_s: int
    retention_days: int
    operators_file: Path
    session_secret: str
    secure_cookie: bool
    mqtt_read_only: bool = True

    @classmethod
    def from_env(cls) -> "Settings":
        root = Path(__file__).resolve().parents[1]
        ids = tuple(s.strip() for s in os.getenv(
            "DASHBOARD_DEVICE_IDS", "esp32-001,esp32-002,esp32-003"
        ).split(",") if s.strip())
        control_id = os.getenv("DASHBOARD_CONTROL_DEVICE_ID", "esp32-002")
        if not ids or len(set(ids)) != len(ids) or control_id not in ids:
            raise ValueError("Invalid dashboard device mapping")
        return cls(
            data_dir=Path(os.getenv("DASHBOARD_DATA_DIR", str(root / "runtime"))),
            simulation_csv=Path(os.getenv("DASHBOARD_SIMULATION_CSV", str(
                root.parent / "cloud_ems_python" / "ems_24h_log.csv"
            ))),
            device_ids=ids,
            control_device_id=control_id,
            mqtt_host=os.getenv("DASHBOARD_MQTT_HOST", ""),
            mqtt_port=int(os.getenv("DASHBOARD_MQTT_PORT", "8883")),
            mqtt_ca_file=os.getenv("DASHBOARD_MQTT_CA_FILE", ""),
            mqtt_username=os.getenv("DASHBOARD_MQTT_USERNAME", ""),
            mqtt_password=os.getenv("DASHBOARD_MQTT_PASSWORD", ""),
            controls_enabled=_flag("DASHBOARD_CONTROLS_ENABLED"),
            max_charge_w=float(os.getenv("DASHBOARD_MAX_CHARGE_W", "0")),
            status_stale_s=int(os.getenv("DASHBOARD_STATUS_STALE_S", "20")),
            telemetry_stale_s=int(os.getenv("DASHBOARD_TELEMETRY_STALE_S", "20")),
            retention_days=int(os.getenv("DASHBOARD_RETENTION_DAYS", "30")),
            operators_file=Path(os.getenv("DASHBOARD_OPERATORS_FILE", str(root / "runtime" / "operators.json"))),
            session_secret=os.getenv("DASHBOARD_SESSION_SECRET", ""),
            secure_cookie=_flag("DASHBOARD_SECURE_COOKIE", True),
            mqtt_read_only=_flag("DASHBOARD_MQTT_READ_ONLY", True),
        )

    @property
    def mqtt_configured(self) -> bool:
        return all((self.mqtt_host, self.mqtt_ca_file,
                    self.mqtt_username, self.mqtt_password))
