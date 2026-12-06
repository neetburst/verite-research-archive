import argparse
import json
from pathlib import Path
from statistics import median
import subprocess

here = Path(__file__).resolve().parent
p = argparse.ArgumentParser(description="Build or compare paired Windows RVUX board and host microbenchmarks.")
p.add_argument("output", type=Path)
p.add_argument("--base-tree", type=Path)
p.add_argument("--candidate-tree", type=Path)
p.add_argument("--base-library", type=Path)
p.add_argument("--candidate-library", type=Path)
p.add_argument("--cc", default="gcc")
p.add_argument("--cxx", default="g++")
p.add_argument("--build", action="store_true")
p.add_argument("--measure", action="store_true")
p.add_argument("--pairs", type=int, default=5)
args = p.parse_args()
if not args.build and not args.measure:
    p.error("select --build, --measure, or both")
if args.pairs < 1:
    p.error("--pairs must be at least one")
trees = {"base": args.base_tree, "pr": args.candidate_tree}
libraries = {"base": args.base_library, "pr": args.candidate_library}
if args.build and not all((*trees.values(), *libraries.values())):
    p.error("--build requires both source trees and both built libraries")
sources = {"board": here / "bench_board.c", "host": here / "bench_host.c"}
target = args.output.resolve()
target.mkdir(parents=True, exist_ok=True)


def build():
    for mode, tree in trees.items():
        core = tree / "src/video/rendition/v2x00"
        for label, src in sources.items():
            flags = ["-DBASELINE"] if label == "host" and mode == "base" else []
            obj = target / f"{label}-{mode}.o"
            exe = target / f"{label}-{mode}.exe"
            subprocess.run([args.cc, "-O3", "-std=gnu11", "-DRDV2X_THREADED_PIXELS",
                            *flags, "-I", core / "include", "-I", core / "src/display",
                            "-I", core / "dynarec/include", "-I", core / "dynarec/src",
                            "-I", tree / "src/include", "-c", src, "-o", obj], check=True)
            subprocess.run([args.cxx, "-o", exe, obj, libraries[mode], "-lkernel32",
                            "-luser32", "-lgdi32"], check=True)


def measure():
    cases = {
        "Direct host FIFO": ["0"], "Staged 64-word FIFO": ["1"],
        "ARGB4444 scanout": ["5", "0", "0", "0"], "ARGB1555 scanout": ["6", "0", "0", "1"],
        "ARGB8888 scanout": ["12", "0", "0", "0"], "RGB565 scanout": ["4", "0", "0", "0"],
        "ARGB8888 identity DAC": ["12", "1", "0", "1"], "ARGB8888 nonlinear DAC": ["12", "2", "0", "0"],
        "Queued indexed scanout": ["2", "2", "1", "0"],
    }
    result = {}
    for kind, members in (("board", {"board": []}), ("host", cases)):
        for label, params in members.items():
            for repetition in range(args.pairs):
                order = ("base", "pr") if repetition % 2 == 0 else ("pr", "base")
                observed = {}
                for mode in order:
                    command = [target / f"{kind}-{mode}.exe", *params]
                    lines = subprocess.check_output(command, text=True, timeout=90).splitlines()
                    observed[mode] = {}
                    for line in lines:
                        name, words = (line.split()[0], line.split()[1:]) if kind == "board" else (label, line.split())
                        elapsed, *counters = words
                        if kind == "host":
                            cycles = int(counters.pop(0))
                        else:
                            cycles = None
                            counters = [item for item in counters if not item.startswith("code=")]
                        observed[mode][name] = {"ms": float(elapsed) * (1000 if kind == "host" else 1),
                                                "host_cycles": cycles, "outputs": counters}
                for name, old in observed["base"].items():
                    new = observed["pr"][name]
                    if old["outputs"] != new["outputs"]:
                        raise RuntimeError(f"{name} output differs: {old['outputs']} vs {new['outputs']}")
                    result.setdefault(name, []).append({"base": old, "pr": new})
            for name in observed["base"]:
                pairs = result[name]
                base = median(p["base"]["ms"] for p in pairs)
                new = median(p["pr"]["ms"] for p in pairs)
                speed = median(p["base"]["ms"] / p["pr"]["ms"] for p in pairs)
                print(f"{name}: {base:.4f} ms -> {new:.4f} ms, paired {speed:.3f}x, {pairs[0]['base']['outputs']}", flush=True)
            (target / "results.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")


if args.build:
    build()
if args.measure:
    measure()
