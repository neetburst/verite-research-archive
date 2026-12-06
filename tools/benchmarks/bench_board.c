#include "rdv2x/memory_fabric.h"
#include "rdv2x/software_graphics.h"
#include "vrd_jit.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "line %d: %s\n", __LINE__, #expr); exit(1); } } while (0)

static uint64_t host_ticks(void) {
    LARGE_INTEGER number;
    QueryPerformanceCounter(&number);
    return (uint64_t)number.QuadPart;
}

static double host_ms(uint64_t start) {
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    return (host_ticks() - start) * 1000.0 / frequency.QuadPart;
}

static void observed_write(void *user, uint32_t address, unsigned bytes) {
    unsigned *count = user;
    *count += bytes;
    CHECK(address < 65536u);
}

static void bench_fill(unsigned bpp, int observation) {
    const unsigned fills = 64000u;
    const rdv_fabric_profile profile = {
        .line_bytes = 16u, .i_sets = 64u, .d_sets = 64u, .banks = 4u,
        .bank_bit = 4u, .row_bit = 12u, .mclk_numerator = 2u, .mclk_denominator = 1u,
        .row_hit_mclks = 2u, .row_miss_mclks = 4u, .precharge_mclks = 2u,
        .burst_mclks = 2u, .pixel_burst_bytes = 64u, .sgram_block_fill = true,
    };
    uint8_t *vram = calloc(65536u, 1u);
    rdv_risc *risc = calloc(1u, sizeof(*risc));
    rdv_fabric *fabric = calloc(1u, sizeof(*fabric));
    CHECK(vram && risc && fabric);
    rdv_memory memory = {.local = vram, .local_bytes = 65536u};
    const uint32_t low = 0x100u, high = 0x200u;
    unsigned observed = 0u;
    if (observation) {
        memory.write_observer = observed_write;
        memory.write_observer_user = &observed;
        if (observation == 1) {
            memory.observer_min_addr = &low;
            memory.observer_max_addr = &high;
        }
    }
    risc->memory = &memory;
    rdv_software_graphics graphics;
    rdv_software_graphics_init(&graphics, risc, true);
    CHECK(rdv_fabric_init(fabric, &profile) == RDV_OK);
    graphics.fabric = fabric;
    const rdv_graphics_interface api = rdv_software_graphics_interface(&graphics);
    rdv_graphics_packet packet = {
        .kind = RDV_IC_FILL, .opcode = 0xe8u, .length = 1984u,
        .fill_registers = {bpp, UINT32_MAX, 0x1234abcdu},
    };
    uint64_t cycle = 0;
    const uint64_t start = host_ticks();
    for (unsigned i = 0u; i < fills; ++i) {
        packet.base_address = (0x1000u + ((i * 397u) & 0x7fffu)) & ~(bpp - 1u);
        packet.fill_registers[2] += 0x013579abu;
        uint64_t token;
        CHECK(api.submit(&graphics, &packet, &token) == RDV_OK);
        do {
            CHECK(api.tick(&graphics, ++cycle) == RDV_OK);
        } while (graphics.active);
        CHECK(graphics.completed_token == token);
    }
    const double elapsed = host_ms(start);
    uint32_t hash = 2166136261u;
    for (unsigned i = 0u; i < 65536u; ++i)
        hash = (hash ^ vram[i]) * 16777619u;
    printf("fill%u-observer%d %.3f cycles=%" PRIu64 " bytes=%" PRIu64 " writes=%u hash=%08x\n",
           bpp * 8u, observation, elapsed, cycle, fabric->stats.pixel_bytes, observed, hash);
    free(fabric);
    free(risc);
    free(vram);
}

static uint32_t encode(uint8_t op, uint8_t d, uint8_t s2, uint8_t s1) {
    return ((uint32_t)op << 24u) | ((uint32_t)d << 16u) | ((uint32_t)s2 << 8u) | s1;
}

static void bench_risc(void) {
    static uint8_t vram[16384u];
    const uint32_t program[] = {
        encode(0x12u, 180u, 181u, 182u), encode(0x12u, 182u, 182u, 180u),
        encode(0x03u, 181u, 181u, 0xc3u), encode(0x03u, 183u, 181u, 0xf3u),
        encode(0x52u, 182u, 180u, 0u), encode(0x5cu, 183u, 180u, 183u),
        encode(0x5du, 181u, 182u, 183u), encode(0x5eu, 181u, 180u, 181u),
        encode(0x4cu, 183u, 183u, 0x64u), encode(0x4du, 180u, 180u, 0x52u),
        encode(0x01u, 190u, 190u, 1u), 0x61fff4beu, encode(0x10u, 0u, 0u, 0u),
        0x6d000000u,
    };
    for (unsigned i = 0u; i < sizeof(program) / sizeof(*program); ++i) {
        const uint32_t word = program[i];
        vram[0x1000u + i * 4u] = (uint8_t)(word >> 24u);
        vram[0x1001u + i * 4u] = (uint8_t)(word >> 16u);
        vram[0x1002u + i * 4u] = (uint8_t)(word >> 8u);
        vram[0x1003u + i * 4u] = (uint8_t)word;
    }
    vrd_jit *jit = calloc(1u, sizeof(*jit));
    vrd_cpu cpu;
    CHECK(jit && vrd_jit_init(jit, VRD_ARCH_X86_64, VRD_CODE_CACHE_BYTES));
    vrd_cpu_init(&cpu, vram, sizeof(vram), NULL);
    cpu.jit = jit;
    cpu.pc = 0x1000u;
    cpu.gpr[190] = 10000000u;
    cpu.gpr[181] = 0xfedcb982u;
    cpu.gpr[182] = 0x87654321u;
    const uint64_t start = host_ticks();
    CHECK(vrd_jit_run(jit, &cpu, 200000000) == VRD_EXIT_HALT);
    CHECK(cpu.gpr[190] == 0u && cpu.retired > 20000000u);
    printf("risc %.3f cycles=%" PRIu64 " retired=%" PRIu64 " state=%08x,%08x,%08x,%08x code=%" PRIu64 "\n",
           host_ms(start), cpu.cycles, cpu.retired, cpu.gpr[180], cpu.gpr[181], cpu.gpr[182],
           cpu.gpr[183], jit->stats.bytes_emitted);
    vrd_jit_destroy(jit);
    free(jit);
}

int main(void) {
    bench_fill(4u, 1);
    bench_fill(2u, 1);
    bench_fill(1u, 1);
    bench_fill(4u, 2);
    bench_risc();
    return 0;
}
