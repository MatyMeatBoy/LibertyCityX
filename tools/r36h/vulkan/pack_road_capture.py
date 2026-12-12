#!/usr/bin/env python3
"""Prepare one locally captured road mesh for the librw Vulkan Im3D probe."""

import argparse
import math
import struct
from pathlib import Path


def pack(source):
    positions, uv, triangles = [], [], []
    for line in source.read_text(encoding="ascii").splitlines():
        fields = line.split()
        if not fields or fields[0] not in {"v", "vt", "f"}:
            continue
        tag, *values = fields
        if tag == "v":
            x, y, z, r, g, b = map(float, values)
            positions.append((x, y * 0.75 + z * 0.4, z - y * 0.35, r, g, b))
        elif tag == "vt":
            u, v = map(float, values)
            uv.append((u, v))
        else:
            face = [int(value.split("/")[0]) - 1 for value in values]
            if len(face) != 3:
                raise ValueError("expected triangular faces")
            triangles.extend(face)

    if not (3 <= len(positions) <= 10000 and 3 <= len(triangles) <= 10000):
        raise ValueError("mesh outside diagnostic buffer limits")
    if (uv and len(uv) != len(positions)) or any(i < 0 or i >= len(positions) for i in triangles):
        raise ValueError("mesh has invalid coordinates or face indices")
    if any(not math.isfinite(v) for row in positions + uv for v in row):
        raise ValueError("mesh has nonfinite values")
    bounds = [(min(axis), max(axis)) for axis in zip(*positions)]
    mx, my, mz = [(low + high) / 2 for low, high in bounds[:3]]
    width, height, depth = [high - low for low, high in bounds[:3]]
    scale = 1.6 / max(width, height, 1e-6)
    output = bytearray(struct.pack("<8sII", b"RE3IM2D\x01", len(positions), len(triangles)))
    for i, (x, y, z, r, g, b) in enumerate(positions):
        colors = [round(255 * min(1, max(0, value))) for value in (r, g, b)]
        output.extend(struct.pack("<4f4B2f", (x - mx) * scale * 0.75, (y - my) * scale,
                                  (z - mz) / max(depth, 1e-6), 1, *colors, 255,
                                  *(uv[i] if uv else (0, 0))))
    output.extend(struct.pack(f"<{len(triangles)}H", *triangles))
    return output, len(positions), len(triangles) // 3


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    data, vertices, faces = pack(args.source)
    args.output.write_bytes(data)
    print(f"Prepared {vertices} vertices and {faces} triangles")


if __name__ == "__main__":
    main()
