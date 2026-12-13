#!/usr/bin/env python3
"""Measure presentation intervals by observed gameplay activity."""

import argparse
from collections import defaultdict
import json
import math
from pathlib import Path

from summarize_core import duration_percentiles_ms, read_trace


WEATHER = ("sunny", "cloudy", "rainy", "foggy")
EFFECT_WINDOW_NS = 500_000_000
FIRST_STOCK_VEHICLE = 90


def gameplay(row):
    return (
        row["player"] == row["controls"] == "1"
        and all(row[field] == "0" for field in ("paused", "menu", "cutscene"))
        and int(row["present_end_ns"]) > 0
    )


def types(mask):
    return [str(i) for i in range(mask.bit_length()) if mask & (1 << i)]


def name_weather(index):
    return WEATHER[index] if 0 <= index < len(WEATHER) else str(index)


def summarize(rows, cap, refresh_hz, fast_speed, level=None):
    fields = {"zone", "level", "clock_minutes", "weather_from", "weather_to", "rain", "fog",
              "weapon", "weapon_use_mask", "explosion_mask", "explosion_count"}
    if not rows or not fields <= rows[0].keys():
        raise ValueError("capture with RE3_FRAME_COVERAGE enabled")

    intervals = defaultdict(list)
    longest = []
    explosions = {}
    weapons = {}
    for previous, frame in zip(rows, rows[1:]):
        if not (gameplay(previous) and gameplay(frame)) or (
            level is not None and (int(previous["level"]) != level or int(frame["level"]) != level)
        ):
            explosions.clear()
            weapons.clear()
            continue
        present = int(frame["present_end_ns"])
        elapsed = present - int(previous["present_end_ns"])
        if elapsed <= 0:
            raise ValueError("presentation return timestamps must increase")

        old = name_weather(int(frame["weather_from"]))
        new = name_weather(int(frame["weather_to"]))
        weather = old if old == new else f"{old}->{new}"
        speed = math.hypot(float(frame["vehicle_vx"]), float(frame["vehicle_vy"]))
        labels = [("all", "gameplay"), ("level", frame["level"]), ("zone", frame["zone"]),
                  ("weather", weather), ("level_weather", f"{frame['level']}:{weather}")]
        if frame.get("district"):
            labels.append(("district", f"{frame['level']}:{frame['district']}"))
        labels.append(("time", "day" if 360 <= int(frame["clock_minutes"]) < 1200 else "night"))
        if int(frame["vehicle"]) >= 0:
            labels.append(("vehicle", frame["vehicle"]))
        if int(frame.get("driven_vehicle", -1)) >= 0:
            labels.append(("vehicle_driven", frame["driven_vehicle"]))
            if speed >= fast_speed:
                labels += [("fast_vehicle", frame["driven_vehicle"]),
                           ("fast_level_weather", f"{frame['level']}:{weather}")]
        if int(frame.get("remote_vehicle", -1)) >= 0:
            labels.append(("remote_vehicle", frame["remote_vehicle"]))
        if int(frame["weapon"]) >= 0:
            labels.append(("weapon_equipped", frame["weapon"]))
        for bit in types(int(frame.get("stock_vehicle_render_mask", 0))):
            labels.append(("stock_vehicle_render_submitted", str(FIRST_STOCK_VEHICLE + int(bit))))
        for value in types(int(frame["weapon_use_mask"])):
            weapons[value] = present + EFFECT_WINDOW_NS
            labels.append(("weapon_used", value))
        for value in types(int(frame["explosion_mask"])):
            explosions[value] = present + EFFECT_WINDOW_NS
            labels.append(("explosion_started", value))
        labels += [("weapon_effect_window", value) for value, end in weapons.items() if present < end]
        labels += [("explosion_effect_window", value) for value, end in explosions.items() if present < end]
        for label in labels:
            intervals[label].append(elapsed)
        longest.append((elapsed, frame, weather, speed))

    budget = 1_000_000_000 / refresh_hz
    groups = defaultdict(dict)
    for (category, value), samples in sorted(intervals.items()):
        stats = {
            "intervals": len(samples),
            "max_ms": max(samples) / 1_000_000,
            "over_refresh_period": sum(sample > budget for sample in samples),
            "over_one_and_half_refresh_periods": sum(sample > budget * 1.5 for sample in samples),
            "over_two_refresh_periods": sum(sample > budget * 2 for sample in samples),
        }
        if len(samples) >= 100:
            stats["per_s"] = len(samples) * 1_000_000_000 / sum(samples)
            stats.update(duration_percentiles_ms(samples))
        groups[category][value] = stats

    return {
        "configured_cap": cap,
        "refresh_hz": refresh_hz,
        "refresh_period_ms": budget / 1_000_000,
        "level_filter": level,
        "fast_speed_engine_units": fast_speed,
        "effect_window_ms": EFFECT_WINDOW_NS // 1_000_000,
        "groups": groups,
        "slowest_intervals": [
            {"frame": int(row["frame"]), "ms": elapsed / 1_000_000, "level": int(row["level"]),
             "zone": int(row["zone"]), "weather": weather, "rain": float(row["rain"]),
             "fog": float(row["fog"]), "vehicle": int(row["vehicle"]), "speed": speed,
             "weapon_used": types(int(row["weapon_use_mask"])),
             "explosions_started": int(row["explosion_count"])}
            for elapsed, row, weather, speed in sorted(longest, key=lambda entry: entry[0], reverse=True)[:20]
        ],
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("--refresh-hz", type=float, required=True)
    parser.add_argument("--fast-speed", type=float, default=0.45)
    parser.add_argument("--level", type=int, choices=(1, 2, 3))
    args = parser.parse_args()
    if not math.isfinite(args.refresh_hz) or args.refresh_hz <= 0:
        parser.error("refresh must be a finite positive frequency")
    if not math.isfinite(args.fast_speed) or args.fast_speed <= 0:
        parser.error("fast speed must be finite and positive")
    try:
        rows, cap = read_trace(args.trace)
        print(json.dumps(summarize(rows, cap, args.refresh_hz, args.fast_speed, args.level), indent=2))
    except (KeyError, OSError, ValueError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
