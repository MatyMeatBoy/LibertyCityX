#!/usr/bin/env python3
"""Report swap cadence for an explicitly selected, observed gameplay window."""

import argparse
import csv
import json
import math
import re
from pathlib import Path


APIS = {"SDL_GL_SwapWindow", "glfwSwapBuffers"}
NS_PER_SECOND = 1_000_000_000
NS_PER_MS = 1_000_000


def read_trace(path):
    lines = path.read_text(encoding="ascii").splitlines()
    if len(lines) < 3 or lines[1] != "api,begin_ns,end_ns":
        raise ValueError("invalid trace header")
    header = re.fullmatch(r"# re3 swap trace v1 origin_ns=([1-9]\d*)", lines[0])
    if not header:
        raise ValueError("invalid trace clock origin")
    trailer = re.fullmatch(r"# samples=(\d+) rejected=(\d+)", lines[-1])
    if not trailer or int(trailer[1]) != len(lines) - 3:
        raise ValueError("trace is incomplete or its sample count differs")
    if int(trailer[2]):
        raise ValueError("trace lost samples, repeat with a shorter recording")

    samples = []
    previous_end = -1
    for api, begin_text, end_text in csv.reader(lines[2:-1], strict=True):
        begin, end = int(begin_text), int(end_text)
        if api not in APIS or begin < 0 or begin < previous_end or end < begin:
            raise ValueError("invalid or overlapping swap sample")
        if samples and (api != samples[0][0] or end == previous_end):
            raise ValueError("mixed swap APIs or duplicate completion timestamps")
        samples.append((api, begin, end))
        previous_end = end
    return int(header[1]), samples


def summarize(samples, start_ns, end_ns, refresh_hz):
    if not samples or end_ns > samples[-1][2]:
        raise ValueError("requested window extends beyond recorded swaps")

    interval_samples = []
    swap_ns = []
    for _, begin, end in samples:
        if start_ns <= begin and end <= end_ns:
            swap_ns.append(end - begin)

    for previous, current in zip(samples, samples[1:]):
        previous_end, current_end = previous[2], current[2]
        if start_ns <= previous_end and current_end <= end_ns:
            interval_samples.append((current_end - previous_end, current_end))

    if len(interval_samples) < 100:
        raise ValueError("window needs at least 100 complete swap intervals for p99")

    ordered = sorted(duration for duration, _ in interval_samples)
    budget_ns = NS_PER_SECOND / refresh_hz
    return {
        "api": samples[0][0],
        "window_s": [start_ns / NS_PER_SECOND, end_ns / NS_PER_SECOND],
        "interval_count": len(ordered),
        "swap_rate_hz": len(ordered) * NS_PER_SECOND / sum(ordered),
        "interval_ms": {
            f"p{p}": ordered[math.ceil(len(ordered) * p / 100) - 1] / NS_PER_MS
            for p in (50, 95, 99)
        },
        "swap_call_p99_ms": (
            sorted(swap_ns)[math.ceil(len(swap_ns) * 0.99) - 1] / NS_PER_MS
        ),
        "reference_refresh_hz": refresh_hz,
        "intervals_over_1_5_refresh_periods": sum(
            ns > 1.5 * budget_ns for ns in ordered
        ),
        "worst_intervals": [
            {"elapsed_s": end / NS_PER_SECOND, "ms": duration / NS_PER_MS}
            for duration, end in sorted(interval_samples, reverse=True)[:5]
        ],
    }


def driving_window(log_path, origin_ns):
    marks = {}
    pattern = re.compile(r"# route_event=\d+ target_ms=(22000|28000) monotonic_ns=(\d+)")
    # The renderer and streaming worker share this log with the input probe.
    # A renderer message may precede a valid route marker on the same line.
    for match in pattern.finditer(log_path.read_text(encoding="utf-8", errors="replace")):
        target = int(match[1])
        if target in marks:
            raise ValueError("duplicate driving marker, expected one run per log")
        marks[target] = int(match[2]) - origin_ns
    if len(marks) != 2 or not 0 <= marks[22000] < marks[28000]:
        raise ValueError("missing or invalid accelerator and brake-release markers")
    return marks[22000], marks[28000]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("--start", type=float, help="seconds since probe load")
    parser.add_argument("--end", type=float, help="seconds since probe load")
    parser.add_argument("--drive-log", type=Path, help="derive the driving window from route markers")
    parser.add_argument("--refresh-hz", type=float, required=True)
    args = parser.parse_args()
    if not math.isfinite(args.refresh_hz) or args.refresh_hz <= 0:
        parser.error("refresh must be finite and positive")
    if args.drive_log:
        if args.start is not None or args.end is not None:
            parser.error("choose --drive-log or --start and --end")
    elif args.start is None or args.end is None or not (
        0 <= args.start < args.end and math.isfinite(args.end)
    ):
        parser.error("expected finite 0 <= start < end")
    try:
        origin_ns, samples = read_trace(args.trace)
        if args.drive_log:
            start_ns, end_ns = driving_window(args.drive_log, origin_ns)
        else:
            start_ns = round(args.start * NS_PER_SECOND)
            end_ns = round(args.end * NS_PER_SECOND)
        report = summarize(samples, start_ns, end_ns, args.refresh_hz)
        print(json.dumps({"monotonic_origin_ns": origin_ns, **report}, indent=2))
    except (OSError, ValueError, csv.Error) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
