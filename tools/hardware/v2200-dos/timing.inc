/* SPDX-License-Identifier: GPL-2.0-or-later */
#define TIMING_DATA 0x100000UL
#define TIMING_CODE 0x180000UL
#define TIMING_LIMIT 0x1f0000UL
#define RISC_CRTC_STATUS 0xffe004e0UL
#define PIT_TICKS_PER_DAY 0x1800b0UL

static int close_timing_file(FILE *file, int ok)
{
    return fclose(file) == 0 && ok;
}

static int read_pit_ticks(u32 *ticks)
{
    struct real_registers regs = {0};
    if (!bios_call(0x1a, &regs)) {
        failure = "BIOS PIT tick count unavailable";
        return 0;
    }
    *ticks = ((regs.ecx & 0xffffUL) << 16) | (regs.edx & 0xffffUL);
    return 1;
}

static u32 pit_delta(u32 start, u32 end)
{
    return end >= start ? end - start : PIT_TICKS_PER_DAY - start + end;
}

static int wait_pit(u32 start, unsigned ticks, u32 *actual)
{
    const clock_t timeout = clock();
    unsigned attempts;
    for (attempts = 0; attempts < 2000; ++attempts) {
        if (!read_pit_ticks(actual)) return 0;
        if (pit_delta(start, *actual) >= ticks) return 1;
        if ((u32)clock() - (u32)timeout >= 2UL * CLOCKS_PER_SEC) break;
        delay(1);
    }
    failure = "BIOS PIT tick count did not advance";
    return 0;
}

static int capture_clocks(void)
{
    unsigned trial;
    u32 warmup;
    int ok;
    FILE *file = fopen("CLOCKS.CSV", "w");
    if (!file) return 0;
    fprintf(file, "trial,pit_start,pit_end,pit_ticks,timer_start,timer_end,risc_cycles,sclk_hz_est,pit_hz,pit_divisor,sclk_pll,memctl\n");
    scanout(0);
    /* Each timestamp is a complete monitor job. On silicon, a blocking
     * FIFO read can stop a preceding FIFO write from retiring (RUN0019). */
    used = 0;
    move(R_FLAG, 0);
    nops(4);
    move(240, R_TIMER);
    nops(2);
    move(R_FIFO, 240);
    nops(FIFO_REPLY_DRAIN);
    emit(RISC_HALT);
    ok = run_code() && fifo_get(&warmup) && finish_job();
    for (trial = 1; ok && trial <= 3; ++trial) {
        u32 seed, p0, p1, r0, r1;
        ok = read_pit_ticks(&seed) && wait_pit(seed, 1, &p0) &&
             fifo_put(program_pc) && fifo_get(&r0) && finish_job() &&
             wait_pit(p0, 18, &p1) &&
             fifo_put(program_pc) && fifo_get(&r1) && finish_job();
        if (ok) {
            const u32 ticks = pit_delta(p0, p1);
            const u32 cycles = r1 - r0;
            const u32 hz = (u32)((uint64_t)cycles * 1193182UL / ((uint64_t)ticks * 65536UL));
            if (!cycles) {
                failure = "RISC Timer did not advance across the PIT interval";
                ok = 0;
                break;
            }
            ok = fprintf(file, "%u,%lu,%lu,%lu,%lu,%lu,%lu,%lu,1193182,65536,%08lX,%08lX\n",
                         trial, p0, p1, ticks, r0, r1, cycles, hz,
                         in32(SCLK_PLL), in32(MEM_CTL)) > 0;
        }
    }
    return close_timing_file(file, ok);
}

static void load_address(unsigned reg, u32 address)
{
    emit(instruction(OP_LUI, reg, (u8)(address >> 24), (u8)(address >> 16)));
    emit(instruction(OP_ADD256, reg, reg, (u8)(address >> 8)));
    emit(instruction(OP_ADDI, reg, reg, (u8)address));
}

static void timed_load(unsigned offset, unsigned address, unsigned spacing)
{
    emit(instruction(OP_LW, 160, offset, address));
    emit(instruction(OP_ADDI, 161, 160, 1));
    nops(spacing);
}

static void read_setup(u32 a, u32 b, unsigned flag, unsigned repeats)
{
    used = 0;
    load(170, flag);
    move(R_FLAG, 170);
    nops(4);
    load(152, repeats);
    load_address(172, a);
    load_address(173, b);
}

static int read_measurement(u32 *r0, u32 *r1, u32 *value)
{
    return fifo_get(r0) && fifo_get(r1) && fifo_get(value);
}

static void send_read_result(void)
{
    move(R_FIFO, 144);
    move(R_FIFO, 145);
    move(R_FIFO, 161);
}

static int check_read_result(u32 observed, u32 expected)
{
    if (observed == expected) return 1;
    fprintf(report, "timing_readback pc=%08lX got=%08lX expected=%08lX\n",
            program_pc, observed, expected);
    failure = "RISC timing probe read-back did not match";
    return 0;
}

static int capture_mixed(void)
{
    static const unsigned offsets[] = {0, 16, 64};
    static const unsigned gaps[] = {0, 3, 7};
    unsigned trial, placement, base, gap, flag, stride, i;
    int ok = 1;
    FILE *file = fopen("MIXED.CSV", "w");
    if (!file) return 0;
    fprintf(file, "trial,flag,code_offset,loop_pc,data_base,data_stride,gap_nops,iterations,loads,timer_start,timer_end,cycles,result\n");
    scanout(0);
    for (i = 0; i < 128; ++i) transfer_words[i] = 0x13570000UL + i;
    ok = vram_transfer(TRANSFER_WRITE, TIMING_DATA, transfer_words, 128);
    for (trial = 1; ok && trial <= 2; ++trial)
        for (placement = 0; ok && placement < sizeof(offsets) / sizeof(offsets[0]); ++placement)
            for (base = 0; ok && base <= 16; base += 16)
                for (gap = 0; ok && gap < sizeof(gaps) / sizeof(gaps[0]); ++gap)
                    for (flag = 0; ok && flag <= ICACHE_OFF; flag += ICACHE_OFF)
                        for (stride = 0; ok && stride <= 32; stride += 32) {
                            unsigned loop;
                            u32 r0, r1, result;
                            slot_offset = offsets[placement];
                            read_setup(TIMING_DATA + base, 0, flag, 128);
                            move(144, R_TIMER);
                            loop = used;
                            for (i = 0; i < 8; ++i)
                                timed_load(i * stride / 4, 172, gaps[gap]);
                            emit(instruction(OP_SUBI, 152, 152, 1));
                            branch_nz(152, loop);
                            move(145, R_TIMER);
                            send_read_result();
                            nops(FIFO_REPLY_DRAIN);
                            emit(RISC_HALT);
                            ok = run_code() && read_measurement(&r0, &r1, &result) && finish_job() &&
                                 check_read_result(result, 0x13570001UL + (base + 7u * stride) / 4u);
                            if (ok)
                                ok = fprintf(file, "%u,%u,%u,%08lX,%08lX,%u,%u,128,1024,%lu,%lu,%lu,%08lX\n",
                                             trial, flag, slot_offset, program_pc + 4UL * loop,
                                             TIMING_DATA + base, stride, gaps[gap],
                                             r0, r1, r1 - r0, result) > 0;
                        }
    slot_offset = 0;
    return close_timing_file(file, ok);
}

static int capture_banks(void)
{
    static const u32 distances[] = {0, 4, 16, 32, 64, 128, 256, 512, 1024, 2048, 4096,
                                   8192, 16384, 32768, 65536, 131072};
    unsigned mode, trial, base, d;
    int ok = 1;
    FILE *file = fopen("BANKS.CSV", "w");
    if (!file) return 0;
    fprintf(file, "trial,phase_requested,phase_gate,launch_crtc,start_crtc,end_crtc,address_a,address_b,distance,loop_pc,iterations,loads,timer_start,timer_end,cycles,result\n");
    for (mode = 0; ok && mode <= 2; ++mode) {
        scanout(mode != 0);
        for (trial = 1; ok && trial <= 2; ++trial)
            for (base = 0; ok && base <= 0x410; base += 0x410)
                for (d = 0; ok && d < sizeof(distances) / sizeof(distances[0]); ++d) {
                    const u32 a = TIMING_DATA + base, b = a + distances[d];
                    unsigned loop, round;
                    u32 r0, r1, result, first, last;
                    u32 marker = a ^ 0x13570000UL;
                    ok = vram_transfer(TRANSFER_WRITE, a, &marker, 1);
                    marker = b ^ 0x13570000UL;
                    if (ok && b != a) ok = vram_transfer(TRANSFER_WRITE, b, &marker, 1);
                    if (!ok) break;
                    read_setup(a, b, 0, 16);
                    load(174, RISC_CRTC_STATUS);
                    emit(instruction(OP_LW, 176, 0, 174));
                    nops(1);
                    move(144, R_TIMER);
                    loop = used;
                    for (round = 0; round < 8; ++round)
                        timed_load(0, 172 + (round & 1u), 0);
                    emit(instruction(OP_SUBI, 152, 152, 1));
                    branch_nz(152, loop);
                    move(145, R_TIMER);
                    emit(instruction(OP_LW, 177, 0, 174));
                    nops(1);
                    send_read_result();
                    move(R_FIFO, 176);
                    move(R_FIFO, 177);
                    nops(FIFO_REPLY_DRAIN);
                    emit(RISC_HALT);
                    display_phase = mode;
                    launch_crtc = 0;
                    display_gate = 0;
                    ok = run_code() && read_measurement(&r0, &r1, &result) &&
                         fifo_get(&first) && fifo_get(&last) && finish_job() &&
                         check_read_result(result, marker + 1);
                    display_phase = 0;
                    if (ok)
                        ok = fprintf(file, "%u,%u,%u,%08lX,%08lX,%08lX,%08lX,%08lX,%lu,%08lX,16,128,%lu,%lu,%lu,%08lX\n",
                                     trial, mode, display_gate, launch_crtc, first, last, a, b,
                                     distances[d], program_pc + 4UL * loop, r0, r1,
                                     r1 - r0, result) > 0;
                }
    }
    return close_timing_file(file, ok);
}

static int changed_words(u32 address, u32 background, unsigned *count)
{
    unsigned i;
    if (!vram_transfer(TRANSFER_READ, address, transfer_words, 256)) return 0;
    *count = 0;
    for (i = 0; i < 256; ++i) {
        if (transfer_words[i] != background) ++*count;
    }
    return 1;
}

static int measure_engine(FILE *file, const char *operation, const char *feature,
                          unsigned display, unsigned pixels, u32 address, u32 verify,
                          int check_color, int check_depth)
{
    unsigned poll, bypass, done, pass;
    move(241, R_TIMER);
    nops(3);
    move(244, R_FLAG);
    load(242, 8192);
    poll = used;
    emit(instruction(OP_ANDI, 243, R_FLAG, 2));
    bypass = used;
    nops(2);
    emit(instruction(OP_SUBI, 242, 242, 1));
    branch_nz(242, poll);
    done = used;
    code[bypass] = 0x60000000UL | ((u32)(done - bypass - 1u) << 8) | 243u;
    move(245, R_TIMER);
    pixel_sync();
    move(R_FIFO, 240);
    move(R_FIFO, 241);
    move(R_FIFO, 245);
    move(R_FIFO, 244);
    move(R_FIFO, 242);
    nops(FIFO_REPLY_DRAIN);
    emit(RISC_HALT);
    for (pass = 1; pass <= 2; ++pass) {
        u32 start, launched, idle, flags, left, first = 0, last = 0;
        unsigned colors = 0, depths = 0;
        if (pass == 1) {
            if (!run_code()) return 0;
        } else {
            if (check_color &&
                (!vram_fill(COLOR_BASE, 0x19321b37UL, 256) ||
                 !vram_fill(Z_BASE, 0xffff0000UL, 256))) return 0;
            if (!fifo_put(program_pc)) return 0;
        }
        if (!fifo_get(&start) || !fifo_get(&launched) || !fifo_get(&idle) ||
            !fifo_get(&flags) || !fifo_get(&left) || !finish_job()) return 0;
        if (verify &&
            (!vram_transfer(TRANSFER_READ, address, &first, 1) ||
             !vram_transfer(TRANSFER_READ, address + (pixels - 1UL) * 4UL, &last, 1)))
            return 0;
        if ((check_color && !changed_words(COLOR_BASE, 0x19321b37UL, &colors)) ||
            (check_depth && !changed_words(Z_BASE, 0xffff0000UL, &depths))) return 0;
        if (fprintf(file, "%s,%s,%u,%u,%u,%08lX,%08lX,%lu,%lu,%lu,%lu,%lu,%08lX,%lu,%08lX,%08lX,%u,%u\n",
                    operation, feature, display, pass, pixels, address, program_pc, start, launched,
                    idle, launched - start, idle - start, flags, left, first, last, colors, depths) <= 0)
            return 0;
        if (!left || (verify && (first != verify || last != verify))) {
            failure = !left ? "Graphics timing probe did not reach idle" :
                              "Graphics timing fill did not match its expected color";
            return 0;
        }
    }
    return 1;
}

static int small_draw_setup(unsigned triangle, unsigned feature)
{
    const u32 mode = feature == 2 ? 0x1000cUL : feature == 3 ? 0x8077cUL : 12u;
    if (!raster_init(12, COLOR_BASE, Z_BASE, mode)) return 0;
    if (feature == 1) {
        if (!vram_fill(TEXTURE_BASE, 0x07e0f800UL, 64)) return 0;
        pixel_reg(0, TEXTURE_BASE);
        pixel_reg(1, 0x14);
        pixel_reg(2, 0x0001000fUL);
    }
    if (triangle) {
        unsigned i;
        load(186, 11 | (feature == 1 ? 0xc0u : feature == 2 ? 0x10u : 0u));
        move(R_DRAW_CTL, 186);
        for (i = 0; i < 48; ++i) move(128 + i, 0);
        load(128, 0x18000UL);
        load(129, 0x18000UL);
        load(144, 0x58000UL);
        load(145, 0x38000UL);
        load(158, 0x20000UL);
        load(161, 0x58000UL);
        load(174, 0xfffe0000UL);
        if (feature == 1) {
            load(156, 0x10000UL);
            load(173, 0x10000UL);
        } else if (feature == 2) {
            load(130, 100UL << 11);
            load(146, 2UL << 11);
        }
        pixel_reg(19, 0x80926db3UL);
        nops(4);
        move(240, R_TIMER);
        emit(0xfe000000UL);
    } else {
        pixel_reg(19, 0x80926db3UL);
        load(186, feature == 1 ? 0x94u : 2u);
        move(R_DRAW_CTL, 186);
        load(192, 0);
        load(193, 0x20000UL);
        load(196, 0x100000UL);
        load(198, 0);
        load(199, 0);
        if (feature == 2) {
            load(200, 100UL << 11);
            emit(instruction(0xd6, 200, 200, 198));
        }
        emit(instruction(0xd8, 192, 192, 198));
        emit(instruction(0xd7, 196, 196, 198));
        if (feature == 1) {
            load(193, 0);
            load(194, 0x20000UL);
            load(195, 0);
            load(209, 0x10000UL);
            load(210, 0);
            load(211, 0);
        } else {
            load(209, 0);
        }
        load(208, 0x10000UL);
        nops(4);
        move(240, R_TIMER);
        emit(feature == 1 ? 0xf3e0c0d0UL : 0xf1c0c0d0UL);
    }
    return !failure;
}

static int capture_engine(void)
{
    static const unsigned sizes[] = {16, 64, 128, 256, 512};
    static const unsigned alignments[] = {0, 4, 16, 32};
    static const char *const features[] = {"solid", "texture", "depth", "blend"};
    unsigned display, size, alignment, triangle, feature;
    int ok = 1;
    FILE *file = fopen("ENGINE.CSV", "w");
    if (!file) return 0;
    fprintf(file, "operation,feature,scanout,pass,pixels,address,pc,timer_start,timer_after_launch,timer_idle,launch_cycles,completion_cycles,flag_after_launch,polls_left,first_word,last_word,color_words_changed,depth_words_changed\n");
    for (display = 0; ok && display <= 1; ++display) {
        scanout(display);
        used = 0;
        move(R_DRAW_CTL, 0);
        move(240, R_TIMER);
        nops(1);
        ok = measure_engine(file, "control", "nop", display, 0, 0, 0, 0, 0);
        for (size = 0; ok && size < sizeof(sizes) / sizeof(sizes[0]); ++size)
            for (alignment = 0; ok && alignment < sizeof(alignments) / sizeof(alignments[0]); ++alignment) {
                const u32 address = COLOR_BASE + alignments[alignment];
                used = 0;
                move(R_DRAW_CTL, 0);
                load(128, 4);
                load(129, ~0UL);
                load(130, 0x4a73b6e5UL);
                load(192, address);
                load(193, sizes[size]);
                load(194, 0);
                load(195, 0);
                nops(4);
                move(240, R_TIMER);
                emit(instruction(0xe8, 196, 192, 194));
                ok = measure_engine(file, "fill", "solid", display, sizes[size],
                                    address, 0x4a73b6e5UL, 0, 0);
            }
        for (triangle = 0; ok && triangle <= 1; ++triangle)
            for (feature = 0; ok && feature < sizeof(features) / sizeof(features[0]); ++feature)
                ok = small_draw_setup(triangle, feature) &&
                     measure_engine(file, triangle ? "triangle" : "span", features[feature],
                                    display, triangle ? 0 : 16, COLOR_BASE, 0, 1, feature == 2);
    }
    return close_timing_file(file, ok);
}

static int run_extended_timing(void)
{
    int ok;
    if (!monitor_running) {
        failure = "Timing capture requires the resident FIFO monitor";
        return 0;
    }
    program_base = TIMING_CODE;
    slot_size = 0x400u;
    slot_limit = (TIMING_LIMIT - TIMING_CODE) / slot_size;
    program_slot = 0;
    phase("Measuring instruction and data contention...");
    ok = capture_mixed();
    status("mixed", ok ? "saved" : "failed");
    if (ok) {
        phase("Measuring VRAM address pairs and display contention...");
        configure_scanout();
        fprintf(report, "timing_pclk=%08lX timing_crtc=%08lX timing_h=%08lX timing_v=%08lX timing_pitch=%08lX\n",
                in32(PCLK_PLL), in32(CRTC_CTL), in32(CRTC_H), in32(CRTC_V), in32(CRTC_PITCH));
        ok = capture_banks();
        status("banks", ok ? "saved" : "failed");
    }
    if (ok) {
        phase("Measuring graphics launch and completion...");
        ok = capture_engine();
        status("engine", ok ? "saved" : "failed");
    }
    if (ok) {
        phase("Measuring the RISC clock against BIOS PIT ticks...");
        ok = capture_clocks();
        status("clocks", ok ? "saved" : "failed");
    }
    scanout(0);
    return ok;
}
