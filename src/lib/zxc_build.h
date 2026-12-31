// SPDX-License-Identifier: BSD-3-Clause
/*
 * ZXC - High-performance lossless compression
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */

/**
 * @file zxc_build.h
 * @brief Build configuration: what the ZXC_BUILD_SIMD_VARIANTS choice runs, derived once,
 *        and the compiler's function and data attributes.
 *
 * The build defines ZXC_BUILD_SIMD_VARIANTS_DECODER or ZXC_BUILD_SIMD_VARIANTS_MINIMAL
 * (all: neither) and compiles the matching SIMD variants. Free of dependencies, so a
 * variant source can include it ahead of its suffix macros.
 */
#ifndef ZXC_BUILD_H
#define ZXC_BUILD_H

#if defined(ZXC_BUILD_SIMD_VARIANTS_DECODER) || defined(ZXC_BUILD_SIMD_VARIANTS_MINIMAL)
#define ZXC_SIMD_TRIMMED
#endif

// Primary copy (_default or no suffix): the others drop the roles bound to _default.
#ifdef ZXC_FUNCTION_SUFFIX
#define ZXC_PRIMARY__default 1
#define ZXC_PRIMARY__avx2 0
#define ZXC_PRIMARY__avx512 0
#define ZXC_PRIMARY__neon32 0
#define ZXC_PRIMARY_CAT_(a, b) a##b
#define ZXC_PRIMARY_CAT(a, b) ZXC_PRIMARY_CAT_(a, b)
#if ZXC_PRIMARY_CAT(ZXC_PRIMARY_, ZXC_FUNCTION_SUFFIX)
#define ZXC_VARIANT_PRIMARY 1
#endif
#else
#define ZXC_VARIANT_PRIMARY 1
#endif

// Nothing to dispatch: no SIMD, or no variant (x86-64 and ARM32 only).
#if !defined(ZXC_ONLY_DEFAULT) && \
    (defined(ZXC_DISABLE_SIMD) || \
     (!defined(__x86_64__) && !defined(_M_X64) && !defined(__arm__) && !defined(_M_ARM)))
#define ZXC_ONLY_DEFAULT
#endif

// Roles bound to the _default variant.
#if defined(ZXC_ONLY_DEFAULT) || defined(ZXC_SIMD_TRIMMED)
#define ZXC_ENCODER_DEFAULT
#endif
#if defined(ZXC_ONLY_DEFAULT) || defined(ZXC_BUILD_SIMD_VARIANTS_MINIMAL)
#define ZXC_LZ_DECODER_DEFAULT
#endif
#if defined(ZXC_ONLY_DEFAULT)
#define ZXC_ENTROPY_DECODER_DEFAULT
#endif

// minimal: the entropy decoder is dispatched on its own, the LZ decoder calling it.
#if defined(ZXC_BUILD_SIMD_VARIANTS_MINIMAL) && !defined(ZXC_ONLY_DEFAULT)
#define ZXC_DISPATCH_ENTROPY
#endif

// Trimmed variants include no AVX-512 one: AVX-512 CPUs run the AVX2 one.
#ifdef ZXC_SIMD_TRIMMED
#define ZXC_NO_AVX512
#endif

/** @def ZXC_ALIGN
 * @brief Aligns a variable or structure on @p x bytes (a power of 2).
 */
#if defined(__GNUC__) || defined(__clang__)
#define ZXC_ALIGN(x) __attribute__((aligned(x)))
#elif defined(_MSC_VER)
#define ZXC_ALIGN(x) __declspec(align(x))
#else
#define ZXC_ALIGN(x) _Alignas(x)
#endif

/** @def ZXC_ALWAYS_INLINE
 * @brief Forces a function to be inlined at all optimization levels; a mere hint
 *        on an unknown compiler.
 */
#if defined(__GNUC__) || defined(__clang__)
#define ZXC_ALWAYS_INLINE inline __attribute__((always_inline))
#elif defined(_MSC_VER)
#define ZXC_ALWAYS_INLINE __forceinline
#else
#define ZXC_ALWAYS_INLINE inline
#endif

/** @def ZXC_NOINLINE
 * @brief Prevents a function from being inlined into its callers; no-op on an
 *        unknown compiler.
 */
#if defined(__GNUC__) || defined(__clang__)
#define ZXC_NOINLINE __attribute__((__noinline__))
#elif defined(_MSC_VER)
#define ZXC_NOINLINE __declspec(noinline)
#else
#define ZXC_NOINLINE
#endif

/** @def ZXC_COLD
 * @brief Marks a function as rarely executed: optimized for size and placed
 *        in a cold text section, away from the hot paths' i-cache footprint.
 *        No MSVC equivalent -- expands to nothing there (noinline still keeps
 *        the body out of the caller).
 */
#if defined(__GNUC__) || defined(__clang__)
#define ZXC_COLD __attribute__((cold))
#else
#define ZXC_COLD
#endif

#endif  // ZXC_BUILD_H
