#!/usr/bin/env python3
"""The tools, checked by decoding what they write."""
import math
import os
import random
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tools"))
import skinmesh  # noqa: E402
import soundbank  # noqa: E402
import texture  # noqa: E402


def decode_adpcm(data):
    out, before, earlier = [], 0, 0
    for at in range(0, len(data), 16):
        shift, (first, second) = data[at] & 15, soundbank.FILTERS[data[at] >> 4]
        if data[at + 1] == 7:
            break
        for byte in data[at + 2 : at + 16]:
            for nibble in (byte & 15, byte >> 4):
                value = (nibble - 16 if nibble > 7 else nibble) << (12 - shift)
                value = max(-32768, min(32767, value + ((before * first + earlier * second + 32) >> 6)))
                out.append(value)
                earlier, before = before, value
    return out


def test_adpcm():
    source = [int(20000 * math.sin(i * 0.11) * math.exp(-i / 4000)) for i in range(5000)]
    for loops in (False, True):
        decoded = decode_adpcm(soundbank.encode(source, loops))
        noise = sum((a - b) ** 2 for a, b in zip(source, decoded))
        ratio = 10 * math.log10(sum(a * a for a in source) / noise)
        # The first block of a loop cannot predict, so it is noisier.
        assert ratio > (30 if loops else 35), f"loops={loops}: {ratio:.1f} dB"
    flags = soundbank.encode(source, True)[1::16]
    used = len(source) // soundbank.BLOCK
    assert flags[0] == 6 and flags[used - 1] == 3 and set(flags[1 : used - 1]) == {2}


def decode_stream(stream):
    """Triangles as frozen lists of positions, rotated to start with the lowest, so that winding counts."""
    triangles, at = [], 0
    while len(stream) - at > 16:
        count = struct.unpack_from("<Q", stream, at + 16)[0] & 0x7FFF
        assert 3 <= count <= skinmesh.BATCH_VERTICES
        at += 16 + 64 + 16
        rows = [struct.unpack_from("<16h", stream, at + 32 * i) for i in range(count)]
        at += 32 * count
        for i in range(2, count):
            turn = rows[i][3]
            if turn:
                corners = [rows[i - 2][:3], rows[i - 1][:3], rows[i][:3]]
                triangles.append(canonical(corners if turn > 0 else [corners[1], corners[0], corners[2]]))
    return triangles


def canonical(corners):
    start = corners.index(min(corners))
    return tuple(corners[start:] + corners[:start])


def test_skinmesh():
    """A bumpy 20 x 12 sheet with shuffled triangles comes back complete, once each and turning the same way."""
    noise = random.Random(3)
    vertices = [
        [x * 0.1, noise.random(), y * 0.1, 0, 1, 0, x / 20, y / 12, 0, 0, 1, 0.5] for y in range(13) for x in range(21)
    ]
    triangles = []
    for y in range(12):
        for x in range(20):
            a = y * 21 + x
            triangles += [(a, a + 21, a + 1), (a + 1, a + 21, a + 22)]
    noise.shuffle(triangles)
    stream, count = skinmesh.build_stream(vertices, triangles)
    expected = [canonical([tuple(skinmesh.fixed(v) for v in vertices[i][:3]) for i in t]) for t in triangles]
    assert count == len(triangles) and len(stream) % 16 == 0
    assert sorted(decode_stream(stream)) == sorted(expected)


def test_texture(folder="/tmp"):
    path = os.path.join(folder, "freak_test.tex")
    palette = [(i, 0, 0, 255) for i in range(256)]
    texture.write_texture(path, [[7] * 256, [9] * 64], palette, 16, 16)
    with open(path, "rb") as file:
        data = file.read()
    os.remove(path)
    magic, width, height, bits, mips, palette_at, pixels_at, _ = struct.unpack_from("<4s4i2If", data)
    assert (magic, width, height, bits, mips) == (b"FKTX", 16, 16, 8, 1)
    assert palette_at % 64 == pixels_at % 64 == 0 and len(data) == pixels_at + 256 + 64
    assert data[palette_at + 8 * 4] == 16 and data[palette_at + 3] == 128


if __name__ == "__main__":
    test_adpcm()
    test_skinmesh()
    test_texture()
    print("tools: adpcm, skinned meshes and textures read back right")
