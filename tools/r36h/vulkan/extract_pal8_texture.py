#!/usr/bin/env python3
"""Decode a D3D8 PAL8 texture from the user's local GTA III IMG/DIR pair."""

import argparse
import struct
from pathlib import Path


def chunks(data):
    offset = 0
    while offset + 12 <= len(data):
        tag, length, _ = struct.unpack_from("<III", data, offset)
        offset += 12
        end = offset + length
        if end > len(data):
            raise ValueError("truncated RenderWare chunk")
        yield tag, data[offset:end]
        offset = end


def cstring(data):
    return data.split(b"\0", 1)[0].decode("ascii", "replace").casefold()


def select_texture(img, dictionary, texture):
    names = img.with_suffix(".dir").read_bytes()
    with img.open("rb") as archive:
        for offset, sectors, name in struct.iter_unpack("<II24s", names):
            if cstring(name) != dictionary.casefold():
                continue
            archive.seek(offset * 2048)
            payload = archive.read(sectors * 2048)
            kind, txd = next(chunks(payload))
            if kind != 0x16:
                raise ValueError("expected a texture dictionary")
            for tag, native in chunks(txd):
                if tag != 0x15:
                    continue
                for child, data in chunks(native):
                    if child == 1 and len(data) >= 88 and cstring(data[8:40]) == texture.casefold():
                        return data
            raise ValueError("texture not found in the selected dictionary")
    raise ValueError("dictionary not found in the selected archive")


def decode(data):
    platform, = struct.unpack_from("<I", data)
    format_, _, width, height, depth, levels, _, compression = struct.unpack_from("<IIHHBBBB", data, 72)
    if platform != 8 or not (format_ & 0x2000) or depth != 8 or not levels or compression:
        raise ValueError("expected an uncompressed D3D8 PAL8 texture")
    pixel_count = width * height
    if not 0 < pixel_count <= 128 * 1024:
        raise ValueError("texture outside the Vulkan probe's size limit")
    palette = data[88:1112]
    size, = struct.unpack_from("<I", data, 1112)
    indices = data[1116:1116 + size]
    if size != pixel_count or len(indices) != size:
        raise ValueError("invalid PAL8 mip level")
    preserve_alpha = (format_ & 0xF00) in (0x100, 0x300, 0x500)
    output = bytearray(struct.pack("<II", width, height))
    for y in reversed(range(height)):
        for index in indices[y * width:(y + 1) * width]:
            r, g, b, alpha = palette[4 * index:4 * index + 4]
            output.extend((r, g, b, alpha if preserve_alpha else 255))
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("img", type=Path)
    parser.add_argument("dictionary")
    parser.add_argument("texture")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        args.output.write_bytes(decode(select_texture(args.img, args.dictionary, args.texture)))
    except (OSError, ValueError, struct.error, StopIteration) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
