/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * ZXC - High-performance lossless compression
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */

/*
 * Recipe for tests/conformance/v<N>/valid: the options each vector was produced with.
 * test_conformance.c checks that each entry still round-trips under the committed
 * file header; a newer encoder may produce other bytes.
 *
 * The input is the committed <name>.expected, not a generator: third-party
 * decoders need that plaintext as their reference, so it stays the only copy.
 * Fields are explicit even at their defaults, so a changed default shows up as
 * a corpus diff instead of silently re-cutting vectors.
 */

#ifndef ZXC_VALID_CASES_H
#define ZXC_VALID_CASES_H

#include <stddef.h>

#include "recipe.h"

#define VC_KB(n) ((size_t)(n) * 1024U)
#define VC_MB(n) ((size_t)(n) * 1024U * 1024U)

typedef struct {
    const char* name; /* <name>.expected -> <name>.zxc */
    const char* dict; /* .zxd basename in the same directory, or NULL */
    recipe_t opts;
} valid_case_t;

/* Grouped as in README.md "Vector coverage"; keep the two in step. */
static const valid_case_t VALID_CASES[] = {
    /* One vector per decoder-visible trait. all_zeros_4k (offset-1 overlap run)
     * and max_offset_128k earn theirs on payload shape, not on any header field:
     * counting header traits alone would wrongly call them redundant. */
    {"empty", NULL, {.level = 3, .block_size = VC_KB(512)}},
    {"all_256_values", NULL, {.level = 3, .block_size = VC_KB(512)}},
    {"all_zeros_4k", NULL, {.level = 3, .block_size = VC_KB(512)}},
    {"max_offset_128k", NULL, {.level = 3, .block_size = VC_KB(512)}},

    /* Block types and literal encodings: the only PAK, the only RLE literals
     * (enc_lit = 1), the only PivCo literals (enc_lit = 2). */
    {"text_64k_level1", NULL, {.level = 1, .block_size = VC_KB(512)}},
    {"spl_rle_4k", NULL, {.level = 3, .block_size = VC_KB(512)}},
    {"spl_pivco_wide_l7", NULL, {.level = 7, .block_size = VC_KB(512)}},

    /* Token section: the only enc_tok = 2. */
    {"spl_tok_huffman_l7", NULL, {.level = 7, .block_size = VC_KB(512)}},

    /* Checksums on their own, so a failure here is not confounded with the
     * dictionary vectors below (the only other place they are exercised).
     * random_4k_checksum is one block, seed 0, which a v8-era decoder still
     * passes; multiblock_checksum seeds block j with j, so seed-0 decoding
     * fails at block 1. */
    {"random_4k_checksum", NULL, {.level = 3, .block_size = VC_KB(512), .checksum_enabled = 1}},
    {"multiblock_checksum", NULL, {.level = 3, .block_size = VC_KB(4), .checksum_enabled = 1}},

    /* Chunk sizes, block counts, seek table. seekable_2groups is the only vector
     * past ZXC_SEEK_GROUP blocks (66 at the 4 KB floor), so the only one whose
     * table has a second group; its blocks differ in size, so an entry read at
     * the wrong group offset lands on the wrong block. */
    {"multiblock_mixed", NULL, {.level = 3, .block_size = VC_KB(4)}},
    {"text_64k_bs2m", NULL, {.level = 3, .block_size = VC_MB(2)}},
    {"seekable_4blocks", NULL, {.level = 3, .block_size = VC_KB(8), .seekable = 1}},
    {"seekable_2groups", NULL, {.level = 3, .block_size = VC_KB(4), .seekable = 1}},

    /* Both dictionary modes: without a shared Huffman table (enc_lit = 0) and
     * with one (enc_lit = 3). A decoder can pass one and fail the other.
     * dict_no_checksum is dict_http's input and dictionary with checksums off,
     * so a decoder failing one and not the other has named its own bug. */
    {"dict_http", "dict_http.zxd", {.level = 3, .block_size = VC_KB(512), .checksum_enabled = 1}},
    {"dict_no_checksum", "dict_http.zxd", {.level = 3, .block_size = VC_KB(512)}},
    {"dict_seekable_l7",
     "dict_text.zxd",
     {.level = 7, .block_size = VC_KB(512), .checksum_enabled = 1, .seekable = 1}},

    /* A dictionary whose ID is 0: only the header's HAS_DICTIONARY flag tells
     * it is required. A decoder reading ID 0 as "no dictionary" fails here. */
    {"dict_id_zero", "dict_id_zero.zxd", {.level = 3, .block_size = VC_KB(512)}},
};

#define VALID_CASE_COUNT (sizeof(VALID_CASES) / sizeof(VALID_CASES[0]))

#endif /* ZXC_VALID_CASES_H */
