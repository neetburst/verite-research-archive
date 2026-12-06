# Tool Procedures

Use Python 3.10 or later for the command-line tools. Paths in the examples are relative to the archive root. C results are written to the selected build directory. The supplied dependencies are the tool source and measurement records. The operators supply any relevant operating system, compiler, emulator source, reference driver, or game install.

## 1. Reciprocal Seed Tables

```sh
python tools/seed/generate_seed_rom.py --v2200 --capture measurements/RUN0017/SEED.CSV --output-dir build/seed-python
python tools/seed/test_generate_seed_rom.py
mkdir -p build/seed-c
cc -std=c89 -pedantic -O2 tools/seed/c/generate_seed_rom.c tools/seed/c/seed_rom_v2200.c -o build/seedrom
build/seedrom --output-dir build/seed-c
python tools/seed/compare_seed_roms.py build/seed-python/v2200_seed_8192_be32.bin build/seed-c/v2200_seed_8192_be32.bin
```

Invoke `seedrom.exe` for the Windows executable. The two tables are the 256-entry estimate and correction files. The expanded image is 8,192 big-endian words. Its SHA-256 is `c28d5b2534c5477198469ce4f085d034d39fbc3fe730ec3c06a4c2262d38024b`. The without-`--v2200` invocation generates the earlier patent-method and conservative candidate profiles. Figure 2 of US6240338B1 describes the two-table construction. The empirical comparison uses the covered Seed indices, Scale and Seg fields, and shifted values in RUN0017.

## 2. Capture and Trace Analysis

| Tool | Input and operation |
|---|---|
| `analysis/compare_run17.py` | Physical and candidate directories containing the four RUN0017 CSVs. `--check` checks observed results and reports cycle deltas. `--raster` also compares caller-supplied output buffers. |
| `analysis/analyze_vram_path.py`, `analyze_win95_gpu_stall.py`, `diagnose_vga_log.py` | One trace-enabled 86Box log. The log analyzer reports relevant VGA, FIFO, graphics or VRAM events. |
| `analysis/analyze_scanout.py` | A 640×480 reference frame and one or more run directories containing `scanout-rows.csv` and `frames/`. Checks displayed row hashes against captured VRAM and reports base transitions. |
| `analysis/analyze_stripe_draw.py` | One run directory with scanout rows, a `frames/` directory, and `stripe-draw.csv`. Correlates matching frames with visible bases and draw events. |
| `analysis/analyze-minigl-uploads.py` | The 64-byte little-endian records from `HLGL.BIN`. Reports upload activity and candidate lightmap atlases. |
| `analysis/summarize_f2i_trace.py` | Space-delimited PC, input bits, scale, result bits, and status. PC, bits and result fields are hexadecimal. Reports counts and zero results per scale. |
| `analysis/inspect_uc.py` | Files or ZIPs supplied by the operator. Lists metadata and hashes for ELF32 big-endian UC images. |
| `analysis/read-vquake-score.py` | Caller-supplied dynamic VHD containing the benchmark log. Reads the FAT directory, extracts `qconsole.log` beside the disk, and prints the recorded timedemo score. |

Install NumPy and Pillow to use the scanout and stripe analyzers. The timing and seed comparators use the Python standard library. Original guest trace and image files are external inputs. The RELDIAG guest log can be examined by extracting `TRACE.OUT` or `LOG/EMU` from the caller's DOS image with a file-system reader and decoding the log as CP437.

```sh
python tools/analysis/compare_run17.py measurements/RUN0017 candidate-run --check
python tools/analysis/summarize_f2i_trace.py f2i.log
python tools/analysis/test_diagnose_vga_log.py
```

## 3. RVUX Source Tools

The `rvux` directory preserves the archive copies of `rdv2x_trace.c`, the ELF parser and conformance tool, and `rdv2x_jit_profile.c`. The conventional build uses the caller's matching 86Box-rend checkout and its corresponding tool targets. Keep the tool version, board profile and emulator revision in the result record.

```sh
python tools/rvux/build_and_test.py path/to/86Box-rend build/rvux
python tools/rvux/verify_evidence.py path/to/86Box-rend
python tools/rvux/test_86box_vga_bridge.py path/to/86Box-rend
```

The build wrapper enables `RDV2X_BUILD_TRACE_TOOL` and `RDV2X_BUILD_JIT_PROFILE`. The trace target accepts caller-supplied raw BE32 instructions. The conformance target accepts caller-supplied UC images. The `regressions/` sources link against the matching stand-alone RVUX library with assertions enabled and read the appropriate patched UC file as their argument. The evidence generator is invoked with the source checkout as its argument and updates the C registry in that checkout.

Run the F2I scale-range and zero triangle alpha cases with generated, minimal instruction fixtures and a matching RVUX static library. The runner needs a GCC- or Clang-compatible compiler and generates its temporary inputs from source. It exercises the same patch shims without a driver file or guest disk.

```sh
python tools/rvux/run_microcode_regressions.py path/to/86Box-rend build/rvux/librdv2x.a
```

## 4. V2200 DOS Capture

Configure Open Watcom in the shell and run:

```sh
python tools/hardware/v2200-dos/build.py build/v2200-dos
```

On a DOS system with the required DOS/4GW runtime, run `V2200 TIMING` on the intended Vérité test board. The standard DOS build writes capture files to the DOS file system. Set the destination by starting from a writable working directory. Retain the board and register logs locally with the run. The timing mode uses the FIFO monitor with bus mastering disabled. See the [measurement register](../measurements/README.md) for the recorded datasets.

## 5. Driver and Guest Controls

The Python patch generators in `microcode/` take an original, separately obtained 3.0 beta 5 `V20003DF.UC` and a distinct output path. Each verifies the stock input checksum. Use the resulting files in controlled test guests and retain the original driver for rollback. Test each patch against a clean input because the three alternatives use the same shim space. The [compatibility register](../compatibility/README.md) records the affected states, reproduction workloads, and limits of the hardware evidence.

| Behavior | Patch generator |
|---|---|
| F2I scale-range bug at `0xDF34` | `patch-f2i-scale-range-df34.py` |
| F2I scale-range bug at `0xCC90` | `patch-f2i-scale-range-cc90.py` |
| Zero triangle alpha in keyed RGB565 and untextured draws | `patch-zero-triangle-alpha.py` |

```sh
python tools/microcode/patch-f2i-scale-range-df34.py external/v20003df.uc build/f2i-df34/v20003df.uc
python tools/microcode/patch-f2i-scale-range-cc90.py external/v20003df.uc build/f2i-cc90/v20003df.uc
python tools/microcode/patch-zero-triangle-alpha.py external/v20003df.uc build/zero-triangle-alpha/v20003df.uc
python tools/microcode/inspect_driver_uc.py external/v20003df.uc --decode path/to/86Box-rend/src/video/rendition/v2x00/src/risc/decode.c --range 0xcc84 0xcc9c
python tools/win9x/build_probes.py build/win9x
python tools/win9x/build-minigl-upload-probe.py external/opengl32.dll build/gltrace
```

The disassembler uses GNU objdump and the selected checkout's opcode definitions. The Win9x C utilities use an i686 MinGW toolchain with DirectDraw headers and import libraries. The clock helper is for the 86Box guest startup experiment. The MiniGL wrapper uses GNU i686 objdump, dlltool and gcc. For a toolchain lacking an executable prefix, pass `--prefix "" --tools path/to/bin`. Place the caller-supplied MiniGL under the wrapper's `2kmin.dll` import name in the guest. Select the generated `gltrace.dll` as the game renderer to produce `HLGL.BIN` in the guest working directory. Keep runs with direct and title/console map entry distinct.

## 6. Benchmarks

The VQuake sweep accepts an 86Box executable with run control, a DOS-ready guest template containing `86box.cfg` and a caller-supplied VHD, a ROM directory, 7-Zip, and Pillow. Use a new output directory. The tool copies the guest disk for each measured condition.

```sh
python tools/benchmarks/vquake_cpu_sweep.py --emulator path/to/86Box --template path/to/guest --roms path/to/roms --output build/vquake --cpu mmx233 --resolution 640x480 --jobs 1
```

`measure-verite-pr.py` builds the supplied board and host microbenchmarks against two caller-supplied Windows RVUX checkouts and static libraries. Supply `--base-tree`, `--candidate-tree`, `--base-library`, and `--candidate-library` with `--build`. Use `--measure --pairs 5` for alternating A/B runs. Report output-equivalent cases and retain individual measurements.

## 7. Archive Checks

The archive preparation verified both seed implementations, all 4,130 RUN0017 seed rows, the VGA log parser tests, the CSV comparison, the DOS capture build, and the Win9x probe and trace builds. The stand-alone RVUX build wrapper ran all 28 CTests on the Windows x64 checkout used for packaging. Experiment media, real-card reruns, and native ARM64 parity are separate validation work.
