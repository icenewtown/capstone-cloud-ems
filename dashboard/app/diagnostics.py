"""Read-only diagnostic projection, separate from validated telemetry and controls."""

import math

from .core import age_seconds, fresh


def diagnostic_node(event: dict | None, max_age: int) -> dict:
    if event is None:
        return {"connection": "awaiting_status", "measurement": None}
    p = event["payload"]
    cached = p.get("_mqtt_retained") is not False
    current = not cached and fresh(event, max_age) and p.get("state") == "online"
    real = p.get("simulated") is False
    online = current and real
    link = online and p.get("stm32_uart_link_fresh") is True
    valid = link and p.get("stm32_measurement_fresh") is True
    values = {}
    if valid:
        for source, target, scale, low, high in (
            ("stm32_hv_mv", "solar_v", 1000, 0, 60),
            ("stm32_lv_mv", "battery_v", 1000, 0, 30),
            ("stm32_inductor_ma", "inductor_a", 1000, -30, 30),
            ("stm32_load_ma", "load_a", 1000, -30, 30),
            ("stm32_battery_temp_cC", "battery_temp_c", 100, -40, 100),
        ):
            number = p.get(source)
            if type(number) in (int, float) and math.isfinite(number) and low <= number / scale <= high:
                values[target] = number / scale
    age = age_seconds(p.get("timestamp_utc"))
    return {
        "connection": "offline" if p.get("state") == "offline" else "online" if online else "simulated" if current else "cached" if cached else "offline",
        "last_message_time_utc": p.get("timestamp_utc"),
        "received_utc": event["received_utc"],
        "age_seconds": round(max(0, age), 1) if math.isfinite(age) else None,
        "uart_fresh": bool(link), "measurement_fresh": bool(valid),
        "measurement": values or None,
        "measurement_kind": "board_diagnostic_uncalibrated_fields",
        "fault_mask": p.get("stm32_fault_mask") if link and type(p.get("stm32_fault_mask")) is int else None,
        "power_armed": p.get("stm32_power_armed") if link and type(p.get("stm32_power_armed")) is bool else None,
        "execution_mode": p.get("execution_mode") if current else None,
        "sequence": p.get("sequence"),
    }


def diagnostic_snapshot(core, broker) -> dict:
    return {
        "source": "live_mqtt_diagnostic_status",
        "broker_connected": broker.client.is_connected(),
        "read_only": core.settings.mqtt_read_only,
        "nodes": [{"device_id": device_id, **diagnostic_node(
            core.store.latest(device_id, "status"), core.settings.status_stale_s)}
            for device_id in core.settings.device_ids],
    }
