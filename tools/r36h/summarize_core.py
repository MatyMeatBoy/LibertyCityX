#!/usr/bin/env python3
"""Summarize a contiguous, explicitly chosen window of the engine trace."""

import argparse
import csv
import json
import math
import re
from pathlib import Path


def read_trace(path):
    lines = path.read_text(encoding="ascii").splitlines()
    if len(lines) < 4 or lines[0] not in {f"# re3 frame trace v{version}" for version in (1, 2, 3, 4, 5)}:
        raise ValueError("invalid frame trace header")
    footer = re.fullmatch(r"# samples=(\d+) rejected=(\d+) cap=(\d+)", lines[-1])
    if not footer or int(footer[1]) != len(lines) - 3 or int(footer[2]) != 0:
        raise ValueError("incomplete frame trace or rejected samples")
    reader = csv.DictReader(lines[1:-1], strict=True)
    stream_fields = {"stream_ns", "cd_wait_ns", "cd_wait_count", "stream_pending"}
    fields = set(reader.fieldnames or [])
    if not lines[0].endswith("v1") and not stream_fields <= fields:
        raise ValueError("required streaming fields are missing from the frame trace")
    if lines[0].endswith(("v3", "v4", "v5")) and "present_end_ns" not in fields:
        raise ValueError("required presentation timestamp is missing from the frame trace")
    if lines[0].endswith(("v4", "v5")) and not {"collision_steps", "collision_checks", "collision_rollbacks"} <= fields:
        raise ValueError("required collision fields are missing from the frame trace")
    blockers = {"collision_early_rollbacks", "collision_blocker_type", "collision_blocker_model"}
    if lines[0].endswith("v5") and not blockers <= fields:
        raise ValueError("required collision blocker fields are missing from the frame trace")
    rows = list(reader)
    for previous, current in zip(rows, rows[1:]):
        if int(previous["end_ns"]) > int(current["begin_ns"]):
            raise ValueError("frame callbacks overlap")
    for row in rows:
        present_end = int(row.get("present_end_ns", 0))
        if present_end and not int(row["begin_ns"]) <= present_end <= int(row["end_ns"]):
            raise ValueError("presentation returned outside the frame callback")
    return rows, int(footer[3])


def percentiles_ms(window, column):
    return duration_percentiles_ms(int(row[column]) for row in window)


def duration_percentiles_ms(durations):
    values = sorted(durations)
    return {
        f"p{p}": values[math.ceil(len(values) * p / 100) - 1] / 1_000_000
        for p in (50, 95, 99)
    }


def presentation_returns(window):
    ends = [int(row.get("present_end_ns", 0)) for row in window]
    ends = [timestamp for timestamp in ends if timestamp]
    if len(ends) < 101:
        return None
    intervals = [end - start for start, end in zip(ends, ends[1:])]
    if min(intervals) <= 0:
        raise ValueError("presentation return timestamps did not increase")
    return {
        "samples": len(intervals),
        "per_s": len(intervals) * 1_000_000_000 / sum(intervals),
        "interval_ms": {**duration_percentiles_ms(intervals), "max": max(intervals) / 1_000_000},
    }


def player_snapshot(row):
    return {
        "position": [float(row[axis]) for axis in ("x", "y", "z")],
        "heading": [float(row[f"forward_{axis}"]) for axis in ("x", "y", "z")],
        "camera": [float(row[f"camera_{axis}"]) for axis in ("x", "y", "z")],
        "mission": bool(int(row["mission"])),
        "vehicle_model": int(row["vehicle"]),
    }


def summarize(rows, cap, start, duration, require_control):
    origin = int(rows[0]["begin_ns"])
    if require_control:
        first_control = next(
            (row for row in rows if row["controls"] == "1" and row["player"] == "1"
             and all(row[field] == "0" for field in ("cutscene", "menu", "paused"))),
            None,
        )
        if first_control is None:
            raise ValueError("trace never reached player control")
        origin = int(first_control["begin_ns"])
    begin = origin + round(start * 1_000_000_000)
    end = begin + round(duration * 1_000_000_000)
    if end > int(rows[-1]["end_ns"]):
        raise ValueError("requested window extends beyond recorded callbacks")
    window = [row for row in rows if begin <= int(row["begin_ns"]) and int(row["end_ns"]) <= end]
    if len(window) < 100:
        raise ValueError("window needs at least 100 complete callbacks for p99")
    if require_control and any(
        row["player"] != "1" or row["controls"] != "1"
        or any(row[field] != "0" for field in ("cutscene", "menu", "paused"))
        for row in window
    ):
        raise ValueError("player control was interrupted during the window")

    first, last = window[0], window[-1]
    wall_s = (int(last["end_ns"]) - int(first["end_ns"])) / 1_000_000_000
    game_ms = int(last["game_ms"]) - int(first["game_ms"])
    engine_frames = int(last["frame"]) - int(first["frame"])
    logical_frames = int(last["logical"]) - int(first["logical"])
    if wall_s <= 0 or game_ms < 0 or engine_frames < 0 or logical_frames < 0:
        raise ValueError("clock or frame counter reset inside the window")

    game = [row for row in window[1:] if int(row["game_ns"]) > 0]
    phase_ms = sum(float(row["step_ms"]) for row in game)
    script_ms = sum(int(float(row["step_ms"])) for row in game)
    report = {
        "configured_cap": cap,
        "window_monotonic_ns": [begin, end],
        "wall_s_between_callbacks": wall_s,
        "game_clock_ms": game_ms,
        "engine_frames": engine_frames,
        "reported_logical_frames": logical_frames,
        "game_callbacks": len(game),
        "measured_step_ms": phase_ms,
        "estimated_truncated_step_ms": script_ms,
        "phase_ms": {
            name: percentiles_ms(window, name + "_ns")
            for name in ("game", "audio", "render", "present")
        },
        "start": player_snapshot(first),
        "end": player_snapshot(last),
    }
    if "mission_step_ms" in first:
        report["mission_clock_step_ms"] = sum(int(row["mission_step_ms"]) for row in game)
    cadence = presentation_returns(window)
    if cadence is not None:
        report["presentation_returns"] = cadence
    if "stream_ns" in first:
        report["streaming"] = {
            "update_ms": percentiles_ms(window, "stream_ns"),
            "cd_wait_ms": percentiles_ms(window, "cd_wait_ns"),
            "cd_wait_count": sum(int(row["cd_wait_count"]) for row in window),
            "max_pending_after_update": max(int(row["stream_pending"]) for row in window),
        }
        stages = ("request", "evict", "load", "model", "txd", "make_space", "dispatch")
        available_stages = [stage for stage in stages if f"stream_{stage}_ns" in first]
        for stage in available_stages:
            report["streaming"][f"{stage}_ms"] = percentiles_ms(window, f"stream_{stage}_ns")
        if {"request", "evict", "load"} <= set(available_stages):
            slowest = sorted(window, key=lambda row: int(row["stream_ns"]), reverse=True)[:5]
            report["streaming"]["slowest_updates"] = [
                {
                    "frame": int(row["frame"]),
                    "update_ms": int(row["stream_ns"]) / 1_000_000,
                    "cd_wait_ms": int(row["cd_wait_ns"]) / 1_000_000,
                    **{f"{stage}_ms": int(row[f"stream_{stage}_ns"]) / 1_000_000 for stage in available_stages},
                }
                for row in slowest
            ]
    if "render_list_ns" in first and "scene_draw_ns" in first:
        report["render_breakdown_ms"] = {
            "list_and_pre_render": percentiles_ms(window, "render_list_ns"),
            "draw_scene": percentiles_ms(window, "scene_draw_ns"),
        }
        worst = sorted(window, key=lambda row: int(row["render_ns"]), reverse=True)[:5]
        report["slowest_render_callbacks"] = [
            {
                "elapsed_s": (int(row["begin_ns"]) - origin) / 1_000_000_000,
                **{
                    field: int(row[f"{field}_ns"]) / 1_000_000
                    for field in ("render", "render_list", "scene_draw", "present")
                },
            }
            for row in worst
        ]
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("--start", type=float, default=0)
    parser.add_argument("--duration", type=float, required=True)
    parser.add_argument("--after-control", action="store_true",
                        help="align to first controllable frame and require continuous control")
    args = parser.parse_args()
    if not all(map(math.isfinite, (args.start, args.duration))) or args.start < 0 or args.duration <= 0:
        parser.error("expected nonnegative start and positive finite duration")
    try:
        rows, cap = read_trace(args.trace)
        print(json.dumps(summarize(rows, cap, args.start, args.duration, args.after_control), indent=2))
    except (OSError, ValueError, TypeError, IndexError, KeyError, csv.Error) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
