import argparse
import re
import struct
import subprocess
from pathlib import Path


parser = argparse.ArgumentParser(description="Inspect source-labeled RISC words in a supplied ELF .UC image.")
parser.add_argument("image", type=Path)
parser.add_argument("--decode", type=Path, required=True, help="RVUX src/risc/decode.c from the desired checkout")
parser.add_argument("--objdump", default="objdump")
parser.add_argument("--range", nargs=2, type=lambda s: int(s, 0), metavar=("START", "END"))
parser.add_argument("--find", type=lambda s: int(s, 0))
parser.add_argument("--mask", type=lambda s: int(s, 0), default=0xffffffff)
args = parser.parse_args()
if args.range and args.find is not None:
    parser.error("choose either --range or --find")
UC = args.image
OBJDUMP = args.objdump
NAMES = {
    int(op, 16): (name, fmt)
    for op, name, fmt in re.findall(
        r'\[(0x[0-9a-f]+)\] = \{"([^"]+)", \w+, (\w+)', args.decode.read_text(encoding="utf-8")
    )
}
blob = UC.read_bytes()
symbols = {}
table = subprocess.check_output([OBJDUMP, "-t", UC], text=True)
for address, name in re.findall(r"^([0-9a-f]{8}).*?\.text\s+[0-9a-f]{8}\s+(\S+)$", table, re.M):
    symbols.setdefault(int(address, 16), []).append(name)


def describe(pc, word):
    op, d, s2, s1 = word.to_bytes(4, "big")
    name, fmt = NAMES.get(op, (".word", ""))
    if op in (0x4e, 0x4f):
        args = f"{s1}, " + (f"#{(d << 8) | s2:04x}" if op == 0x4e else f"r{s2}")
    elif fmt == "RDV_FMT_JUMP24":
        args = f"{word & 0x00ffffff:06x}"
        if op in (0x68, 0x6a):
            disp = int.from_bytes((word & 0xffffff).to_bytes(3, "big"), "big", signed=True)
            args += f" -> {pc + 4 + disp * 4:06x}"
    elif fmt == "RDV_FMT_IMM16":
        args = f"r{d}, #{word & 0xffff:04x}"
    elif fmt == "RDV_FMT_BRANCH16":
        disp = int.from_bytes(bytes((d, s2)), "big", signed=True)
        args = f"r{s1}, {pc + 4 + disp * 4:06x}"
    elif 0x30 <= op <= 0x4d:
        args = f"r{d}, r{s2}, #{s1:02x}"
    else:
        args = f"r{d}, r{s2}, r{s1}"
    return f"{name:<8s} {args}"


sections = subprocess.check_output([OBJDUMP, "-h", UC], text=True)
section = re.search(r"^\s*\d+\s+\.text\s+([0-9a-f]+)\s+([0-9a-f]+)\s+[0-9a-f]+\s+([0-9a-f]+)", sections, re.M | re.I)
if not section:
    parser.error("objdump did not report a .text section")
length, text_start, text_file = (int(field, 16) for field in section.groups())
text_end = text_start + length
start, end = args.range or (text_start, text_end)
if text_file + length > len(blob) or not text_start <= start <= end <= text_end or (start | end) & 3:
    parser.error("expected a complete, word-aligned range in .text")
bounds = range(start, end, 4)
query, mask = (0, 0) if args.find is None else (args.find, args.mask)

for pc in bounds:
    word, = struct.unpack_from(">I", blob, text_file + pc - text_start)
    if (word & mask) != query:
        continue
    for name in symbols.get(pc, ()):
        print(f"{name}:")
    print(f"{pc:06x} {word:08x}  {describe(pc, word)}")
