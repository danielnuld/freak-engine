#!/usr/bin/env python3
"""Turns an image into a paletted texture for fk_texture_from (needs Pillow).

    texture.py image.png image.tex [--bits 4|8] [--mips 0..3] [--texels-per-metre N]

Width and height must be powers of two. Import write_texture to use it from another converter; that part needs nothing.
"""
import argparse
import struct

MAGIC = b"FKTX"
HEADER_SIZE = 64


def console_alpha(alpha):
    """The GS takes 128 as opaque."""
    return (alpha * 128 + 127) // 255


def csm1_order(palette):
    """The GS reads a 256-colour palette with the two middle groups of every 32 colours swapped."""
    ordered = []
    for start in range(0, 256, 32):
        block = palette[start : start + 32]
        ordered += block[0:8] + block[16:24] + block[8:16] + block[24:32]
    return ordered


def pack_indices(indices, bits):
    if bits == 8:
        return bytes(indices)
    return bytes(low | high << 4 for low, high in zip(indices[::2], indices[1::2]))


def write_texture(path, levels, palette, width, height, bits=8, texels_per_metre=0.0):
    """levels: lists of palette indices, full size first and then each half. palette: (r, g, b, a) up to 255."""
    size = 1 << bits
    colors = [(r, g, b, console_alpha(a)) for r, g, b, a in palette] + [(0, 0, 0, 0)] * (size - len(palette))
    colors = csm1_order(colors) if bits == 8 else colors
    palette_bytes = b"".join(bytes(color) for color in colors)
    pixels_at = HEADER_SIZE + (len(palette_bytes) + 63 & ~63)
    header = struct.pack(
        "<4s4i2If", MAGIC, width, height, bits, len(levels) - 1, HEADER_SIZE, pixels_at, texels_per_metre
    )
    with open(path, "wb") as file:
        file.write(header.ljust(HEADER_SIZE, b"\0") + palette_bytes.ljust(pixels_at - HEADER_SIZE, b"\0"))
        for level in levels:
            file.write(pack_indices(level, bits))


def convert(arguments):
    from PIL import Image

    image = Image.open(arguments.image).convert("RGBA")
    width, height = image.size
    if width & width - 1 or height & height - 1:
        raise SystemExit(f"{width}x{height}: both sides must be powers of two")
    colors = 1 << arguments.bits
    indexed = image.quantize(colors, method=Image.Quantize.FASTOCTREE)
    flat = indexed.getpalette("RGBA")
    palette = [tuple(flat[i : i + 4]) for i in range(0, len(flat), 4)][:colors]
    levels = [list(indexed.getdata())]
    for level in range(1, arguments.mips + 1):
        reduced = image.resize((width >> level, height >> level), Image.Resampling.BOX)
        levels.append([nearest_color(pixel, palette) for pixel in reduced.getdata()])
    write_texture(arguments.output, levels, palette, width, height, arguments.bits, arguments.texels_per_metre)


def nearest_color(pixel, palette):
    return min(range(len(palette)), key=lambda i: sum((a - b) ** 2 for a, b in zip(pixel, palette[i])))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("image")
    parser.add_argument("output")
    parser.add_argument("--bits", type=int, choices=(4, 8), default=8)
    parser.add_argument("--mips", type=int, choices=range(4), default=0)
    parser.add_argument("--texels-per-metre", type=float, default=0.0)
    convert(parser.parse_args())


if __name__ == "__main__":
    main()
