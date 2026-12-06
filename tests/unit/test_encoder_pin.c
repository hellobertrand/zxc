// SPDX-License-Identifier: BSD-3-Clause
/*
 * ZXC - High-performance lossless compression
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */

#include "../../include/zxc_dict.h"
#include "test_common.h"

/* Pins the encoder's output: round-trip tests accept any valid parse, so a
 * change that makes archives bigger, or merely different, passes them all.
 * Run on every CI platform, it also proves they all encode alike. A mismatch
 * is not a format break: when the change is deliberate, paste the tables the
 * failure prints over k_pinned and k_pinned_dict. */

#define PIN_INPUT_SIZE 130000 /* not a multiple of any block size */
#define PIN_N_INPUTS 3
#define PIN_N_LEVELS 7
#define PIN_DICT_CAP 16384
#define PIN_SAMPLE_SIZE 4096
#define PIN_SAMPLES_PER_INPUT 8

typedef struct {
    uint64_t hash; /* rapidhash chained over every archive of the level, in order */
    size_t size;   /* their total size */
} pin_t;

static const pin_t k_pinned[PIN_N_LEVELS] = {
    {0x36C96735B3A565DBULL, 223833}, /* level 1 */
    {0xB5EB4781D0EFE78AULL, 222393}, /* level 2 */
    {0x298BDC0F6EBEA3E4ULL, 167905}, /* level 3 */
    {0x23A77849F58304C4ULL, 169984}, /* level 4 */
    {0x94A86B43DDE7F561ULL, 139528}, /* level 5 */
    {0xEF05AE8F0D6F42A1ULL, 124623}, /* level 6 */
    {0x50743D88AF78914AULL, 110018}, /* level 7 */
};

/* Same inputs and block sizes with ZXC_C_FAVOR_DECODE_SPEED at its default budget
 * (the split, levels 3-7). */
static const pin_t k_pinned_dspeed[PIN_N_LEVELS] = {
    {0x36C96735B3A565DBULL, 223833}, /* level 1 */
    {0xB5EB4781D0EFE78AULL, 222393}, /* level 2 */
    {0x9E943365019D421BULL, 184999}, /* level 3 */
    {0x258C1FEDB3A66D24ULL, 187275}, /* level 4 */
    {0xE6E13B1EDF6699ACULL, 145321}, /* level 5 */
    {0x765A7119E90EE31DULL, 130358}, /* level 6 */
    {0x053BE2BF3B9A468AULL, 115313}, /* level 7 */
};

/* Same inputs in 4 KB blocks, with a dictionary trained on them. */
static const pin_t k_pinned_dict[PIN_N_LEVELS] = {
    {0xBA0DF6B6EF9B95F3ULL, 119474}, /* level 1 */
    {0x54F85B5B39336220ULL, 119244}, /* level 2 */
    {0x76C6844E3FD2F926ULL, 92515},  /* level 3 */
    {0x944E79B1BFCCE382ULL, 89757},  /* level 4 */
    {0x821667D37CCE1EB4ULL, 81039},  /* level 5 */
    {0xF4D92DFCB8FDFD8DULL, 73224},  /* level 6 */
    {0xDEB4F08A024EF50CULL, 72323},  /* level 7 */
};

/* Levels 3 to 5 on blocks under the distance floor, which the inputs above
 * never are at the default block size. */
#define PIN_FAR_FIRST 3
#define PIN_FAR_LEVELS 3
static const pin_t k_pinned_far[PIN_FAR_LEVELS] = {
    {0x0B98F5EB787060D3ULL, 467135}, /* level 3 */
    {0xE9E90CAF57F8C824ULL, 378316}, /* level 4 */
    {0xC1F428C8C99483D2ULL, 375066}, /* level 5 */
};

/* Own splitmix64: the shared test PRNG stays untouched for the tests that run
 * after this one in the same process. */
static uint64_t g_pin_rng;

static uint32_t pin_rand(void) {
    uint64_t z = (g_pin_rng += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return (uint32_t)((z ^ (z >> 31)) >> 32);
}

/* Generators write byte by byte: same bytes on every platform, whatever its
 * endianness. */

/* Random words from a small vocabulary: matches and skewed literals. */
static void pin_gen_text(uint8_t* buf, const size_t n) {
    static const char* const words[16] = {
        "the",   "compression", "window", "offset", "literal", "match", "stream", "block",
        "table", "decode",      "fast",   "of",     "and",     "to",    "a",      "zxc"};
    for (size_t i = 0; i < n;) {
        for (const char* w = words[pin_rand() & 15]; *w && i < n; w++) buf[i++] = (uint8_t)*w;
        if (i < n) buf[i++] = ' ';
    }
}

/* Fixed-layout records: short offsets, zero runs, a few noisy fields. */
static void pin_gen_records(uint8_t* buf, const size_t n) {
    uint32_t id = 0;
    for (size_t i = 0; i < n; id++) {
        uint8_t rec[48] = {0};
        const uint32_t r = pin_rand();
        rec[0] = 0xA5;
        rec[1] = 0x5A;
        rec[2] = (uint8_t)id;
        rec[3] = (uint8_t)(id >> 8);
        rec[8] = (uint8_t)r;
        rec[9] = (uint8_t)(r >> 8);
        rec[10] = (uint8_t)((r >> 16) & 3);
        memcpy(rec + 16, "status=ok;", 10);
        rec[40] = (uint8_t)((r >> 24) & 7);
        const size_t k = (n - i < sizeof(rec)) ? n - i : sizeof(rec);
        memcpy(buf + i, rec, k);
        i += k;
    }
}

/* Noise, runs and copies of earlier data. Copy lengths reach 600, across the
 * 20 and 148 cost steps and the 256 long-match threshold. */
static void pin_gen_mixed(uint8_t* buf, const size_t n) {
    size_t i = 0;
    while (i < n) {
        const uint32_t r = pin_rand();
        size_t len = 1 + (r >> 8) % 600;
        if ((r & 3) == 0) len = 1 + len % 48;
        if (len > n - i) len = n - i;
        if ((r & 3) == 0 || i == 0) {
            for (size_t k = 0; k < len; k++) buf[i++] = (uint8_t)pin_rand();
        } else if ((r & 3) == 1) {
            memset(buf + i, (int)(r >> 24), len);
            i += len;
        } else {
            const size_t reach = (i < 70000) ? i : 70000;
            const size_t dist = 1 + pin_rand() % reach;
            for (size_t k = 0; k < len; k++, i++) buf[i] = buf[i - dist]; /* may overlap */
        }
    }
}

/* Noise, half of it over 4 symbols, and copies from 64 bytes back or more:
 * enough positions to fill the rows of levels 4 and 5, nothing at a short
 * distance. Half of the copies have one byte changed in the middle, for the
 * match to resume past it at the same offset. */
static void pin_gen_far(uint8_t* buf, const size_t n) {
    size_t i = 0;
    while (i < n) {
        const uint32_t r = pin_rand();
        const int noise = (r & 1) == 0 || i < 64;
        const uint8_t mask = (r & 2) ? 0xFF : 0x03;
        size_t len = 1 + (r >> 8) % 600;
        if (len > n - i) len = n - i;
        if (noise) {
            for (size_t k = 0; k < len; k++) buf[i++] = (uint8_t)pin_rand() & mask;
        } else {
            const size_t reach = (i < 70000) ? i : 70000;
            const size_t dist = 64 + pin_rand() % (reach - 63);
            for (size_t k = 0; k < len; k++, i++) buf[i] = buf[i - dist]; /* may overlap */
            if ((r & 4) && len >= 16) buf[i - len / 2] ^= 0x80;
        }
    }
}

/* Compresses every input at every level, checks each round trip, and folds
 * the archives of a level into its pin. */
static int pin_pass(const uint8_t* src, uint8_t* comp, const size_t cap, uint8_t* back,
                    const size_t* block_sizes, const size_t n_block_sizes, const void* dict,
                    const size_t dict_size, const void* dict_huf, const int favor_decode_speed,
                    pin_t got[PIN_N_LEVELS]) {
    zxc_cctx* const cctx = zxc_create_cctx();
    zxc_dctx* const dctx = zxc_create_dctx();
    int ok =
        cctx && dctx && zxc_cctx_set_param(cctx, ZXC_C_CHECKSUM, 1) == ZXC_OK &&
        zxc_cctx_set_param(cctx, ZXC_C_FAVOR_DECODE_SPEED,
                           favor_decode_speed ? ZXC_FAVOR_DECODE_SPEED_DEFAULT : 0) == ZXC_OK &&
        zxc_cctx_set_dict(cctx, dict, dict_size, dict_huf) == ZXC_OK &&
        zxc_dctx_set_param(dctx, ZXC_D_CHECKSUM, 1) == ZXC_OK &&
        zxc_dctx_set_dict(dctx, dict, dict_size, dict_huf) == ZXC_OK;
    if (!ok) printf("  [FAIL] context setup\n");
    for (int level = 1; ok && level <= PIN_N_LEVELS; level++) {
        pin_t p = {0, 0};
        for (size_t in = 0; ok && in < PIN_N_INPUTS; in++) {
            const uint8_t* const data = src + in * PIN_INPUT_SIZE;
            for (size_t b = 0; ok && b < n_block_sizes; b++) {
                const int64_t c = zxc_cctx_set_param(cctx, ZXC_C_LEVEL, level) == ZXC_OK &&
                                          zxc_cctx_set_param(cctx, ZXC_C_BLOCK_SIZE,
                                                             (int64_t)block_sizes[b]) == ZXC_OK
                                      ? zxc_compress_cctx(cctx, data, PIN_INPUT_SIZE, comp, cap)
                                      : ZXC_ERROR_BAD_PARAM;
                if (c <= 0 ||
                    zxc_decompress_dctx(dctx, comp, (size_t)c, back, PIN_INPUT_SIZE) !=
                        PIN_INPUT_SIZE ||
                    memcmp(back, data, PIN_INPUT_SIZE) != 0) {
                    printf("  [FAIL] level %d, input %zu, block size %zu%s: round trip (%lld)\n",
                           level, in, block_sizes[b], dict ? ", dict" : "", (long long)c);
                    ok = 0;
                    break;
                }
                p.hash = rapidhash_withSeed(comp, (size_t)c, p.hash);
                p.size += (size_t)c;
            }
        }
        got[level - 1] = p;
    }
    zxc_free_cctx(cctx);
    zxc_free_dctx(dctx);
    return ok;
}

/* Compares a pass with its table; on a mismatch, prints the table to paste. */
static int pin_check(const char* table, const pin_t* want, const pin_t* got, const int first,
                     const int n) {
    int same = 1;
    for (int l = 0; l < n; l++) {
        if (got[l].hash == want[l].hash && got[l].size == want[l].size) continue;
        same = 0;
        printf("  [FAIL] %s, level %d: %zu -> %zu bytes (%+lld)\n", table, first + l, want[l].size,
               got[l].size, (long long)got[l].size - (long long)want[l].size);
    }
    if (!same) {
        printf("  The encoder's output changed. If deliberate, replace %s with:\n", table);
        for (int l = 0; l < n; l++)
            printf("    {0x%016llXULL, %zu}, /* level %d */\n", (unsigned long long)got[l].hash,
                   got[l].size, first + l);
    }
    return same;
}

int test_encoder_output_pinned(void) {
    printf("=== TEST: Encoder - compressed output pinned at every level ===\n");

    static const size_t k_block_sizes[] = {0 /* default */, 32 * 1024};
    static const size_t k_dict_block_size[] = {4096};
    const size_t cap = zxc_compress_bound(PIN_INPUT_SIZE);

    uint8_t* const src = (uint8_t*)test_malloc((size_t)PIN_N_INPUTS * PIN_INPUT_SIZE);
    uint8_t* const comp = (uint8_t*)test_malloc(cap);
    uint8_t* const back = (uint8_t*)test_malloc(PIN_INPUT_SIZE);
    uint8_t* const dict = (uint8_t*)test_malloc(PIN_DICT_CAP);
    int ok = 1;

    g_pin_rng = 0x5A58432D50494E31ULL;
    pin_gen_text(src, PIN_INPUT_SIZE);
    pin_gen_records(src + PIN_INPUT_SIZE, PIN_INPUT_SIZE);
    pin_gen_mixed(src + 2 * (size_t)PIN_INPUT_SIZE, PIN_INPUT_SIZE);

    // A mismatch does not stop the dictionary pass: one run prints both tables.
    pin_t got[PIN_N_LEVELS];
    ok = ok && pin_pass(src, comp, cap, back, k_block_sizes,
                        sizeof(k_block_sizes) / sizeof(k_block_sizes[0]), NULL, 0, NULL, 0, got);
    int same = ok && pin_check("k_pinned", k_pinned, got, 1, PIN_N_LEVELS);

    // The opt-in split, pinned on its own.
    ok = ok && pin_pass(src, comp, cap, back, k_block_sizes,
                        sizeof(k_block_sizes) / sizeof(k_block_sizes[0]), NULL, 0, NULL, 1, got);
    if (ok) same = pin_check("k_pinned_dspeed", k_pinned_dspeed, got, 1, PIN_N_LEVELS) && same;

#if TEST_HAS_DICT
    // Trained here: its dict_id is in every archive, so the pin covers the
    // trainer too.
    enum { n_samples = PIN_N_INPUTS * PIN_SAMPLES_PER_INPUT };
    const void* samples[n_samples];
    size_t sample_sizes[n_samples];
    for (size_t k = 0; k < n_samples; k++) {
        samples[k] = src + (k / PIN_SAMPLES_PER_INPUT) * PIN_INPUT_SIZE +
                     (k % PIN_SAMPLES_PER_INPUT) * PIN_SAMPLE_SIZE;
        sample_sizes[k] = PIN_SAMPLE_SIZE;
    }
    uint8_t huf[ZXC_HUF_TABLE_SIZE];
    const int64_t dict_size =
        ok ? zxc_dict_train_content(samples, sample_sizes, n_samples, dict, PIN_DICT_CAP) : -1;
    if (ok && (dict_size <= 0 || zxc_dict_train_huf(samples, sample_sizes, n_samples, dict,
                                                    (size_t)dict_size, huf) != ZXC_OK)) {
        printf("  [FAIL] dictionary training (%lld)\n", (long long)dict_size);
        ok = 0;
    }
    ok = ok &&
         pin_pass(src, comp, cap, back, k_dict_block_size, 1, dict, (size_t)dict_size, huf, 0, got);
    if (ok) same = pin_check("k_pinned_dict", k_pinned_dict, got, 1, PIN_N_LEVELS) && same;
#else
    (void)k_pinned_dict;
    (void)k_dict_block_size;
#endif

    // Last, for the inputs above to keep their bytes.
    for (size_t in = 0; in < PIN_N_INPUTS; in++)
        pin_gen_far(src + in * PIN_INPUT_SIZE, PIN_INPUT_SIZE);
    ok = ok && pin_pass(src, comp, cap, back, k_block_sizes,
                        sizeof(k_block_sizes) / sizeof(k_block_sizes[0]), NULL, 0, NULL, 0, got);
    if (ok)
        same = pin_check("k_pinned_far", k_pinned_far, got + PIN_FAR_FIRST - 1, PIN_FAR_FIRST,
                         PIN_FAR_LEVELS) &&
               same;

    free(src);
    free(comp);
    free(back);
    free(dict);
    if (ok && same) printf("PASS\n\n");
    return ok && same;
}

/* Records of noise led by a low-entropy byte. Half the 16-byte rows start with 11
 * bytes of an earlier one, lead bytes included: the distance is a whole number of
 * rows and of lead cycles. */
static void pin_gen_led_records(uint8_t* buf, const size_t n, const size_t stride) {
    static const uint8_t k_lead[3] = {0x40, 0x20, 0x02};
    const size_t dist = 48 * stride;
    for (size_t i = 0; i < n; i++) {
        if (i >= dist && (i / 16) % 2 == 0 && i % 16 < 11)
            buf[i] = buf[i - dist];
        else if (i % stride == 0)
            buf[i] = k_lead[(i / stride) % 3];
        else
            buf[i] = (uint8_t)pin_rand();
    }
}

/* Issue #680: literals priced on a constant stride saw only the lead bytes, so
 * levels 6-7 rejected the short matches and stored the block RAW. Strides divide
 * the old step (128) or the next odd one (129). */
int test_encoder_record_data(void) {
    printf("=== TEST: Encoder - levels 6-7 keep short matches in record data ===\n");

    static const size_t k_strides[] = {3, 16, 43, 128, 129};
    const size_t n = ZXC_BLOCK_SIZE_DEFAULT;
    const size_t cap = zxc_compress_bound(n);
    uint8_t* const src = (uint8_t*)test_malloc(n);
    uint8_t* const comp = (uint8_t*)test_malloc(cap);
    uint8_t* const back = (uint8_t*)test_malloc(n);
    zxc_cctx* const cctx = zxc_create_cctx();
    zxc_dctx* const dctx = zxc_create_dctx();
    int ok = cctx && dctx;
    if (!ok) printf("  [FAIL] context setup\n");

    /* Every stride is run: one failing does not hide the others. */
    const int ready = ok;
    g_pin_rng = 0x5A58432D50494E32ULL;
    for (size_t s = 0; ready && s < sizeof(k_strides) / sizeof(k_strides[0]); s++) {
        pin_gen_led_records(src, n, k_strides[s]);
        for (int level = 6; level <= PIN_N_LEVELS; level++) {
            const int64_t c = zxc_cctx_set_param(cctx, ZXC_C_LEVEL, level) == ZXC_OK
                                  ? zxc_compress_cctx(cctx, src, n, comp, cap)
                                  : ZXC_ERROR_BAD_PARAM;
            if (c <= 0 || zxc_decompress_dctx(dctx, comp, (size_t)c, back, n) != (int64_t)n ||
                memcmp(back, src, n) != 0) {
                printf("  [FAIL] stride %zu, level %d: round trip (%lld)\n", k_strides[s], level,
                       (long long)c);
                ok = 0;
            } else if ((size_t)c > n - n / 6) {
                printf("  [FAIL] stride %zu, level %d: %lld of %zu bytes\n", k_strides[s], level,
                       (long long)c, n);
                ok = 0;
            }
        }
    }

    zxc_free_dctx(dctx);
    zxc_free_cctx(cctx);
    free(src);
    free(comp);
    free(back);
    if (ok) printf("PASS\n\n");
    return ok;
}

/* One archive of @p data at (@p level, @p block_size), into @p dst. */
static int64_t reuse_compress(zxc_cctx* cctx, const int level, const size_t block_size,
                              const uint8_t* data, uint8_t* dst, const size_t cap) {
    if (zxc_cctx_set_param(cctx, ZXC_C_LEVEL, level) != ZXC_OK ||
        zxc_cctx_set_param(cctx, ZXC_C_BLOCK_SIZE, (int64_t)block_size) != ZXC_OK)
        return ZXC_ERROR_BAD_PARAM;
    return zxc_compress_cctx(cctx, data, PIN_INPUT_SIZE, dst, cap);
}

#define REUSE_BLOCK_SIZE 16384
#define REUSE_DICT_SIZE 8192
#define REUSE_HEAD 4096    /* where the shared part starts */
#define REUSE_SHARED 1024  /* its size */
#define REUSE_PERIOD 40    /* above the distance floor */
#define REUSE_WINDOW 65536 /* a block the row parse of levels 4 and 5 takes */

#if TEST_HAS_DICT
/* One block of @p n bytes of @p data, with @p dict or none. */
static int64_t reuse_block(zxc_cctx* cctx, const uint8_t* dict, const uint8_t* data, const size_t n,
                           uint8_t* dst, const size_t cap) {
    if (zxc_cctx_set_dict(cctx, dict, dict ? REUSE_DICT_SIZE : 0, NULL) != ZXC_OK)
        return ZXC_ERROR_BAD_PARAM;
    return zxc_compress_block(cctx, data, n, dst, cap);
}
#endif

/* Levels 3 to 5 keep their own structures in the hash and chain tables:
 * whatever a context encoded before, it must write what a fresh one writes. */
int test_encoder_reused_context(void) {
    printf("=== TEST: Encoder - a reused context encodes like a fresh one ===\n");

    static const int k_before[] = {1, 3, 4, 5, 6};
    static const size_t k_block_sizes[] = {0 /* default */, 4096};
    const size_t cap = zxc_compress_bound(PIN_INPUT_SIZE);

    uint8_t* const src = (uint8_t*)test_malloc((size_t)PIN_N_INPUTS * PIN_INPUT_SIZE);
    uint8_t* const want = (uint8_t*)test_malloc((size_t)PIN_N_INPUTS * cap);
    uint8_t* const got = (uint8_t*)test_malloc(cap);
    int ok = 1;

    g_pin_rng = 0x5A58432D50494E31ULL;
    pin_gen_text(src, PIN_INPUT_SIZE);
    pin_gen_records(src + PIN_INPUT_SIZE, PIN_INPUT_SIZE);
    pin_gen_mixed(src + 2 * (size_t)PIN_INPUT_SIZE, PIN_INPUT_SIZE);

    for (int level = 3; ok && level <= 5; level++) {
        for (size_t b = 0; ok && b < sizeof(k_block_sizes) / sizeof(k_block_sizes[0]); b++) {
            const size_t bs = k_block_sizes[b];
            int64_t want_sz[PIN_N_INPUTS];
            for (size_t in = 0; in < PIN_N_INPUTS; in++) {
                zxc_cctx* const fresh = zxc_create_cctx();
                want_sz[in] = fresh ? reuse_compress(fresh, level, bs, src + in * PIN_INPUT_SIZE,
                                                     want + in * cap, cap)
                                    : ZXC_ERROR_MEMORY;
                zxc_free_cctx(fresh);
                ok = ok && want_sz[in] > 0;
            }

            zxc_cctx* const used = zxc_create_cctx();
            ok = ok && used;
            for (size_t k = 0; ok && k < sizeof(k_before) / sizeof(k_before[0]); k++) {
                for (size_t in = 0; ok && in < (size_t)PIN_N_INPUTS * PIN_N_INPUTS; in++) {
                    const uint8_t* const prev = src + (in / PIN_N_INPUTS) * PIN_INPUT_SIZE;
                    const size_t tgt = in % PIN_N_INPUTS;
                    ok = reuse_compress(used, k_before[k], bs, prev, got, cap) > 0;
                    const int64_t n =
                        ok ? reuse_compress(used, level, bs, src + tgt * PIN_INPUT_SIZE, got, cap)
                           : ZXC_ERROR_BAD_PARAM;
                    if (n != want_sz[tgt] || memcmp(got, want + tgt * cap, (size_t)n) != 0) {
                        printf(
                            "  [FAIL] level %d, block size %zu, input %zu after level %d: "
                            "%lld bytes, fresh context %lld\n",
                            level, bs, tgt, k_before[k], (long long)n, (long long)want_sz[tgt]);
                        ok = 0;
                    }
                }
            }
            zxc_free_cctx(used);
        }

#if TEST_HAS_DICT
        /* Block API, where a context survives a dictionary coming and going.
         * The third dictionary block rewinds the epoch: cur runs under the
         * epoch of prev, whose long table must not serve it. Both hold the
         * same bytes at REUSE_HEAD; prev indexes every position after them,
         * cur skips most and then repeats them. The dictionary is noise and
         * its blocks short, so that chain links cover a part of the table. */
        uint8_t* const blk = (uint8_t*)test_malloc(3 * REUSE_BLOCK_SIZE);
        uint8_t* const prev = blk + REUSE_BLOCK_SIZE;
        const uint8_t* const dict = prev + REUSE_BLOCK_SIZE;
        for (size_t i = 0; i < 3 * REUSE_BLOCK_SIZE; i++) blk[i] = (uint8_t)pin_rand();
        for (size_t i = REUSE_PERIOD; i < REUSE_HEAD; i++) prev[i] = prev[i - REUSE_PERIOD];
        memcpy(prev + REUSE_HEAD, blk + REUSE_HEAD, REUSE_SHARED);
        for (size_t i = REUSE_HEAD + REUSE_SHARED; i < REUSE_BLOCK_SIZE; i++)
            blk[i] = blk[REUSE_HEAD + i % REUSE_PERIOD];

        zxc_cctx* const fresh = zxc_create_cctx();
        zxc_cctx* const used = zxc_create_cctx();
        ok = ok && fresh && used && zxc_cctx_set_param(fresh, ZXC_C_LEVEL, level) == ZXC_OK &&
             zxc_cctx_set_param(used, ZXC_C_LEVEL, level) == ZXC_OK;
        const int64_t f =
            ok ? reuse_block(fresh, NULL, blk, REUSE_BLOCK_SIZE, want, cap) : ZXC_ERROR_BAD_PARAM;
        int64_t n = f;
        for (int step = 0; ok && n > 0 && step < 5; step++)
            n = (step == 2 || step == 4)
                    ? reuse_block(used, NULL, step == 2 ? prev : blk, REUSE_BLOCK_SIZE, got, cap)
                    : reuse_block(used, dict, src, 256, got, cap);
        if (ok && (n <= 0 || n != f || memcmp(got, want, (size_t)n) != 0)) {
            printf(
                "  [FAIL] level %d, block after dictionary blocks: %lld bytes, fresh context "
                "%lld\n",
                level, (long long)n, (long long)f);
            ok = 0;
        }
        zxc_free_cctx(fresh);
        zxc_free_cctx(used);
        free(blk);
#endif
    }

    /* Block API again, from one block of a window to the next, laid out the
     * same way. */
    uint8_t* const cur = (uint8_t*)test_malloc(2 * REUSE_WINDOW);
    uint8_t* const prev = cur + REUSE_WINDOW;
    for (size_t i = 0; i < 2 * REUSE_WINDOW; i++) cur[i] = (uint8_t)pin_rand();
    for (size_t i = REUSE_PERIOD; i < REUSE_HEAD; i++) prev[i] = prev[i - REUSE_PERIOD];
    memcpy(prev + REUSE_HEAD, cur + REUSE_HEAD, REUSE_SHARED);
    for (size_t i = REUSE_WINDOW / 2; i < REUSE_WINDOW; i++)
        cur[i] = cur[REUSE_HEAD + i % REUSE_PERIOD];

    for (int level = 3; ok && level <= 5; level++) {
        zxc_cctx* const fresh = zxc_create_cctx();
        zxc_cctx* const used = zxc_create_cctx();
        ok = fresh && used && zxc_cctx_set_param(fresh, ZXC_C_LEVEL, level) == ZXC_OK &&
             zxc_cctx_set_param(used, ZXC_C_LEVEL, level) == ZXC_OK;
        const int64_t f =
            ok ? zxc_compress_block(fresh, cur, REUSE_WINDOW, want, cap) : ZXC_ERROR_BAD_PARAM;
        int64_t n = ok ? zxc_compress_block(used, prev, REUSE_WINDOW, got, cap) : f;
        if (n > 0) n = zxc_compress_block(used, cur, REUSE_WINDOW, got, cap);
        if (ok && (n <= 0 || n != f || memcmp(got, want, (size_t)n) != 0)) {
            printf("  [FAIL] level %d, block after another block: %lld bytes, fresh context %lld\n",
                   level, (long long)n, (long long)f);
            ok = 0;
        }
        zxc_free_cctx(fresh);
        zxc_free_cctx(used);
    }
    free(cur);

    free(src);
    free(want);
    free(got);
    if (ok) printf("PASS\n\n");
    return ok;
}

#define END_RECORD 100
#define END_SIZE (800 * END_RECORD) /* a block the row parse of levels 4 and 5 takes */

/* Records that repeat at one offset, the last one broken a few bytes before the
 * end: the last match reaches the end of a source sized exactly, where a
 * sanitizer sees any read past it. */
int test_encoder_match_at_source_end(void) {
    printf("=== TEST: Encoder - a match that reaches the end of the source ===\n");

    const size_t cap = zxc_compress_bound(END_SIZE);
    uint8_t* const src = (uint8_t*)test_malloc(END_SIZE);
    uint8_t* const comp = (uint8_t*)test_malloc(cap);
    uint8_t* const back = (uint8_t*)test_malloc(END_SIZE);
    int ok = 1;

    g_pin_rng = 0x5A58432D454E4431ULL;
    for (size_t tail = 9; ok && tail < 40; tail++) {
        for (size_t i = 0; i < END_RECORD; i++) src[i] = (uint8_t)pin_rand();
        for (size_t r = END_RECORD; r < END_SIZE; r += END_RECORD) {
            memcpy(src + r, src + r - END_RECORD, END_RECORD);
            const size_t col = (pin_rand() & 1) ? END_RECORD - tail - 1 : pin_rand() % END_RECORD;
            src[r + col] = (uint8_t)pin_rand();
        }
        src[END_SIZE - tail - 1] ^= 0x55;

        for (int level = 3; ok && level <= 5; level++) {
            const int64_t n = zxc_compress(src, END_SIZE, comp, cap, level);
            ok = n > 0 && zxc_decompress(comp, (size_t)n, back, END_SIZE) == END_SIZE &&
                 memcmp(src, back, END_SIZE) == 0;
            if (!ok) printf("  [FAIL] level %d, last match of %zu bytes\n", level, tail);
        }
    }

    free(src);
    free(comp);
    free(back);
    if (ok) printf("PASS\n\n");
    return ok;
}
