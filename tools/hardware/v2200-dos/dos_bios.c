/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "dos_bios.h"

#include <i86.h>
#include <string.h>

int bios_call(unsigned vector, struct real_registers *regs)
{
    union REGS call;
    struct SREGS segments;
    memset(&call, 0, sizeof(call));
    segread(&segments);
    segments.es = segments.ds;
    call.w.ax = 0x0300;
    call.w.bx = (uint16_t)vector;
    call.x.edi = (uint32_t)regs;
    int386x(0x31, &call, &call, &segments);
    return !call.x.cflag && !(regs->flags & 1);
}

int dos_buffer_alloc(struct dos_buffer *buffer, unsigned bytes)
{
    union REGPACK regs;
    memset(&regs, 0, sizeof(regs));
    regs.w.ax = 0x0100;
    regs.w.bx = (uint16_t)((bytes + 15) / 16);
    intr(0x31, &regs);
    if (regs.x.flags & 1) return 0;
    buffer->segment = regs.w.ax;
    buffer->selector = regs.w.dx;
    buffer->data = MK_FP(regs.w.dx, 0);
    return 1;
}

void dos_buffer_free(struct dos_buffer *buffer)
{
    union REGPACK regs;
    memset(&regs, 0, sizeof(regs));
    regs.w.ax = 0x0101;
    regs.w.dx = buffer->selector;
    intr(0x31, &regs);
}
