# ZXC - Lossless Compression Built for Ultra-Fast Decode

**Decodes up to 2.41x faster than LZ4, at a smaller size.** Compress once, decompress everywhere.

[![Build & Release](https://github.com/hellobertrand/zxc/actions/workflows/build.yml/badge.svg)](https://github.com/hellobertrand/zxc/actions/workflows/build.yml)
[![Fuzzing Status](https://oss-fuzz-build-logs.storage.googleapis.com/badges/zxc.svg)](https://oss-fuzz-build-logs.storage.googleapis.com/index.html#zxc)
[![Code Coverage](https://codecov.io/github/hellobertrand/zxc/branch/main/graph/badge.svg?token=LHA03HOA1X)](https://codecov.io/github/hellobertrand/zxc)
[![OpenSSF Scorecard](https://api.scorecard.dev/projects/github.com/hellobertrand/zxc/badge)](https://scorecard.dev/viewer/?uri=github.com/hellobertrand/zxc)
[![License](https://img.shields.io/badge/license-BSD--3--Clause-blue)](LICENSE)

<!-- [![Latest release](https://img.shields.io/github/v/release/hellobertrand/zxc)](https://github.com/hellobertrand/zxc/releases/latest) -->

<p align="center">
  <a href="docs/images/bench-bars.svg">
    <img src="docs/images/bench-bars.svg" alt="Decompression speed of ZXC levels -1, -3, -6 and -7 next to lz4 --fast, lz4, lz4hc -12 and zstd -1 on Apple M3, Google Axion, AMD Zen 5 and AMD Zen 3: ZXC is faster at a smaller size in every pair" width="100%">
  </a>
</p>

ZXC is a fast lossless compression algorithm, targeting write-once, read-many workloads: data compressed once at build time, then decompressed on every device that reads it. It features an extremely fast decoder, with speeds of multiple GB/s per core: levels -1 to -6 decode 1.15x to 2.41x faster than LZ4 (`lz4 --fast`, `lz4` or `lz4hc`, whichever matches the ratio) at an equal or better compression ratio. Level -7, the densest, compresses better than `zstd -1` while decoding up to 3.6x faster.

ZXC also provides seekable archives for O(1) random access, in-place decompression, and dictionary compression for small data.

The ZXC format is fully specified in [FORMAT.md](docs/FORMAT.md) and guarded by public conformance vectors. This repository is the reference implementation, provided as an open-source BSD 3-Clause licensed C library and a command line utility producing and decoding `.zxc` files, with official bindings for Rust, Python, Node.js, Go and WASM. The design is described in the [whitepaper](docs/WHITEPAPER.md).

**Used in** [ClickHouse](https://clickhouse.com/docs/reference/statements/create/table/codec) (beta column codec) · **Packaged in** Debian 14, Ubuntu 26.10, Homebrew, vcpkg, Conan, Winget, Scoop · **Benchmarked in** lzbench & TurboBench

## Quickstart

```bash
brew install zxc                      # or vcpkg, Conan, winget, Scoop
zxc assets.tar                        # -> assets.tar.zxc
zxc -d assets.tar.zxc restored.tar
```

More: [other packages and prebuilt binaries](#installation) · [CLI](#1-cli) · [C API](#2-api)

## When to use ZXC

- **Yes, for data written once and read many times:** game assets, app bundles, firmware, content delivery, column stores.
- **Yes, if you need** O(1) random access, in-place decompression, or dictionaries for small payloads.
- **No, if you compress as often as you read:** `zxc -3` compresses 2.3x to 2.4x slower than `lz4`.
- **No, if size matters more than decode speed:** `zstd -3` compresses smaller, 31.20 % against 33.06 % for `zxc -7`.

## Benchmarks

**Decompression speedup against the closest competitor at each ratio tier** — Silesia corpus (202 MB), single thread, reproducible with [lzbench](https://github.com/inikep/lzbench) and [TurboBench](https://github.com/powturbo/TurboBench):

| Machine | `-1` vs `lz4 --fast` | `-3` vs `lz4` | `-6` vs `lz4hc -12` | `-7` vs `zstd -1` |
| :--- | ---: | ---: | ---: | ---: |
| Apple M3 | **2.39x** | **2.41x** | **1.87x** | **3.56x** |
| Axion (Neoverse-V2) | **1.83x** | **1.60x** | **1.31x** | **2.20x** |
| EPYC 9B45 (Zen 5) | **1.95x** | **1.66x** | **1.26x** | **2.72x** |
| EPYC 7B13 (Zen 3) | **1.64x** | **1.37x** | **1.15x** | **2.43x** |

ZXC also compresses smaller in each pairing: 61.76 % vs 61.90 %, 46.20 % vs 47.32 %, 36.20 % vs
36.46 % and 33.06 % vs 34.53 % of the original size. `-6` also compresses 1.1x to 1.4x faster than `lz4hc -12`.

Measured with lzbench 2.4.2 (by [@inikep](https://github.com/inikep)), `MOREFLAGS="-march=native"`:
Apple M3 (Clang 21, macOS 27), Google Axion / Neoverse-V2 (GCC 14, GCP C4A), AMD EPYC 9B45 / Zen 5
(GCP C4D) and AMD EPYC 7B13 / Zen 3 (GCP C2D), x86 with SMT disabled.
Each speed is the best of three runs. Re-run on every commit ([latest logs](https://github.com/hellobertrand/zxc/actions/workflows/benchmark.yml)). TurboBench
carries ZXC alongside 70+ other codecs. Cycles per byte and memory:
**[whitepaper](docs/WHITEPAPER.md#7-performance-analysis-benchmarks)**.

### Every level, on every CPU

![Decompression speed vs compressed size: ZXC is faster than the LZ4 family and zstd -1 at an equal or smaller size on Apple M3, Google Axion, AMD Zen 5 and AMD Zen 3](docs/images/bench-scatter.svg)

### All codecs

Apple M3 (ARM64)

| Codec | Compression | Decompression | Ratio |
| :--- | ---: | ---: | ---: |
| **zxc 1.2.0 -1** | 1034 MB/s | **14931 MB/s** | **61.76 %** |
| **zxc 1.2.0 -2** | 684 MB/s | **12692 MB/s** | **53.86 %** |
| **zxc 1.2.0 -3** | 385 MB/s | **11929 MB/s** | **46.20 %** |
| **zxc 1.2.0 -4** | 318 MB/s | **10731 MB/s** | **42.14 %** |
| **zxc 1.2.0 -5** | 197 MB/s | **10095 MB/s** | **40.00 %** |
| **zxc 1.2.0 -6** | 23.5 MB/s | **8788 MB/s** | **36.20 %** |
| **zxc 1.2.0 -7** | 17.5 MB/s | **6335 MB/s** | **33.06 %** |
| zxc 1.2.0 -3 `--favor-encode-speed` | 436 MB/s | 10390 MB/s | 46.22 % |
| zxc 1.2.0 -4 `--favor-encode-speed` | 362 MB/s | 9617 MB/s | 42.02 % |
| zxc 1.2.0 -5 `--favor-encode-speed` | 272 MB/s | 9323 MB/s | 40.09 % |
| zxc 1.2.0 -6 `--favor-encode-speed` | 33.8 MB/s | 8702 MB/s | 36.42 % |
| zxc 1.2.0 -7 `--favor-encode-speed` | 27.2 MB/s | 6298 MB/s | 33.19 % |
| zxc 1.2.0 -3 `--favor-decode-speed` | 369 MB/s | 12837 MB/s | 47.41 % |
| zxc 1.2.0 -4 `--favor-decode-speed` | 305 MB/s | 11881 MB/s | 43.64 % |
| zxc 1.2.0 -5 `--favor-decode-speed` | 191 MB/s | 11430 MB/s | 41.75 % |
| zxc 1.2.0 -6 `--favor-decode-speed` | 23.0 MB/s | 10372 MB/s | 38.22 % |
| zxc 1.2.0 -7 `--favor-decode-speed` | 17.4 MB/s | 6955 MB/s | 34.70 % |
| lz4 1.11.0 --fast -17 | 1480 MB/s | 6256 MB/s | 61.90 % |
| lz4 1.11.0 | 877 MB/s | 4949 MB/s | 47.32 % |
| lz4hc 1.11.0 -9 | 51.6 MB/s | 4642 MB/s | 36.75 % |
| lz4hc 1.11.0 -12 | 18.2 MB/s | 4702 MB/s | 36.46 % |
| lzav 7.2 -1 | 781 MB/s | 4319 MB/s | 39.23 % |
| snappy 1.3.1 | 727 MB/s | 3427 MB/s | 47.85 % |
| zstd 1.6.0 --fast --1 | 807 MB/s | 2347 MB/s | 41.01 % |
| zstd 1.6.0 -1 | 718 MB/s | 1779 MB/s | 34.53 % |
| zstd 1.6.0 -3 | 442 MB/s | 1615 MB/s | 31.20 % |
| zlib 1.4 -1 | 165 MB/s | 450 MB/s | 36.45 % |

<details>
<summary>Google Axion (Neoverse-V2, ARM64)</summary>

| Codec | Compression | Decompression | Ratio |
| :--- | ---: | ---: | ---: |
| **zxc 1.2.0 -1** | 936 MB/s | **9478 MB/s** | **61.76 %** |
| **zxc 1.2.0 -2** | 624 MB/s | **7839 MB/s** | **53.86 %** |
| **zxc 1.2.0 -3** | 324 MB/s | **6883 MB/s** | **46.20 %** |
| **zxc 1.2.0 -4** | 246 MB/s | **6119 MB/s** | **42.14 %** |
| **zxc 1.2.0 -5** | 161 MB/s | **5866 MB/s** | **40.00 %** |
| **zxc 1.2.0 -6** | 18.9 MB/s | **5176 MB/s** | **36.20 %** |
| **zxc 1.2.0 -7** | 14.9 MB/s | **3699 MB/s** | **33.06 %** |
| zxc 1.2.0 -3 `--favor-encode-speed` | 375 MB/s | 6353 MB/s | 46.22 % |
| zxc 1.2.0 -4 `--favor-encode-speed` | 286 MB/s | 5750 MB/s | 42.02 % |
| zxc 1.2.0 -5 `--favor-encode-speed` | 216 MB/s | 5620 MB/s | 40.09 % |
| zxc 1.2.0 -6 `--favor-encode-speed` | 27.6 MB/s | 5101 MB/s | 36.42 % |
| zxc 1.2.0 -7 `--favor-encode-speed` | 22.2 MB/s | 3668 MB/s | 33.19 % |
| zxc 1.2.0 -3 `--favor-decode-speed` | 314 MB/s | 7120 MB/s | 47.41 % |
| zxc 1.2.0 -4 `--favor-decode-speed` | 238 MB/s | 6425 MB/s | 43.64 % |
| zxc 1.2.0 -5 `--favor-decode-speed` | 157 MB/s | 6213 MB/s | 41.75 % |
| zxc 1.2.0 -6 `--favor-decode-speed` | 19.2 MB/s | 5578 MB/s | 38.22 % |
| zxc 1.2.0 -7 `--favor-decode-speed` | 14.9 MB/s | 3786 MB/s | 34.70 % |
| lz4 1.11.0 --fast -17 | 1306 MB/s | 5166 MB/s | 61.90 % |
| lz4 1.11.0 | 748 MB/s | 4302 MB/s | 47.32 % |
| lz4hc 1.11.0 -9 | 42.6 MB/s | 3886 MB/s | 36.75 % |
| lz4hc 1.11.0 -12 | 13.8 MB/s | 3966 MB/s | 36.46 % |
| lzav 7.2 -1 | 646 MB/s | 2951 MB/s | 39.23 % |
| snappy 1.3.1 | 567 MB/s | 2294 MB/s | 47.85 % |
| zstd 1.6.0 --fast --1 | 629 MB/s | 2321 MB/s | 41.01 % |
| zstd 1.6.0 -1 | 558 MB/s | 1680 MB/s | 34.53 % |
| zstd 1.6.0 -3 | 343 MB/s | 1547 MB/s | 31.20 % |
| zlib 1.4 -1 | 115 MB/s | 389 MB/s | 36.45 % |

</details>

<details>
<summary>AMD EPYC 9B45 (Zen 5, x86_64)</summary>

| Codec | Compression | Decompression | Ratio |
| :--- | ---: | ---: | ---: |
| **zxc 1.2.0 -1** | 954 MB/s | **11804 MB/s** | **61.76 %** |
| **zxc 1.2.0 -2** | 625 MB/s | **10542 MB/s** | **53.86 %** |
| **zxc 1.2.0 -3** | 335 MB/s | **9040 MB/s** | **46.20 %** |
| **zxc 1.2.0 -4** | 263 MB/s | **8062 MB/s** | **42.14 %** |
| **zxc 1.2.0 -5** | 187 MB/s | **7673 MB/s** | **40.00 %** |
| **zxc 1.2.0 -6** | 20.1 MB/s | **6900 MB/s** | **36.20 %** |
| **zxc 1.2.0 -7** | 15.6 MB/s | **5124 MB/s** | **33.06 %** |
| zxc 1.2.0 -3 `--favor-encode-speed` | 386 MB/s | 7726 MB/s | 46.22 % |
| zxc 1.2.0 -4 `--favor-encode-speed` | 303 MB/s | 7054 MB/s | 42.02 % |
| zxc 1.2.0 -5 `--favor-encode-speed` | 231 MB/s | 6897 MB/s | 40.09 % |
| zxc 1.2.0 -6 `--favor-encode-speed` | 28.4 MB/s | 6800 MB/s | 36.42 % |
| zxc 1.2.0 -7 `--favor-encode-speed` | 22.9 MB/s | 5055 MB/s | 33.19 % |
| zxc 1.2.0 -3 `--favor-decode-speed` | 322 MB/s | 9957 MB/s | 47.41 % |
| zxc 1.2.0 -4 `--favor-decode-speed` | 254 MB/s | 9189 MB/s | 43.64 % |
| zxc 1.2.0 -5 `--favor-decode-speed` | 183 MB/s | 9019 MB/s | 41.75 % |
| zxc 1.2.0 -6 `--favor-decode-speed` | 20.0 MB/s | 8536 MB/s | 38.22 % |
| zxc 1.2.0 -7 `--favor-decode-speed` | 15.7 MB/s | 5942 MB/s | 34.70 % |
| lz4 1.11.0 --fast -17 | 1333 MB/s | 6065 MB/s | 61.90 % |
| lz4 1.11.0 | 805 MB/s | 5439 MB/s | 47.32 % |
| lz4hc 1.11.0 -9 | 42.6 MB/s | 5263 MB/s | 36.75 % |
| lz4hc 1.11.0 -12 | 16.7 MB/s | 5488 MB/s | 36.46 % |
| lzav 7.2 -1 | 710 MB/s | 3627 MB/s | 39.23 % |
| snappy 1.3.1 | 573 MB/s | 2444 MB/s | 47.89 % |
| zstd 1.6.0 --fast --1 | 667 MB/s | 2419 MB/s | 41.01 % |
| zstd 1.6.0 -1 | 607 MB/s | 1885 MB/s | 34.53 % |
| zstd 1.6.0 -3 | 371 MB/s | 1719 MB/s | 31.20 % |
| zlib 1.4 -1 | 136 MB/s | 396 MB/s | 36.45 % |

</details>

<details>
<summary>AMD EPYC 7B13 (Zen 3, x86_64)</summary>

| Codec | Compression | Decompression | Ratio |
| :--- | ---: | ---: | ---: |
| **zxc 1.2.0 -1** | 793 MB/s | **8111 MB/s** | **61.76 %** |
| **zxc 1.2.0 -2** | 534 MB/s | **6745 MB/s** | **53.86 %** |
| **zxc 1.2.0 -3** | 277 MB/s | **5600 MB/s** | **46.20 %** |
| **zxc 1.2.0 -4** | 213 MB/s | **5103 MB/s** | **42.14 %** |
| **zxc 1.2.0 -5** | 151 MB/s | **5151 MB/s** | **40.00 %** |
| **zxc 1.2.0 -6** | 13.7 MB/s | **4681 MB/s** | **36.20 %** |
| **zxc 1.2.0 -7** | 11.0 MB/s | **3331 MB/s** | **33.06 %** |
| zxc 1.2.0 -3 `--favor-encode-speed` | 314 MB/s | 5216 MB/s | 46.22 % |
| zxc 1.2.0 -4 `--favor-encode-speed` | 242 MB/s | 4815 MB/s | 42.02 % |
| zxc 1.2.0 -5 `--favor-encode-speed` | 187 MB/s | 4909 MB/s | 40.09 % |
| zxc 1.2.0 -6 `--favor-encode-speed` | 18.8 MB/s | 4590 MB/s | 36.42 % |
| zxc 1.2.0 -7 `--favor-encode-speed` | 15.5 MB/s | 3285 MB/s | 33.19 % |
| zxc 1.2.0 -3 `--favor-decode-speed` | 267 MB/s | 5668 MB/s | 47.41 % |
| zxc 1.2.0 -4 `--favor-decode-speed` | 207 MB/s | 5201 MB/s | 43.64 % |
| zxc 1.2.0 -5 `--favor-decode-speed` | 147 MB/s | 5310 MB/s | 41.75 % |
| zxc 1.2.0 -6 `--favor-decode-speed` | 13.5 MB/s | 4888 MB/s | 38.22 % |
| zxc 1.2.0 -7 `--favor-decode-speed` | 10.9 MB/s | 3401 MB/s | 34.70 % |
| lz4 1.11.0 --fast -17 | 1148 MB/s | 4953 MB/s | 61.90 % |
| lz4 1.11.0 | 672 MB/s | 4101 MB/s | 47.32 % |
| lz4hc 1.11.0 -9 | 35.2 MB/s | 3937 MB/s | 36.75 % |
| lz4hc 1.11.0 -12 | 12.4 MB/s | 4074 MB/s | 36.46 % |
| lzav 7.2 -1 | 518 MB/s | 3002 MB/s | 39.23 % |
| snappy 1.3.1 | 505 MB/s | 1832 MB/s | 47.89 % |
| zstd 1.6.0 --fast --1 | 483 MB/s | 1848 MB/s | 41.01 % |
| zstd 1.6.0 -1 | 444 MB/s | 1370 MB/s | 34.53 % |
| zstd 1.6.0 -3 | 233 MB/s | 1246 MB/s | 31.20 % |
| zlib 1.4 -1 | 105 MB/s | 353 MB/s | 36.45 % |

</details>

### Throughput over a link

![Speed-up over an uncompressed transfer as a function of link bandwidth, for ZXC, LZ4 and Zstandard, on four CPUs](docs/images/bench-link-throughput.svg)

> **Reading the chart**
>
> Data compressed once is read many times over a link: disk, network, another core. With transfer and decoding overlapped, a reader gets `min(decode speed, bandwidth ÷ ratio)` of original data per second. The chart divides that by the bandwidth, so 1x is sending the data uncompressed, and draws each codec at its best level for the link. Compression time is left out, as it is paid once.
>
> - **Below 0.4–0.6 GB/s the ratio decides**, and `zstd -3` is ahead.
> - **From there on, a ZXC level delivers the most data**: -7 up to 1.1–2.1 GB/s, then the faster levels in turn. No LZ4 or LZ4HC level is ever above the ZXC curve.
> - **Compression stops paying** once one decoding thread is slower than the link: past 8.1–14.9 GB/s for `zxc -1`, 5.0–6.3 GB/s for LZ4.

## Features

- **Write once, read many.** The encoder does the heavy lifting, so every device that reads the data decodes faster: content delivery, game assets, app bundles, firmware. Gains are largest on modern CPUs ([benchmarks](#benchmarks)).
- **O(1) random access.** An optional seek table (`-S`) decompresses any block without reading the rest.
- **Decodes in place.** One buffer instead of two, zero allocations with a static context: made for firmware, FOTA and bootloaders ([details](#in-place-decompression)).
- **Small payloads too.** A trained dictionary recovers ratio on 4–128 KB blocks ([details](#dictionary-compression)).
- **Runs everywhere.** x86_64, ARM64, ARMv7, ARMv6, RISC-V, LoongArch, POWER, s390x, i386, with hand-tuned SIMD (AVX2/AVX-512/NEON/LSX).
- **Production-grade.** Continuously fuzzed by OSS-Fuzz, ASan/UBSan/Valgrind-clean, a [specified wire format](docs/FORMAT.md) with conformance vectors, signed releases, BSD-3-Clause.

## Compression Levels

*   **Levels 1–2 (Fast):** real-time assets: games, UI.
*   **Levels 3–4 (Balanced, 3 is the default):** a better ratio than LZ4 at efficient compression speed.
*   **Level 5 (Compact):** embedded and firmware: a better ratio than LZ4, much faster decode than Zstandard.
*   **Level 6 (Density):** a better ratio *and* faster decode than LZ4HC on every measured platform, even at its highest level (`lz4hc -12`); for archival, where compression time is amortized over many reads.
*   **Level 7 (Ultra):** fills the gap between LZ4HC and Zstandard. It is denser than `zstd -1` (33.06 % against 34.53 %) and decodes 2.2x to 3.6x faster. Compression is the slowest tier.

## Usage

### 1. CLI

```bash
# Compress. -z is implied, and the output name defaults to <input>.zxc
zxc assets.tar                        # level 3 (default) -> assets.tar.zxc
zxc -z -5 assets.tar assets.tar.zxc   # level 5
zxc -z -S assets.tar assets.tar.zxc   # seekable: O(1) random-access decompression
zxc -5 --favor-decode-speed assets.tar    # a few % larger, decompresses faster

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
[![Scoop](https://repology.org/badge/version-for-repo/scoop/zxc.svg)](https://repology.org/project/zxc/versions)

| Ecosystem | Install |
| :--- | :--- |
| [vcpkg](https://vcpkg.io/) | `vcpkg install zxc`, or `"dependencies": ["zxc"]` in `vcpkg.json` |
| [Conan](https://conan.io/) | `conan install -r conancenter --requires="zxc/[*]" --build=missing`, or `zxc/[*]` under `[requires]` in `conanfile.txt` |
| [Homebrew](https://formulae.brew.sh/formula/zxc) | `brew install zxc` |
| winget (Windows 10 1709+) | `winget install hellobertrand.zxc` |
| [Scoop](https://scoop.sh/#/apps?q=zxc) | `scoop install zxc` |

The vcpkg, Conan Center, winget and Scoop recipes are community-maintained and can lag a release behind;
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
| **C++** (C++23, header-only) | Build from source | Clone the repository | <https://github.com/toge/zxcpp> | [@toge](https://github.com/toge) |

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
[FORMAT.md, Pre-Trained Dictionary Support](docs/FORMAT.md#pre-trained-dictionary-support).

## Block Size Tuning

Blocks are powers of two from 4 KB to 2 MB. The default, **512 KB**, favours ratio and decode speed: each block starts with a cold match history, so larger blocks mean fewer cold starts. For **streaming, embedded or memory-constrained** use, **256 KB** blocks halve the decompression context and cut the compression context by ~40 %, at a small cost in ratio and decode speed.

| Block Size | cctx memory | dctx memory | Ratio (level -3) | Decompression gain vs 256 KB |
|:----------:|:-----------:|:-----------:|:----------------:|:----------------------------:|
| 256 KB | ~1.04 MB | ~514 KB | 46.86% | — |
| 512 KB *(default)* | ~1.79 MB | ~1.0 MB | 46.20% *(−0.66 pp)* | +1% to +8% depending on CPU |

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
- **[GCC Compile Farm](https://portal.cfarm.net/)** - for access to real machines across the architectures ZXC supports, used to build and test it beyond emulation.
