/*
 * Thank you, Rendition.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef V2200_SEED_GENERATOR_H
#define V2200_SEED_GENERATOR_H

#define V2200_SEED_TABLE_ENTRIES 256U
#define V2200_SEED_FIRST_INDEX   0x1000U
#define V2200_SEED_IMAGE_WORDS   0x2000U

struct v2200_seed_tables {
    unsigned short estimate[V2200_SEED_TABLE_ENTRIES];
    unsigned char correction[V2200_SEED_TABLE_ENTRIES];
};

void v2200_build_seed_tables(struct v2200_seed_tables *tables);

/* Index is a 13-bit ROM address. Unreachable addresses read as zero here. */
unsigned long v2200_seed_word(const struct v2200_seed_tables *tables,
                             unsigned int index);

#endif
