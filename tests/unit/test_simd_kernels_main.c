// SPDX-License-Identifier: BSD-3-Clause
/*
 * ZXC - High-performance lossless compression
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */

/* Runs the kernel test of every ISA tier the build compiled (KT_HAVE_*) and
 * the CPU has. Built with the baseline flags, so the CPU probe runs anywhere. */

#include <stdint.h>
#include <stdio.h>

#if defined(KT_HAVE_BASE)
int kt_run_kt_base(void);
#endif

#if defined(__loongarch64) && defined(KT_HAVE_LASX)
int kt_run_kt_lasx(void);
#if defined(__linux__)
#include <sys/auxv.h>
#endif
#endif

#if defined(__x86_64__) && defined(KT_HAVE_AVX2)
#include <cpuid.h>
int kt_run_kt_avx2(void);
#if defined(KT_HAVE_AVX512)
int kt_run_kt_avx512(void);
#endif

/* Every extension of the tier's variant flags, with the bits the dispatcher
 * checks: AVX2+BMI1+BMI2+LZCNT, plus F+BW+VL+VBMI+VBMI2 for AVX-512. */
static int kt_cpu_has(const int avx512) {
    unsigned int a, b, c, d;
    if (__get_cpuid_max(0, NULL) < 7) return 0;
    __cpuid_count(1, 0, a, b, c, d);
    if (!(c & (1U << 27))) return 0; /* OSXSAVE */
    uint32_t lo, hi;
    __asm__ volatile(".byte 0x0f, 0x01, 0xd0" : "=a"(lo), "=d"(hi) : "c"(0)); /* XGETBV */
    (void)hi;
    if ((lo & 0x6) != 0x6) return 0; /* XMM, YMM */
    __cpuid_count(7, 0, a, b, c, d);
    const unsigned int ebx7 = b;
    const unsigned int ecx7 = c;
    if (!(ebx7 & (1U << 3)) || !(ebx7 & (1U << 5)) || !(ebx7 & (1U << 8))) return 0;
    __cpuid_count(0x80000001U, 0, a, b, c, d);
    if (!(c & (1U << 5))) return 0; /* LZCNT */
    if (!avx512) return 1;
    if ((lo & 0xE0) != 0xE0) return 0; /* opmask, ZMM */
    return (ebx7 & (1U << 16)) && (ebx7 & (1U << 30)) && (ebx7 & (1U << 31)) &&
           (ecx7 & (1U << 1)) && (ecx7 & (1U << 6));
}
#endif

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
#if !defined(KT_HAVE_BASE)
    printf("SIMD kernels: needs a GNU-compatible compiler, skipped.\n");
    return 77;
#else
    int failed = kt_run_kt_base();
#if defined(__x86_64__) && defined(KT_HAVE_AVX2)
    if (kt_cpu_has(0))
        failed |= kt_run_kt_avx2();
    else
        printf("=== AVX2: not on this CPU, skipped ===\n");
#if defined(KT_HAVE_AVX512)
    if (kt_cpu_has(1))
        failed |= kt_run_kt_avx512();
    else
        printf("=== AVX-512: not on this CPU, skipped ===\n");
#endif
#endif
#if defined(__loongarch64) && defined(KT_HAVE_LASX)
#if defined(__linux__)
    // The dispatcher's probe: HWCAP_LOONGARCH_LASX.
    if (getauxval(AT_HWCAP) & (1UL << 5))
        failed |= kt_run_kt_lasx();
    else
#endif
        printf("=== LASX: not on this CPU, skipped ===\n");
#endif
    return failed ? 1 : 0;
#endif
}
