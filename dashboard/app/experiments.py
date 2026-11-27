"""Reviewed experiment archives; these records never enter live telemetry or control."""

import json
from pathlib import Path


def load_experiments() -> dict:
    path = Path(__file__).resolve().parent / "data" / "experiments.json"
    if not path.is_file():
        return {"available": False}
    return {"available": True, **json.loads(path.read_text(encoding="utf-8"))}
