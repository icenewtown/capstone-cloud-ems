"""Export reviewed Stage 1 evidence for the dashboard, without broker credentials."""

import argparse
import hashlib
import json
from pathlib import Path


def export(evidence: Path, destination: Path) -> dict:
    def read(name):
        return json.loads((evidence / name).read_text(encoding="utf-8-sig"))

    comparison = read("solar_manual_fivepoint_comparison.json")
    audit = read("solar_manual_runtime_audit.json")
    functional = read("solar_summary.json")
    link = read("mqtt_observer.summary.json")
    rows = comparison["rows"]
    if [r["setpoint_v"] for r in rows] != [14, 15.5, 17, 18.5, 20]:
        raise ValueError("Expected the five reviewed voltage points")
    if not comparison["five_points_complete"] or not audit["all_windows_off_no_error"]:
        raise ValueError("Incomplete test evidence")
    for row in rows:
        error = (row["mqtt_mean_v"] - row["meter_v"]) * 1000
        if abs(error - row["error_mv"]) > 1e-6 or row["unique_frames"] < 3:
            raise ValueError("Inconsistent comparison evidence")
        if not row["pass"] or abs(error) > 150 or abs(row["error_percent"]) > 1.5:
            raise ValueError("Comparison acceptance gate failed")

    window_names = [f"solar_manual{x}.json" for x in ("14", "155", "17", "185", "20")]
    windows = [read(name) for name in window_names]
    if any(w["FinalOutputs"] != "0,0,0" or not w["ErrorQueue"].startswith("+0,") for w in windows):
        raise ValueError("Shutdown evidence missing")
    if not all(functional[k] for k in ("all_fresh_faults_zero", "all_fresh_power_locked", "all_real_diagnostic")):
        raise ValueError("Functional sweep is not locked real-device evidence")
    evidence_names = ["solar_manual_fivepoint_comparison.json", "solar_manual_runtime_audit.json",
                      "solar_summary.json", "mqtt_observer.summary.json", "manual_four_references.json",
                      "mqtt_manual14.jsonl", "mqtt_manual_four.jsonl", *window_names]
    result = {
        "available": True,
        "schema_version": 1,
        "report_date": "2026-11-27",
        "timezone": "Asia/Kuala_Lumpur",
        "device_id": "esp32-002",
        "source_kind": "archived_physical_measurements",
        "started_utc": min(w["StartedUtc"] for w in windows),
        "ended_utc": max(s["TimeUtc"] for w in windows for s in w["Samples"]),
        "stage1_complete": False,
        "power_stage_locked": True,
        "outputs_off_on_completion": True,
        "fault_mask_during_measurements": 0,
        "setup": {"control_supply_v": 12, "control_current_limit_ma": 100,
                  "solar_current_limit_ma": 50, "blocking_diode": "1N5819",
                  "meter_positive": "J1-1 SOLAR+", "meter_negative": "J3-2 GND",
                  "meter_model_registered": False},
        "comparison": comparison,
        "functional_sweep": functional,
        "link_verification": {"duration_seconds": 90,
                              "nonretained_fresh_measurements": link["nonretained_fresh_measurements"],
                              "path": "STM32 USART2 → ESP32 GPIO16 → TLS MQTT"},
        "pending_checks": ["solarLowRange", "batteryReference", "auxiliaryRails",
                           "currentGainDirection", "temperatureResponse", "lockedPwmScope"],
        "limitations": ["meterCalibrationUnknown", "singleMeterReading", "diodeDropUnseparated", "noChargingEvidence"],
        "evidence": [{"path": f"logbook/stage1_20261127/esp32_mqtt_restore/{name}",
                      "sha256": hashlib.sha256((evidence / name).read_bytes()).hexdigest()}
                     for name in evidence_names],
    }
    destination.parent.mkdir(parents=True, exist_ok=True)
    destination.write_text(json.dumps(result, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("evidence", type=Path)
    parser.add_argument("--output", type=Path, default=Path(__file__).resolve().parents[1] / "app/data/experiments.json")
    args = parser.parse_args()
    result = export(args.evidence, args.output)
    print(f"Exported {len(result['comparison']['rows'])} points to {args.output}")
