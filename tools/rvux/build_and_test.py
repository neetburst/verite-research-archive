#!/usr/bin/env python3
"""Build the stand-alone RVUX tools from an external 86Box checkout."""
import argparse
from pathlib import Path
import subprocess
import sys


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="an 86Box checkout with the RVUX core")
    parser.add_argument("build_dir", type=Path)
    parser.add_argument("--cmake", default="cmake")
    parser.add_argument("--ctest", default="ctest")
    parser.add_argument("--config", default="Release")
    parser.add_argument("--validate-evidence", action="store_true")
    args = parser.parse_args()
    source = args.source.resolve() / "src/video/rendition/v2x00"
    if not (source / "CMakeLists.txt").is_file():
        parser.error(f"stand-alone core is missing at {source}")
    build = str(args.build_dir.resolve())
    subprocess.run([args.cmake, "-S", str(source), "-B", build,
                    f"-DCMAKE_BUILD_TYPE={args.config}", "-DBUILD_TESTING=ON",
                    "-DRDV2X_BUILD_TRACE_TOOL=ON", "-DRDV2X_BUILD_JIT_PROFILE=ON"], check=True)
    subprocess.run([args.cmake, "--build", build, "--config", args.config, "--parallel"], check=True)
    subprocess.run([args.ctest, "--test-dir", build, "-C", args.config, "--output-on-failure"], check=True)
    if args.validate_evidence:
        verifier = Path(__file__).with_name("verify_evidence.py")
        subprocess.run([sys.executable, str(verifier), str(args.source.resolve())], check=True)


if __name__ == "__main__":
    main()
