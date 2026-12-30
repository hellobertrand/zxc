// SPDX-License-Identifier: BSD-3-Clause
/*
 * ZXC - High-performance lossless compression
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */

/**
 * @file zxc_pivco_tables.c
 * @brief Lookup tables for the PivCo merge kernels and tree build (single definition).
 *
 * Expanded by the preprocessor - see zxc_pivco_tables.h for the layout contract.
 * Compiled once, outside the per-architecture variants.
 */

#include "zxc_pivco_tables.h"

#define ZXC_BIT(b, j) (((b) >> (j)) & 1)

// ZXC_RANKj(b): number of 1-bits of b below bit j.
#define ZXC_RANK0(b) 0
#define ZXC_RANK1(b) ZXC_BIT(b, 0)
#define ZXC_RANK2(b) (ZXC_RANK1(b) + ZXC_BIT(b, 1))
#define ZXC_RANK3(b) (ZXC_RANK2(b) + ZXC_BIT(b, 2))
#define ZXC_RANK4(b) (ZXC_RANK3(b) + ZXC_BIT(b, 3))
#define ZXC_RANK5(b) (ZXC_RANK4(b) + ZXC_BIT(b, 4))
#define ZXC_RANK6(b) (ZXC_RANK5(b) + ZXC_BIT(b, 5))
#define ZXC_RANK7(b) (ZXC_RANK6(b) + ZXC_BIT(b, 6))

// l, r: lanes of the next unread L and R elements when the row starts.
#define ZXC_LANE(l, r, b, j) (ZXC_BIT(b, j) ? (r) + ZXC_RANK##j(b) : (l) + (j) - ZXC_RANK##j(b))
#define ZXC_ROW(l, r, b)                                                                     \
    {ZXC_LANE(l, r, b, 0), ZXC_LANE(l, r, b, 1), ZXC_LANE(l, r, b, 2), ZXC_LANE(l, r, b, 3), \
     ZXC_LANE(l, r, b, 4), ZXC_LANE(l, r, b, 5), ZXC_LANE(l, r, b, 6), ZXC_LANE(l, r, b, 7)}
#define ZXC_ROWS4(l, r, b) \
    ZXC_ROW(l, r, b), ZXC_ROW(l, r, (b) + 1), ZXC_ROW(l, r, (b) + 2), ZXC_ROW(l, r, (b) + 3)
#define ZXC_ROWS16(l, r, b)                                                 \
    ZXC_ROWS4(l, r, b), ZXC_ROWS4(l, r, (b) + 4), ZXC_ROWS4(l, r, (b) + 8), \
        ZXC_ROWS4(l, r, (b) + 12)
#define ZXC_ROWS64(l, r, b)                                                      \
    ZXC_ROWS16(l, r, b), ZXC_ROWS16(l, r, (b) + 16), ZXC_ROWS16(l, r, (b) + 32), \
        ZXC_ROWS16(l, r, (b) + 48)
#define ZXC_ROWS256(l, r) \
    {ZXC_ROWS64(l, r, 0), ZXC_ROWS64(l, r, 64), ZXC_ROWS64(l, r, 128), ZXC_ROWS64(l, r, 192)}

const uint8_t zxc_pivco_idxa_u8[256][8] = ZXC_ROWS256(0, 16);

// Row pc0: the first half consumed 8 - pc0 elements of L and pc0 of R.
const uint8_t zxc_pivco_idxb_pre[9][256][8] = {
    ZXC_ROWS256(8, 16), ZXC_ROWS256(7, 17), ZXC_ROWS256(6, 18),
    ZXC_ROWS256(5, 19), ZXC_ROWS256(4, 20), ZXC_ROWS256(3, 21),
    ZXC_ROWS256(2, 22), ZXC_ROWS256(1, 23), ZXC_ROWS256(0, 24),
};

// ZXC_NTH(b, j): position of the j-th set bit of b, 7 when there is none.
#define ZXC_IS_NTH(b, j, k) (ZXC_BIT(b, k) && ZXC_RANK##k(b) == (j))
#define ZXC_NTH(b, j)          \
    (ZXC_IS_NTH(b, j, 0)   ? 0 \
     : ZXC_IS_NTH(b, j, 1) ? 1 \
     : ZXC_IS_NTH(b, j, 2) ? 2 \
     : ZXC_IS_NTH(b, j, 3) ? 3 \
     : ZXC_IS_NTH(b, j, 4) ? 4 \
     : ZXC_IS_NTH(b, j, 5) ? 5 \
     : ZXC_IS_NTH(b, j, 6) ? 6 \
                           : 7)
#define ZXC_PACK(b)                                              \
    {ZXC_NTH(b, 0), ZXC_NTH(b, 1), ZXC_NTH(b, 2), ZXC_NTH(b, 3), \
     ZXC_NTH(b, 4), ZXC_NTH(b, 5), ZXC_NTH(b, 6), ZXC_NTH(b, 7)}
#define ZXC_REV(b)                                                                       \
    (ZXC_BIT(b, 0) << 7 | ZXC_BIT(b, 1) << 6 | ZXC_BIT(b, 2) << 5 | ZXC_BIT(b, 3) << 4 | \
     ZXC_BIT(b, 4) << 3 | ZXC_BIT(b, 5) << 2 | ZXC_BIT(b, 6) << 1 | ZXC_BIT(b, 7))

// ZXC_EACH256(f): f(0), f(1), ... f(255).
#define ZXC_EACH4(f, b) f(b), f((b) + 1), f((b) + 2), f((b) + 3)
#define ZXC_EACH16(f, b) \
    ZXC_EACH4(f, b), ZXC_EACH4(f, (b) + 4), ZXC_EACH4(f, (b) + 8), ZXC_EACH4(f, (b) + 12)
#define ZXC_EACH64(f, b) \
    ZXC_EACH16(f, b), ZXC_EACH16(f, (b) + 16), ZXC_EACH16(f, (b) + 32), ZXC_EACH16(f, (b) + 48)
#define ZXC_EACH256(f) {ZXC_EACH64(f, 0), ZXC_EACH64(f, 64), ZXC_EACH64(f, 128), ZXC_EACH64(f, 192)}

const uint8_t zxc_pivco_pack_u8[256][8] = ZXC_EACH256(ZXC_PACK);

const uint8_t zxc_pivco_rev_u8[256] = ZXC_EACH256(ZXC_REV);
