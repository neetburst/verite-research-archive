# Vérité Evidence Index

The [claim register](claims.csv) links selected findings to their exact evidence and review status. Page references use the [Engineering Errata](../reports/Rendition-Verite-Specification-Errata.pdf), [System Architecture](../reports/RVUX-System-Architecture.pdf), and [FIB investigation](../reports/Rendition-V2000-FIB-Silicon-and-Launch-Investigation.pdf). Hardware run IDs resolve through the [measurement register](../measurements/README.md). Guest workload conditions and observed symptoms are in the [compatibility register](../compatibility/README.md).

| Status | Meaning |
|---|---|
| Documented | An identified public specification defines the behavior. |
| Physical observation | A capture records the result on the identified board and inputs. |
| Guest observation | A driver or application trace records the behavior in the stated emulator configuration. |
| Open | The report identifies evidence still needed to answer the claim. |

Use the chip and scope columns when applying a result. The full-scale F2I guest comparison supersedes the earlier driver-only explanation for the texture symptom. The production silicon result for the disputed operands and the physical outcome of both zero triangle alpha cases remain open.
