#!/usr/bin/env python3
"""Check what the driving route actually exercised after entering the car."""

import argparse
import csv
import json
import math
from pathlib import Path

from summarize_core import player_snapshot, read_trace


def driving(row):
    return (int(row["vehicle"]) >= 0 and row["controls"] == "1"
            and all(row[name] == "0" for name in ("paused", "menu", "cutscene")))


def speed(row):
    return math.hypot(*(float(row[f"vehicle_v{axis}"]) for axis in "xy"))


def summarize(rows, cap, duration_ms, require_impact):
    first = next(
        (i for i, row in enumerate(rows) if driving(row) and int(row["accelerate"]) > 0),
        None,
    )
    if first is None or first == 0:
        raise ValueError("no acceleration with an occupied, controllable vehicle")

    model = rows[first]["vehicle"]
    initial = rows[first - 1]
    if not driving(initial) or initial["vehicle"] != model or speed(initial) > 0.02:
        raise ValueError("route must start in the same controllable, nearly stationary vehicle")

    start_ms = int(initial["game_ms"])
    end_ms = start_ms + duration_ms
    last_ms = start_ms
    window = []
    for row in rows[first:]:
        if not driving(row) or row["vehicle"] != model:
            raise ValueError("vehicle control was interrupted before the end of the route")
        now_ms = int(row["game_ms"])
        if now_ms < last_ms:
            raise ValueError("the game clock moved backwards during the route")
        if now_ms >= end_ms:
            break
        window.append(row)
        last_ms = now_ms
    else:
        raise ValueError("trace ended before the requested driving duration")

    if len(window) < 60:
        raise ValueError("too few vehicle samples")
    changes = {
        action: next((int(row["game_ms"]) - start_ms for row in window if int(row[action])), None)
        for action in ("accelerate", "steering", "brake")
    }
    if any(value is None for value in changes.values()):
        raise ValueError("trace is missing acceleration, steering, or brake input")
    impact = [row for row in window if int(row["contacts"]) > 0 and float(row["impulse"]) > 0]
    final = window[-1]
    lost_health = float(initial["vehicle_health"]) - float(final["vehicle_health"])
    if require_impact and (not impact or lost_health <= 0):
        raise ValueError("route did not demonstrate a recorded impact with damage")

    begin_ns, end_ns = int(initial["end_ns"]), int(final["end_ns"])
    elapsed_s = (end_ns - begin_ns) / 1_000_000_000
    if elapsed_s <= 0:
        raise ValueError("invalid monotonic interval")

    return {
        "configured_cap": cap,
        "vehicle_model": int(model),
        "samples": len(window),
        "window_monotonic_ns": [begin_ns, end_ns],
        "game_callbacks_per_s": len(window) / elapsed_s,
        "elapsed_game_ms": int(final["game_ms"]) - start_ms,
        "clock_mission_step_ms": sum(int(row["mission_step_ms"]) for row in window),
        "input_onset_ms": changes,
        "max_horizontal_speed_engine_units": max(map(speed, window)),
        "contact_samples": len(impact),
        "distinct_contact_stamps": len({int(row["vehicle_contact_ms"]) for row in impact}),
        "first_impact_ms": int(impact[0]["game_ms"]) - start_ms if impact else None,
        "max_impulse": max((float(row["impulse"]) for row in impact), default=0),
        "vehicle_health_start": float(initial["vehicle_health"]),
        "vehicle_health_end": float(final["vehicle_health"]),
        "start": player_snapshot(initial),
        "end": player_snapshot(final),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("--duration", type=float, required=True, help="game-clock seconds")
    parser.add_argument("--require-impact", action="store_true")
    args = parser.parse_args()
    if not math.isfinite(args.duration) or args.duration <= 0:
        parser.error("duration must be finite and positive")
    try:
        rows, cap = read_trace(args.trace)
        result = summarize(rows, cap, round(args.duration * 1000), args.require_impact)
        print(json.dumps(result, indent=2))
    except (OSError, ValueError, TypeError, IndexError, KeyError, csv.Error) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
