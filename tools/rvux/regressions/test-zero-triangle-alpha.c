#include "rdv2x/risc.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t memory[128 * 1024];
static rdv_risc risc;
static rdv_graphics_packet packet;
static uint32_t pixels[32];
static unsigned submitted;

static rdv_result read_pixel(void *user, uint32_t address, unsigned width, uint32_t *value)
{
    (void)user;
    assert(width == 4u);
    if (address == 0xffe00c18u) {
        *value = risc.drawctl;
        return RDV_OK;
    }
    if (address >= 0xffe00800u && address < 0xffe00900u) {
        *value = pixels[(address - 0xffe00800u) / 8u];
        return RDV_OK;
    }
    fprintf(stderr, "Unexpected read at %08x\n", address);
    return RDV_ERR_MEMORY;
}

static rdv_result submit(void *user, const rdv_graphics_packet *p, uint64_t *token)
{
    (void)user;
    packet = *p;
    *token = ++submitted;
    return RDV_OK;
}

static rdv_result poll(void *user, uint64_t token, bool *complete)
{
    (void)user;
    (void)token;
    *complete = true;
    return RDV_OK;
}

static rdv_result write_pixel(void *user, uint8_t index, uint32_t value)
{
    (void)user;
    assert(index == 19u);
    pixels[index] = value;
    return RDV_OK;
}

static void check(FILE *uc, uint32_t source_mode, uint32_t drawctl,
                  uint32_t draw, uint32_t foreground, uint32_t alpha,
                  uint32_t gradient, unsigned threshold, uint32_t expected)
{
    rdv_memory mem = { .local = memory, .local_bytes = sizeof(memory), .mmio_read = read_pixel };
    const rdv_graphics_interface api = { .submit = submit, .poll = poll };
    memset(memory, 0, sizeof(memory));
    assert(!fseek(uc, 0x800, SEEK_SET));
    assert(fread(memory + 0x8000, 1, 0xb370, uc) == 0xb370u);
    assert(rdv_memory_write(&mem, 0x1000, 4, 0x6d000000u) == RDV_OK);
    rdv_risc_init(&risc, RDV_CHIP_V2200, &mem);
    rdv_risc_bind_graphics(&risc, &api);
    rdv_risc_bind_pixel_registers(&risc, NULL, write_pixel);
    submitted = 0u;
    pixels[1] = source_mode;
    pixels[5] = 0x0250066cu;
    pixels[19] = foreground;
    pixels[23] = 0x001f001fu;
    pixels[26] = UINT32_MAX;
    pixels[29] = threshold;
    assert(rdv_risc_write_reg(&risc, 40u, drawctl) == RDV_OK);
    assert(rdv_risc_write_reg(&risc, 133u, alpha) == RDV_OK);
    assert(rdv_risc_write_reg(&risc, 149u, gradient) == RDV_OK);
    assert(rdv_risc_write_reg(&risc, 254u, 0x1000u) == RDV_OK);
    for (unsigned i = 240; i <= 243; ++i)
        assert(rdv_risc_write_reg(&risc, (uint8_t)i, 0x121100u + i) == RDV_OK);
    rdv_risc_host_start(&risc, draw);
    for (unsigned i = 0; i < 2048u && !risc.halted && !risc.faulted; ++i)
        (void)rdv_risc_tick(&risc);
    printf("pc=%04x fault=%u halted=%u submitted=%u alpha=%08x restored=%08x\n",
           draw, (unsigned)risc.faulted, (unsigned)risc.halted, submitted,
           packet.triangle_registers[5], rdv_risc_peek_reg(&risc, 133u));
    assert(!risc.faulted && risc.halted && submitted == 1u);
    assert(packet.triangle_registers[5] == expected);
    assert(rdv_risc_peek_reg(&risc, 133u) == alpha);
    assert(pixels[19] == foreground);
    for (unsigned i = 240; i <= 243; ++i)
        assert(rdv_risc_peek_reg(&risc, (uint8_t)i) == 0x121100u + i);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    FILE *uc = fopen(argv[1], "rb");
    assert(uc);
    check(uc, 0x20804u, 0xffbu, 0xadd8u, 0xffa0b1d3u, 0, 0, 0, 0xff0000u);
    check(uc, 0x20834u, 0x0ebu, 0xcfecu, 0x00c6c6c6u, 0, 0, 0, 0xff0000u);
    check(uc, 0x20834u, 0x0ebu, 0xcfecu, 0x00c6c6c6u, 0x10000u, 0, 0, 0xff0000u);
    check(uc, 0x20804u, 0xffbu, 0xadd8u, 0xffa0b1d3u, 0, 65536, 0, 0);
    check(uc, 0x20834u, 0x0ebu, 0xcfecu, 0x00c6c6c6u, 0, 0, 64, 0);
    check(uc, 0x20004u, 0xffbu, 0xadd8u, 0xffa0b1d3u, 0, 0, 0, 0);
    fclose(uc);
    puts("6 zero triangle alpha cases passed");
    return 0;
}
