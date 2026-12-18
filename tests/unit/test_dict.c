// SPDX-License-Identifier: BSD-3-Clause
/*
 * ZXC - High-performance lossless compression
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */

#include "../../include/zxc_dict.h"
#include "test_common.h"

/* Build a valid 128-byte packed lengths table from arbitrary content bytes
 * (the .zxd format requires one). */
static void build_test_huf_lengths(const void* data, size_t n, uint8_t out[ZXC_HUF_TABLE_SIZE]) {
    uint32_t freq[ZXC_HUF_NUM_SYMBOLS] = {0};
    const uint8_t* p = (const uint8_t*)data;
    for (size_t i = 0; i < n; i++) freq[p[i]]++;
    uint8_t code_len[ZXC_HUF_NUM_SYMBOLS];
    zxc_huf_build_code_lengths(freq, code_len, NULL, ZXC_HUF_MAX_CODE_LEN_DENSITY);
    zxc_huf_pack_lengths(code_len, out);
}

static void gen_dict_friendly_data(uint8_t* buf, size_t size, const uint8_t* dict,
                                   size_t dict_size) {
    for (size_t i = 0; i < size; i++) {
        if (i % 7 < 5 && dict_size > 5) {
            size_t off = (i * 31) % (dict_size - 5);
            buf[i] = dict[off + (i % 5)];
        } else {
            buf[i] = (uint8_t)(i ^ (i >> 8));
        }
    }
}

/* One compression through a fresh context: level and block_size (0 = default),
 * checksum, seek table, (dict, table). The compressed size, or the first error. */
static int64_t ctx_compress(int level, size_t block_size, int checksum, int seekable,
                            const void* dict, size_t dict_size, const void* huf, const void* src,
                            size_t n, void* out, size_t cap) {
    zxc_cctx* cctx = zxc_create_cctx();
    if (!cctx) return ZXC_ERROR_NULL_INPUT;
    int64_t r = zxc_cctx_set_param(cctx, ZXC_C_LEVEL, level);
    if (r == ZXC_OK) r = zxc_cctx_set_param(cctx, ZXC_C_BLOCK_SIZE, (int64_t)block_size);
    if (r == ZXC_OK) r = zxc_cctx_set_param(cctx, ZXC_C_CHECKSUM, checksum);
    if (r == ZXC_OK) r = zxc_cctx_set_param(cctx, ZXC_C_SEEKABLE, seekable);
    if (r == ZXC_OK) r = zxc_cctx_set_dict(cctx, dict, dict_size, huf);
    if (r == ZXC_OK) r = zxc_compress_cctx(cctx, src, n, out, cap);
    zxc_free_cctx(cctx);
    return r;
}

/* One decompression through a fresh context: checksum verification, (dict, table). */
static int64_t ctx_decompress(int checksum, const void* dict, size_t dict_size, const void* huf,
                              const void* src, size_t n, void* out, size_t cap) {
    zxc_dctx* dctx = zxc_create_dctx();
    if (!dctx) return ZXC_ERROR_NULL_INPUT;
    int64_t r = zxc_dctx_set_param(dctx, ZXC_D_CHECKSUM, checksum);
    if (r == ZXC_OK) r = zxc_dctx_set_dict(dctx, dict, dict_size, huf);
    if (r == ZXC_OK) r = zxc_decompress_dctx(dctx, src, n, out, cap);
    zxc_free_dctx(dctx);
    return r;
}

int test_dict_zxd_roundtrip(void) {
    printf("=== TEST: Dict - .zxd save/load roundtrip ===\n");

    const char* content = "hello dict content for testing zxd format!";
    const size_t content_size = strlen(content);

    uint8_t huf[ZXC_HUF_TABLE_SIZE];
    build_test_huf_lengths(content, content_size, huf);

    size_t bound = zxc_dict_save_bound(content_size);
    uint8_t* zxd = (uint8_t*)malloc(bound);
    int64_t written = zxc_dict_save(content, content_size, huf, zxd, bound);
    if (written < 0) {
        printf("  [FAIL] zxc_dict_save returned %lld\n", (long long)written);
        free(zxd);
        return 0;
    }

    const void* loaded_content = NULL;
    size_t loaded_size = 0;
    const void* loaded_huf = NULL;
    uint32_t loaded_id = 0;
    int rc =
        zxc_dict_load(zxd, (size_t)written, &loaded_content, &loaded_size, &loaded_huf, &loaded_id);
    if (rc != ZXC_OK) {
        printf("  [FAIL] zxc_dict_load returned %d (%s)\n", rc, zxc_error_name(rc));
        free(zxd);
        return 0;
    }

    if (loaded_size != content_size || memcmp(loaded_content, content, content_size) != 0) {
        printf("  [FAIL] content mismatch after load\n");
        free(zxd);
        return 0;
    }

    /* The id covers (content, table): nonzero, matches the stored header id,
     * and differs from the content-only id. */
    if (loaded_id == 0 || loaded_id != zxc_dict_read_id(zxd, (size_t)written) ||
        loaded_id == zxc_dict_compute_id(content, content_size, NULL)) {
        printf("  [FAIL] dict_id binding incorrect: got %u\n", loaded_id);
        free(zxd);
        return 0;
    }

    /* The folded load and the standalone accessor must both return the exact
     * table bytes we stored, and agree with each other. */
    const void* huf_acc = zxc_dict_huf(zxd, (size_t)written);
    if (!loaded_huf || loaded_huf != huf_acc || memcmp(loaded_huf, huf, ZXC_HUF_TABLE_SIZE) != 0) {
        printf("  [FAIL] dict_load table out-param / zxc_dict_huf mismatch\n");
        free(zxd);
        return 0;
    }

    /* Non-zero Flags or Reserved, checksum recomputed: refused. */
    static const struct {
        int at;
        uint8_t v;
    } odd[] = {{5, 0x01}, {5, 0x10}, {5, 0x80}, {12, 0x01}, {13, 0x01}};
    for (size_t k = 0; k < sizeof(odd) / sizeof(odd[0]); k++) {
        uint8_t* const bad = (uint8_t*)test_malloc((size_t)written);
        memcpy(bad, zxd, (size_t)written);
        bad[odd[k].at] = odd[k].v;
        zxc_store_le16(bad + 14, 0);
        zxc_store_le16(bad + 14, zxc_hash16(bad));
        rc = zxc_dict_load(bad, (size_t)written, &loaded_content, &loaded_size, NULL, NULL);
        free(bad);
        if (rc != ZXC_ERROR_BAD_HEADER) {
            printf("  [FAIL] byte 0x%02X = 0x%02X accepted (%d)\n", odd[k].at, odd[k].v, rc);
            free(zxd);
            return 0;
        }
    }

    free(zxd);
    printf("PASS\n\n");
    return 1;
}

int test_dict_id_deterministic(void) {
    printf("=== TEST: Dict - dict_id is deterministic ===\n");

    const char* data = "some repeatable dictionary content";
    size_t size = strlen(data);

    uint32_t id1 = zxc_dict_compute_id(data, size, NULL);
    uint32_t id2 = zxc_dict_compute_id(data, size, NULL);

    if (id1 != id2 || id1 == 0) {
        printf("  [FAIL] dict_id not deterministic or zero: %u vs %u\n", id1, id2);
        return 0;
    }

    uint32_t id_null = zxc_dict_compute_id(NULL, 0, NULL);
    if (id_null != 0) {
        printf("  [FAIL] dict_id(NULL, 0) should be 0, got %u\n", id_null);
        return 0;
    }

    printf("PASS\n\n");
    return 1;
}

int test_dict_get_id_apis(void) {
    printf("=== TEST: Dict - zxc_get_dict_id / zxc_dict_read_id ===\n");

    const uint8_t dict[] = "dictionary content for get_id test";
    const size_t dict_size = sizeof(dict) - 1;
    const uint32_t expected_id = zxc_dict_compute_id(dict, dict_size, NULL);

    /* Compress with dict and verify zxc_get_dict_id reads it back */
    const uint8_t src[] = "some data to compress with dict for id test purposes";
    const size_t src_size = sizeof(src) - 1;
    size_t comp_bound = zxc_compress_bound(src_size);
    uint8_t* compressed = (uint8_t*)malloc(comp_bound);

    int64_t comp_size =
        ctx_compress(1, 0, 0, 0, dict, dict_size, NULL, src, src_size, compressed, comp_bound);
    if (comp_size <= 0) {
        printf("  [FAIL] compress returned %lld\n", (long long)comp_size);
        free(compressed);
        return 0;
    }

    uint32_t got_id = zxc_get_dict_id(compressed, (size_t)comp_size);
    if (got_id != expected_id) {
        printf("  [FAIL] zxc_get_dict_id: got 0x%08X, expected 0x%08X\n", got_id, expected_id);
        free(compressed);
        return 0;
    }
    printf("  [PASS] zxc_get_dict_id returns 0x%08X\n", got_id);

    /* Compress without dict: should return 0 */
    int64_t comp2 = zxc_compress(src, src_size, compressed, comp_bound, 1);
    if (comp2 > 0 && zxc_get_dict_id(compressed, (size_t)comp2) != 0) {
        printf("  [FAIL] zxc_get_dict_id should return 0 for no-dict file\n");
        free(compressed);
        return 0;
    }
    printf("  [PASS] zxc_get_dict_id returns 0 for no-dict file\n");
    free(compressed);

    /* Save to .zxd and verify zxc_dict_read_id matches what load reports */
    uint8_t huf[ZXC_HUF_TABLE_SIZE];
    build_test_huf_lengths(dict, dict_size, huf);
    size_t zxd_bound = zxc_dict_save_bound(dict_size);
    uint8_t* zxd = (uint8_t*)malloc(zxd_bound);
    int64_t zxd_size = zxc_dict_save(dict, dict_size, huf, zxd, zxd_bound);
    if (zxd_size <= 0) {
        printf("  [FAIL] zxc_dict_save returned %lld\n", (long long)zxd_size);
        free(zxd);
        return 0;
    }

    const void* lc = NULL;
    size_t lcs = 0;
    uint32_t loaded_id = 0;
    uint32_t zxd_id = zxc_dict_read_id(zxd, (size_t)zxd_size);
    if (zxd_id == 0 ||
        zxc_dict_load(zxd, (size_t)zxd_size, &lc, &lcs, NULL, &loaded_id) != ZXC_OK ||
        loaded_id != zxd_id) {
        printf("  [FAIL] zxc_dict_read_id: got 0x%08X, load id 0x%08X\n", zxd_id, loaded_id);
        free(zxd);
        return 0;
    }
    printf("  [PASS] zxc_dict_read_id returns 0x%08X\n", zxd_id);

    /* Invalid buffer should return 0 */
    if (zxc_dict_read_id("bad", 3) != 0) {
        printf("  [FAIL] zxc_dict_read_id should return 0 for invalid buffer\n");
        free(zxd);
        return 0;
    }
    printf("  [PASS] zxc_dict_read_id returns 0 for invalid buffer\n");

    free(zxd);
    printf("PASS\n\n");
    return 1;
}

int test_dict_buffer_roundtrip(void) {
    printf("=== TEST: Dict - buffer API roundtrip (all levels) ===\n");

    const uint8_t dict_content[] =
        "The quick brown fox jumps over the lazy dog. "
        "Lorem ipsum dolor sit amet, consectetur adipiscing elit. "
        "Pack my box with five dozen liquor jugs. "
        "How vexingly quick daft zebras jump!";
    const size_t dict_size = sizeof(dict_content) - 1;

    const size_t src_size = 4096;
    uint8_t* src = (uint8_t*)malloc(src_size);
    gen_dict_friendly_data(src, src_size, dict_content, dict_size);

    size_t comp_bound = zxc_compress_bound(src_size);
    uint8_t* compressed = (uint8_t*)malloc(comp_bound);
    uint8_t* decompressed = (uint8_t*)malloc(src_size);

    for (int level = 1; level <= 6; level++) {
        int64_t comp_size = ctx_compress(level, 0, 1, 0, dict_content, dict_size, NULL, src,
                                         src_size, compressed, comp_bound);
        if (comp_size <= 0) {
            printf("  [FAIL] level %d: compress returned %lld\n", level, (long long)comp_size);
            free(src);
            free(compressed);
            free(decompressed);
            return 0;
        }

        int64_t dec_size = ctx_decompress(1, dict_content, dict_size, NULL, compressed,
                                          (size_t)comp_size, decompressed, src_size);
        if (dec_size != (int64_t)src_size) {
            printf("  [FAIL] level %d: decompress returned %lld, expected %zu\n", level,
                   (long long)dec_size, src_size);
            free(src);
            free(compressed);
            free(decompressed);
            return 0;
        }

        if (memcmp(src, decompressed, src_size) != 0) {
            printf("  [FAIL] level %d: content mismatch\n", level);
            free(src);
            free(compressed);
            free(decompressed);
            return 0;
        }
        printf("  [PASS] level %d: %zu -> %lld bytes\n", level, src_size, (long long)comp_size);
    }

    free(src);
    free(compressed);
    free(decompressed);
    printf("PASS\n\n");
    return 1;
}

int test_dict_block_roundtrip(void) {
    printf("=== TEST: Dict - block API roundtrip (all levels) ===\n");

    const uint8_t dict_content[] =
        "The quick brown fox jumps over the lazy dog. "
        "Lorem ipsum dolor sit amet, consectetur adipiscing elit. "
        "Pack my box with five dozen liquor jugs.";
    const size_t dict_size = sizeof(dict_content) - 1;

    const size_t src_size = 4096;
    uint8_t* src = (uint8_t*)malloc(src_size);
    gen_dict_friendly_data(src, src_size, dict_content, dict_size);

    const size_t comp_bound = zxc_compress_block_bound(src_size);
    uint8_t* compressed = (uint8_t*)malloc(comp_bound);
    uint8_t* decompressed = (uint8_t*)malloc(src_size);
    zxc_cctx* cctx = zxc_create_cctx();
    zxc_dctx* dctx = zxc_create_dctx();

    int result = 0;
    if (!src || !compressed || !decompressed || !cctx || !dctx) {
        printf("  [FAIL] allocation failed\n");
        goto cleanup;
    }
    if (zxc_cctx_set_param(cctx, ZXC_C_CHECKSUM, 1) != ZXC_OK ||
        zxc_cctx_set_dict(cctx, dict_content, dict_size, NULL) != ZXC_OK ||
        zxc_dctx_set_param(dctx, ZXC_D_CHECKSUM, 1) != ZXC_OK ||
        zxc_dctx_set_dict(dctx, dict_content, dict_size, NULL) != ZXC_OK) {
        printf("  [FAIL] context configuration failed\n");
        goto cleanup;
    }

    for (int level = 1; level <= 6; level++) {
        int64_t comp_size = zxc_cctx_set_param(cctx, ZXC_C_LEVEL, level);
        if (comp_size == ZXC_OK)
            comp_size = zxc_compress_block(cctx, src, src_size, compressed, comp_bound);
        if (comp_size <= 0) {
            printf("  [FAIL] level %d: compress_block returned %lld\n", level,
                   (long long)comp_size);
            goto cleanup;
        }

        int64_t dec_size =
            zxc_decompress_block(dctx, compressed, (size_t)comp_size, decompressed, src_size);
        if (dec_size != (int64_t)src_size || memcmp(src, decompressed, src_size) != 0) {
            printf("  [FAIL] level %d: block roundtrip mismatch (dec_size=%lld)\n", level,
                   (long long)dec_size);
            goto cleanup;
        }
        printf("  [PASS] level %d: %zu -> %lld bytes\n", level, src_size, (long long)comp_size);
    }

    result = 1;

cleanup:
    zxc_free_cctx(cctx); /* safe with NULL */
    zxc_free_dctx(dctx); /* safe with NULL */
    free(src);
    free(compressed);
    free(decompressed);
    if (result) printf("PASS\n\n");
    return result;
}

/* zxc_decompress_block_safe (exact-fit dst) must honor opts->dict; it used to
 * ignore it (BAD_OFFSET on dict back-refs). Real shuffled-pattern dict matches. */
int test_dict_block_safe_roundtrip(void) {
    printf("=== TEST: Dict - block_safe (strict-tail) with real dict back-refs ===\n");

    enum { NPAT = 256, PLEN = 40 };
    const size_t dict_size = (size_t)NPAT * PLEN;
    uint8_t* dict = (uint8_t*)test_malloc(dict_size);
    for (int i = 0; i < NPAT; i++) {
        uint32_t x = (uint32_t)i * 2654435761U;
        for (int j = 0; j < PLEN; j++) {
            x = x * 1103515245U + 12345U;
            dict[(size_t)i * PLEN + j] = (uint8_t)(x >> 16);
        }
    }
    int order[NPAT];
    for (int i = 0; i < NPAT; i++) order[i] = i;
    uint32_t s = 777U;
    for (int i = NPAT - 1; i > 0; i--) {
        s = s * 1103515245U + 12345U;
        const uint32_t j = s % (uint32_t)(i + 1);
        int tmp = order[i];
        order[i] = order[j];
        order[j] = tmp;
    }
    const size_t src_size = (size_t)NPAT * (PLEN + 1);
    uint8_t* src = (uint8_t*)test_malloc(src_size);
    for (int k = 0; k < NPAT; k++) {
        memcpy(src + (size_t)k * (PLEN + 1), dict + (size_t)order[k] * PLEN, PLEN);
        src[(size_t)k * (PLEN + 1) + PLEN] = (uint8_t)k;
    }

    const size_t comp_bound = zxc_compress_block_bound(src_size);
    uint8_t* compressed = (uint8_t*)test_malloc(comp_bound);
    uint8_t* decompressed = (uint8_t*)test_malloc(src_size);
    zxc_cctx* cctx = zxc_create_cctx();
    zxc_dctx* dctx = zxc_create_dctx();

    int result = 0;
    if (!cctx || !dctx) {
        printf("  [FAIL] allocation failed\n");
        goto cleanup;
    }
    if (zxc_cctx_set_dict(cctx, dict, dict_size, NULL) != ZXC_OK ||
        zxc_dctx_set_dict(dctx, dict, dict_size, NULL) != ZXC_OK) {
        printf("  [FAIL] attaching the dictionary failed\n");
        goto cleanup;
    }

    for (int level = 1; level <= 6; level++) {
        int64_t comp_size = zxc_cctx_set_param(cctx, ZXC_C_LEVEL, level);
        if (comp_size == ZXC_OK)
            comp_size = zxc_compress_block(cctx, src, src_size, compressed, comp_bound);
        if (comp_size <= 0) {
            printf("  [FAIL] level %d: compress_block returned %lld (%s)\n", level,
                   (long long)comp_size, zxc_error_name((int)comp_size));
            goto cleanup;
        }
        /* Strict-tail decode: EXACT dst_capacity == src_size, WITH the dict. */
        int64_t dec_size =
            zxc_decompress_block_safe(dctx, compressed, (size_t)comp_size, decompressed, src_size);
        if (dec_size != (int64_t)src_size || memcmp(src, decompressed, src_size) != 0) {
            printf("  [FAIL] level %d: dec_size=%lld err=%s\n", level, (long long)dec_size,
                   dec_size < 0 ? zxc_error_name((int)dec_size) : "content mismatch");
            goto cleanup;
        }
        printf("  [PASS] level %d (%lld -> %zu)\n", level, (long long)comp_size, src_size);
    }
    result = 1;

cleanup:
    zxc_free_cctx(cctx);
    zxc_free_dctx(dctx);
    free(dict);
    free(src);
    free(compressed);
    free(decompressed);
    if (result) printf("PASS\n\n");
    return result;
}

int test_dict_mismatch_error(void) {
    printf("=== TEST: Dict - dict_id mismatch error ===\n");

    const uint8_t dict[] = "correct dictionary content";
    const uint8_t wrong_dict[] = "wrong dictionary contentz";
    const size_t dict_size = sizeof(dict) - 1;

    const uint8_t src[] = "some data to compress with dict";
    const size_t src_size = sizeof(src) - 1;

    size_t comp_bound = zxc_compress_bound(src_size);
    uint8_t* compressed = (uint8_t*)malloc(comp_bound);

    int64_t comp_size =
        ctx_compress(3, 0, 0, 0, dict, dict_size, NULL, src, src_size, compressed, comp_bound);
    if (comp_size <= 0) {
        printf("  [FAIL] compress failed: %lld\n", (long long)comp_size);
        free(compressed);
        return 0;
    }

    uint8_t decompressed[256];
    int64_t rc = ctx_decompress(0, wrong_dict, sizeof(wrong_dict) - 1, NULL, compressed,
                                (size_t)comp_size, decompressed, sizeof(decompressed));
    if (rc != ZXC_ERROR_DICT_MISMATCH) {
        printf("  [FAIL] expected DICT_MISMATCH, got %lld (%s)\n", (long long)rc,
               zxc_error_name((int)rc));
        free(compressed);
        return 0;
    }

    free(compressed);
    printf("PASS\n\n");
    return 1;
}

int test_dict_required_error(void) {
    printf("=== TEST: Dict - dict required error ===\n");

    const uint8_t dict[] = "required dictionary";
    const size_t dict_size = sizeof(dict) - 1;

    const uint8_t src[] = "data needing a dict";
    const size_t src_size = sizeof(src) - 1;

    size_t comp_bound = zxc_compress_bound(src_size);
    uint8_t* compressed = (uint8_t*)malloc(comp_bound);

    int64_t comp_size =
        ctx_compress(3, 0, 0, 0, dict, dict_size, NULL, src, src_size, compressed, comp_bound);
    if (comp_size <= 0) {
        printf("  [FAIL] compress failed: %lld\n", (long long)comp_size);
        free(compressed);
        return 0;
    }

    /* The one-shot decoder has no dictionary to offer. */
    uint8_t decompressed[256];
    int64_t rc = zxc_decompress(compressed, (size_t)comp_size, decompressed, sizeof(decompressed));
    if (rc != ZXC_ERROR_DICT_REQUIRED) {
        printf("  [FAIL] expected DICT_REQUIRED, got %lld (%s)\n", (long long)rc,
               zxc_error_name((int)rc));
        free(compressed);
        return 0;
    }

    free(compressed);
    printf("PASS\n\n");
    return 1;
}

int test_dict_no_dict_compat(void) {
    printf("=== TEST: Dict - no-dict files decompress normally ===\n");

    const uint8_t src[] = "data compressed without any dictionary at all, just normal data";
    const size_t src_size = sizeof(src) - 1;

    size_t comp_bound = zxc_compress_bound(src_size);
    uint8_t* compressed = (uint8_t*)malloc(comp_bound);

    int64_t comp_size =
        ctx_compress(3, 0, 1, 0, NULL, 0, NULL, src, src_size, compressed, comp_bound);
    if (comp_size <= 0) {
        printf("  [FAIL] compress failed\n");
        free(compressed);
        return 0;
    }

    uint8_t decompressed[256];
    int64_t dec_size = ctx_decompress(1, NULL, 0, NULL, compressed, (size_t)comp_size, decompressed,
                                      sizeof(decompressed));
    if (dec_size != (int64_t)src_size || memcmp(src, decompressed, src_size) != 0) {
        printf("  [FAIL] roundtrip without dict failed\n");
        free(compressed);
        return 0;
    }

    free(compressed);
    printf("PASS\n\n");
    return 1;
}

int test_dict_stream_roundtrip(void) {
    printf("=== TEST: Dict - stream API roundtrip ===\n");

    const uint8_t dict_content[] =
        "The quick brown fox jumps over the lazy dog. "
        "Lorem ipsum dolor sit amet, consectetur adipiscing elit.";
    const size_t dict_size = sizeof(dict_content) - 1;

    const size_t src_size = 8192;
    uint8_t* src = (uint8_t*)test_malloc(src_size);
    gen_dict_friendly_data(src, src_size, dict_content, dict_size);

    FILE* f_src = test_tmpfile();
    FILE* f_comp = test_tmpfile();
    FILE* f_dec = test_tmpfile();

    fwrite(src, 1, src_size, f_src);
    fseek(f_src, 0, SEEK_SET);

    zxc_cctx* cctx = zxc_create_cctx();
    int64_t comp_sz = cctx ? zxc_cctx_set_param(cctx, ZXC_C_LEVEL, ZXC_LEVEL_DEFAULT) : -1;
    if (comp_sz == ZXC_OK) comp_sz = zxc_cctx_set_param(cctx, ZXC_C_CHECKSUM, 1);
    if (comp_sz == ZXC_OK) comp_sz = zxc_cctx_set_dict(cctx, dict_content, dict_size, NULL);
    if (comp_sz == ZXC_OK) comp_sz = zxc_stream_compress(f_src, f_comp, cctx);
    zxc_free_cctx(cctx);
    if (comp_sz <= 0) {
        printf("  [FAIL] stream_compress returned %lld\n", (long long)comp_sz);
        fclose(f_src);
        fclose(f_comp);
        fclose(f_dec);
        free(src);
        return 0;
    }

    fseek(f_comp, 0, SEEK_SET);
    zxc_dctx* dctx = zxc_create_dctx();
    int64_t dec_sz = dctx ? zxc_dctx_set_param(dctx, ZXC_D_CHECKSUM, 1) : -1;
    if (dec_sz == ZXC_OK) dec_sz = zxc_dctx_set_dict(dctx, dict_content, dict_size, NULL);
    if (dec_sz == ZXC_OK) dec_sz = zxc_stream_decompress(f_comp, f_dec, dctx);
    zxc_free_dctx(dctx);
    if (dec_sz != (int64_t)src_size) {
        printf("  [FAIL] stream_decompress returned %lld, expected %zu\n", (long long)dec_sz,
               src_size);
        fclose(f_src);
        fclose(f_comp);
        fclose(f_dec);
        free(src);
        return 0;
    }

    fseek(f_dec, 0, SEEK_SET);
    uint8_t* result = (uint8_t*)test_malloc(src_size);
    const size_t rd = fread(result, 1, src_size, f_dec);
    int ok = (rd == src_size && memcmp(src, result, src_size) == 0);

    fclose(f_src);
    fclose(f_comp);
    fclose(f_dec);
    free(result);
    free(src);

    if (!ok) {
        printf("  [FAIL] content mismatch\n");
        return 0;
    }

    printf("PASS\n\n");
    return 1;
}

int test_dict_large_dict_roundtrip(void) {
    printf("=== TEST: Dict - large dict (32KB) with small blocks (4KB) ===\n");

    uint8_t* dict = (uint8_t*)test_malloc(32768);
    for (size_t i = 0; i < 32768; i++) dict[i] = (uint8_t)(i * 7 + 13);
    const size_t dict_size = 32768;

    const size_t src_size = 4096;
    uint8_t* src = (uint8_t*)malloc(src_size);
    gen_dict_friendly_data(src, src_size, dict, dict_size);

    size_t comp_bound = zxc_compress_bound(src_size);
    uint8_t* compressed = (uint8_t*)malloc(comp_bound);
    uint8_t* decompressed = (uint8_t*)malloc(src_size);

    for (int level = 1; level <= 6; level++) {
        int64_t comp_size = ctx_compress(level, 0, 1, 0, dict, dict_size, NULL, src, src_size,
                                         compressed, comp_bound);
        if (comp_size <= 0) {
            printf("  [FAIL] level %d: compress returned %lld (%s)\n", level, (long long)comp_size,
                   zxc_error_name((int)comp_size));
            free(src);
            free(compressed);
            free(decompressed);
            free(dict);
            return 0;
        }
        int64_t dec_size = ctx_decompress(1, dict, dict_size, NULL, compressed, (size_t)comp_size,
                                          decompressed, src_size);
        if (dec_size != (int64_t)src_size || memcmp(src, decompressed, src_size) != 0) {
            printf("  [FAIL] level %d: dec_size=%lld err=%s\n", level, (long long)dec_size,
                   dec_size < 0 ? zxc_error_name((int)dec_size) : "content mismatch");
            free(src);
            free(compressed);
            free(decompressed);
            free(dict);
            return 0;
        }
        printf("  [PASS] level %d\n", level);
    }

    free(src);
    free(compressed);
    free(decompressed);
    free(dict);
    printf("PASS\n\n");
    return 1;
}

/*
 * Regression test for the SPL SAFE-loop dictionary back-reference path.
 *
 * The other dict roundtrip tests use gen_dict_friendly_data(), which scatters
 * dict-derived BYTES but never forms long matches, so the decoder never emits a
 * dictionary back-reference. This test forges many small *matches* into the dict
 * (distinct 40-byte patterns in shuffled order, each separated by a literal so
 * they don't merge). Dict (10KB) + payload (10KB) stay under 64KB, so every
 * sequence is validated by the SAFE 4x loop -- which accepts these back-refs only
 * because the floor is `dst - dict_size`, not `dst`. If the dictionary term were
 * dropped from d_floor, they would be wrongly rejected (BAD_OFFSET).
 * See project_dict_written_floor.
 */
int test_dict_safe_loop_backref(void) {
    printf("=== TEST: Dict - many small back-refs in the SAFE 4x loop ===\n");

    enum { NPAT = 256, PLEN = 40 };
    const size_t dict_size = (size_t)NPAT * PLEN;
    uint8_t* dict = (uint8_t*)test_malloc(dict_size);
    for (int i = 0; i < NPAT; i++) {
        uint32_t x = (uint32_t)i * 2654435761U;
        for (int j = 0; j < PLEN; j++) {
            x = x * 1103515245U + 12345U;
            dict[(size_t)i * PLEN + j] = (uint8_t)(x >> 16);
        }
    }

    int order[NPAT];
    for (int i = 0; i < NPAT; i++) order[i] = i;
    uint32_t s = 12345U;
    for (int i = NPAT - 1; i > 0; i--) {
        s = s * 1103515245U + 12345U;
        const uint32_t j = s % (uint32_t)(i + 1);
        int tmp = order[i];
        order[i] = order[j];
        order[j] = tmp;
    }

    const size_t src_size = (size_t)NPAT * (PLEN + 1);
    uint8_t* src = (uint8_t*)test_malloc(src_size);
    for (int k = 0; k < NPAT; k++) {
        memcpy(src + (size_t)k * (PLEN + 1), dict + (size_t)order[k] * PLEN, PLEN);
        src[(size_t)k * (PLEN + 1) + PLEN] = (uint8_t)k;  // literal separator (anti-merge)
    }

    size_t comp_bound = zxc_compress_bound(src_size);
    uint8_t* compressed = (uint8_t*)malloc(comp_bound);
    uint8_t* decompressed = (uint8_t*)malloc(src_size);

    int ok = 1;
    for (int level = 1; level <= 6 && ok; level++) {
        int64_t comp_size = ctx_compress(level, 0, 0, 0, dict, dict_size, NULL, src, src_size,
                                         compressed, comp_bound);
        if (comp_size <= 0) {
            printf("  [FAIL] level %d: compress returned %lld (%s)\n", level, (long long)comp_size,
                   zxc_error_name((int)comp_size));
            ok = 0;
            break;
        }
        int64_t dec_size = ctx_decompress(0, dict, dict_size, NULL, compressed, (size_t)comp_size,
                                          decompressed, src_size);
        if (dec_size != (int64_t)src_size || memcmp(src, decompressed, src_size) != 0) {
            printf("  [FAIL] level %d: dec_size=%lld err=%s\n", level, (long long)dec_size,
                   dec_size < 0 ? zxc_error_name((int)dec_size) : "content mismatch");
            ok = 0;
            break;
        }
        printf("  [PASS] level %d (%lld -> %zu)\n", level, (long long)comp_size, src_size);
    }

    free(src);
    free(compressed);
    free(decompressed);
    free(dict);
    if (ok) printf("PASS\n\n");
    return ok;
}

int test_dict_train_roundtrip(void) {
    printf("=== TEST: Dict - train then compress/decompress ===\n");

    const char* json_samples[] = {
        "{\"id\":1,\"name\":\"alice\",\"email\":\"alice@example.com\",\"active\":true}",
        "{\"id\":2,\"name\":\"bob\",\"email\":\"bob@example.com\",\"active\":false}",
        "{\"id\":3,\"name\":\"carol\",\"email\":\"carol@example.com\",\"active\":true}",
        "{\"id\":4,\"name\":\"dave\",\"email\":\"dave@example.com\",\"active\":true}",
        "{\"id\":5,\"name\":\"eve\",\"email\":\"eve@example.com\",\"active\":false}",
        "{\"id\":6,\"name\":\"frank\",\"email\":\"frank@example.com\",\"active\":true}",
        "{\"id\":7,\"name\":\"grace\",\"email\":\"grace@example.com\",\"active\":false}",
        "{\"id\":8,\"name\":\"hank\",\"email\":\"hank@example.com\",\"active\":true}",
    };
    const size_t n_samples = sizeof(json_samples) / sizeof(json_samples[0]);
    const void* sample_ptrs[8];
    size_t sample_sizes[8];
    for (size_t i = 0; i < n_samples; i++) {
        sample_ptrs[i] = json_samples[i];
        sample_sizes[i] = strlen(json_samples[i]);
    }

    uint8_t dict_buf[4096];
    int64_t dict_sz =
        zxc_dict_train_content(sample_ptrs, sample_sizes, n_samples, dict_buf, sizeof(dict_buf));
    if (dict_sz <= 0) {
        printf("  [FAIL] train_dict returned %lld\n", (long long)dict_sz);
        return 0;
    }
    printf("  trained dict: %lld bytes\n", (long long)dict_sz);

    const char* test_input =
        "{\"id\":99,\"name\":\"zara\",\"email\":\"zara@example.com\",\"active\":true}";
    const size_t src_size = strlen(test_input);

    size_t comp_bound = zxc_compress_bound(src_size);
    uint8_t* compressed = (uint8_t*)malloc(comp_bound);

    int64_t comp_size = ctx_compress(ZXC_LEVEL_DEFAULT, 0, 1, 0, dict_buf, (size_t)dict_sz, NULL,
                                     test_input, src_size, compressed, comp_bound);
    if (comp_size <= 0) {
        printf("  [FAIL] compress returned %lld\n", (long long)comp_size);
        free(compressed);
        return 0;
    }

    uint8_t* comp_nodict = (uint8_t*)malloc(comp_bound);
    int64_t comp_nodict_sz = ctx_compress(ZXC_LEVEL_DEFAULT, 0, 1, 0, NULL, 0, NULL, test_input,
                                          src_size, comp_nodict, comp_bound);
    printf("  with dict: %lld bytes, without: %lld bytes (input: %zu)\n", (long long)comp_size,
           (long long)comp_nodict_sz, src_size);
    free(comp_nodict);

    uint8_t decompressed[256];
    int64_t dec_size = ctx_decompress(1, dict_buf, (size_t)dict_sz, NULL, compressed,
                                      (size_t)comp_size, decompressed, sizeof(decompressed));
    free(compressed);

    if (dec_size != (int64_t)src_size || memcmp(test_input, decompressed, src_size) != 0) {
        printf("  [FAIL] roundtrip mismatch\n");
        return 0;
    }

    printf("PASS\n\n");
    return 1;
}

int test_dict_train_no_frequent_patterns(void) {
    printf("=== TEST: Dict - train fallback when no frequent k-grams ===\n");

    /* A strictly increasing byte sequence has all-distinct 5-grams, so no
     * k-gram repeats and the trainer finds zero scorable segments. This forces
     * the n_segs == 0 fallback: copy the tail of the corpus into the dict. */
    uint8_t corpus[64];
    for (size_t i = 0; i < sizeof(corpus); i++) corpus[i] = (uint8_t)i;

    const void* sample_ptrs[1] = {corpus};
    const size_t sample_sizes[1] = {sizeof(corpus)};

    /* Case 1: capacity >= corpus_size -> copy == corpus_size, dict == whole corpus. */
    uint8_t dict_big[256];
    int64_t sz = zxc_dict_train_content(sample_ptrs, sample_sizes, 1, dict_big, sizeof(dict_big));
    if (sz != (int64_t)sizeof(corpus)) {
        printf("  [FAIL] expected %zu bytes (full corpus), got %lld\n", sizeof(corpus),
               (long long)sz);
        return 0;
    }
    if (memcmp(dict_big, corpus, sizeof(corpus)) != 0) {
        printf("  [FAIL] dict content does not match corpus tail\n");
        return 0;
    }
    printf("  [PASS] full-corpus fallback (%lld bytes)\n", (long long)sz);

    /* Case 2: capacity < corpus_size -> copy == capacity, dict == last `cap` bytes. */
    const size_t cap = 16;
    uint8_t dict_small[16];
    sz = zxc_dict_train_content(sample_ptrs, sample_sizes, 1, dict_small, cap);
    if (sz != (int64_t)cap) {
        printf("  [FAIL] expected %zu bytes (capped), got %lld\n", cap, (long long)sz);
        return 0;
    }
    if (memcmp(dict_small, corpus + sizeof(corpus) - cap, cap) != 0) {
        printf("  [FAIL] capped dict does not match corpus tail\n");
        return 0;
    }
    printf("  [PASS] capped tail fallback (%lld bytes)\n", (long long)sz);

    printf("PASS\n\n");
    return 1;
}

int test_dict_train_size_overflow(void) {
    printf("=== TEST: Dict - train refuses wrapped corpus sizes and NULL samples ===\n");

    /* Refused before any sample byte is read. */
    uint8_t a[64], dict[64], huf[ZXC_HUF_TABLE_SIZE];
    memset(a, 'a', sizeof(a));
    memset(dict, 'd', sizeof(dict));
    const void* ptrs[2] = {a, a};
    const size_t wrap[2] = {SIZE_MAX - 8, 64};

    if (zxc_dict_train_content(ptrs, wrap, 2, dict, sizeof(dict)) != ZXC_ERROR_OVERFLOW) {
        printf("  [FAIL] content: wrapped sum not refused\n");
        return 0;
    }
    if (zxc_dict_train_huf(ptrs, wrap, 2, dict, sizeof(dict), huf) != ZXC_ERROR_OVERFLOW) {
        printf("  [FAIL] huf: wrapped sum not refused\n");
        return 0;
    }

    const void* null_ptrs[2] = {a, NULL};
    const size_t sizes[2] = {sizeof(a), 16};
    if (zxc_dict_train_content(null_ptrs, sizes, 2, dict, sizeof(dict)) != ZXC_ERROR_NULL_INPUT) {
        printf("  [FAIL] content: NULL sample not refused\n");
        return 0;
    }
    if (zxc_dict_train_huf(null_ptrs, sizes, 2, dict, sizeof(dict), huf) != ZXC_ERROR_NULL_INPUT) {
        printf("  [FAIL] huf: NULL sample not refused\n");
        return 0;
    }

    uint8_t zxd[64];
    if (zxc_dict_train(ptrs, wrap, 2, zxd, sizeof(zxd)) != ZXC_ERROR_OVERFLOW ||
        zxc_dict_train(null_ptrs, sizes, 2, zxd, sizeof(zxd)) != ZXC_ERROR_NULL_INPUT) {
        printf("  [FAIL] zxc_dict_train: error not forwarded\n");
        return 0;
    }

    printf("PASS\n\n");
    return 1;
}

int test_dict_huf_train_over_budget(void) {
    printf("=== TEST: Dict - Huffman training sub-samples past its budget ===\n");

    /* One buffer aliased past ZXC_DICT_HUF_SAMPLE_BUDGET (8 MiB): stride 2. */
    static uint8_t buf[64 << 10];
    for (size_t i = 0; i < sizeof(buf); i++)
        buf[i] = (uint8_t)("the quick brown fox "[i % 20] + (i / 997) % 7);
    enum { N = 129 };
    const void* ptrs[N];
    size_t sizes[N];
    for (size_t i = 0; i < N; i++) {
        ptrs[i] = buf;
        sizes[i] = sizeof(buf);
    }
    uint8_t huf[ZXC_HUF_TABLE_SIZE];
    if (zxc_dict_train_huf(ptrs, sizes, N, buf, 64, huf) != ZXC_OK) {
        printf("  [FAIL] over-budget corpus not trained\n");
        return 0;
    }

    printf("PASS\n\n");
    return 1;
}

int test_dict_seekable_roundtrip(void) {
    printf("=== TEST: Dict - seekable API roundtrip ===\n");

    const uint8_t dict_content[] =
        "The quick brown fox jumps over the lazy dog. "
        "Lorem ipsum dolor sit amet, consectetur adipiscing elit.";
    const size_t dict_size = sizeof(dict_content) - 1;

    const size_t src_size = 8192;
    uint8_t* src = (uint8_t*)malloc(src_size);
    gen_dict_friendly_data(src, src_size, dict_content, dict_size);

    size_t comp_bound = zxc_compress_bound(src_size);
    uint8_t* compressed = (uint8_t*)malloc(comp_bound);

    int64_t comp_size = ctx_compress(ZXC_LEVEL_DEFAULT, 0, 1, 1, dict_content, dict_size, NULL, src,
                                     src_size, compressed, comp_bound);
    if (comp_size <= 0) {
        printf("  [FAIL] compress returned %lld\n", (long long)comp_size);
        free(src);
        free(compressed);
        return 0;
    }

    zxc_seekable* s = zxc_seekable_open(compressed, (size_t)comp_size);
    if (!s) {
        printf("  [FAIL] seekable_open returned NULL\n");
        free(src);
        free(compressed);
        return 0;
    }

    int rc = zxc_seekable_set_dict(s, dict_content, dict_size, NULL);
    if (rc != ZXC_OK) {
        printf("  [FAIL] seekable_set_dict returned %d\n", rc);
        zxc_seekable_free(s);
        free(src);
        free(compressed);
        return 0;
    }

    uint8_t* decompressed = (uint8_t*)test_malloc(src_size);
    int64_t dec_size = zxc_seekable_decompress_range(s, decompressed, src_size, 0, src_size);
    if (dec_size != (int64_t)src_size) {
        printf("  [FAIL] decompress_range returned %lld, expected %zu\n", (long long)dec_size,
               src_size);
        zxc_seekable_free(s);
        free(src);
        free(compressed);
        free(decompressed);
        return 0;
    }

    int ok = (memcmp(src, decompressed, src_size) == 0);
    zxc_seekable_free(s);
    free(decompressed);
    free(src);
    free(compressed);

    if (!ok) {
        printf("  [FAIL] content mismatch\n");
        return 0;
    }

    printf("PASS\n\n");
    return 1;
}

int test_dict_seekable_mt_roundtrip(void) {
    printf("=== TEST: Dict - seekable MT roundtrip ===\n");

    const uint8_t dict_content[] =
        "The quick brown fox jumps over the lazy dog. "
        "Lorem ipsum dolor sit amet, consectetur adipiscing elit.";
    const size_t dict_size = sizeof(dict_content) - 1;

    /* Use 32KB of data with 4KB blocks = 8 blocks, enough for MT */
    const size_t src_size = 32768;
    uint8_t* src = (uint8_t*)malloc(src_size);
    gen_dict_friendly_data(src, src_size, dict_content, dict_size);

    size_t comp_bound = zxc_compress_bound(src_size);
    uint8_t* compressed = (uint8_t*)malloc(comp_bound);

    int64_t comp_size = ctx_compress(ZXC_LEVEL_DEFAULT, 4096, 1, 1, dict_content, dict_size, NULL,
                                     src, src_size, compressed, comp_bound);
    if (comp_size <= 0) {
        printf("  [FAIL] compress returned %lld\n", (long long)comp_size);
        free(src);
        free(compressed);
        return 0;
    }

    zxc_seekable* s = zxc_seekable_open(compressed, (size_t)comp_size);
    if (!s) {
        printf("  [FAIL] seekable_open returned NULL\n");
        free(src);
        free(compressed);
        return 0;
    }
    zxc_seekable_set_dict(s, dict_content, dict_size, NULL);

    /* Full range MT decompress */
    uint8_t* decompressed = (uint8_t*)test_malloc(src_size);
    int64_t dec_size = zxc_seekable_decompress_range_mt(s, decompressed, src_size, 0, src_size, 4);
    if (dec_size != (int64_t)src_size) {
        printf("  [FAIL] decompress_range_mt returned %lld (%s)\n", (long long)dec_size,
               dec_size < 0 ? zxc_error_name((int)dec_size) : "size mismatch");
        zxc_seekable_free(s);
        free(src);
        free(compressed);
        free(decompressed);
        return 0;
    }

    int ok = (memcmp(src, decompressed, src_size) == 0);
    if (!ok) {
        for (size_t i = 0; i < src_size; i++) {
            if (src[i] != decompressed[i]) {
                printf("  [FAIL] content mismatch at byte %zu\n", i);
                break;
            }
        }
    }

    /* Also test a sub-range across block boundaries */
    if (ok) {
        int64_t sub = zxc_seekable_decompress_range_mt(s, decompressed, 8192, 4000, 8192, 4);
        ok = (sub == 8192 && memcmp(src + 4000, decompressed, 8192) == 0);
        if (!ok) printf("  [FAIL] sub-range MT mismatch\n");
    }

    zxc_seekable_free(s);
    free(decompressed);
    free(src);
    free(compressed);

    if (!ok) return 0;
    printf("PASS\n\n");
    return 1;
}

static const uint8_t k_dict_a[] =
    "The quick brown fox jumps over the lazy dog. "
    "Lorem ipsum dolor sit amet, consectetur adipiscing elit.";
static const uint8_t k_dict_b[] =
    "A completely unrelated dictionary payload hashing to a different dict_id value.";

// Compress `src` with dict A to a tmpfile, then try to stream-decompress it with
// `dec_dict` (NULL = none) and assert the decoder returns `want_err`.
static int stream_dict_error_case(const char* label, const uint8_t* dec_dict, size_t dec_dict_size,
                                  int64_t want_err) {
    const size_t src_size = 8192;
    uint8_t* src = (uint8_t*)test_malloc(src_size);
    gen_dict_friendly_data(src, src_size, k_dict_a, sizeof(k_dict_a) - 1);

    FILE* f_src = test_tmpfile();
    FILE* f_comp = test_tmpfile();
    FILE* f_dec = test_tmpfile();

    fwrite(src, 1, src_size, f_src);
    fseek(f_src, 0, SEEK_SET);
    zxc_cctx* cctx = zxc_create_cctx();
    int64_t cs = cctx ? zxc_cctx_set_param(cctx, ZXC_C_LEVEL, ZXC_LEVEL_DEFAULT) : -1;
    if (cs == ZXC_OK) cs = zxc_cctx_set_param(cctx, ZXC_C_CHECKSUM, 1);
    if (cs == ZXC_OK) cs = zxc_cctx_set_dict(cctx, k_dict_a, sizeof(k_dict_a) - 1, NULL);
    if (cs == ZXC_OK) cs = zxc_stream_compress(f_src, f_comp, cctx);
    zxc_free_cctx(cctx);
    int ok = cs > 0;
    if (!ok) printf("  [FAIL] %s: stream_compress failed\n", label);

    if (ok) {
        fseek(f_comp, 0, SEEK_SET);
        zxc_dctx* dctx = zxc_create_dctx();
        int64_t rc = dctx ? zxc_dctx_set_param(dctx, ZXC_D_CHECKSUM, 1) : -1;
        if (rc == ZXC_OK) rc = zxc_dctx_set_dict(dctx, dec_dict, dec_dict_size, NULL);
        if (rc == ZXC_OK) rc = zxc_stream_decompress(f_comp, f_dec, dctx);
        zxc_free_dctx(dctx);
        if (rc != want_err) {
            printf("  [FAIL] %s: expected %s, got %lld (%s)\n", label,
                   zxc_error_name((int)want_err), (long long)rc, zxc_error_name((int)rc));
            ok = 0;
        }
    }

    fclose(f_src);
    fclose(f_comp);
    fclose(f_dec);
    free(src);
    return ok;
}

int test_dict_stream_dict_id_checks(void) {
    printf("=== TEST: Dict - stream decode rejects missing/wrong dict ===\n");
    int ok = stream_dict_error_case("missing dict", NULL, 0, ZXC_ERROR_DICT_REQUIRED);
    ok &= stream_dict_error_case("wrong dict", k_dict_b, sizeof(k_dict_b) - 1,
                                 ZXC_ERROR_DICT_MISMATCH);
    if (!ok) return 0;
    printf("PASS\n\n");
    return 1;
}

int test_dict_seekable_dict_id_checks(void) {
    printf("=== TEST: Dict - seekable decode rejects missing/wrong dict ===\n");

    const size_t src_size = 8192;
    uint8_t* src = (uint8_t*)test_malloc(src_size);
    gen_dict_friendly_data(src, src_size, k_dict_a, sizeof(k_dict_a) - 1);

    size_t comp_bound = zxc_compress_bound(src_size);
    uint8_t* compressed = (uint8_t*)malloc(comp_bound);
    int64_t comp_size = ctx_compress(ZXC_LEVEL_DEFAULT, 0, 1, 1, k_dict_a, sizeof(k_dict_a) - 1,
                                     NULL, src, src_size, compressed, comp_bound);

    uint8_t* out = (uint8_t*)malloc(src_size);
    int ok = 1;

    if (comp_size <= 0) {
        printf("  [FAIL] seekable compress failed\n");
        ok = 0;
    }

    // 1. Wrong dict via set_dict must be rejected up front.
    if (ok) {
        zxc_seekable* s = zxc_seekable_open(compressed, (size_t)comp_size);
        if (!s) {
            printf("  [FAIL] seekable_open returned NULL\n");
            ok = 0;
        } else {
            int rc = zxc_seekable_set_dict(s, k_dict_b, sizeof(k_dict_b) - 1, NULL);
            if (rc != ZXC_ERROR_DICT_MISMATCH) {
                printf("  [FAIL] set_dict(wrong): expected DICT_MISMATCH, got %d (%s)\n", rc,
                       zxc_error_name(rc));
                ok = 0;
            }
            zxc_seekable_free(s);
        }
    }

    // 2. Decoding without any dict must be rejected, not silently corrupt
    //    (single-threaded and multi-threaded entry points).
    if (ok) {
        zxc_seekable* s = zxc_seekable_open(compressed, (size_t)comp_size);
        if (!s) {
            printf("  [FAIL] seekable_open returned NULL\n");
            ok = 0;
        } else {
            int64_t st = zxc_seekable_decompress_range(s, out, src_size, 0, src_size);
            int64_t mt = zxc_seekable_decompress_range_mt(s, out, src_size, 0, src_size, 4);
            if (st != ZXC_ERROR_DICT_REQUIRED || mt != ZXC_ERROR_DICT_REQUIRED) {
                printf("  [FAIL] no-dict decode: expected DICT_REQUIRED, got st=%lld mt=%lld\n",
                       (long long)st, (long long)mt);
                ok = 0;
            }
            zxc_seekable_free(s);
        }
    }

    // 3. Correct dict still works (guard against over-rejection).
    if (ok) {
        zxc_seekable* s = zxc_seekable_open(compressed, (size_t)comp_size);
        if (s && zxc_seekable_set_dict(s, k_dict_a, sizeof(k_dict_a) - 1, NULL) == ZXC_OK &&
            zxc_seekable_decompress_range(s, out, src_size, 0, src_size) == (int64_t)src_size &&
            memcmp(src, out, src_size) == 0) {
            // expected
        } else {
            printf("  [FAIL] correct dict roundtrip regressed\n");
            ok = 0;
        }
        zxc_seekable_free(s);
    }

    free(out);
    free(src);
    free(compressed);
    if (!ok) return 0;
    printf("PASS\n\n");
    return 1;
}

/* ---------------------------------------------------------------------------
 * Shared literal Huffman table (dict_huf)
 * ------------------------------------------------------------------------- */

/* Deterministic structured-text generator (LCG): dict-trainable patterns with
 * a skewed literal distribution so the shared table has something to win on. */
static uint32_t huf_lcg(uint32_t* s) {
    *s = *s * 1664525U + 1013904223U;
    return *s >> 16;
}

static size_t gen_structured_sample(uint8_t* buf, size_t cap, uint32_t seed) {
    static const char* actions[] = {"login", "logout", "refresh", "checkout"};
    static const char* services[] = {"auth-svc", "billing-svc", "gateway"};
    uint32_t s = seed;
    size_t n = 0;
    while (n + 96 < cap) {
        n += (size_t)snprintf((char*)buf + n, cap - n,
                              "ts=2026-06-10T12:%02u:%02u service=%s action=%s user=%u "
                              "latency_ms=%u status=%u\n",
                              huf_lcg(&s) % 60, huf_lcg(&s) % 60, services[huf_lcg(&s) % 3],
                              actions[huf_lcg(&s) % 4], huf_lcg(&s) % 100000, huf_lcg(&s) % 2000,
                              (huf_lcg(&s) % 5) ? 200U : 500U);
    }
    return n;
}

int test_dict_huf_zxd_roundtrip(void) {
    printf("=== TEST: Dict - .zxd create (one-call == primitives) / load / corruption ===\n");

    enum { NS = 6, SCAP = 16384 };
    uint8_t* bufs[NS];
    const void* samples[NS];
    size_t sizes[NS];
    for (int i = 0; i < NS; i++) {
        bufs[i] = (uint8_t*)test_malloc(SCAP);
        sizes[i] = gen_structured_sample(bufs[i], SCAP, 0x1000U + (uint32_t)i);
        samples[i] = bufs[i];
    }

    int ok = 0;
    uint8_t huf[ZXC_HUF_TABLE_SIZE];
    /* Same capacity as zxc_dict_train uses internally, so the primitive path
     * trains identical content and the byte-identity comparison is exact. */
    uint8_t* dict_buf = (uint8_t*)malloc(ZXC_DICT_SIZE_MAX);
    uint8_t* zxd = NULL;
    uint8_t* zxd_one = NULL;
    do {
        /* Primitive 3-step pipeline. */
        const int64_t dsz = zxc_dict_train_content(samples, sizes, NS, dict_buf, ZXC_DICT_SIZE_MAX);
        if (dsz <= 0) {
            printf("  [FAIL] train_dict: %lld\n", (long long)dsz);
            break;
        }
        const int hrc = zxc_dict_train_huf(samples, sizes, NS, dict_buf, (size_t)dsz, huf);
        if (hrc != ZXC_OK) {
            printf("  [FAIL] train_dict_huf: %s\n", zxc_error_name(hrc));
            break;
        }
        const size_t bound = zxc_dict_save_bound((size_t)dsz);
        zxd = (uint8_t*)malloc(bound);
        const int64_t zsz = zxc_dict_save(dict_buf, (size_t)dsz, huf, zxd, bound);
        if (zsz <= 0) {
            printf("  [FAIL] dict_save: %lld\n", (long long)zsz);
            break;
        }

        /* One-call creator must produce byte-identical .zxd output (the
         * trainers are deterministic). */
        const size_t one_bound = zxc_dict_save_bound(ZXC_DICT_SIZE_MAX);
        zxd_one = (uint8_t*)test_malloc(one_bound);
        const int64_t one_sz = zxc_dict_train(samples, sizes, NS, zxd_one, one_bound);
        if (one_sz != zsz || memcmp(zxd_one, zxd, (size_t)zsz) != 0) {
            printf("  [FAIL] zxc_dict_train (%lld B) != 3-step pipeline (%lld B)\n",
                   (long long)one_sz, (long long)zsz);
            break;
        }

        /* Folded load yields content + table + id in one call; the table must
         * match both the trained bytes and the standalone accessor. */
        const void* content = NULL;
        size_t csz = 0;
        const void* table = NULL;
        uint32_t id = 0;
        if (zxc_dict_load(zxd, (size_t)zsz, &content, &csz, &table, &id) != ZXC_OK ||
            csz != (size_t)dsz || memcmp(content, dict_buf, csz) != 0) {
            printf("  [FAIL] load of table-carrying .zxd\n");
            break;
        }
        if (!table || table != zxc_dict_huf(zxd, (size_t)zsz) ||
            memcmp(table, huf, ZXC_HUF_TABLE_SIZE) != 0) {
            printf("  [FAIL] dict_load table out-param / zxc_dict_huf mismatch\n");
            break;
        }
        /* The id must bind the table: different from the content-only id. */
        if (id == zxc_dict_compute_id(dict_buf, (size_t)dsz, NULL)) {
            printf("  [FAIL] dict_id does not cover the table\n");
            break;
        }
        /* The format requires the table: NULL lengths must be refused. */
        uint8_t* zxd2 = (uint8_t*)malloc(bound);
        const int64_t z2 = zxc_dict_save(dict_buf, (size_t)dsz, NULL, zxd2, bound);
        free(zxd2);
        if (z2 != ZXC_ERROR_NULL_INPUT) {
            printf("  [FAIL] table-less save accepted: %lld\n", (long long)z2);
            break;
        }

        /* Corrupting the stored table must break the covering id. */
        zxd[zsz - 1] ^= 0xA5;
        if (zxc_dict_load(zxd, (size_t)zsz, &content, &csz, NULL, &id) != ZXC_ERROR_BAD_CHECKSUM) {
            printf("  [FAIL] corrupted table not rejected\n");
            break;
        }
        ok = 1;
    } while (0);

    free(zxd);
    free(zxd_one);
    free(dict_buf);
    for (int i = 0; i < NS; i++) free(bufs[i]);
    if (!ok) return 0;
    printf("PASS\n\n");
    return 1;
}

int test_dict_huf_table_roundtrip(void) {
    printf("=== TEST: Dict - shared-table compression roundtrip + id binding ===\n");

    enum { NS = 6, SCAP = 16384, HCAP = 32768 };
    uint8_t* bufs[NS];
    const void* samples[NS];
    size_t sizes[NS];
    for (int i = 0; i < NS; i++) {
        bufs[i] = (uint8_t*)test_malloc(SCAP);
        sizes[i] = gen_structured_sample(bufs[i], SCAP, 0x2000U + (uint32_t)i);
        samples[i] = bufs[i];
    }
    uint8_t* heldout = (uint8_t*)test_malloc(HCAP);
    const size_t hsz = gen_structured_sample(heldout, HCAP, 0xBEEFU);

    int ok = 0;
    uint8_t dict_buf[8192];
    uint8_t huf[ZXC_HUF_TABLE_SIZE];
    uint8_t *c1 = NULL, *c2 = NULL, *out = NULL;
    do {
        const int64_t dsz = zxc_dict_train_content(samples, sizes, NS, dict_buf, sizeof(dict_buf));
        if (dsz <= 0 ||
            zxc_dict_train_huf(samples, sizes, NS, dict_buf, (size_t)dsz, huf) != ZXC_OK) {
            printf("  [FAIL] training\n");
            break;
        }

        const size_t cap = zxc_compress_bound(hsz);
        c1 = (uint8_t*)malloc(cap);
        c2 = (uint8_t*)malloc(cap);
        out = (uint8_t*)malloc(hsz + 64);

        const int64_t s1 =
            ctx_compress(6, 4096, 0, 0, dict_buf, (size_t)dsz, NULL, heldout, hsz, c1, cap);
        const int64_t s2 =
            ctx_compress(6, 4096, 0, 0, dict_buf, (size_t)dsz, huf, heldout, hsz, c2, cap);
        if (s1 <= 0 || s2 <= 0) {
            printf("  [FAIL] compress: %lld / %lld\n", (long long)s1, (long long)s2);
            break;
        }
        /* Exact size accounting makes the shared table a strict improvement
         * on this skewed corpus; never larger by construction. */
        if (s2 > s1) {
            printf("  [FAIL] shared table grew the archive: %lld > %lld\n", (long long)s2,
                   (long long)s1);
            break;
        }

        const int64_t r2 =
            ctx_decompress(0, dict_buf, (size_t)dsz, huf, c2, (size_t)s2, out, hsz + 64);
        if (r2 != (int64_t)hsz || memcmp(out, heldout, hsz) != 0) {
            printf("  [FAIL] roundtrip with table: %lld\n", (long long)r2);
            break;
        }

        /* id binding, both directions: table archive without the table, and
         * table-less archive with it, must both be rejected as MISMATCH. */
        if (ctx_decompress(0, dict_buf, (size_t)dsz, NULL, c2, (size_t)s2, out, hsz + 64) !=
            ZXC_ERROR_DICT_MISMATCH) {
            printf("  [FAIL] table archive accepted without table\n");
            break;
        }
        if (ctx_decompress(0, dict_buf, (size_t)dsz, huf, c1, (size_t)s1, out, hsz + 64) !=
            ZXC_ERROR_DICT_MISMATCH) {
            printf("  [FAIL] table-less archive accepted with table\n");
            break;
        }
        ok = 1;
    } while (0);

    free(c1);
    free(c2);
    free(out);
    free(heldout);
    for (int i = 0; i < NS; i++) free(bufs[i]);
    if (!ok) return 0;
    printf("PASS\n\n");
    return 1;
}

/* A degenerate training corpus (a single repeated byte, a zero-filled region)
 * is matched in full against the trained dict, so there are no post-LZ literals
 * to histogram. Training must emit a legitimately empty (all-zero) shared table
 * rather than failing, and that .zxd must remain usable for a compress/
 * decompress roundtrip (the empty table is treated as "no shared table"). */
int test_dict_huf_degenerate_corpus(void) {
    printf("=== TEST: Dict - degenerate corpus -> empty shared table ===\n");

    enum { SAMPLE_SIZE = 4096 };
    const uint8_t fills[2] = {(uint8_t)'A', 0x00};

    uint8_t* sample = (uint8_t*)malloc(SAMPLE_SIZE);
    uint8_t* comp = NULL;
    uint8_t* out = NULL;
    int ok = 1;

    for (size_t f = 0; f < sizeof(fills) && ok; f++) {
        memset(sample, fills[f], SAMPLE_SIZE);
        const void* samples[1] = {sample};
        const size_t sizes[1] = {SAMPLE_SIZE};

        uint8_t dict_buf[8192];
        uint8_t huf[ZXC_HUF_TABLE_SIZE];

        ok = 0;
        do {
            const int64_t dsz =
                zxc_dict_train_content(samples, sizes, 1, dict_buf, sizeof(dict_buf));
            if (dsz <= 0) {
                printf("  [FAIL] fill 0x%02X: train_dict: %lld\n", fills[f], (long long)dsz);
                break;
            }
            /* Previously returned ZXC_ERROR_CORRUPT_DATA on an empty histogram. */
            const int hrc = zxc_dict_train_huf(samples, sizes, 1, dict_buf, (size_t)dsz, huf);
            if (hrc != ZXC_OK) {
                printf("  [FAIL] fill 0x%02X: train_dict_huf on empty histogram: %s\n", fills[f],
                       zxc_error_name(hrc));
                break;
            }
            /* It must be the empty (all-zero) table, not a built code. */
            int empty = 1;
            for (int i = 0; i < ZXC_HUF_TABLE_SIZE; i++) {
                if (huf[i]) {
                    empty = 0;
                    break;
                }
            }
            if (!empty) {
                printf("  [FAIL] fill 0x%02X: expected an all-zero shared table\n", fills[f]);
                break;
            }

            /* The empty-table .zxd must serialize and load cleanly. */
            const size_t bound = zxc_dict_save_bound((size_t)dsz);
            uint8_t* zxd = (uint8_t*)malloc(bound);
            const int64_t zsz = zxc_dict_save(dict_buf, (size_t)dsz, huf, zxd, bound);
            const void* content = NULL;
            size_t csz = 0;
            const void* table = NULL;
            uint32_t id = 0;
            const int lrc =
                (zsz > 0) ? zxc_dict_load(zxd, (size_t)zsz, &content, &csz, &table, &id) : (int)zsz;
            free(zxd);
            if (zsz <= 0 || lrc != ZXC_OK) {
                printf("  [FAIL] fill 0x%02X: empty-table .zxd save=%lld load=%d\n", fills[f],
                       (long long)zsz, lrc);
                break;
            }

            /* Volet 2: the empty table must be usable end-to-end. */
            const size_t cap = zxc_compress_bound(SAMPLE_SIZE);
            comp = (uint8_t*)malloc(cap);
            out = (uint8_t*)malloc(SAMPLE_SIZE + 64);
            const int64_t csize = ctx_compress(6, 4096, 0, 0, dict_buf, (size_t)dsz, huf, sample,
                                               SAMPLE_SIZE, comp, cap);
            if (csize <= 0) {
                printf("  [FAIL] fill 0x%02X: compress with empty-table dict: %lld\n", fills[f],
                       (long long)csize);
                break;
            }
            const int64_t dsize = ctx_decompress(0, dict_buf, (size_t)dsz, huf, comp, (size_t)csize,
                                                 out, SAMPLE_SIZE + 64);
            if (dsize != (int64_t)SAMPLE_SIZE || memcmp(out, sample, SAMPLE_SIZE) != 0) {
                printf("  [FAIL] fill 0x%02X: roundtrip with empty-table dict: %lld\n", fills[f],
                       (long long)dsize);
                break;
            }
            ok = 1;
        } while (0);

        free(comp);
        comp = NULL;
        free(out);
        out = NULL;
    }

    free(sample);
    if (!ok) return 0;
    printf("PASS\n\n");
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Reusable / static decompression contexts with a dictionary                 */
/* ------------------------------------------------------------------------- */

static const uint8_t k_dctx_dict[] =
    "The quick brown fox jumps over the lazy dog. "
    "Lorem ipsum dolor sit amet, consectetur adipiscing elit. "
    "Pack my box with five dozen liquor jugs. "
    "How vexingly quick daft zebras jump!";

/* Compresses @p src at @p level with an optional (dict, table), checksums on;
 * <= 0 on failure. */
static int64_t dctx_make_archive(int level, size_t block_size, const uint8_t* src, size_t n,
                                 const uint8_t* dict, size_t dict_size, const uint8_t* huf,
                                 uint8_t* out, size_t cap) {
    return ctx_compress(level, block_size, 1, 0, dict, dict_size, huf, src, n, out, cap);
}

typedef struct {
    const char* label;
    const uint8_t* arc;
    int64_t n;
    const uint8_t* dict; /* attached before the decode; NULL detaches */
    size_t dict_size;
    const uint8_t* huf;
    int64_t want; /* decompressed size, or the expected error, from the setter or the decode */
} dctx_step_t;

static int dctx_run_steps(zxc_dctx* dctx, const dctx_step_t* steps, size_t n_steps,
                          const uint8_t* src, size_t src_size, uint8_t* dec) {
    for (size_t i = 0; i < n_steps; i++) {
        memset(dec, 0, src_size);
        int64_t got = zxc_dctx_set_dict(dctx, steps[i].dict, steps[i].dict_size, steps[i].huf);
        if (got == ZXC_OK)
            got = zxc_decompress_dctx(dctx, steps[i].arc, (size_t)steps[i].n, dec, src_size);
        if (got != steps[i].want || (got > 0 && memcmp(dec, src, src_size) != 0)) {
            printf("  [FAIL] %s: got %lld, expected %lld\n", steps[i].label, (long long)got,
                   (long long)steps[i].want);
            return 0;
        }
        printf("  [PASS] %s\n", steps[i].label);
    }
    return 1;
}

int test_dict_dctx_roundtrip(void) {
    printf("=== TEST: Dict - reusable dctx honours the dictionary ===\n");
    const size_t dict_size = sizeof(k_dctx_dict) - 1;
    const size_t src_size = 4096;
    uint8_t* src = (uint8_t*)malloc(src_size);
    gen_dict_friendly_data(src, src_size, k_dctx_dict, dict_size);
    uint8_t huf[ZXC_HUF_TABLE_SIZE];
    build_test_huf_lengths(k_dctx_dict, dict_size, huf);

    const size_t cap = zxc_compress_bound(src_size);
    uint8_t* a3 = (uint8_t*)malloc(cap);
    uint8_t* a7 = (uint8_t*)malloc(cap);
    uint8_t* a0 = (uint8_t*)malloc(cap);
    uint8_t* dec = (uint8_t*)malloc(src_size);
    const int64_t n3 =
        dctx_make_archive(3, 0, src, src_size, k_dctx_dict, dict_size, NULL, a3, cap);
    const int64_t n7 = dctx_make_archive(7, 0, src, src_size, k_dctx_dict, dict_size, huf, a7, cap);
    const int64_t n0 = dctx_make_archive(3, 0, src, src_size, NULL, 0, NULL, a0, cap);
    zxc_dctx* dctx = zxc_create_dctx();
    int ok =
        n3 > 0 && n7 > 0 && n0 > 0 && dctx && zxc_dctx_set_param(dctx, ZXC_D_CHECKSUM, 1) == ZXC_OK;
    if (!ok)
        printf("  [FAIL] setup: %lld %lld %lld\n", (long long)n3, (long long)n7, (long long)n0);

    uint8_t wrong[sizeof(k_dctx_dict)];
    memcpy(wrong, k_dctx_dict, sizeof(wrong));
    wrong[10] ^= 0x55;

    const uint8_t* const right = k_dctx_dict;
    const int64_t full = (int64_t)src_size;

    const dctx_step_t steps[] = {
        {"L3, no dict -> DICT_REQUIRED", a3, n3, NULL, 0, NULL, ZXC_ERROR_DICT_REQUIRED},
        {"L3, wrong dict -> DICT_MISMATCH", a3, n3, wrong, dict_size, NULL,
         ZXC_ERROR_DICT_MISMATCH},
        {"L3, right dict", a3, n3, right, dict_size, NULL, full},
        {"L7 + table, right dict (tree attach)", a7, n7, right, dict_size, huf, full},
        {"L7 + table again (cached tree)", a7, n7, right, dict_size, huf, full},
        {"L7 + table, table omitted -> DICT_MISMATCH", a7, n7, right, dict_size, NULL,
         ZXC_ERROR_DICT_MISMATCH},
        {"plain archive, dict detached (dict -> none re-init)", a0, n0, NULL, 0, NULL, full},
        {"L3, right dict again (none -> dict re-init)", a3, n3, right, dict_size, NULL, full},
    };
    if (ok) ok = dctx_run_steps(dctx, steps, sizeof(steps) / sizeof(steps[0]), src, src_size, dec);

    zxc_free_dctx(dctx);
    free(src);
    free(a3);
    free(a7);
    free(a0);
    free(dec);
    if (ok) printf("PASS\n\n");
    return ok;
}

// A dictionary whose id is 0 is an ordinary one: the header flag tells it is needed.
int test_dict_id_zero(void) {
    printf("=== TEST: Dict - id 0 is a valid dictionary id ===\n");

    // Found by search: both hash to 0, the second with this table.
    static const char k_zero[] = "zxc-dict-id-zero-182690797";
    static const char k_zero_huf[] = "zxc-dict-id-zero-3707268039";
    const uint8_t* const dict = (const uint8_t*)k_zero;
    const size_t nz = sizeof(k_zero) - 1;
    const size_t nh = sizeof(k_zero_huf) - 1;
    uint8_t huf[ZXC_HUF_TABLE_SIZE];
    memset(huf, 0x88, sizeof(huf));
    if (zxc_dict_compute_id(k_zero, nz, NULL) != 0 ||
        zxc_dict_compute_id(k_zero_huf, nh, huf) != 0) {
        printf("  [FAIL] test vectors no longer hash to 0\n");
        return 0;
    }

    uint8_t src[2048];
    gen_dict_friendly_data(src, sizeof(src), dict, nz);
    uint8_t wrong[sizeof(k_zero)];
    memcpy(wrong, k_zero, sizeof(wrong));
    wrong[3] ^= 0x55;
    uint8_t comp[4096];
    uint8_t dec[sizeof(src)];
    const int64_t full = (int64_t)sizeof(src);
    int ok = 1;

    // Header queries: only the flag tells ID 0 from none.
    const int64_t n = dctx_make_archive(3, 0, src, sizeof(src), dict, nz, NULL, comp, sizeof(comp));
    uint8_t plain[4096];
    const int64_t np =
        dctx_make_archive(3, 0, src, sizeof(src), NULL, 0, NULL, plain, sizeof(plain));
    uint8_t bad[ZXC_FILE_HEADER_SIZE];
    memcpy(bad, comp, sizeof(bad));
    bad[14] ^= 1;  // header checksum
    const int q_dict = n > 0 ? zxc_requires_dict(comp, ZXC_FILE_HEADER_SIZE) : -1;
    const int q_plain = np > 0 ? zxc_requires_dict(plain, (size_t)np) : -1;
    if (n <= 0 || np <= 0 || q_dict != 1 || zxc_get_dict_id(comp, (size_t)n) != 0 || q_plain != 0 ||
        zxc_requires_dict(NULL, 16) != ZXC_ERROR_NULL_INPUT ||
        zxc_requires_dict(comp, ZXC_FILE_HEADER_SIZE - 1) != ZXC_ERROR_SRC_TOO_SMALL ||
        zxc_requires_dict(bad, sizeof(bad)) != ZXC_ERROR_BAD_HEADER) {
        printf("  [FAIL] header query: sizes %lld/%lld, dict %d, plain %d\n", (long long)n,
               (long long)np, q_dict, q_plain);
        ok = 0;
    } else {
        zxc_dctx* dctx = zxc_create_dctx();
        const dctx_step_t steps[] = {
            {"no dict -> DICT_REQUIRED", comp, n, NULL, 0, NULL, ZXC_ERROR_DICT_REQUIRED},
            {"wrong dict -> DICT_MISMATCH", comp, n, wrong, nz, NULL, ZXC_ERROR_DICT_MISMATCH},
            {"right dict", comp, n, dict, nz, NULL, full},
        };
        if (!dctx ||
            !dctx_run_steps(dctx, steps, sizeof(steps) / sizeof(steps[0]), src, sizeof(src), dec))
            ok = 0;
        zxc_free_dctx(dctx);

        // A static context has no room for a dictionary, ID 0 included.
        zxc_frame_info_t fi;
        const int fr = zxc_get_frame_info(comp, (size_t)n, &fi, sizeof(fi));
        const size_t ws_sz = fr == ZXC_OK ? zxc_static_dctx_workspace_size(fi.block_size) : 0;
        void* ws = ws_sz ? malloc(ws_sz) : NULL;
        zxc_dctx* sd = ws ? zxc_init_static_dctx(ws, ws_sz, fi.block_size) : NULL;
        const int64_t rsd = sd ? zxc_decompress_dctx(sd, comp, (size_t)n, dec, sizeof(dec)) : -1;
        if (rsd != ZXC_ERROR_DICT_UNSUPPORTED) {
            printf("  [FAIL] static dctx: %lld\n", (long long)rsd);
            ok = 0;
        }
        free(ws);

        // Push streams take no dictionary: the flag alone refuses the archive.
        int64_t rp = ZXC_ERROR_MEMORY;
        zxc_dstream* const ds = zxc_dstream_create(NULL);
        if (ds) {
            zxc_inbuf_t in = {comp, (size_t)n, 0};
            zxc_outbuf_t ob = {dec, sizeof(dec), 0};
            rp = zxc_dstream_decompress(ds, &ob, &in);
            zxc_dstream_free(ds);
        }
        if (rp != ZXC_ERROR_DICT_REQUIRED) {
            printf("  [FAIL] push stream: %lld\n", (long long)rp);
            ok = 0;
        }
    }

    // FILE* API: the stream writer flags the dictionary, the reader requires it.
    FILE* f_src = test_tmpfile();
    FILE* f_comp = test_tmpfile();
    FILE* f_dec = test_tmpfile();
    fwrite(src, 1, sizeof(src), f_src);
    fseek(f_src, 0, SEEK_SET);
    zxc_cctx* cctx = zxc_create_cctx();
    int64_t cs = cctx ? zxc_cctx_set_dict(cctx, dict, nz, NULL) : -1;
    if (cs == ZXC_OK) cs = zxc_stream_compress(f_src, f_comp, cctx);
    zxc_free_cctx(cctx);
    uint8_t h[ZXC_FILE_HEADER_SIZE];
    const int got_h =
        cs > 0 && fseek(f_comp, 0, SEEK_SET) == 0 && fread(h, 1, sizeof(h), f_comp) == sizeof(h);
    int64_t r_none = -1;
    int64_t r_dict = -1;
    zxc_dctx* sdctx = zxc_create_dctx();
    if (got_h && sdctx && fseek(f_comp, 0, SEEK_SET) == 0)
        r_none = zxc_stream_decompress(f_comp, f_dec, sdctx);
    if (got_h && sdctx && zxc_dctx_set_dict(sdctx, dict, nz, NULL) == ZXC_OK &&
        fseek(f_comp, 0, SEEK_SET) == 0 && fseek(f_dec, 0, SEEK_SET) == 0)
        r_dict = zxc_stream_decompress(f_comp, f_dec, sdctx);
    zxc_free_dctx(sdctx);
    const int same = r_dict == full && fseek(f_dec, 0, SEEK_SET) == 0 &&
                     fread(dec, 1, sizeof(dec), f_dec) == sizeof(dec) &&
                     memcmp(src, dec, sizeof(src)) == 0;
    if (!got_h || zxc_requires_dict(h, sizeof(h)) != 1 || r_none != ZXC_ERROR_DICT_REQUIRED ||
        !same) {
        printf("  [FAIL] FILE*: compress %lld, no dict %lld, dict %lld\n", (long long)cs,
               (long long)r_none, (long long)r_dict);
        ok = 0;
    }
    fclose(f_src);
    fclose(f_comp);
    fclose(f_dec);

    // Seekable API.
    const int64_t ns =
        ctx_compress(3, 0, 1, 1, dict, nz, NULL, src, sizeof(src), comp, sizeof(comp));
    zxc_seekable* s = ns > 0 ? zxc_seekable_open(comp, (size_t)ns) : NULL;
    if (!s) {
        printf("  [FAIL] seekable open: size %lld\n", (long long)ns);
        ok = 0;
    } else {
        const int64_t r0 = zxc_seekable_decompress_range(s, dec, sizeof(dec), 0, sizeof(src));
        const int rw = zxc_seekable_set_dict(s, wrong, nz, NULL);
        const int rs = zxc_seekable_set_dict(s, dict, nz, NULL);
        const int64_t r1 = zxc_seekable_decompress_range(s, dec, sizeof(dec), 0, sizeof(src));
        if (r0 != ZXC_ERROR_DICT_REQUIRED || rw != ZXC_ERROR_DICT_MISMATCH || rs != ZXC_OK ||
            r1 != full || memcmp(src, dec, sizeof(src)) != 0) {
            printf("  [FAIL] seekable: no dict %lld, wrong %d, set %d, range %lld\n", (long long)r0,
                   rw, rs, (long long)r1);
            ok = 0;
        }
        zxc_seekable_free(s);
    }

    // .zxd round trip.
    uint8_t zxd[ZXC_DICT_HEADER_SIZE + sizeof(k_zero_huf) + ZXC_HUF_TABLE_SIZE];
    const int64_t written = zxc_dict_save(k_zero_huf, nh, huf, zxd, sizeof(zxd));
    const void* content = NULL;
    size_t content_size = 0;
    uint32_t id = 1;
    if (written <= 0 ||
        zxc_dict_load(zxd, (size_t)written, &content, &content_size, NULL, &id) != ZXC_OK ||
        id != 0 || content_size != nh) {
        printf("  [FAIL] .zxd round trip: written %lld, id %u\n", (long long)written, id);
        ok = 0;
    }

    if (!ok) return 0;
    printf("PASS\n\n");
    return 1;
}

int test_dict_static_dctx_rejected(void) {
    printf("=== TEST: Dict - static dctx rejects dictionaries explicitly ===\n");
    const size_t dict_size = sizeof(k_dctx_dict) - 1;
    const size_t block_size = ZXC_BLOCK_SIZE_MIN;
    const size_t src_size = block_size;
    uint8_t* src = (uint8_t*)malloc(src_size);
    gen_dict_friendly_data(src, src_size, k_dctx_dict, dict_size);

    const size_t cap = zxc_compress_bound(src_size);
    uint8_t* a3 = (uint8_t*)malloc(cap);
    uint8_t* a0 = (uint8_t*)malloc(cap);
    uint8_t* dec = (uint8_t*)malloc(src_size);
    const int64_t n3 =
        dctx_make_archive(3, block_size, src, src_size, k_dctx_dict, dict_size, NULL, a3, cap);
    const int64_t n0 = dctx_make_archive(3, block_size, src, src_size, NULL, 0, NULL, a0, cap);

    const size_t ws_sz = zxc_static_dctx_workspace_size(block_size);
    void* ws = malloc(ws_sz);
    zxc_dctx* dctx = ws ? zxc_init_static_dctx(ws, ws_sz, block_size) : NULL;
    int ok = n3 > 0 && n0 > 0 && dctx && zxc_dctx_set_param(dctx, ZXC_D_CHECKSUM, 1) == ZXC_OK;
    if (!ok) printf("  [FAIL] setup: %lld %lld ws=%zu\n", (long long)n3, (long long)n0, ws_sz);

    /* The setter refuses any dictionary; the decode refuses a dictionary-bound archive. */
    const dctx_step_t steps[] = {
        {"right dict -> set_dict DICT_UNSUPPORTED", a3, n3, k_dctx_dict, dict_size, NULL,
         ZXC_ERROR_DICT_UNSUPPORTED},
        {"dict archive, no dict -> DICT_UNSUPPORTED", a3, n3, NULL, 0, NULL,
         ZXC_ERROR_DICT_UNSUPPORTED},
        {"plain archive, no dict -> OK", a0, n0, NULL, 0, NULL, (int64_t)src_size},
    };
    if (ok) ok = dctx_run_steps(dctx, steps, sizeof(steps) / sizeof(steps[0]), src, src_size, dec);

    zxc_free_dctx(dctx); /* no-op for a static context */
    free(ws);
    free(src);
    free(a3);
    free(a0);
    free(dec);
    if (ok) printf("PASS\n\n");
    return ok;
}

int test_dict_cctx_roundtrip(void) {
    printf("=== TEST: Dict - reusable cctx honours the dictionary ===\n");
    const size_t dict_size = sizeof(k_dctx_dict) - 1;
    const size_t src_size = 4096;
    uint8_t* src = (uint8_t*)malloc(src_size);
    gen_dict_friendly_data(src, src_size, k_dctx_dict, dict_size);
    uint8_t huf[ZXC_HUF_TABLE_SIZE];
    build_test_huf_lengths(k_dctx_dict, dict_size, huf);
    const size_t cap = zxc_compress_bound(src_size);
    uint8_t* comp = (uint8_t*)malloc(cap);
    uint8_t* dec = (uint8_t*)malloc(src_size);
    zxc_cctx* cctx = zxc_create_cctx();
    int ok = 0;

    /* Each step: set the level and the (dict, table) on the cctx, compress,
     * check the header id, then decode through a fresh context with the same
     * (dict, table) and expect the source back. */
    const struct {
        const char* label;
        int level;
        const uint8_t* dict; /* NULL detaches */
        const uint8_t* huf;
        uint32_t want_id;
    } steps[] = {
        {"L3 + dict", 3, k_dctx_dict, NULL, zxc_dict_compute_id(k_dctx_dict, dict_size, NULL)},
        {"L7 + dict + table (tree attach)", 7, k_dctx_dict, huf,
         zxc_dict_compute_id(k_dctx_dict, dict_size, huf)},
        {"L7 + dict + table again (cached tree)", 7, k_dctx_dict, huf,
         zxc_dict_compute_id(k_dctx_dict, dict_size, huf)},
        {"dict detached: plain archive", 3, NULL, NULL, 0},
        {"L3 + dict again (re-carve)", 3, k_dctx_dict, NULL,
         zxc_dict_compute_id(k_dctx_dict, dict_size, NULL)},
    };
    do {
        if (!cctx) {
            printf("  [FAIL] zxc_create_cctx\n");
            break;
        }
        int bad = 0;
        for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]) && !bad; i++) {
            const size_t dsz = steps[i].dict ? dict_size : 0;
            int64_t cs = zxc_cctx_set_param(cctx, ZXC_C_LEVEL, steps[i].level);
            if (cs == ZXC_OK) cs = zxc_cctx_set_dict(cctx, steps[i].dict, dsz, steps[i].huf);
            if (cs == ZXC_OK) cs = zxc_compress_cctx(cctx, src, src_size, comp, cap);
            const uint32_t id = cs > 0 ? zxc_get_dict_id(comp, (size_t)cs) : 0;
            memset(dec, 0, src_size);
            const int64_t r = cs > 0 ? ctx_decompress(0, steps[i].dict, dsz, steps[i].huf, comp,
                                                      (size_t)cs, dec, src_size)
                                     : -1;
            if (cs <= 0 || id != steps[i].want_id || r != (int64_t)src_size ||
                memcmp(dec, src, src_size) != 0) {
                printf("  [FAIL] %s: cs=%lld id=%08X want=%08X r=%lld\n", steps[i].label,
                       (long long)cs, id, steps[i].want_id, (long long)r);
                bad = 1;
                break;
            }
            printf("  [PASS] %s\n", steps[i].label);
        }
        if (bad) break;
        /* Dictionary archives refuse a dictionary-less decode: the id is real. */
        int64_t cs = zxc_cctx_set_param(cctx, ZXC_C_LEVEL, 3);
        if (cs == ZXC_OK) cs = zxc_cctx_set_dict(cctx, k_dctx_dict, dict_size, NULL);
        if (cs == ZXC_OK) cs = zxc_compress_cctx(cctx, src, src_size, comp, cap);
        if (cs <= 0 || zxc_decompress(comp, (size_t)cs, dec, src_size) != ZXC_ERROR_DICT_REQUIRED) {
            printf("  [FAIL] cctx dict archive decoded without a dictionary\n");
            break;
        }
        printf("  [PASS] cctx dict archive -> DICT_REQUIRED without the dictionary\n");

        /* Static cctx rejects dictionaries explicitly, at the setter; it still compresses. */
        const size_t ws_sz = zxc_static_cctx_workspace_size(ZXC_BLOCK_SIZE_MIN, 3);
        void* ws = malloc(ws_sz);
        zxc_cctx* sc = ws ? zxc_init_static_cctx(ws, ws_sz, ZXC_BLOCK_SIZE_MIN, 3) : NULL;
        const int64_t r1 = sc ? zxc_cctx_set_dict(sc, k_dctx_dict, dict_size, NULL) : -1;
        const int64_t r2 = sc ? zxc_compress_cctx(sc, src, src_size, comp, cap) : -1;
        free(ws);
        if (r1 != ZXC_ERROR_DICT_UNSUPPORTED || r2 <= 0) {
            printf("  [FAIL] static cctx: set_dict -> %lld, plain -> %lld\n", (long long)r1,
                   (long long)r2);
            break;
        }
        printf("  [PASS] static cctx: set_dict -> DICT_UNSUPPORTED, plain -> OK\n");
        ok = 1;
    } while (0);

    zxc_free_cctx(cctx);
    free(src);
    free(comp);
    free(dec);
    if (ok) printf("PASS\n\n");
    return ok;
}

/* A block_size switch can round [dict | block] back to the size a context was
 * carved for without a prefix: the block API must re-carve, not copy into NULL. */
int test_dict_block_cctx_dict_reinit(void) {
    printf("=== TEST: Dict - block cctx re-carves when a dictionary arrives ===\n");
    const size_t dict_size = sizeof(k_dctx_dict) - 1;
    const size_t n = 3000;
    uint8_t* src = (uint8_t*)malloc(n);
    gen_dict_friendly_data(src, n, k_dctx_dict, dict_size);
    const size_t cap = zxc_compress_block_bound(n);
    uint8_t* comp = (uint8_t*)malloc(cap);
    uint8_t* out = (uint8_t*)malloc(n + ZXC_DECOMPRESS_TAIL_PAD);
    zxc_cctx* cctx = zxc_create_cctx();
    zxc_dctx* dctx = zxc_create_dctx();
    int ok = 0;
    do {
        if (!cctx || !dctx) {
            printf("  [FAIL] context allocation\n");
            break;
        }
        /* 8192 without a dictionary, then ceil(dict + 4096) == 8192 with one. */
        int64_t c1 = zxc_cctx_set_param(cctx, ZXC_C_LEVEL, 3);
        if (c1 == ZXC_OK) c1 = zxc_cctx_set_param(cctx, ZXC_C_BLOCK_SIZE, 2 * ZXC_BLOCK_SIZE_MIN);
        if (c1 == ZXC_OK) c1 = zxc_compress_block(cctx, src, n, comp, cap);
        int64_t c2 = zxc_cctx_set_param(cctx, ZXC_C_BLOCK_SIZE, ZXC_BLOCK_SIZE_MIN);
        if (c2 == ZXC_OK) c2 = zxc_cctx_set_dict(cctx, k_dctx_dict, dict_size, NULL);
        if (c2 == ZXC_OK) c2 = zxc_compress_block(cctx, src, n, comp, cap);
        int64_t r = zxc_dctx_set_dict(dctx, k_dctx_dict, dict_size, NULL);
        if (r == ZXC_OK)
            r = c2 > 0
                    ? zxc_decompress_block(dctx, comp, (size_t)c2, out, n + ZXC_DECOMPRESS_TAIL_PAD)
                    : -1;
        if (c1 <= 0 || c2 <= 0 || r != (int64_t)n || memcmp(out, src, n) != 0) {
            printf("  [FAIL] %lld, %lld, roundtrip %lld\n", (long long)c1, (long long)c2,
                   (long long)r);
            break;
        }
        printf("  [PASS] no-dict at 8K then dict at 4K: %lld -> %lld bytes\n", (long long)c1,
               (long long)c2);
        ok = 1;
    } while (0);
    zxc_free_cctx(cctx);
    zxc_free_dctx(dctx);
    free(src);
    free(comp);
    free(out);
    if (ok) printf("PASS\n\n");
    return ok;
}

/* Distinct per seed: runs copied from @p dict, repeats within the block and
 * random bytes, so matches reach into both the dictionary and the block. */
static void gen_mixed_block(uint8_t* buf, size_t size, const uint8_t* dict, size_t dict_size,
                            uint32_t seed) {
    uint32_t st = seed * 2654435761U + 1U;
    size_t i = 0;
    while (i < size) {
        st = st * 1103515245U + 12345U;
        const uint32_t r = st >> 8;
        size_t len = 6 + (r % 35);
        if (len > size - i) len = size - i;
        if (dict && r % 3 == 0) {
            const size_t off = (r >> 6) % (dict_size - len);
            memcpy(buf + i, dict + off, len);
        } else if (i > 64 && r % 3 == 1) {
            const size_t back = 1 + (r >> 6) % i;
            for (size_t k = 0; k < len; k++) buf[i + k] = buf[i + k - back];
        } else {
            for (size_t k = 0; k < len; k++) {
                st = st * 1103515245U + 12345U;
                buf[i + k] = (uint8_t)(st >> 16);
            }
        }
        i += len;
    }
}

/* Compresses a sequence of blocks with one reused context and with a fresh
 * context per block; both must emit the same bytes. dict: 0 = none, 1 = A,
 * 2 = B. The tables are snapshot on the second block in a row with a
 * dictionary (and hash variant) and restored from the third: after a
 * dictionary-free block (steps 4, 10), at level 6 after a re-carve (step 13),
 * at levels 1-2 (steps 18-21), whose last seeded position hashes the block's
 * first byte. keep_dict: set the dictionary only when it changes (reuse by
 * generation, not by comparing bytes). */
static int seed_snapshot_case(const size_t dict_size, const int random_dict, const size_t BSZ,
                              const int keep_dict) {
    enum { NSTEPS = 24 };
    static const int k_dict[NSTEPS] = {1, 1, 1, 0, 1, 2, 2, 1, 1, 0, 1, 1,
                                       1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 2, 2};
    static const int k_level[NSTEPS] = {3, 3, 3, 3, 3, 3, 3, 3, 5, 5, 5, 6,
                                        6, 6, 3, 3, 1, 1, 1, 2, 2, 1, 1, 1};
    uint8_t* dicts[2] = {(uint8_t*)malloc(dict_size), (uint8_t*)malloc(dict_size)};
    uint8_t* src = (uint8_t*)malloc(BSZ);
    const size_t cap = zxc_compress_block_bound(BSZ);
    uint8_t* comp_reused = (uint8_t*)malloc(cap);
    uint8_t* comp_fresh = (uint8_t*)malloc(cap);
    uint8_t* out = (uint8_t*)malloc(BSZ);
    zxc_cctx* reused = zxc_create_cctx();
    zxc_dctx* dctx = zxc_create_dctx();
    int ok = 0;
    do {
        if (!dicts[0] || !dicts[1] || !src || !comp_reused || !comp_fresh || !out || !reused ||
            !dctx) {
            printf("  [FAIL] allocation\n");
            break;
        }
        if (random_dict) {
            gen_random_data(dicts[0], dict_size);
            gen_random_data(dicts[1], dict_size);
        } else {
            gen_lz_data(dicts[0], dict_size);
            gen_lz_data(dicts[1], dict_size);
        }
        for (size_t i = 0; i < dict_size; i++) dicts[1][i] ^= 0x5A;
        if (zxc_cctx_set_param(reused, ZXC_C_BLOCK_SIZE, (int64_t)BSZ) != ZXC_OK) {
            printf("  [FAIL] set block size\n");
            break;
        }
        int step;
        for (step = 0; step < NSTEPS; step++) {
            const uint8_t* dict = k_dict[step] ? dicts[k_dict[step] - 1] : NULL;
            const size_t dsz = dict ? dict_size : 0;
            const int set_dict = !keep_dict || step == 0 || k_dict[step] != k_dict[step - 1];
            gen_mixed_block(src, BSZ, dict, dict_size, (uint32_t)step + 1U);
            src[0] = (uint8_t)(step * 29 + 7);
            if (dict) {
                // Reference the last seeded position
                memcpy(src + 64, dict + dict_size - 5, 5);
                memcpy(src + 69, src, 3);
            }
            zxc_cctx* fresh = zxc_create_cctx();
            int rc = fresh ? ZXC_OK : ZXC_ERROR_MEMORY;
            if (rc == ZXC_OK) rc = zxc_cctx_set_param(reused, ZXC_C_LEVEL, k_level[step]);
            if (rc == ZXC_OK && set_dict) rc = zxc_cctx_set_dict(reused, dict, dsz, NULL);
            if (rc == ZXC_OK) rc = zxc_cctx_set_param(fresh, ZXC_C_LEVEL, k_level[step]);
            if (rc == ZXC_OK) rc = zxc_cctx_set_param(fresh, ZXC_C_BLOCK_SIZE, (int64_t)BSZ);
            if (rc == ZXC_OK) rc = zxc_cctx_set_dict(fresh, dict, dsz, NULL);
            const int64_t a =
                rc == ZXC_OK ? zxc_compress_block(reused, src, BSZ, comp_reused, cap) : rc;
            const int64_t b =
                rc == ZXC_OK ? zxc_compress_block(fresh, src, BSZ, comp_fresh, cap) : rc;
            zxc_free_cctx(fresh);
            int64_t r = set_dict ? zxc_dctx_set_dict(dctx, dict, dsz, NULL) : ZXC_OK;
            if (r == ZXC_OK && a > 0)
                r = zxc_decompress_block_safe(dctx, comp_reused, (size_t)a, out, BSZ);
            if (a <= 0 || a != b || memcmp(comp_reused, comp_fresh, (size_t)a) != 0 ||
                r != (int64_t)BSZ || memcmp(out, src, BSZ) != 0) {
                printf(
                    "  [FAIL] dict %zu B (%s%s), step %d (dict %d, level %d): reused %lld, "
                    "fresh %lld, roundtrip %lld\n",
                    dict_size, random_dict ? "random" : "text", keep_dict ? ", kept" : "", step,
                    k_dict[step], k_level[step], (long long)a, (long long)b, (long long)r);
                break;
            }
        }
        if (step < NSTEPS) break;
        printf("  [PASS] dict %zu B (%s%s): %d blocks match a fresh context byte for byte\n",
               dict_size, random_dict ? "random" : "text", keep_dict ? ", kept" : "", NSTEPS);
        ok = 1;
    } while (0);
    zxc_free_cctx(reused);
    zxc_free_dctx(dctx);
    free(dicts[0]);
    free(dicts[1]);
    free(src);
    free(comp_reused);
    free(comp_fresh);
    free(out);
    return ok;
}

/* Blocks sharing a dictionary restore the tables seeded for an earlier block
 * instead of re-seeding: the output must match a fresh context's. A small text
 * dictionary leaves few live slots (restored as a list), a random one many
 * (restored as a whole-table copy). */
int test_dict_block_seed_snapshot(void) {
    printf("=== TEST: Dict - block cctx reuses seeded tables, same output ===\n");
    int ok = 1;
    for (int keep_dict = 0; keep_dict <= 1; keep_dict++)
        ok = ok && seed_snapshot_case(4096, 0, 4096, keep_dict) &&
             seed_snapshot_case(16384, 1, 16384, keep_dict);
    if (ok) printf("PASS\n\n");
    return ok;
}

/* Levels 6-7 keep the dictionary's long chains between blocks and take each
 * block back out: blocks smaller and larger than the dictionary, one past the
 * 64 KiB window, one without it, another dictionary, must all match a fresh
 * context's. */
int test_dict_block_long_chain_snapshot(void) {
    printf("=== TEST: Dict - level 6-7 long chains kept across blocks, same output ===\n");
    enum { DSZ = 60000, NSTEPS = 14, MAXB = 70000 };
    static const size_t k_size[NSTEPS] = {16,   100, 9000, 2000, 70000, 300, 16,
                                          6000, 100, 4096, 100,  500,   40,  100};
    static const int k_dict[NSTEPS] = {1, 1, 1, 1, 1, 1, 0, 1, 1, 2, 2, 2, 1, 1};
    uint8_t* dict = (uint8_t*)malloc(2 * DSZ);
    uint8_t* src = (uint8_t*)malloc(MAXB);
    const size_t cap = zxc_compress_block_bound(MAXB);
    uint8_t* comp_reused = (uint8_t*)malloc(cap);
    uint8_t* comp_fresh = (uint8_t*)malloc(cap);
    uint8_t* out = (uint8_t*)malloc(MAXB);
    zxc_dctx* dctx = zxc_create_dctx();
    int ok = dict && src && comp_reused && comp_fresh && out && dctx;
    if (!ok) printf("  [FAIL] allocation\n");
    // Text: long chains. Random: 64 bytes at 100 and their first 40 at 2000, the
    // longer match reached through a link the 9000-byte block overwrites.
    for (int run = 0; ok && run < 4; run++) {
        const int level = 6 + (run & 1);
        if (run == 0) gen_lz_data(dict, DSZ);
        if (run == 2) {
            zxc_test_srand(0x10C4U);
            gen_random_data(dict, DSZ);
            memcpy(dict + 2000, dict + 100, 40);
        }
        for (size_t i = 0; i < DSZ; i++) dict[DSZ + i] = dict[i] ^ 0x5A;
        zxc_cctx* reused = zxc_create_cctx();
        ok = reused && zxc_cctx_set_param(reused, ZXC_C_LEVEL, level) == ZXC_OK;
        for (int step = 0; ok && step < NSTEPS; step++) {
            const size_t sz = k_size[step];
            const uint8_t* d = k_dict[step] ? dict + (size_t)(k_dict[step] - 1) * DSZ : NULL;
            const size_t dsz = d ? DSZ : 0;
            gen_mixed_block(src, sz, d ? d : dict, DSZ, (uint32_t)(level * NSTEPS + step + 1));
            if (d && sz >= 100) memcpy(src + 20, d + 100, 64);
            // A long dictionary match feeds the 32-byte chain.
            if (d && sz >= 1000) memcpy(src + sz / 2, d + 1000, 300);
            zxc_cctx* fresh = zxc_create_cctx();
            int rc = fresh ? ZXC_OK : ZXC_ERROR_MEMORY;
            if (rc == ZXC_OK) rc = zxc_cctx_set_dict(reused, d, dsz, NULL);
            if (rc == ZXC_OK) rc = zxc_cctx_set_param(fresh, ZXC_C_LEVEL, level);
            if (rc == ZXC_OK) rc = zxc_cctx_set_dict(fresh, d, dsz, NULL);
            const int64_t a =
                rc == ZXC_OK ? zxc_compress_block(reused, src, sz, comp_reused, cap) : rc;
            const int64_t b =
                rc == ZXC_OK ? zxc_compress_block(fresh, src, sz, comp_fresh, cap) : rc;
            zxc_free_cctx(fresh);
            int64_t r = zxc_dctx_set_dict(dctx, d, dsz, NULL);
            if (r == ZXC_OK && a > 0)
                r = zxc_decompress_block_safe(dctx, comp_reused, (size_t)a, out, sz);
            if (a <= 0 || a != b || memcmp(comp_reused, comp_fresh, (size_t)a) != 0 ||
                r != (int64_t)sz || memcmp(out, src, sz) != 0) {
                printf(
                    "  [FAIL] run %d, step %d (%zu B): reused %lld, fresh %lld, roundtrip %lld\n",
                    run, step, sz, (long long)a, (long long)b, (long long)r);
                ok = 0;
            }
        }
        zxc_free_cctx(reused);
        if (ok)
            printf("  [PASS] L%d, %s dictionary: %d blocks match a fresh context\n", level,
                   run < 2 ? "text" : "random", NSTEPS);
    }
    zxc_free_dctx(dctx);
    free(dict);
    free(src);
    free(comp_reused);
    free(comp_fresh);
    free(out);
    if (ok) printf("PASS\n\n");
    return ok;
}

/* A failed table attach must not leave the context believing it still holds
 * the previous table: the next call with that table has to rebuild its tree. */
int test_dict_ctx_table_cache_recovers(void) {
    printf("=== TEST: Dict - context table cache recovers after a bad table ===\n");
    enum { NS = 6, SCAP = 16384, HCAP = 16384 };
    uint8_t* bufs[NS];
    const void* samples[NS];
    size_t sizes[NS];
    for (int i = 0; i < NS; i++) {
        bufs[i] = (uint8_t*)test_malloc(SCAP);
        sizes[i] = gen_structured_sample(bufs[i], SCAP, 0x4000U + (uint32_t)i);
        samples[i] = bufs[i];
    }
    uint8_t* heldout = (uint8_t*)test_malloc(HCAP);
    const size_t hsz = gen_structured_sample(heldout, HCAP, 0xBADCU);
    uint8_t dict_buf[8192];
    uint8_t huf[ZXC_HUF_TABLE_SIZE];
    uint8_t bad[ZXC_HUF_TABLE_SIZE];
    memset(bad, 0x11, sizeof(bad)); /* every code one bit long: over-subscribed */
    const size_t cap = zxc_compress_bound(hsz);
    uint8_t* c1 = (uint8_t*)malloc(cap);
    uint8_t* c3 = (uint8_t*)malloc(cap);
    zxc_cctx* cctx = zxc_create_cctx();
    int ok = 0;
    do {
        const int64_t dsz = zxc_dict_train_content(samples, sizes, NS, dict_buf, sizeof(dict_buf));
        if (dsz <= 0 || !cctx ||
            zxc_dict_train_huf(samples, sizes, NS, dict_buf, (size_t)dsz, huf) != ZXC_OK ||
            zxc_cctx_set_param(cctx, ZXC_C_LEVEL, 6) != ZXC_OK ||
            zxc_cctx_set_param(cctx, ZXC_C_BLOCK_SIZE, 4096) != ZXC_OK) {
            printf("  [FAIL] setup\n");
            break;
        }
        /* The setter keeps the pointers; the table is validated when it is used. */
        int64_t n1 = zxc_cctx_set_dict(cctx, dict_buf, (size_t)dsz, huf);
        if (n1 == ZXC_OK) n1 = zxc_compress_cctx(cctx, heldout, hsz, c1, cap);
        int64_t n2 = zxc_cctx_set_dict(cctx, dict_buf, (size_t)dsz, bad);
        if (n2 == ZXC_OK) n2 = zxc_compress_cctx(cctx, heldout, hsz, c3, cap);
        int64_t n3 = zxc_cctx_set_dict(cctx, dict_buf, (size_t)dsz, huf);
        if (n3 == ZXC_OK) n3 = zxc_compress_cctx(cctx, heldout, hsz, c3, cap);
        if (n1 <= 0 || n2 != ZXC_ERROR_CORRUPT_DATA || n3 != n1 ||
            memcmp(c1, c3, (size_t)n1) != 0) {
            printf("  [FAIL] %lld, %lld, %lld (archives %s)\n", (long long)n1, (long long)n2,
                   (long long)n3, n3 == n1 && memcmp(c1, c3, (size_t)n1) == 0 ? "equal" : "differ");
            break;
        }
        printf("  [PASS] bad table -> CORRUPT_DATA, then the good table yields the same archive\n");
        ok = 1;
    } while (0);
    zxc_free_cctx(cctx);
    free(c1);
    free(c3);
    free(heldout);
    for (int i = 0; i < NS; i++) free(bufs[i]);
    if (ok) printf("PASS\n\n");
    return ok;
}

/* A table only accompanies a dictionary: with dict_size == 0 a reused context
 * must drop a previously attached table instead of emitting enc_lit=3 into a
 * dictionary-less archive. A table trained against a tiny dictionary codes raw
 * literals well, so the shared table wins on a short block either way. */
int test_dict_ctx_table_without_dict(void) {
    printf("=== TEST: Dict - context drops the table when the dictionary is absent ===\n");
    enum { NS = 6, SCAP = 16384, PSZ = 3000 };
    uint8_t* bufs[NS];
    const void* samples[NS];
    size_t sizes[NS];
    for (int i = 0; i < NS; i++) {
        bufs[i] = (uint8_t*)test_malloc(SCAP);
        sizes[i] = gen_structured_sample(bufs[i], SCAP, 0x5000U + (uint32_t)i);
        samples[i] = bufs[i];
    }
    uint8_t dict_buf[64];
    memset(dict_buf, 'x', sizeof(dict_buf));
    uint8_t huf[ZXC_HUF_TABLE_SIZE];
    const size_t cap = zxc_compress_bound(PSZ);
    uint8_t* comp = (uint8_t*)malloc(cap);
    uint8_t* ref = (uint8_t*)malloc(cap);
    uint8_t* out = (uint8_t*)malloc(PSZ + 64);
    zxc_cctx* cctx = zxc_create_cctx();
    int ok = 0;
    do {
        if (!cctx || sizes[0] < PSZ ||
            zxc_dict_train_huf(samples, sizes, NS, dict_buf, sizeof(dict_buf), huf) != ZXC_OK ||
            zxc_cctx_set_param(cctx, ZXC_C_LEVEL, 6) != ZXC_OK) {
            printf("  [FAIL] setup\n");
            break;
        }
        /* Same carved chunk ([dict | 4096] rounded up) so the context, table
         * state included, is reused without a dictionary. */
        const size_t carved = zxc_block_size_ceil(sizeof(dict_buf) + 4096);
        int64_t n1 = zxc_cctx_set_param(cctx, ZXC_C_BLOCK_SIZE, 4096);
        if (n1 == ZXC_OK) n1 = zxc_cctx_set_dict(cctx, dict_buf, sizeof(dict_buf), huf);
        if (n1 == ZXC_OK) n1 = zxc_compress_cctx(cctx, bufs[0], PSZ, comp, cap);
        if (n1 <= 0 || comp[ZXC_FILE_HEADER_SIZE + ZXC_BLOCK_HEADER_SIZE + 8] != 3) {
            printf("  [FAIL] the shared table was not selected with the dictionary (%lld)\n",
                   (long long)n1);
            break;
        }
        /* dict_size 0 with a table: the setter detaches both. */
        int64_t n = zxc_cctx_set_param(cctx, ZXC_C_BLOCK_SIZE, (int64_t)carved);
        if (n == ZXC_OK) n = zxc_cctx_set_dict(cctx, dict_buf, 0, huf);
        if (n == ZXC_OK) n = zxc_compress_cctx(cctx, bufs[0], PSZ, comp, cap);
        const int64_t r = ctx_compress(6, carved, 0, 0, dict_buf, 0, huf, bufs[0], PSZ, ref, cap);
        if (n <= 0 || r != n || memcmp(comp, ref, (size_t)n) != 0 ||
            zxc_get_dict_id(comp, (size_t)n) != 0 ||
            zxc_decompress(comp, (size_t)n, out, PSZ + 64) != (int64_t)PSZ ||
            memcmp(out, bufs[0], PSZ) != 0) {
            printf("  [FAIL] cctx %lld vs one-shot %lld, enc_lit=%u, dict_id %08X\n", (long long)n,
                   (long long)r,
                   n > 0 ? (unsigned)comp[ZXC_FILE_HEADER_SIZE + ZXC_BLOCK_HEADER_SIZE + 8] : 0U,
                   n > 0 ? zxc_get_dict_id(comp, (size_t)n) : 0U);
            break;
        }
        printf("  [PASS] dict_size 0 after a dict call: plain archive, identical to a fresh one\n");
        ok = 1;
    } while (0);
    zxc_free_cctx(cctx);
    free(comp);
    free(ref);
    free(out);
    for (int i = 0; i < NS; i++) free(bufs[i]);
    if (ok) printf("PASS\n\n");
    return ok;
}

/* Both dictionary setters reject an oversized dictionary before touching it, and
 * leave the context dictionary-less: every entry point still works afterwards. */
int test_dict_oversized_rejected_everywhere(void) {
    printf("=== TEST: Dict - oversized dictionary rejected by both setters ===\n");
    uint8_t src[256], comp[1024];
    for (size_t i = 0; i < sizeof(src); i++) src[i] = (uint8_t)i;
    const int64_t cs = zxc_compress(src, sizeof(src), comp, sizeof(comp), 3);
    const size_t too_big = (size_t)ZXC_DICT_SIZE_MAX + 1;
    zxc_cctx* cctx = zxc_create_cctx();
    zxc_dctx* dctx = zxc_create_dctx();
    int ok = 0;
    const size_t need = cs > 0 ? zxc_decompress_inplace_bound(comp, (size_t)cs) : 0;
    uint8_t* const inplace = need ? (uint8_t*)malloc(need) : NULL;
    if (cs > 0 && cctx && dctx && inplace) {
        uint8_t out[512], blk[1024];
        memcpy(inplace + need - (size_t)cs, comp, (size_t)cs);
        const int64_t e[] = {
            zxc_cctx_set_dict(cctx, src, too_big, NULL),
            zxc_dctx_set_dict(dctx, src, too_big, NULL),
        };
        ok = 1;
        for (size_t i = 0; i < sizeof(e) / sizeof(e[0]); i++) {
            if (e[i] != ZXC_ERROR_DICT_TOO_LARGE) {
                printf("  [FAIL] setter %zu: %lld\n", i, (long long)e[i]);
                ok = 0;
            }
        }
        /* Nothing was attached: the plain archive round-trips on every entry point. */
        const int64_t b = zxc_compress_block(cctx, src, sizeof(src), blk, sizeof(blk));
        const int64_t w[] = {
            zxc_compress_cctx(cctx, src, sizeof(src), comp, sizeof(comp)),
            zxc_decompress_dctx(dctx, comp, (size_t)cs, out, sizeof(out)),
            b > 0 ? zxc_decompress_block(dctx, blk, (size_t)b, out, sizeof(out)) : b,
            zxc_decompress_inplace_dctx(dctx, inplace, need, (size_t)cs),
        };
        for (size_t i = 0; i < sizeof(w) / sizeof(w[0]); i++) {
            if (w[i] <= 0) {
                printf("  [FAIL] entry %zu after the refusal: %lld\n", i, (long long)w[i]);
                ok = 0;
            }
        }
    } else {
        printf("  [FAIL] setup\n");
    }
    free(inplace);
    zxc_free_cctx(cctx);
    zxc_free_dctx(dctx);
    if (ok) printf("  [PASS] both setters -> DICT_TOO_LARGE, contexts still usable\nPASS\n\n");
    return ok;
}

int test_dict_block_huf_roundtrip(void) {
    printf("=== TEST: Dict - block API honours the shared literal table ===\n");
    enum { NS = 6, SCAP = 16384, HCAP = 32768, BLK = 4096 };
    uint8_t* bufs[NS];
    const void* samples[NS];
    size_t sizes[NS];
    for (int i = 0; i < NS; i++) {
        bufs[i] = (uint8_t*)test_malloc(SCAP);
        sizes[i] = gen_structured_sample(bufs[i], SCAP, 0x3000U + (uint32_t)i);
        samples[i] = bufs[i];
    }
    uint8_t* heldout = (uint8_t*)test_malloc(HCAP);
    const size_t hsz = gen_structured_sample(heldout, HCAP, 0xC0DEU);
    uint8_t dict_buf[8192];
    uint8_t huf[ZXC_HUF_TABLE_SIZE];
    const size_t cap = zxc_compress_block_bound(BLK);
    uint8_t* comp = (uint8_t*)malloc(cap);
    uint8_t* out = (uint8_t*)malloc(BLK + ZXC_DECOMPRESS_TAIL_PAD);
    zxc_cctx* cctx = zxc_create_cctx();
    zxc_dctx* dctx = zxc_create_dctx();
    int ok = 0;
    do {
        const int64_t dsz = zxc_dict_train_content(samples, sizes, NS, dict_buf, sizeof(dict_buf));
        if (dsz <= 0 || !cctx || !dctx ||
            zxc_dict_train_huf(samples, sizes, NS, dict_buf, (size_t)dsz, huf) != ZXC_OK ||
            zxc_cctx_set_param(cctx, ZXC_C_LEVEL, 6) != ZXC_OK ||
            zxc_cctx_set_dict(cctx, dict_buf, (size_t)dsz, huf) != ZXC_OK) {
            printf("  [FAIL] setup\n");
            break;
        }

        int n_table = 0, n_blocks = 0, bad = 0;
        for (size_t off = 0; off + BLK <= hsz && !bad; off += BLK, n_blocks++) {
            const int64_t cs = zxc_compress_block(cctx, heldout + off, BLK, comp, cap);
            if (cs <= 0) {
                printf("  [FAIL] compress_block @%zu: %lld\n", off, (long long)cs);
                bad = 1;
                break;
            }
            /* enc_lit sits at sub-header offset 8, right after the block header. */
            const int table_used = comp[0] == ZXC_BLOCK_SPL && comp[ZXC_BLOCK_HEADER_SIZE + 8] == 3;
            n_table += table_used;
            /* (dict, table) attached */
            int64_t r = zxc_dctx_set_dict(dctx, dict_buf, (size_t)dsz, huf);
            if (r == ZXC_OK)
                r = zxc_decompress_block(dctx, comp, (size_t)cs, out,
                                         BLK + ZXC_DECOMPRESS_TAIL_PAD);
            if (r != BLK || memcmp(out, heldout + off, BLK) != 0) {
                printf("  [FAIL] decompress_block @%zu: %lld\n", off, (long long)r);
                bad = 1;
                break;
            }
            r = zxc_decompress_block_safe(dctx, comp, (size_t)cs, out, BLK);
            if (r != BLK || memcmp(out, heldout + off, BLK) != 0) {
                printf("  [FAIL] decompress_block_safe @%zu: %lld\n", off, (long long)r);
                bad = 1;
                break;
            }
            /* enc_lit=3 cannot decode without the table. */
            r = zxc_dctx_set_dict(dctx, dict_buf, (size_t)dsz, NULL);
            if (r == ZXC_OK)
                r = zxc_decompress_block(dctx, comp, (size_t)cs, out,
                                         BLK + ZXC_DECOMPRESS_TAIL_PAD);
            if (table_used ? (r >= 0) : (r != BLK)) {
                printf("  [FAIL] table-less decode @%zu: %lld (table_used=%d)\n", off, (long long)r,
                       table_used);
                bad = 1;
                break;
            }
        }
        if (bad) break;
        if (n_table == 0) {
            printf(
                "  [FAIL] no block selected enc_lit=3: the table was never "
                "exercised\n");
            break;
        }
        printf("  [PASS] %d/%d blocks coded with the shared table, all roundtrip\n", n_table,
               n_blocks);

        /* Static cctx: no dictionary prefix in the workspace, explicit error
         * from the setter; a dictionary-less block still compresses. */
        {
            const size_t ws_sz = zxc_static_cctx_workspace_size(BLK, 6);
            void* ws = malloc(ws_sz);
            zxc_cctx* sc = ws ? zxc_init_static_cctx(ws, ws_sz, BLK, 6) : NULL;
            const int64_t r = sc ? zxc_cctx_set_dict(sc, dict_buf, (size_t)dsz, huf) : -1;
            const int64_t p = sc ? zxc_compress_block(sc, heldout, BLK, comp, cap) : -1;
            free(ws);
            if (r != ZXC_ERROR_DICT_UNSUPPORTED || p <= 0) {
                printf("  [FAIL] static cctx + dict: %lld, plain block %lld\n", (long long)r,
                       (long long)p);
                break;
            }
            printf("  [PASS] static cctx + dict -> DICT_UNSUPPORTED, plain block OK\n");
        }

        /* Static dctx: same contract at its setter, upstream of both block decoders. */
        {
            const size_t ws_sz = zxc_static_dctx_workspace_size(BLK);
            void* ws = malloc(ws_sz);
            zxc_dctx* sd = ws ? zxc_init_static_dctx(ws, ws_sz, BLK) : NULL;
            const int64_t r1 = sd ? zxc_dctx_set_dict(sd, dict_buf, (size_t)dsz, huf) : -1;
            const int64_t r2 = sd ? zxc_dctx_set_dict(sd, dict_buf, (size_t)dsz, NULL) : -1;
            free(ws);
            if (r1 != ZXC_ERROR_DICT_UNSUPPORTED || r2 != ZXC_ERROR_DICT_UNSUPPORTED) {
                printf("  [FAIL] static dctx + dict: %lld / %lld\n", (long long)r1, (long long)r2);
                break;
            }
            printf("  [PASS] static dctx + dict -> DICT_UNSUPPORTED, with and without table\n");
        }

        ok = 1;
    } while (0);

    zxc_free_cctx(cctx);
    zxc_free_dctx(dctx);
    free(comp);
    free(out);
    free(heldout);
    for (int i = 0; i < NS; i++) free(bufs[i]);
    if (ok) printf("PASS\n\n");
    return ok;
}

/* The block API must remember the caller's block size, not the [dict | block]
 * chunk it carves: fed back as the next base, the chunk doubled on every call
 * until the context could not be allocated. The stored size is observable in
 * the Chunk Size Code that a later frame compression writes at the default
 * block size. */
int test_dict_block_stored_block_size(void) {
    printf("=== TEST: Dict - block API keeps the caller's block size ===\n");
    enum { BLK = 4096, CALLS = 4 };
    uint8_t src[BLK], dict_buf[1024], huf[ZXC_HUF_TABLE_SIZE], comp[BLK + 512];
    for (size_t i = 0; i < sizeof(src); i++) src[i] = (uint8_t)('a' + (i * 7) % 26);
    for (size_t i = 0; i < sizeof(dict_buf); i++) dict_buf[i] = (uint8_t)('a' + i % 26);
    const void* samples[1] = {src};
    const size_t sizes[1] = {sizeof(src)};
    uint8_t expected_code = 0;
    for (size_t bs = ZXC_BLOCK_SIZE_DEFAULT; bs > 1; bs >>= 1) expected_code++;
    zxc_cctx* cctx = zxc_create_cctx(); /* default block size */
    int ok = 0;
    do {
        if (!cctx ||
            zxc_dict_train_huf(samples, sizes, 1, dict_buf, sizeof(dict_buf), huf) != ZXC_OK ||
            zxc_cctx_set_param(cctx, ZXC_C_LEVEL, 6) != ZXC_OK ||
            zxc_cctx_set_dict(cctx, dict_buf, sizeof(dict_buf), huf) != ZXC_OK) {
            printf("  [FAIL] setup\n");
            break;
        }
        int64_t r = 0;
        for (int i = 0; i < CALLS && r >= 0; i++)
            r = zxc_compress_block(cctx, src, sizeof(src), comp, sizeof(comp));
        if (r <= 0) {
            printf("  [FAIL] compress_block: %lld\n", (long long)r);
            break;
        }
        /* Back to the defaults: the frame path uses the stored block size for its header. */
        int64_t f = zxc_cctx_reset(cctx);
        if (f == ZXC_OK) f = zxc_compress_cctx(cctx, src, sizeof(src), comp, sizeof(comp));
        if (f <= 0 || comp[5] != expected_code) {
            printf("  [FAIL] frame after %d block calls: %lld, chunk code %u (want %u)\n", CALLS,
                   (long long)f, f > 0 ? comp[5] : 0U, expected_code);
            break;
        }
        printf("  [PASS] %d dict block calls, then a frame still carries chunk code %u\n", CALLS,
               expected_code);
        ok = 1;
    } while (0);
    zxc_free_cctx(cctx);
    if (ok) printf("PASS\n\n");
    return ok;
}

/* A 32-bit dict_id can collide, and a fuzz harness found real pairs. The
 * decoder accepts the wrong dictionary, and before this lot the checksum
 * covered the compressed payload -- intact -- so the archive decoded to wrong
 * bytes with nothing to notice. Now the checksum covers the decompressed bytes
 * and the first block fails.
 *
 * The two seeds below produce a genuine collision under rapidhash. If that ever
 * changes, this test says so rather than silently losing its point: re-run a
 * birthday search over zxc_dict_compute_id and replace them. */
int test_dict_id_collision_caught_by_checksum(void) {
    printf("=== TEST: Dictionary - a dict_id collision fails the block checksum ===\n");

    enum { DSZ = 1024, SRC = 8192 };
    static uint8_t a[DSZ], b[DSZ], src[SRC], arc[SRC * 2], out[SRC * 2];
    for (int k = 0; k < 2; k++) {
        uint8_t* d = k ? b : a;
        uint32_t s = (k ? 73013U : 58488U) * 2654435761U + 1U;
        for (int i = 0; i < DSZ; i++) {
            s = s * 1103515245U + 12345U;
            d[i] = (uint8_t)(s >> 16);
        }
    }

    int ok = 0;
    do {
        if (zxc_dict_compute_id(a, DSZ, NULL) != zxc_dict_compute_id(b, DSZ, NULL) ||
            memcmp(a, b, DSZ) == 0) {
            printf("  [FAIL] the seeds no longer collide (0x%08X vs 0x%08X); pick new ones\n",
                   zxc_dict_compute_id(a, DSZ, NULL), zxc_dict_compute_id(b, DSZ, NULL));
            break;
        }
        /* Built from slices of a, so the encoder really emits matches into it. */
        for (size_t i = 0; i < SRC; i += 128)
            memcpy(src + i, a + ((i / 128 * 57) % (DSZ - 128)), 128);

        const int64_t n = ctx_compress(3, 0, 1, 0, a, DSZ, NULL, src, SRC, arc, sizeof(arc));
        if (n <= 0 || (size_t)n > SRC / 4) {
            printf("  [FAIL] compress -> %lld (must reference the dictionary)\n", (long long)n);
            break;
        }

        const int64_t caught = ctx_decompress(1, b, DSZ, NULL, arc, (size_t)n, out, sizeof(out));
        if (caught != ZXC_ERROR_BAD_CHECKSUM) {
            printf("  [FAIL] wrong dictionary -> %lld, want ZXC_ERROR_BAD_CHECKSUM\n",
                   (long long)caught);
            break;
        }

        /* Without verification it is silent corruption: bytes come back, wrong. */
        memset(out, 0, sizeof(out));
        const int64_t silent = ctx_decompress(0, b, DSZ, NULL, arc, (size_t)n, out, sizeof(out));
        if (silent != (int64_t)SRC || memcmp(out, src, SRC) == 0) {
            printf("  [FAIL] unverified decode -> %lld, expected SRC bytes that differ\n",
                   (long long)silent);
            break;
        }
        ok = 1;
    } while (0);

    if (ok) printf("PASS\n\n");
    return ok;
}

/* Checksums seeded by one dictionary path must verify through the others. */
int test_dict_checksum_cross_paths(void) {
    printf("=== TEST: Dictionary - block checksums agree across paths ===\n");
    enum { DSZ = 2048, BS = 4096, N = 4 * BS };
    static uint8_t dict[DSZ], src[N], arc[2 * N], out[N];
    uint32_t s = 0x1234567U;
    for (int i = 0; i < DSZ; i++) {
        s = s * 1103515245U + 12345U;
        dict[i] = (uint8_t)(s >> 16);
    }
    /* Built from slices of the dictionary, so the encoder emits matches into it. */
    for (size_t i = 0; i < N; i += 128) memcpy(src + i, dict + ((i / 128 * 57) % (DSZ - 128)), 128);

    zxc_cctx* const cctx = zxc_create_cctx();
    zxc_dctx* const dctx = zxc_create_dctx();
    int ok = 0;
    do {
        if (!cctx || !dctx) break;
        if (zxc_cctx_set_param(cctx, ZXC_C_LEVEL, 3) != ZXC_OK ||
            zxc_cctx_set_param(cctx, ZXC_C_BLOCK_SIZE, BS) != ZXC_OK ||
            zxc_cctx_set_param(cctx, ZXC_C_CHECKSUM, 1) != ZXC_OK ||
            zxc_cctx_set_dict(cctx, dict, DSZ, NULL) != ZXC_OK ||
            zxc_dctx_set_param(dctx, ZXC_D_CHECKSUM, 1) != ZXC_OK ||
            zxc_dctx_set_dict(dctx, dict, DSZ, NULL) != ZXC_OK) {
            printf("  [FAIL] context configuration\n");
            break;
        }
        /* Reused context writer, fresh context reader. */
        const int64_t n = zxc_compress_cctx(cctx, src, N, arc, sizeof(arc));
        const int64_t one = n > 0 ? ctx_decompress(1, dict, DSZ, NULL, arc, (size_t)n, out, N) : -1;
        const int one_ok = one == N && memcmp(out, src, N) == 0;

        /* Fresh seekable writer, reused context and seekable readers. */
        const int64_t m = ctx_compress(3, BS, 1, 1, dict, DSZ, NULL, src, N, arc, sizeof(arc));
        const int64_t ctxd = m > 0 ? zxc_decompress_dctx(dctx, arc, (size_t)m, out, N) : -1;
        const int ctx_ok = ctxd == N && memcmp(out, src, N) == 0;
        zxc_seekable* const sk = m > 0 ? zxc_seekable_open(arc, (size_t)m) : NULL;
        int64_t st = -1, mt = -1;
        int st_ok = 0, mt_ok = 0;
        if (sk && zxc_seekable_set_dict(sk, dict, DSZ, NULL) == ZXC_OK &&
            zxc_seekable_set_checksum(sk, 1) == ZXC_OK) {
            st = zxc_seekable_decompress_range(sk, out, N, 0, N);
            st_ok = st == N && memcmp(out, src, N) == 0;
            mt = zxc_seekable_decompress_range_mt(sk, out, N, 0, N, 4);
            mt_ok = mt == N && memcmp(out, src, N) == 0;
        }
        zxc_seekable_free(sk);

        if (!one_ok || !ctx_ok || !st_ok || !mt_ok) {
            printf("  [FAIL] one-shot %lld, context %lld, seekable st %lld / mt %lld\n",
                   (long long)one, (long long)ctxd, (long long)st, (long long)mt);
            break;
        }
        ok = 1;
    } while (0);
    zxc_free_cctx(cctx);
    zxc_free_dctx(dctx);
    if (ok) printf("PASS\n\n");
    return ok;
}

/* Stream-decodes `arc` with `dict` (and `huf`) attached, on `threads` workers. */
static int64_t stream_decode_mem(const uint8_t* arc, size_t n, const uint8_t* dict, size_t dsz,
                                 const uint8_t* huf, int threads, uint8_t* out, size_t cap) {
    FILE* const f_in = test_tmpfile();
    FILE* const f_out = test_tmpfile();
    fwrite(arc, 1, n, f_in);
    fseek(f_in, 0, SEEK_SET);
    zxc_dctx* const dctx = zxc_create_dctx();
    int64_t r = dctx ? zxc_dctx_set_param(dctx, ZXC_D_THREADS, threads) : ZXC_ERROR_MEMORY;
    if (r == ZXC_OK) r = zxc_dctx_set_dict(dctx, dict, dsz, huf);
    if (r == ZXC_OK) r = zxc_stream_decompress(f_in, f_out, dctx);
    zxc_free_dctx(dctx);
    if (r > 0 && (size_t)r <= cap) {
        fseek(f_out, 0, SEEK_SET);
        if (fread(out, 1, (size_t)r, f_out) != (size_t)r) r = ZXC_ERROR_IO;
    }
    fclose(f_in);
    fclose(f_out);
    return r;
}

/* In-place decode of the single frame `arc` with `dict` (and `huf`) attached. */
static int64_t inplace_decode_mem(const uint8_t* arc, size_t n, const uint8_t* dict, size_t dsz,
                                  const uint8_t* huf) {
    const size_t need = zxc_decompress_inplace_bound(arc, n);
    if (need < n) return ZXC_ERROR_CORRUPT_DATA;
    uint8_t* const buf = (uint8_t*)test_malloc(need);
    memcpy(buf + (need - n), arc, n);
    zxc_dctx* const dctx = zxc_create_dctx();
    int64_t r = dctx ? zxc_dctx_set_dict(dctx, dict, dsz, huf) : ZXC_ERROR_MEMORY;
    if (r == ZXC_OK) r = zxc_decompress_inplace_dctx(dctx, buf, need, n);
    zxc_free_dctx(dctx);
    free(buf);
    return r;
}

/* Seekable decode of all `n_out` bytes: the reader that already isolated frames. */
static int64_t seekable_decode_mem(const uint8_t* arc, size_t n, const uint8_t* dict, size_t dsz,
                                   const uint8_t* huf, uint8_t* out, size_t n_out) {
    zxc_seekable* const sk = zxc_seekable_open(arc, n);
    if (!sk) return ZXC_ERROR_NULL_INPUT;
    int64_t r = zxc_seekable_set_dict(sk, dict, dsz, huf);
    if (r == ZXC_OK) r = zxc_seekable_decompress_range(sk, out, n_out, 0, n_out);
    zxc_seekable_free(sk);
    return r;
}

static int nodict_expect(const char* name, const char* path, int64_t got, int64_t want) {
    if (got == want) return 1;
    printf("  [FAIL] %s, %s: expected %s, got %lld (%s)\n", name, path, zxc_error_name((int)want),
           (long long)got, zxc_error_name((int)got));
    return 0;
}

/* A frame whose header clears HAS_DICTIONARY decodes as if no dictionary were
 * attached: matches into the prefix and Literal Encoding 3 are refused, alone and
 * after a dictionary frame, by every frame decoder. */
int test_dict_nodict_frame_isolated(void) {
    printf("=== TEST: Dict - frame without the flag never sees the dictionary ===\n");
    // table_only: dictionary bytes absent from the input, so the shared literal
    // table is the frame's only dependency on the dictionary.
    static const struct {
        const char* name;
        int level;
        size_t bs;
        int table_only;
        int64_t want;
    } cases[] = {
        {"prefix L3", 3, 4096, 0, ZXC_ERROR_BAD_OFFSET},
        {"prefix L3 64K", 3, 65536, 0, ZXC_ERROR_BAD_OFFSET},
        {"prefix+table L6", 6, 4096, 0, ZXC_ERROR_DICT_REQUIRED},
        {"table L6", 6, 4096, 1, ZXC_ERROR_DICT_REQUIRED},
    };
    enum { DSZ = 2048 };
    static uint8_t dict[DSZ], huf[ZXC_HUF_TABLE_SIZE];

    int ok = 1;
    for (size_t ci = 0; ci < sizeof(cases) / sizeof(cases[0]) && ok; ci++) {
        const char* const name = cases[ci].name;
        const int lvl = cases[ci].level;
        const size_t bs = cases[ci].bs, n = 4 * bs, cap = 2 * n + 4096;
        uint8_t* const src = (uint8_t*)test_malloc(n);
        uint8_t* const dframe = (uint8_t*)test_malloc(cap);
        uint8_t* const plain = (uint8_t*)test_malloc(cap);
        uint8_t* const forged = (uint8_t*)test_malloc(cap);
        uint8_t* const mix = (uint8_t*)test_malloc(3 * cap);
        uint8_t* const out = (uint8_t*)test_malloc(3 * n);

        uint32_t s = 0x9e3779b9U;
        for (int i = 0; i < DSZ; i++) {
            s = s * 1103515245U + 12345U;
            dict[i] = (uint8_t)(cases[ci].table_only ? 0x80U | (s >> 16) : 'a' + (s >> 16) % 16);
        }
        if (cases[ci].table_only) {
            for (size_t i = 0; i < n; i++) {
                s = s * 1103515245U + 12345U;
                src[i] = (uint8_t)('a' + (s >> 16) % 16);
            }
        } else {
            for (size_t i = 0; i < n; i += 128)
                memcpy(src + i, dict + ((i / 128 * 57) % (DSZ - 128)), 128);
        }
        build_test_huf_lengths(cases[ci].table_only ? src : dict, cases[ci].table_only ? n : DSZ,
                               huf);
        const uint8_t* const h = lvl >= 6 ? huf : NULL;

        // The dictionary frame (seekable, for the reference reader), flag and id cleared.
        const int64_t dn = ctx_compress(lvl, bs, 0, 1, dict, DSZ, h, src, n, dframe, cap);
        const int64_t pn = ctx_compress(lvl, bs, 0, 0, NULL, 0, NULL, src, n, plain, cap);
        if (dn > 0 && pn > 0) {
            memcpy(forged, dframe, (size_t)dn);
            forged[6] &= (uint8_t)~ZXC_FILE_FLAG_HAS_DICTIONARY;
            memset(forged + 7, 0, 4);
            zxc_file_header_sign(forged);
        }
        if (dn <= 0 || pn <= 0 || zxc_requires_dict(forged, (size_t)dn) != 0) {
            printf("  [FAIL] %s: setup (compress %lld / %lld)\n", name, (long long)dn,
                   (long long)pn);
            ok = 0;
        }
        const size_t fn = ok ? (size_t)dn : 0, an = ok ? (size_t)pn : 0;
        const int64_t want = cases[ci].want;

        if (ok) {
            // Alone, the dictionary attached.
            ok &= nodict_expect(name, "one-shot",
                                ctx_decompress(0, dict, DSZ, h, forged, fn, out, 2 * n), want);
            ok &=
                nodict_expect(name, "in place", inplace_decode_mem(forged, fn, dict, DSZ, h), want);
            ok &= nodict_expect(name, "stream 1T",
                                stream_decode_mem(forged, fn, dict, DSZ, h, 1, out, 2 * n), want);
            ok &= nodict_expect(name, "stream 2T",
                                stream_decode_mem(forged, fn, dict, DSZ, h, 2, out, 2 * n), want);
            ok &= nodict_expect(name, "seekable",
                                seekable_decode_mem(forged, fn, dict, DSZ, h, out, n), want);

            // After a dictionary frame.
            memcpy(mix, dframe, fn);
            memcpy(mix + fn, forged, fn);
            ok &= nodict_expect(name, "one-shot after dict frame",
                                ctx_decompress(0, dict, DSZ, h, mix, 2 * fn, out, 2 * n), want);
            for (int t = 1; t <= 2; t++)
                ok &= nodict_expect(
                    name, t == 1 ? "stream 1T after dict frame" : "stream 2T after dict frame",
                    stream_decode_mem(mix, 2 * fn, dict, DSZ, h, t, out, 2 * n), want);
        }

        // An honest mix [a | b | a] still round-trips, in both orders: one stream
        // engine turns the dictionary off and back on.
        for (int order = 0; order < 2 && ok; order++) {
            const uint8_t* const a = order ? plain : dframe;
            const uint8_t* const b = order ? dframe : plain;
            const size_t la = order ? an : fn, lb = order ? fn : an, lm = 2 * la + lb;
            memcpy(mix, a, la);
            memcpy(mix + la, b, lb);
            memcpy(mix + la + lb, a, la);
            int64_t got[3];
            int same = 1;
            for (int t = 0; t <= 2; t++) {
                got[t] = t ? stream_decode_mem(mix, lm, dict, DSZ, h, t, out, 3 * n)
                           : ctx_decompress(0, dict, DSZ, h, mix, lm, out, 3 * n);
                same &= got[t] == (int64_t)(3 * n);
                for (int k = 0; k < 3; k++) same &= !memcmp(out + k * n, src, n);
            }
            if (!same) {
                printf("  [FAIL] %s, honest mix (order %d): %lld / %lld / %lld\n", name, order,
                       (long long)got[0], (long long)got[1], (long long)got[2]);
                ok = 0;
            }
        }
        free(src);
        free(dframe);
        free(plain);
        free(forged);
        free(mix);
        free(out);
    }
    if (ok) printf("PASS\n\n");
    return ok;
}

/* A dictionary whose table is no code installs, and the read of its frame is
 * refused after its bytes were loaded. The handle then holds no dictionary: a
 * frame read before decodes as before, its prefix (L3) and its table (L6)
 * reloaded, on the single-threaded path and on the one-block fallback of the
 * threaded one. */
int test_dict_seekable_bad_table_isolated(void) {
    printf("=== TEST: Dict - seekable handle recovers from a bad table ===\n");
    static const struct {
        const char* name;
        int level;
        int table_only;
    } cases[] = {{"prefix L3", 3, 0}, {"table L6", 6, 1}};
    enum { DSZ = 2048, BS = 4096, N = 4 * BS, CAP = 2 * N + 4096 };
    static uint8_t dict[DSZ], evil[DSZ], huf[ZXC_HUF_TABLE_SIZE], bad[ZXC_HUF_TABLE_SIZE];
    memset(evil, 'M', sizeof(evil));
    memset(bad, 0x11, sizeof(bad)); /* every code one bit long: over-subscribed */
    const uint32_t evil_id = zxc_dict_compute_id(evil, DSZ, bad);

    int ok = 1;
    for (size_t ci = 0; ci < sizeof(cases) / sizeof(cases[0]) && ok; ci++) {
        const char* const name = cases[ci].name;
        uint8_t* const src = (uint8_t*)test_malloc(N);
        uint8_t* const arc = (uint8_t*)test_malloc(2 * CAP);
        uint8_t* const out = (uint8_t*)test_malloc(N);

        // As test_dict_nodict_frame_isolated: the frame depends on the dictionary
        // through its bytes, or through the shared literal table only.
        uint32_t s = 0x9e3779b9U;
        for (int i = 0; i < DSZ; i++) {
            s = s * 1103515245U + 12345U;
            dict[i] = (uint8_t)(cases[ci].table_only ? 0x80U | (s >> 16) : 'a' + (s >> 16) % 16);
        }
        if (cases[ci].table_only) {
            for (size_t i = 0; i < N; i++) {
                s = s * 1103515245U + 12345U;
                src[i] = (uint8_t)('a' + (s >> 16) % 16);
            }
        } else {
            for (size_t i = 0; i < N; i += 128)
                memcpy(src + i, dict + ((i / 128 * 57) % (DSZ - 128)), 128);
        }
        build_test_huf_lengths(cases[ci].table_only ? src : dict, cases[ci].table_only ? N : DSZ,
                               huf);
        const uint8_t* const h = cases[ci].level >= 6 ? huf : NULL;

        // [honest frame on dict | plain frame, its header bound to (evil, bad) and re-signed]
        const int64_t an = ctx_compress(cases[ci].level, BS, 0, 1, dict, DSZ, h, src, N, arc, CAP);
        uint8_t* const forged = arc + (an > 0 ? an : 0);
        const int64_t bn = ctx_compress(3, BS, 0, 1, NULL, 0, NULL, src, 64, forged, CAP);
        zxc_seekable* sk = NULL;
        if (an > 0 && bn > 0) {
            forged[6] |= ZXC_FILE_FLAG_HAS_DICTIONARY;
            zxc_store_le32(forged + 7, evil_id);
            zxc_file_header_sign(forged);
            sk = zxc_seekable_open(arc, (size_t)(an + bn));
        }
        if (!sk || zxc_seekable_set_dict(sk, dict, DSZ, h) != ZXC_OK ||
            zxc_seekable_set_dict(sk, evil, DSZ, bad) != ZXC_OK) {
            printf("  [FAIL] %s: setup (compress %lld / %lld, open %d)\n", name, (long long)an,
                   (long long)bn, sk != NULL);
            ok = 0;
        }

        // path 0: single-threaded; path 1: the one-block fallback of the threaded one.
        for (int path = 0; path < 2 && ok; path++) {
            const size_t len = path ? BS : N;
            int64_t got[3];
            int same[3] = {0};
            for (int k = 0; k < 3; k++) {  // honest frame, forged frame, honest frame again
                const uint64_t off = k == 1 ? N : 0;
                const size_t want = k == 1 ? 1 : len;
                memset(out, 0, N);
                got[k] = path ? zxc_seekable_decompress_range_mt(sk, out, N, off, want, 4)
                              : zxc_seekable_decompress_range(sk, out, N, off, want);
                same[k] = got[k] == (int64_t)len && memcmp(out, src, len) == 0;
            }
            if (!same[0] || got[1] != ZXC_ERROR_CORRUPT_DATA || !same[2]) {
                printf("  [FAIL] %s, path %d: before %lld (%s), bad frame %lld, after %lld (%s)\n",
                       name, path, (long long)got[0], same[0] ? "right" : "wrong",
                       (long long)got[1], (long long)got[2], same[2] ? "right" : "wrong");
                ok = 0;
            }
        }
        zxc_seekable_free(sk);
        free(src);
        free(arc);
        free(out);
    }
    if (ok) printf("PASS\n\n");
    return ok;
}
