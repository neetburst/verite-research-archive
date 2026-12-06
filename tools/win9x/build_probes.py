#!/usr/bin/env python3
"""Build the Win9x DirectDraw probes and clock helper with i686 MinGW."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--cc", default="i686-w64-mingw32-gcc")
    args = parser.parse_args()
    compiler = shutil.which(args.cc)
    if not compiler:
        parser.error("an i686 MinGW compiler is required")
    root = Path(__file__).resolve().parent
    args.output.mkdir(exist_ok=True, parents=True)
    environment = os.environ.copy()
    environment["PATH"] = str(Path(compiler).parent) + os.pathsep + environment.get("PATH", "")
    target = subprocess.check_output([compiler, "-dumpmachine"], env=environment, text=True).strip()
    if not target.startswith("i686") or "mingw" not in target:
        parser.error(f"expected a 32-bit MinGW target, got {target}")
    flags = ["-Os", "-march=i486", "-fno-stack-protector", "-fno-ident", "-nostdlib",
             "-Wl,--major-os-version,4,--minor-os-version,0,--major-subsystem-version,4,--minor-subsystem-version,0"]
    for name in ("dxmode", "dxprobe"):
        subprocess.run([compiler, *flags, "-Wl,-e,_entry", str(root / f"{name}.c"),
                        "-o", str(args.output / f"{name}.exe"),
                        "-lddraw", "-ldxguid", "-lole32", "-luser32", "-lkernel32"],
                       env=environment, check=True)
    subprocess.run([compiler, *flags, "-Wl,-e,_mainCRTStartup", "-mwindows",
                    str(root.parent / "rvux/rdvclk_win95.c"), "-o", str(args.output / "rdvclk.exe"),
                    "-lkernel32", "-luser32"], env=environment, check=True)


if __name__ == "__main__":
    main()
