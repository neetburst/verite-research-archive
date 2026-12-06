# Vérité Board and Released Software Catalog

The board names below come from the tested hardware list in the [XFree86 Vérité driver notes](https://xorg.freedesktop.org/archive/X11R7.5/doc/rendition.html). A board name can span several BIOS, memory and PCB revisions. Record those details against a physical card before carrying a measurement over to another board.

| Chip | Tested board names |
|---|---|
| V1000 | miroCRYSTAL VRX, Intergraph Intense-100 3D |
| V2100 | Diamond Stealth II S220 |
| V2200 | Hercules Thriller 3D, Innovision Warrior3D, Genoa V-Raptor |

## Released software references

| Release or interface | Public source and archive use |
|---|---|
| Vérité V1000 SDK and Speedy3D | The [V1000 SDK citation](https://www.fabiensanglard.net/vquake/index.html) links to a publicly archived copy of Rendition's SDK. |
| RRedline | The [RRedline Programming Guide](Rendition-RRedline-Programming-Guide.pdf) documents the Windows API. |
| X.Org `xf86-video-rendition` | The [module release table](https://www.x.org/Releases/ModuleVersions/) indexes versions 4.0.1.3 through 4.2.4. The driver notes record supported boards and operating limitations. |
| V2x00 Windows driver 3.0 beta 5 | The controlled patch input is `V20003DF.UC`, SHA-256 `ab1b6a8f18afe3cf10695c00edb62fc15ead079bbd0e1e047a35f2896cdc06b8`. This identifies the individual file from the tested driver package. |
| Hercules Thriller 3D for Windows 95 | The tested 0.85.3596 release notes identify the DOS TV-out caveat and a Doom Alt+Tab exit problem. The [compatibility register](../compatibility/README.md) records the corresponding emulator controls. |
