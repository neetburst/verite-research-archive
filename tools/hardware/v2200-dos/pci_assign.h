#ifndef V2200_PCI_ASSIGN_H
#define V2200_PCI_ASSIGN_H

#include <stdint.h>
#include <stdio.h>

enum pci_register_space { PCI_REG_MMIO, PCI_REG_IO, PCI_REG_FULL, PCI_REG_ALL };

#define VERITE_V2_PCI_ID 0x20001163UL

struct pci_apertures {
    uint32_t mmio, framebuffer, io;
};

int pci_assign_verite(uint32_t target, FILE *report, enum pci_register_space space,
                      uint32_t rejected_base, uint32_t *base);
int pci_assign_all_verite(uint32_t target, FILE *report, uint32_t rejected_mmio,
                          struct pci_apertures *apertures);
void pci_report_verite_path(FILE *report);
int pci_block_bad_asm_bus(uint32_t bridge, unsigned char blocked[256], FILE *report);
int pci_verite_class_valid(uint32_t class_revision);
const char *pci_prepare_verite(uint32_t target, FILE *report, int *asm_bridge);
void pci_release_verite(void);
void pci_restore_link(void);

#endif
