# ZXC - Lossless Compression Built for Ultra-Fast Decode

[![Build & Release](https://github.com/hellobertrand/zxc/actions/workflows/build.yml/badge.svg)](https://github.com/hellobertrand/zxc/actions/workflows/build.yml)
[![Fuzzing Status](https://oss-fuzz-build-logs.storage.googleapis.com/badges/zxc.svg)](https://oss-fuzz-build-logs.storage.googleapis.com/index.html#zxc)
[![Code Coverage](https://codecov.io/github/hellobertrand/zxc/branch/main/graph/badge.svg?token=LHA03HOA1X)](https://codecov.io/github/hellobertrand/zxc)
[![OpenSSF Scorecard](https://api.scorecard.dev/projects/github.com/hellobertrand/zxc/badge)](https://scorecard.dev/viewer/?uri=github.com/hellobertrand/zxc)
[![License](https://img.shields.io/badge/license-BSD--3--Clause-blue)](LICENSE)

<!-- [![Latest release](https://img.shields.io/github/v/release/hellobertrand/zxc)](https://github.com/hellobertrand/zxc/releases/latest) -->

ZXC is a fast lossless compression algorithm, targeting write-once, read-many workloads: data compressed once at build time, then decompressed on every device that reads it. It features an extremely fast decoder, with speeds of multiple GB/s per core: levels -1 to -6 decode 1.1x to 2.3x faster than LZ4 (`lz4 --fast`, `lz4` or `lz4hc`, whichever matches the ratio) at an equal or better compression ratio. Level -7, the densest, compresses better than `zstd -1` while decoding up to 3.3x faster.

ZXC also provides seekable archives for O(1) random access, in-place decompression, and dictionary compression for small data.

The ZXC format is fully specified in [FORMAT.md](docs/FORMAT.md) and guarded by public conformance vectors. This repository is the reference implementation, provided as an open-source BSD 3-Clause licensed C library and a command line utility producing and decoding `.zxc` files, with official bindings for Rust, Python, Node.js, Go and WASM. The design is described in the [whitepaper](docs/WHITEPAPER.md).

## Benchmarks

**Decompression speedup against the closest competitor at each ratio tier** — Silesia corpus (202 MB), single thread, reproducible with [lzbench](https://github.com/inikep/lzbench) and [TurboBench](https://github.com/powturbo/TurboBench):

| Machine | `-1` vs `lz4 --fast` | `-3` vs `lz4` | `-6` vs `lz4hc -9` | `-7` vs `zstd -1` |
| :--- | ---: | ---: | ---: | ---: |
| Apple M3 | **2.39x** | **2.24x** | **1.69x** | **3.28x** |
| Axion (Neoverse-V2) | **1.84x** | **1.54x** | **1.26x** | **2.18x** |
| EPYC 9B45 (Zen 5) | **1.86x** | **1.50x** | **1.10x** | **2.53x** |
| EPYC 7B13 (Zen 3) | **1.61x** | **1.27x** | **1.07x** | **2.36x** |

ZXC also compresses smaller in each pairing: 61.76 % vs 61.90 %, 46.08 % vs 47.32 %, 36.20 % vs
36.75 % and 33.06 % vs 34.53 % of the original size.

<p align="center">
  <a href="docs/images/bench-bars.svg">
    <img src="docs/images/bench-bars.svg" alt="Decompression speed of ZXC levels -1, -3, -6 and -7 next to lz4 --fast, lz4, lz4hc -9 and zstd -1 on Apple M3, Google Axion, AMD Zen 5 and AMD Zen 3: ZXC is faster at a smaller size in every pair" width="100%">
  </a>
</p>

Measured with lzbench 2.4.2 (by [@inikep](https://github.com/inikep)), `MOREFLAGS="-march=native"`:
Apple M3 (Clang 21, macOS 27), Google Axion / Neoverse-V2 (GCC 14, GCP C4A), AMD EPYC 9B45 / Zen 5
(GCP C4D) and AMD EPYC 7B13 / Zen 3 (GCP C2D), x86 with SMT disabled. Re-run on every commit ([latest logs](https://github.com/hellobertrand/zxc/actions/workflows/benchmark.yml)). TurboBench
carries ZXC alongside 70+ other codecs. Cycles per byte and memory:
**[whitepaper](docs/WHITEPAPER.md#7-performance-analysis-benchmarks)**.

### Every level, on every CPU

![Decompression speed vs compressed size: ZXC is faster than the LZ4 family and zstd -1 at an equal or smaller size on Apple M3, Google Axion, AMD Zen 5 and AMD Zen 3](docs/images/bench-scatter.svg)

### All codecs

Apple M3 (ARM64)

| Codec | Compression | Decompression | Ratio |
| :--- | ---: | ---: | ---: |
| **zxc 1.1.0 -1** | 1068 MB/s | **14905 MB/s** | **61.76 %** |
| **zxc 1.1.0 -2** | 679 MB/s | **12651 MB/s** | **53.86 %** |
| **zxc 1.1.0 -3** | 369 MB/s | **11041 MB/s** | **46.08 %** |
| **zxc 1.1.0 -4** | 307 MB/s | **10192 MB/s** | **42.14 %** |
| **zxc 1.1.0 -5** | 186 MB/s | **9391 MB/s** | **40.14 %** |
| **zxc 1.1.0 -6** | 23.1 MB/s | **7825 MB/s** | **36.20 %** |
| **zxc 1.1.0 -7** | 17.2 MB/s | **5866 MB/s** | **33.06 %** |
| zxc 1.1.0 -3 `--favor-encode-speed` | 430 MB/s | 9424 MB/s | 46.09 % |
| zxc 1.1.0 -4 `--favor-encode-speed` | 360 MB/s | 8891 MB/s | 42.02 % |
| zxc 1.1.0 -5 `--favor-encode-speed` | 243 MB/s | 8577 MB/s | 40.14 % |
| zxc 1.1.0 -6 `--favor-encode-speed` | 33.9 MB/s | 7731 MB/s | 36.42 % |
| zxc 1.1.0 -7 `--favor-encode-speed` | 26.8 MB/s | 5822 MB/s | 33.19 % |
| zxc 1.1.0 -3 `--favor-decode-speed` | 351 MB/s | 12151 MB/s | 47.29 % |
| zxc 1.1.0 -4 `--favor-decode-speed` | 293 MB/s | 11605 MB/s | 43.64 % |
| zxc 1.1.0 -5 `--favor-decode-speed` | 181 MB/s | 11147 MB/s | 41.89 % |
| zxc 1.1.0 -6 `--favor-decode-speed` | 23.3 MB/s | 9658 MB/s | 38.22 % |
| zxc 1.1.0 -7 `--favor-decode-speed` | 17.4 MB/s | 6677 MB/s | 34.70 % |
| lz4 1.11.0 --fast -17 | 1468 MB/s | 6237 MB/s | 61.90 % |
| lz4 1.11.0 | 873 MB/s | 4927 MB/s | 47.32 % |
| lz4hc 1.11.0 -9 | 51.8 MB/s | 4634 MB/s | 36.75 % |
| lzav 7.2 -1 | 779 MB/s | 4278 MB/s | 39.23 % |
| snappy 1.3.1 | 722 MB/s | 3427 MB/s | 47.85 % |
| zstd 1.6.0 --fast --1 | 805 MB/s | 2330 MB/s | 41.01 % |
| zstd 1.6.0 -1 | 715 MB/s | 1789 MB/s | 34.53 % |
| zstd 1.6.0 -3 | 441 MB/s | 1624 MB/s | 31.20 % |
| zlib 1.4 -1 | 166 MB/s | 450 MB/s | 36.45 % |

<details>
<summary>Google Axion (Neoverse-V2, ARM64)</summary>

| Codec | Compression | Decompression | Ratio |
| :--- | ---: | ---: | ---: |
| **zxc 1.1.0 -1** | 952 MB/s | **9532 MB/s** | **61.76 %** |
| **zxc 1.1.0 -2** | 624 MB/s | **7840 MB/s** | **53.86 %** |
| **zxc 1.1.0 -3** | 318 MB/s | **6619 MB/s** | **46.08 %** |
| **zxc 1.1.0 -4** | 242 MB/s | **6027 MB/s** | **42.14 %** |
| **zxc 1.1.0 -5** | 154 MB/s | **5698 MB/s** | **40.14 %** |
| **zxc 1.1.0 -6** | 18.4 MB/s | **4918 MB/s** | **36.20 %** |
| **zxc 1.1.0 -7** | 14.9 MB/s | **3667 MB/s** | **33.06 %** |
| zxc 1.1.0 -3 `--favor-encode-speed` | 373 MB/s | 6065 MB/s | 46.09 % |
| zxc 1.1.0 -4 `--favor-encode-speed` | 286 MB/s | 5605 MB/s | 42.02 % |
| zxc 1.1.0 -5 `--favor-encode-speed` | 195 MB/s | 5460 MB/s | 40.14 % |
| zxc 1.1.0 -6 `--favor-encode-speed` | 27.6 MB/s | 4856 MB/s | 36.42 % |
| zxc 1.1.0 -7 `--favor-encode-speed` | 22.0 MB/s | 3643 MB/s | 33.19 % |
| zxc 1.1.0 -3 `--favor-decode-speed` | 305 MB/s | 6884 MB/s | 47.29 % |
| zxc 1.1.0 -4 `--favor-decode-speed` | 233 MB/s | 6335 MB/s | 43.64 % |
| zxc 1.1.0 -5 `--favor-decode-speed` | 150 MB/s | 6152 MB/s | 41.89 % |
| zxc 1.1.0 -6 `--favor-decode-speed` | 19.3 MB/s | 5411 MB/s | 38.22 % |
| zxc 1.1.0 -7 `--favor-decode-speed` | 14.8 MB/s | 3850 MB/s | 34.70 % |
| lz4 1.11.0 --fast -17 | 1298 MB/s | 5193 MB/s | 61.90 % |
| lz4 1.11.0 | 749 MB/s | 4311 MB/s | 47.32 % |
| lz4hc 1.11.0 -9 | 42.7 MB/s | 3893 MB/s | 36.75 % |
| lzav 7.2 -1 | 645 MB/s | 2949 MB/s | 39.23 % |
| snappy 1.3.1 | 567 MB/s | 2294 MB/s | 47.85 % |
| zstd 1.6.0 --fast --1 | 629 MB/s | 2320 MB/s | 41.01 % |
| zstd 1.6.0 -1 | 554 MB/s | 1680 MB/s | 34.53 % |
| zstd 1.6.0 -3 | 340 MB/s | 1546 MB/s | 31.20 % |
| zlib 1.4 -1 | 115 MB/s | 389 MB/s | 36.45 % |

</details>

<details>
<summary>AMD EPYC 9B45 (Zen 5, x86_64)</summary>

| Codec | Compression | Decompression | Ratio |
| :--- | ---: | ---: | ---: |
| **zxc 1.1.0 -1** | 958 MB/s | **11275 MB/s** | **61.76 %** |
| **zxc 1.1.0 -2** | 638 MB/s | **10070 MB/s** | **53.86 %** |
| **zxc 1.1.0 -3** | 327 MB/s | **8190 MB/s** | **46.08 %** |
| **zxc 1.1.0 -4** | 252 MB/s | **7400 MB/s** | **42.14 %** |
| **zxc 1.1.0 -5** | 176 MB/s | **6863 MB/s** | **40.14 %** |
| **zxc 1.1.0 -6** | 19.5 MB/s | **5797 MB/s** | **36.20 %** |
| **zxc 1.1.0 -7** | 15.2 MB/s | **4759 MB/s** | **33.06 %** |
| zxc 1.1.0 -3 `--favor-encode-speed` | 384 MB/s | 6849 MB/s | 46.09 % |
| zxc 1.1.0 -4 `--favor-encode-speed` | 308 MB/s | 6337 MB/s | 42.02 % |
| zxc 1.1.0 -5 `--favor-encode-speed` | 208 MB/s | 6140 MB/s | 40.14 % |
| zxc 1.1.0 -6 `--favor-encode-speed` | 27.4 MB/s | 5699 MB/s | 36.42 % |
| zxc 1.1.0 -7 `--favor-encode-speed` | 22.1 MB/s | 4691 MB/s | 33.19 % |
| zxc 1.1.0 -3 `--favor-decode-speed` | 313 MB/s | 9210 MB/s | 47.29 % |
| zxc 1.1.0 -4 `--favor-decode-speed` | 243 MB/s | 8654 MB/s | 43.64 % |
| zxc 1.1.0 -5 `--favor-decode-speed` | 171 MB/s | 8509 MB/s | 41.89 % |
| zxc 1.1.0 -6 `--favor-decode-speed` | 19.5 MB/s | 7517 MB/s | 38.22 % |
| zxc 1.1.0 -7 `--favor-decode-speed` | 15.3 MB/s | 5814 MB/s | 34.70 % |
| lz4 1.11.0 --fast -17 | 1346 MB/s | 6065 MB/s | 61.90 % |
| lz4 1.11.0 | 822 MB/s | 5451 MB/s | 47.32 % |
| lz4hc 1.11.0 -9 | 43.0 MB/s | 5266 MB/s | 36.75 % |
| lzav 7.2 -1 | 715 MB/s | 3715 MB/s | 39.23 % |
| snappy 1.3.1 | 577 MB/s | 2444 MB/s | 47.89 % |
| zstd 1.6.0 --fast --1 | 668 MB/s | 2427 MB/s | 41.01 % |
| zstd 1.6.0 -1 | 608 MB/s | 1882 MB/s | 34.53 % |
| zstd 1.6.0 -3 | 371 MB/s | 1713 MB/s | 31.20 % |
| zlib 1.4 -1 | 137 MB/s | 401 MB/s | 36.45 % |

</details>

<details>
<summary>AMD EPYC 7B13 (Zen 3, x86_64)</summary>

| Codec | Compression | Decompression | Ratio |
| :--- | ---: | ---: | ---: |
| **zxc 1.1.0 -1** | 795 MB/s | **7965 MB/s** | **61.76 %** |
| **zxc 1.1.0 -2** | 533 MB/s | **6632 MB/s** | **53.86 %** |
| **zxc 1.1.0 -3** | 265 MB/s | **5189 MB/s** | **46.08 %** |
| **zxc 1.1.0 -4** | 206 MB/s | **4817 MB/s** | **42.14 %** |
| **zxc 1.1.0 -5** | 140 MB/s | **4770 MB/s** | **40.14 %** |
| **zxc 1.1.0 -6** | 13.6 MB/s | **4211 MB/s** | **36.20 %** |
| **zxc 1.1.0 -7** | 11.0 MB/s | **3218 MB/s** | **33.06 %** |
| zxc 1.1.0 -3 `--favor-encode-speed` | 311 MB/s | 4780 MB/s | 46.09 % |
| zxc 1.1.0 -4 `--favor-encode-speed` | 242 MB/s | 4473 MB/s | 42.02 % |
| zxc 1.1.0 -5 `--favor-encode-speed` | 168 MB/s | 4524 MB/s | 40.14 % |
| zxc 1.1.0 -6 `--favor-encode-speed` | 19.1 MB/s | 4149 MB/s | 36.42 % |
| zxc 1.1.0 -7 `--favor-encode-speed` | 15.6 MB/s | 3174 MB/s | 33.19 % |
| zxc 1.1.0 -3 `--favor-decode-speed` | 254 MB/s | 5296 MB/s | 47.29 % |
| zxc 1.1.0 -4 `--favor-decode-speed` | 199 MB/s | 4955 MB/s | 43.64 % |
| zxc 1.1.0 -5 `--favor-decode-speed` | 137 MB/s | 5022 MB/s | 41.89 % |
| zxc 1.1.0 -6 `--favor-decode-speed` | 13.8 MB/s | 4566 MB/s | 38.22 % |
| zxc 1.1.0 -7 `--favor-decode-speed` | 11.0 MB/s | 3367 MB/s | 34.70 % |
| lz4 1.11.0 --fast -17 | 1142 MB/s | 4943 MB/s | 61.90 % |
| lz4 1.11.0 | 670 MB/s | 4086 MB/s | 47.32 % |
| lz4hc 1.11.0 -9 | 35.1 MB/s | 3930 MB/s | 36.75 % |
| lzav 7.2 -1 | 516 MB/s | 3002 MB/s | 39.23 % |
| snappy 1.3.1 | 504 MB/s | 1817 MB/s | 47.89 % |
| zstd 1.6.0 --fast --1 | 483 MB/s | 1846 MB/s | 41.01 % |
| zstd 1.6.0 -1 | 442 MB/s | 1363 MB/s | 34.53 % |
| zstd 1.6.0 -3 | 234 MB/s | 1240 MB/s | 31.20 % |
| zlib 1.4 -1 | 105 MB/s | 353 MB/s | 36.45 % |

</details>

### Throughput over a link

![Speed-up over an uncompressed transfer as a function of link bandwidth, for ZXC, LZ4 and Zstandard, on four CPUs](docs/images/bench-link-throughput.svg)

> **Reading the chart**
>
> Data compressed once is read many times over a link: disk, network, another core. With transfer and decoding overlapped, a reader gets `min(decode speed, bandwidth ÷ ratio)` of original data per second. The chart divides that by the bandwidth, so 1x is sending the data uncompressed, and draws each codec at its best level for the link. Compression time is left out, as it is paid once.
>
> - **Below 0.4–0.6 GB/s the ratio decides**, and `zstd -3` is ahead.
> - **From there on, a ZXC level delivers the most data**: -7 up to 1.1–1.9 GB/s, then the faster levels in turn. No LZ4 or LZ4HC level is ever above the ZXC curve.
> - **Compression stops paying** once one decoding thread is slower than the link: past 8.0–14.9 GB/s for `zxc -1`, 4.9–6.2 GB/s for LZ4.

## Features

- **Write once, read many.** The encoder does the heavy lifting, so every device that reads the data decodes faster: content delivery, game assets, app bundles, firmware. Gains are largest on modern CPUs ([benchmarks](#benchmarks)).
- **O(1) random access.** An optional seek table (`-S`) decompresses any block without reading the rest.
- **Decodes in place.** One buffer instead of two, zero allocations with a static context: made for firmware, FOTA and bootloaders ([details](#in-place-decompression)).
- **Small payloads too.** A trained dictionary recovers ratio on 4–128 KB blocks ([details](#dictionary-compression)).
- **Runs everywhere.** x86_64, ARM64, ARMv7, ARMv6, RISC-V, POWER, s390x, i386, with hand-tuned SIMD (AVX2/AVX-512/NEON).
- **Production-grade.** Continuously fuzzed by OSS-Fuzz, ASan/UBSan/Valgrind-clean, a [specified wire format](docs/FORMAT.md) with conformance vectors, signed releases, BSD-3-Clause.

**Used in** [ClickHouse](https://clickhouse.com/docs/reference/statements/create/table/codec) (experimental column codec) · **Packaged in** Debian 14, Ubuntu 26.10, Homebrew, vcpkg, Conan, Winget · **Benchmarked in** lzbench & TurboBench

## Compression Levels

*   **Levels 1–2 (Fast):** real-time assets: games, UI.
*   **Levels 3–4 (Balanced, 3 is the default):** a better ratio than LZ4 at efficient compression speed.
*   **Level 5 (Compact):** embedded and firmware: a better ratio than LZ4, much faster decode than Zstandard.
*   **Level 6 (Density):** a better ratio *and* faster decode than LZ4HC on every measured platform; for archival, where compression time is amortized over many reads.
*   **Level 7 (Ultra):** fills the gap between LZ4HC and Zstandard. It is denser than `zstd -1` (33.06 % against 34.53 %) and decodes 2.2x to 3.3x faster. Compression is the slowest tier.

## Usage

### 1. CLI

```bash
# Compress. -z is implied, and the output name defaults to <input>.zxc
zxc assets.tar                        # level 3 (default) -> assets.tar.zxc
zxc -z -5 assets.tar assets.tar.zxc   # level 5
zxc -z -S assets.tar assets.tar.zxc   # seekable: O(1) random-access decompression
zxc -5 --favor-decode-speed assets.tar    # a few % larger, decompresses up to 25 % faster

# Decompress. "unzxc" (POSIX installs) is an alias for "zxc -d"
zxc -d assets.tar.zxc assets.tar
unzxc assets.tar.zxc assets.tar

# Decompress to stdout. "zxccat" (POSIX installs) runs "zxc -dcf" on each file
zxccat logs-1.zxc logs-2.zxc | grep ERROR

# Read a compressed file page by page in less (POSIX installs)
zxcless app.log.zxc

# Search compressed files with grep's options (POSIX installs)
zxcgrep -n ERROR logs-*.zxc

# Benchmark mode (testing speed on your machine)
zxc -b assets.tar
```

Every option is in `zxc --help` and the [man page](src/cli/zxc.1.md).

#### Using with `tar`

ZXC works as a drop-in external compressor for `tar` (reads stdin, writes stdout, returns 0 on success):

```bash
# GNU tar (Linux)
tar -I 'zxc -5' -cf archive.tar.zxc data/
tar -I 'zxc -d' -xf archive.tar.zxc

# bsdtar (macOS)
tar --use-compress-program='zxc -5' -cf archive.tar.zxc data/
tar --use-compress-program='zxc -d' -xf archive.tar.zxc

# Pipes (universal)
tar cf - data/ | zxc > archive.tar.zxc
zxc -d < archive.tar.zxc | tar xf -
```

### 2. API

The one-shot calls are stateless and **thread-safe**: buffers are caller-allocated with explicit
bounds, and the simple forms take a level and nothing else. Every other setting is a parameter
on a reusable context, set by identifier, so call sites stay readable and forward-compatible.
Contexts are per-thread: never share a `zxc_cctx` / `zxc_dctx` between threads.

```c
#include "zxc.h"

// One-shot: level 3, 512 KB blocks, no checksum, no dictionary
size_t bound = zxc_compress_bound(src_size);
int64_t compressed_size   = zxc_compress(src, src_size, dst, bound, ZXC_LEVEL_DEFAULT);
int64_t decompressed_size = zxc_decompress(dst, (size_t)compressed_size, out, out_capacity);

// Anything else: configure a context (settings persist across calls)
zxc_cctx* cctx = zxc_create_cctx();
zxc_cctx_set_param(cctx, ZXC_C_LEVEL, ZXC_LEVEL_COMPACT);
zxc_cctx_set_param(cctx, ZXC_C_CHECKSUM, 1);
compressed_size = zxc_compress_cctx(cctx, src, src_size, dst, bound);
zxc_free_cctx(cctx);

zxc_dctx* dctx = zxc_create_dctx();
zxc_dctx_set_param(dctx, ZXC_D_CHECKSUM, 1);                // verify what the archive carries
decompressed_size = zxc_decompress_dctx(dctx, dst, (size_t)compressed_size, out, out_capacity);
zxc_free_dctx(dctx);
```

The same contexts configure `zxc_stream_compress()` / `zxc_stream_decompress()` (multi-threaded
file streaming, one worker per core by default; the context is read, its buffers unused), skip
per-call allocation in tight loops, carry a dictionary (`zxc_cctx_set_dict()`), and with
`ZXC_C_SEEKABLE` set to 1 append a seek table for O(1) random access. A setter refuses an
out-of-range value rather than clamp it, and `0` restores a parameter's default.

**[👉 See complete examples and advanced usage](docs/EXAMPLES.md)** — stream API, reusable contexts,
seekable readers, dictionaries and numeric pre-filters, as full compilable programs.

## Installation

ZXC is packaged in the major ecosystems:

[![ConanCenter](https://repology.org/badge/version-for-repo/conancenter/zxc.svg)](https://repology.org/project/zxc/versions)
[![Vcpkg](https://repology.org/badge/version-for-repo/vcpkg/zxc.svg)](https://repology.org/project/zxc/versions)
[![Homebrew](https://repology.org/badge/version-for-repo/homebrew/zxc.svg)](https://repology.org/project/zxc/versions)
[![Debian 14](https://repology.org/badge/version-for-repo/debian_14/zxc.svg)](https://repology.org/project/zxc/versions)
[![Ubuntu 26.10](https://repology.org/badge/version-for-repo/ubuntu_26_10/zxc.svg)](https://repology.org/project/zxc/versions)

| Ecosystem | Install |
| :--- | :--- |
| [vcpkg](https://vcpkg.io/) | `vcpkg install zxc`, or `"dependencies": ["zxc"]` in `vcpkg.json` |
| [Conan](https://conan.io/) | `conan install -r conancenter --requires="zxc/[*]" --build=missing`, or `zxc/[*]` under `[requires]` in `conanfile.txt` |
| [Homebrew](https://formulae.brew.sh/formula/zxc) | `brew install zxc` |
| winget (Windows 10 1709+) | `winget install hellobertrand.zxc` |

The vcpkg, Conan Center and winget recipes are community-maintained and can lag a release behind;
if one does, open an issue on that registry's index repository. Rust, Python, Node.js, Go and WASM
packages: [Language Bindings](#language-bindings).

### From a release archive

Prebuilt binaries for Linux, Windows and macOS (x86_64 and ARM64) are on the
[Releases page](https://github.com/hellobertrand/zxc/releases), with a signed checksum manifest
and build attestations: [verification steps](docs/INSTALL.md#release-archives).

### In your project

```cmake
find_package(zxc REQUIRED)          # find_package(zxc CONFIG REQUIRED) via vcpkg or Conan
target_link_libraries(myapp PRIVATE zxc::zxc_lib)
```

```bash
cc myapp.c $(pkg-config --cflags --libs libzxc) -o myapp
```

Vendoring zxc instead — CMake `FetchContent` or `add_subdirectory()`, a Meson subproject or WrapDB —
and building from source, with the full option table and the PGO workflow:
**[docs/INSTALL.md](docs/INSTALL.md)**.

## Language Bindings

[![Crates.io](https://img.shields.io/crates/v/zxc-compress)](https://crates.io/crates/zxc-compress)
[![PyPi](https://img.shields.io/pypi/v/zxc-compress)](https://pypi.org/project/zxc-compress)
[![npm](https://img.shields.io/npm/v/zxc-compress)](https://www.npmjs.com/package/zxc-compress)

Official bindings maintained in this repository:

| Language | Package Manager | Install Command | Documentation | Author |
|----------|-----------------|-----------------|---------------|--------|
| **Rust** | [`crates.io`](https://crates.io/crates/zxc-compress) | `cargo add zxc-compress` | [README](bindings/rust/zxc/README.md) | [@hellobertrand](https://github.com/hellobertrand) |
| **Python**| [`PyPI`](https://pypi.org/project/zxc-compress) | `pip install zxc-compress` | [README](bindings/python/README.md) | [@nuberchardzer1](https://github.com/nuberchardzer1) |
| **Node.js**| [`npm`](https://www.npmjs.com/package/zxc-compress) | `npm install zxc-compress` | [README](bindings/nodejs/README.md) | [@hellobertrand](https://github.com/hellobertrand) |
| **Go** | `go get` | `go get github.com/hellobertrand/zxc/bindings/go` | [README](bindings/go/README.md) | [@hellobertrand](https://github.com/hellobertrand) |
| **WASM** | [`npm`](https://www.npmjs.com/package/zxc-wasm) | `npm install zxc-wasm` | [README](bindings/wasm/README.md) | [@hellobertrand](https://github.com/hellobertrand) |

Community-maintained bindings:

| Language | Package Manager | Install Command | Repository | Author |
| -------- | --------------- | --------------- | ---------- | ------ |
| **Go** (native, no cgo) | pkg.go.dev | `go get github.com/chmike/zxc-go` | <https://github.com/chmike/zxc-go> | [@chmike](https://github.com/chmike) |
| **Nim** | nimble | `nimble install zxc` | <https://github.com/openpeeps/zxc-nim> | [@georgelemon](https://github.com/georgelemon) |
| **Free Pascal** | Build from source | Clone the repository | <https://github.com/Xelitan/Free-Pascal-port-of-ZXC-compressor-decompressor> | [@Xelitan](https://github.com/Xelitan) |

## In-Place Decompression

A normal decode needs two buffers, so peak memory is *compressed + decompressed*. ZXC can decode **inside a single buffer**: place the archive at its end, and the decoder writes the output from its start.

```
buffer:  [ output → → →          | archive → → → ]
           ^ write cursor           ^ read cursor
```

Both cursors move right and a ZXC block never expands, so with a small margin the write cursor provably never catches the read cursor: peak memory drops to roughly *decompressed* alone. This is the shape of firmware images, FOTA payloads, bootloaders, game assets: anything read-only that already sits in RAM.

```c
size_t need = zxc_decompress_inplace_bound(archive, archive_size);   // reads header + footer only
uint8_t* buf = malloc(need);
memcpy(buf + (need - archive_size), archive, archive_size);          // archive at the end
int64_t n = zxc_decompress_inplace(buf, need, archive_size);         // decode from buf[0]
// buf[0 .. n) now holds the decompressed data
```

The margin is about one block, so small payloads want small blocks (`-B`). An undersized buffer, or an archive whose output would reach input not yet read, is rejected with an error, never silent corruption; both entry points are fuzzed. For kernel code and heapless targets, `zxc_decompress_inplace_dctx` with a static context touches no allocator at all. Margin and context sizes per block size, and the static-context API: [API.md](docs/API.md#zxc_decompress_inplace_bound).

## Dictionary Compression

For data compressed in **small blocks** (4 KB–128 KB), a pre-trained dictionary substantially
improves the ratio. It prefills the LZ77 window at the *start of each block*, so the smaller the
block, the more it gains: a single small payload, or a large corpus split into small blocks for
random access. A `.zxd` also carries a shared literal Huffman table (levels 6–7), which spares small
blocks their own 128-byte table header.

**Typical use cases:** JSON API responses, small game assets, structured logs, key-value store
records, RPC messages, seekable archives with small blocks.

```bash
# Train from a corpus of similar files. Without -o: ./dictionary_<dict_id>.zxd
zxc --train samples/*.json
zxc --train -o corpus.zxd samples/*.json     # -o also accepts a directory

# The same dictionary is required to decompress: pass it with -D, there is no auto-lookup
zxc -z -D corpus.zxd input.json
zxc -d -D corpus.zxd input.json.zxc
```

The archive records only the dictionary's `dict_id`: decompressing without it returns
`ZXC_ERROR_DICT_REQUIRED`, with the wrong one `ZXC_ERROR_DICT_MISMATCH`. From C:
[EXAMPLES.md](docs/EXAMPLES.md#using-a-pre-trained-dictionary) and
[API.md §11b](docs/API.md#11b-dictionary-api). Wire format:
[FORMAT.md §12](docs/FORMAT.md#12-pre-trained-dictionary-support).

## Block Size Tuning

Blocks are powers of two from 4 KB to 2 MB. The default, **512 KB**, favours ratio and decode speed: each block starts with a cold match history, so larger blocks mean fewer cold starts. For **streaming, embedded or memory-constrained** use, **256 KB** blocks halve the decompression context and cut the compression context by ~40 %, at a small cost in ratio and decode speed.

| Block Size | cctx memory | dctx memory | Ratio (level -3) | Decompression gain vs 256 KB |
|:----------:|:-----------:|:-----------:|:----------------:|:----------------------------:|
| 256 KB | ~1.04 MB | ~514 KB | 46.75% | — |
| 512 KB *(default)* | ~1.79 MB | ~1.0 MB | 46.08% *(−0.67 pp)* | +1% to +8% depending on CPU |

```bash
# CLI — fall back to 256 KB blocks (e.g. embedded / streaming)
zxc -B 256K -5 input_file output_file

# API
zxc_cctx* cctx = zxc_create_cctx();
zxc_cctx_set_param(cctx, ZXC_C_LEVEL, ZXC_LEVEL_COMPACT);
zxc_cctx_set_param(cctx, ZXC_C_BLOCK_SIZE, 256 * 1024);   // power of two, 4 KB..2 MB
```

## Format & Conformance

The wire format is fully specified in [`docs/FORMAT.md`](docs/FORMAT.md) (format version 9), so any third party can build an independent, interoperable decoder. Format v9 is frozen as of 1.0: every later release reads v9 archives. The pre-1.0 formats were clean breaks: v9 tools reject v8 archives, and [`docs/MIGRATION.md`](docs/MIGRATION.md) lists what changed and how to convert.

Two byte-frozen suites guard the format:

* **Decoder conformance** — [`tests/conformance/`](tests/conformance/README.md) ships public vectors per format version: `valid/*.zxc` streams with their expected output, and `invalid/*.zxc` streams a correct decoder **must** reject, at least one per row of the format's error table. Point your own decoder at them; locally, run the `conformance` CTest.
* **Encoder stability** — [`tests/format/`](tests/format/README.md) pins the exact bytes the encoder emits for every block type and integrity field; [`vector-stability.yml`](.github/workflows/vector-stability.yml) fails CI on any single-byte drift.

## Safety & Quality
* **Continuous fuzzing**: Google [OSS-Fuzz](https://github.com/google/oss-fuzz) runs eight harnesses (roundtrip, decompress, block, in-place, push streaming, multi-threaded FILE* streaming, seekable, dictionary) around the clock, covering over 80 % of the library's lines ([coverage history](https://introspector.oss-fuzz.com/project-profile?project=zxc)). The same harnesses run under ClusterFuzzLite (ASan + UBSan) on every pull request touching the library.
* **AI security scanning**: enrolled in Anthropic's [OSS Scanner](https://github.com/anthropics/oss-scanner), which tracks `main` against a project [threat model](https://github.com/anthropics/oss-scanner/blob/main/projects/zxc/threat_model.md).
* **Dynamic analysis**: the CTest suite runs under ASan, UBSan and Valgrind in CI, with coverage tracked on Codecov.
* **Static analysis**: Cppcheck, Clang Static Analyzer, CodeQL and Snyk.
* **Safe API**: every operation takes an explicit buffer capacity.

## License & Credits

**ZXC** Copyright © Bertrand Lebonnois and contributors.
Licensed under the **BSD 3-Clause License**. See LICENSE for details; bundled third-party components are listed in THIRD_PARTY_NOTICES.

**Third-Party Components:**
- **[rapidhash](https://github.com/Nicoshev/rapidhash)** by [Nicolas De Carli](https://github.com/Nicoshev) (MIT) - Used for high-speed, platform-independent checksums.

**Acknowledgements:**
- **[PivCo-Huffman](https://github.com/MarcinZukowski/pivco-huffman)** (PIVoted COding) by [Marcin Żukowski](https://github.com/MarcinZukowski) - the level-ordered layout and merge-based decode of ZXC's Huffman sections follow its design; implemented independently here. Special thanks to [Dougall Johnson](https://github.com/dougallj), whose idea of jointly nudging flat and length codes is behind the level 6 / 7 decode speedups.
