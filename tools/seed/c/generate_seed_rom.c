/*
 * Thank you, Rendition.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/*
 * SEEDROM  -  Build the V2200 reciprocal tables and expanded ROM image.
 *
 * Build with generate_seed_rom.c and seed_rom_v2200.c. The tables are
 * made from integer reciprocals and need no input file. Binary output
 * has the most significant byte first, regardless of the host.
 */

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "seed_rom_v2200.h"

#if CHAR_BIT != 8
#error SEEDROM requires eight-bit bytes for its binary output.
#endif

struct rom_file {
    const char *name;
    int (*write)(FILE *file, const struct v2200_seed_tables *tables);
};

static int
put_word(FILE *file, unsigned long word, unsigned int bytes)
{
    while (bytes != 0U) {
        --bytes;
        if (fputc((int)((word >> (8U * bytes)) & 0xffUL), file) == EOF)
            return 0;
    }
    return 1;
}

static int
write_estimates(FILE *file, const struct v2200_seed_tables *tables)
{
    unsigned int address;

    for (address = 0; address < V2200_SEED_TABLE_ENTRIES; ++address)
        if (!put_word(file, tables->estimate[address], 2U))
            return 0;
    return 1;
}

static int
write_corrections(FILE *file, const struct v2200_seed_tables *tables)
{
    return fwrite(tables->correction, 1, V2200_SEED_TABLE_ENTRIES, file)
        == V2200_SEED_TABLE_ENTRIES;
}

static int
write_image(FILE *file, const struct v2200_seed_tables *tables)
{
    unsigned int index;

    for (index = 0; index < V2200_SEED_IMAGE_WORDS; ++index)
        if (!put_word(file, v2200_seed_word(tables, index), 4U))
            return 0;
    return 1;
}

static int
save_rom_file(const char *directory, const struct rom_file *output,
              const struct v2200_seed_tables *tables)
{
    char *path;
    FILE *file;
    int ok;

    path = malloc(strlen(directory) + strlen(output->name) + 2U);
    if (path == NULL) {
        fputs("seedrom: out of memory\n", stderr);
        return 0;
    }
    sprintf(path, "%s/%s", directory, output->name);

    file = fopen(path, "wb");
    if (file == NULL) {
        perror(path);
        free(path);
        return 0;
    }

    ok = output->write(file, tables);
    if (fclose(file) == EOF)
        ok = 0;

    if (ok)
        printf("Wrote %s\n", path);
    else
        fprintf(stderr, "seedrom: could not finish writing %s\n", path);
    free(path);
    return ok;
}

static void
usage(FILE *file)
{
    fputs("Usage: seedrom [--output-dir DIRECTORY]\n"
          "Build the V2200 seed image and both lookup tables.\n"
          "Output goes to an existing directory (default: current directory).\n",
          file);
}

int
main(int argc, char *argv[])
{
    static const struct rom_file outputs[] = {
        { "v2200_estimate256_be16.bin", write_estimates },
        { "v2200_correction256_u8.bin", write_corrections },
        { "v2200_seed_8192_be32.bin", write_image }
    };
    const char *directory = ".";
    struct v2200_seed_tables tables;
    size_t i;

    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        usage(stdout);
        return EXIT_SUCCESS;
    }
    if (argc == 3 && strcmp(argv[1], "--output-dir") == 0 && argv[2][0] != '\0') {
        directory = argv[2];
    } else if (argc != 1) {
        usage(stderr);
        return EXIT_FAILURE;
    }

    v2200_build_seed_tables(&tables);
    for (i = 0; i < sizeof(outputs) / sizeof(outputs[0]); ++i)
        if (!save_rom_file(directory, &outputs[i], &tables))
            return EXIT_FAILURE;
    return EXIT_SUCCESS;
}
