#!/usr/bin/env python3
"""Prepare one locally captured road mesh for the librw Vulkan Im3D probe."""

import argparse
import math
import struct
from pathlib import Path


def pack(source, camera=False, material=None, all_materials=False):
    positions, uv, triangles = [], [], []
    matrices = []
    current_material = None
    material_indices = {}
    for line in source.read_text(encoding="ascii").splitlines():
        fields = line.split()
        if fields and fields[0] == "usemtl":
            current_material = fields[1]
        if fields[:3] == ["#", "re3", "matrix"]:
            values = tuple(map(float, fields[3:]))
            if len(values) != 16 or not all(map(math.isfinite, values)):
                raise ValueError("invalid camera matrix")
            matrices.extend(values)
        if not fields or fields[0] not in {"v", "vt", "f"}:
            continue
        tag, *values = fields
        if tag == "v":
            x, y, z, r, g, b = map(float, values)
            projected = (x, y, z) if camera else (x, y * 0.75 + z * 0.4, z - y * 0.35)
            positions.append((*projected, r, g, b))
        elif tag == "vt":
            u, v = map(float, values)
            uv.append((u, v))
        else:
            if material is not None and current_material != f"material_{material}":
                continue
            face = [int(value.split("/")[0]) - 1 for value in values]
            if len(face) != 3:
                raise ValueError("expected triangular faces")
            triangles.extend(face)
            if all_materials:
                if not current_material or not current_material.startswith("material_"):
                    raise ValueError("triangle missing a material")
                material_id = int(current_material.removeprefix("material_"))
                material_indices.setdefault(material_id, []).extend(face)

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
    if camera and len(matrices) != 48:
        raise ValueError("expected projection, view and world matrices")
    output = bytearray(b"RE3IM3D\x01" if camera else b"RE3IM2D\x01")
    if camera:
        output.extend(struct.pack("<48f", *matrices))
    if all_materials and sorted(material_indices) != list(range(len(material_indices))):
        raise ValueError("expected contiguous material IDs starting at zero")
    vertices = bytearray()
    for i, (x, y, z, r, g, b) in enumerate(positions):
        colors = [round(255 * min(1, max(0, value))) for value in (r, g, b)]
        xyz = (x, y, z) if camera else ((x - mx) * scale * 0.75, (y - my) * scale,
                                        (z - mz) / max(depth, 1e-6))
        vertices.extend(struct.pack("<4f4B2f", *xyz, 1, *colors, 255,
                                    *(uv[i] if uv else (0, 0))))
    batches = [material_indices[i] for i in sorted(material_indices)] if all_materials else [triangles]
    for indices in batches:
        if all_materials:
            used = {index: i for i, index in enumerate(dict.fromkeys(indices))}
            output.extend(struct.pack("<II", len(used), len(indices)))
            for index in used:
                output.extend(vertices[index * 28:(index + 1) * 28])
            output.extend(struct.pack(f"<{len(indices)}H", *(used[index] for index in indices)))
        else:
            output.extend(struct.pack("<II", len(positions), len(indices)))
            output.extend(vertices)
            output.extend(struct.pack(f"<{len(indices)}H", *indices))
    return output, len(positions), len(triangles) // 3


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--camera", action="store_true")
    parser.add_argument("--road-pass", action="store_true",
                        help="merge road-*.obj from one camera and transform vertices to world space")
    parser.add_argument("--vehicle-track", type=Path,
                        help="merge vehicle-*.obj with vertices relative to the first vehicle pose")
    grouping = parser.add_mutually_exclusive_group()
    grouping.add_argument("--material", type=int)
    grouping.add_argument("--all-materials", action="store_true")
    args = parser.parse_args()
    if args.vehicle_track and args.road_pass:
        parser.error("choose either --road-pass or --vehicle-track")
    if args.road_pass or args.vehicle_track:
        if args.material is not None:
            parser.error("--material applies to a single mesh")
        data, vertices, faces = pack_pass(args.source, args.all_materials, args.vehicle_track)
    else:
        data, vertices, faces = pack(args.source, args.camera, args.material, args.all_materials)
    args.output.write_bytes(data)
    print(f"Prepared {vertices} vertices and {faces} triangles")


def vehicle_origin(track):
    data = track.read_bytes()
    if data[:8] != b"RE3VEHM\x01" or len(data) < 76 or (len(data) - 12) % 64:
        raise ValueError("invalid vehicle motion track")
    root = struct.unpack_from("<16f", data, 12)
    axes = tuple(tuple(root[column * 4:column * 4 + 3]) for column in range(3))
    for i, a in enumerate(axes):
        for j, b in enumerate(axes):
            if not math.isclose(sum(x * y for x, y in zip(a, b)), float(i == j), abs_tol=1e-4):
                raise ValueError("vehicle root basis must be orthonormal")
    return axes, root[12:15]


def pack_pass(directory, all_materials, vehicle_track=None):
    origin = vehicle_origin(vehicle_track) if vehicle_track else None
    paths = sorted(directory.glob("vehicle-*.obj" if origin else "road-*.obj"))
    if not paths:
        raise ValueError("road pass has no captures")
    output = bytearray(b"RE3IM3D\x01")
    reference = None
    vertices = indices = batches = 0
    for path in paths:
        data, _, _ = pack(path, camera=True, all_materials=all_materials)
        camera = data[8:136]
        if reference is None:
            reference = camera
            output.extend(camera)
            matrix = tuple(float(i % 5 == 0) for i in range(16))
            output.extend(struct.pack("<16f", *matrix))
        elif camera != reference:
            raise ValueError("captured roads have different cameras")
        world = struct.unpack_from("<16f", data, 136)
        offset = 200
        while offset < len(data):
            count, index_count = struct.unpack_from("<II", data, offset)
            vertices += count
            indices += index_count
            batches += 1
            output.extend(data[offset:offset + 8])
            offset += 8
            for _ in range(count):
                position = struct.unpack_from("<4f", data, offset)
                world_position = [sum(world[col * 4 + row] * position[col] for col in range(4))
                                  for row in range(3)]
                if origin:
                    axes, translation = origin
                    relative = [value - center for value, center in zip(world_position, translation)]
                    world_position = [sum(value * axis for value, axis in zip(relative, basis))
                                      for basis in axes]
                output.extend(struct.pack("<3f", *world_position))
                output.extend(data[offset + 12:offset + 28])
                offset += 28
            output.extend(data[offset:offset + 2 * index_count])
            offset += 2 * index_count
    if vertices > 16384 or indices > 32768 or batches > 4096:
        raise ValueError("road pass exceeds the current Vulkan probe buffers")
    return output, vertices, indices // 3


if __name__ == "__main__":
    main()
