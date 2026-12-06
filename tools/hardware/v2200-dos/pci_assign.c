/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "pci_assign.h"
#include "dos_bios.h"

#include <conio.h>
#include <dos.h>
#include <string.h>

enum { MIB = 0x100000, PAGES = 4096, MAX_BRIDGES = 128, MAX_PATH = 16 };

struct bridge {
    uint32_t address, command, memory, prefetch, prefetch_base_high, prefetch_limit_high, io, io_upper;
    unsigned primary, secondary, subordinate, control;
    int path, isolated;
};

static struct bridge bridges[MAX_BRIDGES];
static unsigned bridge_count, path_count;
static struct bridge *path[MAX_PATH];
static uint16_t functions[256];
static unsigned char occupied[PAGES], firmware[PAGES], anchor[PAGES];
static unsigned char io_occupied[256], io_anchor[256];
static struct assigned_memory_bar {
    uint32_t base;
    int enabled;
} memory_bars[1024];
static unsigned memory_bar_count;
static uint32_t assigned_target, old_mmio, old_io, old_lfb;
static uint16_t old_command;
static enum pci_register_space assigned_space;
static unsigned bridges_applied;
static struct link_setting {
    uint32_t address;
    unsigned offset;
    uint16_t original_aspm;
} link_settings[2];
static unsigned link_count;
static uint32_t sized_target;

static uint32_t config_read(uint32_t address, unsigned offset)
{
    outpd(0xcf8, address | offset);
    return inpd(0xcfc);
}

static void config_write(uint32_t address, unsigned offset, uint32_t value)
{
    outpd(0xcf8, address | offset);
    outpd(0xcfc, value);
}

static void config_write_word(uint32_t address, unsigned offset, uint16_t value)
{
    outpd(0xcf8, address | (offset & ~3u));
    outpw(0xcfc + (offset & 2u), value);
}

static uint16_t config_read_word(uint32_t address, unsigned offset)
{
    return (uint16_t)(config_read(address, offset & ~3u) >> ((offset & 2u) * 8u));
}

static void command_write(uint32_t address, uint16_t value)
{
    config_write_word(address, 4, value);
}

int pci_block_bad_asm_bus(uint32_t bridge, unsigned char blocked[256], FILE *report)
{
    const uint32_t buses = config_read(bridge, 0x18);
    const unsigned primary = buses & 255u;
    const unsigned secondary = (buses >> 8) & 255u;
    const unsigned subordinate = (buses >> 16) & 255u;
    const uint16_t status = config_read_word(bridge, 0x1e);
    /* Master-abort can be set by enumeration of an empty slot. Parity and
     * system errors are grounds to avoid the entire conventional PCI bus. */
    if (!(status & 0xc100u) || primary != ((bridge >> 16) & 255u) ||
        secondary <= primary || subordinate < secondary)
        return 0;
    memset(blocked + secondary, 1, subordinate - secondary + 1);
    if (report)
        fprintf(report, "pci_blocked_bridge=%06lX buses=%02X-%02X secondary_status=%04X\n",
                (unsigned long)(bridge & 0xffffffu), secondary, subordinate, status);
    return 1;
}

int pci_verite_class_valid(uint32_t class_revision)
{
    const uint32_t device_class = class_revision >> 8;
    return device_class == 0x030000u || device_class == 0x038000u ||
           device_class == 0x048000u;
}

static void mark(unsigned char *map, uint64_t start, uint64_t size)
{
    uint64_t end;
    unsigned first, last;
    const uint64_t limit = (uint64_t)PAGES * MIB;
    if (!size || start >= limit) return;
    end = size >= limit - start ? limit : start + size;
    first = (unsigned)(start / MIB);
    last = (unsigned)((end + MIB - 1) / MIB);
    memset(map + first, 1, last - first);
}

static int get_firmware_map(void)
{
    struct dos_buffer buffer;
    struct real_registers regs;
    unsigned count;
    int ok = 0;
    if (!dos_buffer_alloc(&buffer, 32)) return 0;
    memset(&regs, 0, sizeof(regs));
    for (count = 0; count < 256; ++count) {
        uint64_t range[3] = {0, 0, 1ULL << 32};
        uint32_t token = regs.ebx;
        memset(&regs, 0, sizeof(regs));
        _fmemcpy(buffer.data, range, sizeof(range));
        regs.eax = 0xe820;
        regs.ebx = token;
        regs.ecx = sizeof(range);
        regs.edx = 0x534d4150UL;
        regs.es = buffer.segment;
        if (!bios_call(0x15, &regs) || regs.eax != 0x534d4150UL || regs.ecx < 20)
            break;
        _fmemcpy(range, buffer.data, sizeof(range));
        if (regs.ecx < 24 || (range[2] >> 32 & 1))
            mark(firmware, range[0], range[1]);
        if (!regs.ebx) {
            ok = 1;
            break;
        }
    }
    dos_buffer_free(&buffer);
    return ok;
}

static int bridge_window(uint32_t reg, unsigned *first, unsigned *last)
{
    *first = (reg & 0xfff0u) >> 4;
    *last = (reg >> 20) + 1;
    return *first != 0 && *first < *last;
}

static int bridge_io_window(const struct bridge *bridge, unsigned *first, unsigned *last)
{
    const uint32_t base = (bridge->io & 0xf0u) << 8;
    const uint32_t limit = (bridge->io & 0xf000u);
    if (!base || base > limit || (bridge->io & 0x0101u && bridge->io_upper))
        return 0;
    *first = base >> 8;
    *last = (limit + 0x1000) >> 8;
    return 1;
}

static void note_bar(uint32_t reg, uint32_t high, uint16_t command)
{
    const uint32_t base = reg & ~15UL;
    /* BAR addresses are aligned to their size. This conservative upper bound
     * avoids size-probing active devices owned by firmware or DOS. */
    if (reg & 1) {
        const uint32_t port = reg & ~3UL;
        if (port && port < 0x10000UL) {
            const unsigned first = port >> 8;
            const unsigned last = (port + (port & (0u - port)) + 255) >> 8;
            memset(io_occupied + first, 1, last - first);
            if (command & 1) io_anchor[first] = 1;
        }
        return;
    }
    if (high || !base || base == 0xfffffff0UL) return;
    if (memory_bar_count == sizeof(memory_bars) / sizeof(memory_bars[0])) {
        mark(occupied, base, base & (0u - base));
    } else {
        memory_bars[memory_bar_count].base = base;
        memory_bars[memory_bar_count++].enabled = (command & 2) != 0;
    }
    if (command & 2) anchor[base / MIB] = 1;
}

static void exclude_assigned_memory(void)
{
    unsigned i, j;
    for (i = 0; i < memory_bar_count; ++i) {
        const uint32_t base = memory_bars[i].base;
        uint32_t size = base & (0u - base);
        if (memory_bars[i].enabled) {
            for (j = 0; j < memory_bar_count; ++j) {
                const uint32_t next = memory_bars[j].base;
                if (!memory_bars[j].enabled || next <= base) continue;
                while (size > next - base) size >>= 1;
            }
        }
        /* Enabled neighboring BARs bound the size of a firmware allocation.
         * Alignment alone can make a small BAR look hundreds of MiB wide. */
        mark(occupied, base, size);
    }
}

static int scan(uint32_t target)
{
    unsigned char blocked[256] = {0};
    unsigned bus, slot, function;
    for (bus = 0; bus < 256; ++bus) {
        if (blocked[bus]) {
            if (bus == ((target >> 16) & 255u)) return 0;
            continue;
        }
        for (slot = 0; slot < 32; ++slot) {
            uint32_t base = 0x80000000UL | ((uint32_t)bus << 16) | ((uint32_t)slot << 11);
            unsigned n;
            if ((config_read(base, 0) & 0xffffu) == 0xffffu) continue;
            n = (config_read(base, 12) & 0x00800000UL) ? 8 : 1;
            for (function = 0; function < n; ++function) {
                const uint32_t addr = base | ((uint32_t)function << 8);
                const unsigned header = (config_read(addr, 12) >> 16) & 0x7fu;
                const uint16_t command = (uint16_t)config_read(addr, 4);
                unsigned bar, last;
                uint32_t rom;
                if ((config_read(addr, 0) & 0xffffu) == 0xffffu) continue;
                ++functions[bus];
                if (addr == target) continue;
                if (header == 1) {
                    const uint32_t buses = config_read(addr, 0x18);
                    if (config_read(addr, 0) == 0x10801b21UL)
                        pci_block_bad_asm_bus(addr, blocked, NULL);
                    if (bridge_count == MAX_BRIDGES) return 0;
                    bridges[bridge_count].address = addr;
                    bridges[bridge_count].command = config_read(addr, 4);
                    bridges[bridge_count].memory = config_read(addr, 0x20);
                    bridges[bridge_count].prefetch = config_read(addr, 0x24);
                    bridges[bridge_count].prefetch_base_high = config_read(addr, 0x28);
                    bridges[bridge_count].prefetch_limit_high = config_read(addr, 0x2c);
                    bridges[bridge_count].io = config_read(addr, 0x1c) & 0xffffu;
                    bridges[bridge_count].io_upper = config_read(addr, 0x30);
                    bridges[bridge_count].control = config_read(addr, 0x3c) >> 16;
                    bridges[bridge_count].primary = buses & 255;
                    bridges[bridge_count].secondary = (buses >> 8) & 255;
                    bridges[bridge_count].subordinate = (buses >> 16) & 255;
                    ++bridge_count;
                }
                if (header == 2) {
                    /* CardBus windows have different layouts. Keep their
                     * explicit memory ranges excluded from allocations. */
                    const uint32_t a = config_read(addr, 0x1c) & 0xfffff000UL;
                    const uint32_t b = config_read(addr, 0x20) | 0xfffu;
                    const uint32_t c = config_read(addr, 0x24) & 0xfffff000UL;
                    const uint32_t d = config_read(addr, 0x28) | 0xfffu;
                    if (a && a < b) mark(occupied, a, (uint64_t)b + 1 - a);
                    if (c && c < d) mark(occupied, c, (uint64_t)d + 1 - c);
                }
                last = header == 0 ? 0x24 : header == 1 ? 0x14 : 0x10;
                for (bar = 0x10; bar <= last; bar += 4) {
                    uint32_t value = config_read(addr, bar);
                    uint32_t high = 0;
                    if ((value & 7) == 4 && bar < last) {
                        bar += 4;
                        high = config_read(addr, bar);
                    }
                    note_bar(value, high, command);
                }
                if (header > 1) continue;
                rom = config_read(addr, header ? 0x38 : 0x30) & 0xfffff800UL;
                if (rom >= MIB) mark(occupied, rom, rom & (0u - rom));
            }
        }
    }
    return 1;
}

static int trace_path(unsigned bus)
{
    unsigned i, j;
    while (bus != 0) {
        struct bridge *parent = NULL;
        unsigned descendants = 0, upstream = 1;
        for (i = 0; i < bridge_count; ++i) {
            struct bridge *bridge = &bridges[i];
            if (bridge->secondary != bus || bridge->subordinate < bus) continue;
            if (parent || bridge->primary != ((bridge->address >> 16) & 255))
                return 0;
            parent = bridge;
        }
        if (!parent || path_count == MAX_PATH || parent->path || parent->primary == bus)
            return 0;
        parent->path = 1;
        for (j = parent->secondary; j <= parent->subordinate; ++j)
            descendants += functions[j];
        upstream += path_count;
        parent->isolated = descendants == upstream;
        path[path_count++] = parent;
        bus = parent->primary;
    }
    return 1;
}

static int scan_route(uint32_t target)
{
    bridge_count = path_count = bridges_applied = memory_bar_count = 0;
    memset(bridges, 0, sizeof(bridges));
    memset(functions, 0, sizeof(functions));
    memset(occupied, 0, sizeof(occupied));
    memset(firmware, 0, sizeof(firmware));
    memset(anchor, 0, sizeof(anchor));
    memset(io_occupied, 0, sizeof(io_occupied));
    memset(io_anchor, 0, sizeof(io_anchor));
    return scan(target) && trace_path((target >> 16) & 255);
}

static unsigned find_capability(uint32_t address, unsigned wanted)
{
    unsigned offset, count;
    if (!(config_read(address, 4) & 0x00100000UL)) return 0;
    offset = config_read(address, 0x34) & 0xfcu;
    for (count = 0; count < 48 && offset >= 0x40; ++count) {
        const uint32_t capability = config_read(address, offset);
        if ((capability & 255u) == wanted) return offset;
        offset = (capability >> 8) & 0xfcu;
    }
    return 0;
}

static void disable_aspm(uint32_t address, FILE *report)
{
    const unsigned capability = find_capability(address, 0x10);
    unsigned offset;
    uint16_t control;
    if (!capability || capability > 0xec) return;
    offset = capability + 0x10;
    control = config_read_word(address, offset);
    if (control == 0xffffu) return;
    if (control & 3u) {
        config_write_word(address, offset, control & ~3u);
        link_settings[link_count].address = address;
        link_settings[link_count].offset = offset;
        link_settings[link_count++].original_aspm = control & 3u;
    }
    fprintf(report, "asm108x_link=%06lX control=%04X->%04X\n",
            (unsigned long)(address & 0xffffffu), control, config_read_word(address, offset));
}

static int dedicated_asm_route(void)
{
    return path_count == 2 && path[0]->isolated && path[1]->isolated &&
           config_read(path[0]->address, 0) == 0x10801b21UL;
}

static void dump_bridge(uint32_t address, const char *filename)
{
    FILE *dump = fopen(filename, "wb");
    unsigned offset;
    if (!dump) return;
    for (offset = 0; offset < 256; offset += 4) {
        const uint32_t value = config_read(address, offset);
        fwrite(&value, sizeof(value), 1, dump);
    }
    fclose(dump);
}

void pci_report_verite_path(FILE *report)
{
    const uint32_t saved = inpd(0xcf8);
    unsigned i;
    for (i = 0; i < path_count; ++i) {
        const uint32_t address = path[i]->address;
        const unsigned express = find_capability(address, 0x10);
        fprintf(report, "pci_path=%06lX status=%04X secondary_status=%04X",
                (unsigned long)(address & 0xffffffu), config_read_word(address, 6),
                config_read_word(address, 0x1e));
        if (express && express <= 0xec)
            fprintf(report, " device_status=%04X link_status=%04X",
                    config_read_word(address, express + 0x0a),
                    config_read_word(address, express + 0x12));
        fputc('\n', report);
    }
    if (assigned_target)
        fprintf(report, "pci_endpoint_status=%04X\n", config_read_word(assigned_target, 6));
    outpd(0xcf8, saved);
}

static uint32_t probe_bar(uint32_t target, unsigned offset, uint32_t original);

const char *pci_prepare_verite(uint32_t target, FILE *report, int *asm_bridge)
{
    const uint32_t saved = inpd(0xcf8);
    const char *error = NULL;
    sized_target = 0;
    *asm_bridge = 0;
    if (!scan_route(target)) {
        error = "PCI route could not be verified";
        goto done;
    }
    *asm_bridge = path_count && config_read(path[0]->address, 0) == 0x10801b21UL;
    if (dedicated_asm_route()) {
        uint32_t lfb, io, mmio, lfb_mask, io_mask, mmio_mask;
        dump_bridge(path[0]->address, "ASM1083.BIN");
        dump_bridge(path[1]->address, "ROOTPORT.BIN");
        if (config_read_word(target, 4) & 7u) goto done;
        lfb = config_read(target, 0x10);
        io = config_read(target, 0x14);
        mmio = config_read(target, 0x18);
        if ((lfb & ~15UL) || (io & ~3UL) || (mmio & ~15UL)) goto done;
        lfb_mask = probe_bar(target, 0x10, lfb);
        io_mask = probe_bar(target, 0x14, io);
        mmio_mask = probe_bar(target, 0x18, mmio);
        fprintf(report, "pci_bar_masks framebuffer=%08lX io=%08lX mmio=%08lX\n",
                (unsigned long)lfb_mask, (unsigned long)io_mask, (unsigned long)mmio_mask);
        if (config_read(target, 0x10) != lfb || config_read(target, 0x14) != io ||
            config_read(target, 0x18) != mmio ||
            lfb_mask != 0xff000008UL || mmio_mask != 0xfffc0000UL ||
            (io_mask != 0xffffff01UL && io_mask != 0x0000ff01UL)) {
            error = "Capture stopped: corrupt PCI BAR readback";
            goto done;
        }
        if (config_read_word(path[0]->address, 0x1e) & 0xc100u) {
            error = "Capture stopped: PCI bridge reports a parity or system error";
            goto done;
        }
        sized_target = target;
        /* Linux disables L0s/L1 for ASM1083/1085 completion timeouts.
         * In DOS, apply the same policy to both ends of this dedicated link. */
        disable_aspm(path[0]->address, report);
        disable_aspm(path[1]->address, report);
        delay(20);
    }
done:
    outpd(0xcf8, saved);
    return error;
}

void pci_restore_link(void)
{
    const uint32_t saved = inpd(0xcf8);
    while (link_count) {
        const struct link_setting *setting = &link_settings[--link_count];
        const uint16_t current = config_read_word(setting->address, setting->offset);
        if (current != 0xffffu)
            config_write_word(setting->address, setting->offset,
                              (current & ~3u) | setting->original_aspm);
    }
    outpd(0xcf8, saved);
}

static void exclude_bridge_windows(void)
{
    unsigned i, start, end;
    for (i = 0; i < bridge_count; ++i) {
        const struct bridge *bridge = &bridges[i];
        const uint32_t prefetch = config_read(bridge->address, 0x24);
        if (!bridge->path && bridge_window(bridge->memory, &start, &end)) {
            memset(occupied + start, 1, end - start);
            anchor[start] = 1;
        }
        if (!bridge->path && bridge_io_window(bridge, &start, &end)) {
            memset(io_occupied + start, 1, end - start);
            io_anchor[start] = 1;
        }
        if (bridge_window(prefetch, &start, &end) &&
            (!(prefetch & 1) || (config_read(bridge->address, 0x28) == 0 &&
                                 config_read(bridge->address, 0x2c) == 0))) {
            memset(occupied + start, 1, end - start);
            anchor[start] = 1;
        }
    }
}

static unsigned pci_gap_distance(unsigned base)
{
    unsigned page, start, end, best = 128;
    for (start = base; start > 0x100 && base - start < 128 && !firmware[start - 1]; --start)
        ;
    for (end = base + 1; end < 0xfe0 && end - base < 128 && !firmware[end]; ++end)
        ;
    for (page = start; page < end; ++page) {
        unsigned distance = page > base ? page - base : base - page;
        if (anchor[page] && distance < best) best = distance;
    }
    return best;
}

static unsigned choose_window(int has_firmware_map, unsigned rejected, unsigned pages)
{
    const unsigned step = pages == 1 ? 1 : 16;
    unsigned base, best = 0, distance = 128;
    for (base = 0x100; base + pages <= 0xfe0; base += step) {
        unsigned i, gap, page;
        int mapped = 0;
        if (base == rejected) continue;
        for (page = base; page < base + pages; ++page)
            if (occupied[page] || (has_firmware_map && firmware[page])) break;
        if (page != base + pages) continue;
        for (i = 0; i < path_count; ++i) {
            unsigned first, last;
            const int contains = bridge_window(path[i]->memory, &first, &last) &&
                                 base >= first && base + pages <= last;
            if (!contains && !path[i]->isolated) break;
            if (contains) mapped = 1;
        }
        if (i != path_count) continue;
        if (mapped) return base;
        if (!has_firmware_map) continue;
        gap = pci_gap_distance(base);
        if (gap < distance) {
            distance = gap;
            best = base;
        }
    }
    return best;
}

static unsigned choose_io(int existing_only, unsigned rejected)
{
    unsigned slot;
    for (slot = 0xef; slot >= 0x10; --slot) {
        unsigned i, p, start, last;
        const unsigned route_slot = slot & ~15u;
        const uint16_t port = (uint16_t)(slot << 8);
        int mapped = 0;
        if (slot == rejected || io_occupied[slot]) continue;
        if (!existing_only && rejected && route_slot == (rejected & ~15u)) continue;
        /* The high 768 bytes of each 1 KiB block can be ISA-routed.
         * Prefer a PCI slice that remains accessible through either kind
         * of bridge without changing its legacy forwarding rules. */
        if (path_count && (slot & 3u) && !existing_only) continue;
        for (i = 0; i < path_count; ++i) {
            const int contains = bridge_io_window(path[i], &start, &last) &&
                                 slot >= start && slot < last;
            if ((slot & 3u) && (path[i]->control & 4u)) break;
            if (!contains) {
                if (!path[i]->isolated) break;
                for (p = route_slot; p < route_slot + 16 && !io_occupied[p]; ++p)
                    ;
                if (p != route_slot + 16) break;
            } else {
                mapped = 1;
            }
        }
        if (i != path_count) continue;
        /* Some chipset I/O registers are configured outside the PCI BARs.
         * Check the exact addresses used to bootstrap the controller. */
        if (inpd(port) != 0xffffffffUL || inpd(port + 0x64) != 0xffffffffUL ||
            inp(port + 0x43) != 0xff || inp(port + 0x48) != 0xff ||
            inp(port + 0x4a) != 0xff || inp(port + 0x72) != 0xff)
            continue;
        if (mapped) return slot;
        if (existing_only || slot < 0xc0) continue;
        /* Routing a new 4 KiB bridge window may require using the next
         * whole block beside an existing small I/O allocation. */
        start = slot < 0xe0 ? 0xc0 : slot - 32;
        last = slot + 33 > 0xf0 ? 0xf0 : slot + 33;
        for (p = start; p < last; ++p)
            if (io_anchor[p]) return slot;
    }
    return 0;
}

int pci_assign_verite(uint32_t target, FILE *report, enum pci_register_space space,
                      uint32_t rejected_base, uint32_t *lease_base)
{
    const uint32_t saved = inpd(0xcf8);
    const unsigned pages = space == PCI_REG_FULL ? 17 : 1;
    unsigned base = 0, slot = 0, i;
    unsigned bar = space == PCI_REG_IO ? 0x14 : 0x18;
    uint32_t mask = space == PCI_REG_IO ? ~3UL : ~15UL, bar_value;
    if (!scan_route(target)) {
        fputs("pci_assign=unsupported_pci_topology\n", report);
        outpd(0xcf8, saved);
        return 0;
    }
    exclude_assigned_memory();
    exclude_bridge_windows();
    if (space == PCI_REG_IO) {
        slot = choose_io(1, (unsigned)(rejected_base >> 8));
        if (!slot) slot = choose_io(0, (unsigned)(rejected_base >> 8));
    } else {
        base = choose_window(get_firmware_map(), (unsigned)(rejected_base / MIB), pages);
    }
    if (!base && !slot) {
        fprintf(report, "pci_assign=no_register_window transport=%s\n",
                space == PCI_REG_IO ? "IO" : space == PCI_REG_FULL ? "FULL" : "MMIO");
        outpd(0xcf8, saved);
        return 0;
    }
    old_command = (uint16_t)config_read(target, 4);
    old_io = config_read(target, 0x14);
    old_mmio = config_read(target, 0x18);
    old_lfb = config_read(target, 0x10);
    assigned_target = target;
    assigned_space = space;
    command_write(target, old_command & ~7u);
    *lease_base = slot ? (uint32_t)slot << 8 : (uint32_t)base * MIB;
    bar_value = *lease_base;
    if (space == PCI_REG_FULL) {
        config_write(target, 0x10, *lease_base);
        bar_value += 16UL * MIB;
    }
    config_write(target, bar, bar_value);
    if ((config_read(target, bar) & mask) != bar_value ||
        (space == PCI_REG_FULL && (config_read(target, 0x10) & ~15UL) != *lease_base)) {
        fprintf(report, "pci_assign=bar_write_failed bar=%02X wanted=%08lX read=%08lX"
                        " framebuffer=%08lX read=%08lX\n", bar, (unsigned long)bar_value,
                (unsigned long)config_read(target, bar),
                space == PCI_REG_FULL ? (unsigned long)*lease_base : 0UL,
                (unsigned long)config_read(target, 0x10));
        pci_release_verite();
        outpd(0xcf8, saved);
        return 0;
    }
    for (i = path_count; i != 0; --i) {
        struct bridge *bridge = path[i - 1];
        unsigned first, last;
        struct bridge current = *bridge;
        int forwarded;
        if (slot) {
            if (!bridge_io_window(bridge, &first, &last) || slot < first || slot >= last) {
                const unsigned route = slot & 0xf0u;
                config_write(bridge->address, 0x30, 0);
                config_write_word(bridge->address, 0x1c,
                                  (uint16_t)((route << 8) | route | (bridge->io & 0x0101)));
            }
        } else if (!bridge_window(bridge->memory, &first, &last) ||
                   base < first || base + pages > last) {
            const uint32_t value = ((uint32_t)(base + pages - 1) << 20) |
                                   ((uint32_t)base << 4);
            config_write(bridge->address, 0x20, value);
        }
        command_write(bridge->address, (uint16_t)(bridge->command | (slot ? 1 : 2)));
        ++bridges_applied;
        if (slot) {
            current.io = config_read(bridge->address, 0x1c) & 0xffffu;
            current.io_upper = config_read(bridge->address, 0x30);
            forwarded = bridge_io_window(&current, &first, &last) && slot >= first && slot < last;
        } else {
            current.memory = config_read(bridge->address, 0x20);
            forwarded = bridge_window(current.memory, &first, &last) &&
                        base >= first && base + pages <= last;
        }
        if (!forwarded || !(config_read(bridge->address, 4) & (slot ? 1 : 2))) {
            fputs("pci_assign=bridge_did_not_forward\n", report);
            pci_release_verite();
            outpd(0xcf8, saved);
            return 0;
        }
    }
    fprintf(report, "pci_assign=temporary mmio=%08lX io=%04X lfb=%08lX bridges=%u\n",
            slot ? 0UL : (unsigned long)bar_value, (unsigned)(slot << 8),
            space == PCI_REG_FULL ? (unsigned long)*lease_base : 0UL, path_count);
    outpd(0xcf8, saved);
    return 1;
}

static uint32_t probe_bar(uint32_t target, unsigned offset, uint32_t original)
{
    uint32_t mask;
    config_write(target, offset, UINT32_MAX);
    mask = config_read(target, offset);
    config_write(target, offset, original);
    return mask;
}

static int install_full_bridge(const struct bridge *bridge, unsigned mmio, unsigned framebuffer,
                               unsigned slot, FILE *report)
{
    const uint32_t address = bridge->address;
    const uint32_t memory = ((uint32_t)mmio << 20) | ((uint32_t)mmio << 4);
    const uint32_t prefetch = ((uint32_t)(framebuffer + 15) << 20) |
                              ((uint32_t)framebuffer << 4);
    const unsigned io = slot & 0xf0u;
    const uint16_t ports = (uint16_t)((io << 8) | io | (bridge->io & 0x0101u));
    uint32_t actual_mem, actual_prefetch, actual_io, actual_high;
    int prefetch_64 = (bridge->prefetch & 1u) != 0;
    uint16_t actual_command;

    command_write(address, (uint16_t)bridge->command & ~3u);
    config_write(address, 0x20, memory);
    if (prefetch_64) {
        config_write(address, 0x28, 0);
        config_write(address, 0x2c, 0);
    }
    config_write(address, 0x24, prefetch | (bridge->prefetch & 0x00010001UL));
    config_write(address, 0x30, 0);
    config_write_word(address, 0x1c, ports);
    command_write(address, (uint16_t)bridge->command | 3u);
    actual_mem = config_read(address, 0x20);
    actual_prefetch = config_read(address, 0x24);
    actual_io = config_read_word(address, 0x1c);
    actual_high = config_read(address, 0x30);
    actual_command = config_read_word(address, 4);
    fprintf(report,
            "pci_bridge=%06lX mmio=%08lX/%08lX prefetch=%08lX/%08lX"
            " io=%04X/%04lX io_high=%08lX command=%04X\n",
            (unsigned long)(address & 0xffffffu), (unsigned long)memory,
            (unsigned long)actual_mem, (unsigned long)prefetch, (unsigned long)actual_prefetch,
            ports, (unsigned long)actual_io, (unsigned long)actual_high, actual_command);
    return (actual_mem & 0xfff0fff0UL) == memory &&
           (actual_prefetch & 0xfff0fff0UL) == prefetch &&
           (!prefetch_64 || !(config_read(address, 0x28) | config_read(address, 0x2c))) &&
           actual_io == ports && !actual_high && (actual_command & 3u) == 3u;
}

int pci_assign_all_verite(uint32_t target, FILE *report, uint32_t rejected_mmio,
                          struct pci_apertures *apertures)
{
    const uint32_t saved = inpd(0xcf8);
    uint32_t actual_lfb, actual_mmio, actual_io;
    unsigned framebuffer, mmio, slot, i;
    int ok = 0;

    if (target != sized_target || !scan_route(target) || !dedicated_asm_route() ||
        config_read(target, 0) != VERITE_V2_PCI_ID || (config_read_word(target, 4) & 7u))
        goto done;
    old_lfb = config_read(target, 0x10);
    old_io = config_read(target, 0x14);
    old_mmio = config_read(target, 0x18);
    if ((old_lfb & ~15UL) || (old_io & ~3UL) || (old_mmio & ~15UL))
        goto done;

    exclude_assigned_memory();
    exclude_bridge_windows();
    if (!get_firmware_map()) goto done;
    framebuffer = choose_window(1, 0, 16);
    if (!framebuffer) goto done;
    memset(occupied + framebuffer, 1, 16);
    mmio = choose_window(1, (unsigned)(rejected_mmio / MIB), 1);
    slot = choose_io(1, 0);
    if (!slot) slot = choose_io(0, 0);
    if (!mmio || !slot) goto done;

    apertures->framebuffer = (uint32_t)framebuffer * MIB;
    apertures->mmio = (uint32_t)mmio * MIB;
    apertures->io = (uint32_t)slot << 8;
    old_command = config_read_word(target, 4);
    assigned_target = target;
    assigned_space = PCI_REG_ALL;
    for (i = path_count; i != 0; --i) {
        ++bridges_applied;
        if (!install_full_bridge(path[i - 1], mmio, framebuffer, slot, report))
            goto rollback;
    }
    config_write(target, 0x10, apertures->framebuffer | (old_lfb & 15u));
    config_write(target, 0x14, apertures->io | (old_io & 3u));
    config_write(target, 0x18, apertures->mmio | (old_mmio & 15u));
    actual_lfb = config_read(target, 0x10);
    actual_io = config_read(target, 0x14);
    actual_mmio = config_read(target, 0x18);
    fprintf(report,
            "pci_assign=paired framebuffer=%08lX/%08lX io=%04lX/%08lX mmio=%08lX/%08lX\n",
            (unsigned long)apertures->framebuffer, (unsigned long)actual_lfb,
            (unsigned long)apertures->io, (unsigned long)actual_io,
            (unsigned long)apertures->mmio, (unsigned long)actual_mmio);
    if ((actual_lfb & ~15UL) != apertures->framebuffer ||
        (actual_io & ~3UL) != apertures->io || (actual_mmio & ~15UL) != apertures->mmio)
        goto rollback;
    ok = 1;
    goto done;

rollback:
    pci_report_verite_path(report);
    pci_release_verite();
done:
    outpd(0xcf8, saved);
    return ok;
}

void pci_release_verite(void)
{
    unsigned i;
    uint32_t saved;
    if (!assigned_target) return;
    saved = inpd(0xcf8);
    command_write(assigned_target, old_command & ~7u);
    for (i = path_count - bridges_applied; i < path_count; ++i) {
        const struct bridge *bridge = path[i];
        if (assigned_space == PCI_REG_ALL)
            command_write(bridge->address, (uint16_t)bridge->command & ~3u);
        if (assigned_space == PCI_REG_IO || assigned_space == PCI_REG_ALL) {
            config_write_word(bridge->address, 0x1c, (uint16_t)bridge->io);
            config_write(bridge->address, 0x30, bridge->io_upper);
        }
        if (assigned_space != PCI_REG_IO)
            config_write(bridge->address, 0x20, bridge->memory);
        if (assigned_space == PCI_REG_ALL) {
            config_write(bridge->address, 0x24, bridge->prefetch);
            if (bridge->prefetch & 1u) {
                config_write(bridge->address, 0x28, bridge->prefetch_base_high);
                config_write(bridge->address, 0x2c, bridge->prefetch_limit_high);
            }
        }
        command_write(bridge->address, (uint16_t)bridge->command);
    }
    if (assigned_space == PCI_REG_IO || assigned_space == PCI_REG_ALL)
        config_write(assigned_target, 0x14, old_io);
    if (assigned_space != PCI_REG_IO) {
        config_write(assigned_target, 0x18, old_mmio);
        if (assigned_space == PCI_REG_FULL || assigned_space == PCI_REG_ALL)
            config_write(assigned_target, 0x10, old_lfb);
    }
    command_write(assigned_target, old_command);
    assigned_target = 0;
    outpd(0xcf8, saved);
}
