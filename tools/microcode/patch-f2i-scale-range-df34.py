import argparse
import hashlib
import struct
from pathlib import Path


ORIGINAL_SHA256 = "ab1b6a8f18afe3cf10695c00edb62fc15ead079bbd0e1e047a35f2896cdc06b8"
SHIM = 0x11800
Q_CONVERSION = 0x0DF34
TEMP = 253
SCALE = 184
VERTICES = ((214, 65), (215, 81), (216, 97))


def instruction(opcode, destination, source, operand):
    return int.from_bytes(bytes((opcode, destination, source, operand)), "big")


def branch(pc, opcode, source, target):
    displacement = (target - pc - 4) // 4
    return opcode << 24 | (displacement & 0xFFFF) << 8 | source


def jump(target):
    return 0x6C000000 | target // 4


def offset(pc):
    return pc - 0x8000 + 0x800


def patch(original, output):
    binary = bytearray(original.read_bytes())
    digest = hashlib.sha256(binary).hexdigest()
    if digest != ORIGINAL_SHA256:
        raise ValueError(f"Expected original 3.0b5 V20003DF.UC, got SHA-256 {digest}")

    original_words = [instruction(0x1F, dst, src, SCALE) for dst, src in VERTICES]
    where = offset(Q_CONVERSION)
    if struct.unpack_from(">3I", binary, where) != tuple(original_words):
        raise ValueError("Unexpected perspective conversion instructions")

    # For 31 <= scale <= 60, increase the IEEE-754 exponent by scale - 30
    # and convert with the supported immediate scale 30. The fixed-point
    # value is unchanged for the positive normal reciprocal depths of this
    # triangle setup routine. Zero and subnormal inputs still convert to zero.
    # Leave all other scales on the original path.
    resume = Q_CONVERSION + 12
    fallback = SHIM + 14 * 4
    words = [
        branch(SHIM, 0x65, TEMP, fallback),
        0,
        instruction(0x01, VERTICES[0][0], TEMP, 30),
        branch(SHIM + 12, 0x64, VERTICES[0][0], fallback),
        0,
        instruction(0x45, TEMP, TEMP, 23),
    ]
    for dst, src in VERTICES:
        words.extend((instruction(0x10, dst, src, TEMP), instruction(0x0F, dst, dst, 30)))
    words.extend((jump(resume), 0))
    if len(words) * 4 != fallback - SHIM:
        raise ValueError("Unexpected shim length")
    words.extend((*original_words, jump(resume), 0))

    shim = struct.pack(f">{len(words)}I", *words)
    address = offset(SHIM)
    if any(binary[address:address + len(shim)]):
        raise ValueError("Microcode shim space is occupied")
    binary[address:address + len(shim)] = shim
    struct.pack_into(">2I", binary, where, jump(SHIM), instruction(0x01, TEMP, SCALE, 30))
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(binary)
    print(f"{output.name} {hashlib.sha256(binary).hexdigest()}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Work around the F2I scale-range bug at PC 0xDF34 in 3.0 beta 5.")
    parser.add_argument("original", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    patch(args.original, args.output)
