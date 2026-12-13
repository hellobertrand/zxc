/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * ZXC - High-performance lossless compression
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */

#ifndef ZXC_TEST_COMMON_H
#define ZXC_TEST_COMMON_H

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _MSC_VER
#include <io.h>
#include <share.h>
#endif

#include "../../include/zxc_buffer.h"
#include "../../include/zxc_error.h"
#include "../../include/zxc_pstream.h"
#include "../../include/zxc_seekable.h"
#include "../../include/zxc_stream.h"
#include "../../src/lib/zxc_internal.h"

/* Declarative test-table entry: TEST_CASE(test_foo) -> { "test_foo", test_foo }.
 * TEST_CASE_DICT: the test installs a dictionary, skipped under ZXC_NO_DICT. */
#define TEST_CASE(fn) {#fn, fn, 0}
/* Exit code of a run whose tests were all skipped: CTest and Meson report it. */
#define TEST_SKIP_EXIT_CODE 77
#define TEST_CASE_DICT(fn) {#fn, fn, 1}

/* Dictionary sub-cases: skipped, and setters refuse, under ZXC_NO_DICT. */
#ifdef ZXC_NO_DICT
#define TEST_HAS_DICT 0
#define TEST_DICT_OK ZXC_ERROR_DICT_UNSUPPORTED
#else
#define TEST_HAS_DICT 1
#define TEST_DICT_OK ZXC_OK
#endif

/* --- Deprecated API (clang-cl takes the GCC pragmas) ------------------ */
#if defined(__GNUC__) || defined(__clang__)
#define ZXC_TEST_ALLOW_DEPRECATED_BEGIN \
    _Pragma("GCC diagnostic push") _Pragma("GCC diagnostic ignored \"-Wdeprecated-declarations\"")
#define ZXC_TEST_ALLOW_DEPRECATED_END _Pragma("GCC diagnostic pop")
#elif defined(_MSC_VER)
#define ZXC_TEST_ALLOW_DEPRECATED_BEGIN __pragma(warning(push)) __pragma(warning(disable : 4996))
#define ZXC_TEST_ALLOW_DEPRECATED_END __pragma(warning(pop))
#else
#define ZXC_TEST_ALLOW_DEPRECATED_BEGIN
#define ZXC_TEST_ALLOW_DEPRECATED_END
#endif

/* --- IO helper ---------------------------------------------------------- */

/* Creates a temporary file with restricted permissions (0600).
 * Returns a FILE* opened for writing, or NULL on failure. */
FILE* create_restricted_file(const char* path);

/* --- Aligned allocation ------------------------------------------------- */

/* Static-context workspaces must be cache-line (64-byte) aligned. */
#if defined(_WIN32)
#include <malloc.h>
static inline void* test_aligned_alloc(size_t alignment, size_t size) {
    return _aligned_malloc(size, alignment);
}
static inline void test_aligned_free(void* p) { _aligned_free(p); }
#else
static inline void* test_aligned_alloc(size_t alignment, size_t size) {
    void* p = NULL;
    if (posix_memalign(&p, alignment, size) != 0) return NULL;
    return p;
}
static inline void test_aligned_free(void* p) { free(p); }
#endif

/* --- Deterministic PRNG ------------------------------------------------- */

/* Test-only pseudorandom generator (splitmix64). Used purely to synthesize
 * test payloads. */
void zxc_test_srand(uint64_t seed);
uint32_t zxc_test_rand(void);

// Non-NULL, never dereferenced
#define TEST_POISON_PTR ((void*)(uintptr_t)1)

// malloc() exiting on failure; never NULL, even for 0
static inline void* test_malloc(const size_t n) {
    void* const p = malloc(n ? n : 1);
    if (!p) {
        perror("malloc");
        exit(EXIT_FAILURE);
    }
    return p;
}

// tmpfile() exiting on failure
static inline FILE* test_tmpfile(void) {
    FILE* const f = tmpfile();
    if (!f) {
        perror("tmpfile");
        exit(EXIT_FAILURE);
    }
    return f;
}

/* --- Data generators ---------------------------------------------------- */

void gen_random_data(uint8_t* buf, size_t size);
void gen_lz_data(uint8_t* buf, size_t size);
/* Inline matches (6-19 bytes) mixed irregularly with escaped ones (20-160, on both
 * sides of the 128-byte split cap), a few literals between. */
void gen_split_data(uint8_t* buf, size_t size);

/* --- File footer (FORMAT.md Sec 8) ------------------------------------- */

/* Footer bytes of a single-frame archive, digest included; 0 if malformed. */
static inline size_t test_footer_len(const uint8_t* arc, const size_t n) {
    uint64_t dsize = 0, frame = 0;
    size_t sizes = 0;
    if (n < ZXC_FILE_HEADER_SIZE || zxc_parse_file_footer(arc + n, n, &dsize, &frame, &sizes) != 0)
        return 0;
    return sizes + ((arc[6] & ZXC_FILE_FLAG_HAS_CHECKSUM) ? ZXC_FILE_DIGEST_SIZE : 0);
}

/* Copies @p arc to @p out with its footer rewritten to store @p src_size (digest
 * kept), as a forger would: the footer stays well-formed, only the size lies.
 * Returns the new length, 0 if @p cap is too small. */
static inline size_t test_forge_footer_size(const uint8_t* arc, const size_t n, uint8_t* out,
                                            const size_t cap, const uint64_t src_size) {
    const size_t flen = test_footer_len(arc, n);
    const int cs = (arc[6] & ZXC_FILE_FLAG_HAS_CHECKSUM) != 0;
    if (flen == 0 || n - flen > cap) return 0;
    const size_t body = n - flen;
    memcpy(out, arc, body);
    const uint64_t digest = cs ? zxc_le64(arc + body) : 0;
    const int w = zxc_write_file_footer(out + body, cap - body, body, src_size, digest, cs);
    return w < 0 ? 0 : body + (size_t)w;
}

/* Offset of the footer's original_size field; its length is the low 3 bits
 * of the last byte, plus one. */
static inline size_t test_footer_size_at(const uint8_t* arc, const size_t n) {
    const uint8_t lens = arc[n - 1];
    return n - 1 - ((size_t)(lens >> 4) + 1) - ((size_t)(lens & 7) + 1);
}
void gen_num_data(uint8_t* buf, size_t size);
void gen_num_data_zero(uint8_t* buf, size_t size);
void gen_num_data_small(uint8_t* buf, size_t size);
void gen_num_data_large(uint8_t* buf, size_t size);
void gen_binary_data(uint8_t* buf, size_t size);
void gen_small_offset_data(uint8_t* buf, size_t size);
void gen_varied_small_offset_data(uint8_t* buf, size_t size);
void gen_large_offset_data(uint8_t* buf, size_t size);
void fill_seek_data(uint8_t* buf, size_t size, uint8_t seed);

/* Generic streaming round-trip check (compress, decompress, compare).
 * Returns 1 on success, 0 on failure. */
int test_round_trip(const char* test_name, const uint8_t* input, size_t size, int level,
                    int checksum_enabled);

/* --- Configured one-shot calls ------------------------------------------ */

/* zxc_compress_cctx() on a throwaway context: level, block size (0 = default),
 * block checksums, seek table. Negative zxc_error_t on failure. */
int64_t test_compress_cfg(const void* src, size_t n, void* dst, size_t cap, int level,
                          size_t block_size, int checksum, int seekable);
/* One-shot through a context with ZXC_C_LEVEL and ZXC_C_FAVOR_DECODE_SPEED set
 * (0 = off); the compressed size or a negative zxc_error_t. */
int64_t test_compress_decode_speed(const void* src, size_t n, void* dst, size_t cap, int level,
                                   int budget);
/* The same with ZXC_C_FAVOR_ENCODE_SPEED (0 = off). */
int64_t test_compress_encode_speed(const void* src, size_t n, void* dst, size_t cap, int level,
                                   int on);

/* zxc_decompress_dctx() on a throwaway context that verifies the checksums,
 * which the one-shot zxc_decompress() no longer does. */
int64_t test_decompress_verified(const void* src, size_t n, void* dst, size_t cap);

/* --- Test function prototypes ------------------------------------------ */

/* Buffer API */
int test_buffer_api(void);
int test_buffer_api_scratch_buf(void);
int test_min_dist_policy(void);
int test_spl_match_split(void);
int test_split_budget_pct(void);
int test_favor_encode_speed_round_trip(void);
int test_buffer_error_codes(void);
int test_get_decompressed_size(void);
int test_frame_info(void);
int test_footer_strictness(void);
int test_decompress_inplace(void);
int test_decompress_fast_vs_safe_path(void);
int test_decompress_no_tail_margin(void);
int test_max_compressed_size_logic(void);
int test_decompress_empty_frame_null_dst(void);

/* Block API */
int test_block_api(void);
int test_block_api_boundary_sizes(void);
int test_block_api_tiny_capacity(void);
int test_block_api_direct_decode(void);
int test_block_api_large_block_varint(void);
int test_block_api_invalid_varint(void);
int test_block_api_sequence_bounds(void);
int test_block_api_bad_header(void);
int test_block_api_destsize(void);
int test_block_api_destsize_args(void);
int test_block_api_destsize_dict(void);
int test_block_api_destsize_ctx(void);
int test_block_api_ctx_history(void);
int test_block_api_destsize_growth(void);
int test_decompress_block_safe(void);
int test_decompress_block_bound(void);

/* Context API */
int test_opaque_context_api(void);
int test_context_api_empty_input(void);
int test_context_api_seekable_frame(void);
int test_context_api_seekable_compress(void);
int test_cctx_level_raise_reinit(void);
int test_cctx_param_contract(void);
int test_cctx_favor_decode_speed(void);
int test_cctx_favor_encode_speed(void);
int test_dctx_param_contract(void);
int test_ctx_dict_copied(void);
int test_cctx_configured_archives(void);
int test_estimate_cctx_size(void);
int test_estimate_cctx_memory(void);

/* Static Context API */
int test_static_ctx_roundtrip_all_levels(void);
int test_static_ctx_size_query(void);
int test_static_ctx_workspace_too_small(void);
int test_static_ctx_block_size_locked(void);
int test_static_dctx_probe_honours_guards(void);
int test_static_dctx_probe_stays_in_workspace(void);
int test_static_ctx_level_raise_rejected(void);
int test_static_ctx_null_inputs(void);
int test_static_dctx_block_bounds(void);
int test_static_dctx_inplace(void);

/* Stream API */
int test_null_output_decompression(void);
int test_stream_level_clamp(void);
int test_stream_favor_decode_speed(void);
int test_stream_favor_encode_speed(void);
int test_stream_corrupt_block_header(void);
int test_stream_dry_run_size(void);
int test_stream_oversized_dict(void);
int test_invalid_arguments(void);
int test_truncated_input(void);
int test_io_failures(void);
int test_io_deferred_write_failure(void);
int test_thread_params(void);
int test_multithread_roundtrip(void);
int test_stream_compress_batches(void);
int test_stream_compress_shares_small_file(void);
int test_stream_checksum_cross_paths(void);
int test_stream_size_then_decompress(void);
int test_stream_footer_looks_like_sek(void);
int test_stream_get_decompressed_size_errors(void);
int test_stream_engine_errors(void);
int test_stream_trailing_bytes(void);
int test_stream_input_kinds(void);
int test_stream_input_shrinks(void);
int test_stream_input_rewritten(void);
int test_stream_block_batches(void);
int test_stream_tiny_blocks(void);

/* --- Containers (test_container.c) --- */
int test_container_concat(void);
int test_container_frame_walk(void);
int test_container_engine_reuse(void);
int test_container_engine_mixed_frames(void);
int test_container_seekable(void);
int test_container_seekable_inplace(void);
int test_container_kept_buffers(void);

/* Push Streaming API (zxc_pstream.h) */
int test_pstream_roundtrip_basic(void);
int test_pstream_roundtrip_no_checksum(void);
int test_pstream_roundtrip_levels(void);
int test_pstream_tiny_chunks(void);
int test_pstream_drip_one_byte(void);
int test_pstream_empty_input(void);
int test_pstream_large_random(void);
int test_pstream_compatible_with_buffer_api(void);
int test_pstream_decompress_compatible_with_buffer_api(void);
int test_pstream_invalid_args(void);
int test_pstream_truncated_input(void);
int test_pstream_corrupted_magic(void);
int test_pstream_decode_seekable_archive(void);
int test_pstream_compress_after_end_rejected(void);
int test_pstream_compress_drain_block_resume(void);
int test_pstream_dict_archive_rejected(void);

/* Stream round-trip coverage (patterns x sizes x levels x checksum) */
int test_roundtrip_raw_random(void);
int test_roundtrip_pak_text(void);
int test_roundtrip_spl_text(void);
int test_roundtrip_num_seq(void);
int test_roundtrip_num_zero(void);
int test_roundtrip_num_small(void);
int test_roundtrip_num_large(void);
int test_roundtrip_small_50(void);
int test_roundtrip_empty(void);
int test_roundtrip_1byte(void);
int test_roundtrip_1byte_checksum(void);
int test_roundtrip_large_15mb_lz(void);
int test_roundtrip_large_15mb_num(void);
int test_roundtrip_checksum_off(void);
int test_roundtrip_checksum_on(void);
int test_roundtrip_level1(void);
int test_roundtrip_level2(void);
int test_roundtrip_level3(void);
int test_roundtrip_level4(void);
int test_roundtrip_level5(void);
int test_roundtrip_level6(void);
int test_roundtrip_binary(void);
int test_roundtrip_binary_checksum(void);
int test_roundtrip_binary_small(void);
int test_roundtrip_offset8_small(void);
int test_roundtrip_offset8_lvl5(void);
int test_roundtrip_offset8_varied(void);
int test_roundtrip_offset16_large(void);
int test_roundtrip_offset16_lvl5(void);
int test_roundtrip_offset_mixed(void);

/* Seekable (single-threaded) */
int test_seekable_table_sizes(void);
int test_seekable_table_write(void);
int test_seekable_roundtrip(void);
int test_seekable_open_query(void);
int test_seekable_random_access(void);
int test_seekable_non_seekable_reject(void);
int test_seekable_single_block(void);
int test_seekable_all_levels(void);
int test_seekable_many_blocks(void);
int test_seekable_open_file(void);
int test_seekable_open_reader(void);
int test_seekable_open_reader_mt(void);
int test_seekable_cross_boundary(void);
int test_seekable_truncated_input(void);
int test_seekable_corrupted_sek(void);
int test_seekable_mt_group_boundary(void);
int test_seekable_forged_table_entry(void);
int test_seekable_forged_total_size(void);
int test_seekable_eof_with_payload(void);
int test_seekable_beyond_old_cap(void);
int test_seekable_range_out_of_bounds(void);
int test_seekable_dst_too_small(void);
int test_seekable_empty_file(void);
int test_seekable_no_checksum(void);
int test_seekable_with_checksum(void);
int test_seekable_corrupted_block_checksum(void);
int test_seekable_swapped_blocks_caught(void);
int test_seekable_range_reports_short_reads(void);
int test_seekable_invalid_varint_code(void);
int test_seekable_work_buf_tail_pad(void);

/* Seekable (multi-threaded) */
int test_seekable_mt_roundtrip(void);
int test_seekable_mt_single_block(void);
int test_seekable_mt_random_access(void);
int test_seekable_mt_full_file(void);
int test_seekable_mt_overlapping_calls(void);
int test_seekable_mt_small_range(void);

/* Format (on-disk) */
int test_huffman_codec(void);
int test_huffman_nudge(void);
int test_huffman_codec_dict(void);
int test_huffman_single_symbol_validation(void);
int test_huffman_flat_depths(void);
int test_eof_block_structure(void);
int test_header_checksum(void);
int test_swapped_blocks_stream(void);
int test_forged_block_comp_size(void);
int test_rle_section_trailing_bytes(void);
int test_huffman_section_no_literals(void);
int test_swapped_blocks_oneshot(void);
int test_tail_between_eof_and_footer(void);
int test_seek_flag_contract(void);
int test_footer_digest(void);
int test_seek_tail_rule(void);
int test_chunk_size_code(void);
int test_file_header_reserved(void);
int test_header_checksum_single_bit(void);

/* Encoder output */
int test_encoder_output_pinned(void);
int test_encoder_record_data(void);
int test_encoder_reused_context(void);
int test_encoder_reused_context_epoch(void);
int test_encoder_match_at_source_end(void);
int test_encoder_nudge_losing_section(void);

/* Misc */
int test_error_name(void);
int test_library_info_api(void);
int test_dict_build_support(void);
int test_ctz_debruijn(void);

/* Dictionary */
int test_dict_zxd_roundtrip(void);
int test_dict_id_deterministic(void);
int test_dict_get_id_apis(void);
int test_dict_buffer_roundtrip(void);
int test_dict_block_roundtrip(void);
int test_dict_block_safe_roundtrip(void);
int test_dict_mismatch_error(void);
int test_dict_required_error(void);
int test_dict_no_dict_compat(void);
int test_dict_stream_roundtrip(void);
int test_dict_large_dict_roundtrip(void);
int test_dict_safe_loop_backref(void);
int test_dict_seekable_roundtrip(void);
int test_dict_train_roundtrip(void);
int test_dict_train_no_frequent_patterns(void);
int test_dict_train_size_overflow(void);
int test_dict_huf_train_over_budget(void);
int test_dict_seekable_mt_roundtrip(void);
int test_dict_stream_dict_id_checks(void);
int test_dict_id_zero(void);
int test_dict_seekable_dict_id_checks(void);
int test_dict_dctx_roundtrip(void);
int test_dict_static_dctx_rejected(void);
int test_dict_cctx_roundtrip(void);
int test_dict_block_cctx_dict_reinit(void);
int test_dict_block_seed_snapshot(void);
int test_dict_block_long_chain_snapshot(void);
int test_dict_ctx_table_cache_recovers(void);
int test_dict_ctx_table_without_dict(void);
int test_dict_oversized_rejected_everywhere(void);
int test_dict_block_huf_roundtrip(void);
int test_dict_block_stored_block_size(void);
int test_dict_id_collision_caught_by_checksum(void);
int test_dict_checksum_cross_paths(void);
int test_dict_nodict_frame_isolated(void);
int test_dict_seekable_bad_table_isolated(void);
int test_dict_huf_zxd_roundtrip(void);
int test_dict_huf_table_roundtrip(void);
int test_dict_huf_degenerate_corpus(void);

#endif /* ZXC_TEST_COMMON_H */
