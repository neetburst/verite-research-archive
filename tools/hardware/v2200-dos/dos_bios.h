#ifndef V2200_DOS_BIOS_H
#define V2200_DOS_BIOS_H

#include <stdint.h>

#pragma pack(push, 1)
struct real_registers {
    uint32_t edi, esi, ebp, reserved, ebx, edx, ecx, eax;
    uint16_t flags, es, ds, fs, gs, ip, cs, sp, ss;
};
#pragma pack(pop)

struct dos_buffer {
    uint16_t segment, selector;
    unsigned char __far *data;
};

int bios_call(unsigned vector, struct real_registers *regs);
int dos_buffer_alloc(struct dos_buffer *buffer, unsigned bytes);
void dos_buffer_free(struct dos_buffer *buffer);

#endif
