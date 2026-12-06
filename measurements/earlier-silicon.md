# V1000 and V2100 Capture Plan

Use the [V2200 rev 06 results](README.md) as the comparison baseline. Open one run per physical board and retain the exact probe revision, chip marking, PCI vendor/device/revision values, BIOS SHA-256, VRAM layout, clocks, and display mode. Assign a run ID only after recording the raw result and acquisition method. This plan has no physical V1000 or V2100 result rows yet.

| Probe | Measurement |
|---|---|
| Instruction cache and memory fabric | Sweep sequential and conflicting instruction addresses with cold and warm starts. Record fetch and data-access timing with scanout active and blanked. |
| Issue and register dependencies | Compare independent and dependent ALU pairs, control transfers, and delay-slot instructions. Record retirement order, exceptions, and elapsed cycles. |
| Reciprocal Seed output | Record reachable inputs, register outputs, and coverage count using the same domain as RUN0017 wherever the instruction is supported. |
| F2I scale range | Where supported, compare immediate and register forms at scales 24, 30, 31, 32, 33, and 37. Include zero, subnormal, negative fractional, and saturating inputs. Record instruction availability separately from arithmetic output. |
| Zero triangle alpha | Feed the keyed RGB565 and untextured register states from Errata p. 7. Capture both framebuffers, individual pixels, and completion state with original alpha and the opaque control. |

The [DOS capture tool](../tools/README.md#4-v2200-dos-capture) targets V2200. Adapt and verify the monitor, register access and opcodes for each earlier chip before taking comparable measurements.
