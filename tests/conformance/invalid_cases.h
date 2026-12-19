/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * ZXC - High-performance lossless compression
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */

/*
 * Recipe for the generated invalid vectors.
 *
 */

#ifndef ZXC_INVALID_CASES_H
#define ZXC_INVALID_CASES_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../include/zxc_buffer.h"
#include "../../include/zxc_error.h"
#include "recipe.h"
/* Private header: zxc_hash8/zxc_hash16 to re-sign patched headers. */
#include "zxc_internal.h"

/* Offset of the first block header; blocks follow the file header. */
#define BLK0 ZXC_FILE_HEADER_SIZE
/* Offset of the first block's payload (its SPL/PAK sub-header). */
#define PAY0 (BLK0 + ZXC_BLOCK_HEADER_SIZE)

/* Expected rejection reason, per vector.
 *
 * Asserting only "was rejected" is not enough: across the v6 and v7 bumps every
 * vector started failing on the version byte instead of its own defect, and the
 * suite kept printing PASS. Pinning the code is what makes that visible. A
 * vector missing from this table is a failure. */
typedef struct {
    const char* name; /* file stem, without the .zxc */
    int expected;     /* zxc_error_t the decoder must return */
    const char* dict; /* .zxd to offer, a basename in valid/, or NULL */
    int via_seekable; /* defect only visible to the seekable reader: the block's access must refuse
                       */
    int generated;    /* built by build_invalid(); the rest are static files */
    int block_api;    /* block 0 alone must fail the same way through zxc_decompress_block */
} invalid_expect_t;

static const invalid_expect_t INVALID_EXPECT[] = {
    {"all_0xff_garbage", .expected = ZXC_ERROR_BAD_MAGIC},
    {"bad_block_checksum", ZXC_ERROR_BAD_CHECKSUM, .generated = 1},
    {"bad_block_size_field", ZXC_ERROR_BAD_BLOCK_SIZE, .generated = 1},
    {"block_exceeds_block_size", ZXC_ERROR_BAD_BLOCK_SIZE, .generated = 1},
    {"bad_block_type", ZXC_ERROR_BAD_BLOCK_TYPE, .generated = 1},
    {"bad_checksum_algo", ZXC_ERROR_BAD_HEADER, .generated = 1},
    {"bad_enc_lit", ZXC_ERROR_CORRUPT_DATA, .generated = 1},
    {"bad_eof_compsize", ZXC_ERROR_BAD_HEADER, .generated = 1},
    {"bad_header_checksum", ZXC_ERROR_BAD_HEADER, .generated = 1},
    {"bad_magic", .expected = ZXC_ERROR_BAD_MAGIC},
    {"bad_version", .expected = ZXC_ERROR_BAD_VERSION},
    {"corrupt_payload", ZXC_ERROR_BAD_CHECKSUM, .generated = 1},
    {"dict_required", ZXC_ERROR_DICT_REQUIRED, .generated = 1},
    {"pak_forged_offset", ZXC_ERROR_BAD_OFFSET, .generated = 1},
    {"spl_forged_enc_off", ZXC_ERROR_CORRUPT_DATA, .generated = 1},
    {"spl_insufficient_slack", ZXC_ERROR_CORRUPT_DATA, .generated = 1},
    {"magic_then_zeros", .expected = ZXC_ERROR_BAD_VERSION},
    {"too_short_4bytes", .expected = ZXC_ERROR_SRC_TOO_SMALL},
    {"truncated_header_only", ZXC_ERROR_SRC_TOO_SMALL, .generated = 1},
    {"truncated_mid_block", ZXC_ERROR_SRC_TOO_SMALL, .generated = 1},
    {"zero_length", .expected = ZXC_ERROR_SRC_TOO_SMALL},
    {"sek_forged_entry", 0, NULL, 1, .generated = 1},
    {"sek_flag_no_table", ZXC_ERROR_CORRUPT_DATA, .generated = 1},
    {"sek_table_no_flag", ZXC_ERROR_CORRUPT_DATA, .generated = 1},
    {"sek_reserved_set", ZXC_ERROR_CORRUPT_DATA, .generated = 1},
    {"sek_flags_set", ZXC_ERROR_CORRUPT_DATA, .generated = 1},
    {"eof_reserved_set", ZXC_ERROR_BAD_HEADER, .generated = 1},
    {"eof_flags_set", ZXC_ERROR_BAD_HEADER, .generated = 1},
    {"bad_block_header_checksum", ZXC_ERROR_BAD_HEADER, .generated = 1},
    {"bad_footer_size", ZXC_ERROR_CORRUPT_DATA, .generated = 1},
    {"bad_footer_digest", ZXC_ERROR_BAD_CHECKSUM, .generated = 1},
    {"spl_forged_offset", ZXC_ERROR_BAD_OFFSET, .generated = 1},
    {"spl_output_overflow", ZXC_ERROR_OVERFLOW, .generated = 1},
    {"varint_too_long", ZXC_ERROR_OVERFLOW, .generated = 1, .block_api = 1},
    {"dict_id_mismatch", ZXC_ERROR_DICT_MISMATCH, "dict_http.zxd", 0, .generated = 1},
    {"header_reserved_flag_set", ZXC_ERROR_BAD_HEADER, .generated = 1},
    {"header_reserved_byte_set", ZXC_ERROR_BAD_HEADER, .generated = 1},
    {"trailing_not_magic", ZXC_ERROR_CORRUPT_DATA, .generated = 1},
    {"trailing_short", ZXC_ERROR_CORRUPT_DATA, .generated = 1},
    {"block_spans_eof", ZXC_ERROR_CORRUPT_DATA, .generated = 1},
};
#define INVALID_EXPECT_COUNT (sizeof INVALID_EXPECT / sizeof INVALID_EXPECT[0])

/* Re-sign an 8-byte block header at @p b after patching it. */
static void resign_block_header(uint8_t* b) {
    uint8_t tmp[ZXC_BLOCK_HEADER_SIZE];
    memcpy(tmp, b, ZXC_BLOCK_HEADER_SIZE);
    tmp[7] = 0;
    b[7] = zxc_hash8(tmp);
}

static size_t find_eof_block(const uint8_t* d, size_t n, int has_checksum) {
    size_t p = BLK0;
    while (p + ZXC_BLOCK_HEADER_SIZE <= n) {
        const uint8_t t = d[p];
        if (t == ZXC_BLOCK_EOF) return p;
        const uint32_t comp = zxc_le32(d + p + 3);
        p += ZXC_BLOCK_HEADER_SIZE + comp + (has_checksum ? ZXC_BLOCK_CHECKSUM_SIZE : 0);
    }
    return 0;
}

/* Compressible, deterministic, and long enough to make a SPL block. */
static size_t make_text(uint8_t** out) {
    static const char unit[] = "the quick brown fox jumps over the lazy dog. ";
    const size_t ulen = sizeof(unit) - 1, reps = 40, n = ulen * reps;
    uint8_t* p = (uint8_t*)malloc(n);
    if (!p) {
        *out = NULL;
        return 0;
    }
    for (size_t i = 0; i < reps; i++) memcpy(p + i * ulen, unit, ulen);
    *out = p;
    return n;
}

/* Compress @p in with recipe @p r into a fresh buffer. Returns size, 0 on failure. */
static size_t build_base(const uint8_t* in, size_t in_size, const recipe_t* r, uint8_t** out) {
    const size_t cap = zxc_compress_bound(in_size) + 4096;
    uint8_t* buf = (uint8_t*)malloc(cap);
    if (!buf) return 0;
    const int64_t n = recipe_compress(r, NULL, 0, NULL, in, in_size, buf, cap);
    if (n <= 0) {
        fprintf(stderr, "  compress failed: %s\n", zxc_error_name((int)n));
        free(buf);
        return 0;
    }
    *out = buf;
    return (size_t)n;
}

/* Total length of a prefix varint, known from its first byte alone (Prefix Varint Encoding). */
static size_t varint_len(uint8_t b0) {
    if (b0 < 0x80U) return 1;
    if (b0 < 0xC0U) return 2;
    if (b0 < 0xE0U) return 3;
    return 4; /* out of spec: no legitimate value needs it */
}

/* Section offsets inside block 0's SPL payload, read off the wire. Returns 0
 * unless the block has the shape the patches assume, so a heuristic change
 * makes the generator complain instead of shipping vectors that test nothing. */
typedef struct {
    size_t tok, off, extras;
} spl_layout_t;

static int spl_layout(const uint8_t* d, size_t n, spl_layout_t* L) {
    if (d[BLK0] != ZXC_BLOCK_SPL) return 0;
    const uint32_t comp = zxc_le32(d + BLK0 + 3);
    const uint32_t n_seq = zxc_le32(d + PAY0);
    const uint32_t n_lit = zxc_le32(d + PAY0 + 4);
    const uint8_t enc_lit = d[PAY0 + 8], enc_tok = d[PAY0 + 9], enc_off = d[PAY0 + 11];
    if (enc_lit != 0 || enc_tok != 0 || n_seq == 0) return 0; /* RAW sections only */
    L->tok = PAY0 + ZXC_SPL_HEADER_BINARY_SIZE + n_lit;
    L->off = L->tok + n_seq;
    L->extras = L->off + (size_t)n_seq * (enc_off ? 1U : 2U);
    if (L->extras + 8 > PAY0 + comp || L->extras + 8 > n) return 0;
    for (uint32_t i = 0; i < n_seq; i++) {
        const uint8_t tok = d[L->tok + i];
        if ((tok >> 4) == 15U || (tok & 15U) == 15U) return 1;
    }
    return 0;
}

/* The five well-formed archives every vector is patched from. Built once. */
typedef struct {
    uint8_t *plain, *chk, *pak, *seek, *wide;
    size_t n_plain, n_chk, n_pak, n_seek, n_wide;
    int state; /* 0 unbuilt, 1 ready, -1 failed (do not retry, do not leak) */
} invalid_bases_t;

static void invalid_bases_free(invalid_bases_t* b);

static int invalid_bases(invalid_bases_t* b) {
    if (b->state) return b->state > 0;

    uint8_t* text = NULL;
    const size_t text_n = make_text(&text);
    if (!text_n) {
        b->state = -1;
        return 0;
    }

    /* One recipe, then one trait changed per base. */
    recipe_t plain = {0};
    plain.level = 3;
    plain.block_size = 4096;
    plain.checksum_enabled = 0;

    recipe_t chk = plain;
    chk.checksum_enabled = 1;

    recipe_t pak = plain;
    pak.level = 1; /* levels 1-2 emit PAK blocks */

    recipe_t seek = plain;
    seek.seekable = 1; /* appends the SEK block sek_forged_entry patches */

    b->n_plain = build_base(text, text_n, &plain, &b->plain);
    b->n_chk = build_base(text, text_n, &chk, &b->chk);
    b->n_pak = build_base(text, text_n, &pak, &b->pak);
    b->n_seek = build_base(text, text_n, &seek, &b->seek);

    /* One 8 KB block holding three texts: past 4 KB, within the decoder's margin. */
    recipe_t wide = plain;
    wide.block_size = 8192;
    uint8_t* const text3 = (uint8_t*)malloc(3 * text_n);
    if (text3) {
        for (size_t i = 0; i < 3; i++) memcpy(text3 + i * text_n, text, text_n);
        b->n_wide = build_base(text3, 3 * text_n, &wide, &b->wide);
        free(text3);
    }
    free(text);

    if (!b->n_plain || !b->n_chk || !b->n_pak || !b->n_seek || !b->n_wide) {
        invalid_bases_free(b);
        b->state = -1;
        return 0;
    }

    /* Every SPL patch below addresses a fixed offset inside block 0's sub-header.
     * If a heuristic change ever made that block RAW, the patches would land on
     * literal bytes and the vectors would quietly stop testing anything. */
    if (b->plain[BLK0] != ZXC_BLOCK_SPL || b->chk[BLK0] != ZXC_BLOCK_SPL) {
        fprintf(stderr, "  block 0 is type %u/%u, expected SPL - vectors would test nothing\n",
                b->plain[BLK0], b->chk[BLK0]);
        invalid_bases_free(b);
        b->state = -1;
        return 0;
    }
    /* Past 4 KB compressed, block_exceeds_block_size would be refused on its
     * payload size, with the same code, and stop testing the decoded size. */
    if (zxc_le32(b->wide + BLK0 + 3) > 4096) {
        fprintf(stderr, "  wide block 0 compresses past 4 KB - vector would test nothing\n");
        invalid_bases_free(b);
        b->state = -1;
        return 0;
    }
    b->state = 1;
    return 1;
}

/* Build one named vector into a fresh buffer. Returns 0 on failure.
 *
 * Each vector starts from a pristine copy of one base, patches one field, and
 * re-signs whatever checksum covers that field. */
static int build_invalid(invalid_bases_t* b, const char* name, uint8_t** out, size_t* out_n) {
    if (!invalid_bases(b)) return 0;

    size_t n = b->n_plain;
    const uint8_t* src = b->plain;
    if (!strcmp(name, "bad_block_checksum") || !strcmp(name, "corrupt_payload") ||
        !strcmp(name, "bad_footer_digest")) {
        n = b->n_chk;
        src = b->chk;
    } else if (!strcmp(name, "pak_forged_offset")) {
        n = b->n_pak;
        src = b->pak;
    } else if (!strcmp(name, "sek_forged_entry") || !strcmp(name, "sek_table_no_flag") ||
               !strcmp(name, "sek_reserved_set") || !strcmp(name, "sek_flags_set")) {
        n = b->n_seek;
        src = b->seek;
    } else if (!strcmp(name, "block_exceeds_block_size")) {
        n = b->n_wide;
        src = b->wide;
    }

    if (n < ZXC_FILE_HEADER_SIZE + ZXC_BLOCK_HEADER_SIZE + ZXC_FILE_FOOTER_MIN_SIZE) {
        fprintf(stderr, "  base archive for '%s' is only %zu bytes\n", name, n);
        return 0;
    }

    /* 4 spare bytes: the trailing_* vectors append to the archive. */
    uint8_t* d = (uint8_t*)malloc(n + 4);
    if (!d) return 0;
    memcpy(d, src, n);
    size_t len = n;
    int ok = 1;

    /* --- File-header defects (checksum re-signed, except where it IS the defect) */
    if (!strcmp(name, "bad_block_size_field")) {
        d[5] = 31; /* block-size code outside [12,21] */
        zxc_file_header_sign(d);
    } else if (!strcmp(name, "block_exceeds_block_size")) {
        d[5] = 12; /* 4 KB declared, the block decodes more */
        zxc_file_header_sign(d);
    } else if (!strcmp(name, "bad_checksum_algo")) {
        d[6] = (uint8_t)((d[6] & 0xF0U) | 0x0FU); /* checksum algorithm id != 0 */
        zxc_file_header_sign(d);
    } else if (!strcmp(name, "bad_header_checksum")) {
        zxc_file_header_sign(d);
        d[14] ^= 0xFFU; /* the checksum itself is the defect: corrupt it last */
    } else if (!strcmp(name, "header_reserved_flag_set")) {
        d[6] |= ZXC_FILE_FLAG_RESERVED; /* flag bit 4 */
        zxc_file_header_sign(d);
    } else if (!strcmp(name, "header_reserved_byte_set")) {
        d[11] = 1; /* reserved with or without a dictionary */
        zxc_file_header_sign(d);
    } else if (!strcmp(name, "dict_required")) {
        d[6] |= 0x40U; /* HAS_DICTIONARY with a non-zero id, but none supplied */
        d[7] = 0xEF;
        d[8] = 0xBE;
        d[9] = 0xAD;
        d[10] = 0xDE;
        zxc_file_header_sign(d);
    } else if (!strcmp(name, "sek_flag_no_table")) {
        /* File Header: the flag announces a seek table between EOF and the footer.
         * Set on an archive that carries none, the tail no longer parses. */
        d[6] |= ZXC_FILE_FLAG_HAS_SEEK_TABLE;
        zxc_file_header_sign(d);
    } else if (!strcmp(name, "sek_table_no_flag")) {
        /* The mirror case: a real table, but the flag says the footer follows
         * EOF. Reading the table as a footer must fail, never half-succeed. */
        d[6] &= (uint8_t)~ZXC_FILE_FLAG_HAS_SEEK_TABLE;
        zxc_file_header_sign(d);
    } else if (!strcmp(name, "dict_id_mismatch")) {
        /* Same shape, with an id matching no committed .zxd: offered a real
         * dictionary, the decoder must reject the binding rather than decode
         * with the wrong one. A different id keeps it distinct byte for byte. */
        d[6] |= 0x40U;
        d[7] = 0x78;
        d[8] = 0x56;
        d[9] = 0x34;
        d[10] = 0x12;
        zxc_file_header_sign(d);

        /* --- Block-header defects (checksum re-signed) ---------------------- */
    } else if (!strcmp(name, "bad_block_type")) {
        d[BLK0] = 3; /* no such block type */
        resign_block_header(d + BLK0);
    } else if (!strcmp(name, "bad_eof_compsize")) {
        const size_t eof = find_eof_block(d, len, 0);
        if (!eof) {
            fprintf(stderr, "  no EOF block found\n");
            ok = 0;
        } else {
            zxc_store_le32(d + eof + 3, 16); /* EOF must carry comp_size == 0 */
            resign_block_header(d + eof);
        }

        /* --- Payload defects (nothing covers the sub-header without checksums) */
    } else if (!strcmp(name, "bad_enc_lit")) {
        d[PAY0 + 8] = 9; /* enc_lit outside {0,1,2,3} */
    } else if (!strcmp(name, "spl_forged_enc_off")) {
        d[PAY0 + 11] = 7; /* enc_off outside {0,1} */
    } else if (!strcmp(name, "spl_insufficient_slack")) {
        /* Leave fewer than ZXC_BLOCK_LIT_SLACK bytes behind the literal section
         * by claiming more literals than the payload can carry behind them. */
        const uint32_t comp = zxc_le32(d + BLK0 + 3);
        const uint32_t want = comp - ZXC_SPL_HEADER_BINARY_SIZE - (ZXC_BLOCK_LIT_SLACK - 1);
        zxc_store_le32(d + PAY0 + 4, want);
    } else if (!strcmp(name, "pak_forged_offset")) {
        /* Force the 16-bit offset far behind the output start. seq0 is derived
         * from the wire, so guard the shape: a patch landing in the extras
         * padding would ship a vector that decodes cleanly. */
        const size_t seq0 = PAY0 + ZXC_PAK_HEADER_BINARY_SIZE + zxc_le32(d + PAY0 + 4);
        if (d[BLK0] != ZXC_BLOCK_PAK || zxc_le32(d + PAY0) == 0 || seq0 + 4 > len) {
            fprintf(stderr, "  cannot forge a PAK offset (type %u, n_seq %u, seq0 %zu of %zu)\n",
                    d[BLK0], zxc_le32(d + PAY0), seq0, len);
            ok = 0;
        } else {
            uint32_t w = zxc_le32(d + seq0);
            w = (w & 0xFFFF0000U) | 0xFFFFU; /* max encodable distance */
            zxc_store_le32(d + seq0, w);
        }

        /* --- Seek table ----------------------------------------------------- */
    } else if (!strcmp(name, "sek_forged_entry")) {
        /* Advisory: a sequential decode never reads the table, so this only
         * surfaces in the seekable reader, when the block is accessed. */
        const size_t eof = find_eof_block(d, len, 0);
        const size_t sek = eof ? eof + ZXC_BLOCK_HEADER_SIZE : 0;
        if (!sek || sek + ZXC_BLOCK_HEADER_SIZE + ZXC_SEEK_ANCHOR_SIZE > len ||
            d[sek] != ZXC_BLOCK_SEK) {
            fprintf(stderr, "  no SEK block found - the seekable base changed shape\n");
            ok = 0;
        } else {
            d[sek + ZXC_BLOCK_HEADER_SIZE] ^= 0xFFU; /* group 0's anchor only */
        }
    } else if (!strcmp(name, "sek_reserved_set") || !strcmp(name, "sek_flags_set")) {
        /* SEK Block: Block Flags and Reserved must be zero, even re-signed. */
        const size_t eof = find_eof_block(d, len, 0);
        const size_t sek = eof ? eof + ZXC_BLOCK_HEADER_SIZE : 0;
        if (!sek || sek + ZXC_BLOCK_HEADER_SIZE > len || d[sek] != ZXC_BLOCK_SEK) {
            fprintf(stderr, "  no SEK block found - the seekable base changed shape\n");
            ok = 0;
        } else {
            d[sek + (strcmp(name, "sek_flags_set") ? 2 : 1)] = 1;
            resign_block_header(d + sek);
        }
    } else if (!strcmp(name, "eof_reserved_set") || !strcmp(name, "eof_flags_set")) {
        /* EOF Block: the header has one form, every field but its type zero. */
        const size_t eof = find_eof_block(d, len, 0);
        if (!eof) {
            fprintf(stderr, "  no EOF block found\n");
            ok = 0;
        } else {
            d[eof + (strcmp(name, "eof_flags_set") ? 2 : 1)] = 1;
            resign_block_header(d + eof);
        }

        /* --- Checksum defects (checksummed base) ---------------------------- */
    } else if (!strcmp(name, "bad_block_checksum")) {
        const size_t comp = zxc_le32(d + BLK0 + 3);
        const size_t at = BLK0 + ZXC_BLOCK_HEADER_SIZE + comp;
        if (at >= len) {
            fprintf(stderr, "  block 0 claims %zu bytes, past the archive\n", comp);
            ok = 0;
        } else {
            d[at] ^= 0xFFU; /* trailing block checksum */
        }
    } else if (!strcmp(name, "corrupt_payload")) {
        /* A raw literal, past tok_comp when present (SPL Block): only the checksum catches it. */
        const size_t lit = PAY0 + ZXC_SPL_HEADER_BINARY_SIZE +
                           (d[PAY0 + 9] == ZXC_SECTION_ENCODING_HUFFMAN ? 4U : 0U);
        if (d[BLK0] != ZXC_BLOCK_SPL || d[PAY0 + 8] != ZXC_SECTION_ENCODING_RAW ||
            zxc_le32(d + PAY0 + 4) <= 4 || lit + 4 >= len) {
            fprintf(stderr, "  block 0 is not SPL with raw literals\n");
            ok = 0;
        } else {
            d[lit + 4] ^= 0xFFU; /* a raw literal byte */
        }

        /* --- Truncations ---------------------------------------------------- */
    } else if (!strcmp(name, "truncated_header_only")) {
        len = ZXC_FILE_HEADER_SIZE;
    } else if (!strcmp(name, "truncated_mid_block")) {
        len = PAY0 + 20;

        /* --- Remaining rows of the error table (FORMAT.md, Error Classes) -- */
    } else if (!strcmp(name, "bad_block_header_checksum")) {
        d[BLK0 + 7] ^= 0xFFU; /* left wrong: the header checksum is the defect */
    } else if (!strcmp(name, "bad_footer_size") || !strcmp(name, "bad_footer_digest")) {
        /* File Footer: [digest][source size][compressed size][L], the lengths in L. */
        uint64_t dsize = 0, frame = 0;
        size_t sizes = 0;
        if (zxc_parse_file_footer(d + len, len, &dsize, &frame, &sizes) != ZXC_OK) {
            ok = 0;
        } else if (!strcmp(name, "bad_footer_size")) {
            d[len - sizes] ^= 0xFFU; /* low byte of the declared source size */
        } else {
            d[len - sizes - ZXC_FILE_DIGEST_SIZE] ^= 0xFFU; /* checksummed base */
        }
    } else if (!strcmp(name, "trailing_not_magic") || !strcmp(name, "trailing_short")) {
        /* After the footer, the next 4 bytes must be the magic word or nothing
         * (FORMAT.md, Concatenated Frames). A magic word off by one bit, then
         * its first 3 bytes: a decoder that compares fewer bytes, or reads a
         * short tail as the end, accepts one of them. */
        zxc_store_le32(d + len, ZXC_MAGIC_WORD);
        if (!strcmp(name, "trailing_not_magic")) {
            d[len + 3] ^= 0x01U;
            len += 4;
        } else {
            len += 3;
        }
    } else if (!strcmp(name, "block_spans_eof")) {
        /* Block 0, the only data block, re-signed with a size that swallows
         * the EOF block and the footer: the walk reaches the end of the input
         * without an EOF block, so the decode is short and must fail. */
        const size_t eof = find_eof_block(d, len, 0);
        if (!eof || eof != PAY0 + zxc_le32(d + BLK0 + 3)) {
            fprintf(stderr, "  block 0 is not the only data block - cannot span the EOF\n");
            ok = 0;
        } else {
            zxc_store_le32(d + BLK0 + 3, (uint32_t)(len - PAY0));
            resign_block_header(d + BLK0);
        }
    } else if (!strcmp(name, "spl_forged_offset")) {
        /* PAK has its own vector. The first sequence has only its literal run
         * behind it, so any large offset reaches before the output start. */
        spl_layout_t L;
        if (!spl_layout(d, len, &L)) {
            fprintf(stderr, "  block 0 is not a RAW-section SPL - cannot forge an offset\n");
            ok = 0;
        } else {
            d[L.off] = 0xFFU;
        }
    } else if (!strcmp(name, "spl_output_overflow")) {
        /* Saturated LL reads a varint from extras; this legal 3-byte one
         * (the Prefix Varint Encoding example, 100003) asks for more than the chunk holds. */
        spl_layout_t L;
        if (!spl_layout(d, len, &L)) {
            fprintf(stderr, "  block 0 is not a RAW-section SPL - cannot forge extras\n");
            ok = 0;
        } else {
            d[L.extras] = 0xC3;
            d[L.extras + 1] = 0x35;
            d[L.extras + 2] = 0x0C;
        }
    } else if (!strcmp(name, "varint_too_long")) {
        /* A first byte >= 0xE0 announces four bytes, out of spec (Prefix Varint Encoding).
         * Patch the ML varint: LL and the offset stay valid, so the read gets
         * this far instead of failing earlier. */
        spl_layout_t L;
        if (!spl_layout(d, len, &L)) {
            fprintf(stderr, "  block 0 is not a RAW-section SPL - cannot forge extras\n");
            ok = 0;
        } else {
            const size_t ml = L.extras + varint_len(d[L.extras]);
            d[ml] = 0xE0;
            d[ml + 1] = 0;
            d[ml + 2] = 0;
            d[ml + 3] = 0;
        }
    } else {
        fprintf(stderr, "  unknown invalid vector '%s'\n", name);
        ok = 0;
    }

    if (!ok) {
        free(d);
        return 0;
    }
    *out = d;
    *out_n = len;
    return 1;
}

static void invalid_bases_free(invalid_bases_t* b) {
    free(b->plain);
    free(b->chk);
    free(b->pak);
    free(b->seek);
    free(b->wide);
    memset(b, 0, sizeof *b);
}

#endif /* ZXC_INVALID_CASES_H */
