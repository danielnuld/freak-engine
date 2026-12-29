#!/usr/bin/env python3
"""Everything the example shows and plays, made from nothing: a chequered ground, a jelly figure with three bones,
three sounds and the icon of the save."""
import math
import os
import random
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools"))
from saveicon import write_icon, write_icon_sys  # noqa: E402
from skinmesh import write_mesh  # noqa: E402
from soundbank import write_bank  # noqa: E402
from texture import write_texture  # noqa: E402

RATE = 22050
SKIN_COLORS = [(255, 122, 47, 255), (255, 176, 66, 255), (28, 20, 44, 255), (255, 255, 255, 255)]
BONES, SIDES, RINGS, HEIGHT, RADIUS = 3, 16, 18, 1.8, 0.34


def make_ground(path):
    """8 m by 8 m with one metre squares, and two reduced copies."""
    size = 256
    noise = random.Random(1)
    palette = [(52 + i, 96 + i, 84 + i, 255) for i in range(32)] + [(74 + i, 128 + i, 104 + i, 255) for i in range(32)]
    square = size // 8
    full = [
        ((x // square + y // square) % 2) * 32 + 12 + noise.randrange(8)
        for y in range(size)
        for x in range(size)
    ]
    levels = [full]
    for level in (1, 2):
        step = 1 << level
        levels.append([full[y * size + x] for y in range(0, size, step) for x in range(0, size, step)])
    write_texture(path, levels, palette, size, size, texels_per_metre=size / 8)


def paint_skin():
    """128 x 128 palette indices: soft bands with two eyes on the side that looks towards +Z (u = 0.25)."""

    def color(x, y):
        for eye in (26, 38):
            distance = math.hypot(x - eye, (y - 24) * 0.8)
            if distance < 3:
                return 2
            if distance < 5.5:
                return 3
        return 1 if (y // 16) % 2 else 0

    return [color(x, y) for y in range(128) for x in range(128)]


def build_body():
    """A capsule. Its rings share their weight between the two closest bones, which are 0.6 m apart."""
    vertices, triangles = [], []
    for ring in range(RINGS + 1):
        along = ring / RINGS
        angle = math.pi * along
        y = HEIGHT / 2 - (HEIGHT / 2) * math.cos(angle)
        radius = RADIUS * math.sin(angle) ** 0.5 if 0 < ring < RINGS else 0
        position = min(max(y / (HEIGHT / BONES) - 0.5, 0), BONES - 1)
        lower = min(int(position), BONES - 2)
        for side in range(SIDES + 1):
            turn = 2 * math.pi * side / SIDES
            nx, nz = math.cos(turn) * math.sin(angle), math.sin(turn) * math.sin(angle)
            vertices.append(
                [radius * math.cos(turn), y, radius * math.sin(turn), nx, -math.cos(angle), nz]
                + [side / SIDES, 1 - along, 0, lower, lower + 1, position - lower]
            )
    row = SIDES + 1
    for ring in range(RINGS):
        for side in range(SIDES):
            a = ring * row + side
            triangles += [(a, a + row, a + 1), (a + 1, a + row, a + row + 1)]
    return vertices, triangles


def make_icon(path, vertices, triangles, skin):
    """The same figure, 4.5 units tall."""
    scale = 2.5
    corners = [([scale * value for value in v[:3]], v[3:6], v[6:8]) for v in vertices]
    write_icon(path, [[corners[i] for i in triangle] for triangle in triangles], [SKIN_COLORS[i][:3] for i in skin])


def tone(seconds, frequency, volume, decay):
    count = int(seconds * RATE)
    phase, out = 0.0, []
    for i in range(count):
        time = i / RATE
        phase += 2 * math.pi * frequency(time) / RATE
        out.append(int(32000 * volume * math.exp(-time * decay) * math.sin(phase)))
    return out


def make_tune():
    """Two bars of arpeggio. Every note fades out before the next, so the loop has no seam."""
    notes = [220, 277, 330, 440, 330, 277, 247, 294, 370, 494, 370, 294, 208, 262, 330, 415]
    length = 0.18
    out = []
    for note in notes:
        out += tone(length, lambda _, hz=note: hz, 0.5, 22)
    return out


def main():
    out = sys.argv[1]
    make_ground(os.path.join(out, "ground.tex"))
    skin = paint_skin()
    write_texture(os.path.join(out, "body.tex"), [skin], SKIN_COLORS, 128, 128)
    vertices, faces = build_body()
    triangles = write_mesh(os.path.join(out, "body.skin"), vertices, faces)
    make_icon(os.path.join(out, "jelly.icn"), vertices, faces, skin)
    write_icon_sys(os.path.join(out, "icon.sys"), "FREAK\nHELLO", "jelly.icn", [(96, 168, 214)] * 2 + [(74, 128, 104)] * 2)
    jump = tone(0.28, lambda time: 260 + 1500 * time, 0.8, 9)
    land = tone(0.16, lambda time: 150 - 400 * time, 0.9, 20)
    size = write_bank(os.path.join(out, "sounds.bin"), [(jump, RATE, False), (land, RATE, False), (make_tune(), RATE, True)])
    print(f"body: {triangles} triangles, sounds: {size // 1024} KB")


if __name__ == "__main__":
    main()
