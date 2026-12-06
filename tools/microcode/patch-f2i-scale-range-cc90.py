import argparse
import hashlib
from pathlib import Path
import struct


ORIGINAL = "ab1b6a8f18afe3cf10695c00edb62fc15ead079bbd0e1e047a35f2896cdc06b8"
CONVERT = 0xCC90
SHIM = 0x11800
SCALE = 182
TEMP = 253
VERTICES = ((248, 65), (222, 81), (223, 97))


def instr(op, d, s2, s1):
    return int.from_bytes(bytes((op, d, s2, s1)), "big")


def jump(target):
    return 0x6C000000 | target // 4


def offset(pc):
    return pc - 0x8000 + 0x800


def build():
    words = []
    branches = []

    def branch(op, reg):
        branches.append((len(words), op, reg))
        words.extend((0, 0))

    branch(0x65, TEMP)  # Keep the original three conversions for scale <= 30.
    words.append(instr(0x01, VERTICES[0][0], TEMP, 30))
    branch(0x64, VERTICES[0][0])  # Leave scales above 60 on the original path.
    for dst, src in VERTICES:
        # A Q value with sign clear and exponent <= 224 cannot cross the
        # infinity exponent after the maximum exponent adjustment of 30.
        words.extend((instr(0x47, dst, src, 23), instr(0x01, dst, dst, 224)))
        branch(0x64, dst)
    words.append(instr(0x45, TEMP, TEMP, 23))
    for dst, src in VERTICES:
        words.extend((instr(0x10, dst, src, TEMP), instr(0x0F, dst, dst, 30)))
    resume = CONVERT + 12
    words.extend((jump(resume), 0))

    fallback = len(words)
    original_words = tuple(instr(0x1F, dst, src, SCALE) for dst, src in VERTICES)
    words.extend((*original_words, jump(resume), 0))
    for location, op, reg in branches:
        words[location] = op << 24 | ((fallback - location - 1) & 0xFFFF) << 8 | reg
    return original_words, struct.pack(f">{len(words)}I", *words)


def patch(origin, output):
    binary = bytearray(origin.read_bytes())
    digest = hashlib.sha256(binary).hexdigest()
    if digest != ORIGINAL:
        raise ValueError(f"Expected clean 3.0 beta 5 V20003DF.UC, found {digest}")
    old, shim = build()
    start = offset(SHIM)
    where = offset(CONVERT)
    if struct.unpack_from(">3I", binary, where) != old:
        raise ValueError("Unexpected triangle reciprocal conversion")
    if binary[start:start + len(shim)] != bytes(len(shim)):
        raise ValueError("The microcode shim area is occupied")
    binary[start:start + len(shim)] = shim
    struct.pack_into(">2I", binary, where, jump(SHIM), instr(0x01, TEMP, SCALE, 30))
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(binary)
    print(f"{output.name} {hashlib.sha256(binary).hexdigest()}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Work around the F2I scale-range bug at PC 0xCC90 in 3.0 beta 5.")
    parser.add_argument("original", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    patch(args.original, args.output)
