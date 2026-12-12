#!/usr/bin/env python3
"""Attribute GL work to startup and to the same window as the engine trace."""

import argparse
from collections import Counter
import csv
import json
from pathlib import Path
import re

from summarize_core import read_trace as read_core
from summarize_core import summarize as summarize_core


def read_gl(path):
    lines = path.read_text(encoding="ascii").splitlines()
    if len(lines) < 6:
        raise ValueError("incomplete GL trace")
    header = re.fullmatch(r"# re3 gl trace v1 origin_ns=([1-9]\d*)", lines[0])
    footer = re.fullmatch(r"# samples=(\d+) rejected=(\d+)", lines[-1])
    if not header or not footer or int(footer[1]) != len(lines) - 5 or int(footer[2]):
        raise ValueError("incomplete GL trace or rejected samples")
    if not lines[1].startswith("# renderer=") or not lines[2].startswith("# version="):
        raise ValueError("missing GL implementation fields")
    fields = ("begin_ns", "swap_ns", "copy_calls", "copy_ns", "compile_calls",
              "compile_ns", "link_calls", "link_ns", "draw_calls")
    if lines[3].split(",") != list(fields):
        raise ValueError("invalid GL trace columns")

    rows = [{name: int(value) for name, value in row.items()}
            for row in csv.DictReader(lines[3:-1], strict=True)]
    for previous, current in zip(rows, rows[1:]):
        if current["begin_ns"] <= previous["begin_ns"]:
            raise ValueError("GL swap timestamps did not increase")
    return int(header[1]), lines[1][11:], lines[2][10:], rows


def totals(rows):
    return {
        "frames": len(rows),
        "copy_calls_per_frame": dict(sorted(Counter(row["copy_calls"] for row in rows).items())),
        "draw_calls_per_frame_mean": sum(row["draw_calls"] for row in rows) / len(rows),
        "shader_compiles": sum(row["compile_calls"] for row in rows),
        "program_links": sum(row["link_calls"] for row in rows),
        "cpu_call_ms": {kind: sum(row[f"{kind}_ns"] for row in rows) / 1_000_000
                        for kind in ("copy", "compile", "link", "swap")},
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("--core", type=Path, required=True)
    parser.add_argument("--duration", type=float, default=10.0)
    args = parser.parse_args()
    try:
        origin, renderer, version, rows = read_gl(args.trace)
        core_rows, cap = read_core(args.core)
        begin, end = summarize_core(core_rows, cap, 0, args.duration, True)["window_monotonic_ns"]
        # GL counters cover the work following the previous swap. Include
        # only intervals whose previous and current swap both fit the window.
        window = [current for previous, current in zip(rows, rows[1:])
                  if begin <= origin + previous["begin_ns"]
                  and origin + current["begin_ns"] + current["swap_ns"] <= end]
        if len(window) < 100:
            raise ValueError("GL trace does not cover the engine window")
        print(json.dumps({
            "renderer": renderer,
            "version": version,
            "before_first_swap": totals(rows[:1]),
            "play": totals(window),
        }, indent=2))
    except (OSError, ValueError, OverflowError, TypeError, IndexError, KeyError, csv.Error) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
