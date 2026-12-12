#!/usr/bin/env python3
"""Check what the driving route actually exercised after entering the car."""

import argparse
from bisect import bisect_left
from collections import Counter
import csv
import json
import math
from pathlib import Path

from summarize_core import player_snapshot, presentation_returns, read_trace

INPUTS = ("accelerate", "steering", "brake")


def driving(row):
    return (int(row["vehicle"]) >= 0 and row["controls"] == "1"
            and all(row[name] == "0" for name in ("paused", "menu", "cutscene")))


def speed(row):
    return math.hypot(*(float(row[f"vehicle_v{axis}"]) for axis in "xy"))


def driving_window(rows, duration_ms):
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
    return initial, window


def summarize(initial, window, cap, require_impact):
    start_ms = int(initial["game_ms"])
    changes = {
        action: next((int(row["game_ms"]) - start_ms for row in window if int(row[action])), None)
        for action in INPUTS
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

    report = {
        "configured_cap": cap,
        "vehicle_model": int(initial["vehicle"]),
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
    cadence = presentation_returns((initial, *window))
    if cadence is not None:
        report["presentation_returns"] = cadence
    if "collision_steps" in final:
        steps = [int(row["collision_steps"]) for row in window]
        report["collision_solver"] = {
            "frames_sampled": sum(step > 0 for step in steps),
            "max_planned_steps_per_frame": max(steps),
            "checks": sum(int(row["collision_checks"]) for row in window),
            "early_and_final_rollbacks": sum(int(row["collision_rollbacks"]) for row in window),
        }
        if "collision_early_rollbacks" in final:
            solver = report["collision_solver"]
            solver["early_rollbacks"] = sum(int(row["collision_early_rollbacks"]) for row in window)
            blockers = Counter((int(row["collision_blocker_type"]), int(row["collision_blocker_model"]))
                               for row in window if int(row["collision_rollbacks"]))
            solver["last_blocker_in_frame"] = [
                {"type": kind, "model": model, "frames": frames}
                for (kind, model), frames in blockers.most_common()
            ]
    return report


def compare_routes(routes):
    if routes[0][0]["vehicle"] != routes[1][0]["vehicle"]:
        raise ValueError("comparison requires the same vehicle model")

    series = []
    inputs = []
    for initial, window in routes:
        origin = int(initial["game_ms"])
        # If two callbacks share a millisecond, use the later state at that instant.
        timeline = {int(row["game_ms"]) - origin: row for row in (initial, *window)}
        series.append((list(timeline), list(timeline.values())))
        events = []
        previous = tuple(int(initial[name]) for name in INPUTS)
        for time_ms, row in timeline.items():
            state = tuple(int(row[name]) for name in INPUTS)
            if state != previous:
                events.append((time_ms, state))
                previous = state
        inputs.append(events)

    same_inputs = [state for _, state in inputs[0]] == [state for _, state in inputs[1]]
    report = {"input_sequence_matches": same_inputs, "input_events_ms_and_values": inputs, "input_fields": INPUTS}
    if same_inputs:
        report["max_input_timing_delta_ms"] = max(abs(a[0] - b[0]) for a, b in zip(*inputs))

    def interpolate(series, time_ms, fields):
        times, rows = series
        right = bisect_left(times, time_ms)
        if times[right] == time_ms:
            return [float(rows[right][field]) for field in fields]
        left = right - 1
        fraction = (time_ms - times[left]) / (times[right] - times[left])
        return [float(rows[left][field]) * (1 - fraction) + float(rows[right][field]) * fraction
                for field in fields]

    end_ms = min(times[-1] for times, _ in series)
    checkpoint_ms = sorted({0, end_ms, *range(100, end_ms, 100)})
    report["compared_through_game_ms"] = end_ms
    for name, fields in (("position", ("x", "y", "z")), ("camera", ("camera_x", "camera_y", "camera_z")),
                         ("vehicle_velocity", ("vehicle_vx", "vehicle_vy", "vehicle_vz"))):
        differences = [math.dist(*(interpolate(run, t, fields) for run in series)) for t in checkpoint_ms]
        report[f"{name}_distance_engine_units"] = {
            "start": differences[0], "end": differences[-1], "max_sampled": max(differences),
        }
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("--duration", type=float, required=True, help="game-clock seconds")
    parser.add_argument("--require-impact", action="store_true")
    parser.add_argument("--against", type=Path, help="compare a second trace at equal game-clock times")
    args = parser.parse_args()
    if not math.isfinite(args.duration) or args.duration <= 0:
        parser.error("duration must be finite and positive")
    try:
        rows, cap = read_trace(args.trace)
        duration_ms = round(args.duration * 1000)
        route = driving_window(rows, duration_ms)
        result = summarize(*route, cap, args.require_impact)
        if args.against:
            second_rows, second_cap = read_trace(args.against)
            second_route = driving_window(second_rows, duration_ms)
            result = {"trace": result, "against": summarize(*second_route, second_cap, args.require_impact),
                      "comparison": compare_routes((route, second_route))}
        print(json.dumps(result, indent=2))
    except (OSError, ValueError, TypeError, IndexError, KeyError, csv.Error) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
