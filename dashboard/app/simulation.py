"""Bounded summary of the repository's synthetic EMS 24-hour run."""

import csv
from functools import lru_cache
from pathlib import Path


@lru_cache(maxsize=4)
def load_simulation(path_text: str) -> dict:
    path = Path(path_text)
    if not path.is_file():
        return {"source": "simulation", "available": False, "points": []}
    buckets: dict[int, dict] = {}
    with path.open(newline="", encoding="utf-8") as stream:
        for row in csv.DictReader(stream):
            try:
                second = int(float(row["time_s"]))
                key = second // 300  # Five-minute summary; never send 86,400 rows to a browser.
                bucket = buckets.setdefault(key, {"time_h": key / 12,
                    "traded_energy_Wh": 0.0, "trade_count": 0})
                bucket["traded_energy_Wh"] += float(row["traded_energy_Wh"])
                bucket["trade_count"] += int(row["trade_count"])
                for i in range(1, 4):
                    bucket[f"role_node_{i}"] = row[f"role_node_{i}"]
                    bucket[f"soc_node_{i}"] = float(row[f"soc_node_{i}"])
                bucket["price_token_per_Wh"] = float(row["price_token_per_Wh"])
                bucket["vbus_V"] = float(row["vbus_V"])
                bucket["trading_status"] = row["trading_status"]
            except (KeyError, ValueError):
                continue
    return {"source": "simulation", "available": bool(buckets),
            "provenance": "cloud_ems_python/ems_24h_log.csv; synthetic three-node model",
            "interval_seconds": 300,
            "points": [buckets[key] for key in sorted(buckets)]}
