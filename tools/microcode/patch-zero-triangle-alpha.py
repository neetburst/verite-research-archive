import argparse
import hashlib
import struct
from pathlib import Path


ORIGINAL_SHA256 = "ab1b6a8f18afe3cf10695c00edb62fc15ead079bbd0e1e047a35f2896cdc06b8"
TEXT_BASE = 0x8000
TEXT_OFFSET = 0x800
SHIM = 0x11800
SCRATCH = 0x0B900
HOOKS = (0x0ADD8, 0x0CFEC)
RETURN = 0x6F0000FE
TRIANGLE = 0xFE8CF000


def instr(op, d=0, s2=0, s1=0):
    return int.from_bytes(bytes((op, d, s2, s1)), "big")


def immediate(op, d, value):
    return (op << 24) | (d << 16) | value


def jump(pc):
    return 0x6C000000 | (pc // 4)


def build_shim():
    # r253 is unused inside the original module. The module entry already
    # saves the incoming r252/r253 pair and restores it at module exit.
    # Preserve r240-r243 around the guard, including the TRI source pair.
    base, value, compare, is_panel, scratch = 240, 241, 242, 243, 253
    words = []
    labels = {}
    branches = []

    def emit(*values):
        words.extend(values)

    def mark(name):
        labels[name] = len(words)

    def branch(op, reg, label):
        branches.append((len(words), op, reg, label))
        emit(0, 0)

    def load_constant(reg, constant):
        low = constant & 0xFFFF
        emit(immediate(0x77, reg, constant >> 16))
        if low & 0xff00:
            emit(instr(0x4B, reg, reg, low >> 8))
        if low & 0xff:
            emit(instr(0x00, reg, reg, low & 0xff))

    def read_pixel(index):
        emit(instr(0x72, value, index * 2, base))

    def restore_temporaries():
        emit(instr(0x74, 240, 0, scratch), instr(0x74, 242, 1, scratch), 0, 0)

    def equal_register(index, expected, otherwise="ordinary"):
        read_pixel(index)
        load_constant(compare, expected)
        emit(instr(0x11, value, value, compare))
        branch(0x61, value, otherwise)

    emit(immediate(0x76, scratch, SCRATCH))
    emit(instr(0x7C, 0, 240, scratch), instr(0x7C, 1, 242, scratch))

    # Verify DrawCtl via its documented readback register at 0xFFE00C18.
    load_constant(base, 0xFFE00C00)
    emit(instr(0x72, value, 6, base))
    load_constant(base, 0xFFE00800)
    emit(immediate(0x76, compare, 0x0FFB), instr(0x11, compare, value, compare))
    branch(0x60, compare, "untextured")
    emit(immediate(0x76, compare, 0x00EB), instr(0x11, compare, value, compare))
    branch(0x61, compare, "ordinary")

    # Keyed RGB565 modulation with a blue key and zero diffuse alpha.
    equal_register(1, 0x00020834)
    equal_register(23, 0x001F001F)
    equal_register(26, 0xFFFFFFFF)
    read_pixel(19)
    emit(immediate(0x76, is_panel, 1), 0)
    emit(instr(0x47, compare, value, 24))
    branch(0x61, compare, "ordinary")
    emit(instr(0x7A, 4, value, scratch))
    branch(0x62, 0, "common")

    mark("untextured")
    emit(instr(0x10, is_panel))
    equal_register(1, 0x00020804)
    # Untextured pass enables IterA but supplies zero on both gradients.
    branch(0x61, 149, "ordinary")
    branch(0x61, 165, "ordinary")

    mark("common")
    equal_register(5, 0x0250066C)
    read_pixel(29)
    emit(0, 0, instr(0x04, value, value, 255))
    branch(0x61, value, "ordinary")
    branch(0x61, is_panel, "panel")
    branch(0x61, 133, "ordinary")

    # Load the documented 16.16 Triangle Engine alpha start register.
    # Restore the original zero after the TRI command has latched its state.
    emit(immediate(0x77, 133, 0x00FF))
    restore_temporaries()
    emit(TRIANGLE, instr(0x10, 133), RETURN, 0)

    mark("panel")
    # Non-iterated panel alpha comes from FGColor. Retain the original RGB
    # and restore the packed foreground value after issuing the triangle.
    emit(instr(0x72, value, 4, scratch), immediate(0x77, compare, 0xFF00), 0)
    emit(instr(0x15, value, value, compare), instr(0x4F, 0, value, 19))
    restore_temporaries()
    emit(TRIANGLE)
    emit(instr(0x72, value, 4, scratch), 0, 0, instr(0x4F, 0, value, 19))
    emit(instr(0x72, value, 1, scratch), 0, RETURN, 0)

    mark("ordinary")
    restore_temporaries()
    emit(RETURN, TRIANGLE)

    for location, op, register, target in branches:
        displacement = labels[target] - location - 1
        assert -32768 <= displacement < 32768
        words[location] = (op << 24) | ((displacement & 0xFFFF) << 8) | register
    return struct.pack(f">{len(words)}I", *words)


def offset(pc):
    return TEXT_OFFSET + pc - TEXT_BASE


def patch(origin, output):
    binary = bytearray(origin.read_bytes())
    digest = hashlib.sha256(binary).hexdigest()
    if digest != ORIGINAL_SHA256:
        raise ValueError(f"Expected original 3.0b5 v20003df.uc, got SHA-256 {digest}")
    shim = build_shim()
    address = offset(SHIM)
    data = offset(SCRATCH)
    assert binary[address:address + len(shim)] == bytes(len(shim))
    assert binary[data:data + 20] == bytes(20)
    binary[address:address + len(shim)] = shim
    for hook in HOOKS:
        address = offset(hook)
        assert struct.unpack_from(">II", binary, address) == (RETURN, TRIANGLE)
        struct.pack_into(">II", binary, address, jump(SHIM), 0)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(binary)
    print(f"{output.name} {hashlib.sha256(binary).hexdigest()} ({len(shim)} byte shim)")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Work around zero triangle alpha in two keyed draw states in 3.0 beta 5.")
    parser.add_argument("original", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    patch(args.original, args.output)
