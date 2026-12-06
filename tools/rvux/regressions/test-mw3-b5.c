#include "rdv2x/risc.h"

#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static uint8_t vram[128 * 1024];
static rdv_risc risc;

static uint32_t float_bits(float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

static void check(FILE *uc, unsigned scale, const float normalized[3])
{
    static const uint8_t inputs[] = {65, 81, 97};
    static const uint8_t outputs[] = {248, 222, 223};
    rdv_memory mem = { .local = vram, .local_bytes = sizeof(vram) };
    assert(!fseek(uc, 0x800, SEEK_SET));
    assert(fread(vram + 0x8000, 1, 0xa000, uc) == 0xa000);
    assert(rdv_memory_write(&mem, 0xcc9c, 4, 0x6d000000) == RDV_OK);
    rdv_risc_init(&risc, RDV_CHIP_V2200, &mem);
    risc.seg = 0x3210;
    for (unsigned i = 0; i < 3; ++i)
        assert(rdv_risc_write_reg(&risc, inputs[i], float_bits(ldexpf(normalized[i], -(int)scale))) == RDV_OK);
    assert(rdv_risc_write_reg(&risc, 182, scale) == RDV_OK);
    rdv_risc_host_start(&risc, 0xcc90);
    for (unsigned i = 0; i < 1024 && !risc.halted && !risc.faulted; ++i)
        (void)rdv_risc_tick(&risc);
    if (risc.faulted || !risc.halted)
        fprintf(stderr, "scale=%u fault=%u PC=%08x IR=%08x\n",
                scale, risc.faulted, risc.fault_pc, risc.fault_ir);
    assert(!risc.faulted && risc.halted);
    for (unsigned i = 0; i < 3; ++i) {
        const uint32_t actual = rdv_risc_peek_reg(&risc, outputs[i]);
        const uint32_t expected = (uint32_t)normalized[i];
        if (actual != expected)
            fprintf(stderr, "scale=%u vertex=%u actual=%08x expected=%08x\n", scale, i, actual, expected);
        assert(actual == expected);
        assert(rdv_risc_peek_reg(&risc, inputs[i]) == float_bits(ldexpf(normalized[i], -(int)scale)));
    }
    assert(rdv_risc_peek_reg(&risc, 182) == scale);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    FILE *uc = fopen(argv[1], "rb");
    assert(uc);
    const float ordinary[] = {8388611.0f, 1048581.0f, 16777215.0f};
    const float small[] = {0.0f, 0.875f, 1024.5f};
    for (unsigned scale = 0; scale <= 60; ++scale) {
        check(uc, scale, ordinary);
        check(uc, scale, small);
    }
    /* Reciprocal depths from the first traced scale-32 Training 1 triangle. */
    const float training_q[] = {15045343.0f, 13129949.0f, 13129949.0f};
    check(uc, 32, training_q);
    fclose(uc);
    puts("123 reciprocal-depth conversion cases passed");
    return 0;
}
