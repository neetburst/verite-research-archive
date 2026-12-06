# V2200 Measurement Register

The CSVs are selected output from a physical Vérité V2200 revision 06, PCI vendor/device `1163:2000`. The DOS capture used the programmed-I/O RISC monitor with PCI bus mastering disabled. The published reports give the clock and board context. This register retains the numeric result tables.

| Run | Included records | Measurement |
|---|---|---|
| RUN0017 | `SEED.CSV`, `TIMING.CSV`, `FILL.CSV`, `RASTER.CSV` | Reachable Seed, Scale, Seg and shifted output values, instruction/load timing, fill timing and raster fixture timing |
| RUN0018 | `COLD.CSV` | Paired warm/cold instruction timing, including forced instruction misses and zero-line controls |
| RUN0020 | `CLOCKS.CSV`, `MIXED.CSV`, `BANKS.CSV`, `ENGINE.CSV` | PIT-derived RISC clock, mixed access, address-dependent read timing, and engine launch/completion |

Use the source record in the [Engineering Errata](../reports/Rendition-Verite-Specification-Errata.pdf) for measurement boundaries. `RASTER.CSV` names the corresponding output buffers in the original experiment. Optional binary comparison accepts separately supplied buffers. The archive comparison uses the CSV records.

The separate `verite_perf_results.csv` table records emulator and host benchmark comparisons with their original workload, verification, and timing notes. Those results describe the compared configurations and workloads.

See the [earlier-silicon capture plan](earlier-silicon.md) for paired V1000 and V2100 measurements against this V2200 baseline.
