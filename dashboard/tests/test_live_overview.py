from datetime import datetime, timezone
import json
from pathlib import Path
from types import SimpleNamespace

from app.config import Settings
from app.core import DashboardCore
from app.live_overview import live_overview_snapshot
from app.store import Store


def _now_iso() -> str:
    return datetime.now(timezone.utc).isoformat(timespec="seconds").replace("+00:00", "Z")


def _make_core(tmp_path: Path):
    settings = Settings(
        data_dir=tmp_path,
        operators_file=tmp_path / "operators.json",
        simulation_csv=tmp_path / "sim.csv",
        session_secret="a" * 40,
        secure_cookie=False,
        mqtt_host="127.0.0.1",
        mqtt_port=8883,
        mqtt_username="ro",
        mqtt_password="pw",
        mqtt_ca_file=tmp_path / "ca.crt",
        mqtt_read_only=True,
        controls_enabled=False,
        max_charge_w=0.0,
        control_device_id="esp32-002",
        device_ids=("esp32-001", "esp32-002", "esp32-003"),
        status_stale_s=20,
        telemetry_stale_s=10,
        retention_days=7,
    )
    store = Store(tmp_path / "dashboard.db")
    core = DashboardCore(settings, store)
    broker = SimpleNamespace(client=SimpleNamespace(is_connected=lambda: True))
    return core, broker


def test_live_overview_waiting_matching_and_bus_protection(tmp_path: Path):
    core, broker = _make_core(tmp_path)

    # 1) Offline state -> waiting_for_peer
    snap0 = live_overview_snapshot(core, broker)
    assert snap0["broker_connected"] is True
    assert len(snap0["active_nodes"]) == 2
    assert len(snap0["reserved_nodes"]) == 1
    assert snap0["trading"]["status"] == "waiting_for_peer"
    assert set(snap0["trading"]["missing_peers"]) == {"esp32-001", "esp32-002"}

    # 2) Node 1 (esp32-001) HIL Buyer online -> still waiting for esp32-002
    t1 = {
        "schema_version": 1, "device_id": "esp32-001", "sequence": 1,
        "timestamp_utc": _now_iso(), "boot_id": "b1",
        "soc_pct": 20.0, "vbus_v": 12.0, "ibat_a": 0.0,
        "pgen_w": 0.0, "pload_w": 10.0, "faults": [], "simulated": True,
    }
    assert core.ingest("capstone/v1/esp32-001/telemetry", json.dumps(t1).encode(), retained=False)
    snap1 = live_overview_snapshot(core, broker)
    assert snap1["trading"]["status"] == "waiting_for_peer"
    assert snap1["trading"]["missing_peers"] == ["esp32-002"]
    n1 = next(n for n in snap1["active_nodes"] if n["device_id"] == "esp32-001")
    assert n1["connection"] == "online_hil"
    assert n1["telemetry"]["role"] == "Buyer"
    assert len(n1["series"]) == 1

    # 3) Node 2 (esp32-002) Real HW Seller online (status + telemetry carry-forward) -> live 2-node trade + MPPT!
    s2 = {
        "schema_version": 1, "device_id": "esp32-002", "sequence": 10,
        "timestamp_utc": _now_iso(), "boot_id": "b2", "state": "online",
        "simulated": False, "execution_mode": "real",
        "stm32_uart_link_fresh": True, "stm32_measurement_fresh": True,
        "stm32_power_armed": True, "stm32_fault_mask": 0,
        "stm32_hv_mv": 19740, "stm32_lv_mv": 11586, "stm32_battery_temp_cC": 2350,
    }
    assert core.ingest("capstone/v1/esp32-002/status", json.dumps(s2).encode(), retained=False)
    t2 = {
        "schema_version": 1, "device_id": "esp32-002", "sequence": 1,
        "timestamp_utc": _now_iso(), "boot_id": "b2",
        "soc_pct": 85.0, "vbus_v": 11.586, "ibat_a": 0.555,
        "pgen_w": 6.43, "pload_w": 0.0, "faults": [], "simulated": False,
    }
    assert core.ingest("capstone/v1/esp32-002/telemetry", json.dumps(t2).encode(), retained=False)
    snap2 = live_overview_snapshot(core, broker)
    assert snap2["trading"]["status"] == "matching_live"
    assert snap2["trading"]["bus_status"] == "Normal"
    assert len(snap2["trading"]["trades"]) == 1
    trade = snap2["trading"]["trades"][0]
    assert trade["seller_id"] == "esp32-002"
    assert trade["buyer_id"] == "esp32-001"
    assert abs(trade["power_w"] - 6.43) < 1e-3
    mppt = snap2["mppt"]
    assert mppt["live_active"] is True
    assert mppt["power_armed"] is True
    assert abs(mppt["current"]["vsolar_v"] - 19.74) < 1e-3
    assert abs(mppt["current"]["duty_est_pct"] - 58.7) < 0.2
    assert len(mppt["live_pv_points"]) == 1
    assert len(mppt["bench_reference"]["mppt_knee"]) == 3

    # 4) Low bus voltage (< 9.0 V) triggers DC bus protection Suspended
    t2_low = dict(t2, sequence=2, vbus_v=8.4)
    assert core.ingest("capstone/v1/esp32-002/telemetry", json.dumps(t2_low).encode(), retained=False)
    snap3 = live_overview_snapshot(core, broker)
    assert snap3["trading"]["status"] == "bus_suspended"
    assert snap3["trading"]["bus_status"] == "Suspended"
    assert snap3["trading"]["trades"] == []
