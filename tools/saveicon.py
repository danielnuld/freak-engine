#!/usr/bin/env python3
"""The two files every PS2 save needs so that the console's browser can show it: icon.sys and a still 3D icon.

There is no command line: import write_icon and write_icon_sys from the script that builds the game's assets.
"""
import struct

TEXTURE_SIZE = 128
ICON_SYS_SIZE = 964
FIXED_POINT = 4096
OPAQUE = 0x8000


def fixed(value):
    return round(value * FIXED_POINT)


def pack_vertex(position, normal, mapping):
    """In the browser Y points down and the front looks towards -Z, so both axes are turned round."""
    x, y, z = position
    nx, ny, nz = normal
    u, v = mapping
    numbers = [fixed(x), fixed(-y), fixed(-z), 1024, fixed(nx), fixed(-ny), fixed(-nz), 0, fixed(u), fixed(v)]
    return struct.pack("<10h4B", *numbers, 128, 128, 128, 128)


def write_icon(path, triangles, pixels):
    """triangles: lists of three (position, normal, (u, v)). About 5 units tall, standing on y = 0, looks right.
    pixels: 128 x 128 colours (r, g, b) up to 255, row by row."""
    if len(pixels) != TEXTURE_SIZE**2:
        raise ValueError("the texture of an icon is always 128 x 128")
    header = struct.pack("<IIIfI", 0x10000, 1, 7, 1.0, len(triangles) * 3)
    body = b"".join(pack_vertex(*vertex) for triangle in triangles for vertex in triangle)
    one_still_frame = struct.pack("<IIfII", 1, 1, 1.0, 0, 1) + struct.pack("<IIff", 0, 1, 0.0, 1.0)
    colors = [r >> 3 | g >> 3 << 5 | b >> 3 << 10 | OPAQUE for r, g, b in pixels]
    with open(path, "wb") as file:
        file.write(header + body + one_still_frame + struct.pack(f"<{len(colors)}H", *colors))


def full_width(text):
    """The browser only draws the wide letters of Shift JIS."""
    return "".join("\u3000" if letter == " " else chr(ord(letter) + 0xFEE0) for letter in text).encode("shift_jis")


def write_icon_sys(path, title, icon_name, corners):
    """title: one or two lines of plain ASCII, 16 letters each. corners: four (r, g, b), the background of the save."""
    lines = [full_width(line) for line in title.split("\n")]
    text = b"".join(lines)
    if len(lines) > 2 or len(text) > 66:
        raise ValueError("the title does not fit")
    data = b"PS2D" + struct.pack("<HHII", 0, len(lines[0]), 0, 0x50)
    data += b"".join(struct.pack("<4i", *(value // 2 for value in corner), 0) for corner in corners)
    light_directions = ((0.5, 0.5, 0.5), (-0.5, -0.4, 0.3), (0.0, -0.6, -0.6))
    light_colors = ((0.75, 0.75, 0.75), (0.35, 0.35, 0.35), (0.2, 0.2, 0.2))
    ambient = ((0.72, 0.72, 0.72),)
    data += b"".join(struct.pack("<4f", *row, 0) for row in light_directions + light_colors + ambient)
    data += text.ljust(68, b"\0") + icon_name.encode().ljust(64, b"\0") * 3  # shown, copying and deleting
    with open(path, "wb") as file:
        file.write(data.ljust(ICON_SYS_SIZE, b"\0"))
