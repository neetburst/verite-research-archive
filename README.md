# Vérité Research Archive

<img src="assets/rendition-logo.svg" alt="Rendition, Inc. logo" width="144">

**Integrated 3D / 2D / Video Accelerator**

**Technical Reference and Validation Tools**
*(including RISC programming)*

## 1. Introduction

The Rendition Vérité combines a programmable graphics processor with drawing engines, local memory, a PCI interface, VGA compatibility, and video timing and output. This independent archive collects the published technical references, architectural descriptions, and validation material used to study the V1000 and V2x00 in RVUX.

### Acknowledgments

**Thank you to the original Rendition employees and engineers.** The programmable RISC, microcode, triangle and pixel engines, memory interface, and display pipeline were the work of people across design, verification, manufacturing, boards, firmware, drivers, documentation, and support. This archive is dedicated to everyone who brought the Vérité from design to a board that people could program and use. The original specifications, patents, and software interfaces still make that work possible to study.

## 2. Technical Reports

| Document | Scope |
|---|---|
| [Collection Review](reports/00-Verite-RVUX-Collection-Review.pdf) | Reading order, revised conclusions, and validation status |
| [Vérité Engineering Errata](reports/Rendition-Verite-Specification-Errata.pdf) | Register and instruction interpretation, driver conventions, and physical measurements |
| [RVUX System Architecture](reports/RVUX-System-Architecture.pdf) | RISC, native execution, PCI, DMA, memory, pixel engine, and scanout |
| [V2000 / V2200 Engineering Investigation](reports/Rendition-V2000-FIB-Silicon-and-Launch-Investigation.pdf) | FIB revisions, clock and memory initialization, qualification, and release history |

Section 10 of the system architecture report maps RVUX to the original V2200 technical specification. The errata identifies which findings come from a published definition, a driver sequence, an emulator comparison, or a physical capture. The observed full-scale F2I guest results leave the production-silicon operand range open. Native ARM64 execution parity and the physical details of the 1997 FIB edits also remain open.

The [evidence index](evidence/README.md) maps individual claims to report pages and measurements. The [compatibility register](compatibility/README.md) records the F2I scale-range bug, the zero triangle alpha cases, and the workloads used to reproduce them.

## 3. Published Reference Documents

- [Rendition V2200 Technical Specifications, Rev B](references/Rendition-V2200-Technical-Specifications-Rev-B.pdf), document 1159-001, ECN 0058, January 1998.
- [Rendition RRedline Programming Guide](references/Rendition-RRedline-Programming-Guide.pdf).
- [Micronas VPX 3225D / 3224D Data Sheet](references/Micronas-VPX-3225D-Data-Sheet.pdf), 6251-432-2PD.
- [Rendition patent register](references/patents/README.md), 12 invention groups and 70 published PDFs with source links and SHA-256 digests.
- [Board and released software catalog](references/board-catalog.md), public board identifications, driver documentation, and SDK references.

The reference directory contains the publicly circulated documents. The engineering reports cite observations and archival locators in their source records. Historical engineering archives, original code drops, driver binaries, microcode binaries, firmware, guest disks, and installation media are outside the archive. [Source and distribution record](PROVENANCE.md)

## 4. Reciprocal Seed Tables

The Python and ANSI C generators produce the V2200 reciprocal estimate and correction tables and an expanded big-endian image. The Python tool also retains the earlier patent-method and conservative candidate profiles. With the V2200 profile, the generated words match the 4,096 reachable Seed indices in the 4,130-row RUN0017 capture. The expanded image supplies zeros at unreachable indices. This comparison establishes the observed register values for the captured board. Physical ROM organization and other chip revisions have separate validation requirements.

```sh
python tools/seed/generate_seed_rom.py --v2200 --capture measurements/RUN0017/SEED.CSV --output-dir build/seed-python
python tools/seed/test_generate_seed_rom.py
```

See [Tool Procedures](tools/README.md#1-reciprocal-seed-tables) for the ANSI C build and image comparison.

## 5. Validation Tools

| Facility | Tool group |
|---|---|
| Capture comparison, VGA and VRAM logs, scanout and texture upload traces | [Analysis](tools/README.md#2-capture-and-trace-analysis) |
| Raw RISC trace, microcode conformance, native benchmark, evidence registry, and regressions | [RVUX](tools/README.md#3-rvux-source-tools) |
| V2200 register and timing measurements under DOS | [Hardware capture](tools/README.md#4-v2200-dos-capture) |
| Version-matched microcode controls and Win9x DirectDraw and MiniGL probes | [Guest tools](tools/README.md#5-driver-and-guest-controls) |
| VQuake CPU and resolution sweeps and paired board and host measurements | [Benchmarks](tools/README.md#6-benchmarks) |

The command-line tools take explicit input and output paths. Tools that operate inside DOS or Win9x require the corresponding execution environment. RVUX-linked tools use a caller-supplied 86Box checkout. The [measurement register](measurements/README.md) defines the included capture fields and boards.

```sh
python tools/verify_archive.py
```

## 6. Document and Source Notice

The Rendition logo and product names identify the original hardware and published references. The documents retain their historical attribution. See [Provenance](PROVENANCE.md) and [GPL-2.0](LICENSES/GPL-2.0.txt) for the reference and software records.
