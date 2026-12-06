#!/usr/bin/env python3
"""Build the V2200 timing and capture utility with an installed Open Watcom."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess


def build(output, compiler, linker):
    source = Path(__file__).resolve().parent
    output.mkdir(parents=True, exist_ok=True)
    objects = ("dos_bios", "pci_assign", "v2200")
    for module in objects:
        subprocess.run(
            [compiler, "-zq", "-bt=dos", "-3r", "-mf", "-w4", f"-fo={module}.obj",
             f"-i={source}", str(source / f"{module}.c")],
            cwd=output, check=True,
        )
    commands = "\n".join(("system dos4g", "option quiet,stack=32768",
                          "name V2200.EXE", *(f"file {module}.obj" for module in objects)))
    (output / "link.lnk").write_text(commands + "\n", encoding="ascii")
    subprocess.run([linker, "@link.lnk"], cwd=output, check=True)
    if not (output / "V2200.EXE").is_file() and not (output / "v2200.exe").is_file():
        raise SystemExit("Open Watcom did not produce V2200.EXE")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--compiler", default=os.environ.get("WCC386", "wcc386"))
    parser.add_argument("--linker", default=os.environ.get("WLINK", "wlink"))
    args = parser.parse_args()
    compiler, linker = shutil.which(args.compiler), shutil.which(args.linker)
    if not compiler or not linker:
        parser.error("set up Open Watcom or supply --compiler and --linker")
    build(args.output.resolve(), compiler, linker)


if __name__ == "__main__":
    main()
