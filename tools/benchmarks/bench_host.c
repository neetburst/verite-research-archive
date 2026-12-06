#include "rdv2x/board_bus.h"
#include "native_scanout.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

enum { WIDTH = 1024, ROWS = 192 };
static uint8_t input[WIDTH * ROWS * 4];
static uint32_t output[WIDTH * ROWS];

static double now(void) {
    LARGE_INTEGER clock, frequency;
    QueryPerformanceCounter(&clock);
    QueryPerformanceFrequency(&frequency);
    return (double)clock.QuadPart / (double)frequency.QuadPart;
}

static unsigned long long cycles(void) {
    ULONG64 count;
    assert(QueryProcessCycleTime(GetCurrentProcess(), &count));
    return (unsigned long long)count;
}

static uint32_t hash_words(const uint32_t *words, unsigned count) {
    uint32_t hash = 2166136261u;
    for (unsigned i = 0u; i < count; ++i)
        hash = (hash ^ words[i]) * 16777619u;
    return hash;
}

static void display(unsigned fmt, unsigned dac, bool queued, bool bgr) {
    uint32_t palette[256];
    for (unsigned x = 0u; x < 256u; ++x)
        palette[x] = dac == 2u ? (x * 0x0052fca1u) & 0x00ffffffu : x * 0x010101u;
    uint32_t seed = 19872191u;
    for (unsigned i = 0; i < sizeof(input); ++i) {
        seed = seed * 1664525u + 1013904223u;
        input[i] = (uint8_t)(seed >> 24u);
    }
    const unsigned bpp = fmt == 12u ? 4u : fmt == 2u ? 1u : 2u;
    rdv_native_crtc crtc = {
        .ctl = fmt | (bgr ? 1u << 15u : 0u), .pitch = WIDTH * bpp,
        .width = WIDTH, .height = ROWS, .bytes_per_pixel = bpp,
        .timing_valid = true, .framebuffer_valid = true,
    };
    crtc.cursor.command1 = fmt == 12u ? (dac ? 0u : 0x10u) : fmt >= 4u && dac ? 0x20u : 0u;
    rdv_native_dac_ramp ramp = {0};
    rdv_native_scanout *scanout = queued ? rdv_native_scanout_create() : NULL;
    const double started = now();
    const unsigned long long initial_cycles = cycles();
    for (unsigned pass = 0u; pass < 900u; ++pass) {
        for (unsigned y = 0u; y < ROWS; ++y) {
            uint32_t *dst = output + (size_t)y * WIDTH;
            crtc.line = y;
            if (scanout && rdv_native_scanout_queue(scanout, &crtc, &ramp, input, sizeof(input),
                                                   palette,
#ifndef BASELINE
                                                   0u,
#endif
                                                   255u, y, false, dst))
                continue;
            assert(rdv_native_crtc_render_dac(&crtc, &ramp, input, sizeof(input), palette, 255u,
                                             y, dst, WIDTH));
        }
        if (scanout)
            rdv_native_scanout_flush(scanout);
    }
    const unsigned long long used_cycles = cycles() - initial_cycles;
    printf("%.8f %llu %08x\n", now() - started, used_cycles, hash_words(output, WIDTH * ROWS));
    rdv_native_scanout_destroy(scanout);
}

static void fifo(bool burst) {
    static uint8_t vram[4u * 1024u * 1024u];
    rdv_board_bus *board = calloc(1u, sizeof(*board));
    const rdv_fabric_profile p = {
        .line_bytes = 16u, .shared_line_bytes = 16u, .i_sets = 16u, .d_sets = 16u,
        .banks = 4u, .bank_bit = 4u, .row_bit = 12u, .mclk_numerator = 1u,
        .mclk_denominator = 1u, .hit_cycles = 1u, .row_hit_mclks = 2u, .row_miss_mclks = 4u,
        .precharge_mclks = 2u, .burst_mclks = 2u,
    };
    assert(board && rdv_board_bus_init(board, RDV_CHIP_V2200, vram, sizeof(vram), NULL, 0u, &p) == RDV_OK);
    assert(rdv_board_native_write(board, 0x48u, 1u, 2u) == RDV_OK);
    uint32_t hash = 2166136261u;
    const unsigned count = burst ? 64000u : 12000000u;
    const unsigned batch = burst ? 64u : 1u;
    const double started = now();
    const unsigned long long initial_cycles = cycles();
    for (unsigned i = 0u; i < count; ++i) {
        for (unsigned k = 0u; k < batch; ++k)
            assert(rdv_board_host_fifo_write(board, ((i + k) & 3u) * 4u, 4u, i + k) == RDV_OK);
        for (unsigned k = 0u; k < batch; ++k) {
            uint32_t word;
            assert(rdv_fifo_pop(&board->device.risc.input, &word));
            hash = (hash ^ word) * 16777619u;
            if (burst)
                assert(rdv_board_tick(board) == RDV_OK);
        }
    }
    const unsigned long long used_cycles = cycles() - initial_cycles;
    printf("%.8f %llu %08x %llu %04x %llu\n", now() - started, used_cycles, hash, (unsigned long long)board->clock,
           (unsigned)board->interrupt_status, (unsigned long long)board->host_fifo_drained);
    rdv_board_bus_destroy(board);
    free(board);
}

int main(int argc, char **argv) {
    if (argc == 2)
        fifo(atoi(argv[1]) != 0);
    else if (argc == 5)
        display((unsigned)atoi(argv[1]), (unsigned)atoi(argv[2]), atoi(argv[3]) != 0,
                atoi(argv[4]) != 0);
    else
        return 2;
    return 0;
}
