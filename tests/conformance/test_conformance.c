// SPDX-License-Identifier: BSD-3-Clause
/*
 * ZXC - High-performance lossless compression
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

#include "../../include/zxc_buffer.h"
#include "../../include/zxc_dict.h"
#include "../../include/zxc_error.h"
#include "../../include/zxc_seekable.h"
#include "../../include/zxc_stream.h"
#include "../format/vector_io.h"
#include "invalid_cases.h"
#include "valid_cases.h"

/* ---------- helpers ------------------------------------------------------ */

/* Returned by a check that cannot run in this build. */
#define TEST_SKIPPED 2

static int file_exists(const char* path) {
#ifdef _WIN32
    DWORD attr = GetFileAttributesA(path);
    return attr != INVALID_FILE_ATTRIBUTES;
#else
    struct stat st;
    return stat(path, &st) == 0;
#endif
}

#ifndef _WIN32
static int has_suffix(const char* s, const char* suffix) {
    size_t slen = strlen(s), xlen = strlen(suffix);
    if (slen < xlen) return 0;
    return memcmp(s + slen - xlen, suffix, xlen) == 0;
}
#endif

/* ---------- valid vector test -------------------------------------------- */

/* Reads a seekable vector's last block through the random-access path.
 *
 * Whole-archive decompression walks the blocks in order and never consults the
 * seek table. The last block is the one worth seeking to: past ZXC_SEEK_GROUP
 * blocks it sits in the second group, so reaching it means resolving that
 * group's anchor. Returns 1 on success. */
static int check_seekable_vector(const char* zxc_path, const uint8_t* comp, const size_t comp_sz,
                                 const uint8_t* expected, const size_t expected_sz,
                                 const void* dict, const size_t dict_size, const void* dict_huf) {
    zxc_seekable* s = zxc_seekable_open(comp, comp_sz);
    if (!s) {
        fprintf(stderr, "FAIL: %s  header announces a seek table but open failed\n", zxc_path);
        return 0;
    }
    zxc_seekable_set_checksum(s, 1);
    if (dict) zxc_seekable_set_dict(s, dict, dict_size, dict_huf);

    int ok = 1;
    const uint64_t nblocks = zxc_seekable_get_num_blocks(s);
    const uint32_t last_sz = nblocks ? zxc_seekable_get_block_decomp_size(s, nblocks - 1) : 0;

    if (expected_sz == 0) {
        if (nblocks != 0) {
            fprintf(stderr, "FAIL: %s  empty archive lists %llu blocks\n", zxc_path,
                    (unsigned long long)nblocks);
            ok = 0;
        }
    } else if (nblocks == 0 || last_sz == 0 || last_sz > expected_sz) {
        fprintf(stderr, "FAIL: %s  %llu blocks, last decompresses to %u of %zu bytes\n", zxc_path,
                (unsigned long long)nblocks, last_sz, expected_sz);
        ok = 0;
    } else {
        const uint64_t offset = expected_sz - last_sz;
        uint8_t* out = (uint8_t*)malloc(last_sz);
        if (!out) {
            fprintf(stderr, "FAIL: %s  OOM\n", zxc_path);
            ok = 0;
        } else {
            const int64_t got = zxc_seekable_decompress_range(s, out, last_sz, offset, last_sz);
            if (got != (int64_t)last_sz) {
                fprintf(stderr, "FAIL: %s  seek to block %llu -> %s\n", zxc_path,
                        (unsigned long long)nblocks - 1,
                        got < 0 ? zxc_error_name((int)got) : "short read");
                ok = 0;
            } else if (memcmp(out, expected + offset, last_sz) != 0) {
                fprintf(stderr, "FAIL: %s  seek to block %llu returned another block's bytes\n",
                        zxc_path, (unsigned long long)nblocks - 1);
                ok = 0;
            }
            free(out);
        }
    }

    zxc_seekable_free(s);
    return ok;
}

/**
 * @brief Searches for a .zxd dictionary file in the same directory as @p zxc_path
 *        whose dict_id matches @p target_id. Returns the loaded content (caller frees)
 *        and, via @p huf_out, the shared literal Huffman table carried by the .zxd.
 */
static uint8_t* find_dict_for_id(const char* zxc_path, uint32_t target_id, const void** content_out,
                                 size_t* content_size_out, const void** huf_out) {
    /* Derive directory from zxc_path */
    char dir[512];
    size_t plen = strlen(zxc_path);
    if (plen >= sizeof(dir)) plen = sizeof(dir) - 1;
    memcpy(dir, zxc_path, plen);
    dir[plen] = '\0';
    char* sep = strrchr(dir, '/');
    if (sep)
        *(sep + 1) = '\0';
    else
        snprintf(dir, sizeof(dir), "./");

#ifdef _WIN32
    char pattern[sizeof(dir) + sizeof("*.zxd")];
    snprintf(pattern, sizeof(pattern), "%s*.zxd", dir);
    WIN32_FIND_DATAA fd;
    HANDLE hf = FindFirstFileA(pattern, &fd);
    if (hf == INVALID_HANDLE_VALUE) return NULL;
    do {
        char path[1024];
        const int n = snprintf(path, sizeof(path), "%s%s", dir, fd.cFileName);
        if (n < 0 || (size_t)n >= sizeof(path)) continue;
        size_t sz = 0;
        uint8_t* buf = vio_read_file(path, &sz);
        uint32_t id = 0;
        if (buf && zxc_dict_load(buf, sz, content_out, content_size_out, huf_out, &id) == ZXC_OK &&
            id == target_id) {
            FindClose(hf);
            return buf;
        }
        free(buf);
    } while (FindNextFileA(hf, &fd));
    FindClose(hf);
#else
    DIR* dp = opendir(dir);
    if (!dp) return NULL;
    const struct dirent* ent;
    while ((ent = readdir(dp)) != NULL) {
        if (!has_suffix(ent->d_name, ".zxd")) continue;
        char path[1024];
        const int n = snprintf(path, sizeof(path), "%s%s", dir, ent->d_name);
        if (n < 0 || (size_t)n >= sizeof(path)) continue;
        size_t sz = 0;
        uint8_t* buf = vio_read_file(path, &sz);
        uint32_t id = 0;
        if (buf && zxc_dict_load(buf, sz, content_out, content_size_out, huf_out, &id) == ZXC_OK &&
            id == target_id) {
            closedir(dp);
            return buf;
        }
        free(buf);
    }
    closedir(dp);
#endif
    return NULL;
}

static int test_valid_vector(const char* zxc_path, const char* expected_path) {
    size_t comp_sz = 0, expected_sz = 0;
    uint8_t* comp = vio_read_file(zxc_path, &comp_sz);
    uint8_t* expected = vio_read_file(expected_path, &expected_sz);

    if (!comp) {
        fprintf(stderr, "FAIL: cannot read %s\n", zxc_path);
        free(expected);
        return 0;
    }
    if (!expected) {
        fprintf(stderr, "FAIL: cannot read %s\n", expected_path);
        free(comp);
        return 0;
    }

    /* Auto-detect dictionary: if the archive needs one, whatever its id, find the .zxd */
    const void* dict = NULL;
    size_t dict_size = 0;
    const void* dict_huf = NULL;
    uint8_t* dict_buf = NULL;
    const uint32_t did = zxc_get_dict_id(comp, comp_sz);
#ifdef ZXC_NO_DICT
    /* No dictionary support: every decoder must refuse the vector as such. */
    if (zxc_requires_dict(comp, comp_sz) == 1) {
        const size_t cap = expected_sz ? expected_sz : 1;
        uint8_t* const out = (uint8_t*)malloc(cap);
        const int64_t r = out ? zxc_decompress(comp, comp_sz, out, cap) : ZXC_ERROR_MEMORY;
        int64_t rs = ZXC_ERROR_MEMORY, rk = ZXC_ERROR_MEMORY;
        FILE* const in = tmpfile();
        FILE* const sink = tmpfile();
        if (in && sink && fwrite(comp, 1, comp_sz, in) == comp_sz && fseek(in, 0, SEEK_SET) == 0)
            rs = zxc_stream_decompress(in, sink, NULL);
        if (in) fclose(in);
        if (sink) fclose(sink);
        /* The seekable reader only for a vector with a seek table, and it must open. */
        zxc_frame_info_t fi;
        const int seekable =
            zxc_get_frame_info(comp, comp_sz, &fi, sizeof(fi)) == ZXC_OK && fi.has_seek_table;
        if (seekable) {
            zxc_seekable* const s = zxc_seekable_open(comp, comp_sz);
            rk = s ? (out ? zxc_seekable_decompress_range(s, out, cap, 0, expected_sz)
                          : ZXC_ERROR_MEMORY)
                   : ZXC_ERROR_NULL_INPUT;
            zxc_seekable_free(s);
        }
        /* An empty range reads no frame: 0 before any dictionary check. */
        const int seek_ok =
            !seekable || rk == ZXC_ERROR_DICT_UNSUPPORTED || (expected_sz == 0 && rk == 0);
        const int rejected =
            r == ZXC_ERROR_DICT_UNSUPPORTED && rs == ZXC_ERROR_DICT_UNSUPPORTED && seek_ok;
        if (!rejected)
            fprintf(stderr, "FAIL: %s  no-dict build: buffer %lld, stream %lld, seekable %lld\n",
                    zxc_path, (long long)r, (long long)rs, seekable ? (long long)rk : 0LL);
        free(out);
        free(comp);
        free(expected);
        return rejected;
    }
#endif
    if (zxc_requires_dict(comp, comp_sz) == 1) {
        dict_buf = find_dict_for_id(zxc_path, did, &dict, &dict_size, &dict_huf);
        if (!dict_buf) {
            fprintf(stderr, "FAIL: %s  requires dict 0x%08X but no matching .zxd found\n", zxc_path,
                    did);
            free(comp);
            free(expected);
            return 0;
        }
    }

    int ok = 1;

    uint64_t dec_sz = zxc_get_decompressed_size(comp, comp_sz);

    if (dec_sz != expected_sz) {
        fprintf(stderr, "FAIL: %s  size mismatch: got %llu, expected %zu\n", zxc_path,
                (unsigned long long)dec_sz, expected_sz);
        ok = 0;
    } else {
        uint8_t* output = malloc(dec_sz ? (size_t)dec_sz : 1);
        if (!output) {
            fprintf(stderr, "FAIL: %s  OOM\n", zxc_path);
            ok = 0;
        } else {
            /* A vector that stores checksums only proves the block-checksum
             * rules if the decoder is asked to check them; the parameter is a
             * no-op on vectors carrying none. Same reason as test_invalid_vector. */
            zxc_dctx* const dctx = zxc_create_dctx();
            int64_t result = dctx ? zxc_dctx_set_param(dctx, ZXC_D_CHECKSUM, 1) : ZXC_ERROR_MEMORY;
            if (result == ZXC_OK && dict)
                result = zxc_dctx_set_dict(dctx, dict, dict_size, dict_huf);
            if (result == ZXC_OK)
                result = zxc_decompress_dctx(dctx, comp, comp_sz, output, (size_t)dec_sz);
            zxc_free_dctx(dctx);
            if (result < 0) {
                fprintf(stderr, "FAIL: %s  decompress failed: %s\n", zxc_path,
                        zxc_error_name((int)result));
                ok = 0;
            } else if ((size_t)result != expected_sz) {
                fprintf(stderr, "FAIL: %s  output size %lld != expected %zu\n", zxc_path,
                        (long long)result, expected_sz);
                ok = 0;
            } else if (memcmp(output, expected, expected_sz) != 0) {
                fprintf(stderr, "FAIL: %s  output content mismatch\n", zxc_path);
                ok = 0;
            }
            free(output);
        }
    }

    if (ok && comp_sz >= ZXC_FILE_HEADER_SIZE && (comp[6] & ZXC_FILE_FLAG_HAS_SEEK_TABLE))
        ok = check_seekable_vector(zxc_path, comp, comp_sz, expected, expected_sz, dict, dict_size,
                                   dict_huf);

    free(dict_buf);
    free(comp);
    free(expected);
    return ok;
}

/* ---------- invalid vector test ------------------------------------------ */

/* Matches a vector path against the table by file stem. Returns 1 on hit. */
static const invalid_expect_t* expect_for(const char* zxc_path) {
    const char* base = strrchr(zxc_path, '/');
#ifdef _WIN32
    const char* bs = strrchr(zxc_path, '\\');
    if (bs && (!base || bs > base)) base = bs;
#endif
    base = base ? base + 1 : zxc_path;

    const size_t len = strlen(base);
    if (len < 4 || strcmp(base + len - 4, ".zxc") != 0) return NULL;
    const size_t stem = len - 4;

    for (size_t i = 0; i < INVALID_EXPECT_COUNT; i++) {
        if (strlen(INVALID_EXPECT[i].name) == stem &&
            strncmp(INVALID_EXPECT[i].name, base, stem) == 0)
            return &INVALID_EXPECT[i];
    }
    return NULL;
}

/* The block API sizes its buffers from the capacity: a defect the frame decoder
 * rejects must not slip through a larger one. */
static int check_block_api(const char* zxc_path, const uint8_t* comp, const size_t comp_sz,
                           const int want) {
    const size_t caps[] = {ZXC_BLOCK_SIZE_MIN, ZXC_BLOCK_SIZE_MAX, ZXC_BLOCK_SIZE_MAX + 1,
                           (size_t)zxc_decompress_block_bound(ZXC_BLOCK_SIZE_MAX)};
    const size_t max_cap = caps[sizeof caps / sizeof caps[0] - 1];
    if (comp_sz < BLK0 + ZXC_BLOCK_HEADER_SIZE) return 0;
    const size_t blk_sz = ZXC_BLOCK_HEADER_SIZE + zxc_le32(comp + BLK0 + 3);
    uint8_t* const out = malloc(max_cap);
    zxc_dctx* const dctx = zxc_create_dctx();
    int ok = out && dctx && blk_sz <= comp_sz - BLK0;
    for (size_t i = 0; ok && i < sizeof caps / sizeof caps[0]; i++) {
        const int64_t got = zxc_decompress_block(dctx, comp + BLK0, blk_sz, out, caps[i]);
        if (got != want) {
            fprintf(stderr, "FAIL: %s  block API, capacity %zu: got %lld, expected %s\n", zxc_path,
                    caps[i], (long long)got, zxc_error_name(want));
            ok = 0;
        }
    }
    zxc_free_dctx(dctx);
    free(out);
    return ok;
}

static int test_invalid_vector(const char* zxc_path, const char* valid_dir) {
    size_t comp_sz = 0;
    uint8_t* comp = vio_read_file(zxc_path, &comp_sz);
    if (!comp) {
        fprintf(stderr, "FAIL: cannot read %s\n", zxc_path);
        return 0;
    }

    const invalid_expect_t* exp = expect_for(zxc_path);
    if (!exp) {
        fprintf(stderr, "FAIL: %s  has no entry in INVALID_EXPECT\n", zxc_path);
        free(comp);
        return 0;
    }

    /* A sequential decode ignores the table; open reads no entry either, the
     * first access to the block does. */
    if (exp->via_seekable) {
        char good[2048];
        snprintf(good, sizeof good, "%s/seekable_4blocks.zxc", valid_dir);
        size_t good_n = 0;
        uint8_t* good_buf = vio_read_file(good, &good_n);
        zxc_seekable* control = good_buf ? zxc_seekable_open(good_buf, good_n) : NULL;
        free(good_buf);
        if (!control) {
            fprintf(stderr, "FAIL: %s  seekable open rejects a well-formed archive too\n",
                    zxc_path);
            free(comp);
            return 0;
        }
        zxc_seekable_free(control);

        zxc_seekable* s = zxc_seekable_open(comp, comp_sz);
        const int opened = s != NULL;
        uint8_t first;
        const int64_t got = opened ? zxc_seekable_decompress_range(s, &first, 1, 0, 1) : 0;
        zxc_seekable_free(s);
        if (!opened || got != ZXC_ERROR_CORRUPT_DATA) {
            fprintf(stderr, "FAIL: %s  forged seek entry: open %s, block 0 read -> %lld\n",
                    zxc_path, opened ? "ok" : "refused", (long long)got);
            free(comp);
            return 0;
        }
        free(comp);
        return 1;
    }

    int ok = 1;

    uint64_t dec_sz = zxc_get_decompressed_size(comp, comp_sz);
    const size_t scratch_cap = 1U << 20;
    const size_t out_cap = (dec_sz > 0 && dec_sz <= scratch_cap) ? (size_t)dec_sz : scratch_cap;

    uint8_t* output = malloc(out_cap);
    if (output) {
        /* Verify with checksum enabled so checksum/payload-corruption
         * vectors are caught (verification needs both the file flag and
         * this parameter; see zxc_decompress_block in zxc_dispatch.c). */
        zxc_dctx* const dctx = zxc_create_dctx();
        if (!dctx || zxc_dctx_set_param(dctx, ZXC_D_CHECKSUM, 1) != ZXC_OK) {
            fprintf(stderr, "FAIL: %s  cannot create a decompression context\n", zxc_path);
            zxc_free_dctx(dctx);
            free(output);
            free(comp);
            return 0;
        }
        const void* io_dict = NULL;
        size_t io_dict_size = 0;
        const void* io_dict_huf = NULL;

        /* Some defects sit past an earlier gate: a forged dict_id is only
         * reachable once a dictionary is actually offered. */
        uint8_t* dict_buf = NULL;
#ifdef ZXC_NO_DICT
        /* No dictionary support: the defect is out of reach. */
        if (exp->dict) {
            printf("  SKIP: %s  (built without dictionary support)\n", zxc_path);
            zxc_free_dctx(dctx);
            free(output);
            free(comp);
            return TEST_SKIPPED;
        }
#endif
        if (exp->dict) {
            char dpath[2048];
            snprintf(dpath, sizeof dpath, "%s/%s", valid_dir, exp->dict);
            size_t dsz = 0;
            dict_buf = vio_read_file(dpath, &dsz);
            if (!dict_buf ||
                zxc_dict_load(dict_buf, dsz, &io_dict, &io_dict_size, &io_dict_huf, NULL) != 0 ||
                zxc_dctx_set_dict(dctx, io_dict, io_dict_size, io_dict_huf) != ZXC_OK) {
                fprintf(stderr, "FAIL: %s  cannot load %s\n", zxc_path, dpath);
                zxc_free_dctx(dctx);
                free(dict_buf);
                free(output);
                free(comp);
                return 0;
            }
        }

        int64_t result = zxc_decompress_dctx(dctx, comp, comp_sz, output, out_cap);
        zxc_free_dctx(dctx);
        free(dict_buf);
        if (result >= 0) {
            fprintf(stderr, "FAIL: %s  should be rejected but decoded %lld bytes\n", zxc_path,
                    (long long)result);
            ok = 0;
        } else {
            int want = exp->expected;
#ifdef ZXC_NO_DICT
            /* No dictionary support: a missing dictionary is reported as such. */
            if (want == ZXC_ERROR_DICT_REQUIRED) want = ZXC_ERROR_DICT_UNSUPPORTED;
#endif
            if ((int)result != want) {
                fprintf(stderr, "FAIL: %s  rejected as %s, expected %s\n", zxc_path,
                        zxc_error_name((int)result), zxc_error_name(want));
                ok = 0;
            }
        }
        free(output);
        if (ok && exp->block_api) ok = check_block_api(zxc_path, comp, comp_sz, exp->expected);
    } else {
        fprintf(stderr, "FAIL: %s  out of memory\n", zxc_path);
        ok = 0;
    }

    free(comp);
    return ok;
}

/* ---------- portable directory scanner ----------------------------------- */

typedef struct {
    char** names;
    size_t count;
    size_t capacity;
} name_list_t;

static void name_list_add(name_list_t* l, const char* name) {
    if (l->count >= l->capacity) {
        l->capacity = l->capacity ? l->capacity * 2 : 64;
        l->names = realloc(l->names, l->capacity * sizeof(char*));
    }
#ifdef _WIN32
    l->names[l->count++] = _strdup(name);
#else
    l->names[l->count++] = strdup(name);
#endif
}

static int name_cmp(const void* a, const void* b) {
    return strcmp(*(const char* const*)a, *(const char* const*)b);
}

static void name_list_sort(name_list_t* l) {
    if (l->count > 1) qsort(l->names, l->count, sizeof(char*), name_cmp);
}

static void name_list_free(name_list_t* l) {
    for (size_t i = 0; i < l->count; i++) free(l->names[i]);
    free(l->names);
    l->names = NULL;
    l->count = l->capacity = 0;
}

static int list_zxc_files(const char* dir, name_list_t* out) {
#ifdef _WIN32
    char pattern[512];
    snprintf(pattern, sizeof pattern, "%s\\*.zxc", dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return -1;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) name_list_add(out, fd.cFileName);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    DIR* d = opendir(dir);
    if (!d) return -1;
    const struct dirent* ent;
    while ((ent = readdir(d)) != NULL) {
        if (has_suffix(ent->d_name, ".zxc")) name_list_add(out, ent->d_name);
    }
    closedir(d);
#endif
    name_list_sort(out);
    return 0;
}

/* Look up a valid vector's recipe by file stem, or NULL. */
static const valid_case_t* valid_case_for(const char* stem) {
    for (size_t i = 0; i < VALID_CASE_COUNT; i++)
        if (strcmp(VALID_CASES[i].name, stem) == 0) return &VALID_CASES[i];
    return NULL;
}

/* ---------- recipe reproduction ------------------------------------------ */

/* Returns 1 if @p comp decodes to the @p n bytes of @p want. */
static int decodes_to(const uint8_t* comp, const size_t comp_sz, const uint8_t* want,
                      const size_t n, const void* dict, const size_t dict_size,
                      const void* dict_huf) {
    uint8_t* const out = (uint8_t*)malloc(n ? n : 1);
    zxc_dctx* const dctx = zxc_create_dctx();
    int64_t r = (out && dctx) ? zxc_dctx_set_param(dctx, ZXC_D_CHECKSUM, 1) : ZXC_ERROR_MEMORY;
    if (r == ZXC_OK && dict) r = zxc_dctx_set_dict(dctx, dict, dict_size, dict_huf);
    if (r == ZXC_OK) r = zxc_decompress_dctx(dctx, comp, comp_sz, out, n);
    const int ok = r >= 0 && (size_t)r == n && (n == 0 || memcmp(out, want, n) == 0);
    zxc_free_dctx(dctx);
    free(out);
    return ok;
}

/* The corpus is frozen and the encoder is not: a better parse gives the recipe
 * other bytes, which is reported and passes. What must hold: the recipe still
 * round-trips, under the committed file header - block size, checksum, dict and
 * seek table are the recipe's, so a vector recut with other ones is caught.
 * The level leaves no mark there and is not checked. */
static int test_recipe(const char* valid_dir, const valid_case_t* vc) {
    char path[2048];
    int ok = 0;

#ifdef ZXC_NO_DICT
    /* No dictionary support: the recipe cannot be replayed. */
    if (vc->dict) {
        printf("  SKIP: %s  (built without dictionary support)\n", vc->name);
        return TEST_SKIPPED;
    }
#endif

    snprintf(path, sizeof path, "%s/%s.expected", valid_dir, vc->name);
    size_t in_size = 0;
    uint8_t* input = vio_read_file(path, &in_size);
    if (!input) {
        fprintf(stderr, "FAIL: %s  cannot read %s\n", vc->name, path);
        return 0;
    }

    snprintf(path, sizeof path, "%s/%s.zxc", valid_dir, vc->name);
    size_t ref_size = 0;
    uint8_t* ref = vio_read_file(path, &ref_size);
    if (!ref) {
        fprintf(stderr, "FAIL: %s  declared in VALID_CASES but the archive is missing\n", vc->name);
        free(input);
        return 0;
    }

    /* The .zxd carries the content and its Huffman table; both feed the dict_id. */
    const void* dict = NULL;
    size_t dict_size = 0;
    const void* dict_huf = NULL;
    uint8_t* dict_buf = NULL;
    int dict_ok = 1;
    if (vc->dict) {
        snprintf(path, sizeof path, "%s/%s", valid_dir, vc->dict);
        size_t dict_file_size = 0;
        dict_buf = vio_read_file(path, &dict_file_size);
        dict_ok = dict_buf &&
                  zxc_dict_load(dict_buf, dict_file_size, &dict, &dict_size, &dict_huf, NULL) == 0;
        if (!dict_ok) fprintf(stderr, "FAIL: %s  cannot load dictionary %s\n", vc->name, vc->dict);
    }

    if (dict_ok) {
        size_t cap = zxc_compress_bound(in_size) + 4096;
        uint8_t* out = (uint8_t*)malloc(cap);
        if (!out) {
            fprintf(stderr, "FAIL: %s  OOM\n", vc->name);
        } else {
            int64_t csize =
                recipe_compress(&vc->opts, dict, dict_size, dict_huf, input, in_size, out, cap);
            if (csize <= 0) {
                fprintf(stderr, "FAIL: %s  compress -> %s\n", vc->name, zxc_error_name((int)csize));
            } else if (ref_size < ZXC_FILE_HEADER_SIZE || csize < ZXC_FILE_HEADER_SIZE ||
                       memcmp(out, ref, ZXC_FILE_HEADER_SIZE) != 0) {
                fprintf(stderr,
                        "FAIL: %s  file header is not its recipe's (block %zu KB%s%s):\n"
                        "        fix valid_cases.h, or restore the vector\n",
                        vc->name, vc->opts.block_size / 1024U,
                        vc->opts.checksum_enabled ? ", checksum" : "",
                        vc->opts.seekable ? ", seekable" : "");
            } else if (!decodes_to(out, (size_t)csize, input, in_size, dict, dict_size, dict_huf)) {
                fprintf(stderr, "FAIL: %s  recipe output does not decode to its .expected\n",
                        vc->name);
            } else if ((out[6] & ZXC_FILE_FLAG_HAS_SEEK_TABLE) &&
                       !check_seekable_vector(vc->name, out, (size_t)csize, input, in_size, dict,
                                              dict_size, dict_huf)) {
                // The whole-archive decode above never reads the seek table.
            } else {
                if ((size_t)csize != ref_size || memcmp(out, ref, ref_size) != 0)
                    printf("  NOTE: %s  encoder moved on: committed %zu bytes, recipe %lld\n",
                           vc->name, ref_size, (long long)csize);
                ok = 1;
            }
            free(out);
        }
    }

    free(dict_buf);
    free(ref);
    free(input);
    return ok;
}

/* The error-code table says each vector still fails for its own reason; this
 * says each is still the archive its recipe describes. Without it they drifted:
 * the committed vectors were an older encoder's output. */
static int test_invalid_recipe(const char* invalid_dir, invalid_bases_t* bases, const char* name) {
    uint8_t* want = NULL;
    size_t want_n = 0;
    if (!build_invalid(bases, name, &want, &want_n)) {
        fprintf(stderr, "FAIL: %s  cannot be rebuilt from invalid_cases.h\n", name);
        return 0;
    }

    char path[2048];
    snprintf(path, sizeof path, "%s/%s.zxc", invalid_dir, name);
    size_t have_n = 0;
    uint8_t* have = vio_read_file(path, &have_n);
    int ok = 0;
    if (!have) {
        fprintf(stderr, "FAIL: %s  declared generated but missing\n", name);
    } else if (have_n != want_n || memcmp(have, want, want_n) != 0) {
        fprintf(stderr,
                "FAIL: %s  does not match its recipe (committed %zu bytes, recipe %zu)\n"
                "        regenerate with zxc_invalid_gen, or fix invalid_cases.h\n",
                name, have_n, want_n);
    } else {
        ok = 1;
    }
    free(have);
    free(want);
    return ok;
}

/* ---------- per-version corpus ------------------------------------------- */

/* Oldest format a decoder must still read: v9 is frozen as of 1.0 (FORMAT.md
 * Sec 10.3), so a version-N build decodes every corpus from v9 to vN. */
#define CONFORMANCE_OLDEST_VERSION 9U

typedef struct {
    int passed, failed, skipped, total;
} tally_t;

static void tally(tally_t* t, const int ok) {
    t->total++;
    if (ok == TEST_SKIPPED)
        t->skipped++;
    else if (ok)
        t->passed++;
    else
        t->failed++;
}

/* Decodes the valid vectors of <root>/v<version>/ and checks the invalid ones are
 * rejected. Recipes describe what the current encoder writes, so only the current
 * corpus is held to them, the valid ones up to the encoder's choices. Returns 0 when a directory is
 * missing. */
static int test_corpus(const char* root, const unsigned version, tally_t* t) {
    const int current = version == (unsigned)ZXC_FILE_FORMAT_VERSION;
    char valid_dir[512], invalid_dir[512];
    snprintf(valid_dir, sizeof valid_dir, "%s/v%u/valid", root, version);
    snprintf(invalid_dir, sizeof invalid_dir, "%s/v%u/invalid", root, version);

    {
        char vpath[1024];
        snprintf(vpath, sizeof vpath, "%s/v%u/FORMAT_VERSION", root, version);
        size_t vn = 0;
        uint8_t* vbuf = vio_read_file(vpath, &vn);
        const long declared = vbuf ? strtol((const char*)vbuf, NULL, 10) : -1;
        free(vbuf);
        if (declared != (long)version)
            fprintf(stderr, "FAIL: %s declares version %ld, expected %u\n", vpath, declared,
                    version);
        tally(t, declared == (long)version);
    }

    /* --- Valid vectors --- */
    printf("=== Valid vectors (%s) ===\n", valid_dir);
    {
        name_list_t zxc_files = {0};
        if (list_zxc_files(valid_dir, &zxc_files) < 0) {
            fprintf(stderr, "Cannot open %s\n", valid_dir);
            return 0;
        }

        for (size_t i = 0; i < zxc_files.count; i++) {
            char zxc_path[1024], exp_path[1024];
            snprintf(zxc_path, sizeof zxc_path, "%s/%s", valid_dir, zxc_files.names[i]);

            char stem[256];
            snprintf(stem, sizeof stem, "%s", zxc_files.names[i]);
            stem[strlen(stem) - 4] = '\0';

            snprintf(exp_path, sizeof exp_path, "%s/%s.expected", valid_dir, stem);

            int ok = 0;
            /* Checked before the .expected lookup, so a stray archive cannot
             * slip past by simply not having one. */
            if (current && !valid_case_for(stem)) {
                fprintf(stderr, "FAIL: %s  has no entry in VALID_CASES\n", stem);
            } else if (!file_exists(exp_path)) {
                fprintf(stderr, "FAIL: %s  has no .expected file\n", stem);
            } else if (test_valid_vector(zxc_path, exp_path)) {
                printf("  PASS: %s\n", stem);
                ok = 1;
            }
            tally(t, ok);
        }

        name_list_free(&zxc_files);
    }

    /* --- Invalid vectors --- */
    printf("\n=== Invalid vectors (%s) ===\n", invalid_dir);
    {
        name_list_t zxc_files = {0};
        if (list_zxc_files(invalid_dir, &zxc_files) < 0) {
            fprintf(stderr, "Cannot open %s\n", invalid_dir);
            return 0;
        }

        for (size_t i = 0; i < zxc_files.count; i++) {
            char zxc_path[1024];
            snprintf(zxc_path, sizeof zxc_path, "%s/%s", invalid_dir, zxc_files.names[i]);

            char stem[256];
            snprintf(stem, sizeof stem, "%s", zxc_files.names[i]);
            stem[strlen(stem) - 4] = '\0';

            const int ok = test_invalid_vector(zxc_path, valid_dir);
            if (ok == 1) printf("  PASS: %s  (correctly rejected)\n", stem);
            tally(t, ok);
        }

        name_list_free(&zxc_files);
    }

    if (!current) {
        printf("\n");
        return 1;
    }

    /* --- Valid vector recipes --- */
    printf("\n=== Valid vector recipes (%s) ===\n", valid_dir);
    for (size_t i = 0; i < VALID_CASE_COUNT; i++) {
        const int ok = test_recipe(valid_dir, &VALID_CASES[i]);
        if (ok == 1) printf("  PASS: %s\n", VALID_CASES[i].name);
        tally(t, ok);
    }

    /* --- Invalid vector recipes --- */
    printf("\n=== Invalid vector recipes (%s) ===\n", invalid_dir);
    {
        invalid_bases_t bases = {0};
        for (size_t i = 0; i < INVALID_EXPECT_COUNT; i++) {
            if (!INVALID_EXPECT[i].generated) continue;
            const int ok = test_invalid_recipe(invalid_dir, &bases, INVALID_EXPECT[i].name);
            if (ok) printf("  PASS: %s\n", INVALID_EXPECT[i].name);
            tally(t, ok);
        }
        invalid_bases_free(&bases);
    }

    /* Every declared vector must exist */
    for (size_t i = 0; i < INVALID_EXPECT_COUNT; i++) {
        char p[1024];
        snprintf(p, sizeof p, "%s/%s.zxc", invalid_dir, INVALID_EXPECT[i].name);
        const int ok = file_exists(p);
        if (!ok)
            fprintf(stderr, "FAIL: %s declared in INVALID_EXPECT but the vector is missing\n",
                    INVALID_EXPECT[i].name);
        tally(t, ok);
    }
    return 1;
}

/* ---------- main --------------------------------------------------------- */

int main(int argc, char** argv) {
    const char* root = "tests/conformance";
    if (argc > 1) root = argv[1];

    tally_t t = {0};
    for (unsigned v = CONFORMANCE_OLDEST_VERSION; v <= (unsigned)ZXC_FILE_FORMAT_VERSION; v++) {
        if (!test_corpus(root, v, &t)) return 1;
    }

    /* --- Summary --- */
    printf("\n=== Summary ===\n");
    printf("Total: %d  Passed: %d  Failed: %d  Skipped: %d\n", t.total, t.passed, t.failed,
           t.skipped);

    if (t.failed > 0) {
        printf("CONFORMANCE TESTS FAILED.\n");
        return 1;
    }

    printf("ALL CONFORMANCE TESTS PASSED.\n");
    return 0;
}
