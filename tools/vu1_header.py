#!/usr/bin/env python3
"""Takes the .vutext section of an object made by dvp-as and writes it as a C array."""
import struct
import sys

SECTION_HEADER = "<10I"
PADDING = (0x8000033C, 0x2FF)  # one empty instruction pair
MAX_WORDS = 512 * 4  # VU1 has 16 KB of program memory; one VIF upload carries half of it at most


def read_section(data, wanted):
    table, count, names = struct.unpack_from("<I", data, 32)[0], *struct.unpack_from("<HH", data, 48)
    headers = [struct.unpack_from(SECTION_HEADER, data, table + 40 * i) for i in range(count)]
    names_at = headers[names][4]
    for header in headers:
        if data[names_at + header[0] :].startswith(wanted + b"\0"):
            offset, size = header[4], header[5]
            return struct.unpack_from(f"<{size // 4}I", data, offset)
    sys.exit(f"section {wanted.decode()} not found")


def main():
    source, output = sys.argv[1:]
    with open(source, "rb") as file:
        words = read_section(file.read(), b".vutext")
    if len(words) // 2 % 2:
        words += PADDING
    if len(words) > MAX_WORDS:
        sys.exit("the program does not fit")
    rows = [", ".join(f"0x{word:08x}" for word in words[i : i + 8]) for i in range(0, len(words), 8)]
    with open(output, "w", encoding="utf-8", newline="\n") as file:
        file.write("/* made by tools/assemble_vu1.sh from skin.vsm */\n")
        file.write(f"#define SKIN_PROGRAM_SIZE {len(words) // 2}\n")
        file.write("/* clang-format off */\nstatic const u32 skin_program[] __attribute__((aligned(16))) = {\n    ")
        file.write(",\n    ".join(rows) + "\n};\n/* clang-format on */\n")
    print(len(words) // 2, "instruction pairs")


if __name__ == "__main__":
    main()
