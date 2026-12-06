# Vérité Compatibility Register

Each case is named for the state or operation under test. The workload identifies a reproduction path. The [Engineering Errata](../reports/Rendition-Verite-Specification-Errata.pdf) gives the register captures, timing, and controls for the arithmetic and alpha cases.

| Case | Workload and setup | Controlled result |
|---|---|---|
| **F2I scale-range bug at `0xDF34`** | Half-Life 1.1.1.0, Surface Tension `c2a5`, V2200 Direct3D, stock 3.0 beta 5 and DirectX 7.0a. | The affected triangles submitted zero Q/U/V starts and gradients. An exponent adjustment followed by scale 30 restored distant texture sampling. Stock rollback restored the symptom. |
| **F2I scale-range bug at `0xCC90`** | MechWarrior 3 Training 1, 4 MiB V2200, stock 4.11.01.5176, 640×480, both GPU recompilers enabled. | The masked policy returned zero for the traced register scales 32–37. Full scale restored the hangar-wall and cloud textures at the matched capture point. |
| **Zero diffuse alpha in a keyed RGB565 draw** | Falcon 4.0 Direct3D cockpit, stock build 5176. `DrawCtl=0x00EB`, `SrcMode=0x00020834`, blue chroma key, and zero threshold. | Supplying opaque diffuse alpha restored the affected panel with texel alpha and key comparison preserved. |
| **Zero starting alpha in an untextured keyed draw** | Falcon 4.0 Direct3D sky, stock build 5176. `DrawCtl=0x0FFB`, `SrcMode=0x00020804`, zero threshold and gradients. | Supplying opaque starting alpha restored the affected draw. Raw scanout followed the active VRAM buffer. |
| **Map-entry lighting difference** | Half-Life MiniGL direct launch to `c2a5` and title/console map entry, across all four RISC/pixel JIT combinations. | Direct entry produced darker source uploads in the tested setup. This case has its own upload comparison and physical test requirement. |
| **DOS window launch and desktop restore** | Windows 95 OSR2, emulated Hercules Thriller 3D 8 MiB, stock Hercules 0.85.3596, local December 5, 2026 build. | `COMMAND.COM` executed `VER` and `ECHO`. Alt+Tab from full-screen DOS left most of the 800×600 16-bit desktop black while Start and repaints remained responsive. The 640×480 256-color control restored normally. |
| **DOS game launch with Windowed shortcut** | Greedy 1.10 ran in the local December 5 Win95 Thriller guest. The reported persistent black window used build 11372. | The local test reached gameplay with Fast Forward on and off. Build 11372 booted the controlled guest. The Windowed shortcut reproduction on 11372 remains open. |

The F2I microcode controls cover the observed scale-range issue in two conversion routines. The zero-alpha control covers two distinct draw states in one patch. The stock-driver results for all four paths still require matched physical Vérité runs. See the [tool procedures](../tools/README.md#5-driver-and-guest-controls) for the corresponding patch commands and the [evidence index](../evidence/README.md) for status by claim.
