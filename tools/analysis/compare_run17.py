#!/usr/bin/env python3
"""Compare extracted RUN0017 capture directories."""
import argparse
import csv
from hashlib import sha256
from pathlib import Path
from statistics import median
import struct
import sys


TIMING = {
    "TIMING.CSV": (("case", "flag", "crtc"), ("result",)),
    "FILL.CSV": (("crtc", "pixels"), ("first_word", "last_word")),
    "RASTER.CSV": (("file",), ()),
}
RASTER = {
    "SPAN565.BIN": "H", "SPAN32.BIN": "I", "FLATTRI.BIN": "I", "ZTRI.BIN": "I",
    "GOURAUD.BIN": "I", "PAL565.BIN": "I", "DEPTH.BIN": "H",
}


def read_csv(path):
    with path.open(newline="", encoding="ascii") as stream:
        return list(csv.DictReader(stream))


def rows(left, right, name):
    a, b = read_csv(left / name), read_csv(right / name)
    if not a or len(a) != len(b) or a[0].keys() != b[0].keys():
        raise ValueError(f"{name}: incompatible or empty captures")
    return list(zip(a, b))


def compare_seed(pairs):
    mismatches = 0
    for field in pairs[0][0]:
        differs = [(n, a[field], b[field]) for n, (a, b) in enumerate(pairs)
                   if a[field] != b[field]]
        print(f"SEED {field}: {len(differs)} raw differences, first {differs[:8]}")
        if field == "seg":
            # Low bank selectors are saved context. Compare observable seed fields.
            differs = [row for row in differs if (int(row[1], 16) ^ int(row[2], 16)) & ~0x7777]
        mismatches += len(differs)
    return mismatches


def compare_timing(name, pairs, keys, values):
    mismatches = 0
    deltas = []
    for a, b in pairs:
        if any(a[k] != b[k] for k in keys):
            raise ValueError(f"{name}: case mismatch at {tuple(a[k] for k in keys)}")
        observed = int(a["cycles"]), int(b["cycles"])
        deltas.append(observed[1] - observed[0])
        mismatches += sum(a[k] != b[k] for k in values)
        print(name, *(a[k] for k in keys), *observed, *(f"{k}={a[k]}/{b[k]}" for k in values))
    print(f"{name}: median cycle delta {median(deltas)}, {mismatches} result differences")
    return mismatches


def compare_raster(reference, candidate, name, layout):
    a, b = (reference / name).read_bytes(), (candidate / name).read_bytes()
    if len(a) != len(b):
        raise ValueError(f"{name}: capture sizes differ")
    words = [(n, left[0], right[0])
             for n, (left, right) in enumerate(zip(struct.iter_unpack(">" + layout, a),
                                                  struct.iter_unpack(">" + layout, b)))
             if left != right]
    print(name, f"{len(words)} changed words", sha256(a).hexdigest(), sha256(b).hexdigest())
    for word in words[:32]:
        print(" ", word)
    return len(words)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--raster", action="store_true", help="also read separately supplied raster dumps")
    parser.add_argument("--check", action="store_true", help="fail on output differences; report cycle differences")
    args = parser.parse_args()
    try:
        differences = compare_seed(rows(args.reference, args.candidate, "SEED.CSV"))
        for name, (keys, values) in TIMING.items():
            differences += compare_timing(name, rows(args.reference, args.candidate, name), keys, values)
        if args.raster:
            for name, layout in RASTER.items():
                differences += compare_raster(args.reference, args.candidate, name, layout)
    except (OSError, ValueError, KeyError, struct.error) as error:
        parser.exit(2, f"{error}\n")
    return int(args.check and differences > 0)


if __name__ == "__main__":
    sys.exit(main())
