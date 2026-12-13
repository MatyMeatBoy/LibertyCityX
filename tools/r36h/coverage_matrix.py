#!/usr/bin/env python3
"""Track which GTA III situations have evidence on a single test platform."""

import argparse
import json
from pathlib import Path

from summarize_coverage import WEATHER


LEVELS = {"1": "Portland", "2": "Staunton Island", "3": "Shoreside Vale"}
WEAPONS = {
    "0": "unarmed", "1": "baseball bat", "2": "Colt 45", "3": "Uzi", "4": "shotgun",
    "5": "AK-47", "6": "M16", "7": "sniper rifle", "8": "rocket launcher",
    "9": "flamethrower", "10": "Molotov", "11": "grenade", "12": "detonator",
    "13": "helicopter cannon", "19": "Uzi drive-by",
}


def expected(catalogue):
    for model in catalogue["vehicles"]:
        kind = model["fixture_class"]
        category = "vehicle_driven"
        if kind.startswith("scripted_"):
            category = "stock_vehicle_render_submitted"
        elif kind == "remote_rc":
            category = "remote_vehicle"
        yield category, str(model["model_id"]), model["model"]
    for key, name in WEAPONS.items():
        yield "weapon_effect_window", key, name
    for key, name in enumerate(catalogue["explosion_types"]):
        yield "explosion_effect_window", str(key), name
    for key, name in LEVELS.items():
        yield "level", key, name
        for climate in WEATHER:
            yield "fast_level_weather", f"{key}:{climate}", f"{name}, {climate}"
    for climate in WEATHER:
        yield "weather", climate, climate
    for zone in catalogue.get("districts", []):
        yield "district", f"{zone['level']}:{zone['code']}", zone["code"]


def matrix(catalogue, reports, platform):
    checks = []
    for category, key, name in expected(catalogue):
        observed = []
        for path, report in reports:
            stats = report["groups"].get(category, {}).get(key)
            if stats:
                observed.append({"report": str(path), **stats})
        checks.append({
            "category": category,
            "id": key,
            "name": name,
            "observations": observed,
            "has_run_with_percentiles": any("p99" in stats for stats in observed),
        })
    return {
        "platform": platform,
        "expected": len(checks),
        "observed": sum(bool(check["observations"]) for check in checks),
        "with_percentiles": sum(check["has_run_with_percentiles"] for check in checks),
        "checks": checks,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("catalogue", type=Path)
    parser.add_argument("reports", type=Path, nargs="+")
    parser.add_argument("--platform", required=True)
    args = parser.parse_args()
    try:
        catalogue = json.loads(args.catalogue.read_text(encoding="utf-8-sig"))
        reports = [(path, json.loads(path.read_text(encoding="utf-8-sig"))) for path in args.reports]
        print(json.dumps(matrix(catalogue, reports, args.platform), indent=2))
    except (KeyError, OSError, ValueError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
