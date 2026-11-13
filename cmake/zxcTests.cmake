# SPDX-License-Identifier: BSD-3-Clause
# ZXC - High-performance lossless compression
#
# Copyright (c) Bertrand Lebonnois and contributors.
#
# Unit tests, conformance suite and golden-file format tests.

if(ZXC_BUILD_TESTS)
    if(PROJECT_IS_TOP_LEVEL)
        enable_testing()
    endif()

    add_executable(zxc_test
        tests/unit/test_main.c
        tests/unit/test_common.c
        tests/unit/test_buffer_api.c
        tests/unit/test_block_api.c
        tests/unit/test_context_api.c
        tests/unit/test_static_ctx.c
        tests/unit/test_pstream_api.c
        tests/unit/test_stream_api.c
        tests/unit/test_container.c
        tests/unit/test_seekable.c
        tests/unit/test_seekable_mt.c
        tests/unit/test_format.c
        tests/unit/test_encoder_pin.c
        tests/unit/test_misc.c
        tests/unit/test_dict.c
    )

    # When building shared libraries, create a static version for tests and the
    # tools below that reach internal functions: the shared library hides them.
    if(BUILD_SHARED_LIBS)
        # Create a static library specifically for tests.
        # zxc_huffman.c lives in the per-variant build (see zxc_add_variant)
        # and is already pulled in via ${ZXC_VARIANT_OBJECTS} below.
        add_library(zxc_lib_static STATIC
            src/lib/zxc_common.c
            src/lib/zxc_pivco_tables.c
            src/lib/zxc_dict.c
            src/lib/zxc_driver.c
            src/lib/zxc_dispatch.c
            src/lib/zxc_pstream.c
            src/lib/zxc_seekable.c
            ${ZXC_VARIANT_OBJECTS}
        )

        # Copy all properties from the shared library
        target_include_directories(zxc_lib_static
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/src/lib
                ${RAPIDHASH_INCLUDE_DIR}
        )

        # Same settings as the main library
        zxc_apply_lib_flags(zxc_lib_static)
        if(NOT MSVC)
            target_compile_options(zxc_lib_static PRIVATE ${ZXC_NATIVE_FLAGS})
            if(PROJECT_IS_TOP_LEVEL)
                target_compile_options(zxc_lib_static PRIVATE
                    -fomit-frame-pointer -fstrict-aliasing -ffunction-sections -fdata-sections)
            endif()
        endif()

        target_compile_definitions(zxc_lib_static PUBLIC ZXC_STATIC_DEFINE)
        target_link_libraries(zxc_lib_static PRIVATE Threads::Threads)

        set(ZXC_INTERNAL_LIB zxc_lib_static)
    else()
        # For static builds, use the main library
        set(ZXC_INTERNAL_LIB zxc_lib)
    endif()
    target_link_libraries(zxc_test PRIVATE ${ZXC_INTERNAL_LIB})

    zxc_apply_common_flags(zxc_test)
    target_compile_options(zxc_test PRIVATE ${ZXC_NATIVE_FLAGS})
    # Propagate definitions
    target_compile_definitions(zxc_test PRIVATE
        $<$<BOOL:${MSVC}>:_CRT_SECURE_NO_WARNINGS>)

    # Coverage flags for Tests
    if(ZXC_ENABLE_COVERAGE)
        if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
            target_link_options(zxc_test PRIVATE --coverage)
        endif()
    endif()

    target_include_directories(zxc_test PRIVATE src/lib ${RAPIDHASH_INCLUDE_DIR})

    file(STRINGS tests/unit/test_main.c ZXC_TEST_CASE_LINES REGEX "TEST_CASE(_DICT)?\\(")
    set(ZXC_TEST_NAMES "")
    foreach(_line IN LISTS ZXC_TEST_CASE_LINES)
        if(_line MATCHES "TEST_CASE(_DICT)?\\(([A-Za-z0-9_]+)\\)")
            list(APPEND ZXC_TEST_NAMES ${CMAKE_MATCH_2})
        endif()
    endforeach()
    foreach(_name IN LISTS ZXC_TEST_NAMES)
        add_test(NAME ${_name} COMMAND zxc_test --exact ${_name})
        set_tests_properties(${_name} PROPERTIES SKIP_RETURN_CODE 77)
    endforeach()

    # --- SIMD kernels against their scalar definition -------------------------
    # The kernels are static: the test compiles the codec sources into itself,
    # once per ISA tier, with that tier's flags. One executable runs every tier
    # the CPU has, so each platform registers the same test.
    add_executable(zxc_simd_kernel_test tests/unit/test_simd_kernels_main.c)
    zxc_apply_common_flags(zxc_simd_kernel_test)
    set(_zxc_kt_tiers "")
    if(NOT MSVC)
        list(APPEND _zxc_kt_tiers BASE)
        if(ZXC_TARGET_X86)
            list(APPEND _zxc_kt_tiers AVX2 AVX512)
        elseif(ZXC_TARGET_LOONGARCH64 AND ZXC_HAS_MLASX)
            list(APPEND _zxc_kt_tiers LASX)
        endif()
    endif()
    set(_zxc_kt_flags_AVX2 ${ZXC_AVX2_FLAGS})
    set(_zxc_kt_flags_AVX512 ${ZXC_AVX512_FLAGS})
    set(_zxc_kt_flags_LASX -mlasx)
    foreach(_tier IN LISTS _zxc_kt_tiers)
        string(TOLOWER ${_tier} _t)
        add_library(zxc_kt_${_t} OBJECT tests/unit/test_simd_kernels.c)
        target_link_libraries(zxc_kt_${_t} PRIVATE ${ZXC_INTERNAL_LIB})
        target_include_directories(zxc_kt_${_t} PRIVATE ${CMAKE_SOURCE_DIR}/include
            ${CMAKE_SOURCE_DIR}/src/lib
            ${RAPIDHASH_INCLUDE_DIR})
        target_compile_definitions(zxc_kt_${_t} PRIVATE KT_TIER_${_tier})
        target_compile_options(zxc_kt_${_t} PRIVATE ${_zxc_kt_flags_${_tier}})
        zxc_apply_common_flags(zxc_kt_${_t})
        target_sources(zxc_simd_kernel_test PRIVATE $<TARGET_OBJECTS:zxc_kt_${_t}>)
        target_compile_definitions(zxc_simd_kernel_test PRIVATE KT_HAVE_${_tier})
    endforeach()
    target_link_libraries(zxc_simd_kernel_test PRIVATE ${ZXC_INTERNAL_LIB})
    if(ZXC_ENABLE_COVERAGE)
        target_link_options(zxc_simd_kernel_test PRIVATE --coverage)
    endif()
    add_test(NAME simd_kernels COMMAND zxc_simd_kernel_test)
    set_tests_properties(simd_kernels PROPERTIES SKIP_RETURN_CODE 77)

    # --- Conformance suite ---------------------------------------------------
    add_executable(zxc_conformance_test tests/conformance/test_conformance.c)
    target_link_libraries(zxc_conformance_test PRIVATE ${ZXC_INTERNAL_LIB})
    target_include_directories(zxc_conformance_test PRIVATE ${CMAKE_SOURCE_DIR}/include
        ${CMAKE_SOURCE_DIR}/src/lib
        ${RAPIDHASH_INCLUDE_DIR})
    target_compile_definitions(zxc_conformance_test PRIVATE
        $<$<BOOL:${MSVC}>:_CRT_SECURE_NO_WARNINGS>)
    zxc_apply_common_flags(zxc_conformance_test)
    if(ZXC_ENABLE_COVERAGE)
        target_link_options(zxc_conformance_test PRIVATE --coverage)
    endif()

    add_test(
        NAME conformance
        COMMAND zxc_conformance_test "${CMAKE_SOURCE_DIR}/tests/conformance"
    )

    # --- Golden-file format conformance --------------------------------------
    # Parses the byte-frozen golden files and validates every on-disk field
    # against docs/FORMAT.md. Needs the private header and internal functions,
    # hence the src/lib + rapidhash include paths and ZXC_INTERNAL_LIB.
    add_executable(zxc_format_golden_test tests/format/test_golden.c)
    target_link_libraries(zxc_format_golden_test PRIVATE ${ZXC_INTERNAL_LIB})
    target_include_directories(zxc_format_golden_test PRIVATE
        ${CMAKE_SOURCE_DIR}/include
        ${CMAKE_SOURCE_DIR}/src/lib
        ${RAPIDHASH_INCLUDE_DIR})
    target_compile_definitions(zxc_format_golden_test PRIVATE
        $<$<BOOL:${MSVC}>:_CRT_SECURE_NO_WARNINGS>)
    zxc_apply_common_flags(zxc_format_golden_test)
    if(ZXC_ENABLE_COVERAGE)
        target_link_options(zxc_format_golden_test PRIVATE --coverage)
    endif()
    add_test(
        NAME format_golden
        COMMAND zxc_format_golden_test "${CMAKE_SOURCE_DIR}/tests/format/golden"
    )

    # Maintainer-only regeneration tool (public API only; not a registered test).
    add_executable(zxc_golden_gen tests/format/gen_golden.c)
    target_link_libraries(zxc_golden_gen PRIVATE zxc_lib)
    target_include_directories(zxc_golden_gen PRIVATE ${CMAKE_SOURCE_DIR}/include)
    target_compile_definitions(zxc_golden_gen PRIVATE
        $<$<BOOL:${MSVC}>:_CRT_SECURE_NO_WARNINGS>)
    zxc_apply_common_flags(zxc_golden_gen)
    if(ZXC_ENABLE_COVERAGE)
        # Links the coverage-instrumented zxc_lib, so it needs the gcov runtime.
        target_link_options(zxc_golden_gen PRIVATE --coverage)
    endif()

    # Maintainer-only tool that rebuilds the current version's valid vectors.
    add_executable(zxc_valid_gen tests/conformance/gen_valid.c)
    target_link_libraries(zxc_valid_gen PRIVATE ${ZXC_INTERNAL_LIB})
    target_include_directories(zxc_valid_gen PRIVATE
        ${CMAKE_SOURCE_DIR}/include
        ${CMAKE_SOURCE_DIR}/src/lib
        ${RAPIDHASH_INCLUDE_DIR})
    target_compile_definitions(zxc_valid_gen PRIVATE
        $<$<BOOL:${MSVC}>:_CRT_SECURE_NO_WARNINGS>)
    zxc_apply_common_flags(zxc_valid_gen)
    if(ZXC_ENABLE_COVERAGE)
        target_link_options(zxc_valid_gen PRIVATE --coverage)
    endif()

    # Maintainer-only tool that rebuilds the current version's invalid vectors.
    add_executable(zxc_invalid_gen tests/conformance/gen_invalid.c)
    target_link_libraries(zxc_invalid_gen PRIVATE ${ZXC_INTERNAL_LIB})
    target_include_directories(zxc_invalid_gen PRIVATE
        ${CMAKE_SOURCE_DIR}/include
        ${CMAKE_SOURCE_DIR}/src/lib
        ${RAPIDHASH_INCLUDE_DIR})
    target_compile_definitions(zxc_invalid_gen PRIVATE
        $<$<BOOL:${MSVC}>:_CRT_SECURE_NO_WARNINGS>)
    zxc_apply_common_flags(zxc_invalid_gen)
    if(ZXC_ENABLE_COVERAGE)
        target_link_options(zxc_invalid_gen PRIVATE --coverage)
    endif()
endif()
