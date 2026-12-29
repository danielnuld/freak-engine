#!/usr/bin/env python3
"""Packs WAV files (16-bit mono) into the bank fk_audio_init takes, in SPU2 ADPCM.

    soundbank.py bank.bin sounds.h step.wav hit.wav music.wav:loop

Writes the bank and a header with one constant per file (SOUND_STEP, SOUND_HIT...). Everything has to fit in the 2 MB of
the SPU2: at 22050 Hz a second takes about 12 KB. A loop repeats from its first sample and its length is rounded down to
28 samples. Import write_bank to use it from a synthesiser.
"""
import array
import os
import re
import struct
import sys
import wave

BLOCK = 28  # samples per 16-byte ADPCM block
SPU_ALIGN = 64
PEAK = 32000
FILTERS = ((0, 0), (60, 0), (115, -52), (98, -55), (122, -60))
FLAG_LAST, FLAG_REPEAT, FLAG_LOOP_START = 1, 2, 4
SILENT_END = bytes([0, 7]) + bytes(14)


def clamp(value, low, high):
    return max(low, min(high, value))


def encode_block(samples, before, earlier, coefficients, shift):
    """Returns (squared error, nibbles, last sample, one before) as the SPU2 will rebuild them."""
    gain = 12 - shift
    error, nibbles = 0, []
    for sample in samples:
        predicted = (before * coefficients[0] + earlier * coefficients[1] + 32) >> 6
        nibble = clamp((sample - predicted + (1 << gain >> 1)) >> gain, -8, 7)
        rebuilt = clamp((nibble << gain) + predicted, -32768, 32767)
        error += (rebuilt - sample) ** 2
        nibbles.append(nibble & 15)
        earlier, before = before, rebuilt
    return error, nibbles, before, earlier


def likely_shifts(samples, before, earlier, coefficients):
    """The largest shift the block's prediction error allows, and the next one down."""
    largest = 1
    for sample in samples:
        largest = max(largest, abs(sample - ((before * coefficients[0] + earlier * coefficients[1] + 32) >> 6)))
        earlier, before = before, sample
    shift = 12
    while shift > 0 and largest > 7 << (12 - shift):
        shift -= 1
    return (shift, shift - 1) if shift else (0,)


def encode(samples, loops):
    """samples: integers. The first block of a loop looks at nothing before it, so every turn is identical."""
    samples = list(samples)
    if loops:
        samples = samples[: len(samples) // BLOCK * BLOCK]
    samples += [0] * (-len(samples) % BLOCK)
    out = bytearray()
    before = earlier = 0
    last = len(samples) // BLOCK - 1
    for index in range(last + 1):
        block = samples[index * BLOCK : (index + 1) * BLOCK]
        best = None
        for number, coefficients in enumerate(FILTERS[:1] if loops and index == 0 else FILTERS):
            for shift in likely_shifts(block, before, earlier, coefficients):
                attempt = encode_block(block, before, earlier, coefficients, shift)
                if best is None or attempt[0] < best[0][0]:
                    best = attempt, number, shift
        (_, nibbles, before, earlier), number, shift = best
        flags = 0
        if loops:
            flags = FLAG_REPEAT | (FLAG_LOOP_START if index == 0 else 0) | (FLAG_LAST if index == last else 0)
        out += bytes([shift | number << 4, flags])
        out += bytes(nibbles[i] | nibbles[i + 1] << 4 for i in range(0, BLOCK, 2))
    if not loops:
        out += SILENT_END
    return bytes(out) + bytes(-len(out) % SPU_ALIGN)


def pack_sound(samples, rate, loops):
    pitch = rate * 4096 // 48000
    return struct.pack("<4sBBBBII", b"APCM", 1, 1, int(loops), 0, pitch, len(samples)) + encode(samples, loops)


def write_bank(path, sounds):
    """sounds: (samples as integers, rate, loops). Returns the bytes used in the SPU2."""
    packed = [pack_sound(*sound) for sound in sounds]
    offset = 16 * (len(sounds) + 1)
    index, body = b"", b""
    for (samples, rate, _), data in zip(sounds, packed):
        index += struct.pack("<4I", offset + len(body), len(data), len(samples) * 1000 // rate, 0)
        body += data
    with open(path, "wb") as file:
        file.write(struct.pack("<4I", len(sounds), 0, 0, 0) + index + body)
    return len(body)


def read_wav(path):
    with wave.open(path) as file:
        if file.getsampwidth() != 2 or file.getnchannels() != 1:
            sys.exit(f"{path}: it must be 16-bit mono")
        samples = array.array("h", file.readframes(file.getnframes()))
        return [clamp(sample, -PEAK, PEAK) for sample in samples], file.getframerate()


def constant_name(path):
    stem = os.path.splitext(os.path.basename(path))[0]
    return "SOUND_" + re.sub(r"\W", "_", stem).upper()


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    sounds, names = [], []
    for argument in sys.argv[3:]:
        loops = argument.endswith(":loop")
        path = argument.removesuffix(":loop")
        sounds.append((*read_wav(path), loops))
        names.append(constant_name(path))
    size = write_bank(sys.argv[1], sounds)
    with open(sys.argv[2], "w", encoding="utf-8", newline="\n") as file:
        file.write(f"/* made by soundbank.py */\nenum {{ {', '.join(names)}, SOUNDS }};\n")
    print(f"{len(sounds)} sounds, {size // 1024} KB in the SPU2")


if __name__ == "__main__":
    main()
