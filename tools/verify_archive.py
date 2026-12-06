#!/usr/bin/env python3
"""Verify the report, reference, measurement and tool file manifest."""
import csv
from hashlib import sha256
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parent.parent


def main():
    manifest = ROOT / "SHA256SUMS"
    seen = set()
    for line in manifest.read_text(encoding="utf-8").splitlines():
        expected, relative = line.split("  ", 1)
        path = (ROOT / relative).resolve()
        if not path.is_relative_to(ROOT) or relative in seen:
            raise SystemExit(f"Invalid manifest location {relative}")
        if sha256(path.read_bytes()).hexdigest() != expected:
            raise SystemExit(f"Checksum mismatch: {relative}")
        seen.add(relative)
    patents = ROOT / "references/patents"
    with (patents / "publications.csv").open(newline="", encoding="utf-8-sig") as file:
        records = {row["Local PDF"]: row for row in csv.DictReader(file) if row["Local PDF"]}
    actual = {pdf.relative_to(patents).as_posix() for pdf in (patents / "pdf").glob("*.pdf")}
    if actual != records.keys():
        raise SystemExit("Patent register differs from the PDF inventory")
    for relative, row in records.items():
        contents = (patents / relative).read_bytes()
        if len(contents) != int(row["Bytes"]) or sha256(contents).hexdigest() != row["SHA-256"]:
            raise SystemExit(f"Patent publisher checksum mismatch: {relative}")
    print(f"Verified {len(seen)} archived files and {len(records)} published patent PDFs.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
