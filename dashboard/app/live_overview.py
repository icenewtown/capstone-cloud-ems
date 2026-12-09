"""Read-only 2-node live telemetry, hardware diagnostic, and EMS trading projection."""

from __future__ import annotations

from datetime import datetime, timezone
import math

from .core import age_seconds, fresh

# Exact EMS model thresholds matching cloud-ems-ecs 2-node config_2node.py
VBUS_THRESHOLD_V = 9.0
SELLER_SOC_THRESHOLD = 70.0
BUYER_SOC_THRESHOLD = 30.0
BASE_PRICE_TOKEN_PER_WH = 0.1
K_PRICE = 0.01
MIN_PRICE_TOKEN_PER_WH = 0.01
MAX_PRICE_TOKEN_PER_WH = 1.0
DT_S = 1.0

ACTIVE_NODE_ORDER = ("esp32-002", "esp32-001")
NODE_META = {
    "esp32-002": {
        "node_id": 2,
        "label_zh": "节点 2 · Board B 功率主板",
        "label_en": "Node 2 · Board B Power Stage",
        "role_hint": "primary_hardware",
    },
    "esp32-001": {
        "node_id": 1,
        "label_zh": "节点 1 · 远程 HIL 网关节点",
        "label_en": "Node 1 · Remote HIL Gateway",
        "role_hint": "remote_hil",
    },
    "esp32-003": {
        "node_id": 3,
        "label_zh": "节点 3 · 预留扩展节点",
        "label_en": "Node 3 · Reserved Expansion",
        "role_hint": "reserved",
    },
}


def _finite(val: object, low: float, high: float) -> float | None:
    if type(val) in (int, float) and math.isfinite(val) and low <= float(val) <= high:
        return round(float(val), 4)
    return None


def _classify_role(soc: float | None) -> str:
    if soc is None:
        return "Unknown"
    if soc > SELLER_SOC_THRESHOLD:
        return "Seller"
    if soc < BUYER_SOC_THRESHOLD:
        return "Buyer"
    return "Neutral"


def _extract_hardware(status_ev: dict | None, status_stale_s: int) -> tuple[dict | None, dict]:
    if not status_ev:
        return None, {
            "status_online": False,
            "simulated": None,
            "execution_mode": None,
            "uart_fresh": False,
            "measurement_fresh": False,
            "fault_mask": None,
            "power_armed": None,
            "status_time_utc": None,
            "status_age_s": None,
            "sequence": None,
        }
    p = status_ev["payload"]
    cached = p.get("_mqtt_retained") is not False
    current = (not cached) and fresh(status_ev, status_stale_s) and p.get("state") == "online"
    simulated = p.get("simulated") is not False
    uart_fresh = current and (not simulated) and p.get("stm32_uart_link_fresh") is True
    meas_fresh = uart_fresh and p.get("stm32_measurement_fresh") is True
    hw = None
    if meas_fresh:
        extracted = {}
        for src, dst, scale, low, high in (
            ("stm32_hv_mv", "solar_v", 1000.0, 0.0, 60.0),
            ("stm32_lv_mv", "battery_v", 1000.0, 0.0, 30.0),
            ("stm32_inductor_ma", "inductor_a", 1000.0, -30.0, 30.0),
            ("stm32_load_ma", "load_a", 1000.0, -30.0, 30.0),
            ("stm32_battery_temp_cC", "battery_temp_c", 100.0, -40.0, 120.0),
        ):
            raw = p.get(src)
            if type(raw) in (int, float) and math.isfinite(raw):
                scaled = float(raw) / scale
                if low <= scaled <= high:
                    extracted[dst] = round(scaled, 4)
        if extracted:
            hw = extracted
    age = age_seconds(p.get("timestamp_utc"))
    meta = {
        "status_online": bool(current),
        "simulated": bool(simulated) if current else None,
        "execution_mode": p.get("execution_mode") if current else None,
        "uart_fresh": bool(uart_fresh),
        "measurement_fresh": bool(meas_fresh),
        "fault_mask": p.get("stm32_fault_mask") if uart_fresh and type(p.get("stm32_fault_mask")) is int else None,
        "power_armed": p.get("stm32_power_armed") if uart_fresh and type(p.get("stm32_power_armed")) is bool else None,
        "status_time_utc": p.get("timestamp_utc"),
        "status_age_s": round(max(0.0, age), 1) if math.isfinite(age) else None,
        "sequence": p.get("sequence"),
    }
    return hw, meta


def _extract_telemetry(tel_ev: dict | None, telemetry_stale_s: int) -> tuple[dict | None, float | None, str | None]:
    if not tel_ev:
        return None, None, None
    p = tel_ev["payload"]
    age = age_seconds(p.get("timestamp_utc"))
    age_out = round(max(0.0, age), 1) if math.isfinite(age) else None
    ts = p.get("timestamp_utc")
    # Allow slightly wider window (max(15, telemetry_stale_s)) for public UI continuity
    max_age = max(15, telemetry_stale_s)
    if p.get("_mqtt_retained") is not False or not fresh(tel_ev, max_age):
        return None, age_out, ts
    soc = _finite(p.get("soc_pct"), 0.0, 100.0)
    vbus = _finite(p.get("vbus_v"), 0.0, 100.0)
    ibat = _finite(p.get("ibat_a"), -50.0, 50.0)
    pgen = _finite(p.get("pgen_w"), 0.0, 1000.0)
    pload = _finite(p.get("pload_w"), 0.0, 1000.0)
    if soc is None or vbus is None or pgen is None or pload is None:
        return None, age_out, ts
    surplus = round(pgen - pload, 3)
    return {
        "soc_pct": soc,
        "vbus_v": vbus,
        "ibat_a": ibat if ibat is not None else 0.0,
        "pgen_w": pgen,
        "pload_w": pload,
        "net_surplus_w": surplus,
        "role": _classify_role(soc),
        "simulated": bool(p.get("simulated", True)),
        "test_tag": p.get("test") if isinstance(p.get("test"), str) else None,
        "sequence": p.get("sequence"),
        "timestamp_utc": ts,
        "vsolar_v": _finite(p.get("vsolar_v"), 0.0, 60.0),
    }, age_out, ts


def _extract_ack(ack_ev: dict | None) -> dict | None:
    if not ack_ev:
        return None
    p = ack_ev["payload"]
    age = age_seconds(p.get("timestamp_utc"))
    return {
        "command_id": p.get("command_id"),
        "result": p.get("result"),
        "reason": p.get("reason"),
        "action": p.get("action"),
        "target_power_w": _finite(p.get("target_power_w"), 0.0, 1000.0),
        "execution_mode": p.get("execution_mode"),
        "simulated": p.get("simulated"),
        "controller_applied": p.get("controller_applied"),
        "timestamp_utc": p.get("timestamp_utc"),
        "age_seconds": round(max(0.0, age), 1) if math.isfinite(age) else None,
    }


def _build_node(core, device_id: str) -> dict:
    status_ev = core.store.latest(device_id, "status")
    tel_ev = core.store.latest(device_id, "telemetry")
    ack_ev = core.store.latest(device_id, "ack")

    hw, st = _extract_hardware(status_ev, core.settings.status_stale_s)
    tel, tel_age, tel_ts = _extract_telemetry(tel_ev, core.settings.telemetry_stale_s)
    ack = _extract_ack(ack_ev)

    # Determine unified connection & provenance
    if tel is not None:
        is_sim = tel["simulated"]
        connection = "online_hil" if is_sim else "online_hw"
        provenance = "hil_simulated" if is_sim else "real_hw"
    elif st["status_online"]:
        is_sim = bool(st["simulated"])
        connection = "online_hil" if is_sim else "online_hw"
        provenance = "hil_simulated" if is_sim else "real_hw"
    else:
        connection = "offline"
        provenance = "real_hw" if device_id == "esp32-002" else "hil_simulated"

    ages = [a for a in (tel_age, st["status_age_s"]) if a is not None]
    best_age = min(ages) if ages else None
    last_ts = tel_ts if (tel_ts and (tel_age is not None) and (st["status_age_s"] is None or tel_age <= st["status_age_s"])) else st["status_time_utc"]

    meta = NODE_META.get(device_id, {
        "node_id": 0,
        "label_zh": device_id,
        "label_en": device_id,
        "role_hint": "other",
    })
    return {
        "device_id": device_id,
        "node_id": meta["node_id"],
        "label_zh": meta["label_zh"],
        "label_en": meta["label_en"],
        "role_hint": meta["role_hint"],
        "connection": connection,
        "provenance": provenance,
        "age_seconds": best_age,
        "last_message_time_utc": last_ts,
        "telemetry": tel,
        "hardware": hw,
        "uart_fresh": st["uart_fresh"],
        "measurement_fresh": st["measurement_fresh"],
        "fault_mask": st["fault_mask"],
        "power_armed": st["power_armed"],
        "execution_mode": st["execution_mode"],
        "last_ack": ack,
        "series": core.live_series_for(device_id),
    }


def _compute_two_node_trading(active_nodes: list[dict]) -> dict:
    by_id = {n["device_id"]: n for n in active_nodes}
    missing = [did for did in ACTIVE_NODE_ORDER if not (by_id.get(did) and by_id[did]["telemetry"])]
    if missing:
        return {
            "mode": "2-node",
            "status": "waiting_for_peer",
            "missing_peers": missing,
            "bus_status": "Pending",
            "vbus_threshold_v": VBUS_THRESHOLD_V,
            "vbus_min_v": None,
            "supply_w": 0.0,
            "demand_w": 0.0,
            "price_token_per_wh": BASE_PRICE_TOKEN_PER_WH,
            "trades": [],
        }

    tels = [by_id[did]["telemetry"] for did in ACTIVE_NODE_ORDER]
    vbus_min = min(t["vbus_v"] for t in tels)
    if vbus_min < VBUS_THRESHOLD_V:
        return {
            "mode": "2-node",
            "status": "bus_suspended",
            "missing_peers": [],
            "bus_status": "Suspended",
            "vbus_threshold_v": VBUS_THRESHOLD_V,
            "vbus_min_v": round(vbus_min, 3),
            "supply_w": 0.0,
            "demand_w": 0.0,
            "price_token_per_wh": BASE_PRICE_TOKEN_PER_WH,
            "trades": [],
        }

    sellers = sorted(
        [n for n in active_nodes if n["telemetry"]["role"] == "Seller" and n["telemetry"]["net_surplus_w"] > 0],
        key=lambda n: n["telemetry"]["soc_pct"],
        reverse=True,
    )
    buyers = sorted(
        [n for n in active_nodes if n["telemetry"]["role"] == "Buyer" and n["telemetry"]["net_surplus_w"] < 0],
        key=lambda n: n["telemetry"]["soc_pct"],
    )

    supply_w = sum(max(n["telemetry"]["net_surplus_w"], 0.0) for n in sellers)
    demand_w = sum(abs(min(n["telemetry"]["net_surplus_w"], 0.0)) for n in buyers)
    supply_wh = supply_w * DT_S / 3600.0
    demand_wh = demand_w * DT_S / 3600.0
    raw_price = BASE_PRICE_TOKEN_PER_WH + K_PRICE * (demand_wh - supply_wh)
    price = round(max(MIN_PRICE_TOKEN_PER_WH, min(MAX_PRICE_TOKEN_PER_WH, raw_price)), 5)

    remaining = {b["device_id"]: abs(min(b["telemetry"]["net_surplus_w"], 0.0)) for b in buyers}
    trades = []
    for s in sellers:
        avail_w = max(s["telemetry"]["net_surplus_w"], 0.0)
        for b in buyers:
            if avail_w <= 0:
                break
            bid = b["device_id"]
            if remaining[bid] <= 0:
                continue
            xfer_w = min(avail_w, remaining[bid])
            if xfer_w <= 0:
                continue
            trades.append({
                "seller_id": s["device_id"],
                "buyer_id": bid,
                "power_w": round(xfer_w, 3),
                "energy_wh_per_s": round(xfer_w * DT_S / 3600.0, 6),
                "price_token_per_wh": price,
            })
            avail_w -= xfer_w
            remaining[bid] -= xfer_w

    return {
        "mode": "2-node",
        "status": "matching_live" if trades else "normal_no_trade",
        "missing_peers": [],
        "bus_status": "Normal",
        "vbus_threshold_v": VBUS_THRESHOLD_V,
        "vbus_min_v": round(vbus_min, 3),
        "supply_w": round(supply_w, 3),
        "demand_w": round(demand_w, 3),
        "price_token_per_wh": price,
        "trades": trades,
    }


# Verified Dec 9, 2026 Board B bench reference (FW-DEMO-BUCK-MPPT on 20.87 ohm load)
MPPT_BENCH_REF_20261209 = {
    "date": "2026-12-09",
    "source": "verified_bench_20261209",
    "dummy_load_ohm": 20.87,
    "const_power_6w": [
        {"label": "18 V Step", "vsolar_v": 17.99, "pin_w": 6.84, "vbat_v": 11.14, "pgen_w": 5.94, "duty_est_pct": 61.9},
        {"label": "20 V Nom", "vsolar_v": 19.99, "pin_w": 6.87, "vbat_v": 11.15, "pgen_w": 5.95, "duty_est_pct": 55.8},
        {"label": "21 V Step", "vsolar_v": 20.99, "pin_w": 7.03, "vbat_v": 11.29, "pgen_w": 6.10, "duty_est_pct": 53.8},
    ],
    "mppt_knee": [
        {"label": "0.30 A (6.0 W MPP)", "ilim_a": 0.30, "vsolar_v": 18.55, "vsource_v": 19.95, "pin_w": 5.92, "vbat_v": 10.33, "pgen_w": 5.11, "duty_est_pct": 62.0, "track_eff_pct": 98.7},
        {"label": "0.33 A (6.6 W MPP)", "ilim_a": 0.33, "vsolar_v": 18.75, "vsource_v": 19.83, "pin_w": 6.54, "vbat_v": 10.86, "pgen_w": 5.65, "duty_est_pct": 57.9, "track_eff_pct": 99.1},
        {"label": "0.38 A (7.6 W MPP)", "ilim_a": 0.38, "vsolar_v": 18.64, "vsource_v": 19.76, "pin_w": 7.50, "vbat_v": 11.71, "pgen_w": 6.57, "duty_est_pct": 62.8, "track_eff_pct": 98.7},
    ],
}


def _build_mppt_panel(node_b: dict | None) -> dict:
    if not node_b:
        return {
            "device_id": "esp32-002",
            "live_active": False,
            "power_armed": False,
            "v_collapse_guard_v": 15.5,
            "v_soft_ceiling_v": 12.15,
            "v_hard_ov_v": 12.80,
            "duty_window_pct": [48.0, 68.0],
            "current": None,
            "live_series": [],
            "live_pv_points": [],
            "bench_reference": MPPT_BENCH_REF_20261209,
        }

    hw = node_b.get("hardware") or {}
    tel = node_b.get("telemetry") or {}
    series = node_b.get("series") or []
    armed = bool(node_b.get("power_armed")) or bool(tel and (tel.get("pgen_w") or 0) > 0.2)
    fault = node_b.get("fault_mask")

    vsolar = hw.get("solar_v")
    if vsolar is None and tel:
        vsolar = tel.get("vsolar_v")
    if vsolar is None and series:
        for pt in reversed(series):
            if pt.get("vsolar_v") is not None:
                vsolar = pt["vsolar_v"]
                break

    vbat = tel.get("vbus_v") if tel else hw.get("battery_v")
    pgen = tel.get("pgen_w") if tel else None
    duty_est = None
    if vbat is not None and vsolar is not None and vsolar > 1.0:
        duty_est = round(min(max((vbat / vsolar) * 100.0, 0.0), 100.0), 1) if armed else 0.0
    elif not armed:
        duty_est = 0.0

    if fault not in (None, 0):
        mode_hint = "FAULT_LATCH"
    elif armed:
        mode_hint = "BUCK_ACTIVE"
    elif node_b.get("uart_fresh"):
        mode_hint = "STANDBY"
    else:
        mode_hint = "OFFLINE"

    live_series = [
        {
            "t": pt.get("t"),
            "vsolar_v": pt.get("vsolar_v"),
            "vbat_v": pt.get("vbus_v"),
            "pgen_w": pt.get("pgen_w"),
            "duty_est_pct": pt.get("duty_est_pct"),
            "armed": bool(pt.get("armed")),
        }
        for pt in series
    ]

    live_pv_points = [
        {
            "t": pt["t"],
            "vsolar_v": pt["vsolar_v"],
            "pgen_w": pt["pgen_w"],
            "vbat_v": pt["vbat_v"],
            "duty_est_pct": pt["duty_est_pct"],
        }
        for pt in live_series
        if pt["vsolar_v"] is not None
        and pt["vsolar_v"] >= 5.0
        and pt["pgen_w"] is not None
        and pt["pgen_w"] > 0.1
    ]

    return {
        "device_id": "esp32-002",
        "live_active": bool(node_b.get("uart_fresh") or tel),
        "power_armed": armed,
        "v_collapse_guard_v": 15.5,
        "v_soft_ceiling_v": 12.15,
        "v_hard_ov_v": 12.80,
        "duty_window_pct": [48.0, 68.0],
        "current": {
            "vsolar_v": round(vsolar, 3) if vsolar is not None else None,
            "vbat_v": round(vbat, 3) if vbat is not None else None,
            "pgen_w": round(pgen, 2) if pgen is not None else None,
            "duty_est_pct": duty_est,
            "temp_c": hw.get("battery_temp_c"),
            "fault_mask": fault,
            "mode_hint": mode_hint,
        },
        "live_series": live_series,
        "live_pv_points": live_pv_points,
        "bench_reference": MPPT_BENCH_REF_20261209,
    }


def live_overview_snapshot(core, broker) -> dict:
    active_ids = [d for d in ACTIVE_NODE_ORDER if d in core.settings.device_ids]
    reserved_ids = [d for d in core.settings.device_ids if d not in active_ids]
    active_nodes = [_build_node(core, d) for d in active_ids]
    reserved_nodes = [_build_node(core, d) for d in reserved_ids]
    node_b = next((n for n in active_nodes if n["device_id"] == "esp32-002"), None)
    return {
        "source": "live_mqtt_2node_overview",
        "server_time_utc": datetime.now(timezone.utc).isoformat(timespec="seconds").replace("+00:00", "Z"),
        "broker_connected": broker.client.is_connected(),
        "read_only": core.settings.mqtt_read_only,
        "active_nodes": active_nodes,
        "reserved_nodes": reserved_nodes,
        "trading": _compute_two_node_trading(active_nodes),
        "mppt": _build_mppt_panel(node_b),
    }
