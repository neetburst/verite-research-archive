/*
 * Thank you, Rendition.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/*
 *                     V2200 RECIPROCAL SEED ROM
 *
 * This reconstructs the two lookup tables described in US 6,240,338.
 * The fixed-point convention comes from V2200 rev 06 capture RUN0017.
 * All arithmetic is unsigned and needs at most 32 bits.
 */

#include "seed_rom_v2200.h"

#define NIBBLE_BITS 4U
#define NIBBLE_MASK 0x0fU
#define SEED_SHIFT  17U

/*
 * A fraction selects a bucket of normalized operands. Take the reciprocal
 * at its upper edge and truncate to Q14 before forming the correction.
 * The numerator is 4096 * 16384, giving one integer division per sample.
 */
static unsigned int
reciprocal(unsigned int fraction)
{
    return (unsigned int)((1UL << 26) / (V2200_SEED_FIRST_INDEX + fraction + 1U));
}

static unsigned int
estimate_address(unsigned int fraction)
{
    return fraction >> NIBBLE_BITS;
}

static unsigned int
correction_address(unsigned int fraction)
{
    /* Join bits 11..8 to bits 3..0; the middle four bits are shared. */
    return (estimate_address(fraction) & ~NIBBLE_MASK) | (fraction & NIBBLE_MASK);
}

static void
build_estimates(struct v2200_seed_tables *tables)
{
    unsigned int address;
    unsigned int fraction;

    for (address = 0; address < V2200_SEED_TABLE_ENTRIES; ++address) {
        /* Within each group of 16, the last reciprocal is the smallest. */
        fraction = (address << NIBBLE_BITS) | NIBBLE_MASK;
        tables->estimate[address] = (unsigned short)reciprocal(fraction);
    }
}

static void
build_corrections(struct v2200_seed_tables *tables)
{
    unsigned int address;
    unsigned int fraction;
    unsigned int middle;
    unsigned int error;
    unsigned int least;

    for (address = 0; address < V2200_SEED_TABLE_ENTRIES; ++address) {
        fraction = ((address & ~NIBBLE_MASK) << NIBBLE_BITS)
                 | (address & NIBBLE_MASK);
        least = reciprocal(fraction) - tables->estimate[estimate_address(fraction)];

        /*
         * This correction serves every value of the omitted middle nibble.
         * Use the smallest residual so the sum cannot exceed the reciprocal.
         */
        for (middle = 1; middle <= NIBBLE_MASK; ++middle) {
            fraction += 1U << NIBBLE_BITS;
            error = reciprocal(fraction) - tables->estimate[estimate_address(fraction)];
            if (error < least)
                least = error;
        }
        tables->correction[address] = (unsigned char)least;
    }
}

void
v2200_build_seed_tables(struct v2200_seed_tables *tables)
{
    build_estimates(tables);
    build_corrections(tables);
}

unsigned long
v2200_seed_word(const struct v2200_seed_tables *tables, unsigned int index)
{
    unsigned int fraction;
    unsigned int sum;

    /* Normalization sets the high address bit. Pad the unused lower half. */
    if (index < V2200_SEED_FIRST_INDEX)
        return 0UL;

    fraction = index - V2200_SEED_FIRST_INDEX;
    sum = tables->estimate[estimate_address(fraction)]
        + tables->correction[correction_address(fraction)];

    /* The SEED register holds the sum in bits 31..17. */
    return (unsigned long)sum << SEED_SHIFT;
}
