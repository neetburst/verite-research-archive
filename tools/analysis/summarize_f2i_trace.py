#!/usr/bin/env python3
"""Summarize F2I trace records (PC hex, operand hex, scale, result hex, status)."""
import argparse
from collections import Counter
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    args = parser.parse_args()
    sites, scales, zero, statuses = Counter(), Counter(), Counter(), Counter()
    with args.trace.open(encoding="ascii") as stream:
        for line_num, line in enumerate(stream, start=1):
            try:
                pc, operand, shift, result, rc = line.split()
                int(operand, 16)
                site, scale, result, status = int(pc, 16), int(shift), int(result, 16), int(rc)
            except ValueError:
                parser.error(f"unexpected record at line {line_num}")
            sites[site] += 1
            scales[scale] += 1
            zero[scale] += result == 0
            statuses[status] += 1
    print(f"Records: {sum(sites.values()):,}")
    print("Sites:", ", ".join(f"{key:06X}={count:,}" for key, count in sorted(sites.items())))
    print("Scale     Count      Zero")
    for scale, count in sorted(scales.items()):
        print(f"{scale:5} {count:9,} {zero[scale]:9,}")
    print("Status counts:", dict(sorted(statuses.items())))


if __name__ == "__main__":
    main()
