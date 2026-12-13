// SPDX-License-Identifier: BSD-3-Clause
/*
 * ZXC - High-performance lossless compression
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */

#include "../../src/lib/zxc_threads.h"
#include "test_common.h"

int test_seekable_mt_roundtrip(void) {
    printf("=== TEST: Seekable MT - Roundtrip (4 threads) ===\n");

    const size_t SRC_SIZE = 512 * 1024;
    uint8_t* src = malloc(SRC_SIZE);
    if (!src) return 0;
    fill_seek_data(src, SRC_SIZE, 55);

    const size_t dst_cap = zxc_compress_bound(SRC_SIZE) + 1024;
    uint8_t* dst = malloc(dst_cap);
    uint8_t* dec = malloc(SRC_SIZE);
    if (!dst || !dec) {
        free(src);
        free(dst);
        free(dec);
        return 0;
    }

    /* Compress with small blocks to create many blocks */
    const int64_t csize = test_compress_cfg(src, SRC_SIZE, dst, dst_cap, 3, 64 * 1024, 0, 1);
    if (csize <= 0) {
        printf("Failed: compress\n");
        free(src);
        free(dst);
        free(dec);
        return 0;
    }

    zxc_seekable* s = zxc_seekable_open(dst, (size_t)csize);
    if (!s) {
        printf("Failed: open\n");
        free(src);
        free(dst);
        free(dec);
        return 0;
    }

    /* Full decompression with 4 threads */
    int64_t r = zxc_seekable_decompress_range_mt(s, dec, SRC_SIZE, 0, SRC_SIZE, 4);
    if (r != (int64_t)SRC_SIZE || memcmp(src, dec, SRC_SIZE) != 0) {
        printf("Failed: MT decompress mismatch\n");
        zxc_seekable_free(s);
        free(src);
        free(dst);
        free(dec);
        return 0;
    }

    zxc_seekable_free(s);
    free(src);
    free(dst);
    free(dec);
    printf("PASS\n\n");
    return 1;
}

int test_seekable_mt_single_block(void) {
    printf("=== TEST: Seekable MT - Single Block Fallback ===\n");

    const size_t SRC_SIZE = 32 * 1024;
    uint8_t* src = malloc(SRC_SIZE);
    if (!src) return 0;
    fill_seek_data(src, SRC_SIZE, 88);

    const size_t dst_cap = zxc_compress_bound(SRC_SIZE) + 1024;
    uint8_t* dst = malloc(dst_cap);
    uint8_t* dec = malloc(SRC_SIZE);
    if (!dst || !dec) {
        free(src);
        free(dst);
        free(dec);
        return 0;
    }

    /* Compress with block_size >= SRC_SIZE => only 1 block */
    const int64_t csize = test_compress_cfg(src, SRC_SIZE, dst, dst_cap, 3, 64 * 1024, 0, 1);
    if (csize <= 0) {
        printf("Failed: compress\n");
        free(src);
        free(dst);
        free(dec);
        return 0;
    }

    zxc_seekable* s = zxc_seekable_open(dst, (size_t)csize);
    if (!s) {
        printf("Failed: open\n");
        free(src);
        free(dst);
        free(dec);
        return 0;
    }

    /* Should fallback to ST since only 1 block */
    int64_t r = zxc_seekable_decompress_range_mt(s, dec, SRC_SIZE, 0, SRC_SIZE, 4);
    if (r != (int64_t)SRC_SIZE || memcmp(src, dec, SRC_SIZE) != 0) {
        printf("Failed: single-block MT mismatch\n");
        zxc_seekable_free(s);
        free(src);
        free(dst);
        free(dec);
        return 0;
    }

    zxc_seekable_free(s);
    free(src);
    free(dst);
    free(dec);
    printf("PASS\n\n");
    return 1;
}

int test_seekable_mt_random_access(void) {
    printf("=== TEST: Seekable MT - Random Access ===\n");

    const size_t SRC_SIZE = 512 * 1024;
    uint8_t* src = malloc(SRC_SIZE);
    if (!src) return 0;
    fill_seek_data(src, SRC_SIZE, 11);

    const size_t dst_cap = zxc_compress_bound(SRC_SIZE) + 1024;
    uint8_t* dst = malloc(dst_cap);
    if (!dst) {
        free(src);
        return 0;
    }

    const int64_t csize = test_compress_cfg(src, SRC_SIZE, dst, dst_cap, 3, 64 * 1024, 0, 1);
    if (csize <= 0) {
        printf("Failed: compress\n");
        free(src);
        free(dst);
        return 0;
    }

    zxc_seekable* s = zxc_seekable_open(dst, (size_t)csize);
    if (!s) {
        printf("Failed: open\n");
        free(src);
        free(dst);
        return 0;
    }

    /* Mid-range spanning 3+ blocks with MT */
    const uint64_t off = 100 * 1024;
    const size_t len = 200 * 1024;
    uint8_t* out = malloc(len);
    if (!out) {
        zxc_seekable_free(s);
        free(src);
        free(dst);
        return 0;
    }

    int64_t r = zxc_seekable_decompress_range_mt(s, out, len, off, len, 4);
    if (r != (int64_t)len || memcmp(src + off, out, len) != 0) {
        printf("Failed: MT random access mismatch\n");
        free(out);
        zxc_seekable_free(s);
        free(src);
        free(dst);
        return 0;
    }

    free(out);
    zxc_seekable_free(s);
    free(src);
    free(dst);
    printf("PASS\n\n");
    return 1;
}

int test_seekable_mt_full_file(void) {
    printf("=== TEST: Seekable MT - Full File (auto threads) ===\n");

    const size_t SRC_SIZE = 1024 * 1024; /* 1 MB */
    uint8_t* src = malloc(SRC_SIZE);
    if (!src) return 0;
    fill_seek_data(src, SRC_SIZE, 7);

    const size_t dst_cap = zxc_compress_bound(SRC_SIZE) + 1024;
    uint8_t* dst = malloc(dst_cap);
    uint8_t* dec = malloc(SRC_SIZE);
    if (!dst || !dec) {
        free(src);
        free(dst);
        free(dec);
        return 0;
    }

    /* 16 blocks of 64K */
    const int64_t csize = test_compress_cfg(src, SRC_SIZE, dst, dst_cap, 3, 64 * 1024, 0, 1);
    if (csize <= 0) {
        printf("Failed: compress\n");
        free(src);
        free(dst);
        free(dec);
        return 0;
    }

    zxc_seekable* s = zxc_seekable_open(dst, (size_t)csize);
    if (!s) {
        printf("Failed: open\n");
        free(src);
        free(dst);
        free(dec);
        return 0;
    }

    /* Decompress with auto-detect threads (n_threads=0) */
    int64_t r = zxc_seekable_decompress_range_mt(s, dec, SRC_SIZE, 0, SRC_SIZE, 0);
    if (r != (int64_t)SRC_SIZE || memcmp(src, dec, SRC_SIZE) != 0) {
        printf("Failed: MT full file mismatch\n");
        zxc_seekable_free(s);
        free(src);
        free(dst);
        free(dec);
        return 0;
    }

    zxc_seekable_free(s);
    free(src);
    free(dst);
    free(dec);
    printf("PASS\n\n");
    return 1;
}

/* A reader that issues, from inside each read of a call, a second range read
 * on the same handle: two calls overlapping on one handle, without a thread. */
typedef struct {
    const uint8_t* data;
    uint64_t size;
    zxc_seekable* s; /* NULL: plain reader */
    uint8_t* inner_dst;
    size_t inner_len;
    uint64_t inner_off;
    int64_t inner_res;
    int n_threads;
    int depth;
} reader_nested_ctx_t;

static int64_t reader_nested_read_at(void* ctx, void* dst, size_t len, uint64_t offset) {
    reader_nested_ctx_t* c = (reader_nested_ctx_t*)ctx;
    if (offset > c->size || len > c->size - offset) return -1;
    memcpy(dst, c->data + offset, len);
    if (c->s && c->depth == 0) {
        c->depth = 1;
        c->inner_res = zxc_seekable_decompress_range_mt(c->s, c->inner_dst, c->inner_len,
                                                        c->inner_off, c->inner_len, c->n_threads);
        c->depth = 0;
    }
    return (int64_t)len;
}

/* The MT call is the one for parallel access to a handle: its single-threaded
 * fallback (a range inside one block, or one thread) must not decode on the
 * handle's context while another call holds it. */
int test_seekable_mt_overlapping_calls(void) {
    printf("=== TEST: Seekable MT - calls overlapping on one handle ===\n");

    const size_t BLK = 64 * 1024;
    const size_t SRC_SIZE = 4 * BLK;
    const size_t LEN = 4096;
    const size_t dst_cap = zxc_compress_bound(SRC_SIZE) + 1024;
    uint8_t* src = malloc(SRC_SIZE);
    uint8_t* dst = malloc(dst_cap);
    uint8_t* outer = malloc(2 * BLK);
    uint8_t inner[4096];
    zxc_seekable* s = NULL;
    int ok = 0;

    do {
        if (!src || !dst || !outer) break;
        /* Another seed per block: reading the wrong one shows. */
        for (size_t b = 0; b < SRC_SIZE / BLK; b++)
            fill_seek_data(src + b * BLK, BLK, (uint8_t)(91 + b));
        const int64_t csize = test_compress_cfg(src, SRC_SIZE, dst, dst_cap, 3, BLK, 1, 1);
        if (csize <= 0) {
            printf("Failed: compress\n");
            break;
        }

        reader_nested_ctx_t c = {.data = dst, .size = (uint64_t)csize};
        const zxc_reader_t r = {.read_at = reader_nested_read_at, .ctx = &c, .size = c.size};
        s = zxc_seekable_open_reader(&r);
        if (!s) {
            printf("Failed: open_reader\n");
            break;
        }
        c.s = s;
        c.inner_dst = inner;
        c.inner_len = LEN;

        /* Both ranges inside one block, a different one each; then one thread,
         * inside one block and over two. */
        static const struct {
            int threads;
            size_t off, len, inner_off;
        } cases[] = {{4, 1000, 4096, 2 * 65536 + 500},
                     {4, 3 * 65536 + 1000, 4096, 500},
                     {1, 1000, 4096, 2 * 65536 + 500},
                     {1, 0, 2 * 65536, 3 * 65536 + 500}};
        const size_t n_cases = sizeof(cases) / sizeof(cases[0]);
        size_t i = 0;
        for (; i < n_cases; i++) {
            const size_t off = cases[i].off, len = cases[i].len;
            c.n_threads = cases[i].threads;
            c.inner_off = cases[i].inner_off;
            c.inner_res = 0;
            const int64_t n =
                zxc_seekable_decompress_range_mt(s, outer, len, off, len, cases[i].threads);
            if (n != (int64_t)len || memcmp(outer, src + off, len) != 0) {
                printf("Failed: outer read %zu (n=%lld)\n", i, (long long)n);
                break;
            }
            // cppcheck-suppress knownConditionTrueFalse
            if (c.inner_res != (int64_t)LEN || memcmp(inner, src + c.inner_off, LEN) != 0) {
                printf("Failed: nested read %zu (n=%lld)\n", i, (long long)c.inner_res);
                break;
            }
        }
        ok = i == n_cases;
    } while (0);

    zxc_seekable_free(s);
    free(src);
    free(dst);
    free(outer);
    if (ok) printf("PASS\n\n");
    return ok;
}

static _Thread_local int on_caller;

/* Counts the reads made off the thread that set on_caller. */
typedef struct {
    const uint8_t* data;
    uint64_t size;
    pthread_mutex_t lock;
    int elsewhere;
} reader_thread_ctx_t;

static int64_t reader_thread_read_at(void* ctx, void* dst, size_t len, uint64_t offset) {
    reader_thread_ctx_t* const c = (reader_thread_ctx_t*)ctx;
    if (offset > c->size || len > c->size - offset) return -1;
    memcpy(dst, c->data + offset, len);
    pthread_mutex_lock(&c->lock);
    c->elsewhere += !on_caller;
    pthread_mutex_unlock(&c->lock);
    return (int64_t)len;
}

/* Starting a thread costs more than decoding a few small blocks: such a range
 * stays on the calling thread, whatever the thread count asked for. */
int test_seekable_mt_small_range(void) {
    printf("=== TEST: Seekable MT - a small range starts no thread ===\n");
    enum { BLK = 4096, SRC_SIZE = 1024 * 1024 };
    const size_t cap = zxc_compress_bound(SRC_SIZE) + 4096;
    uint8_t* const src = test_malloc(SRC_SIZE);
    uint8_t* const arc = test_malloc(cap);
    uint8_t* const out = test_malloc(SRC_SIZE);
    fill_seek_data(src, SRC_SIZE, 23);
    const int64_t csize = test_compress_cfg(src, SRC_SIZE, arc, cap, 3, BLK, 1, 1);
    reader_thread_ctx_t c = {.data = arc, .size = csize > 0 ? (uint64_t)csize : 0};
    pthread_mutex_init(&c.lock, NULL);
    const zxc_reader_t r = {.read_at = reader_thread_read_at, .ctx = &c, .size = c.size};
    zxc_seekable* const s = csize > 0 ? zxc_seekable_open_reader(&r) : NULL;
    static const struct {
        size_t off, len;
    } cases[] = {{0, 2 * BLK}, {BLK - 1, 2}, {BLK / 2, 64 * 1024}, {0, SRC_SIZE}};
    int ok = s != NULL;
    on_caller = 1;
    for (size_t i = 0; ok && i < sizeof(cases) / sizeof(cases[0]); i++) {
        const size_t off = cases[i].off, len = cases[i].len;
        c.elsewhere = 0;
        const int64_t n = zxc_seekable_decompress_range_mt(s, out, len, off, len, 8);
        /* The whole archive pays for threads, but this one may outrun them. */
        // cppcheck-suppress knownConditionTrueFalse
        const int strayed = len < SRC_SIZE && c.elsewhere != 0;
        // cppcheck-suppress knownConditionTrueFalse
        if (n != (int64_t)len || memcmp(out, src + off, len) != 0 || strayed) {
            printf("  [FAIL] range %zu: %lld, %d reads on other threads\n", i, (long long)n,
                   c.elsewhere);
            ok = 0;
        }
    }
    on_caller = 0;
    zxc_seekable_free(s);
    pthread_mutex_destroy(&c.lock);
    free(src);
    free(arc);
    free(out);
    if (ok) printf("PASS\n\n");
    return ok;
}
