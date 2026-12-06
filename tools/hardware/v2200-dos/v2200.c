/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Bare-metal Vérité V2x00 reference probes. Rendition Rev B §§2–8, 10. */
#include <conio.h>
#include <direct.h>
#include <dos.h>
#include <i86.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "dos_bios.h"
#include "pci_assign.h"
#ifdef V2200_VENTOY
#include "ventoy_save.h"
#endif

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned long u32;

enum {
    FIFO = 0x00, FIFO_IN = 0x40, FIFO_OUT = 0x41, COMM = 0x42,
    MEM_ENDIAN = 0x43, INTR = 0x44, INTR_EN = 0x46, DEBUG = 0x48,
    LOW_WATER = 0x49, STATUS = 0x4a, DMA_PTR = 0x50, DMA_ADDR = 0x54,
    DMA_LEN = 0x58, VGA_EXT = 0x5c, STATE_INDEX = 0x60, STATE_DATA = 0x64,
    SCLK_PLL = 0x68, SCRATCH = 0x70, MODE = 0x72, BANK = 0x74,
    CRTC_CTL = 0x84, CRTC_H = 0x88, CRTC_V = 0x8c, FRAME_B = 0x90,
    FRAME_A = 0x94, CRTC_PITCH = 0x98, CRTC_STATUS = 0x9c,
    MEM_CTL = 0xa0, MEM_DIAG = 0xa4, CURSOR_BASE = 0xac, PCLK_PLL = 0xc0,
    VIN_EVEN = 0xd0, VIN_ODD = 0xd4,
    HOLD = 2, STEP = 4, SOFT_RESET = 1, DEBUG_SCRATCH = 8,
    SOFT_X_RESET = 32, DMA_ENABLE = 8, STATUS_HELD = 2, STATUS_IDLE = 128,
    STATUS_ENGINES_IDLE = 12, STATUS_INPUT_STALL = 16,
    DECODE_IR = 128, DECODE_PC = 129, DECODE_S1 = 130,
    R_FIFO = 33, R_SEED = 34, R_SEG = 35, R_SCALE = 36, R_FLAG = 37,
    R_TIMER = 39, R_DRAW_CTL = 40,
    OP_ADD = 0x10, OP_ADDI = 0x00, OP_SUBI = 0x01, OP_ANDI = 0x04,
    OP_ORI = 0x05, OP_ADD256 = 0x4b,
    OP_SEED = 0x53, OP_LI = 0x76, OP_LUI = 0x77,
    OP_LW = 0x72, OP_SW = 0x7a, OP_BNEZ = 0x61,
    OP_SPRI = 0x4f, PIXEL_SYNC = 31, ICACHE_OFF = 8
};

#define POLL_LIMIT 200000UL
#define POLL_SECONDS 2
#define CODE_BASE 0x100000UL
#define COLD_CODE_BASE 0x1c0000UL
#define DATA_BASE 0x120000UL
#define COLOR_BASE 0x130000UL
#define Z_BASE 0x140000UL
#define TEXTURE_BASE 0x150000UL
#define INTR_DMA 0x0060u
#define ROM_COPY 0x160000UL
#define TRANSFER_BASE 0x1f8000UL
#define TRANSFER_DONE 0x564d454dUL
#define MONITOR_BASE 0x1f8400UL
#define MONITOR_READY 0x5244564dUL
#define FIFO_REPLY_DRAIN 4u
#define BOOTSTRAP_READY 0x4252UL
#define BOOTSTRAP_LOADED 0x424cUL
#define RISC_HALT 0x6d000000UL
#define RISC_FIFO_IN_READY 0x80000000UL

enum transfer_op { TRANSFER_READ, TRANSFER_WRITE, TRANSFER_FILL };

static u16 io;
static u32 pci_address, lfb_bar, mmio_bar, rom_bar;
static u16 pci_command, access_command;
static int force_fifo, pio_capture, step_pending, step_lost_hold;
static int monitor_running;
static unsigned fifo_write_lane, fifo_write_swap;
static u32 monitor_entries[3];
static volatile u8 *local, *mmio;
static u8 old_mode, old_endian, old_debug, old_index, old_low_water;
static u16 old_intr_en;
static u32 old_bank, old_ctl, old_diag, old_vin_even, old_vin_odd;
static u32 old_h, old_v, old_frame, old_pitch, old_pclk;
static u8 io_buffer[4096];
static u32 transfer_words[1024];
static u32 code[384];
static unsigned used, program_slot, injected_steps;
static u32 program_pc, program_base = CODE_BASE;
static unsigned slot_size = 0x800u, slot_limit = 64u, slot_offset;
static unsigned display_phase, display_gate;
static u32 launch_crtc;
static FILE *report;
static const char *failure;

static void phase(const char *message)
{
    puts(message);
    fflush(stdout);
    fprintf(report, "stage=%s\n", message);
    fflush(report);
}

static volatile u8 *reg_address(u16 reg) { return mmio + (reg ? 0x20000UL + reg : 0); }
static u8 in8(u16 reg) { return io ? inp(io + reg) : *reg_address(reg); }
static u16 in16(u16 reg) { return io ? inpw(io + reg) : *(volatile u16 *)reg_address(reg); }
static u32 in32(u16 reg) { return io ? inpd(io + reg) : *(volatile u32 *)reg_address(reg); }
static void out8(u16 reg, u8 value)
{
    if (io) outp(io + reg, value);
    else *reg_address(reg) = value;
}
static void out16(u16 reg, u16 value)
{
    if (io) outpw(io + reg, value);
    else *(volatile u16 *)reg_address(reg) = value;
}
static void out32(u16 reg, u32 value)
{
    if (io) outpd(io + reg, value);
    else *(volatile u32 *)reg_address(reg) = value;
}

static u32 pci_read(u32 address, unsigned reg)
{
    outpd(0xcf8, address | (reg & 0xfcu));
    return inpd(0xcfc);
}

static void pci_write_command(u16 value)
{
    const u32 saved = inpd(0xcf8);
    outpd(0xcf8, pci_address | 4);
    outpw(0xcfc, value);
    outpd(0xcf8, saved);
}

static void pci_write_rom(u32 value)
{
    const u32 saved = inpd(0xcf8);
    outpd(0xcf8, pci_address | 0x30u);
    outpd(0xcfc, value);
    outpd(0xcf8, saved);
}

static int find_card(void)
{
    const u32 saved = inpd(0xcf8);
    unsigned char blocked[256] = {0};
    const char *blocked_reason = NULL;
    unsigned bus, device, function;
    FILE *all = fopen("BUS.CSV", "w");
    if (all) fprintf(all, "bdf,id,class_revision,command,bar0,bar1,offset18,offset20\n");
    for (bus = 0; bus < 256; ++bus) {
        if (blocked[bus]) continue;
        for (device = 0; device < 32; ++device) {
            u32 a = 0x80000000UL | ((u32)bus << 16) | ((u32)device << 11);
            u32 id = pci_read(a, 0);
            unsigned functions;
            if ((id & 0xffffUL) == 0xffffUL)
                continue;
            functions = (pci_read(a, 12) & 0x00800000UL) ? 8 : 1;
            for (function = 0; function < functions; ++function) {
                u32 bar;
                u16 cmd;
                const u32 addr = a | ((u32)function << 8);
                const u32 device_id = function ? pci_read(addr, 0) : id;
                u32 class_revision;
                if ((device_id & 0xffffUL) == 0xffffu) continue;
                if (device_id == 0x10801b21UL && pci_block_bad_asm_bus(addr, blocked, report))
                    blocked_reason = "Capture stopped: PCI bridge reports a parity or system error";
                class_revision = pci_read(addr, 8);
                if (device_id == VERITE_V2_PCI_ID && !pci_verite_class_valid(class_revision)) {
                    fprintf(report, "pci_bad_class=%02X:%02X.%u class_revision=%08lX\n",
                            bus, device, function, class_revision);
                    blocked_reason = "Capture stopped: corrupt Verite PCI configuration";
                    continue;
                }
                bar = pci_read(addr, 0x14);
                cmd = (u16)pci_read(addr, 4);
                if (all)
                    fprintf(all, "%02x:%02x.%u,%08lX,%08lX,%04X,%08lX,%08lX,%08lX,%08lX\n",
                            bus, device, function, device_id, class_revision, cmd,
                            pci_read(addr, 0x10), bar, pci_read(addr, 0x18), pci_read(addr, 0x20));
                if (device_id != VERITE_V2_PCI_ID || pci_address)
                    continue;
                lfb_bar = pci_read(addr, 0x10) & 0xff000000UL;
                mmio_bar = pci_read(addr, 0x18) & 0xfffc0000UL;
                rom_bar = pci_read(addr, 0x30);
                fprintf(report, "pci=%02x:%02x.%u bar0=%08lX bar1=%08lX bar2=%08lX rom_bar=%08lX command=%04X\n",
                        bus, device, function, lfb_bar, bar, mmio_bar, rom_bar, cmd);
                if ((bar & 1) && bar >= 0x101UL && bar <= 0xff01UL)
                    io = (u16)(bar & 0xff00UL);
                pci_address = addr;
                pci_command = cmd;
            }
        }
    }
    outpd(0xcf8, saved);
    if (all) fclose(all);
    if (!pci_address) {
        failure = blocked_reason ? blocked_reason : "No Rendition V2x00 PCI function found";
        return 0;
    }
    return 1;
}

static int write_file(const char *name, const void *data, unsigned size)
{
    FILE *f = fopen(name, "wb");
    int ok;
    if (!f) return 0;
    ok = fwrite(data, 1, size, f) == size;
    return fclose(f) == 0 && ok;
}

static int save_pci_config(void)
{
    unsigned i;
    const u32 saved = inpd(0xcf8);
    for (i = 0; i < 256; i += 4) {
        const u32 value = pci_read(pci_address, i);
        io_buffer[i] = (u8)value;
        io_buffer[i + 1] = (u8)(value >> 8);
        io_buffer[i + 2] = (u8)(value >> 16);
        io_buffer[i + 3] = (u8)(value >> 24);
    }
    outpd(0xcf8, saved);
    return write_file("PCI.BIN", io_buffer, 256);
}

static volatile u8 *map_physical(u32 base, u32 bytes)
{
    union REGPACK r;
    if (!base)
        return NULL;
    memset(&r, 0, sizeof(r));
    r.w.ax = 0x0800;
    r.w.bx = (u16)(base >> 16);
    r.w.cx = (u16)base;
    r.w.si = (u16)(bytes >> 16);
    r.w.di = (u16)bytes;
    intr(0x31, &r);
    if (r.x.flags & 1) return NULL;
    return (volatile u8 *)(((u32)r.w.bx << 16) | r.w.cx);
}

static int qualify_aperture(int capture, int temporary, u32 expected_lfb, int paired)
{
    u8 mode, debug, status_reg, mem_base;
    if (!io && !mmio) return 0;
    if (capture) {
        const u32 saved = inpd(0xcf8);
        u16 command_readback;
        access_command = (pci_command & ~7u) |
                         (paired && !pio_capture ? 3u : (io ? 1u : 2u) | (local ? 2u : 0u));
        pci_write_command(access_command);
        command_readback = (u16)pci_read(pci_address, 4);
        outpd(0xcf8, saved);
        if ((command_readback & 3u) != (access_command & 3u)) {
            fprintf(report, "aperture_cmd=%04X expected=%04X\n", command_readback, access_command);
            pci_write_command(pci_command);
            return 0;
        }
        delay(2);
    }
    mode = in8(MODE);
    debug = in8(DEBUG);
    status_reg = in8(STATUS);
    mem_base = in8(0x5e);
    if ((mode & 0xf0u) == 0u && (debug & 0xc0u) == 0u && status_reg != 0xffu &&
        (!temporary || mem_base == (expected_lfb >> 24))) {
        if (!capture) return 1;
        {
            /* StateIndex selects a readback register. Changing it does not
             * inject an instruction or change the state of the engine. */
            const u8 saved = in8(STATE_INDEX);
            u8 ir, pc;
            out8(STATE_INDEX, DECODE_IR);
            ir = in8(STATE_INDEX);
            out8(STATE_INDEX, DECODE_IR + 1);
            pc = in8(STATE_INDEX);
            out8(STATE_INDEX, saved);
            if (ir == DECODE_IR && pc == DECODE_IR + 1) return 1;
            fprintf(report, "aperture_state_index=%02X,%02X\n", ir, pc);
        }
    }
    fprintf(report, "aperture_unresponsive=%s io=%04X mode=%02X debug=%02X status=%02X mem_base=%02X\n",
            io ? "IO" : "MMIO", io, mode, debug, status_reg, mem_base);
    if (capture) pci_write_command(pci_command);
    return 0;
}

static int open_paired_apertures(int *any_window)
{
    struct pci_apertures aperture;
    uint32_t rejected = 0;
    unsigned attempt;
    for (attempt = 0; attempt < 2; ++attempt) {
        unsigned transport;
        if (!pci_assign_all_verite(pci_address, report, rejected, &aperture)) break;
        *any_window = 1;
        for (transport = 0; transport < 2; ++transport) {
            const int ports = transport == (pio_capture ? 0u : 1u);
            io = ports ? (u16)aperture.io : 0;
            mmio = ports ? NULL : map_physical(aperture.mmio, 0x40000UL);
            local = ports || force_fifo || pio_capture ? NULL :
                    map_physical(aperture.framebuffer, 0x200000UL);
            if (qualify_aperture(1, 1, aperture.framebuffer, 1)) return 1;
            pci_report_verite_path(report);
        }
        pci_release_verite();
        rejected = aperture.mmio;
    }
    return 0;
}

static int open_apertures(int capture)
{
    const u16 firmware_io = io;
    const int needs_bars = capture && force_fifo != 2 && !lfb_bar;
    const unsigned last_space = needs_bars && !pio_capture ? PCI_REG_FULL : PCI_REG_IO;
    const int can_pair = needs_bars && !firmware_io && !mmio_bar;
    const int ports_first = pio_capture && force_fifo != 2;
    volatile u8 *firmware_vram = NULL;
    int any_window = 0;
    unsigned kind;
    if (!pio_capture && can_pair && open_paired_apertures(&any_window)) {
        failure = NULL;
        return 1;
    }
    if (capture && !force_fifo && !pio_capture)
        firmware_vram = map_physical(lfb_bar, 0x200000UL);
    for (kind = force_fifo == 2 ? PCI_REG_IO : PCI_REG_MMIO; kind <= last_space; ++kind) {
        const enum pci_register_space space = (enum pci_register_space)
            (ports_first && kind <= PCI_REG_IO ? PCI_REG_IO - kind : kind);
        const int ports = space == PCI_REG_IO;
        const u32 firmware_base = ports ? firmware_io : space == PCI_REG_MMIO ? mmio_bar : 0;
        u32 rejected = firmware_base;
        unsigned attempt;
        for (attempt = 0; attempt < (capture ? 3u : 1u); ++attempt) {
            uint32_t base;
            u32 expected_lfb = lfb_bar;
            if (attempt == 0) {
                base = firmware_base;
                if (!base || (!capture && !(pci_command & (ports ? 1u : 2u)))) continue;
            } else if (!pci_assign_verite(pci_address, report, space, rejected, &base)) {
                break;
            }
            io = ports ? (u16)base : 0;
            local = firmware_vram;
            if (space == PCI_REG_FULL) {
                mmio = map_physical(base + 0x1000000UL, 0x40000UL);
                expected_lfb = base;
                if (!force_fifo && !pio_capture) local = map_physical(base, 0x200000UL);
            } else {
                mmio = ports ? NULL : map_physical(base, 0x40000UL);
            }
            any_window = 1;
            if (qualify_aperture(capture, attempt != 0, expected_lfb, 0)) {
                failure = NULL;
                return 1;
            }
            if (attempt != 0) pci_report_verite_path(report);
            pci_release_verite();
            rejected = base;
        }
    }
    if (pio_capture && can_pair && open_paired_apertures(&any_window)) {
        failure = NULL;
        return 1;
    }
    io = firmware_io;
    mmio = local = NULL;
    failure = any_window ? "V2200 register window did not respond" :
                           "No available PCI register window for the V2200";
    return 0;
}

static void read_identity(void)
{
    static const u8 words[] = {
        SCLK_PLL, PCLK_PLL, MEM_CTL, MEM_DIAG, BANK, CRTC_CTL, CRTC_H, CRTC_V,
        FRAME_A, FRAME_B, CRTC_PITCH, CRTC_STATUS, CURSOR_BASE, VIN_EVEN, VIN_ODD
    };
    static const u8 bytes[] = {FIFO_IN, FIFO_OUT, COMM, MEM_ENDIAN, DEBUG,
                               LOW_WATER, STATUS, VGA_EXT, MODE, SCRATCH + 1};
    unsigned i;
    fprintf(report, "native_access=%s io_base=%04X intr=%04X intr_en=%04X\n",
            io ? "PCI_IO" : "PCI_MMIO", io, in16(INTR), in16(INTR_EN));
    for (i = 0; i < sizeof(bytes); ++i)
        fprintf(report, "io_%02X=%02X\n", bytes[i], in8(bytes[i]));
    for (i = 0; i < sizeof(words); ++i)
        fprintf(report, "io_%02X=%08lX\n", words[i], in32(words[i]));
}

static void save_device(int video)
{
    old_mode = in8(MODE);
    old_endian = in8(MEM_ENDIAN) & 3u;
    old_debug = in8(DEBUG);
    old_index = in8(STATE_INDEX);
    old_low_water = in8(LOW_WATER);
    old_intr_en = in16(INTR_EN);
    old_bank = in32(BANK);
    old_ctl = in32(CRTC_CTL);
    old_h = in32(CRTC_H);
    old_v = in32(CRTC_V);
    old_frame = in32(FRAME_A);
    old_pitch = in32(CRTC_PITCH);
    old_pclk = in32(PCLK_PLL);
    old_diag = in32(MEM_DIAG);
    if (video) {
        old_vin_even = in32(VIN_EVEN);
        old_vin_odd = in32(VIN_ODD);
    }
}

static void restore_device(int video)
{
    out8(DEBUG, HOLD);
    out8(MODE, 0);
    out32(MEM_DIAG, old_diag);
    if (video) {
        out32(VIN_EVEN, old_vin_even);
        out32(VIN_ODD, old_vin_odd);
    }
    out32(BANK, old_bank);
    out8(MEM_ENDIAN, old_endian);
    out32(PCLK_PLL, old_pclk);
    out32(CRTC_H, old_h);
    out32(CRTC_V, old_v);
    out32(CRTC_PITCH, old_pitch);
    out32(FRAME_A, old_frame);
    out32(CRTC_CTL, old_ctl);
    out8(LOW_WATER, old_low_water);
    out8(STATE_INDEX, old_index);
    out8(MODE, old_mode);
    out16(INTR, 0x1fff);
    out16(INTR_EN, old_intr_en);
    /* Returning to the DOS VGA console leaves our uploaded program held. */
    out8(DEBUG, (old_debug & 8u) | HOLD);
    pci_write_command(pci_command);
}

static int vram_transfer(enum transfer_op op, u32 address, u32 *words, unsigned count);
static int fifo_put(u32 value);
static int reset_risc(u8 external_reset);

static int copy_from_vram(const char *name, u32 address, u32 count)
{
    FILE *f = fopen(name, "wb");
    if (!f) return 0;
    while (count) {
        unsigned i;
        const unsigned chunk = count < sizeof(io_buffer) ? (unsigned)count : sizeof(io_buffer);
        if (local) {
            for (i = 0; i < chunk; ++i) io_buffer[i] = local[address + i];
        } else {
            if (!vram_transfer(TRANSFER_READ, address, transfer_words, chunk / 4)) {
                fclose(f);
                return 0;
            }
            for (i = 0; i < chunk; ++i)
                io_buffer[i] = (u8)(transfer_words[i / 4] >> (24 - 8 * (i & 3)));
        }
        if (fwrite(io_buffer, 1, chunk, f) != chunk) {
            fclose(f);
            return 0;
        }
        address += chunk;
        count -= chunk;
    }
    return fclose(f) == 0;
}

static u32 instruction(unsigned op, unsigned d, unsigned s2, unsigned s1)
{
    return ((u32)op << 24) | ((u32)d << 16) | ((u32)s2 << 8) | s1;
}

static void emit(u32 word)
{
    if (used >= sizeof(code) / sizeof(code[0])) {
        failure = "RISC program exceeded its scratch area";
        return;
    }
    code[used++] = word;
}

static void load(unsigned reg, u32 value)
{
    if (value <= 0xffffUL) {
        emit(instruction(OP_LI, reg, (unsigned)(value >> 8), (u8)value));
    } else {
        emit(instruction(OP_LUI, reg, (u8)(value >> 24), (u8)(value >> 16)));
        if ((value >> 8) & 255)
            emit(instruction(OP_ADD256, reg, reg, (u8)(value >> 8)));
        if (value & 255)
            emit(instruction(OP_ADDI, reg, reg, (u8)value));
    }
}

static void move(unsigned dest, unsigned source)
{
    emit(instruction(OP_ADD, dest, 0, source));
}

static void nops(unsigned count)
{
    while (count--) emit(0);
}

static void relative_jump(unsigned target)
{
    const long off = (long)target - (long)(used + 1);
    emit(0x68000000UL | ((u32)off & 0xffffffUL));
    nops(1);
}

static void absolute_jump(u32 address)
{
    emit(0x6c000000UL | (address >> 2));
    nops(1);
}

static void branch_nz(unsigned reg, unsigned target)
{
    const long off = (long)target - (long)(used + 1);
    emit(0x61000000UL | ((u32)(u16)off << 8) | reg);
    nops(1);
}

static int poll_again(clock_t start, u32 tries)
{
    return tries < POLL_LIMIT &&
           ((tries & 15u) || (u32)clock() - (u32)start < POLL_SECONDS * CLOCKS_PER_SEC);
}

static int wait_status(u8 mask, u8 *last)
{
    const clock_t start = clock();
    u8 value = 0xffu;
    u32 tries;
    for (tries = 0; poll_again(start, tries); ++tries) {
        value = in8(STATUS);
        if (value == 0xffu || (value & mask) == mask) break;
    }
    if (last) *last = value;
    return value != 0xffu && (value & mask) == mask;
}

static int hold(void)
{
    out8(DEBUG, HOLD);
    if (wait_status(STATUS_HELD | STATUS_IDLE, NULL)) return 1;
    failure = "Timed out waiting for RISCHeld";
    return 0;
}

static u8 wait_debug(u8 mask, u8 expected)
{
    const clock_t start = clock();
    u8 value = 0xffu;
    u32 tries;
    for (tries = 0; poll_again(start, tries); ++tries) {
        value = in8(DEBUG);
        if (value == 0xffu || (value & mask) == expected) break;
    }
    return value;
}

static int load_decode_ir(u32 word)
{
    u32 readback = ~word, tries;
    clock_t start;
    out8(STATE_INDEX, DECODE_IR);
    out32(STATE_DATA, word);
    start = clock();
    for (tries = 0; poll_again(start, tries); ++tries) {
        readback = in32(STATE_DATA);
        if (readback == word) return 1;
    }
    fprintf(report, "step_ir_write=%08lX readback=%08lX\n", word, readback);
    failure = "Decode instruction did not echo";
    return 0;
}

static int step_word(u32 word)
{
    const u8 saved_index = in8(STATE_INDEX);
    const u8 before = in8(DEBUG);
    u8 debug = before, status_readback = 0xffu;
    u32 tries;
    u8 step_debug;
    int held = 0;
    int ok = 0;
    step_pending = 0;
    step_lost_hold = 0;
    /* Central services assert HoldRISC before every forced step. Let the
     * current instruction drain, and leave any pending step alone. */
    if (debug != 0xffu && (debug & STEP))
        debug = wait_debug(STEP, 0);
    if (debug != 0xffu && !(debug & (SOFT_RESET | STEP))) {
        out8(DEBUG, (debug & DEBUG_SCRATCH) | HOLD);
        held = wait_status(STATUS_HELD | STATUS_IDLE, &status_readback);
        debug = in8(DEBUG);
    } else {
        status_readback = in8(STATUS);
    }
    if (!held || (debug & (HOLD | STEP | SOFT_RESET)) != HOLD) {
        step_pending = debug != 0xffu && (debug & STEP) != 0;
        step_lost_hold = status_readback == STATUS_ENGINES_IDLE &&
                         (debug & (HOLD | STEP | SOFT_RESET)) == HOLD;
        fprintf(report, "step_not_ready ir=%08lX debug=%02X->%02X status=%02X\n",
                word, before, debug, status_readback);
        failure = "RISC was not held and idle before instruction injection";
        return 0;
    }
    for (tries = 0; tries < 3u; ++tries)
        (void)in32(STATE_DATA);
    if (!load_decode_ir(word)) goto done;
    out8(DEBUG, (debug & DEBUG_SCRATCH) | HOLD | STEP);
    ++injected_steps;
    /* Drain the host interface before checking completion, as Rendition's
     * central services do after writing StepRISC. */
    (void)in32(STATE_DATA);
    step_debug = wait_debug(HOLD | STEP, HOLD);
    ok = (step_debug & (HOLD | STEP)) == HOLD;
    if (!ok) {
        status_readback = in8(STATUS);
        step_pending = step_debug != 0xffu && (step_debug & STEP) != 0;
        fprintf(report, "step_timeout ir=%08lX debug=%02X status=%02X\n",
                word, step_debug, status_readback);
        failure = "Timed out waiting for injected instruction";
    }
done:
    out8(STATE_INDEX, saved_index);
    return ok;
}

static int drain_risc_pipeline(void)
{
    return step_word(0) && step_word(0) && step_word(0);
}

static int start_at(u32 address)
{
    if (!hold() || !drain_risc_pipeline() ||
        !step_word(0x6c000000UL | (address >> 2)) || !step_word(0))
        return 0;
    out16(INTR, 0x1fff);
    out8(DEBUG, 0);
    return 1;
}

static int run_code(void)
{
    u32 first;
    if (failure || (!monitor_running && !hold())) return 0;
    if (monitor_running) {
        if (!used || code[used - 1] != RISC_HALT) {
            failure = "The RISC test has no return to the resident monitor";
            return 0;
        }
        --used;
        absolute_jump(MONITOR_BASE);
        if (failure) return 0;
    }
    if (program_slot >= slot_limit || slot_offset + used * 4u > slot_size) {
        failure = "No unused RISC code slots remain";
        return 0;
    }
    program_pc = program_base + (u32)program_slot++ * slot_size + slot_offset;
    if (!vram_transfer(TRANSFER_WRITE, program_pc, code, used) ||
        !vram_transfer(TRANSFER_READ, program_pc, &first, 1))
        return 0;
    if (first != code[0]) {
        failure = "VRAM did not retain the uploaded RISC program";
        return 0;
    }
    if (display_phase) {
        const clock_t start = clock();
        u32 tries;
        display_gate = 0;
        for (tries = 0; tries < POLL_LIMIT && (u32)clock() - (u32)start < CLOCKS_PER_SEC;
             ++tries) {
            unsigned lines, blank;
            launch_crtc = in32(CRTC_STATUS);
            lines = (launch_crtc >> 11) & 2047u;
            blank = (launch_crtc & 0x00c00000UL) != 0;
            if (blank == (display_phase == 2) && lines >= (blank ? 2u : 16u)) {
                display_gate = 1;
                break;
            }
        }
    }
    return monitor_running ? fifo_put(program_pc) : start_at(program_pc);
}

static u32 fifo_swap_word(u32 value, unsigned swap)
{
    if (swap == 1 || swap == 2)
        value = ((value & 0xff00ff00UL) >> 8) | ((value & 0x00ff00ffUL) << 8);
    if (swap == 1 || swap == 3)
        value = (value << 16) | (value >> 16);
    return value;
}

static int fifo_put(u32 value)
{
    const clock_t start = clock();
    u32 tries;
    for (tries = 0; poll_again(start, tries); ++tries) {
        const u8 free = in8(FIFO_IN);
        if (free == 0xffu) break;
        if (free & 31u) {
            value = fifo_swap_word(value, fifo_write_swap);
            if (io)
                outpd(io + fifo_write_lane * 4, value);
            else
                *(volatile u32 *)(mmio + (u32)fifo_write_lane * 0x8000UL) = value;
            return 1;
        }
    }
    failure = "Input FIFO did not accept a word";
    return 0;
}

static int fifo_get(u32 *value)
{
    const clock_t start = clock();
    u32 tries;
    u8 pending = 0xffu;
    for (tries = 0; poll_again(start, tries); ++tries) {
        pending = in8(FIFO_OUT);
        if (pending == 0xffu) break;
        if (pending & 7u) {
            *value = in32(FIFO);
            return 1;
        }
    }
    fprintf(report, "fifo_timeout in_free=%02X out_count=%02X debug=%02X status=%02X\n",
            in8(FIFO_IN), pending, in8(DEBUG), in8(STATUS));
    failure = "No reply in the RISC output FIFO";
    return 0;
}

static int wait_fifo_marker(u32 expected, const char *step)
{
    u32 reply;
    if (!fifo_get(&reply)) {
        const char *saved_failure = failure;
        const u8 status_readback = in8(STATUS);
        fprintf(report, "fifo_handshake_timeout=%s wanted=%08lX\n", step, expected);
        if (status_readback != 0xffu &&
            (status_readback & (STATUS_IDLE | STATUS_INPUT_STALL)) ==
                (STATUS_IDLE | STATUS_INPUT_STALL) && hold()) {
            const u8 index = in8(STATE_INDEX);
            out8(STATE_INDEX, DECODE_PC);
            fprintf(report, "fifo_wait_pc=%08lX\n", in32(STATE_DATA));
            out8(STATE_INDEX, index);
        }
        failure = saved_failure;
        return 0;
    }
    if (reply == expected) return 1;
    fprintf(report, "fifo_handshake=%s reply=%08lX wanted=%08lX\n", step, reply, expected);
    failure = "Unexpected RISC FIFO handshake reply";
    return 0;
}

static int wait_monitor(void)
{
    return wait_fifo_marker(MONITOR_READY, "monitor_ready");
}

static int finish_job(void)
{
    return monitor_running ? wait_monitor() : hold();
}

static u32 transfer_entry(enum transfer_op op)
{
    return TRANSFER_BASE + (u32)op * 0x100UL;
}

static int step_load(unsigned dest, u32 value)
{
    return step_word(instruction(OP_LUI, dest, (u8)(value >> 24), (u8)(value >> 16))) &&
           step_word(instruction(OP_ADD256, dest, dest, (u8)(value >> 8))) &&
           step_word(instruction(OP_ADDI, dest, dest, (u8)value));
}

static int read_risc_register(unsigned source, u32 *value)
{
    const u8 saved_index = in8(STATE_INDEX);
    /* An unexecuted ADD exposes its S1 operand through StateData. */
    const int ok = load_decode_ir(instruction(OP_ADD, 0, 0, source));
    if (ok) {
        out8(STATE_INDEX, DECODE_S1);
        (void)in8(STATE_INDEX);
        *value = in32(STATE_DATA);
    }
    out8(STATE_INDEX, saved_index);
    return ok;
}

static int check_stepped_fifo(void)
{
    const u32 marker = 0x5632464fUL;
    u32 reply;
    if (!step_load(186, marker) || !step_word(instruction(OP_ADD, R_FIFO, 0, 186)) ||
        !drain_risc_pipeline() || !fifo_get(&reply))
        return 0;
    fprintf(report, "stepped_fifo=%08lX\n", reply);
    if (reply == marker) return 1;
    failure = "Single-stepped FIFO test returned the wrong word";
    return 0;
}

/* FIFOInFree can saturate at 31 both before and after the first write.
 * Observe the RISC's nonempty flag while it is held instead. */
static int enqueue_test_word(u32 word)
{
    unsigned tries;
    if (!fifo_put(word)) return -1;
    for (tries = 0; tries < 64u; ++tries) {
        u32 flags;
        if (!read_risc_register(R_FLAG, &flags)) return -1;
        if (flags & RISC_FIFO_IN_READY) return 1;
        delay(1);
    }
    return 0;
}

static int receive_test_word(u32 *word)
{
    u32 flags;
    if (!step_word(instruction(OP_ADD, 186, 0, R_FIFO)) || !drain_risc_pipeline() ||
        !read_risc_register(186, word) || !read_risc_register(R_FLAG, &flags))
        return 0;
    if (!(flags & RISC_FIFO_IN_READY)) return 1;
    failure = "RISC did not consume the PCI FIFO test word";
    return 0;
}

static int check_fifo_input(void)
{
    const u32 pattern = 0xa6395c17UL, confirm = 0xd068b34fUL;
    u32 flags, readback;
    unsigned lane, swap;
    int accepted = 0;
    if (!hold() || !read_risc_register(R_FLAG, &flags)) return 0;
    if (flags & RISC_FIFO_IN_READY) {
        failure = "PCI FIFO was not empty before the input test";
        return 0;
    }
    for (lane = 0; lane < 4; ++lane) {
        fifo_write_lane = lane;
        accepted = enqueue_test_word(pattern);
        if (accepted) break;
    }
    if (accepted != 1 || !receive_test_word(&readback)) {
        if (!failure) failure = "No confirmed delivery into the PCI input FIFO";
        return 0;
    }
    for (swap = 0; swap < 4 && fifo_swap_word(readback, swap) != pattern; ++swap)
        ;
    fprintf(report, "fifo_input_test lane=%u sent=%08lX received=%08lX swap=%u\n",
            lane, pattern, readback, swap);
    if (swap == 4) {
        failure = "PCI FIFO input data was corrupted";
        return 0;
    }
    fifo_write_swap = swap;
    if (enqueue_test_word(confirm) != 1 || !receive_test_word(&readback) ||
        readback != confirm) {
        if (!failure) failure = "PCI FIFO input did not pass the second word check";
        return 0;
    }
    fprintf(report, "fifo_input_verified lane=%u swap=%u word=%08lX\n", lane, swap, readback);
    return 1;
}

static int publish_transfer_program(unsigned words)
{
    unsigned word;
    /* Read both halves of the first 16-byte line to drain pending stores,
     * then synchronize before the instruction fetch path sees this code. */
    if (!step_word(instruction(OP_LW, 188, 0, 184)) ||
        !step_word(instruction(OP_LW, 188, 2, 184)) ||
        !drain_risc_pipeline() ||
        !step_word(instruction(OP_SPRI, 0, 0, PIXEL_SYNC)) || !drain_risc_pipeline())
        return 0;
    for (word = 0; word < words; ++word) {
        u32 readback;
        if (!step_word(instruction(OP_LW, 188, word, 184)) || !drain_risc_pipeline() ||
            !read_risc_register(188, &readback))
            return 0;
        if (readback != code[word]) {
            fprintf(report, "fifo_loader_word=%u wanted=%08lX readback=%08lX\n",
                    word, code[word], readback);
            failure = "FIFO helper code did not read back from VRAM";
            return 0;
        }
    }
    return 1;
}

static void emit_transfer_words(enum transfer_op op)
{
    unsigned loop;
    if (op == TRANSFER_FILL) move(182, R_FIFO);
    loop = used;
    if (op == TRANSFER_READ) {
        emit(instruction(OP_LW, 182, 0, 180));
        nops(3);
        move(R_FIFO, 182);
    } else {
        if (op == TRANSFER_WRITE) move(182, R_FIFO);
        emit(instruction(OP_SW, 0, 182, 180));
    }
    emit(instruction(OP_ADDI, 180, 180, 4));
    emit(instruction(OP_SUBI, 181, 181, 1));
    branch_nz(181, loop);
    if (op != TRANSFER_READ) {
        /* Read the last written location and synchronize before publishing
         * any newly loaded instructions or reporting a completed write. */
        emit(instruction(OP_SUBI, 180, 180, 4));
        emit(instruction(OP_LW, 182, 0, 180));
        nops(3);
        emit(instruction(OP_SPRI, 0, 0, PIXEL_SYNC));
        nops(3);
    }
}

static void emit_transfer_body(enum transfer_op op)
{
    move(180, R_FIFO);
    move(181, R_FIFO);
    emit_transfer_words(op);
}

static int write_stepped_program(u32 address)
{
    unsigned word;
    if (failure || !step_load(184, address)) return 0;
    for (word = 0; word < used; ++word)
        if (!step_load(186, code[word]) || !step_word(instruction(OP_SW, word, 186, 184)))
            return 0;
    return drain_risc_pipeline() && publish_transfer_program(used);
}

static int install_transfer_programs(void)
{
    enum transfer_op op;
    if (!step_word(instruction(OP_ORI, R_FLAG, R_FLAG, ICACHE_OFF)) || !drain_risc_pipeline())
        return 0;
    for (op = TRANSFER_READ; op <= TRANSFER_FILL; ++op) {
        used = 0;
        emit_transfer_body(op);
        load(182, TRANSFER_DONE);
        move(R_FIFO, 182);
        emit(RISC_HALT);
        if (!write_stepped_program(transfer_entry(op))) {
            fprintf(report, "fifo_loader_failed op=%u entry=%08lX\n", op, transfer_entry(op));
            return 0;
        }
        fprintf(report, "fifo_loader_verified op=%u entry=%08lX words=%u\n",
                op, transfer_entry(op), used);
    }
    return 1;
}

static int install_resident_monitor(void)
{
    u32 monitor[128];
    unsigned words, i, reply_index, input_index;
    enum transfer_op op;
    used = 0;
    load(186, MONITOR_READY);
    reply_index = used;
    move(R_FIFO, 186);
    /* The next input can stall in decode while the host is waiting for
     * this output. Give the reply time to reach the FIFO first, as the
     * central-services monitor does before returning to its input loop. */
    nops(FIFO_REPLY_DRAIN);
    input_index = used;
    move(180, R_FIFO);
    emit(instruction(0x6f, 0, 0, 180)); /* Jump to the next job supplied by the host. */
    nops(1);
    for (op = TRANSFER_READ; op <= TRANSFER_FILL; ++op) {
        monitor_entries[op] = MONITOR_BASE + (u32)used * 4;
        emit_transfer_body(op);
        absolute_jump(MONITOR_BASE);
    }
    if (failure || used > sizeof(monitor) / sizeof(monitor[0])) {
        failure = "Resident monitor exceeded its reserved VRAM area";
        return 0;
    }
    words = used;
    memcpy(monitor, code, words * sizeof(monitor[0]));

    /* Only this small upload routine needs host-injected stores. Once it
     * starts, the monitor takes all transfers and commands through the FIFO. */
    used = 0;
    load(186, BOOTSTRAP_READY);
    move(R_FIFO, 186);
    load(180, MONITOR_BASE);
    load(181, words);
    emit_transfer_words(TRANSFER_WRITE);
    load(186, BOOTSTRAP_LOADED);
    move(R_FIFO, 186);
    absolute_jump(MONITOR_BASE);
    if (!step_word(instruction(OP_ORI, R_FLAG, R_FLAG, ICACHE_OFF)) ||
        !drain_risc_pipeline() || !write_stepped_program(TRANSFER_BASE)) {
        /* Recover the observed lost hold only before any executable has
         * started. Reset the card's RISC, then repeat the verified upload. */
        if (!step_lost_hold) return 0;
        phase("Recovering RISC hold before launching the monitor...");
        failure = NULL;
        if (!reset_risc(0) || !step_word(instruction(OP_ORI, R_FLAG, R_FLAG, ICACHE_OFF)) ||
            !drain_risc_pipeline() || !write_stepped_program(TRANSFER_BASE))
            return 0;
    }
    fprintf(report, "fifo_bootloader_verified words=%u\n", used);
    if (!start_at(TRANSFER_BASE) || !wait_fifo_marker(BOOTSTRAP_READY, "bootstrap_ready"))
        return 0;
    fputs("bootstrap_ready=ok\n", report);
    for (i = 0; i < words; ++i)
        if (!fifo_put(monitor[i])) return 0;
    if (!wait_fifo_marker(BOOTSTRAP_LOADED, "bootstrap_loaded")) return 0;
    fputs("bootstrap_loaded=ok\n", report);
    if (!wait_monitor()) return 0;
    monitor_running = 1;
    if (!vram_transfer(TRANSFER_READ, MONITOR_BASE, code, words)) return 0;
    if (memcmp(monitor, code, words * sizeof(monitor[0]))) {
        failure = "Resident RISC monitor did not read back from VRAM";
        return 0;
    }
    fprintf(report, "risc_monitor=online words=%u injected_steps=%u\n", words, injected_steps);
    fprintf(report, "monitor_fifo_reply=%08lX next_input=%08lX\n",
            MONITOR_BASE + (u32)reply_index * 4, MONITOR_BASE + (u32)input_index * 4);
    return 1;
}

static int vram_transfer(enum transfer_op op, u32 address, u32 *words, unsigned count)
{
    unsigned i;
    u32 reply;
    if (!count) return 1;
    if (local) {
        for (i = 0; i < count; ++i, address += 4) {
            volatile u8 *p = local + address;
            unsigned byte;
            if (op == TRANSFER_READ) {
                u32 value = 0;
                for (byte = 0; byte < 4; ++byte) value = (value << 8) | p[byte];
                words[i] = value;
            } else {
                const u32 value = words[op == TRANSFER_FILL ? 0 : i];
                for (byte = 0; byte < 4; ++byte) p[byte] = (u8)(value >> (24 - byte * 8));
            }
        }
        return 1;
    }
    if (!(monitor_running ? fifo_put(monitor_entries[op]) : start_at(transfer_entry(op))) ||
        !fifo_put(address) || !fifo_put(count))
        return 0;
    if (op == TRANSFER_FILL && !fifo_put(words[0])) return 0;
    for (i = 0; i < count && op != TRANSFER_FILL; ++i) {
        if (op == TRANSFER_READ ? !fifo_get(&words[i]) : !fifo_put(words[i]))
            return 0;
    }
    if (monitor_running) return wait_monitor();
    if (!fifo_get(&reply)) {
        fprintf(report, "transfer_missing_ack op=%u entry=%08lX address=%08lX words=%u\n",
                op, transfer_entry(op), address, count);
        return 0;
    }
    if (!hold()) return 0;
    if (reply == TRANSFER_DONE) return 1;
    fprintf(report, "transfer_reply=%08lX op=%u address=%08lX words=%u\n",
            reply, op, address, count);
    failure = "RISC VRAM transfer returned an unexpected reply";
    return 0;
}

static int vram_fill(u32 address, u32 value, unsigned count)
{
    return vram_transfer(TRANSFER_FILL, address, &value, count);
}

static void status(const char *name, const char *result)
{
    fprintf(report, "%s=%s\n", name, result);
    fflush(report);
}

static int run_dma(void)
{
    unsigned seg, i, offset, swap;
    union REGPACK mem;
    volatile u32 __far *command;
    volatile u8 __far *payload;
    int ok = 1;
    const char *saved_failure = failure;
    FILE *f = fopen("DMA.CSV", "w");
    if (!f) return 0;
    memset(&mem, 0, sizeof(mem));
    mem.w.ax = 0x0100;
    mem.w.bx = 0x20;
    intr(0x31, &mem);
    if (mem.x.flags & 1) {
        fclose(f);
        failure = "Cannot allocate conventional memory for DMA";
        return 0;
    }
    seg = mem.w.ax;
    command = MK_FP(mem.w.dx, 0);
    payload = MK_FP(mem.w.dx, 0x40);
    for (i = 0; i < 32; ++i) payload[i] = (u8)(0x10 + i);
    command[2] = 0;
    command[3] = 0x80000000UL;
    fprintf(f, "offset,swap,busy,intr,cmd_ptr,address,length,count,w0,w1,w2,w3\n");
    out8(LOW_WATER, 3);
    for (offset = 0; ok && offset <= 2; offset += 2) {
        for (swap = 0; ok && swap < 4; ++swap) {
            u32 words[4] = {0, 0, 0, 0};
            unsigned count = 0;
            u32 tries;
            clock_t start;
            u32 ptr = (u32)seg << 4;
            command[0] = ptr + 0x40 + offset;
            command[1] = 16u | swap;
            used = 0;
            move(128, R_FIFO);
            move(R_FIFO, 128);
            relative_jump(0);
            if (!run_code()) {
                ok = 0;
                break;
            }
            pci_write_command(access_command | 4u);
            out8(MODE, DMA_ENABLE);
            out16(INTR, INTR_DMA);
            out32(DMA_PTR, ptr);
            start = clock();
            for (tries = 0; poll_again(start, tries); ++tries)
                if (!(in32(DMA_PTR) & 1u)) break;
            ptr = in32(DMA_PTR);
            fprintf(f, "%u,%u,%u,%04X,%08lX,%08lX,%08lX",
                    offset, swap, (unsigned)(ptr & 1), in16(INTR), ptr,
                    in32(DMA_ADDR), in32(DMA_LEN));
            out8(MODE, 0);
            pci_write_command(access_command);
            if (ptr & 1u)
                out32(DMA_PTR, 0);
            for (tries = 0; count < 4 && tries < 4096UL; ++tries) {
                const u8 pending = in8(FIFO_OUT);
                if (pending == 0xffu) break;
                if (pending & 7u)
                    words[count++] = in32(FIFO);
            }
            fprintf(f, ",%u,%08lX,%08lX,%08lX,%08lX\n",
                    count, words[0], words[1], words[2], words[3]);
            if (!hold()) ok = 0;
            if (offset == 0 && count != 4) ok = 0;
        }
    }
    out8(MODE, 0);
    pci_write_command(access_command);
    mem.w.ax = 0x0101;
    intr(0x31, &mem);
    if (fclose(f)) ok = 0;
    if (!ok && failure == saved_failure) failure = "Aligned DMA baseline did not return four words";
    return ok;
}

static int save_rom(void)
{
    volatile u8 *bytes;
    const u32 base = rom_bar & 0xfffe0000UL;
    unsigned loop;
    u32 reply;
    if (!pio_capture && (access_command & 2) && base >= 0x100000UL &&
        (bytes = map_physical(base, 0x20000UL))) {
        volatile u8 *saved = local;
        int ok;
        pci_write_rom(rom_bar | 1u);
        local = bytes;
        ok = bytes[0] == 0x55 && bytes[1] == 0xaa &&
             copy_from_vram("OPTION.ROM", 0, 0x20000UL);
        local = saved;
        pci_write_rom(rom_bar);
        if (ok) return 1;
    }
    used = 0;
    load(160, 0xfffe0000UL);
    load(162, ROM_COPY);
    load(164, 0x8000UL);
    loop = used;
    emit(instruction(OP_LW, 166, 0, 160));
    emit(instruction(OP_SW, 0, 166, 162));
    emit(instruction(OP_ADDI, 160, 160, 4));
    emit(instruction(OP_ADDI, 162, 162, 4));
    emit(instruction(OP_SUBI, 164, 164, 1));
    branch_nz(164, loop);
    move(R_FIFO, 162);
    emit(RISC_HALT);
    return run_code() && fifo_get(&reply) && finish_job() &&
           reply == ROM_COPY + 0x20000UL &&
           copy_from_vram("RISCROM.BIN", ROM_COPY, 0x20000UL);
}

static int reset_risc(u8 external_reset)
{
    fprintf(report, "risc_reset external=%u\n", external_reset != 0);
    out8(DEBUG, HOLD | SOFT_RESET | external_reset);
    out8(STATE_INDEX, DECODE_PC);
    (void)in32(STATE_DATA);
    delay(2);
    out8(DEBUG, HOLD);
    if (!hold()) return 0;
    (void)in32(STATE_DATA);
    out8(MODE, 0);
    out8(MEM_ENDIAN, 1);
    return drain_risc_pipeline();
}

static int start_diagnostics(int video)
{
    phase("Saving Verite register state...");
    save_device(video);
    phase("Resetting and holding the Verite RISC...");
    out16(INTR_EN, 0);
    if (!reset_risc(0)) {
        /* Retry only the initial NOPs, before any program or VRAM writes. */
        if (!pio_capture || !step_pending) return 0;
        failure = NULL;
        phase("Retrying the RISC with the card's external reset...");
        if (!reset_risc(SOFT_X_RESET)) return 0;
    }
    fputs("risc_bootstrap=ok\n", report);
    if (video) out32(VIN_ODD, 0);
    if (!local) {
        phase("Verifying the single-stepped FIFO and VRAM loader...");
        if (!check_stepped_fifo()) return 0;
        if (pio_capture) {
            phase("Checking PCI input FIFO delivery...");
            if (!check_fifo_input()) return 0;
            phase("Starting the resident RISC monitor...");
            if (!install_resident_monitor()) return 0;
        } else if (!install_transfer_programs()) {
            return 0;
        }
    }
    phase("Executing the RISC signature program...");
    fprintf(report, "vram_transport=%s\n", local ? "PCI_FRAMEBUFFER" : "RISC_FIFO");
    used = 0;
    load(128, 0x56323230UL);
    move(R_FIFO, 128);
    emit(RISC_HALT);
    {
        u32 reply;
        if (!run_code() || !fifo_get(&reply)) return 0;
        fprintf(report, "risc_signature=%08lX\n", reply);
        if (reply != 0x56323230UL) {
            failure = "Unexpected RISC signature";
            return 0;
        }
    }
    return !monitor_running || wait_monitor();
}

static int seed_row(FILE *f, u32 input, unsigned shift_arg)
{
    u32 seed, scale, seg, result;
    if (!fifo_put(input) || !fifo_put(shift_arg) || !fifo_get(&seed) ||
        !fifo_get(&scale) || !fifo_get(&seg) || !fifo_get(&result)) return 0;
    return fprintf(f, "%08lX,%u,%04lX,%08lX,%lu,%08lX,%08lX\n",
                   input, shift_arg, seg >> 19, seed, scale, seg, result) > 0;
}

static int seed_sweep(void)
{
    enum { RECIPROCAL_BUCKETS = 4096, POWER_CASES = 32, END_CASES = 2 };
    unsigned i, loop;
    int ok = 1;
    FILE *f = fopen("SEED.CSV", "w");
    if (!f) return 0;
    fprintf(f, "input,s1,index,seed,scale,seg,shifted\n");
    used = 0;
    if (monitor_running) load(147, RECIPROCAL_BUCKETS + POWER_CASES + END_CASES);
    loop = used;
    move(128, R_FIFO);
    move(130, R_FIFO);
    emit(instruction(OP_SEED, 129, 128, 130));
    nops(4);
    move(R_FIFO, R_SEED);
    move(R_FIFO, R_SCALE);
    move(R_FIFO, R_SEG);
    move(R_FIFO, 129);
    /* The host reads all four replies before sending another input pair. */
    nops(FIFO_REPLY_DRAIN);
    if (monitor_running) {
        emit(instruction(OP_SUBI, 147, 147, 1));
        branch_nz(147, loop);
        emit(RISC_HALT);
    } else {
        relative_jump(loop);
    }
    ok = run_code();
    /* All 4096 normalized nonzero buckets, plus zero and power boundaries. */
    for (i = 0x1000; ok && i < 0x1000 + RECIPROCAL_BUCKETS; ++i)
        ok = seed_row(f, (u32)i << 19, 2);
    for (i = 0; ok && i < POWER_CASES; ++i)
        ok = seed_row(f, 1UL << i, i == 31 ? 2 : i == 30 ? 1 : 0);
    if (ok) ok = seed_row(f, 0xffffffffUL, 2) && seed_row(f, 0, 0);
    if (fclose(f)) ok = 0;
    if (ok && !finish_job()) ok = 0;
    return ok;
}

static int timing_case(FILE *f, const char *name, unsigned kind, unsigned flags,
                       unsigned display, unsigned repeat)
{
    unsigned i, loop;
    u32 start, end, result;
    used = 0;
    load(170, flags);
    move(R_FLAG, 170);
    nops(4);
    load(152, repeat);
    load(160, 0x2486);
    load(161, 4);
    load(162, 7);
    load(172, DATA_BASE + (kind == 7 ? 0x8000UL : 0));
    move(144, R_TIMER);
    loop = used;
    for (i = 0; i < 16; ++i) {
        if (kind < 3) {
            emit(instruction(OP_ADDI, 160, 160, 1));
            emit(instruction(OP_ADDI, kind == 1 ? 162 : 161, kind == 2 ? 160 : 161, 3));
        } else if (kind < 7) {
            emit(instruction(OP_LW, 160, kind == 3 ? 0 : kind == 5 ? i * 8 : i, 172));
            emit(instruction(OP_ADDI, 161, 160, 1));
        } else {
            emit(instruction(OP_SW, i, 160, 172));
            emit(instruction(OP_ADDI, 160, 160, 1));
        }
    }
    if (kind >= 6)
        emit(instruction(OP_ADDI, 172, 172, 64));
    emit(instruction(OP_SUBI, 152, 152, 1));
    branch_nz(152, loop);
    if (kind == 7) {
        emit(instruction(OP_SUBI, 172, 172, 4));
        emit(instruction(OP_LW, 161, 0, 172));
        nops(4);
    }
    move(145, R_TIMER);
    move(R_FIFO, 144);
    move(R_FIFO, 145);
    move(R_FIFO, 161);
    emit(RISC_HALT);
    if (!run_code() || !fifo_get(&start) || !fifo_get(&end) || !fifo_get(&result) ||
        !finish_job())
        return 0;
    fprintf(f, "%s,%u,%u,%u,%lu,%lu,%lu,%08lX\n",
            name, flags, display, repeat, start, end, end - start, result);
    return 1;
}

static void scanout(unsigned mode)
{
    out32(MEM_DIAG, (old_diag & ~2UL) | (mode ? 0 : 2UL));
}

static int cold_cache_case(FILE *f, unsigned lines, unsigned trial, unsigned flag)
{
    enum { WORDS_PER_LINE = 8, PASSES = 2 };
    unsigned i, loop, jump;
    u32 elapsed[PASSES];
    used = 0;
    load(170, flag);
    move(R_FLAG, 170);
    nops(4);
    emit(instruction(OP_ANDI, 146, R_FLAG, ICACHE_OFF));
    load(152, PASSES);
    load(160, 0);
    loop = used;
    move(144, R_TIMER);
    jump = used;
    relative_jump(used + 2);
    /* Leave a full line after the delay slot and enter the payload in
     * a taken jump. No instruction in the payload has executed before T0. */
    nops(WORDS_PER_LINE + (WORDS_PER_LINE - used % WORDS_PER_LINE) % WORDS_PER_LINE);
    code[jump] = 0x68000000UL | (used - jump - 1);
    for (i = 0; i < lines * WORDS_PER_LINE; ++i)
        emit(instruction(OP_ADDI, 160, 160, 1));
    move(145, R_TIMER);
    move(R_FIFO, 144);
    move(R_FIFO, 145);
    move(R_FIFO, 160);
    move(R_FIFO, 146);
    nops(FIFO_REPLY_DRAIN);
    emit(instruction(OP_SUBI, 152, 152, 1));
    branch_nz(152, loop);
    emit(RISC_HALT);
    if (!run_code())
        return 0;
    for (i = 0; i < PASSES; ++i) {
        u32 start, end, result, observed_flag;
        if (!fifo_get(&start) || !fifo_get(&end) || !fifo_get(&result) ||
            !fifo_get(&observed_flag))
            return 0;
        if (observed_flag != flag || result != (u32)lines * WORDS_PER_LINE * (i + 1)) {
            failure = "Cold-cache probe returned an unexpected Flag or instruction count";
            return 0;
        }
        elapsed[i] = end - start;
    }
    if (!finish_job())
        return 0;
    return fprintf(f, "%u,%u,%u,%05lX,%lu,%lu,%ld\n", flag, lines, trial, program_pc,
                   elapsed[0], elapsed[1], (long)(elapsed[0] - elapsed[1])) > 0;
}

static int run_cold_cache(void)
{
    static const unsigned lines[] = {0, 1, 4, 16, 32};
    unsigned bypass, size, trial;
    int ok = 1;
    FILE *f = fopen("COLD.CSV", "w");
    if (!f)
        return 0;
    scanout(0);
    fprintf(f, "flag,lines,trial,pc,first_cycles,second_cycles,delta\n");
    for (bypass = 0; ok && bypass < 2; ++bypass)
        for (size = 0; ok && size < sizeof(lines) / sizeof(lines[0]); ++size)
            for (trial = 1; ok && trial <= 3; ++trial)
                ok = cold_cache_case(f, lines[size], trial, bypass ? ICACHE_OFF : 0);
    return fclose(f) == 0 && ok;
}

static void configure_scanout(void)
{
    out32(CRTC_CTL, old_ctl & 0xe0UL);
    out32(PCLK_PLL, 0x0000aa2cUL);
    out32(CRTC_H, 79UL | (5UL << 9) | (11UL << 16) | (1UL << 21));
    out32(CRTC_V, 479UL | (32UL << 11) | (1UL << 17) | (9UL << 20));
    out32(CRTC_PITCH, 64);
    out32(FRAME_A, 0);
    out32(CRTC_CTL, (old_ctl & 0xe0UL) | 0x1c04UL);
}

static int run_timing(void)
{
    static const char *cases[] = {
        "opposite_bank", "same_bank", "dependent", "load_hot", "load_contiguous",
        "load_stride32", "load_stream", "store_stream"
    };
    unsigned i, clocks, display, base;
    int ok = 1;
    FILE *f = fopen("TIMING.CSV", "w");
    if (!f) return 0;
    fprintf(f, "case,flag,crtc,iterations,timer_start,timer_end,cycles,result\n");
    for (base = 0; ok && base < 4096; base += 1024) {
        for (i = 0; i < 1024; ++i) transfer_words[i] = 0x12340000UL + base + i;
        ok = vram_transfer(TRANSFER_WRITE, DATA_BASE + (u32)base * 4, transfer_words, 1024);
    }
    for (display = 0; ok && display < 2; ++display) {
        scanout(display);
        for (clocks = 0; ok && clocks < 2; ++clocks)
            for (i = 0; ok && i < sizeof(cases) / sizeof(cases[0]); ++i)
                ok = timing_case(f, cases[i], i, clocks ? 8 : 0, display, 256);
    }
    if (fclose(f)) ok = 0;
    return ok;
}

static void pixel_reg(unsigned reg, u32 value)
{
    load(186, value);
    emit(instruction(OP_SPRI, 0, 186, reg));
}

static void pixel_sync(void)
{
    emit(instruction(OP_SPRI, 0, 0, 31));
    nops(4);
}

static int engine_result(u32 *elapsed)
{
    u32 start, end;
    unsigned poll;
    pixel_sync();
    poll = used;
    emit(instruction(OP_ANDI, 243, R_FLAG, 2));
    branch_nz(243, poll);
    move(241, R_TIMER);
    move(R_FIFO, 240);
    move(R_FIFO, 241);
    emit(RISC_HALT);
    if (!run_code() || !fifo_get(&start) || !fifo_get(&end) || !finish_job())
        return 0;
    if (!wait_status(STATUS_ENGINES_IDLE, NULL)) {
        failure = "Graphics engines did not become idle";
        return 0;
    }
    *elapsed = end - start;
    return 1;
}

static int fill_sweep(void)
{
    static const unsigned counts[] = {16, 64, 256, 512};
    unsigned display, i;
    int ok = 1;
    FILE *f = fopen("FILL.CSV", "w");
    if (!f) return 0;
    fprintf(f, "crtc,pixels,cycles,first_word,last_word\n");
    for (display = 0; ok && display < 2; ++display) {
        scanout(display);
        for (i = 0; ok && i < sizeof(counts) / sizeof(counts[0]); ++i) {
            const u32 address = DATA_BASE + 0x1000UL * (i + 1);
            u32 cycles, first = 0, last = 0;
            used = 0;
            load(128, 4);
            load(129, ~0UL);
            load(130, 0x4a73b6e5UL);
            load(192, address);
            load(193, counts[i]);
            load(194, 0);
            load(195, 0);
            nops(4);
            move(240, R_TIMER);
            emit(instruction(0xe8, 196, 192, 194));
            ok = engine_result(&cycles);
            if (!ok) break;
            ok = vram_transfer(TRANSFER_READ, address, &first, 1) &&
                 vram_transfer(TRANSFER_READ, address + ((u32)counts[i] - 1) * 4, &last, 1);
            if (!ok) break;
            fprintf(f, "%u,%u,%lu,%08lX,%08lX\n", display, counts[i], cycles, first, last);
        }
    }
    if (fclose(f)) ok = 0;
    return ok;
}

static int raster_init(unsigned format, u32 address, u32 depth, unsigned mode)
{
    if (!vram_fill(address, 0x19321b37UL, 256) ||
        !vram_fill(depth, 0xffff0000UL, 256))
        return 0;
    used = 0;
    pixel_reg(1, 0);
    pixel_reg(3, 0x303030UL); /* 64-byte src, dst, z strides. */
    pixel_reg(4, address);
    pixel_reg(5, mode);
    pixel_reg(6, format);
    pixel_reg(7, ~0UL);
    pixel_reg(12, 0);
    pixel_reg(14, 16);
    pixel_reg(15, 16);
    pixel_reg(16, depth);
    pixel_reg(17, 0);
    pixel_reg(19, 0xff926db3UL);
    return 1;
}

static void emit_triangle(unsigned kind)
{
    unsigned i;
    for (i = 0; i < 48; ++i)
        move(128 + i, 0);
    load(128, 0x18000UL);
    load(129, 0x18000UL);
    load(144, 0x58000UL);
    load(145, 0x38000UL);
    load(161, 0x58000UL);
    load(158, 0x20000UL);
    load(174, 0xfffe0000UL);
    if (kind == 3) {
        load(130, 100UL << 11);
        load(146, 2UL << 11);
        load(162, 4UL << 11);
    }
    if (kind == 4) {
        load(132, 96UL << 16);
        load(134, 32UL << 16);
        load(135, 64UL << 16);
        load(148, 8UL << 16);
        load(164, 9UL << 16);
    }
    load(186, 11 | (kind == 3 ? 0x10 : kind == 4 ? 0x100 : 0));
    move(R_DRAW_CTL, 186);
    nops(4);
    move(240, R_TIMER);
    emit(0xfe000000UL);
}

static int emit_span(unsigned indexed)
{
    static const u32 palette[8] = {
        0xf80007e0UL, 0x001fffffUL, 0x07ff0000UL, 0xffe0f81fUL,
        0x00100800UL, 0x04008410UL, 0x12345678UL, 0x9abcdef0UL
    };
    unsigned i;
    if (indexed) {
        transfer_words[0] = 0x01234567UL;
        transfer_words[1] = 0x89abcdefUL;
        if (!vram_transfer(TRANSFER_WRITE, TEXTURE_BASE + 64, transfer_words, 2))
            return 0;
        pixel_reg(0, TEXTURE_BASE);
        pixel_reg(1, 0x18);
        pixel_reg(2, 0x1000fUL);
        for (i = 0; i < 8; ++i) pixel_reg(32 + i, palette[i]);
    }
    load(186, indexed ? 0x94 : 2);
    move(R_DRAW_CTL, 186);
    load(192, 0);
    load(193, 0x20000UL);
    load(194, 0x10000UL);
    load(195, 0);
    load(196, 0x100000UL);
    load(198, 0);
    load(199, 0);
    nops(4);
    emit(instruction(0xd8, 192, 192, 198));
    emit(instruction(0xd7, 196, 196, 198));
    if (indexed) {
        load(193, 0);
        load(194, 0x20000UL);
        load(195, 0x10000UL);
        load(208, 0x10000UL);
        load(209, 0x10000UL);
    }
    nops(4);
    move(240, R_TIMER);
    emit(indexed ? 0xf3e0c0d0UL : 0xf1c0c0c2UL);
    return 1;
}

static int raster_sweep(void)
{
    static const char *const cases[] = {
        "SPAN565.BIN", "SPAN32.BIN", "FLATTRI.BIN", "ZTRI.BIN",
        "GOURAUD.BIN", "PAL565.BIN"
    };
    unsigned i;
    int ok = 1;
    FILE *f = fopen("RASTER.CSV", "w");
    if (!f) return 0;
    fprintf(f, "file,dst_format,stride,bytes,cycles\n");
    scanout(0);
    for (i = 0; ok && i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const unsigned format = i == 0 ? 4 : 12;
        const u32 color = COLOR_BASE + (u32)i * 0x1000UL;
        const u32 depth = Z_BASE + (u32)i * 0x1000UL;
        u32 cycles;
        if (!raster_init(format, color, depth, i == 3 ? 0x1000cUL : 12)) {
            ok = 0;
            break;
        }
        if (i < 2 || i == 5)
            ok = emit_span(i == 5);
        else
            emit_triangle(i);
        if (ok) ok = engine_result(&cycles);
        if (ok) {
            ok = copy_from_vram(cases[i], color, 1024);
            fprintf(f, "%s,%u,64,1024,%lu\n", cases[i], format, cycles);
            if (i == 3 && ok) ok = copy_from_vram("DEPTH.BIN", depth, 1024);
        }
    }
    if (fclose(f)) ok = 0;
    return ok;
}

static u32 i2c_ctl;

static void i2c_lines(unsigned clk, unsigned data)
{
    unsigned i;
    out32(CRTC_CTL, i2c_ctl | (clk ? 0x40u : 0) | (data ? 0 : 0x20u));
    for (i = 0; i < 16; ++i) (void)in8(STATUS);
    if (clk) {
        for (i = 0; i < 255 && !(in32(CRTC_CTL) & 0x40u); ++i)
            ;
    }
}

static unsigned i2c_bit(unsigned data)
{
    unsigned bit;
    i2c_lines(0, data);
    i2c_lines(1, data);
    bit = (in32(CRTC_CTL) >> 7) & 1u;
    i2c_lines(0, data);
    return bit;
}

static void i2c_start(void)
{
    i2c_lines(0, 1);
    i2c_lines(1, 1);
    i2c_lines(1, 0);
    i2c_lines(0, 0);
}

static void i2c_stop(void)
{
    i2c_lines(0, 0);
    i2c_lines(1, 0);
    i2c_lines(1, 1);
}

static int i2c_write(u8 value)
{
    unsigned i;
    for (i = 0; i < 8; ++i)
        i2c_bit((value >> (7 - i)) & 1u);
    return !i2c_bit(1);
}

static u8 i2c_read(int last)
{
    unsigned i;
    u8 value = 0;
    for (i = 0; i < 8; ++i)
        value = (u8)((value << 1) | i2c_bit(1));
    i2c_bit(last);
    return value;
}

static int vpx_access(u8 reg, u16 *value, unsigned bytes, int read)
{
    int ok;
    i2c_start();
    ok = i2c_write(0x86) && i2c_write(reg);
    if (ok && read) {
        i2c_start();
        ok = i2c_write(0x87);
        if (ok) {
            *value = i2c_read(bytes == 1);
            if (bytes == 2) *value = (u16)((*value << 8) | i2c_read(1));
        }
    } else if (ok) {
        if (bytes == 2) ok = i2c_write((u8)(*value >> 8));
        if (ok) ok = i2c_write((u8)*value);
    }
    i2c_stop();
    return ok;
}

static int vpx_ready(void)
{
    unsigned tries;
    u16 value;
    for (tries = 0; tries < 16; ++tries) {
        if (!vpx_access(0x35, &value, 1, 1)) return 0;
        if (!(value & 7u)) return 1;
        delay(1);
    }
    return 0;
}

static int vpx_fp(u16 address, u16 *value, int read)
{
    return vpx_ready() && vpx_access(read ? 0x36 : 0x37, &address, 2, 0) &&
           vpx_ready() && vpx_access(0x38, value, 2, read);
}

static int vpx_snapshot(void)
{
    static const u8 direct[] = {0, 1, 2, 3, 0x35, 0xaa, 0xb5, 0xf2, 0xf8, 0xf9};
    static const u16 fp[] = {0x13, 0x15, 0x20, 0x21, 0x74, 0xcb, 0x120, 0x121, 0x122,
                            0x123, 0x124, 0x125, 0x134, 0x135, 0x136, 0x137, 0x138,
                            0x140, 0x141, 0x150, 0x153, 0x154, 0x157};
    const u32 ctl = in32(CRTC_CTL);
    u16 chip_lo, chip_hi, value;
    unsigned i;
    FILE *f;
    int found;
    i2c_ctl = ctl & ~0xe0UL;
    found = vpx_access(1, &chip_hi, 1, 1) && vpx_access(2, &chip_lo, 1, 1) &&
            chip_hi == 0x30u && chip_lo == 0x72u;
    f = fopen("VPX.TXT", "w");
    if (f) {
        fprintf(f, "VPX 3225D at I2C address 43h: %s\n", found ? "found" : "not detected");
        if (found) {
            for (i = 0; i < sizeof(direct); ++i)
                if (vpx_access(direct[i], &value, 1, 1)) fprintf(f, "direct %02X=%02X\n", direct[i], value);
            for (i = 0; i < sizeof(fp) / sizeof(fp[0]); ++i)
                if (vpx_fp(fp[i], &value, 1)) fprintf(f, "fp %03X=%04X\n", fp[i], value);
        }
        fclose(f);
    }
    out32(CRTC_CTL, ctl);
    return found;
}

static int capture_video(int pal)
{
    enum { STRIDE = 1536, MAX_LINES = 313 };
    const u32 even = 0x100000UL, odd = 0x180000UL;
    const u32 size = (u32)STRIDE * MAX_LINES;
    static const u16 address[] = {0x20, 0x21, 0x120, 0x121, 0x122, 0x123, 0x124, 0x125,
                                  0x126, 0x127, 0x128, 0x150, 0x153, 0x154, 0x140};
    u16 values[] = {0, 0x220, 23, 288, 288, 0, 640, 640,
                    0, 127, 32, 0x82, 0, 0x200, 0xc20};
    u16 previous[sizeof(address) / sizeof(address[0])];
    u16 saved_oena, saved_llc, word, intrs;
    unsigned i, programmed = 0;
    u32 ticks;
    int ok = 0;
    int lines_restored = 1;
    struct diskfree_t free_space;
    if (_dos_getdiskfree(0, &free_space) ||
        (u32)free_space.avail_clusters * free_space.sectors_per_cluster * free_space.bytes_per_sector < 2 * size) {
        failure = "Need 1 MB free on the boot media for video fields";
        return 0;
    }
    if (!vpx_snapshot()) {
        failure = "VPX 3225D did not respond on the DDC bus";
        return 0;
    }
    i2c_ctl = in32(CRTC_CTL) & ~0xe0UL;
    values[0] = pal ? 0 : 1;
    values[2] = pal ? 23 : 20;
    values[3] = values[4] = pal ? 288 : 240;
    if (!vpx_access(0xf2, &saved_oena, 1, 1) || !vpx_access(0xaa, &saved_llc, 1, 1)) goto done;
    for (i = 0; i < sizeof(address) / sizeof(address[0]); ++i)
        if (!vpx_fp(address[i], &previous[i], 1)) goto done;
    for (i = 0; i < sizeof(address) / sizeof(address[0]); ++i) {
        if (!vpx_fp(address[i], &values[i], 0)) goto restore_vpx;
        ++programmed;
    }
    word = 0x40;
    if (!vpx_access(0xaa, &word, 1, 0)) goto restore_vpx;
    word = 0x0d;
    if (!vpx_access(0xf2, &word, 1, 0)) goto restore_vpx;
    if (!vram_fill(even, 0xcdcdcdcdUL, size / 4) ||
        !vram_fill(odd, 0xcdcdcdcdUL, size / 4))
        goto restore_vpx;
    out16(INTR, 0x0300);
    out32(VIN_EVEN, (even >> 3) | 0x4b000000UL);
    out32(VIN_ODD, (odd >> 3) | 0x59000000UL);
    for (ticks = 0; ticks < 400UL && (in16(INTR) & 0x0300u) != 0x0300u; ++ticks)
        delay(5);
    intrs = in16(INTR);
    out32(VIN_ODD, in32(VIN_ODD) & 0x3fffffffUL);
    fprintf(report, "video_standard=%s stride=%u field_lines=%u interrupts=%04X\n",
            pal ? "PAL" : "NTSC", STRIDE, MAX_LINES, intrs);
    if (intrs & 0x0100u) ok = copy_from_vram("EVEN.BIN", even, size);
    if (intrs & 0x0200u) ok = copy_from_vram("ODD.BIN", odd, size) && ok;
    ok = ok && (intrs & 0x0300u) == 0x0300u;
    if (!ok) failure = "Video fields incomplete. See BOARD.TXT";
restore_vpx:
    for (i = 0; i < programmed; ++i) {
        word = previous[i];
        if (address[i] == 0x140) word |= 0xc20u;
        if (!vpx_fp(address[i], &word, 0)) lines_restored = 0;
    }
    if (!vpx_access(0xaa, &saved_llc, 1, 0)) lines_restored = 0;
    if (!vpx_access(0xf2, &saved_oena, 1, 0)) lines_restored = 0;
done:
    if (!ok && !failure) failure = "Could not program the VPX capture window";
    if (!lines_restored) fprintf(report, "vpx_restore=incomplete\n");
    return ok;
}

static int create_run(char *name)
{
    unsigned n, attributes;
    mkdir("CAPTURE");
    for (n = 1; n <= 9999; ++n) {
        sprintf(name, "CAPTURE\\RUN%04u", n);
        if (!_dos_getfileattr(name, &attributes)) continue;
        if (mkdir(name) != 0 || chdir(name) != 0) return 0;
        return 1;
    }
    return 0;
}

#include "timing.inc"

int main(int argc, char **argv)
{
    char output[24], original[128];
    int capture, video, rom_only, cold, timing, silicon, ok;
    if (argc != 2 || (stricmp(argv[1], "INFO") && stricmp(argv[1], "CAPTURE") &&
                      stricmp(argv[1], "FIFO") && stricmp(argv[1], "PORTS") && stricmp(argv[1], "PIO") &&
                      stricmp(argv[1], "ROM") && stricmp(argv[1], "COLD") && stricmp(argv[1], "TIMING") &&
                      stricmp(argv[1], "NTSC") && stricmp(argv[1], "PAL"))) {
        puts("V2200 INFO     - Inventory the PCI card and registers.");
        puts("V2200 CAPTURE  - Run the low-level silicon tests from clean DOS.");
        puts("V2200 PORTS    - Use PCI I/O ports and the FIFO for capture.");
        puts("V2200 PIO      - Use PCI I/O and FIFO capture with PCI DMA off.");
        puts("V2200 ROM      - Read the card ROM in a separate FIFO run.");
        puts("V2200 COLD     - Time ordinary cold instruction-cache fills.");
        puts("V2200 TIMING   - Measure memory contention, clocks, and graphics pacing.");
        puts("V2200 NTSC/PAL - Capture fields from a connected VPX decoder.");
        return 1;
    }
    video = !stricmp(argv[1], "NTSC") || !stricmp(argv[1], "PAL");
    rom_only = !stricmp(argv[1], "ROM");
    cold = !stricmp(argv[1], "COLD");
    timing = !stricmp(argv[1], "TIMING");
    silicon = !video && !rom_only && !cold && !timing;
    capture = stricmp(argv[1], "INFO") != 0;
    pio_capture = rom_only || cold || timing || !stricmp(argv[1], "PIO");
    if (cold)
        program_base = COLD_CODE_BASE;
    force_fifo = timing || !stricmp(argv[1], "PIO") || !stricmp(argv[1], "PORTS") ?
                 2 : !stricmp(argv[1], "FIFO");
    if (!getcwd(original, sizeof(original)) || !create_run(output)) {
        puts("Cannot create a capture directory on this disk.");
        return 1;
    }
    report = fopen("BOARD.TXT", "w");
    if (!report) {
        chdir(original);
        puts("Cannot open the board log.");
        return 1;
    }
    fprintf(report, "Verite V2x00 hardware capture kit v18\n");
    printf("V2200 %s. Results: %s\n", argv[1], output);
    phase("Checking PCI devices and bridge status...");
    ok = find_card();
    if (ok && capture) {
        int asm_bridge;
        phase("Checking Verite PCI configuration and BAR readback...");
        failure = pci_prepare_verite(pci_address, report, &asm_bridge);
        ok = failure == NULL;
        pio_capture |= asm_bridge;
        if (ok && pio_capture)
            phase("Using FIFO capture with PCI bus mastering disabled.");
    }
    if (ok) ok = save_pci_config();
    if (ok && !capture) {
        if (open_apertures(0))
            read_identity();
        else
            fprintf(report, "native_registers=%s\n", failure);
    }
    if (ok && capture) {
        phase("Opening Verite register windows...");
        ok = open_apertures(1);
    }
    if (ok && capture) {
        const int video_registers = video || !pio_capture;
        phase("Reading Verite register identity...");
        read_identity();
        ok = start_diagnostics(video_registers);
        if (ok && video) {
            phase("Capturing VPX video fields...");
            ok = capture_video(!stricmp(argv[1], "PAL"));
        }
        if (ok && rom_only) {
            phase("Reading the card ROM...");
            ok = save_rom();
            if (!ok && !failure) failure = "Card ROM capture could not be completed";
            status("rom", ok ? "saved" : "failed");
        }
        if (ok && cold) {
            phase("Measuring cold and warm instruction fetches...");
            ok = run_cold_cache();
            status("cold_cache", ok ? "saved" : "failed");
        }
        if (ok && timing) {
            ok = run_extended_timing();
            status("extended_timing", ok ? "saved" : "failed");
        }
        if (ok && silicon && !pio_capture) {
            int saved;
            phase("Checking the VPX and reading the ROM...");
            vpx_snapshot();
            saved = save_rom();
            status("rom", saved ? "saved" : "unavailable");
            failure = NULL;
        }
        if (ok && silicon && pio_capture) {
            status("rom", "deferred_pio");
            status("vpx", "deferred_pio");
        }
        if (ok && silicon) {
            phase("Capturing the reciprocal table...");
            ok = seed_sweep();
            status("seed", ok ? "saved" : "failed");
        }
        if (ok && silicon) {
            phase("Measuring instruction and display timing...");
            configure_scanout();
            ok = run_timing();
            status("timing", ok ? "saved" : "failed");
        }
        if (ok && silicon) {
            phase("Measuring fill operations...");
            ok = fill_sweep();
            status("fill", ok ? "saved" : "failed");
        }
        if (ok && silicon) {
            phase("Capturing raster tests...");
            ok = raster_sweep();
            status("raster", ok ? "saved" : "failed");
        }
        if (ok && silicon && !pio_capture) {
            phase("Testing PCI bus-master DMA...");
            ok = run_dma();
            status("dma", ok ? "saved" : "failed");
        }
        if (ok && silicon && pio_capture)
            status("dma", "skipped_pio");
        phase("Restoring the Verite registers...");
        restore_device(video_registers);
    }
    pci_release_verite();
    pci_restore_link();
    if (monitor_running) fprintf(report, "capture_injected_steps=%u\n", injected_steps);
    fprintf(report, "result=%s\n", ok ? "ok" : (failure ? failure : "file or probe error"));
    fclose(report);
#ifdef V2200_VENTOY
    puts("Saving results to Ventoy...");
    if (!save_to_ventoy())
        puts("The local capture is still available until you reboot.");
#endif
    chdir(original);
    printf("%s. Results: %s\n", ok ? "Complete" : (failure ? failure : "Failed"), output);
    return ok ? 0 : 1;
}
