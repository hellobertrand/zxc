// SPDX-License-Identifier: BSD-3-Clause
/*
 * ZXC - High-performance lossless compression
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */

#include "test_common.h"

int test_block_api(void) {
    printf("=== TEST: Unit - Block API (zxc_compress_block/zxc_decompress_block) ===\n");

    const size_t src_size = 128 * 1024;  // 128 KB
    int result = 0;

    /* All resources initialized to NULL for centralized cleanup. */
    uint8_t* src = NULL;
    uint8_t* compressed = NULL;
    uint8_t* decompressed = NULL;
    zxc_cctx* cctx = NULL;
    zxc_dctx* dctx = NULL;

    src = malloc(src_size);
    if (!src) goto cleanup;
    gen_lz_data(src, src_size);

    // 1. zxc_compress_block_bound
    const uint64_t block_bound = zxc_compress_block_bound(src_size);
    const uint64_t file_bound = zxc_compress_bound(src_size);
    if (block_bound == 0 || block_bound >= file_bound) {
        printf("Failed: block_bound=%llu should be >0 and < file_bound=%llu\n",
               (unsigned long long)block_bound, (unsigned long long)file_bound);
        goto cleanup;
    }
    printf("  [PASS] block_bound=%llu < file_bound=%llu\n", (unsigned long long)block_bound,
           (unsigned long long)file_bound);

    // 2. Allocate buffers and contexts
    compressed = malloc((size_t)block_bound);
    decompressed = malloc(src_size);
    cctx = zxc_create_cctx();
    dctx = zxc_create_dctx();
    if (!compressed || !decompressed || !cctx || !dctx) {
        printf("Failed: Allocation failed\n");
        goto cleanup;
    }

    // 3. Compress block (no checksum)
    if (zxc_cctx_set_param(cctx, ZXC_C_LEVEL, 3) != ZXC_OK ||
        zxc_cctx_set_param(cctx, ZXC_C_CHECKSUM, 0) != ZXC_OK) {
        printf("Failed: cctx configuration\n");
        goto cleanup;
    }
    int64_t csize = zxc_compress_block(cctx, src, src_size, compressed, (size_t)block_bound);
    if (csize <= 0) {
        printf("Failed: zxc_compress_block returned %lld\n", (long long)csize);
        goto cleanup;
    }
    printf("  [PASS] Compress block: %zu -> %lld bytes\n", src_size, (long long)csize);

    // 4. Decompress block (no checksum)
    if (zxc_dctx_set_param(dctx, ZXC_D_CHECKSUM, 0) != ZXC_OK) {
        printf("Failed: dctx configuration\n");
        goto cleanup;
    }
    int64_t dsize = zxc_decompress_block(dctx, compressed, (size_t)csize, decompressed, src_size);
    if (dsize != (int64_t)src_size) {
        printf("Failed: zxc_decompress_block returned %lld, expected %zu\n", (long long)dsize,
               src_size);
        goto cleanup;
    }
    if (memcmp(src, decompressed, src_size) != 0) {
        printf("Failed: Content mismatch after block decompression\n");
        goto cleanup;
    }
    printf("  [PASS] Decompress block: roundtrip OK (no checksum)\n");

    // 5. With checksum enabled
    if (zxc_cctx_set_param(cctx, ZXC_C_CHECKSUM, 1) != ZXC_OK ||
        zxc_dctx_set_param(dctx, ZXC_D_CHECKSUM, 1) != ZXC_OK) {
        printf("Failed: enabling the checksum\n");
        goto cleanup;
    }
    csize = zxc_compress_block(cctx, src, src_size, compressed, (size_t)block_bound);
    if (csize <= 0) {
        printf("Failed: zxc_compress_block with checksum returned %lld\n", (long long)csize);
        goto cleanup;
    }
    dsize = zxc_decompress_block(dctx, compressed, (size_t)csize, decompressed, src_size);
    if (dsize != (int64_t)src_size || memcmp(src, decompressed, src_size) != 0) {
        printf("Failed: Roundtrip with checksum failed\n");
        goto cleanup;
    }
    printf("  [PASS] Decompress block: roundtrip OK (with checksum)\n");

    // 6. Error cases
    if (zxc_compress_block(NULL, src, src_size, compressed, (size_t)block_bound) >= 0) {
        printf("Failed: Should fail with NULL cctx\n");
        goto cleanup;
    }
    if (zxc_compress_block(cctx, NULL, src_size, compressed, (size_t)block_bound) >= 0) {
        printf("Failed: Should fail with NULL src\n");
        goto cleanup;
    }
    if (zxc_decompress_block(NULL, compressed, (size_t)csize, decompressed, src_size) >= 0) {
        printf("Failed: Should fail with NULL dctx\n");
        goto cleanup;
    }
    printf("  [PASS] Error cases handled correctly\n");

    // 7. Context reuse across multiple blocks
    if (zxc_cctx_set_param(cctx, ZXC_C_CHECKSUM, 0) != ZXC_OK ||
        zxc_dctx_set_param(dctx, ZXC_D_CHECKSUM, 0) != ZXC_OK) {
        printf("Failed: disabling the checksum\n");
        goto cleanup;
    }
    for (int i = 0; i < 3; i++) {
        gen_lz_data(src, src_size);
        src[0] = (uint8_t)i;

        csize = zxc_compress_block(cctx, src, src_size, compressed, (size_t)block_bound);
        if (csize <= 0) {
            printf("Failed: Reuse iteration %d compress failed\n", i);
            goto cleanup;
        }
        dsize = zxc_decompress_block(dctx, compressed, (size_t)csize, decompressed, src_size);
        if (dsize != (int64_t)src_size || memcmp(src, decompressed, src_size) != 0) {
            printf("Failed: Reuse iteration %d roundtrip failed\n", i);
            goto cleanup;
        }
    }
    printf("  [PASS] Context reuse: 3 independent blocks OK\n");

    // 8. Auto-resize: src_size > block_size must succeed (ZXC auto-sizes)
    {
        if (zxc_cctx_set_param(cctx, ZXC_C_BLOCK_SIZE, 4096) != ZXC_OK) {
            printf("Failed: setting a 4 KiB block size\n");
            goto cleanup;
        }
        int64_t guard_rc = zxc_compress_block(cctx, src, src_size, compressed, (size_t)block_bound);
        if (guard_rc <= 0) {
            printf("Failed: src_size > block_size should auto-resize, got %lld\n",
                   (long long)guard_rc);
            goto cleanup;
        }
        printf("  [PASS] Auto-resize: src_size > block_size succeeded\n");
    }

    printf("PASS\n\n");
    result = 1;

cleanup:
    zxc_free_cctx(cctx); /* safe with NULL */
    zxc_free_dctx(dctx); /* safe with NULL */
    free(compressed);
    free(decompressed);
    free(src);
    return result;
}

/* Roundtrip helper: compress src into a newly-malloc'd buffer; return compressed size (or <0).
 * src_size doubles as the block size, so it must be a power of two in range. */
static int64_t sbs_compress(const uint8_t* src, size_t src_size, int level, int checksum,
                            uint8_t** out_buf, size_t* out_cap) {
    const uint64_t cbound = zxc_compress_block_bound(src_size);
    uint8_t* buf = (uint8_t*)malloc((size_t)cbound);
    if (!buf) return -1;
    zxc_cctx* cctx = zxc_create_cctx();
    if (!cctx) {
        free(buf);
        return -1;
    }
    int64_t csz = zxc_cctx_set_param(cctx, ZXC_C_LEVEL, level);
    if (csz == ZXC_OK) csz = zxc_cctx_set_param(cctx, ZXC_C_CHECKSUM, checksum);
    if (csz == ZXC_OK) csz = zxc_cctx_set_param(cctx, ZXC_C_BLOCK_SIZE, (int64_t)src_size);
    if (csz == ZXC_OK) csz = zxc_compress_block(cctx, src, src_size, buf, (size_t)cbound);
    zxc_free_cctx(cctx);
    if (csz <= 0) {
        free(buf);
        return csz;
    }
    *out_buf = buf;
    *out_cap = (size_t)cbound;
    return csz;
}

int test_decompress_block_safe(void) {
    printf("=== TEST: Unit - zxc_decompress_block_safe ===\n");

    const size_t sizes[] = {4 * 1024, 64 * 1024, 256 * 1024, 2 * 1024 * 1024};
    const int levels[] = {1, 3, 5, 6};

    /* 1. Roundtrip with dst_capacity == uncompressed_size at multiple sizes & levels. */
    for (size_t si = 0; si < sizeof(sizes) / sizeof(sizes[0]); si++) {
        for (size_t li = 0; li < sizeof(levels) / sizeof(levels[0]); li++) {
            for (int checksum = 0; checksum <= 1; checksum++) {
                const size_t n = sizes[si];
                const int lvl = levels[li];
                uint8_t* src = (uint8_t*)malloc(n);
                if (!src) {
                    printf("Failed: malloc src\n");
                    return 0;
                }
                gen_lz_data(src, n);

                uint8_t* comp = NULL;
                size_t comp_cap = 0;
                int64_t csz = sbs_compress(src, n, lvl, checksum, &comp, &comp_cap);
                if (csz <= 0) {
                    printf("Failed: compress (n=%zu lvl=%d chk=%d) -> %lld\n", n, lvl, checksum,
                           (long long)csz);
                    free(src);
                    free(comp);
                    return 0;
                }

                uint8_t* dst = (uint8_t*)malloc(n); /* tight: no tail pad */
                if (!dst) {
                    free(src);
                    free(comp);
                    return 0;
                }

                zxc_dctx* dctx = zxc_create_dctx();
                int64_t dsz = dctx ? zxc_dctx_set_param(dctx, ZXC_D_CHECKSUM, checksum) : -1;
                if (dsz == ZXC_OK) dsz = zxc_decompress_block_safe(dctx, comp, (size_t)csz, dst, n);
                int ok = dsz >= 0 && (size_t)dsz == n && memcmp(src, dst, n) == 0;
                zxc_free_dctx(dctx);
                free(dst);
                free(comp);
                free(src);
                if (!ok) {
                    printf("Failed: safe roundtrip n=%zu lvl=%d chk=%d -> dsz=%lld\n", n, lvl,
                           checksum, (long long)dsz);
                    return 0;
                }
            }
        }
    }
    printf("  [PASS] safe roundtrip across sizes/levels/checksum\n");

    /* 2. Bit-identical vs zxc_decompress_block on the same compressed payload. */
    {
        const size_t n = 128 * 1024;
        uint8_t* src = (uint8_t*)malloc(n);
        gen_lz_data(src, n);
        uint8_t* comp = NULL;
        size_t comp_cap = 0;
        int64_t csz = sbs_compress(src, n, 3, 0, &comp, &comp_cap);
        const uint64_t dbound = zxc_decompress_block_bound(n);
        uint8_t* dst_fast = (uint8_t*)test_malloc((size_t)dbound);
        uint8_t* dst_safe = (uint8_t*)test_malloc(n);

        zxc_dctx* dctx1 = zxc_create_dctx();
        zxc_dctx* dctx2 = zxc_create_dctx();
        int64_t r1 = zxc_decompress_block(dctx1, comp, (size_t)csz, dst_fast, (size_t)dbound);
        int64_t r2 = zxc_decompress_block_safe(dctx2, comp, (size_t)csz, dst_safe, n);
        int ok = (r1 == (int64_t)n) && (r2 == (int64_t)n) && memcmp(dst_fast, dst_safe, n) == 0;
        zxc_free_dctx(dctx1);
        zxc_free_dctx(dctx2);
        free(dst_safe);
        free(dst_fast);
        free(comp);
        free(src);
        if (!ok) {
            printf("Failed: safe/fast not bit-identical: r1=%lld r2=%lld\n", (long long)r1,
                   (long long)r2);
            return 0;
        }
        printf("  [PASS] bit-identical output vs fast path\n");
    }

    /* 3. dst_capacity < uncompressed_size -> negative error. */
    {
        const size_t n = 64 * 1024;
        uint8_t* src = (uint8_t*)malloc(n);
        gen_lz_data(src, n);
        uint8_t* comp = NULL;
        size_t comp_cap = 0;
        int64_t csz = sbs_compress(src, n, 3, 0, &comp, &comp_cap);
        uint8_t* dst = (uint8_t*)malloc(n);

        zxc_dctx* dctx = zxc_create_dctx();
        int64_t r = zxc_decompress_block_safe(dctx, comp, (size_t)csz, dst, n - 128);
        int ok = (r < 0);
        zxc_free_dctx(dctx);
        free(dst);
        free(comp);
        free(src);
        if (!ok) {
            printf("Failed: expected negative error for undersized dst, got %lld\n", (long long)r);
            return 0;
        }
        printf("  [PASS] negative error on dst_capacity < uncompressed_size\n");
    }

    /* 4. Literal-heavy input: would trip OVERFLOW in the fast path when
     *    dst_capacity == uncompressed_size; must succeed with the safe API. */
    {
        const size_t n = 32 * 1024;
        uint8_t* src = (uint8_t*)test_malloc(n);
        gen_random_data(src, n); /* random data -> heavy literal runs, varint-prone */
        uint8_t* comp = NULL;
        size_t comp_cap = 0;
        int64_t csz = sbs_compress(src, n, 3, 0, &comp, &comp_cap);
        if (csz <= 0) {
            printf("Failed: compress literal-heavy\n");
            free(comp);
            free(src);
            return 0;
        }
        uint8_t* dst = (uint8_t*)test_malloc(n);

        zxc_dctx* dctx = zxc_create_dctx();
        int64_t r = zxc_decompress_block_safe(dctx, comp, (size_t)csz, dst, n);
        int ok = (r == (int64_t)n) && memcmp(src, dst, n) == 0;
        zxc_free_dctx(dctx);
        free(dst);
        free(comp);
        free(src);
        if (!ok) {
            printf("Failed: literal-heavy safe decode: r=%lld\n", (long long)r);
            return 0;
        }
        printf("  [PASS] literal-heavy tail decodes into tight dst\n");
    }

    /* 5a. Corrupted LZ block, strict decoder: an error, or exact bytes if padding was hit. */
    {
        const size_t n = 16 * 1024;
        uint8_t* src = (uint8_t*)test_malloc(n);
        gen_lz_data(src, n);
        uint8_t* comp = NULL;
        size_t comp_cap = 0;
        int64_t csz = sbs_compress(src, n, 3, 1, &comp, &comp_cap); /* with checksum */
        const int lz = csz > ZXC_BLOCK_HEADER_SIZE && comp[0] != ZXC_BLOCK_RAW;
        if (lz) comp[ZXC_BLOCK_HEADER_SIZE + (csz - ZXC_BLOCK_HEADER_SIZE) / 2] ^= 0xA5;
        uint8_t* dst = (uint8_t*)test_malloc(n);

        zxc_dctx* dctx = zxc_create_dctx();
        const int set = dctx && zxc_dctx_set_param(dctx, ZXC_D_CHECKSUM, 1) == ZXC_OK;
        int64_t r = lz && set ? zxc_decompress_block_safe(dctx, comp, (size_t)csz, dst, n) : 0;
        int ok = lz && set && (r < 0 || (r == (int64_t)n && memcmp(src, dst, n) == 0));
        zxc_free_dctx(dctx);
        free(dst);
        free(comp);
        free(src);
        if (!ok) {
            printf("Failed: corrupted LZ block (lz=%d) should fail, got %lld\n", lz, (long long)r);
            return 0;
        }
        printf("  [PASS] corrupted LZ block -> %s (no crash)\n",
               r < 0 ? zxc_error_name((int)r) : "exact bytes");
    }

    /* 5b. Corrupted RAW block: only the checksum catches it. */
    {
        const size_t n = 16 * 1024;
        uint8_t* src = (uint8_t*)malloc(n);
        gen_random_data(src, n);
        uint8_t* comp = NULL;
        size_t comp_cap = 0;
        int64_t csz = sbs_compress(src, n, 3, 1, &comp, &comp_cap); /* with checksum */
        const int raw = csz > 0 && comp[0] == ZXC_BLOCK_RAW;
        if (raw) comp[ZXC_BLOCK_HEADER_SIZE + n / 2] ^= 0xA5;
        uint8_t* dst = (uint8_t*)malloc(n);

        zxc_dctx* dctx = zxc_create_dctx();
        int64_t r = dctx ? zxc_dctx_set_param(dctx, ZXC_D_CHECKSUM, 1) : -1;
        if (r == ZXC_OK) r = zxc_decompress_block_safe(dctx, comp, (size_t)csz, dst, n);
        int ok = raw && r == ZXC_ERROR_BAD_CHECKSUM;
        zxc_free_dctx(dctx);
        free(dst);
        free(comp);
        free(src);
        if (!ok) {
            printf("Failed: corrupted RAW block (raw=%d) should fail its checksum, got %lld\n", raw,
                   (long long)r);
            return 0;
        }
        printf("  [PASS] corrupted payload -> BAD_CHECKSUM\n");
    }

    /* 6. Block API after a multi-block frame on the same contexts: its blocks carry index 0. */
    {
        enum { BS = 4096, FRAME = 4 * BS };
        static uint8_t fsrc[FRAME], farc[2 * FRAME], fout[FRAME], bcomp[2 * BS], bout[BS];
        gen_lz_data(fsrc, FRAME);
        zxc_cctx* cctx = zxc_create_cctx();
        zxc_dctx* dctx = zxc_create_dctx();
        const int set = cctx && dctx && zxc_cctx_set_param(cctx, ZXC_C_LEVEL, 3) == ZXC_OK &&
                        zxc_cctx_set_param(cctx, ZXC_C_BLOCK_SIZE, BS) == ZXC_OK &&
                        zxc_cctx_set_param(cctx, ZXC_C_CHECKSUM, 1) == ZXC_OK &&
                        zxc_dctx_set_param(dctx, ZXC_D_CHECKSUM, 1) == ZXC_OK;
        const int64_t fn = set ? zxc_compress_cctx(cctx, fsrc, FRAME, farc, sizeof(farc)) : -1;
        const int64_t bn = set ? zxc_compress_block(cctx, fsrc, BS, bcomp, sizeof(bcomp)) : -1;
        const int64_t fd = fn > 0 ? zxc_decompress_dctx(dctx, farc, (size_t)fn, fout, FRAME) : -1;
        const int64_t bd =
            bn > 0 ? zxc_decompress_block_safe(dctx, bcomp, (size_t)bn, bout, BS) : -1;
        zxc_free_cctx(cctx);
        zxc_free_dctx(dctx);
        if (fd != FRAME || bd != BS || memcmp(bout, fsrc, BS) != 0) {
            printf("Failed: block after frame: frame %lld, block %lld\n", (long long)fd,
                   (long long)bd);
            return 0;
        }
        printf("  [PASS] block API after a frame on the same contexts\n");
    }

    printf("PASS\n\n");
    return 1;
}

int test_decompress_block_bound(void) {
    printf("=== TEST: Unit - zxc_decompress_block_bound ===\n");

    /* 1. Sanity: helper must return more than the input (tail pad > 0). */
    {
        const size_t n = 4096;
        const uint64_t b = zxc_decompress_block_bound(n);
        if (b <= n) {
            printf("Failed: bound(%zu)=%llu must exceed input (tail pad missing)\n", n,
                   (unsigned long long)b);
            return 0;
        }
        /* Pad is a fixed margin, so the delta must be constant. */
        const uint64_t pad = b - n;
        const uint64_t b2 = zxc_decompress_block_bound(n * 4);
        if (b2 - n * 4 != pad) {
            printf("Failed: tail pad must be constant, got %llu vs %llu\n", (unsigned long long)pad,
                   (unsigned long long)(b2 - n * 4));
            return 0;
        }
        printf("  [PASS] bound(n) = n + %llu (constant tail pad)\n", (unsigned long long)pad);
    }

    /* 2. Overflow: huge input must return 0. */
    {
        if (zxc_decompress_block_bound(SIZE_MAX) != 0) {
            printf("Failed: bound(SIZE_MAX) must return 0 on overflow\n");
            return 0;
        }
        printf("  [PASS] bound(SIZE_MAX) -> 0 (overflow guard)\n");
    }

    /* 3. Edge: bound(0) must still return a valid non-zero pad. */
    {
        if (zxc_decompress_block_bound(0) == 0) {
            printf("Failed: bound(0) must be > 0 (tail pad always required)\n");
            return 0;
        }
        printf("  [PASS] bound(0) > 0\n");
    }

    /* 4. Functional: a roundtrip using bound-sized dst must succeed. */
    {
        const size_t src_size = 64 * 1024;
        uint8_t* src = malloc(src_size);
        if (!src) return 0;
        gen_lz_data(src, src_size);

        const uint64_t cbound = zxc_compress_block_bound(src_size);
        uint8_t* compressed = malloc((size_t)cbound);
        const uint64_t dbound = zxc_decompress_block_bound(src_size);
        uint8_t* decompressed = malloc((size_t)dbound);

        zxc_cctx* cctx = zxc_create_cctx();
        zxc_dctx* dctx = zxc_create_dctx();

        int ok = 0;
        if (compressed && decompressed && cctx && dctx &&
            zxc_cctx_set_param(cctx, ZXC_C_LEVEL, 3) == ZXC_OK) {
            int64_t csize = zxc_compress_block(cctx, src, src_size, compressed, (size_t)cbound);
            if (csize > 0) {
                int64_t dsize = zxc_decompress_block(dctx, compressed, (size_t)csize, decompressed,
                                                     (size_t)dbound);
                ok = (dsize == (int64_t)src_size) && memcmp(src, decompressed, src_size) == 0;
            }
        }

        zxc_free_cctx(cctx);
        zxc_free_dctx(dctx);
        free(decompressed);
        free(compressed);
        free(src);

        if (!ok) {
            printf("Failed: roundtrip with bound-sized dst failed\n");
            return 0;
        }
        printf("  [PASS] roundtrip into bound-sized dst OK\n");
    }

    printf("PASS\n\n");
    return 1;
}

/**
 * @brief Stress-test the block API with boundary sizes across all levels.
 *
 * Tests zxc_compress_block / zxc_decompress_block with input sizes carefully
 * chosen to land near internal buffer limits (search_limit, page boundaries).
 *
 * This test covers:
 *   - Sizes near the LZ match-finder safety margin (8-20 bytes)
 *   - Odd sizes that stress alignment assumptions
 *   - Data patterns that trigger each block type encoder (SPL, PAK, RAW)
 *   - All compression levels
 */
int test_block_api_boundary_sizes(void) {
    printf("=== TEST: Block API - Boundary Sizes ===\n");

    /* Edge-case sizes: near search_limit (iend-8), near page boundaries, odd,
     * and large block sizes (128KB - 2MB) */
    const size_t sizes[] = {
        8,
        9,
        10,
        11,
        12,
        13,
        14,
        15,
        16,
        17,
        19,
        20,
        23,
        24,
        25, /* Near search_limit margin */
        31,
        32,
        33,
        48,
        63,
        64,
        65, /* Cache line edges */
        100,
        127,
        128,
        129,
        255,
        256,
        257, /* Byte boundary edges */
        511,
        512,
        513,
        1023,
        1024,
        1025, /* 1 KB edges */
        4095,
        4096,
        4097, /* Page boundary */
        8191,
        8192,
        8193, /* 2-page boundary */
        16383,
        16384,
        16385, /* 4-page boundary */
        65535,
        65536,
        65537, /* 64 KB boundary */
        128 * 1024,
        128 * 1024 + 1, /* 128 KB block */
        256 * 1024,
        256 * 1024 - 1,  /* 256 KB block */
        512 * 1024,      /* 512 KB block */
        1024 * 1024,     /* 1 MB */
        2 * 1024 * 1024, /* 2 MB max block */
    };
    const int num_sizes = (int)(sizeof(sizes) / sizeof(sizes[0]));

    /* Data generators: each triggers a different encoder path */
    typedef void (*gen_fn)(uint8_t*, size_t);
    const struct {
        const char* name;
        gen_fn gen;
    } patterns[] = {
        {"LZ (SPL/PAK)", gen_lz_data},
        {"Random (RAW)", gen_random_data},
        {"Numeric (integers)", gen_num_data},
    };
    const int num_patterns = (int)(sizeof(patterns) / sizeof(patterns[0]));

    const size_t max_size = sizes[num_sizes - 1];
    uint8_t* src = malloc(max_size);
    const uint64_t bound = zxc_compress_block_bound(max_size);
    uint8_t* compressed = malloc((size_t)bound);
    uint8_t* decompressed = malloc(max_size);
    zxc_cctx* cctx = zxc_create_cctx();
    zxc_dctx* dctx = zxc_create_dctx();

    if (!src || !compressed || !decompressed || !cctx || !dctx) {
        printf("  [FAIL] allocation failed\n");
        free(src);
        free(compressed);
        free(decompressed);
        zxc_free_cctx(cctx);
        zxc_free_dctx(dctx);
        return 0;
    }

    int failures = 0;

    for (int p = 0; p < num_patterns; p++) {
        /* Generate data once at max size; smaller tests use prefix */
        patterns[p].gen(src, max_size);

        for (int lvl = 1; lvl <= 5; lvl++) {
            if (zxc_cctx_set_param(cctx, ZXC_C_LEVEL, lvl) != ZXC_OK) {
                printf("  [FAIL] %s: cannot set level %d\n", patterns[p].name, lvl);
                failures++;
                continue;
            }
            for (int s = 0; s < num_sizes; s++) {
                const size_t sz = sizes[s];
                /* gen_num_data fills whole 4-byte integers; skip tiny/unaligned
                 * sizes so the buffer is fully initialized before round-trip. */
                if (p == 2 && (sz < 16 || sz % 4 != 0)) continue;

                const int64_t csize = zxc_compress_block(cctx, src, sz, compressed, (size_t)bound);

                if (csize <= 0) {
                    /* RAW fallback or incompressible is OK, but actual errors are not */
                    if (csize < 0 && csize != ZXC_ERROR_DST_TOO_SMALL) {
                        printf("  [FAIL] %s lvl=%d sz=%zu: compress error %lld\n", patterns[p].name,
                               lvl, sz, (long long)csize);
                        failures++;
                    }
                    continue;
                }

                const int64_t dsize =
                    zxc_decompress_block(dctx, compressed, (size_t)csize, decompressed, sz);

                if (dsize != (int64_t)sz) {
                    printf("  [FAIL] %s lvl=%d sz=%zu: decompress returned %lld (expected %zu)\n",
                           patterns[p].name, lvl, sz, (long long)dsize, sz);
                    failures++;
                    continue;
                }

                if (memcmp(src, decompressed, sz) != 0) {
                    printf("  [FAIL] %s lvl=%d sz=%zu: content mismatch\n", patterns[p].name, lvl,
                           sz);
                    failures++;
                }
            }
        }
    }

    free(src);
    free(compressed);
    free(decompressed);
    zxc_free_cctx(cctx);
    zxc_free_dctx(dctx);

    if (failures > 0) {
        printf("  [FAIL] %d sub-tests failed\n", failures);
        return 0;
    }

    printf("  [PASS] All boundary sizes passed (%d patterns x 5 levels x %d sizes)\n", num_patterns,
           num_sizes);
    return 1;
}

/*
 * Regression test: the Block API enforces the format-level block size cap
 * (ZXC_BLOCK_SIZE_MAX = 2 MiB).
 *
 * Inputs larger than ZXC_BLOCK_SIZE_MAX must be rejected upfront with
 * ZXC_ERROR_BAD_BLOCK_SIZE; callers with bigger payloads must use the frame
 * or streaming APIs which chunk transparently. The same cap bounds the
 * varint value space, neutralizing wrap-around attacks downstream.
 */
int test_block_api_large_block_varint(void) {
    printf("=== TEST: Block API - Reject blocks > ZXC_BLOCK_SIZE_MAX ===\n");

    const struct {
        size_t size;
        const char* name;
    } cases[] = {
        {3 * 1024 * 1024, "3 MiB"},
        {4 * 1024 * 1024, "4 MiB"},
        {8 * 1024 * 1024, "8 MiB"},
    };
    const int num_cases = (int)(sizeof(cases) / sizeof(cases[0]));

    int failures = 0;

    for (int i = 0; i < num_cases; i++) {
        const size_t sz = cases[i].size;
        uint8_t* src = malloc(sz);
        const uint64_t bound = zxc_compress_block_bound(ZXC_BLOCK_SIZE_MAX);
        uint8_t* compressed = bound ? malloc((size_t)bound) : NULL;
        uint8_t* decompressed = malloc(sz);
        zxc_cctx* cctx = zxc_create_cctx();
        zxc_dctx* dctx = zxc_create_dctx();

        if (!src || !compressed || !decompressed || !cctx || !dctx) {
            printf("  [FAIL] %s: allocation failed\n", cases[i].name);
            failures++;
            goto per_case_cleanup;
        }
        if (zxc_cctx_set_param(cctx, ZXC_C_LEVEL, 1) != ZXC_OK ||
            zxc_cctx_set_param(cctx, ZXC_C_CHECKSUM, 1) != ZXC_OK ||
            zxc_dctx_set_param(dctx, ZXC_D_CHECKSUM, 1) != ZXC_OK) {
            printf("  [FAIL] %s: context configuration failed\n", cases[i].name);
            failures++;
            goto per_case_cleanup;
        }

        gen_lz_data(src, sz);
        const int64_t csize = zxc_compress_block(cctx, src, sz, compressed, (size_t)bound);
        if (csize != ZXC_ERROR_BAD_BLOCK_SIZE) {
            printf("  [FAIL] %s compress: expected ZXC_ERROR_BAD_BLOCK_SIZE (%d), got %lld\n",
                   cases[i].name, ZXC_ERROR_BAD_BLOCK_SIZE, (long long)csize);
            failures++;
            goto per_case_cleanup;
        }

        const int64_t dsize = zxc_decompress_block(dctx, src, sz, decompressed, sz);
        if (dsize != ZXC_ERROR_BAD_BLOCK_SIZE) {
            printf("  [FAIL] %s decompress: expected ZXC_ERROR_BAD_BLOCK_SIZE (%d), got %lld\n",
                   cases[i].name, ZXC_ERROR_BAD_BLOCK_SIZE, (long long)dsize);
            failures++;
            goto per_case_cleanup;
        }

        const int64_t dssize = zxc_decompress_block_safe(dctx, src, sz, decompressed, sz);
        if (dssize != ZXC_ERROR_BAD_BLOCK_SIZE) {
            printf(
                "  [FAIL] %s decompress_safe: expected ZXC_ERROR_BAD_BLOCK_SIZE (%d), got %lld\n",
                cases[i].name, ZXC_ERROR_BAD_BLOCK_SIZE, (long long)dssize);
            failures++;
            goto per_case_cleanup;
        }

        printf("  [PASS] %s correctly rejected by compress, decompress, and decompress_safe\n",
               cases[i].name);

    per_case_cleanup:
        free(src);
        free(compressed);
        free(decompressed);
        zxc_free_cctx(cctx);
        zxc_free_dctx(dctx);
    }

    if (failures > 0) {
        printf("FAILED: %d sub-tests failed\n", failures);
        return 0;
    }
    printf("PASS\n\n");
    return 1;
}

/**
 * @brief Every destination capacity must be rejected cleanly, never overrun.
 *
 * Regression guard: `dst_cap - ZXC_BLOCK_HEADER_SIZE` used to wrap for a
 * destination smaller than one block header, so a 12-byte sub-header was
 * written out of bounds. The exactly-sized heap buffer makes a sanitizer build
 * fail hard on any overrun.
 */
int test_block_api_tiny_capacity(void) {
    printf("=== TEST: Block API - Tiny Destination Capacities ===\n");

    enum { SRC_SIZE = 4096, MAX_CAP = 40 };
    uint8_t* src = (uint8_t*)malloc(SRC_SIZE);
    if (!src) {
        printf("FAILED: allocation\n");
        return 0;
    }
    for (size_t i = 0; i < SRC_SIZE; i++) src[i] = (uint8_t)('a' + (i * 7 + (i >> 5)) % 26);

    int failures = 0;
    for (int level = 1; level <= 7; level++) {
        zxc_cctx* cctx = zxc_create_cctx();
        if (!cctx || zxc_cctx_set_param(cctx, ZXC_C_LEVEL, level) != ZXC_OK) {
            printf("FAILED: cctx (level %d)\n", level);
            zxc_free_cctx(cctx);
            free(src);
            return 0;
        }

        for (size_t cap = 1; cap <= MAX_CAP; cap++) {
            /* Exact-size buffer: a sanitizer flags any byte written past it. */
            uint8_t* dst = (uint8_t*)malloc(cap);
            if (!dst) continue;

            // SRC_SIZE far exceeds MAX_CAP: every capacity here must be refused.
            const int64_t b = zxc_compress_block(cctx, src, SRC_SIZE, dst, cap);
            if (b != ZXC_ERROR_DST_TOO_SMALL) {
                printf("  [FAIL] compress_block level %d cap %zu: expected %d, got %lld\n", level,
                       cap, ZXC_ERROR_DST_TOO_SMALL, (long long)b);
                failures++;
            }

            const int64_t f = zxc_compress(src, SRC_SIZE, dst, cap, level);
            if (f >= 0) {
                printf("  [FAIL] compress level %d cap %zu: expected a rejection, got %lld\n",
                       level, cap, (long long)f);
                failures++;
            }
            free(dst);
        }
        zxc_free_cctx(cctx);
    }
    free(src);

    if (failures > 0) {
        printf("FAILED: %d sub-tests failed\n", failures);
        return 0;
    }
    printf("  [PASS] capacities 1..%d rejected, no overrun (levels 1-7, both APIs)\n", MAX_CAP);
    printf("PASS\n\n");
    return 1;
}

/* Direct decode and bounce must return the same bytes, literal-heavy blocks
 * sized just above a power of two included: there the carve and the decoder's
 * scratch are tightest. Small exact destinations cover the decoder's clamped
 * destination margins, and the last step drives the tight-tail fallback. */
int test_block_api_direct_decode(void) {
    printf("=== TEST: Block API - direct decode and its fallback ===\n");
    /* straddling the powers of two and their tail-pad window */
    static const size_t sizes[] = {
        100, 4096, 4097, 5000, 6208, 6209, 10304, 100000, ZXC_BLOCK_SIZE_MAX};
    static const int levels[] = {1, 3, 7}; /* 1 emits PAK, 3 and 7 emit SPL */
    const size_t max = ZXC_BLOCK_SIZE_MAX;
    const size_t cap = zxc_compress_block_bound(max);
    const size_t dbound_max = (size_t)zxc_decompress_block_bound(max);
    uint8_t* lz = (uint8_t*)malloc(max);  /* matches: few literals */
    uint8_t* lit = (uint8_t*)malloc(max); /* letters: nearly all literals */
    uint8_t* dict = (uint8_t*)malloc(4096);
    uint8_t* comp = (uint8_t*)malloc(cap);
    uint8_t* out = (uint8_t*)malloc(dbound_max);
    zxc_cctx* cctx = zxc_create_cctx();
    zxc_dctx* dctx = zxc_create_dctx();
    int ok = 0;
    do {
        if (!lz || !lit || !dict || !comp || !out || !cctx || !dctx) {
            printf("  [FAIL] setup\n");
            break;
        }
        zxc_test_srand(0xD1EC7U);
        gen_lz_data(lz, max);
        for (size_t i = 0; i < max; i++) lit[i] = (uint8_t)('a' + zxc_test_rand() % 26);
        for (size_t i = 0; i < 4096; i++) dict[i] = (uint8_t)('a' + zxc_test_rand() % 26);
        int failed = 0, cells = 0;
        for (size_t g = 0; g < 2; g++) {
            const uint8_t* src = g ? lit : lz;
            for (size_t s = 0; s < sizeof(sizes) / sizeof(sizes[0]); s++) {
                const size_t n = sizes[s];
                for (size_t l = 0; l < sizeof(levels) / sizeof(levels[0]); l++) {
                    /* the same block without and with a dictionary */
                    for (int with_dict = 0; with_dict < 1 + TEST_HAS_DICT; with_dict++) {
                        const uint8_t* const d = with_dict ? dict : NULL;
                        const size_t dsz = with_dict ? 4096 : 0;
                        if (zxc_cctx_set_param(cctx, ZXC_C_LEVEL, levels[l]) != ZXC_OK ||
                            zxc_cctx_set_dict(cctx, d, dsz, NULL) != ZXC_OK ||
                            zxc_dctx_set_dict(dctx, d, dsz, NULL) != ZXC_OK) {
                            printf("  [FAIL] configure L%d dict=%d\n", levels[l], with_dict);
                            failed++;
                            continue;
                        }
                        const int64_t c = zxc_compress_block(cctx, src, n, comp, cap);
                        if (c <= 0) {
                            printf("  [FAIL] compress g%zu n=%zu L%d dict=%d: %lld\n", g, n,
                                   levels[l], with_dict, (long long)c);
                            failed++;
                            continue;
                        }
                        const size_t caps[] = {(size_t)zxc_decompress_block_bound(n), n, n + 1};
                        for (size_t k = 0; k < sizeof(caps) / sizeof(caps[0]); k++) {
                            /* n <= max, so every cap fits dbound_max */
                            memset(out, 0xA5, n);
                            const int64_t r =
                                zxc_decompress_block(dctx, comp, (size_t)c, out, caps[k]);
                            cells++;
                            if (r != (int64_t)n || memcmp(out, src, n) != 0) {
                                printf("  [FAIL] g%zu n=%zu L%d dict=%d dst=%zu: %lld\n", g, n,
                                       levels[l], with_dict, caps[k], (long long)r);
                                failed++;
                            }
                        }
                        /* strict decoder at the exact size, same contract */
                        memset(out, 0xA5, n);
                        const int64_t rs = zxc_decompress_block_safe(dctx, comp, (size_t)c, out, n);
                        cells++;
                        if (rs != (int64_t)n || memcmp(out, src, n) != 0) {
                            printf("  [FAIL] strict g%zu n=%zu L%d dict=%d: %lld\n", g, n,
                                   levels[l], with_dict, (long long)rs);
                            failed++;
                        }
                    }
                }
            }
        }
        if (failed) break;
        const int expected_cells = 2 * (int)(sizeof(sizes) / sizeof(sizes[0])) *
                                   (int)(sizeof(levels) / sizeof(levels[0])) * (1 + TEST_HAS_DICT) *
                                   4;
        if (cells != expected_cells) {
            printf("  [FAIL] %d decodes ran, expected %d\n", cells, expected_cells);
            break;
        }
        /* a destination that cannot hold the block is still refused */
        if (zxc_cctx_set_param(cctx, ZXC_C_LEVEL, 3) != ZXC_OK ||
            zxc_cctx_set_dict(cctx, NULL, 0, NULL) != ZXC_OK ||
            zxc_dctx_set_dict(dctx, NULL, 0, NULL) != ZXC_OK) {
            printf("  [FAIL] configure L3 without dictionary\n");
            break;
        }
        const int64_t c = zxc_compress_block(cctx, lit, 100000, comp, cap);
        const int64_t r = c > 0 ? zxc_decompress_block(dctx, comp, (size_t)c, out, 99000) : 0;
        if (c <= 0 || r != ZXC_ERROR_DST_TOO_SMALL) {
            printf("  [FAIL] short destination: %lld (want DST_TOO_SMALL)\n", (long long)r);
            break;
        }
        printf("  [PASS] %d decodes across sizes, levels, dictionary and both decoders\n", cells);
        printf("  [PASS] a destination too short for the block is refused\n");

        /* Tight-tail fallback: skewed letters leave a long escaped length the
         * direct decode cannot fit in an exactly-sized dst, so the bounce redoes
         * it; both paths must yield the same bytes. */
        static const char skewed[] = "aaaaaaaabbbbccdeffgghijklmnop";
        static const struct {
            uint64_t seed;
            size_t n;
            int level;
        } tail_cases[] = {{2, 6209, 5}, {2, 6209, 6}, {3, 4097, 5}, {3, 8193, 7}, {4, 5000, 5}};
        uint8_t* padded = (uint8_t*)malloc(dbound_max);
        int tail_failed = !padded;
        for (size_t t = 0; t < sizeof(tail_cases) / sizeof(tail_cases[0]) && !tail_failed; t++) {
            const size_t n = tail_cases[t].n;
            zxc_test_srand(tail_cases[t].seed);
            for (size_t i = 0; i < n; i++)
                lit[i] = (uint8_t)skewed[zxc_test_rand() % (sizeof(skewed) - 1)];
            int64_t c2 = zxc_cctx_set_param(cctx, ZXC_C_LEVEL, tail_cases[t].level);
            if (c2 == ZXC_OK) c2 = zxc_compress_block(cctx, lit, n, comp, cap);
            const int64_t exact =
                c2 > 0 ? zxc_decompress_block(dctx, comp, (size_t)c2, out, n) : c2;
            const int64_t direct = c2 > 0
                                       ? zxc_decompress_block(dctx, comp, (size_t)c2, padded,
                                                              (size_t)zxc_decompress_block_bound(n))
                                       : c2;
            if (exact != (int64_t)n || direct != (int64_t)n || memcmp(out, lit, n) != 0 ||
                memcmp(padded, lit, n) != 0) {
                printf("  [FAIL] tight tail seed %llu n=%zu L%d: exact %lld, direct %lld\n",
                       (unsigned long long)tail_cases[t].seed, n, tail_cases[t].level,
                       (long long)exact, (long long)direct);
                tail_failed = 1;
            }
        }
        free(padded);
        if (tail_failed) break;
        printf("  [PASS] %zu tight-tail blocks: fallback and direct decode agree\n",
               sizeof(tail_cases) / sizeof(tail_cases[0]));
        ok = 1;
    } while (0);
    zxc_free_cctx(cctx);
    zxc_free_dctx(dctx);
    free(lz);
    free(lit);
    free(dict);
    free(comp);
    free(out);
    if (ok) printf("PASS\n\n");
    return ok;
}

/* Byte offset in @p blk of the first or last escaped LL or ML varint, 0 if the
 * block has none or is not the RAW-section shape the walk assumes. */
static size_t find_escaped_varint(const uint8_t* blk, const size_t n, const int want_ml,
                                  const int last) {
    const uint8_t* const pay = blk + ZXC_BLOCK_HEADER_SIZE;
    const uint32_t n_seq = zxc_le32(pay);
    const uint32_t n_lit = zxc_le32(pay + 4);
    const int pak = blk[0] == ZXC_BLOCK_PAK;
    size_t seq, extras;
    if (pak) {
        seq = ZXC_BLOCK_HEADER_SIZE + ZXC_PAK_HEADER_BINARY_SIZE + (size_t)n_lit;
        extras = seq + (size_t)n_seq * 4;
    } else {
        if (blk[0] != ZXC_BLOCK_SPL || pay[8] != 0 || pay[9] != 0) return 0;
        seq = ZXC_BLOCK_HEADER_SIZE + ZXC_SPL_HEADER_BINARY_SIZE + (size_t)n_lit;
        extras = seq + n_seq + (size_t)n_seq * (pay[11] ? 1U : 2U);
    }
    size_t found = 0;
    for (uint32_t i = 0; i < n_seq && extras < n; i++) {
        int esc[2];
        if (pak) {
            const uint32_t v = zxc_le32(blk + seq + (size_t)i * 4);
            esc[0] = (v >> ZXC_SEQ_LL_SHIFT) == ZXC_SEQ_LL_MASK;
            esc[1] = ((v >> ZXC_SEQ_ML_SHIFT) & ZXC_SEQ_ML_MASK) == ZXC_SEQ_ML_MASK;
        } else {
            esc[0] = (blk[seq + i] >> ZXC_TOKEN_LIT_BITS) == ZXC_TOKEN_LL_MASK;
            esc[1] = (blk[seq + i] & ZXC_TOKEN_ML_MASK) == ZXC_TOKEN_ML_MASK;
        }
        for (int f = 0; f < 2 && extras < n; f++) {
            if (!esc[f]) continue;
            if (f == want_ml && (last || !found)) found = extras;
            extras += blk[extras] < 0x80 ? 1U : blk[extras] < 0xC0 ? 2U : 3U;
        }
    }
    return found;
}

/* Every way a varint can be invalid, on both length fields of both block
 * types: the block API must report ZXC_ERROR_OVERFLOW, strict variant included. */
int test_block_api_invalid_varint(void) {
    printf("=== TEST: Block API - invalid varints are rejected ===\n");

    /* 300 fresh bytes then the same 300 again: every sequence escapes LL and ML. */
    enum { SEG = 300, SRC = 16 * 2 * SEG };
    static uint8_t src[SRC];
    uint32_t rng = 0xC0DEC0DEU;
    for (size_t i = 0; i < SRC; i++) {
        rng = rng * 1103515245U + 12345U;
        src[i] = (i / SEG) & 1 ? src[i - SEG] : (uint8_t)(rng >> 16);
    }

    static const struct {
        const char* name;
        int first_byte; /* written over the varint's first byte, -1 to keep it */
        int keep;       /* payload cut this many bytes into the varint, -1 for no cut */
    } modes[] = {
        {"4-byte prefix", 0xE0, -1},
        {"cut before", -1, 0},
        {"2-byte cut after 1", 0x80, 1},
        {"3-byte cut after 2", 0xC0, 2},
    };

    const size_t bound = (size_t)zxc_compress_block_bound(SRC);
    const size_t cap = zxc_decompress_block_bound(SRC);
    uint8_t* good = malloc(bound);
    uint8_t* bad = malloc(bound);
    uint8_t* out = malloc(cap);
    zxc_cctx* cctx = zxc_create_cctx();
    zxc_dctx* dctx = zxc_create_dctx();
    const int ready = good && bad && out && cctx && dctx;
    int failures = !ready;

    for (int level = 1; ready && level <= 3; level += 2) { /* 1: PAK, 3: SPL */
        if (zxc_cctx_set_param(cctx, ZXC_C_LEVEL, level) != ZXC_OK ||
            zxc_cctx_set_param(cctx, ZXC_C_CHECKSUM, 0) != ZXC_OK) {
            failures++;
            break;
        }
        const int64_t csize = zxc_compress_block(cctx, src, SRC, good, bound);
        if (csize <= 0 || zxc_decompress_block(dctx, good, (size_t)csize, out, cap) != SRC ||
            memcmp(out, src, SRC) != 0) {
            printf("  [FAIL] level %d: control round-trip\n", level);
            failures++;
            continue;
        }
        for (int ml = 0; ml < 2; ml++) {
            for (size_t m = 0; m < sizeof modes / sizeof modes[0]; m++) {
                const int cut = modes[m].keep >= 0;
                const size_t at = find_escaped_varint(good, (size_t)csize, ml, cut);
                if (!at) {
                    printf("  [FAIL] level %d: no escaped %s to forge\n", level, ml ? "ML" : "LL");
                    failures++;
                    continue;
                }
                memcpy(bad, good, (size_t)csize);
                size_t n = (size_t)csize;
                if (modes[m].first_byte >= 0) bad[at] = (uint8_t)modes[m].first_byte;
                if (cut) {
                    zxc_block_header_t bh;
                    n = at + (size_t)modes[m].keep;
                    if (zxc_read_block_header(bad, (size_t)csize, &bh) != ZXC_OK) {
                        failures++;
                        continue;
                    }
                    bh.comp_size = (uint32_t)(n - ZXC_BLOCK_HEADER_SIZE);
                    zxc_write_block_header(bad, ZXC_BLOCK_HEADER_SIZE, &bh);
                }
                const int64_t r = zxc_decompress_block(dctx, bad, n, out, cap);
                const int64_t rs = zxc_decompress_block_safe(dctx, bad, n, out, SRC);
                if (r != ZXC_ERROR_OVERFLOW || rs != ZXC_ERROR_OVERFLOW) {
                    printf("  [FAIL] %s %s, %s: block %lld, safe %lld, want OVERFLOW\n",
                           level == 1 ? "PAK" : "SPL", ml ? "ML" : "LL", modes[m].name,
                           (long long)r, (long long)rs);
                    failures++;
                }
            }
        }
    }

    free(good);
    free(bad);
    free(out);
    zxc_free_cctx(cctx);
    zxc_free_dctx(dctx);
    if (failures) return 0;
    printf("PASS\n\n");
    return 1;
}

/* Re-signs a header so only the field under test is wrong. */
static void resign_block_header(uint8_t* h) {
    h[7] = 0;
    h[7] = zxc_hash8(h);
}

int test_block_api_bad_header(void) {
    printf("=== TEST: Block API - corrupt block headers are rejected ===\n");

    enum { N = 4096 };
    static uint8_t lz[N], rnd[N];
    gen_lz_data(lz, N);
    gen_random_data(rnd, N);

    static const struct {
        const char* name;
        const uint8_t* src;
        int level;
        uint8_t type;
    } shapes[] = {
        {"RAW", rnd, 1, ZXC_BLOCK_RAW},
        {"PAK L1", lz, 1, ZXC_BLOCK_PAK},
        {"SPL L3", lz, 3, ZXC_BLOCK_SPL},
        {"SPL L7", lz, 7, ZXC_BLOCK_SPL},
    };
    /* Non-zero Block Flags / Reserved, checksum kept valid. */
    static const struct {
        int byte;
        uint8_t val;
    } fields[] = {{1, 0x01}, {1, 0x80}, {1, 0xFF}, {2, 0x01}, {2, 0x80}, {2, 0xFF}};

    const size_t bound = (size_t)zxc_compress_block_bound(N);
    const size_t cap = zxc_decompress_block_bound(N);
    const size_t ws_sz = zxc_static_dctx_workspace_size(N);
    uint8_t* good = malloc(bound);
    uint8_t* bad = malloc(bound);
    uint8_t* out = malloc(cap);
    void* ws = ws_sz ? test_aligned_alloc(64, ws_sz) : NULL;
    zxc_cctx* cctx = zxc_create_cctx();
    zxc_dctx* heap = zxc_create_dctx();
    zxc_dctx* stat = ws ? zxc_init_static_dctx(ws, ws_sz, N) : NULL;
    const int ready = good && bad && out && cctx && heap && stat;
    int failures = !ready;
    int checks = 0;

    for (size_t s = 0; ready && s < sizeof shapes / sizeof shapes[0]; s++) {
        for (int cs = 0; cs <= 1; cs++) {
            if (zxc_cctx_set_param(cctx, ZXC_C_LEVEL, shapes[s].level) != ZXC_OK ||
                zxc_cctx_set_param(cctx, ZXC_C_CHECKSUM, cs) != ZXC_OK ||
                zxc_dctx_set_param(heap, ZXC_D_CHECKSUM, cs) != ZXC_OK ||
                zxc_dctx_set_param(stat, ZXC_D_CHECKSUM, cs) != ZXC_OK) {
                failures++;
                continue;
            }
            const int64_t csize = zxc_compress_block(cctx, shapes[s].src, N, good, bound);
            if (csize <= 0 || good[0] != shapes[s].type ||
                zxc_decompress_block(heap, good, (size_t)csize, out, cap) != N ||
                memcmp(out, shapes[s].src, N) != 0 ||
                zxc_decompress_block_safe(stat, good, (size_t)csize, out, N) != N ||
                memcmp(out, shapes[s].src, N) != 0) {
                printf("  [FAIL] %s cs=%d: control round-trip\n", shapes[s].name, cs);
                failures++;
                continue;
            }
            const size_t nf = sizeof fields / sizeof fields[0];
            for (size_t k = 0; k < 64 + nf; k++) {
                memcpy(bad, good, (size_t)csize);
                if (k < 64) {
                    bad[k / 8] ^= (uint8_t)(1U << (k % 8));
                } else {
                    bad[fields[k - 64].byte] = fields[k - 64].val;
                    resign_block_header(bad);
                }
                const int64_t r[4] = {
                    zxc_decompress_block(heap, bad, (size_t)csize, out, cap),
                    zxc_decompress_block_safe(heap, bad, (size_t)csize, out, N),
                    zxc_decompress_block(stat, bad, (size_t)csize, out, cap),
                    zxc_decompress_block_safe(stat, bad, (size_t)csize, out, N),
                };
                for (int i = 0; i < 4; i++, checks++) {
                    if (r[i] != ZXC_ERROR_BAD_HEADER) {
                        printf("  [FAIL] %s cs=%d %s %s: %s returned %lld\n", shapes[s].name, cs,
                               i < 2 ? "heap" : "static", i & 1 ? "safe" : "fast",
                               k < 64 ? "bit flip" : "flags/reserved", (long long)r[i]);
                        failures++;
                    }
                }
            }
        }
    }

    free(good);
    free(bad);
    free(out);
    zxc_free_cctx(cctx);
    zxc_free_dctx(heap);
    zxc_free_dctx(stat);
    if (ws) test_aligned_free(ws);
    if (failures) return 0;
    printf("  [PASS] %d corrupt headers rejected\n", checks);
    printf("PASS\n\n");
    return 1;
}

/* Fixed-output compression: every block fits its (exactly sized) capacity and
 * decodes back to a non-empty prefix of the input. */
int test_block_api_destsize(void) {
    printf("=== TEST: Block API - zxc_compress_block_destsize ===\n");

    enum { SRC_SIZE = 300 * 1024 };
    typedef void (*gen_fn)(uint8_t*, size_t);
    static const gen_fn gens[] = {gen_lz_data, gen_random_data, gen_split_data, gen_num_data};
    static const char* const gen_names[] = {"lz", "random", "split", "num"};

    const size_t whole = (size_t)zxc_compress_block_bound(SRC_SIZE);
    uint8_t* src = (uint8_t*)malloc(SRC_SIZE);
    uint8_t* out = (uint8_t*)malloc(SRC_SIZE);
    uint8_t* ref_buf = (uint8_t*)malloc(whole + ZXC_BLOCK_CHECKSUM_SIZE);
    zxc_dctx* dctx = zxc_create_dctx();
    if (!src || !out || !ref_buf || !dctx) {
        printf("FAILED: allocation\n");
        free(src);
        free(out);
        free(ref_buf);
        zxc_free_dctx(dctx);
        return 0;
    }
    const size_t caps[] = {8, 9, 13, 100, 4096, 65536, whole + ZXC_BLOCK_CHECKSUM_SIZE};

    int failures = 0, runs = 0;
    for (size_t g = 0; g < sizeof(gens) / sizeof(gens[0]); g++) {
        gens[g](src, SRC_SIZE);
        for (int level = 1; level <= 7; level++) {
            for (int ck = 0; ck <= 1; ck++) {
                zxc_cctx* cctx = zxc_create_cctx();
                if (!cctx || zxc_cctx_set_param(cctx, ZXC_C_LEVEL, level) != ZXC_OK ||
                    zxc_cctx_set_param(cctx, ZXC_C_CHECKSUM, ck) != ZXC_OK ||
                    zxc_dctx_set_param(dctx, ZXC_D_CHECKSUM, ck) != ZXC_OK) {
                    printf("FAILED: context setup\n");
                    zxc_free_cctx(cctx);
                    failures++;
                    goto done;
                }
                for (size_t c = 0; c < sizeof(caps) / sizeof(caps[0]); c++) {
                    const size_t cap = caps[c];
                    uint8_t* dst = (uint8_t*)malloc(cap);
                    if (!dst) continue;
                    runs++;
                    size_t in = SRC_SIZE;
                    const int64_t w = zxc_compress_block_destsize(cctx, src, &in, dst, cap);
                    const size_t floor = ZXC_BLOCK_HEADER_SIZE + (ck ? ZXC_BLOCK_CHECKSUM_SIZE : 0);

                    if (cap <= floor) {
                        if (w != ZXC_ERROR_DST_TOO_SMALL) {
                            printf(
                                "  [FAIL] %s L%d ck%d cap %zu: expected DST_TOO_SMALL, got %lld\n",
                                gen_names[g], level, ck, cap, (long long)w);
                            failures++;
                        }
                    } else if (w <= 0 || (size_t)w > cap || in == 0 || in > SRC_SIZE) {
                        printf("  [FAIL] %s L%d ck%d cap %zu: w=%lld in=%zu\n", gen_names[g], level,
                               ck, cap, (long long)w, in);
                        failures++;
                    } else {
                        const int64_t d = zxc_decompress_block_safe(dctx, dst, (size_t)w, out, in);
                        if (d != (int64_t)in || memcmp(out, src, in) != 0) {
                            printf("  [FAIL] %s L%d ck%d cap %zu: round trip (%lld of %zu)\n",
                                   gen_names[g], level, ck, cap, (long long)d, in);
                            failures++;
                        }
                        // Room for everything: the block zxc_compress_block() makes.
                        if (cap >= whole + (ck ? ZXC_BLOCK_CHECKSUM_SIZE : 0)) {
                            const int64_t ref = zxc_compress_block(cctx, src, SRC_SIZE, ref_buf,
                                                                   whole + ZXC_BLOCK_CHECKSUM_SIZE);
                            if (in != SRC_SIZE) {
                                printf("  [FAIL] %s L%d ck%d cap %zu: held %zu of %d\n",
                                       gen_names[g], level, ck, cap, in, SRC_SIZE);
                                failures++;
                            } else if (ref != w || memcmp(dst, ref_buf, (size_t)w) != 0) {
                                printf(
                                    "  [FAIL] %s L%d ck%d: whole input in %lld bytes, "
                                    "zxc_compress_block() gives %lld (or other bytes)\n",
                                    gen_names[g], level, ck, (long long)w, (long long)ref);
                                failures++;
                            }
                        }
                        // Random data: a RAW block filling the capacity.
                        if (g == 1 && cap < SRC_SIZE && in != cap - floor) {
                            printf("  [FAIL] random L%d ck%d cap %zu: held %zu, expected %zu\n",
                                   level, ck, cap, in, cap - floor);
                            failures++;
                        }
                    }
                    free(dst);
                }
                zxc_free_cctx(cctx);
            }
        }
    }
done:
    free(src);
    free(out);
    free(ref_buf);
    zxc_free_dctx(dctx);
    if (failures > 0) {
        printf("FAILED: %d of %d sub-tests failed\n", failures, runs);
        return 0;
    }
    printf("  [PASS] %d fits round-trip (4 data shapes, levels 1-7, with/without checksum)\n",
           runs);
    printf("PASS\n\n");
    return 1;
}

/* Fixed-output compression arguments: invalid ones refused, oversized input clamped. */
int test_block_api_destsize_args(void) {
    printf("=== TEST: Block API - zxc_compress_block_destsize arguments ===\n");

    const size_t big = ZXC_BLOCK_SIZE_MAX + 4096;
    uint8_t* src = (uint8_t*)malloc(big);
    const size_t cap = (size_t)zxc_compress_block_bound(ZXC_BLOCK_SIZE_MAX);
    uint8_t* dst = (uint8_t*)malloc(cap);
    uint8_t* out = (uint8_t*)malloc(ZXC_BLOCK_SIZE_MAX);
    zxc_cctx* cctx = zxc_create_cctx();
    zxc_dctx* dctx = zxc_create_dctx();
    int failures = 0;
    if (!src || !dst || !out || !cctx || !dctx) {
        printf("FAILED: allocation\n");
        failures++;
        goto done;
    }
    gen_lz_data(src, big);

    size_t in = big, zero = 0;
    if (zxc_compress_block_destsize(NULL, src, &in, dst, cap) != ZXC_ERROR_NULL_INPUT ||
        zxc_compress_block_destsize(cctx, NULL, &in, dst, cap) != ZXC_ERROR_NULL_INPUT ||
        zxc_compress_block_destsize(cctx, src, NULL, dst, cap) != ZXC_ERROR_NULL_INPUT ||
        zxc_compress_block_destsize(cctx, src, &zero, dst, cap) != ZXC_ERROR_NULL_INPUT ||
        zxc_compress_block_destsize(cctx, src, &in, NULL, cap) != ZXC_ERROR_NULL_INPUT ||
        zxc_compress_block_destsize(cctx, src, &in, dst, 0) != ZXC_ERROR_NULL_INPUT) {
        printf("  [FAIL] invalid arguments not refused\n");
        failures++;
    } else if (in != big) {
        printf("  [FAIL] src_size changed on error\n");
        failures++;
    } else {
        printf("  [PASS] NULL pointers and empty sizes refused, src_size untouched\n");
    }

    in = big;
    const int64_t w = zxc_compress_block_destsize(cctx, src, &in, dst, cap);
    if (w <= 0 || in != ZXC_BLOCK_SIZE_MAX) {
        printf("  [FAIL] oversized input: w=%lld in=%zu, expected %u\n", (long long)w, in,
               (unsigned)ZXC_BLOCK_SIZE_MAX);
        failures++;
    } else if (zxc_decompress_block(dctx, dst, (size_t)w, out, ZXC_BLOCK_SIZE_MAX) !=
                   (int64_t)ZXC_BLOCK_SIZE_MAX ||
               memcmp(out, src, ZXC_BLOCK_SIZE_MAX) != 0) {
        printf("  [FAIL] oversized input: round trip\n");
        failures++;
    } else {
        printf("  [PASS] input above ZXC_BLOCK_SIZE_MAX clamped to it\n");
    }

done:
    free(src);
    free(dst);
    free(out);
    zxc_free_cctx(cctx);
    zxc_free_dctx(dctx);
    if (failures > 0) {
        printf("FAILED\n");
        return 0;
    }
    printf("PASS\n\n");
    return 1;
}

/* Fixed-output compression with a dictionary. */
int test_block_api_destsize_dict(void) {
    printf("=== TEST: Block API - zxc_compress_block_destsize with a dictionary ===\n");

    enum { DICT_SIZE = 32 * 1024, SRC_SIZE = 128 * 1024, CAP = 8192 };
    uint8_t* both = (uint8_t*)malloc(DICT_SIZE + SRC_SIZE);
    uint8_t* dst = (uint8_t*)malloc(CAP);
    uint8_t* out = (uint8_t*)malloc(SRC_SIZE);
    zxc_dctx* dctx = zxc_create_dctx();
    int failures = 0;
    if (!both || !dst || !out || !dctx) {
        printf("FAILED: allocation\n");
        failures++;
        goto done;
    }
    // One stream split in two, so the dictionary predicts the input.
    gen_lz_data(both, DICT_SIZE + SRC_SIZE);
    const uint8_t* const dict = both;
    const uint8_t* const src = both + DICT_SIZE;
    if (zxc_dctx_set_dict(dctx, dict, DICT_SIZE, NULL) != ZXC_OK) {
        printf("FAILED: dctx dictionary\n");
        failures++;
        goto done;
    }

    for (int level = 1; level <= 7; level++) {
        zxc_cctx* cctx = zxc_create_cctx();
        if (!cctx || zxc_cctx_set_param(cctx, ZXC_C_LEVEL, level) != ZXC_OK ||
            zxc_cctx_set_dict(cctx, dict, DICT_SIZE, NULL) != ZXC_OK) {
            printf("FAILED: cctx setup (level %d)\n", level);
            zxc_free_cctx(cctx);
            failures++;
            break;
        }
        size_t in = SRC_SIZE;
        const int64_t w = zxc_compress_block_destsize(cctx, src, &in, dst, CAP);
        if (w <= 0 || (size_t)w > CAP || in == 0) {
            printf("  [FAIL] L%d: w=%lld in=%zu\n", level, (long long)w, in);
            failures++;
        } else if (zxc_decompress_block_safe(dctx, dst, (size_t)w, out, in) != (int64_t)in ||
                   memcmp(out, src, in) != 0) {
            printf("  [FAIL] L%d: round trip with the dictionary\n", level);
            failures++;
        }
        zxc_free_cctx(cctx);
    }
    if (!failures) printf("  [PASS] levels 1-7 round-trip through the dictionary\n");

done:
    free(both);
    free(dst);
    free(out);
    zxc_free_dctx(dctx);
    if (failures > 0) {
        printf("FAILED\n");
        return 0;
    }
    printf("PASS\n\n");
    return 1;
}

/* Fixed-output compression: small inputs, static contexts, determinism. */
int test_block_api_destsize_ctx(void) {
    printf("=== TEST: Block API - zxc_compress_block_destsize contexts ===\n");

    enum { BIG = 1024 * 1024, SMALL = 1000, CAP = 4096, PINNED = 64 * 1024 };
    uint8_t* src = (uint8_t*)malloc(BIG);
    uint8_t* dst = (uint8_t*)malloc(CAP);
    uint8_t* out = (uint8_t*)malloc(PINNED);
    zxc_cctx* cctx = zxc_create_cctx();
    zxc_dctx* dctx = zxc_create_dctx();
    void* ws = NULL;
    int failures = 0;
    if (!src || !dst || !out || !cctx || !dctx) {
        printf("FAILED: allocation\n");
        failures++;
        goto done;
    }

    // A small compressible input, room to spare: a compressed block, not RAW.
    gen_lz_data(src, SMALL);
    for (int level = 1; level <= 7; level++) {
        size_t in = SMALL;
        zxc_cctx_set_param(cctx, ZXC_C_LEVEL, level);
        const int64_t w = zxc_compress_block_destsize(cctx, src, &in, dst, CAP);
        if (w <= 0 || in != SMALL || w >= SMALL || dst[0] == 0) {
            printf("  [FAIL] L%d: %d compressible bytes in %lld (in=%zu, type %u)\n", level, SMALL,
                   (long long)w, in, (unsigned)(w > 0 ? dst[0] : 0));
            failures++;
        } else if (zxc_decompress_block_safe(dctx, dst, (size_t)w, out, in) != (int64_t)in ||
                   memcmp(out, src, in) != 0) {
            printf("  [FAIL] L%d: small input round trip\n", level);
            failures++;
        }
    }
    if (!failures) printf("  [PASS] input fitting whole is compressed, levels 1-7\n");

    // Static context pinned at 64 KiB, handed 1 MiB of compressible data.
    {
        const int before = failures;
        const size_t ws_sz = zxc_static_cctx_workspace_size(PINNED, ZXC_LEVEL_DEFAULT);
        ws = malloc(ws_sz);
        zxc_cctx* stat = ws ? zxc_init_static_cctx(ws, ws_sz, PINNED, ZXC_LEVEL_DEFAULT) : NULL;
        gen_lz_data(src, BIG);
        size_t in = BIG;
        const int64_t w = stat ? zxc_compress_block_destsize(stat, src, &in, dst, CAP) : -1;
        if (w <= 0 || in == 0 || in > PINNED) {
            printf("  [FAIL] static context: w=%lld in=%zu\n", (long long)w, in);
            failures++;
        } else if (zxc_decompress_block_safe(dctx, dst, (size_t)w, out, in) != (int64_t)in ||
                   memcmp(out, src, in) != 0) {
            printf("  [FAIL] static context: round trip\n");
            failures++;
        }
        if (failures == before) printf("  [PASS] static context takes a prefix of its block\n");
    }

    // A used then reset context gives the same output as a fresh one.
    {
        const int before = failures;
        const size_t zbound = (size_t)zxc_compress_block_bound(BIG);
        uint8_t* ref = (uint8_t*)malloc(CAP);
        uint8_t* junk = (uint8_t*)malloc(PINNED + 64);
        uint8_t* zeros = (uint8_t*)calloc(1, BIG);
        uint8_t* zdst = (uint8_t*)malloc(zbound);
        if (!ref || !junk || !zeros || !zdst) {
            printf("  [FAIL] allocation\n");
            failures++;
        }
        gen_lz_data(src, BIG);
        for (int level = 1; failures == before && level <= 7; level++) {
            zxc_cctx* fresh = zxc_create_cctx();
            zxc_cctx_set_param(fresh, ZXC_C_LEVEL, level);
            size_t in_fresh = BIG;
            const int64_t w1 = zxc_compress_block_destsize(fresh, src, &in_fresh, ref, CAP);
            zxc_free_cctx(fresh);

            gen_random_data(out, PINNED);
            size_t n = PINNED;
            zxc_cctx_set_param(cctx, ZXC_C_LEVEL, 7 - (level % 7));
            (void)zxc_compress_block_destsize(cctx, out, &n, junk, 13);
            n = PINNED;
            (void)zxc_compress_block_destsize(cctx, out, &n, junk, PINNED + 64);
            (void)zxc_compress_block(cctx, zeros, BIG, zdst, zbound);
            zxc_cctx_reset(cctx);
            zxc_cctx_set_param(cctx, ZXC_C_LEVEL, level);

            size_t in_used = BIG;
            const int64_t w2 = zxc_compress_block_destsize(cctx, src, &in_used, dst, CAP);
            if (w1 <= 0 || w1 != w2 || in_fresh != in_used || memcmp(ref, dst, (size_t)w1) != 0) {
                printf("  [FAIL] L%d: fresh context w=%lld in=%zu, used one w=%lld in=%zu\n", level,
                       (long long)w1, in_fresh, (long long)w2, in_used);
                failures++;
            }
        }
        free(ref);
        free(junk);
        free(zeros);
        free(zdst);
        if (failures == before) printf("  [PASS] same output on a fresh and a used context\n");
    }

done:
    free(src);
    free(dst);
    free(out);
    free(ws);
    zxc_free_cctx(cctx);
    zxc_free_dctx(dctx);
    if (failures > 0) {
        printf("FAILED\n");
        return 0;
    }
    printf("PASS\n\n");
    return 1;
}

/* Small blocks on a context an earlier 1 MiB block has grown encode as on a
 * fresh one, and so does a frame after them: the output depends on the
 * arguments and parameters only. */
int test_block_api_ctx_history(void) {
    printf("=== TEST: Block API - output independent of earlier calls ===\n");

    enum { SIZE = 64 * 1024, BLOCK = 4096, CLUSTER = 2048, BIG = 1024 * 1024, ROW = 48 };
    static const char* const status[] = {"active", "inactive", "pending"};
    static const char* const region[] = {"north", "south", "east", "west"};
    const size_t bound = (size_t)zxc_compress_block_bound(BIG);
    uint8_t* src = (uint8_t*)malloc(SIZE + ROW);
    uint8_t* zeros = (uint8_t*)calloc(1, BIG);
    uint8_t* ref = (uint8_t*)malloc(bound);
    uint8_t* dst = (uint8_t*)malloc(bound);
    int failures = 0;
    if (!src || !zeros || !ref || !dst) {
        printf("FAILED: allocation\n");
        failures++;
        goto done;
    }

    // Records: short fields recurring at many distances, long match chains.
    zxc_test_srand(0xC5F0U);
    for (size_t n = 0, row = 0; n < SIZE; row++) {
        const char* const st = status[zxc_test_rand() % 3];
        const char* const rg = region[zxc_test_rand() % 4];
        n += (size_t)snprintf((char*)src + n, ROW, "%zu,%s,%s,%u\n", row, st, rg,
                              (unsigned)(zxc_test_rand() % 100));
    }

    for (int level = 1; level <= 7; level++) {
        const int before = failures;
        zxc_cctx* fresh = zxc_create_cctx();
        zxc_cctx* used = zxc_create_cctx();
        if (!fresh || !used || zxc_cctx_set_param(fresh, ZXC_C_LEVEL, level) != ZXC_OK ||
            zxc_cctx_set_param(fresh, ZXC_C_BLOCK_SIZE, BLOCK) != ZXC_OK ||
            zxc_cctx_set_param(used, ZXC_C_LEVEL, level) != ZXC_OK ||
            zxc_cctx_set_param(used, ZXC_C_BLOCK_SIZE, BLOCK) != ZXC_OK ||
            zxc_compress_block(used, zeros, BIG, dst, bound) <= 0) {
            printf("  [FAIL] L%d: setup\n", level);
            failures++;
        }
        for (size_t off = 0; failures == before && off < SIZE; off += BLOCK) {
            const int64_t w1 = zxc_compress_block(fresh, src + off, BLOCK, ref, bound);
            const int64_t w2 = zxc_compress_block(used, src + off, BLOCK, dst, bound);
            if (w1 <= 0 || w1 != w2 || memcmp(ref, dst, (size_t)w1) != 0) {
                printf("  [FAIL] L%d: block at %zu, fresh %lld, used %lld\n", level, off,
                       (long long)w1, (long long)w2);
                failures++;
            }
        }
        for (size_t off = 0; failures == before && off < SIZE;) {
            size_t in1 = SIZE - off;
            size_t in2 = SIZE - off;
            const int64_t w1 = zxc_compress_block_destsize(fresh, src + off, &in1, ref, CLUSTER);
            const int64_t w2 = zxc_compress_block_destsize(used, src + off, &in2, dst, CLUSTER);
            if (w1 <= 0 || w1 != w2 || in1 != in2 || memcmp(ref, dst, (size_t)w1) != 0) {
                printf("  [FAIL] L%d: cluster at %zu, fresh %lld (%zu in), used %lld (%zu in)\n",
                       level, off, (long long)w1, in1, (long long)w2, in2);
                failures++;
            }
            off += in1;
        }
        // A frame at the block size of the workspace the blocks kept
        const size_t fbound = zxc_compress_bound(SIZE);
        if (failures == before && fbound <= bound) {
            const int64_t w1 = zxc_cctx_set_param(fresh, ZXC_C_BLOCK_SIZE, BIG) == ZXC_OK
                                   ? zxc_compress_cctx(fresh, src, SIZE, ref, fbound)
                                   : -1;
            const int64_t w2 = zxc_cctx_set_param(used, ZXC_C_BLOCK_SIZE, BIG) == ZXC_OK
                                   ? zxc_compress_cctx(used, src, SIZE, dst, fbound)
                                   : -1;
            if (w1 <= 0 || w1 != w2 || memcmp(ref, dst, (size_t)w1) != 0) {
                printf("  [FAIL] L%d: frame, fresh %lld, used %lld\n", level, (long long)w1,
                       (long long)w2);
                failures++;
            }
        }
        zxc_free_cctx(fresh);
        zxc_free_cctx(used);
        if (failures == before) printf("  [PASS] L%d: same blocks, clusters and frame\n", level);
    }

done:
    free(src);
    free(zeros);
    free(ref);
    free(dst);
    if (failures > 0) {
        printf("FAILED\n");
        return 0;
    }
    printf("PASS\n\n");
    return 1;
}

/* Fixed-output compression: a window that fits whole grows by a bounded step, so a
 * compressible prefix cannot pull a far larger window into a small block. Seen from
 * outside: a block cut early ignores input far past its cut. */
int test_block_api_destsize_growth(void) {
    printf("=== TEST: Block API - zxc_compress_block_destsize window growth ===\n");

    // Zeros span the first windows of every level, then noise where the cut falls.
    // The two sources differ only past SAME, beyond any window the growth cap
    // allows for such a cut (43 x FIRST at levels 1-2).
    enum { SRC_SIZE = ZXC_BLOCK_SIZE_MAX, CAP = 4096, FIRST = 3 * CAP };
    enum { ZEROS = 7 * FIRST, SAME = 64 * FIRST };
    enum { ZEROS_67 = 4 * FIRST, NEAR = 8 * FIRST };  // 8: the growth cap
    uint8_t* a = (uint8_t*)malloc(SRC_SIZE);
    uint8_t* b = (uint8_t*)malloc(SRC_SIZE);
    uint8_t* dst_a = (uint8_t*)malloc(CAP);
    uint8_t* dst_b = (uint8_t*)malloc(CAP);
    zxc_cctx* cctx = zxc_create_cctx();
    int failures = 0;
    if (!a || !b || !dst_a || !dst_b || !cctx) {
        printf("FAILED: allocation\n");
        failures++;
        goto done;
    }

    zxc_test_srand(0xD57517EU);
    memset(a, 0, ZEROS);
    for (size_t i = ZEROS; i < SRC_SIZE; i++) a[i] = (uint8_t)('a' + zxc_test_rand() % 3);
    memcpy(b, a, SAME);
    gen_random_data(b + SAME, SRC_SIZE - SAME);

    for (int level = 1; level <= 7; level++) {
        size_t in_a = SRC_SIZE, in_b = SRC_SIZE;
        zxc_cctx_set_param(cctx, ZXC_C_LEVEL, level);
        const int64_t w_a = zxc_compress_block_destsize(cctx, a, &in_a, dst_a, CAP);
        const int64_t w_b = zxc_compress_block_destsize(cctx, b, &in_b, dst_b, CAP);
        if (w_a <= 0 || in_a <= ZEROS || in_a >= SAME / 2) {
            printf("  [FAIL] L%d: w=%lld in=%zu, expected a cut between %d and %d\n", level,
                   (long long)w_a, in_a, ZEROS, SAME / 2);
            failures++;
        } else if (w_a != w_b || in_a != in_b || memcmp(dst_a, dst_b, (size_t)w_a) != 0) {
            printf("  [FAIL] L%d: cut at %zu changes with input past %d\n", level, in_a, SAME);
            failures++;
        }
    }
    if (!failures) printf("  [PASS] levels 1-7: input far past the cut leaves the block as is\n");

    // Levels 6-7: the window the level-5 pre-pass sets is capped after its density
    // scaling. Zeros fill the pre-pass window, so only the cap bounds the next one;
    // the sources differ past NEAR, just beyond it.
    const int before = failures;
    memset(a, 0, ZEROS_67);
    for (size_t i = ZEROS_67; i < SRC_SIZE; i++) a[i] = (uint8_t)('a' + zxc_test_rand() % 3);
    memcpy(b, a, NEAR);
    gen_random_data(b + NEAR, SRC_SIZE - NEAR);
    for (int level = 6; level <= 7; level++) {
        size_t in_a = SRC_SIZE, in_b = SRC_SIZE;
        zxc_cctx_set_param(cctx, ZXC_C_LEVEL, level);
        const int64_t w_a = zxc_compress_block_destsize(cctx, a, &in_a, dst_a, CAP);
        const int64_t w_b = zxc_compress_block_destsize(cctx, b, &in_b, dst_b, CAP);
        if (w_a <= 0 || in_a <= ZEROS_67 || in_a >= NEAR) {
            printf("  [FAIL] L%d: w=%lld in=%zu, expected a cut between %d and %d\n", level,
                   (long long)w_a, in_a, ZEROS_67, NEAR);
            failures++;
        } else if (w_a != w_b || in_a != in_b || memcmp(dst_a, dst_b, (size_t)w_a) != 0) {
            printf("  [FAIL] L%d: cut at %zu changes with input past %d\n", level, in_a, NEAR);
            failures++;
        }
    }
    if (failures == before) printf("  [PASS] levels 6-7: the pre-pass window is capped too\n");

done:
    free(a);
    free(b);
    free(dst_a);
    free(dst_b);
    zxc_free_cctx(cctx);
    if (failures > 0) {
        printf("FAILED\n");
        return 0;
    }
    printf("PASS\n\n");
    return 1;
}

/* A sequence to forge: literal length, match length, real offset. */
typedef struct {
    uint32_t ll, ml, off;
} forged_seq_t;

/* Block flavours under test; the two SPL ones differ by their offset width. */
enum { FORGE_PAK, FORGE_SPL16, FORGE_SPL8, FORGE_KINDS };
static const char* const forge_name[FORGE_KINDS] = {"PAK", "SPL 16-bit", "SPL 8-bit"};

#define FORGE_MAX_SEQ 16
#define FORGE_CAP 16384

static uint8_t* forge_varint(uint8_t* p, const uint32_t v) {
    if (v < 0x80) {
        *p++ = (uint8_t)v;
    } else {
        *p++ = (uint8_t)(0x80 | (v & 0x3F));
        *p++ = (uint8_t)(v >> 6);
    }
    return p;
}

/* One block with RAW literals made of @p seq, then up to @p behind filler bytes
 * on top of the least the format accepts after the literals. The payload stays
 * within the block size that @p n decoded bytes select. Returns its size. */
static size_t forge_sequences(uint8_t* dst, const int kind, const forged_seq_t* seq,
                              const uint32_t n_seq, const uint32_t n_literals, const size_t behind,
                              const size_t n) {
    zxc_gnr_header_t gh;
    memset(&gh, 0, sizeof(gh));
    gh.n_sequences = n_seq;
    gh.n_literals = n_literals;
    gh.enc_off = kind == FORGE_SPL8;

    memset(dst, 0xEE, FORGE_CAP);
    uint8_t* p = dst + ZXC_BLOCK_HEADER_SIZE;
    p += kind == FORGE_PAK ? zxc_write_pak_header(p, FORGE_CAP, &gh)
                           : zxc_write_spl_header_and_desc(p, FORGE_CAP, &gh, 0, 0);
    for (uint32_t i = 0; i < n_literals; i++) *p++ = (uint8_t)(i * 7 + (i >> 8));
    const uint8_t* const lit_end = p;

    const uint32_t ll_esc = kind == FORGE_PAK ? ZXC_SEQ_LL_MASK : ZXC_TOKEN_LL_MASK;
    const uint32_t ml_esc = kind == FORGE_PAK ? ZXC_SEQ_ML_MASK : ZXC_TOKEN_ML_MASK;
    uint8_t* offs = p + n_seq;
    uint8_t* ext = p + n_seq * (kind == FORGE_PAK ? 4U : kind == FORGE_SPL16 ? 3U : 2U);
    for (uint32_t i = 0; i < n_seq; i++) {
        const uint32_t ml = seq[i].ml - ZXC_LZ_MIN_MATCH_LEN;
        const uint32_t off = seq[i].off - ZXC_LZ_OFFSET_BIAS;
        const uint32_t ll_code = seq[i].ll < ll_esc ? seq[i].ll : ll_esc;
        const uint32_t ml_code = ml < ml_esc ? ml : ml_esc;
        if (kind == FORGE_PAK) {
            zxc_store_le32(p, ll_code << ZXC_SEQ_LL_SHIFT | ml_code << ZXC_SEQ_ML_SHIFT | off);
            p += 4;
        } else {
            *p++ = (uint8_t)(ll_code << ZXC_TOKEN_LIT_BITS | ml_code);
            *offs++ = (uint8_t)off;
            if (kind == FORGE_SPL16) *offs++ = (uint8_t)(off >> 8);
        }
        if (ll_code == ll_esc) ext = forge_varint(ext, seq[i].ll - ll_esc);
        if (ml_code == ml_esc) ext = forge_varint(ext, ml - ml_esc);
    }
    if (ext < lit_end + ZXC_BLOCK_LIT_SLACK) ext = dst + (lit_end - dst) + ZXC_BLOCK_LIT_SLACK;
    const size_t used = (size_t)(ext - dst) - ZXC_BLOCK_HEADER_SIZE;
    const size_t limit = zxc_block_size_ceil(n);
    if (used < limit) ext += behind < limit - used ? behind : limit - used;

    zxc_block_header_t bh;
    memset(&bh, 0, sizeof(bh));
    bh.block_type = kind == FORGE_PAK ? ZXC_BLOCK_PAK : ZXC_BLOCK_SPL;
    bh.comp_size = (uint32_t)(ext - dst) - ZXC_BLOCK_HEADER_SIZE;
    zxc_write_block_header(dst, FORGE_CAP, &bh);
    return (size_t)(ext - dst);
}

/* What the block must decode to, one byte at a time. */
static size_t forge_expected(uint8_t* out, const forged_seq_t* seq, const uint32_t n_seq,
                             const uint32_t n_literals) {
    size_t d = 0;
    uint32_t l = 0;
    for (uint32_t i = 0; i < n_seq; i++) {
        for (uint32_t k = 0; k < seq[i].ll; k++, l++) out[d++] = (uint8_t)(l * 7 + (l >> 8));
        for (uint32_t k = 0; k < seq[i].ml; k++, d++) out[d] = out[d - seq[i].off];
    }
    for (; l < n_literals; l++) out[d++] = (uint8_t)(l * 7 + (l >> 8));
    return d;
}

/* Decodes from and to heap buffers of exactly the given sizes, so a sanitizer
 * sees the first byte out of bounds. @p out receives the decoded bytes. */
static int64_t forge_decode(zxc_dctx* dctx, const int strict, const uint8_t* blk, const size_t sz,
                            const size_t cap, uint8_t* out) {
    uint8_t* const src = (uint8_t*)test_malloc(sz);
    uint8_t* const dst = (uint8_t*)test_malloc(cap);
    memcpy(src, blk, sz);
    const int64_t r = strict ? zxc_decompress_block_safe(dctx, src, sz, dst, cap)
                             : zxc_decompress_block(dctx, src, sz, dst, cap);
    if (r > 0 && (size_t)r <= cap) memcpy(out, dst, (size_t)r);
    free(src);
    free(dst);
    return r;
}

/* Valid block: both decoders restore it, the strict one into its exact size
 * and not into one byte less. */
static int forge_check_valid(zxc_dctx* dctx, const int kind, const forged_seq_t* seq,
                             const uint32_t n_seq, const uint32_t n_lit, const size_t behind) {
    static uint8_t blk[FORGE_CAP], want[FORGE_CAP], got[FORGE_CAP * 2];
    const size_t n = forge_expected(want, seq, n_seq, n_lit);
    const size_t sz = forge_sequences(blk, kind, seq, n_seq, n_lit, behind, n);
    for (int strict = 0; strict < 2; strict++) {
        const size_t cap = strict ? n : (size_t)zxc_decompress_block_bound(n);
        const int64_t r = forge_decode(dctx, strict, blk, sz, cap, got);
        if (r != (int64_t)n || memcmp(got, want, n) != 0) {
            printf("  [FAIL] %s, strict=%d, %u sequences, %u literals, +%zu: got %lld, want %zu\n",
                   forge_name[kind], strict, n_seq, n_lit, behind, (long long)r, n);
            return 0;
        }
    }
    const int64_t r = forge_decode(dctx, 1, blk, sz, n - 1, got);
    if (r >= 0) {
        printf("  [FAIL] %s: %zu bytes accepted in %zu (%lld)\n", forge_name[kind], n, n - 1,
               (long long)r);
        return 0;
    }
    return 1;
}

/* Corrupt block: both decoders refuse it with @p want; 0 stands for the two
 * codes a lack of literals may give. */
static int forge_check_refused(zxc_dctx* dctx, const int kind, const forged_seq_t* seq,
                               const uint32_t n_seq, const uint32_t n_lit, const size_t behind,
                               const size_t n, const int64_t want, const char* what) {
    static uint8_t blk[FORGE_CAP], got[FORGE_CAP * 2];
    const size_t sz = forge_sequences(blk, kind, seq, n_seq, n_lit, behind, n);
    for (int strict = 0; strict < 2; strict++) {
        const size_t cap = strict ? n : (size_t)zxc_decompress_block_bound(n);
        const int64_t r = forge_decode(dctx, strict, blk, sz, cap, got);
        if (want ? r != want : (r != ZXC_ERROR_OVERFLOW && r != ZXC_ERROR_CORRUPT_DATA)) {
            printf("  [FAIL] %s, strict=%d, %u sequences, %u literals, +%zu, %s: got %lld\n",
                   forge_name[kind], strict, n_seq, n_lit, behind, what, (long long)r);
            return 0;
        }
    }
    return 1;
}

/*
 * The 4x loops may run past the end of RAW literals, up to the end of the
 * payload, and a strict decode rolls a batch back when the output gets tight.
 * Blocks forged around those limits: valid, short of literals, with an offset
 * that reaches before the output, then with every byte altered.
 */
int test_block_api_sequence_bounds(void) {
    printf("=== TEST: sequences at the edge of the literals and of the output ===\n");
    static const uint32_t counts[] = {1, 3, 4, 5, 8, 13};
    static const uint32_t tails[] = {0, 1, 57, 2200};
    static const size_t behinds[] = {0, 24, 1100};
    static uint8_t blk[FORGE_CAP], alt[FORGE_CAP], got[2][FORGE_CAP * 2];
    unsigned n_valid = 0, n_refused = 0, n_altered = 0;
    int ok = 0;
    zxc_dctx* const dctx = zxc_create_dctx();
    if (!dctx) {
        printf("  [FAIL] allocation\n");
        return 0;
    }

    for (int kind = 0; kind < FORGE_KINDS; kind++) {
        // Longest inline lengths, hence the widest unchecked batch.
        const uint32_t ll_in = kind == FORGE_PAK ? ZXC_SEQ_LL_MASK - 1 : ZXC_TOKEN_LL_MASK - 1;
        const uint32_t ml_in = (kind == FORGE_PAK ? ZXC_SEQ_ML_MASK - 1 : ZXC_TOKEN_ML_MASK - 1) +
                               ZXC_LZ_MIN_MATCH_LEN;
        const uint32_t off_max = kind == FORGE_SPL8 ? 256 : 65536;
        // The odd sequence of each block: inline, escaped literals, escaped
        // match, a match long enough to roll its batch back, and more literals
        // than the payload has behind them.
        const forged_seq_t odd[] = {
            {ll_in, ml_in, 0}, {ll_in + 1, ZXC_LZ_MIN_MATCH_LEN, 0}, {0, ml_in + 1, 0},
            {1, 3000, 0},      {3000, ZXC_LZ_MIN_MATCH_LEN, 0},      {ll_in + 200, ml_in + 200, 0}};

        for (size_t c = 0; c < sizeof(counts) / sizeof(counts[0]); c++) {
            const uint32_t n_seq = counts[c];
            for (uint32_t v = 0; v < 2 * n_seq * (sizeof(odd) / sizeof(odd[0])); v++) {
                forged_seq_t seq[FORGE_MAX_SEQ];
                const uint32_t pos = v / 2 % n_seq;
                const int wide = v & 1;
                uint32_t n_lit = 0;
                uint32_t at[FORGE_MAX_SEQ];  // output position of each match
                uint32_t d = 0;
                for (uint32_t i = 0; i < n_seq; i++) {
                    seq[i].ll = wide ? ll_in : 2;
                    seq[i].ml = wide ? ml_in : ZXC_LZ_MIN_MATCH_LEN + 1;
                    if (i == pos) seq[i] = odd[v / 2 / n_seq];
                    if (i == 0 && seq[i].ll == 0) seq[i].ll = 1;
                    d += seq[i].ll;
                    n_lit += seq[i].ll;
                    at[i] = d;
                    seq[i].off = 1 + i * 37 % (d < off_max ? d : off_max);
                    d += seq[i].ml;
                }

                for (size_t b = 0; b < sizeof(behinds) / sizeof(behinds[0]); b++) {
                    const size_t behind = behinds[b];
                    for (size_t t = 0; t < sizeof(tails) / sizeof(tails[0]); t++) {
                        if (!forge_check_valid(dctx, kind, seq, n_seq, n_lit + tails[t], behind))
                            goto done;
                        n_valid++;
                    }
                    // Literals run out: by one byte, by a batch, entirely.
                    const uint32_t cuts[] = {1, n_lit / 2 + 1, n_lit};
                    for (size_t k = 0; k < sizeof(cuts) / sizeof(cuts[0]); k++) {
                        if (!forge_check_refused(dctx, kind, seq, n_seq, n_lit - cuts[k], behind, d,
                                                 0, "literals missing"))
                            goto done;
                        n_refused++;
                    }
                    for (uint32_t i = 0; i < n_seq; i++) {
                        if (at[i] >= off_max) break;
                        const uint32_t good = seq[i].off;
                        seq[i].off = at[i] + 1;
                        const int refused =
                            forge_check_refused(dctx, kind, seq, n_seq, n_lit, behind, d,
                                                ZXC_ERROR_BAD_OFFSET, "offset before the output");
                        seq[i].off = good;
                        if (!refused) goto done;
                        n_refused++;
                    }
                }
            }
        }

        // Altered blocks: the verdicts of the two decoders must agree. The long
        // filler lets the 4x loops run, the short one leaves most to the 1x loops.
        for (int v = 0; v < 4; v++) {
            const int rolled = v & 1;
            const size_t behind = v & 2 ? 1100 : 8;
            forged_seq_t seq[9];
            uint32_t n_lit = 0;
            size_t n = 0;
            for (uint32_t i = 0; i < 9; i++) {
                const forged_seq_t s = {3 + i, rolled && i == 6 ? 3000 : 6 + i, 1 + i};
                seq[i] = s;
                n_lit += s.ll;
                n += s.ll + s.ml;
            }
            const size_t sz = forge_sequences(blk, kind, seq, 9, n_lit, behind, n);
            for (size_t at = ZXC_BLOCK_HEADER_SIZE; at < sz - behind; at++) {
                const uint8_t alts[] = {
                    0x00, 0xFF, 0xF0, 0x0F, (uint8_t)(blk[at] ^ 0x01), (uint8_t)(blk[at] ^ 0x80)};
                for (size_t a = 0; a < sizeof(alts); a++) {
                    memcpy(alt, blk, sz);
                    alt[at] = alts[a];
                    const int64_t fast = forge_decode(
                        dctx, 0, alt, sz, (size_t)zxc_decompress_block_bound(n), got[0]);
                    const int64_t strict = forge_decode(dctx, 1, alt, sz, n, got[1]);
                    const int fits = fast >= 0 && fast <= (int64_t)n;
                    if (fits ? (strict != fast || memcmp(got[0], got[1], (size_t)fast) != 0)
                             : strict >= 0) {
                        printf("  [FAIL] %s, byte %zu = 0x%02X: fast %lld, strict %lld\n",
                               forge_name[kind], at, alts[a], (long long)fast, (long long)strict);
                        goto done;
                    }
                    n_altered++;
                }
            }
        }
        printf("  [PASS] %s\n", forge_name[kind]);
    }
    printf("  %u valid, %u refused, %u altered blocks\nPASS\n\n", n_valid, n_refused, n_altered);
    ok = 1;

done:
    zxc_free_dctx(dctx);
    return ok;
}
