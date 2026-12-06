# Source and Distribution Record

## 1. Reports

The four Rendition-layout documents are independent research publications. The review guide records the limits of document review and gives page references to the three reports. The archival description in the FIB report is paraphrased in this copy. The guide register records the resulting report checksum. The original pagination is retained.

The archive uses the observed operation or draw state to name compatibility issues. Game names identify reproduction workloads. The F2I and zero-alpha regression runner generates its microcode fixtures from the patch source and minimal instruction encodings. The production patch tools require the separately obtained stock driver file and verify its original checksum.

Archive paths, source revision names, and QA identifiers in the reports are citation locators. The corresponding historical engineering archive members are outside this source distribution. Third-party software, patched images, binaries, ROM contents, screenshots, and virtual disks are external inputs or local outputs of individual experiments.

## 2. Published Reference Documents

The V2200 Rev B PDF is retained in its original form. The accompanying RRedline and Micronas documents are publicly circulated technical references. The patent directory contains the published specifications in the research corpus. Each PDF is matched to the byte count and SHA-256 in the publication register.

- Rendition, *V2200 Integrated 3D / 2D / Video Accelerator Technical Specifications*, 1159-001, ECN 0058, Rev B, January 1998. [Public archival copy](https://vgamuseum.info/images/doc/rendition/v2200_technical_specifications.pdf)
- Rendition, *RRedline Programming Guide*. [Public archival copy](https://vgamuseum.info/images/doc/rendition/pguide.pdf)
- Micronas, *VPX 3225D, VPX 3224D Video Pixel Decoders*, 6251-432-2PD, November 1998. [Published data sheet](https://citeseerx.ist.psu.edu/document?doi=43669f47c1b54513371332641d2af5318caea946&repid=rep1&type=pdf)
- James R. Peterson, *Seed ROM for reciprocal computation*, US 6,240,338 B1, Figure 2 and corresponding PCT publication WO 1997/008615. [Published patent record](https://patents.google.com/patent/US6240338B1/en)
- Original documents for the remaining inventions are indexed by publication identifier and publisher in [the patent register](references/patents/publications.csv).

Public technical and patent documents retain the publication's original creator and inventor credits and its historical front matter. Those documents remain under their respective terms.

The README uses the historical Rendition, Inc. logo from [Wikimedia Commons](https://commons.wikimedia.org/wiki/File:Rendition_logo.svg).

## 3. Implementation and Tools

The archive contains the independently written research utilities and portable entry points used by the investigations. The generator reconstructs the seed function from integer arithmetic with public patent and measured-response evidence. The supplied measurement CSV files contain captured numerical results. The C and Python implementations generate their tables on demand.

| Area | Origin and boundary |
|---|---|
| Seed, trace, parser, and code coverage tools | 86Box-rend Vérité research tools. RVUX-linked targets build in a caller-supplied source checkout. |
| Guest and scanout controls | Authored experiment sources and portable analysis scripts. Stock 3.0 beta 5 inputs are verified by SHA-256 and supplied by the operator. Drivers and resulting binaries are external. |
| DOS capture | Authored V2200 timing v18 program with a standard DOS file-output build. Machine-specific capture-media data and executable images remain external. |
| Benchmark automation | Source and arguments from the matched 86Box comparisons. Local scripts which depended on a particular guest disk, build directory, or desktop automation session are represented by parameterized tool procedures. |
| Measurement CSVs | Selected original V2200 rev 06 capture results. See the [measurement register](measurements/README.md) for run IDs and scope. |

Host-specific paths and personal signatures are omitted from the tool copies. Tool sources retain their applicable SPDX notices. GPL-covered source code uses [GPL-2.0](LICENSES/GPL-2.0.txt) or later as identified in the file. The reference documents and measurements have separate provenance.
