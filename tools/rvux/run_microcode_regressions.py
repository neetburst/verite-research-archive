#!/usr/bin/env python3
"""Run the F2I and zero-alpha regressions with generated microcode fixtures."""

import argparse
from hashlib import sha256
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile


TOOLS = Path(__file__).resolve().parents[1]
CASES = (
    ("f2i-scale-range-df34", 0xA000),
    ("f2i-scale-range-cc90", 0xA000),
    ("zero-triangle-alpha", 0xB370),
)


def make_fixture(name, text_length, directory):
    module = runpy.run_path(str(TOOLS / "microcode" / f"patch-{name}.py"))
    patch = module["patch"]
    image = bytearray(0x800 + text_length)
    offset = module["offset"]
    if name == "zero-triangle-alpha":
        for pc in module["HOOKS"]:
            struct.pack_into(">2I", image, offset(pc), module["RETURN"], module["TRIANGLE"])
    elif name.endswith("df34"):
        words = [module["instruction"](0x1F, dst, src, module["SCALE"])
                 for dst, src in module["VERTICES"]]
        struct.pack_into(">3I", image, offset(module["Q_CONVERSION"]), *words)
    else:
        words, _ = module["build"]()
        struct.pack_into(">3I", image, offset(module["CONVERT"]), *words)

    original = directory / f"{name}-input.bin"
    output = directory / f"{name}.bin"
    original.write_bytes(image)
    # Only this in-process test call accepts the synthetic input digest.
    # The patch CLI still checks the released driver file's digest.
    digest_key = "ORIGINAL_SHA256" if "ORIGINAL_SHA256" in module else "ORIGINAL"
    patch.__globals__[digest_key] = sha256(image).hexdigest()
    patch(original, output)
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="matching 86Box source checkout")
    parser.add_argument("library", type=Path, help="stand-alone RVUX static library")
    parser.add_argument("--cc", default="cc", help="GCC or Clang command")
    args = parser.parse_args()
    include = args.source.resolve() / "src/video/rendition/v2x00/include"
    library = args.library.resolve()
    if not (include / "rdv2x/risc.h").is_file() or not library.is_file():
        parser.error("a matching RVUX include directory and static library are required")

    with tempfile.TemporaryDirectory(prefix="rvux-regressions-") as temporary:
        directory = Path(temporary)
        for name, length in CASES:
            fixture = make_fixture(name, length, directory)
            source = TOOLS / "rvux/regressions" / f"test-{name}.c"
            executable = directory / f"{name}.exe"
            subprocess.run([args.cc, "-std=c11", "-UNDEBUG", "-I", str(include),
                            str(source), str(library), "-lm", "-pthread", "-o", str(executable)],
                           check=True)
            subprocess.run([str(executable), str(fixture)], check=True)


if __name__ == "__main__":
    main()
