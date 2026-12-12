#!/usr/bin/env python3
"""Summarize native Vulkan queue timing, optionally inside the driving window."""

import argparse
from collections import Counter
import csv
import json
import math
import re
from pathlib import Path

from summarize_core import duration_percentiles_ms, read_trace
from summarize_drive import driving_window


def read_gpu_trace(path):
    lines = path.read_text(encoding="ascii").splitlines()
    if not lines or not lines[0].startswith("# re3 Vulkan GPU trace v1 "):
        raise ValueError("invalid Vulkan GPU trace header")
    footer = re.fullmatch(r"# samples=(\d+) dropped=(\d+)", lines[-1])
    if not footer or int(footer[2]):
        raise ValueError("Vulkan GPU trace is incomplete or dropped samples")
    rows = list(csv.DictReader((line for line in lines if not line.startswith("#")), strict=True))
    if not rows or int(footer[1]) != len(rows):
        raise ValueError("unexpected Vulkan GPU sample count")
    return rows


def summarize(rows):
    gpu = [int(row["gpu_top_to_bottom_ns"]) for row in rows if row["gpu_valid"] == "1"]
    result = {
        "frames": len(rows),
        "valid_gpu_samples": len(gpu),
        "failed_presents": sum(int(row["vk_result"]) < 0 for row in rows),
    }
    durations = {name: [int(row[f"cpu_{name}_ns"]) for row in rows]
                 for name in ("fence_wait", "acquire", "submit", "present")}
    durations["gpu_top_to_bottom"] = gpu
    result["duration_ms"] = {
        name: {**duration_percentiles_ms(values), "max": max(values) / 1_000_000}
        for name, values in durations.items() if values
    }
    return result


def read_audio_trace(path):
    lines = path.read_text(encoding="ascii").splitlines()
    if not lines or lines[0] != "# re3 OpenAL stream trace v1":
        raise ValueError("invalid OpenAL trace header")
    footer = re.fullmatch(r"# samples=(\d+) dropped=(\d+)", lines[-1])
    if not footer or int(footer[2]):
        raise ValueError("OpenAL trace is incomplete or dropped samples")
    rows = list(csv.DictReader(lines[1:-1], strict=True))
    if int(footer[1]) != len(rows):
        raise ValueError("unexpected OpenAL sample count")
    return rows


def summarize_audio(rows):
    underruns = [row for row in rows if row["event"] == "underrun"]
    return {
        "events": dict(Counter(row["event"] for row in rows)),
        "underruns_by_stream": dict(Counter(row["stream"] for row in underruns)),
        "worst_observed_underrun_gap_ms": max((int(row["gap_ns"]) for row in underruns), default=0) / 1_000_000,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path, help="RE3_VK_GPU_TRACE output")
    parser.add_argument("--core", type=Path, help="engine trace for the driving window")
    parser.add_argument("--audio", type=Path, help="optional RE3_OPENAL_STREAM_TRACE output")
    parser.add_argument("--duration", type=float, default=7, help="driving window seconds of game time")
    args = parser.parse_args()
    if not math.isfinite(args.duration) or args.duration <= 0:
        parser.error("duration must be finite and positive")
    try:
        rows = read_gpu_trace(args.trace)
        report = {phase: summarize(selected) for phase in ("startup", "gameplay")
                  if (selected := [row for row in rows if row["phase"] == phase])}
        audio = read_audio_trace(args.audio) if args.audio else None
        if audio is not None:
            report["audio"] = {"session": summarize_audio(audio)}
        if args.core:
            core, cap = read_trace(args.core)
            initial, window = driving_window(core, round(args.duration * 1000))
            begin_ns = int(initial["end_ns"])
            end_ns = int(window[-1]["end_ns"])
            drive = [row for row in rows if row["phase"] == "gameplay"
                     and begin_ns < int(row["present_end_ns"]) <= end_ns]
            if not drive:
                raise ValueError("Vulkan GPU trace and engine driving window do not overlap")
            report["drive"] = {"configured_cap": cap, "window_monotonic_ns": [begin_ns, end_ns],
                               **summarize(drive)}
            if audio is not None:
                report["audio"]["drive"] = summarize_audio([
                    row for row in audio if begin_ns < int(row["time_ns"]) <= end_ns
                ])
        print(json.dumps(report, indent=2))
    except (OSError, ValueError, TypeError, IndexError, KeyError, csv.Error) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
