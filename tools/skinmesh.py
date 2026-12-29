#!/usr/bin/env python3
"""Turns a skinned triangle mesh into the VIF1 stream that src/skin.vsm draws.

    skinmesh.py model.json model.skin

The JSON has two lists:
    vertices   [x, y, z, nx, ny, nz, u, v, shade, bone_a, bone_b, weight_b]
    triangles  [a, b, c]

Positions are in the space of the bones' bind pose, in metres and within +-8. shade moves the vertex along the light
ramp (0 for none, negative for darker). weight_b is how much of bone_b is mixed in.

Import build_stream to use it from another converter.
"""
import json
import struct
import sys

MAGIC = b"FKSM"
BATCH_VERTICES = 52  # what fits in one of the two batch buffers of VU1
FIXED_POINT = 4096
BONE_STRIDE = 4  # quadwords per bone in VU1 memory

VIF_STCYCL = 0x01000101
VIF_MSCNT = 0x17000000
VIF_UNPACK_V4_32 = 0x6C000000
VIF_UNPACK_V4_16 = 0x6D000000
VIF_TOP_RELATIVE = 0x8000

PRIM_STRIP = 4
PRIM_TEXTURE = 1 << 4
PRIM_ALPHA = 1 << 6
PRIM_CONTEXT_2 = 1 << 9
REGS_ST_XYZF = 0x52
REGS_XYZ = 0x5


def edges(triangle):
    a, b, c = triangle
    return (a, b), (b, c), (c, a)


def neighbour_map(triangles):
    neighbours = {}
    for index, triangle in enumerate(triangles):
        for edge in edges(triangle):
            neighbours.setdefault(frozenset(edge), []).append(index)
    return neighbours


def grow_strip(triangles, neighbours, free, start, rotation):
    """The longest strip through a triangle, extended by both ends. Returns its vertices and its triangles."""
    corners = triangles[start]
    strip = [corners[(rotation + i) % 3] for i in range(3)]
    used = [start]
    for _ in range(2):
        while True:
            options = [i for i in neighbours[frozenset(strip[-2:])] if i in free and i not in used]
            if not options:
                break
            used.append(options[0])
            strip.append(next(v for v in triangles[options[0]] if v not in strip[-2:]))
        strip.reverse()
        used.reverse()
    return strip, used


def make_strips(triangles):
    neighbours = neighbour_map(triangles)
    free = set(range(len(triangles)))
    strips = []

    def free_neighbours(index):
        return sum(1 for edge in edges(triangles[index]) for i in neighbours[frozenset(edge)] if i in free and i != index)

    while free:
        start = min(free, key=lambda i: (free_neighbours(i), i))  # lonely triangles first
        candidates = [grow_strip(triangles, neighbours, free, start, r) for r in range(3)]
        strip, used = max(candidates, key=lambda candidate: len(candidate[1]))
        free -= set(used)
        strips.append((strip, [triangles[i] for i in used]))
    return strips


def winding(triangle, a, b):
    """1 when the triangle goes from a to b, -1 when it goes from b to a."""
    return 1 if triangle[(triangle.index(a) + 1) % 3] == b else -1


def make_batches(triangles):
    """Lists of (vertex, winding). A winding of 0 only moves the strip: it draws nothing."""
    batches = [[]]
    for strip, used in make_strips(triangles):
        start = 0
        while start < len(strip) - 2:
            room = BATCH_VERTICES - len(batches[-1])
            remaining = len(strip) - start
            if room < 3 or (room < 5 and remaining > room):
                batches.append([])
                room = BATCH_VERTICES
            count = min(room, remaining)
            for i in range(start, start + count):
                turn = winding(used[i - 2], strip[i - 2], strip[i - 1]) if i >= start + 2 else 0
                batches[-1].append((strip[i], turn))
            start += count - 2
    return batches


def gif_tag(count, last, prim, registers, register_count):
    return struct.pack("<QQ", count | last << 15 | 1 << 46 | prim << 47 | register_count << 60, registers)


def fixed(value):
    number = round(value * FIXED_POINT)
    if not -32768 <= number <= 32767:
        raise ValueError(f"{value} does not fit in 4.12 fixed point")
    return number


def pack_vertex(vertex, turn):
    x, y, z, nx, ny, nz, u, v, shade, bone_a, bone_b, weight = vertex
    position = [fixed(x), fixed(y), fixed(z), turn * 32767]
    normal = [fixed(nx), fixed(ny), fixed(nz), fixed(weight)]
    mapping = [fixed(u), fixed(v), fixed(shade), 0]
    bones = [bone_a * BONE_STRIDE, bone_b * BONE_STRIDE, 0, 0]
    return struct.pack("<16h", *position, *normal, *mapping, *bones)


def pack_batch(vertices, batch, opening):
    count = len(batch)
    tags = (
        gif_tag(count, 0, PRIM_STRIP | PRIM_TEXTURE, REGS_ST_XYZF, 2)  # colour
        + gif_tag(count, 0, PRIM_STRIP | PRIM_TEXTURE | PRIM_ALPHA | PRIM_CONTEXT_2, REGS_ST_XYZF, 2)  # light
        + gif_tag(count, 1, PRIM_STRIP, REGS_XYZ, 1)  # outline
        + gif_tag(count, 1, PRIM_STRIP | PRIM_ALPHA, REGS_XYZ, 1)  # shadow
    )
    rows = 4 * count
    return b"".join(
        [
            struct.pack("<4I", opening, 0, VIF_STCYCL, VIF_UNPACK_V4_32 | 4 << 16 | VIF_TOP_RELATIVE),
            tags,
            struct.pack("<4I", 0, 0, 0, VIF_UNPACK_V4_16 | (rows & 255) << 16 | 4 | VIF_TOP_RELATIVE),
            *(pack_vertex(vertices[index], turn) for index, turn in batch),
        ]
    )


def build_stream(vertices, triangles):
    triangles = [tuple(t) for t in triangles if len(set(t)) == 3]
    stream = b""
    opening = 0
    for batch in make_batches(triangles):
        stream += pack_batch(vertices, batch, opening)
        opening = VIF_MSCNT  # each batch starts by running the one before
    return stream + struct.pack("<4I", VIF_MSCNT, 0, 0, 0), len(triangles)


def write_mesh(path, vertices, triangles):
    stream, count = build_stream(vertices, triangles)
    with open(path, "wb") as file:
        file.write(struct.pack("<4s3I", MAGIC, len(stream) // 16, count, 0) + stream)
    return count


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    with open(sys.argv[1], encoding="utf-8") as file:
        model = json.load(file)
    print(write_mesh(sys.argv[2], model["vertices"], model["triangles"]), "triangles")


if __name__ == "__main__":
    main()
