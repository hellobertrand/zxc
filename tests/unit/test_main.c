// SPDX-License-Identifier: BSD-3-Clause
/*
 * ZXC - High-performance lossless compression
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */

#include "test_common.h"

typedef int (*test_fn_t)(void);

typedef struct {
    const char* name;
    test_fn_t fn;
    int needs_dict; /* see TEST_CASE_DICT */
} test_entry_t;

static const test_entry_t g_tests[] = {
    /* --- Streaming round-trip coverage (patterns x sizes x levels x checksum) --- */
    TEST_CASE(test_roundtrip_raw_random),
    TEST_CASE(test_roundtrip_pak_text),
    TEST_CASE(test_roundtrip_spl_text),
    TEST_CASE(test_roundtrip_num_seq),
    TEST_CASE(test_roundtrip_num_zero),
    TEST_CASE(test_roundtrip_num_small),
    TEST_CASE(test_roundtrip_num_large),
    TEST_CASE(test_roundtrip_small_50),
    TEST_CASE(test_roundtrip_empty),
    TEST_CASE(test_roundtrip_1byte),
    TEST_CASE(test_roundtrip_1byte_checksum),
    TEST_CASE(test_roundtrip_large_15mb_lz),
    TEST_CASE(test_roundtrip_large_15mb_num),
    TEST_CASE(test_roundtrip_checksum_off),
    TEST_CASE(test_roundtrip_checksum_on),
    TEST_CASE(test_roundtrip_level1),
    TEST_CASE(test_roundtrip_level2),
    TEST_CASE(test_roundtrip_level3),
    TEST_CASE(test_roundtrip_level4),
    TEST_CASE(test_roundtrip_level5),
    TEST_CASE(test_roundtrip_level6),
    TEST_CASE(test_roundtrip_binary),
    TEST_CASE(test_roundtrip_binary_checksum),
    TEST_CASE(test_roundtrip_binary_small),
    TEST_CASE(test_roundtrip_offset8_small),
    TEST_CASE(test_roundtrip_offset8_lvl5),
    TEST_CASE(test_roundtrip_offset8_varied),
    TEST_CASE(test_roundtrip_offset16_large),
    TEST_CASE(test_roundtrip_offset16_lvl5),
    TEST_CASE(test_roundtrip_offset_mixed),

    /* --- Buffer API --- */
    TEST_CASE(test_buffer_api),
    TEST_CASE(test_buffer_api_scratch_buf),
    TEST_CASE(test_min_dist_policy),
    TEST_CASE(test_spl_match_split),
    TEST_CASE(test_split_budget_pct),
    TEST_CASE(test_favor_encode_speed_round_trip),
    TEST_CASE(test_buffer_error_codes),
    TEST_CASE(test_decompress_inplace),
    TEST_CASE(test_get_decompressed_size),
    TEST_CASE(test_frame_info),
    TEST_CASE(test_footer_strictness),
    TEST_CASE(test_decompress_fast_vs_safe_path),
    TEST_CASE(test_decompress_no_tail_margin),
    TEST_CASE(test_max_compressed_size_logic),
    TEST_CASE(test_decompress_empty_frame_null_dst),

    /* --- Block API --- */
    TEST_CASE(test_block_api),
    TEST_CASE(test_block_api_boundary_sizes),
    TEST_CASE(test_block_api_tiny_capacity),
    TEST_CASE(test_block_api_direct_decode),
    TEST_CASE(test_block_api_large_block_varint),
    TEST_CASE(test_block_api_invalid_varint),
    TEST_CASE(test_block_api_sequence_bounds),
    TEST_CASE(test_block_api_bad_header),
    TEST_CASE(test_block_api_destsize),
    TEST_CASE(test_block_api_destsize_args),
    TEST_CASE_DICT(test_block_api_destsize_dict),
    TEST_CASE(test_block_api_destsize_ctx),
    TEST_CASE(test_block_api_ctx_history),
    TEST_CASE(test_block_api_destsize_growth),
    TEST_CASE(test_decompress_block_bound),
    TEST_CASE(test_decompress_block_safe),

    /* --- Context API --- */
    TEST_CASE(test_opaque_context_api),
    TEST_CASE(test_context_api_empty_input),
    TEST_CASE(test_context_api_seekable_frame),
    TEST_CASE(test_context_api_seekable_compress),
    TEST_CASE(test_cctx_level_raise_reinit),
    TEST_CASE(test_cctx_param_contract),
    TEST_CASE(test_cctx_favor_decode_speed),
    TEST_CASE(test_cctx_favor_encode_speed),
    TEST_CASE(test_dctx_param_contract),
    TEST_CASE_DICT(test_ctx_dict_copied),
    TEST_CASE(test_cctx_configured_archives),
    TEST_CASE(test_estimate_cctx_size),
    TEST_CASE(test_estimate_cctx_memory),

    /* --- Static Context API --- */
    TEST_CASE(test_static_ctx_size_query),
    TEST_CASE(test_static_ctx_workspace_too_small),
    TEST_CASE(test_static_ctx_block_size_locked),
    TEST_CASE(test_static_dctx_probe_honours_guards),
    TEST_CASE(test_static_dctx_probe_stays_in_workspace),
    TEST_CASE(test_static_ctx_level_raise_rejected),
    TEST_CASE(test_static_ctx_null_inputs),
    TEST_CASE(test_static_ctx_roundtrip_all_levels),
    TEST_CASE(test_static_dctx_block_bounds),
    TEST_CASE(test_static_dctx_inplace),

    /* --- Stream API --- */
    TEST_CASE(test_null_output_decompression),
    TEST_CASE(test_stream_level_clamp),
    TEST_CASE(test_stream_favor_decode_speed),
    TEST_CASE(test_stream_favor_encode_speed),
    TEST_CASE(test_stream_corrupt_block_header),
    TEST_CASE(test_stream_dry_run_size),
    TEST_CASE_DICT(test_stream_oversized_dict),
    TEST_CASE(test_invalid_arguments),
    TEST_CASE(test_truncated_input),
    TEST_CASE(test_io_failures),
    TEST_CASE(test_io_deferred_write_failure),
    TEST_CASE(test_thread_params),
    TEST_CASE(test_multithread_roundtrip),
    TEST_CASE(test_stream_compress_batches),
    TEST_CASE(test_stream_compress_shares_small_file),
    TEST_CASE(test_stream_checksum_cross_paths),
    TEST_CASE(test_stream_size_then_decompress),
    TEST_CASE(test_stream_footer_looks_like_sek),
    TEST_CASE(test_stream_get_decompressed_size_errors),
    TEST_CASE(test_stream_engine_errors),
    TEST_CASE(test_stream_trailing_bytes),
    TEST_CASE(test_stream_input_kinds),
    TEST_CASE(test_stream_input_shrinks),
    TEST_CASE(test_stream_input_rewritten),
    TEST_CASE(test_stream_block_batches),
    TEST_CASE(test_stream_tiny_blocks),

    /* --- Containers: concatenated frames --- */
    TEST_CASE(test_container_concat),
    TEST_CASE(test_container_frame_walk),
    TEST_CASE(test_container_engine_reuse),
    TEST_CASE(test_container_engine_mixed_frames),
    TEST_CASE(test_container_seekable),
    TEST_CASE(test_container_seekable_inplace),
    TEST_CASE(test_container_kept_buffers),

    /* --- Push Streaming API --- */
    TEST_CASE(test_pstream_roundtrip_basic),
    TEST_CASE(test_pstream_roundtrip_no_checksum),
    TEST_CASE(test_pstream_roundtrip_levels),
    TEST_CASE(test_pstream_tiny_chunks),
    TEST_CASE(test_pstream_drip_one_byte),
    TEST_CASE(test_pstream_empty_input),
    TEST_CASE(test_pstream_large_random),
    TEST_CASE(test_pstream_compatible_with_buffer_api),
    TEST_CASE(test_pstream_decompress_compatible_with_buffer_api),
    TEST_CASE(test_pstream_invalid_args),
    TEST_CASE(test_pstream_truncated_input),
    TEST_CASE(test_pstream_corrupted_magic),
    TEST_CASE(test_pstream_decode_seekable_archive),
    TEST_CASE(test_pstream_compress_after_end_rejected),
    TEST_CASE(test_pstream_compress_drain_block_resume),
    TEST_CASE_DICT(test_pstream_dict_archive_rejected),

    /* --- Format (on-disk) --- */
    TEST_CASE(test_huffman_codec),
    TEST_CASE(test_huffman_nudge),
    TEST_CASE(test_huffman_codec_dict),
    TEST_CASE(test_huffman_single_symbol_validation),
    TEST_CASE(test_huffman_flat_depths),
    TEST_CASE(test_eof_block_structure),
    TEST_CASE(test_header_checksum),
    TEST_CASE(test_swapped_blocks_stream),
    TEST_CASE(test_forged_block_comp_size),
    TEST_CASE(test_rle_section_trailing_bytes),
    TEST_CASE(test_huffman_section_no_literals),
    TEST_CASE(test_swapped_blocks_oneshot),
    TEST_CASE(test_tail_between_eof_and_footer),
    TEST_CASE(test_seek_flag_contract),
    TEST_CASE(test_footer_digest),
    TEST_CASE(test_seek_tail_rule),
    TEST_CASE(test_chunk_size_code),
    TEST_CASE(test_file_header_reserved),
    TEST_CASE(test_header_checksum_single_bit),

    /* --- Encoder output --- */
    TEST_CASE(test_encoder_output_pinned),
    TEST_CASE(test_encoder_record_data),
    TEST_CASE(test_encoder_reused_context),
    TEST_CASE(test_encoder_reused_context_epoch),
    TEST_CASE(test_encoder_match_at_source_end),
    TEST_CASE(test_encoder_nudge_losing_section),

    /* --- Misc --- */
    TEST_CASE(test_error_name),
    TEST_CASE(test_library_info_api),
    TEST_CASE(test_dict_build_support),
    TEST_CASE(test_ctz_debruijn),

    /* --- Dictionary --- */
    TEST_CASE(test_dict_zxd_roundtrip),
    TEST_CASE(test_dict_id_deterministic),
    TEST_CASE_DICT(test_dict_get_id_apis),
    TEST_CASE_DICT(test_dict_buffer_roundtrip),
    TEST_CASE_DICT(test_dict_block_roundtrip),
    TEST_CASE_DICT(test_dict_block_safe_roundtrip),
    TEST_CASE_DICT(test_dict_mismatch_error),
    TEST_CASE_DICT(test_dict_required_error),
    TEST_CASE(test_dict_no_dict_compat),
    TEST_CASE_DICT(test_dict_stream_roundtrip),
    TEST_CASE_DICT(test_dict_large_dict_roundtrip),
    TEST_CASE_DICT(test_dict_safe_loop_backref),
    TEST_CASE_DICT(test_dict_seekable_roundtrip),
    TEST_CASE_DICT(test_dict_train_roundtrip),
    TEST_CASE(test_dict_train_no_frequent_patterns),
    TEST_CASE(test_dict_train_size_overflow),
    TEST_CASE(test_dict_huf_train_over_budget),
    TEST_CASE_DICT(test_dict_seekable_mt_roundtrip),
    TEST_CASE_DICT(test_dict_stream_dict_id_checks),
    TEST_CASE_DICT(test_dict_id_zero),
    TEST_CASE_DICT(test_dict_seekable_dict_id_checks),
    TEST_CASE_DICT(test_dict_dctx_roundtrip),
    TEST_CASE_DICT(test_dict_static_dctx_rejected),
    TEST_CASE_DICT(test_dict_cctx_roundtrip),
    TEST_CASE_DICT(test_dict_block_cctx_dict_reinit),
    TEST_CASE_DICT(test_dict_block_seed_snapshot),
    TEST_CASE_DICT(test_dict_block_long_chain_snapshot),
    TEST_CASE_DICT(test_dict_ctx_table_cache_recovers),
    TEST_CASE_DICT(test_dict_ctx_table_without_dict),
    TEST_CASE_DICT(test_dict_oversized_rejected_everywhere),
    TEST_CASE_DICT(test_dict_block_huf_roundtrip),
    TEST_CASE_DICT(test_dict_block_stored_block_size),
    TEST_CASE_DICT(test_dict_id_collision_caught_by_checksum),
    TEST_CASE_DICT(test_dict_checksum_cross_paths),
    TEST_CASE_DICT(test_dict_nodict_frame_isolated),
    TEST_CASE_DICT(test_dict_seekable_bad_table_isolated),
    TEST_CASE(test_dict_huf_zxd_roundtrip),
    TEST_CASE_DICT(test_dict_huf_table_roundtrip),
    TEST_CASE_DICT(test_dict_huf_degenerate_corpus),

    /* --- Seekable (single-threaded) --- */
    TEST_CASE(test_seekable_table_sizes),
    TEST_CASE(test_seekable_table_write),
    TEST_CASE(test_seekable_roundtrip),
    TEST_CASE(test_seekable_open_query),
    TEST_CASE(test_seekable_random_access),
    TEST_CASE(test_seekable_non_seekable_reject),
    TEST_CASE(test_seekable_single_block),
    TEST_CASE(test_seekable_all_levels),
    TEST_CASE(test_seekable_many_blocks),
    TEST_CASE(test_seekable_open_file),
    TEST_CASE(test_seekable_open_reader),

    /* --- Seekable MT --- */
    TEST_CASE(test_seekable_mt_roundtrip),
    TEST_CASE(test_seekable_mt_single_block),
    TEST_CASE(test_seekable_mt_random_access),
    TEST_CASE(test_seekable_mt_full_file),
    TEST_CASE(test_seekable_mt_overlapping_calls),
    TEST_CASE(test_seekable_mt_small_range),
    TEST_CASE(test_seekable_open_reader_mt),

    /* --- Seekable edge cases --- */
    TEST_CASE(test_seekable_cross_boundary),
    TEST_CASE(test_seekable_truncated_input),
    TEST_CASE(test_seekable_corrupted_sek),
    TEST_CASE(test_seekable_forged_table_entry),
    TEST_CASE(test_seekable_mt_group_boundary),
    TEST_CASE(test_seekable_forged_total_size),
    TEST_CASE(test_seekable_eof_with_payload),
    TEST_CASE(test_seekable_beyond_old_cap),
    TEST_CASE(test_seekable_range_out_of_bounds),
    TEST_CASE(test_seekable_dst_too_small),
    TEST_CASE(test_seekable_empty_file),
    TEST_CASE(test_seekable_no_checksum),
    TEST_CASE(test_seekable_with_checksum),
    TEST_CASE(test_seekable_corrupted_block_checksum),
    TEST_CASE(test_seekable_swapped_blocks_caught),
    TEST_CASE(test_seekable_range_reports_short_reads),
    TEST_CASE(test_seekable_invalid_varint_code),
    TEST_CASE(test_seekable_work_buf_tail_pad),
};

static const size_t g_tests_count = sizeof(g_tests) / sizeof(g_tests[0]);

static void print_usage(const char* argv0) {
    printf("Usage: %s [options] [filter]\n", argv0);
    printf("  filter          substring matched against test names (e.g. '%s block_api')\n", argv0);
    printf("  -e, --exact N   run only the test whose name exactly matches N\n");
    printf("  --list          print all test names and exit\n");
    printf("  -h, --help      show this help\n");
    printf("With no argument, runs every test.\n");
}

int main(int argc, char** argv) {
    zxc_test_srand(42);  // Fixed seed; deterministic across platforms (see test_common.h)

    const char* filter = NULL;
    int exact = 0;

    {
        int ai = 1;
        while (ai < argc) {
            const char* a = argv[ai];
            if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) {
                print_usage(argv[0]);
                return 0;
            }
            if (strcmp(a, "--list") == 0) {
                for (size_t k = 0; k < g_tests_count; k++) printf("%s\n", g_tests[k].name);
                return 0;
            }
            if (strcmp(a, "-e") == 0 || strcmp(a, "--exact") == 0) {
                exact = 1;
                if (ai + 1 >= argc) {
                    printf("error: %s requires a test name\n", a);
                    return 1;
                }
                filter = argv[ai + 1];
                ai += 2;
                continue;
            }
            filter = a;
            ai += 1;
        }
    }

    int total_failures = 0;
    int ran = 0;
    int skipped = 0;

    for (size_t i = 0; i < g_tests_count; i++) {
        if (filter) {
            const int match = exact ? (strcmp(g_tests[i].name, filter) == 0)
                                    : (strstr(g_tests[i].name, filter) != NULL);
            if (!match) continue;
        }
        if (g_tests[i].needs_dict && !TEST_HAS_DICT) {
            printf("SKIPPED: %s (library built without dictionary support)\n", g_tests[i].name);
            ran++;
            skipped++;
            continue;
        }
        if (!g_tests[i].fn()) total_failures++;
        ran++;
    }

    if (filter && ran == 0) {
        printf("No tests matched filter \"%s\"%s.\n", filter, exact ? " (exact)" : "");
        return 1;
    }

    if (total_failures == 0 && skipped == ran) return TEST_SKIP_EXIT_CODE;
    if (skipped) printf("%d tests skipped.\n", skipped);

    if (total_failures > 0) {
        printf("FAILED: %d tests failed.\n", total_failures);
        return 1;
    }

    printf("ALL TESTS PASSED SUCCESSFULLY.\n");
    return 0;
}
