import argparse
from collections import Counter, defaultdict
from pathlib import Path
import struct

parser = argparse.ArgumentParser(description="Summarize MiniGL texture and lightmap upload records.")
parser.add_argument("trace", type=Path)
args = parser.parse_args()
rows = list(struct.iter_unpack("<16I", args.trace.read_bytes()))
uploads_by_frame = defaultdict(list)
for row in rows:
    if row[0] in (1, 2):
        uploads_by_frame[row[1]].append(row)

print("Records by type", dict(Counter(r[0] for r in rows)))
print("Extensions", [(r[1], r[2], struct.pack("<13I", *r[3:]).split(b"\0")[0].decode())
                     for r in rows if r[0] == 4])
print("Gamma uploads", [(r[1], r[2], hex(r[3]), r[4]) for r in rows if r[0] == 5])
print("Frame range", rows[0][1], rows[-1][1])

for frame, uploads in uploads_by_frame.items():
    atlas = [r for r in uploads if r[0] == 1 and not r[4] and r[8:10] == (128, 128)]
    if len(uploads) < 15 and not atlas:
        continue
    print(f"Frame {frame}, {len(uploads)} uploads, {len(atlas)} candidate atlas uploads")
    for pc, group in sorted({pc: [r for r in atlas if r[-1] == pc] for pc in {r[-1] for r in atlas}}.items()):
        sample = [(r[2], hex(r[12]), round(r[13] / r[14], 2) if r[14] else 0) for r in group]
        print(f"  {pc:#x}, {len(group)} atlases: {sample[:20]}")
    print("  Blend states", next((r[2:8] for r in rows if r[0] == 3 and r[1] > frame), ()))
