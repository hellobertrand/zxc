# ZXC: High-Performance Asymmetric Lossless Compression

**Version**: 1.1.0
**Date**: December 2026
**Author**: Bertrand Lebonnois

---

## 1. Executive Summary

Mobile games, embedded systems and firmware updates are compressed once, on x86 build servers, and decompressed millions of times on energy-constrained ARM devices.

LZ4 and its peers are symmetric: they spend as little on compression as on decompression, which wastes the one-time encoding budget. ZXC is asymmetric: a slow encoder shapes the stream so that the decoder runs as fast as the hardware allows. At its default level it decodes faster than LZ4 on ARM and x86, with smaller output (46.20 % against 47.32 % on Silesia).

## 2. The Efficiency Gap

Symmetric speed suits real-time logs or RAM swapping. For asset distribution it is wasted twice: the cycles saved on the build server benefit nobody, and every slow decode on a phone costs battery and heat.

## 3. Design

ZXC moves the work to the encoder, which lays out the stream for the pipelining and branch prediction of modern CPUs, ARMv8 first.

*   **Independent blocks**: levels 1 and 2 emit PAK blocks, higher levels SPL, with a RAW fallback when coding would not shrink the data. Blocks compress and decompress in parallel, and the seek table addresses any of them in O(1).
*   **Pipelined I/O**: a producer-consumer pipeline overlaps reading, coding and writing (§6).

> **ZXC is a pure LZ byte codec**: LZ77 matching plus entropy coding, with no type-aware or numeric block. Numeric and columnar data (timestamps, IDs, float columns) compress best behind a reversible pre-filter such as delta or byte-shuffle, which the caller applies because it knows the element type. See *Compressing Numeric Data* in [`EXAMPLES.md`](EXAMPLES.md).

## 4. Core Algorithms

### 4.1 LZ77 Engine

A hash table with chaining finds matches in a 64 KB window (16-bit offsets), whatever the block size. Levels 3 to 5 skip the chain where it costs more than it finds:

*   **Level 3**, on blocks without a dictionary where at most 20 % of sampled positions repeat 4 bytes less than 32 bytes back (most blocks): one probe in a table hashed on 8 bytes, one in the table hashed on 5, then three cheap candidates (the offset of the last match, the 8 bytes at the next position, the 8 bytes across the match end).
*   **Levels 4 and 5**, on the same blocks, and level 5 on every block without a dictionary from 16 KB up: hash rows. Positions whose 5-byte hash shares its high bits sit in a row of slots, each with an 8-bit tag, and one compare of all the tags selects the candidates, where the chain follows a link per candidate. Both try the offset of the last match first. Level 4 has rows of 7 slots and searches more positions; level 5 has rows of 31 slots.
*   **Lazy matching** (levels 3 to 5): a match is deferred when a better one starts at the next byte. Level 4 keeps this step for its shortest matches only; level 5 reduces it to one probe of the 5 bytes across the match end.

Levels 6 and 7 replace lazy matching with a price-based optimal parser (§5.4).

### 4.2 SIMD and Hardware Hashing
*   **ARM NEON**: `vld1q_u8` loads and `vceqq_u8` compares scan input at wire speed; `vminvq_u8` rejects non-matches early.
*   **x86**: AVX2 and AVX-512 paths over a portable SSE2 baseline, the x86-64 architectural guarantee. The SSE2 tier emulates the few SSE4.1 operations it needs (unsigned 32-bit max, byte blend, saturating `u32`→`u16` pack).
*   **Integrity**: blocks are validated with rapidhash, a non-cryptographic hash fast enough not to slow decoding.

### 4.3 Entropy Coding
*   **RLE** for runs of identical literal bytes.
*   **Prefix Varint** for length overflows (below).
*   **Canonical Huffman**, length-limited to 8 bits at level 6 and 11 at level 7, over the literals and, at level 7, the sequence tokens. Only the wire layout is new: PivCo transposes the code bits by tree level, so the decoder runs data-parallel merges instead of a serial bit chain.

#### Huffman decoding with the PivCo level-ordered layout

Classical Huffman decoding is a serial chain: a codeword's length must be known before the next one's position is. Interleaving N streams caps the parallelism at N. Format v7 replaced the layout with **PivCo-Huffman** (PIVoted COding, level-ordered Huffman), from [Żukowski 2026](https://marcinzukowski.github.io/pivco-huffman/paper-1.0/ph.html); the implementation here is independent.

*   **Same code, transposed bits**: the canonical code, the 128-byte code-length header and the compressed size (to within per-node byte padding) are those of classic Huffman. For every internal node of the tree, in BFS order, the section stores one branch bit per symbol routed through that node.
*   **Decoding is a list merge**: each tree level is rebuilt bottom-up, a node's bitmap saying how to interleave its two children's symbol lists. The merge is a byte shuffle (`TBL` on NEON, `pshufb` on SSSE3/AVX2, `vpexpandb` on AVX-512-VBMI2), with no gather and no per-symbol dependency, so throughput scales with SIMD width.
*   **Flat subtrees**: perfect subtrees whose leaves sit at the same relative depth `D ≥ 2` store packed `D`-bit residual codes (FORMAT.md § 5.2.1), decoded by table unpacking. They are common in the 8-bit-capped level-6 tables.
*   **Leaf pairs** decode by an XOR/blend on the bitmap (`out = sym0 ^ (delta & bitmask)`).
*   **No sub-stream sizes**: the popcount of a node's bitmap is its right child's element count.

On the literal sections of silesia.tar at level 7 it decodes faster than the 4-stream classic decoder it replaced, at identical ratio. The scalar fallback is slower than the SIMD kernels; embedded targets usually stay on levels 1 to 5, which have no entropy sections.

**Selection.** Each section encoding (RAW, RLE, Huffman, shared-table Huffman) is priced as `J = compressed_size + premium(level) × decoded_bytes`, and the cheapest wins: a Lagrangian trade of bytes against decode time. Below level 6, RLE pays 6.25 % of its decoded bytes, since it decodes slower than a copy on short repeated strings; at levels 6 and 7, entropy pays 1.6 % and RLE 0.4 %.

**Joint nudge (levels 6 and 7).** Before pricing, a DP pass flattens the code lengths wherever the modeled PivCo decode saving outweighs the size cost, at the same premium. The result stays a canonical, Kraft-exact code. Idea by Dougall Johnson (pivco-huffman issue #20).

#### Prefix Varint

The number of leading `1` bits in the first byte gives the total length, so the decoder knows the width before reading further, with no continuation bit per byte as in VByte. An N-byte varint carries `7N` payload bits.

| Prefix (Binary) | Total Bytes | Data Bits (1st Byte) | Total Data Bits | Range (Value < X) |
|-----------------|-------------|----------------------|-----------------|-------------------|
| `0xxxxxxx`      | 1           | 7                    | 7               | 128               |
| `10xxxxxx`      | 2           | 6                    | 14 (6+8)        | 16,384            |
| `110xxxxx`      | 3           | 5                    | 21 (5+8+8)      | 2,097,152 (2 MiB) |

A varint encodes `LL - MASK` or `ML - MASK`, both bounded by `ZXC_BLOCK_SIZE_MAX = 2 MiB`, so every valid varint fits in 3 bytes. A first byte of `0xE0` or more is out of spec and rejected, which removes integer overflow from the bounds arithmetic downstream. Longer prefixes are reserved for a format version that raises the limit.

**Example**: `300` (binary `100101100`) needs the 2-byte form. Byte 1 is the prefix `10` and the low 6 bits (`300 & 0x3F = 44`), `0xAC`; byte 2 is `300 >> 6 = 4`, `0x04`. Result: `0xAC 0x04`, decoded as `44 + (4 << 6) = 300`.

## 5. Format Design

[FORMAT.md](FORMAT.md) specifies every byte of the wire format, with worked hexdumps and public conformance vectors. This section explains the choices behind it and the encoder and decoder pipelines, which the specification leaves open.

### 5.1 Two Block Layouts

A data block is RAW (stored), SPL or PAK (FORMAT.md § 5). Levels 1 and 2 emit PAK, levels 3 to 7 SPL, and either falls back to RAW when the coded form would not shrink the data.

| Feature            | SPL (Split streams)             | PAK (Packed sequences)           |
|--------------------|---------------------------------|----------------------------------|
| **Sections**       | 4 (Lit, Tokens, Offsets, Extras)| 3 (Lit, Sequences, Extras)       |
| **Sequence Format**| 1-byte token + separate offset  | Packed 32-bit word               |
| **LL/ML Bits**     | 4 bits each (overflow at 15)    | 8 bits each (overflow at 255)    |
| **Memory Access**  | Multiple stream pointers        | Single aligned 4-byte reads      |
| **Decoder Speed**  | Fast                            | Fastest (optimized for ARM/x86)  |
| **RLE Support**    | Yes (literals)                  | No                               |
| **Huffman Literals** | Yes (level ≥ 6, ≥ 139 lits)   | No                               |
| **Parser**         | Lazy (≤ L5), Optimal DP (L6-L7) | Lazy                             |
| **Best For**       | General data, good compression  | Maximum decode throughput        |

PAK's packed word costs one aligned read per sequence: no pointer chasing between token and offset streams, better cache use, and a decoder unrolled 4x.

### 5.2 Descriptor Economy

A block writes a section size only when its header does not already imply it (FORMAT.md § 5.2); a PAK block writes none (§ 5.3). `N Literals` and `N Sequences` are on the wire anyway, so RAW literal and token sections need no descriptor, and the offset stream never does, its width being a header field. That leaves the two entropy-coded sizes, and the extras are the residue. The saving is 24 to 32 bytes per block against the earlier fixed table, about 2 % of a 4 KB block.

A new encoding costs a new `enc_*` value, one more `u32` descriptor if its size is not implied, and a format version bump: the bump is the intended mechanism, not a pool of reserved bytes.

### 5.3 Footer

A mandatory footer closes each frame (FORMAT.md § 8): an 8-byte archive digest when checksums are on, then the source size and the compressed frame size on the fewest bytes that hold them, and a last byte giving their two lengths. The sizes take 5 bytes for a small frame and 9 for a few hundred MB, against a fixed 16. A sequential decoder knows both values when it reaches the footer and checks the one valid encoding byte for byte. Read from the last byte, the compressed size locates the frame's header, which is what lets frames be concatenated (FORMAT.md § 2.1).

The digest folds every block's checksum in order: a whole-archive identity that a full decode and `zxc -t` verify, and that a seekable range read does not. Each block checksum is seeded with the block's position (§5.5), so a block out of place fails on its own; the digest adds a block replaced by a valid one at the same position.

### 5.4 Block Codecs

#### SPL (levels 3 to 7)

Encoding:
1.  **Parse**: LZ77 over a 64 KB window (§4.1). Levels 6 and 7 run a forward dynamic program: `dp[p]` holds the cheapest encoding of `src[0..p)`, each step emits a literal or any sub-length of the longest match at `p`, with static prices (literal ≈ 9 bits, match ≈ 24 bits plus varint extras), and backtracking from `dp[N]` yields the sequences. A long-match guard skips re-search inside a match, keeping the parse O(N) on repetitive data.
2.  **Streams**: each sequence splits into a literal run, a token `(LitLen << 4) | MatchLen`, an offset and, for lengths of 15 or more, a prefix varint in the extras. Offsets take 1 byte when none exceeds 255 (`enc_off = 1`), 2 bytes otherwise.
3.  **Literal coding**: RLE and, from level 6 with at least 139 literals, Huffman (`L = 8` at level 6, `L = 11` at level 7) in the PivCo layout (§4.3). Level 7 codes the tokens the same way (`enc_tok = 2`). A dictionary's shared literal table (§5.7) adds a fourth candidate without the 128-byte header (`enc_lit = 3`); a block with a literal the table does not cover uses its own table. The Lagrangian of §4.3 keeps the cheapest candidate.
4.  **Serialization**: sections are concatenated behind a descriptor for each coded one (§5.2), with zero padding when fewer than 32 bytes follow the literal section.

Decoding:
1.  **Sections**: sizes come from the header and the descriptors of the coded sections; the extras take the residue. A block with fewer than 32 bytes behind its literals is rejected.
2.  **Literals**: RAW is a view into the source; RLE expands in one pass; PivCo decodes by the SIMD merges of §4.3, the shared table having been validated once, when the dictionary was attached.
3.  **Tokens** (level 7): Huffman-coded tokens are decoded into scratch by a dedicated specialization of the block decoder, so the RAW-token path keeps its code shape.
4.  **Main loop**: reads the three streams together and copies with 16-byte literal loads and 32-byte match stores, overlapping matches taking dedicated copy primitives. Near the end of the buffer a bounds-checked loop takes over, so the main loop runs without bounds checks.

#### PAK (levels 1 and 2)

Encoding: the same parser with lazy matching and step skipping, then one 32-bit word per sequence (literal length, match length minus 5, 16-bit offset), raw literals, and a varint in the extras for lengths of 255 or more. No descriptor is written (FORMAT.md § 5.3).

Decoding: one aligned read per sequence. With enough output margin the loop handles 4 sequences per iteration, pre-read into registers and copied with 32-byte SIMD stores. Offsets are validated only until the output, dictionary included, exceeds 65536 bytes: past that point no 16-bit offset can reach below the buffer. Overlapping matches (offset below 32) take the same path as in SPL.

### 5.5 Data Integrity

Each block may carry a 32-bit checksum of its **decompressed** bytes: it answers "are the bytes handed back the ones that went in", not "is the payload intact".

*   **Whole pipeline**: an encoder or decoder defect, a divergence between SIMD variants, a miscompilation or a wrong dictionary accepted through a `dict_id` collision leave the payload intact and the output wrong. Only a checksum over the output sees them.
*   **Per block**: reading one block through the seek table verifies it, which a whole-file hash cannot do. The checksum is seeded with the block's position, so a moved block fails too.
*   **Cost**: verification is opt-in, and hashing the output costs in proportion to how well the data compresses, nothing on incompressible data. zstd's closest equivalent, an XXH64 of the whole frame, is off by default in libzstd and cannot vouch for a partial read.
*   **Trade-off**: a corrupted block is no longer rejected before decoding. The decoder is fuzzed to stay safe on malformed input, and a checksum is forgeable, so it was never a security boundary.

The algorithm field selects the hash; only rapidhash (`0`) is defined, its 64-bit result folded to 32 bits. rapidhash is based on wyhash and was developed by Nicolas De Carli.

### 5.6 Seekable Archives

An optional seek table (a `SEK` block before the footer, FORMAT.md § 5.5) gives O(1) random access. It holds groups of 64 blocks, each a `u64` anchor and one `u32` size per block, about 4.1 bytes per block. A block is found by one division (`block_index = offset / block_size`) and one bounded read from its group's anchor, with nothing of the table kept in memory. Groups are bounds-checked when loaded and each block header must agree with its entry, so a damaged entry costs only its group. The table is not authenticated: only the position-seeded block checksums bind a block to its index.

### 5.7 Pre-Trained Dictionaries

Blocks are encoded independently, so a small block (4 KB to 128 KB) has little history of its own. A pre-trained dictionary supplies it.

*   **Mechanism**: the dictionary (up to 64 KB, the LZ window) is logically prepended to every block: it seeds the hash tables at compression and sits before the output at decompression, so matches into it resolve by pointer arithmetic. Random access is preserved: load the dictionary once, decode any block.
*   **External and content-addressed**: `.zxd` files are referenced from the file header by a 32-bit `dict_id`, trained once and reused across archives. A decoder rejects a missing dictionary (`ZXC_ERROR_DICT_REQUIRED`) or a mismatched id (`ZXC_ERROR_DICT_MISMATCH`); the block checksums of §5.5 catch what a collision lets through.
*   **Shared literal table**: a dictionary also carries 128 bytes of Huffman code lengths trained on the corpus's post-LZ literals. Blocks that compress better with it use `enc_lit = 3` and skip the per-block header, which never pays off on small blocks. Ratio and decode speed improve on homogeneous corpora at small block sizes, tapering to neutral as blocks grow.
*   **Binding**: a raw in-memory dictionary (library API, no table) gives `dict_id = checksum(content)` and never produces `enc_lit = 3`; a `.zxd` gives `dict_id = checksum(LE32(checksum(content)) || table)`. No flag is on the wire: the decoder computes the id for what it was given and compares.
*   **File format**: FORMAT.md § 12.4. Files are identified by their magic word; the `.zxd` extension is cosmetic.
*   **Training**: `zxc_dict_train_content()` keeps the sample segments with the highest LZ77 match coverage and places the most matched at the end, where offsets are shortest. `zxc_dict_train_huf()` then compresses the samples with that dictionary and derives the table from the real post-LZ literals. Past an 8 MiB budget, 4 KB slices are strided across the corpus, so large corpora train in under a second. Unseen symbols get no code (covering all 256 at `L = 8` would force a uniform code); the per-block fallback handles them.
*   **Naming**: training to a directory writes `dictionary_<dict_id>.zxd`, the id in lowercase hex. The name is a tooling convention and never reaches the wire.

## 6. System Architecture (Threading)

**Compression**: the main thread slices the input into fixed-size chunks (a power of 2 from 4 KB to 2 MB, 512 KB by default) and submits them to a lock-free ring buffer. Workers compress chunks independently, each in its own `zxc_cctx_t`, and a writer thread restores the original order.

**Decompression**: the main thread scans block headers for boundaries and sizes. On a regular file, workers read their own payloads with positioned reads, small blocks travelling in batches; on a pipe, stdio feeds one block per job. Workers decode into pre-allocated buffers with wild copies (16- and 32-byte SIMD stores) wherever the output margin allows, and blocks are committed in order.

## 7. Performance Analysis (Benchmarks)

**Methodology.** lzbench 2.4.2 (by inikep), ZXC 1.1.0, built with `MOREFLAGS="-march=native"`, 512 KB blocks, checksums off, one thread, on [silesia.tar](https://github.com/DataCompression/corpus-collection/tree/main/Silesia-Corpus) (202 MB). The three Google Cloud instances run one thread per core (SMT disabled on the x86 C4D and C2D instances).
* **Client:** Apple M3, macOS 27, Clang 21
* **Cloud:** Google Axion (Neoverse-V2), Google Cloud C4A, Linux, GCC 14
* **Build:** AMD EPYC 9B45 (Zen 5, 2.1 GHz, SMT off), Google Cloud C4D, Linux, GCC 14
* **Production:** AMD EPYC 7B13 (Zen 3, 2.2 GHz, SMT off), Google Cloud C2D, Linux, GCC 14

Cycles per byte are `frequency / decompression speed`, at the base frequency (the performance-core frequency for the M3); lower is better. Throughput over a link is the speed-up over sending the data uncompressed, `min(Decode, Bandwidth × 100 / Ratio) / Bandwidth`, with each codec family at its best level for that bandwidth (Figure D), one decoding thread, transfer and decoding overlapped, and compression time left out as it is paid once; higher is better.

**Figure A**: Pareto Frontier — Compression Ratio vs. Decompression Speed (across 4 CPUs)

![Pareto Frontier — Compression Ratio vs Decompression Speed](./images/bench-pareto-decompression.svg)

**Figure A'**: Compression Ratio vs. Compression Speed (across 4 CPUs)

![Compression Ratio vs Compression Speed](./images/bench-pareto-compression.svg)


### 7.1 Client ARM64 Summary (Apple Silicon M3)

| Compressor | Decompression Speed (Ratio vs LZ4) | Compressed Size (Index LZ4=100) (Lower is Better) |
| :--- | :--- | :--- |
| **zxc 1.1.0 -1** | **2.97x** | **130.51** |
| **zxc 1.1.0 -2** | **2.52x** | **113.81** |
| **zxc 1.1.0 -3** | **2.28x** | **97.64** |
| **zxc 1.1.0 -4** | **2.06x** | **89.06** |
| **zxc 1.1.0 -5** | **1.89x** | **84.52** |
| **zxc 1.1.0 -6** | **1.58x** | **76.50** |
| **zxc 1.1.0 -7** | **1.19x** | **69.85** |
| lz4 1.11.0 --fast -17 | 1.26x | 130.81 |
| lz4 1.11.0 (Ref) | 1.00x | 100.00 |
| lz4hc 1.11.0 -9 | 0.94x | 77.65 |
| lz4hc 1.11.0 -12 | 0.95x | 77.04 |
| lzav 7.2 -1 | 0.86x | 82.90 |
| snappy 1.3.1 | 0.69x | 101.11 |
| zstd 1.6.0 --fast --1 | 0.48x | 86.66 |
| zstd 1.6.0 -1 | 0.36x | 72.98 |
| zstd 1.6.0 -3 | 0.33x | 65.94 |
| zlib 1.4 -1 | 0.09x | 77.03 |

**Decompression Efficiency (Cycles per Byte @ 4.05 GHz)**

| Compressor              | Cycles/Byte | Performance vs memcpy (*) |
| ----------------------- | ----------- | --------------------- |
| memcpy                  | 0.094       | 1.00x (baseline)      |
| **zxc 1.1.0 -1**       | **0.276**   | **2.9x**              |
| **zxc 1.1.0 -2**       | **0.326**   | **3.5x**              |
| **zxc 1.1.0 -3**       | **0.361**   | **3.8x**              |
| **zxc 1.1.0 -4**       | **0.398**   | **4.2x**              |
| **zxc 1.1.0 -5**       | **0.434**   | **4.6x**              |
| **zxc 1.1.0 -6**       | **0.519**   | **5.5x**              |
| **zxc 1.1.0 -7**       | **0.690**   | **7.3x**              |
| lz4 1.11.0              | 0.820       | 8.7x                  |
| lz4 1.11.0 --fast -17   | 0.649       | 6.9x                  |
| lz4hc 1.11.0 -9         | 0.874       | 9.3x                  |
| lz4hc 1.11.0 -12        | 0.862       | 9.2x                  |
| lzav 7.2 -1             | 0.949       | 10.1x                 |
| zstd 1.6.0 -1           | 2.260       | 24.0x                 |
| zstd 1.6.0 --fast --1   | 1.718       | 18.2x                 |
| zstd 1.6.0 -3           | 2.522       | 26.8x                 |
| snappy 1.3.1            | 1.182       | 12.6x                 |
| zlib 1.4 -1             | 9.020       | 95.8x                 |

**Throughput over a link**

| Link bandwidth | ZXC | LZ4 / LZ4HC | Zstandard |
| :--- | ---: | ---: | ---: |
| 125 MB/s (1 GbE) | 3.02x (`zxc -7`) | 2.74x (`lz4hc -12`) | **3.21x** (`zstd -3`) |
| 1.25 GB/s (10 GbE) | **3.02x** (`zxc -7`) | 2.74x (`lz4hc -12`) | 1.89x (`zstd --fast --1`) |
| 3 GB/s | **2.60x** (`zxc -6`) | 1.65x (`lz4`) | 0.79x (`zstd --fast --1`) |
| 7 GB/s (NVMe) | **1.78x** (`zxc -2`) | 0.89x (`lz4 --fast -17`) | 0.34x (`zstd --fast --1`) |

*Reading: on Apple M3, `zstd -3` leads below 531 MB/s, then a ZXC level: -7 up to 1.94 GB/s, the faster levels up to 14.7 GB/s. Past that, one decoding thread is slower than the link and compression stops paying (6.24 GB/s for LZ4). No LZ4 or LZ4HC level ever leads.*


### 7.2 Cloud Server Summary (ARM64 / Google Axion Neoverse-V2)

| Compressor | Decompression Speed (Ratio vs LZ4) | Compressed Size (Index LZ4=100) (Lower is Better) |
| :--- | :--- | :--- |
| **zxc 1.1.0 -1** | **2.19x** | **130.51** |
| **zxc 1.1.0 -2** | **1.81x** | **113.81** |
| **zxc 1.1.0 -3** | **1.56x** | **97.64** |
| **zxc 1.1.0 -4** | **1.40x** | **89.06** |
| **zxc 1.1.0 -5** | **1.32x** | **84.52** |
| **zxc 1.1.0 -6** | **1.14x** | **76.50** |
| **zxc 1.1.0 -7** | **0.85x** | **69.85** |
| lz4 1.11.0 --fast -17 | 1.20x | 130.81 |
| lz4 1.11.0 (Ref) | 1.00x | 100.00 |
| lz4hc 1.11.0 -9 | 0.90x | 77.65 |
| lz4hc 1.11.0 -12 | 0.92x | 77.04 |
| lzav 7.2 -1 | 0.69x | 82.90 |
| snappy 1.3.1 | 0.53x | 101.11 |
| zstd 1.6.0 --fast --1 | 0.54x | 86.66 |
| zstd 1.6.0 -1 | 0.39x | 72.98 |
| zstd 1.6.0 -3 | 0.36x | 65.94 |
| zlib 1.4 -1 | 0.09x | 77.03 |

**Decompression Efficiency (Cycles per Byte @ 2.6 GHz)**

| Compressor              | Cycles/Byte | Performance vs memcpy (*) |
| ----------------------- | ----------- | --------------------- |
| memcpy                  | 0.107       | 1.00x (baseline)      |
| **zxc 1.1.0 -1**       | **0.275**   | **2.6x**              |
| **zxc 1.1.0 -2**       | **0.333**   | **3.1x**              |
| **zxc 1.1.0 -3**       | **0.388**   | **3.6x**              |
| **zxc 1.1.0 -4**       | **0.432**   | **4.0x**              |
| **zxc 1.1.0 -5**       | **0.456**   | **4.3x**              |
| **zxc 1.1.0 -6**       | **0.529**   | **4.9x**              |
| **zxc 1.1.0 -7**       | **0.708**   | **6.6x**              |
| lz4 1.11.0              | 0.604       | 5.6x                  |
| lz4 1.11.0 --fast -17   | 0.503       | 4.7x                  |
| lz4hc 1.11.0 -9         | 0.668       | 6.2x                  |
| lz4hc 1.11.0 -12        | 0.654       | 6.1x                  |
| lzav 7.2 -1             | 0.881       | 8.2x                  |
| zstd 1.6.0 -1           | 1.547       | 14.4x                 |
| zstd 1.6.0 --fast --1   | 1.119       | 10.4x                 |
| zstd 1.6.0 -3           | 1.681       | 15.7x                 |
| snappy 1.3.1            | 1.134       | 10.6x                 |
| zlib 1.4 -1             | 6.684       | 62.4x                 |

**Throughput over a link**

| Link bandwidth | ZXC | LZ4 / LZ4HC | Zstandard |
| :--- | ---: | ---: | ---: |
| 125 MB/s (1 GbE) | 3.02x (`zxc -7`) | 2.74x (`lz4hc -12`) | **3.21x** (`zstd -3`) |
| 1.25 GB/s (10 GbE) | **2.94x** (`zxc -7`) | 2.74x (`lz4hc -12`) | 1.86x (`zstd --fast --1`) |
| 3 GB/s | **2.16x** (`zxc -3`) | 1.62x (`lz4 --fast -17`) | 0.77x (`zstd --fast --1`) |
| 7 GB/s (NVMe) | **1.35x** (`zxc -1`) | 0.74x (`lz4 --fast -17`) | 0.33x (`zstd --fast --1`) |

*Reading: on Google Axion, `zstd -3` leads below 511 MB/s, then a ZXC level: -7 up to 1.21 GB/s, the faster levels up to 9.45 GB/s. Past that, one decoding thread is slower than the link and compression stops paying (5.17 GB/s for LZ4). No LZ4 or LZ4HC level ever leads.*


### 7.3 Build Server Summary (x86_64 / AMD EPYC 9B45, Zen 5)

| Compressor | Decompression Speed (Ratio vs LZ4) | Compressed Size (Index LZ4=100) (Lower is Better) |
| :--- | :--- | :--- |
| **zxc 1.1.0 -1** | **2.08x** | **130.51** |
| **zxc 1.1.0 -2** | **1.84x** | **113.81** |
| **zxc 1.1.0 -3** | **1.54x** | **97.64** |
| **zxc 1.1.0 -4** | **1.38x** | **89.06** |
| **zxc 1.1.0 -5** | **1.27x** | **84.52** |
| **zxc 1.1.0 -6** | **1.09x** | **76.50** |
| **zxc 1.1.0 -7** | **0.88x** | **69.85** |
| lz4 1.11.0 --fast -17 | 1.12x | 130.81 |
| lz4 1.11.0 (Ref) | 1.00x | 100.00 |
| lz4hc 1.11.0 -9 | 0.96x | 77.65 |
| lz4hc 1.11.0 -12 | 1.01x | 77.04 |
| lzav 7.2 -1 | 0.67x | 82.90 |
| snappy 1.3.1 | 0.45x | 101.21 |
| zstd 1.6.0 --fast --1 | 0.45x | 86.66 |
| zstd 1.6.0 -1 | 0.35x | 72.98 |
| zstd 1.6.0 -3 | 0.32x | 65.94 |
| zlib 1.4 -1 | 0.07x | 77.03 |

**Decompression Efficiency (Cycles per Byte @ 2.1 GHz)**

| Compressor              | Cycles/Byte | Performance vs memcpy (*) |
| ----------------------- | ----------- | --------------------- |
| memcpy                  | 0.074       | 1.00x (baseline)      |
| **zxc 1.1.0 -1**       | **0.185**   | **2.5x**              |
| **zxc 1.1.0 -2**       | **0.209**   | **2.8x**              |
| **zxc 1.1.0 -3**       | **0.251**   | **3.4x**              |
| **zxc 1.1.0 -4**       | **0.280**   | **3.8x**              |
| **zxc 1.1.0 -5**       | **0.303**   | **4.1x**              |
| **zxc 1.1.0 -6**       | **0.355**   | **4.8x**              |
| **zxc 1.1.0 -7**       | **0.440**   | **5.9x**              |
| lz4 1.11.0              | 0.386       | 5.2x                  |
| lz4 1.11.0 --fast -17   | 0.345       | 4.6x                  |
| lz4hc 1.11.0 -9         | 0.400       | 5.4x                  |
| lz4hc 1.11.0 -12        | 0.383       | 5.1x                  |
| lzav 7.2 -1             | 0.574       | 7.7x                  |
| zstd 1.6.0 -1           | 1.111       | 14.9x                 |
| zstd 1.6.0 --fast --1   | 0.863       | 11.6x                 |
| zstd 1.6.0 -3           | 1.222       | 16.4x                 |
| snappy 1.3.1            | 0.861       | 11.6x                 |
| zlib 1.4 -1             | 5.263       | 70.7x                 |

**Throughput over a link**

| Link bandwidth | ZXC | LZ4 / LZ4HC | Zstandard |
| :--- | ---: | ---: | ---: |
| 125 MB/s (1 GbE) | 3.02x (`zxc -7`) | 2.74x (`lz4hc -12`) | **3.21x** (`zstd -3`) |
| 1.25 GB/s (10 GbE) | **3.02x** (`zxc -7`) | 2.74x (`lz4hc -12`) | 1.95x (`zstd --fast --1`) |
| 3 GB/s | **2.37x** (`zxc -4`) | 1.83x (`lz4hc -12`) | 0.81x (`zstd --fast --1`) |
| 7 GB/s (NVMe) | **1.62x** (`zxc -1`) | 0.87x (`lz4 --fast -17`) | 0.35x (`zstd --fast --1`) |

*Reading: on AMD EPYC 9B45, `zstd -3` leads below 568 MB/s, then a ZXC level: -7 up to 1.58 GB/s, the faster levels up to 11.3 GB/s. Past that, one decoding thread is slower than the link and compression stops paying (6.08 GB/s for LZ4). No LZ4 or LZ4HC level ever leads.*


### 7.4 Production Server Summary (x86_64 / AMD EPYC 7B13, Zen 3)

| Compressor | Decompression Speed (Ratio vs LZ4) | Compressed Size (Index LZ4=100) (Lower is Better) |
| :--- | :--- | :--- |
| **zxc 1.1.0 -1** | **1.94x** | **130.51** |
| **zxc 1.1.0 -2** | **1.62x** | **113.81** |
| **zxc 1.1.0 -3** | **1.30x** | **97.64** |
| **zxc 1.1.0 -4** | **1.19x** | **89.06** |
| **zxc 1.1.0 -5** | **1.18x** | **84.52** |
| **zxc 1.1.0 -6** | **1.04x** | **76.50** |
| **zxc 1.1.0 -7** | **0.78x** | **69.85** |
| lz4 1.11.0 --fast -17 | 1.21x | 130.81 |
| lz4 1.11.0 (Ref) | 1.00x | 100.00 |
| lz4hc 1.11.0 -9 | 0.96x | 77.65 |
| lz4hc 1.11.0 -12 | 0.99x | 77.04 |
| lzav 7.2 -1 | 0.73x | 82.90 |
| snappy 1.3.1 | 0.45x | 101.21 |
| zstd 1.6.0 --fast --1 | 0.45x | 86.66 |
| zstd 1.6.0 -1 | 0.33x | 72.98 |
| zstd 1.6.0 -3 | 0.30x | 65.94 |
| zlib 1.4 -1 | 0.09x | 77.03 |

**Decompression Efficiency (Cycles per Byte @ 2.2 GHz)**

| Compressor              | Cycles/Byte | Performance vs memcpy (*) |
| ----------------------- | ----------- | --------------------- |
| memcpy                  | 0.091       | 1.00x (baseline)      |
| **zxc 1.1.0 -1**       | **0.277**   | **3.1x**              |
| **zxc 1.1.0 -2**       | **0.331**   | **3.6x**              |
| **zxc 1.1.0 -3**       | **0.413**   | **4.5x**              |
| **zxc 1.1.0 -4**       | **0.451**   | **5.0x**              |
| **zxc 1.1.0 -5**       | **0.455**   | **5.0x**              |
| **zxc 1.1.0 -6**       | **0.515**   | **5.7x**              |
| **zxc 1.1.0 -7**       | **0.691**   | **7.6x**              |
| lz4 1.11.0              | 0.536       | 5.9x                  |
| lz4 1.11.0 --fast -17   | 0.443       | 4.9x                  |
| lz4hc 1.11.0 -9         | 0.558       | 6.1x                  |
| lz4hc 1.11.0 -12        | 0.540       | 5.9x                  |
| lzav 7.2 -1             | 0.731       | 8.0x                  |
| zstd 1.6.0 -1           | 1.605       | 17.7x                 |
| zstd 1.6.0 --fast --1   | 1.188       | 13.1x                 |
| zstd 1.6.0 -3           | 1.763       | 19.4x                 |
| snappy 1.3.1            | 1.201       | 13.2x                 |
| zlib 1.4 -1             | 6.197       | 68.3x                 |

**Throughput over a link**

| Link bandwidth | ZXC | LZ4 / LZ4HC | Zstandard |
| :--- | ---: | ---: | ---: |
| 125 MB/s (1 GbE) | 3.02x (`zxc -7`) | 2.74x (`lz4hc -12`) | **3.21x** (`zstd -3`) |
| 1.25 GB/s (10 GbE) | **2.76x** (`zxc -6`) | 2.74x (`lz4hc -12`) | 1.48x (`zstd --fast --1`) |
| 3 GB/s | **1.86x** (`zxc -2`) | 1.62x (`lz4 --fast -17`) | 0.62x (`zstd --fast --1`) |
| 7 GB/s (NVMe) | **1.13x** (`zxc -1`) | 0.71x (`lz4 --fast -17`) | 0.26x (`zstd --fast --1`) |

*Reading: on AMD EPYC 7B13, `zstd -3` leads below 413 MB/s, then a ZXC level: -7 up to 1.05 GB/s, the faster levels up to 7.94 GB/s. Past that, one decoding thread is slower than the link and compression stops paying (4.96 GB/s for LZ4). No LZ4 or LZ4HC level ever leads.*


### 7.5 Benchmarks Results

**Figure C**: Decompression Efficiency: Cycles Per Byte Comparison

![Benchmark Cycles Per Byte](./images/bench-cycles.svg)

**Figure D**: Throughput over a link — Speed-up over an Uncompressed Transfer, by Link Bandwidth

![Speed-up over an uncompressed transfer by link bandwidth](./images/bench-link-throughput.svg)


#### 7.5.1 ARM64 Architecture (Apple Silicon M3)

| Compressor name         | Compression| Decompress.| Compr. size | Ratio | Filename |
| ---------------         | -----------| -----------| ----------- | ----- | -------- |
| memcpy                  | 43050 MB/s | 43025 MB/s |   211947520 |100.00 | 1 files|
| **zxc 1.1.0 -1**           |  1035 MB/s | **14673 MB/s** |   130896288 | **61.76** | 1 files|
| **zxc 1.1.0 -2**           |   682 MB/s | **12438 MB/s** |   114152506 | **53.86** | 1 files|
| **zxc 1.1.0 -3**           |   372 MB/s | **11234 MB/s** |    97928142 | **46.20** | 1 files|
| **zxc 1.1.0 -4**           |   308 MB/s | **10171 MB/s** |    89323709 | **42.14** | 1 files|
| **zxc 1.1.0 -5**           |   193 MB/s |  **9330 MB/s** |    84774649 | **40.00** | 1 files|
| **zxc 1.1.0 -6**           |  23.2 MB/s |  **7803 MB/s** |    76724295 | **36.20** | 1 files|
| **zxc 1.1.0 -7**           |  17.4 MB/s |  **5871 MB/s** |    70060671 | **33.06** | 1 files|
| zxc 1.1.0 -es -3        |   434 MB/s |  9580 MB/s |    97955871 | 46.22 | 1 files|
| zxc 1.1.0 -es -4        |   363 MB/s |  8848 MB/s |    89065168 | 42.02 | 1 files|
| zxc 1.1.0 -es -5        |   271 MB/s |  8468 MB/s |    84961579 | 40.09 | 1 files|
| zxc 1.1.0 -es -6        |  34.2 MB/s |  7697 MB/s |    77189929 | 36.42 | 1 files|
| zxc 1.1.0 -es -7        |  26.8 MB/s |  5813 MB/s |    70335357 | 33.19 | 1 files|
| zxc 1.1.0 -ds -3        |   354 MB/s | 12461 MB/s |   100478269 | 47.41 | 1 files|
| zxc 1.1.0 -ds -4        |   293 MB/s | 11596 MB/s |    92499277 | 43.64 | 1 files|
| zxc 1.1.0 -ds -5        |   187 MB/s | 11128 MB/s |    88491284 | 41.75 | 1 files|
| zxc 1.1.0 -ds -6        |  23.3 MB/s |  9637 MB/s |    81009981 | 38.22 | 1 files|
| zxc 1.1.0 -ds -7        |  17.1 MB/s |  6685 MB/s |    73550371 | 34.70 | 1 files|
| lz4 1.11.0              |   874 MB/s |  4938 MB/s |   100297438 | 47.32 | 1 files|
| lz4 1.11.0 --fast -17   |  1473 MB/s |  6240 MB/s |   131194546 | 61.90 | 1 files|
| lz4hc 1.11.0 -9         |  52.0 MB/s |  4632 MB/s |    77884448 | 36.75 | 1 files|
| lz4hc 1.11.0 -12        |  18.2 MB/s |  4698 MB/s |    77265767 | 36.46 | 1 files|
| lzav 7.2 -1             |   773 MB/s |  4269 MB/s |    83147688 | 39.23 | 1 files|
| snappy 1.3.1            |   722 MB/s |  3425 MB/s |   101415443 | 47.85 | 1 files|
| zstd 1.6.0 --fast --1   |   804 MB/s |  2358 MB/s |    86916294 | 41.01 | 1 files|
| zstd 1.6.0 -1           |   716 MB/s |  1792 MB/s |    73193704 | 34.53 | 1 files|
| zstd 1.6.0 -3           |   440 MB/s |  1606 MB/s |    66133500 | 31.20 | 1 files|
| zlib 1.4 -1             |   165 MB/s |   449 MB/s |    77259029 | 36.45 | 1 files|


#### 7.5.2 ARM64 Architecture (Google Axion Neoverse-V2)

| Compressor name         | Compression| Decompress.| Compr. size | Ratio | Filename |
| ---------------         | -----------| -----------| ----------- | ----- | -------- |
| memcpy                  | 25212 MB/s | 24267 MB/s |   211947520 |100.00 | 1 files|
| **zxc 1.1.0 -1**           |   936 MB/s |  **9446 MB/s** |   130896288 | **61.76** | 1 files|
| **zxc 1.1.0 -2**           |   625 MB/s |  **7810 MB/s** |   114152506 | **53.86** | 1 files|
| **zxc 1.1.0 -3**           |   320 MB/s |  **6705 MB/s** |    97928142 | **46.20** | 1 files|
| **zxc 1.1.0 -4**           |   242 MB/s |  **6024 MB/s** |    89323709 | **42.14** | 1 files|
| **zxc 1.1.0 -5**           |   159 MB/s |  **5698 MB/s** |    84774649 | **40.00** | 1 files|
| **zxc 1.1.0 -6**           |  19.0 MB/s |  **4918 MB/s** |    76724295 | **36.20** | 1 files|
| **zxc 1.1.0 -7**           |  14.9 MB/s |  **3671 MB/s** |    70060671 | **33.06** | 1 files|
| zxc 1.1.0 -es -3        |   376 MB/s |  6159 MB/s |    97955871 | 46.22 | 1 files|
| zxc 1.1.0 -es -4        |   286 MB/s |  5606 MB/s |    89065168 | 42.02 | 1 files|
| zxc 1.1.0 -es -5        |   216 MB/s |  5512 MB/s |    84961579 | 40.09 | 1 files|
| zxc 1.1.0 -es -6        |  27.6 MB/s |  4867 MB/s |    77189929 | 36.42 | 1 files|
| zxc 1.1.0 -es -7        |  22.0 MB/s |  3637 MB/s |    70335357 | 33.19 | 1 files|
| zxc 1.1.0 -ds -3        |   306 MB/s |  6955 MB/s |   100478269 | 47.41 | 1 files|
| zxc 1.1.0 -ds -4        |   233 MB/s |  6321 MB/s |    92499277 | 43.64 | 1 files|
| zxc 1.1.0 -ds -5        |   155 MB/s |  6146 MB/s |    88491284 | 41.75 | 1 files|
| zxc 1.1.0 -ds -6        |  19.2 MB/s |  5387 MB/s |    81009981 | 38.22 | 1 files|
| zxc 1.1.0 -ds -7        |  14.8 MB/s |  3846 MB/s |    73550371 | 34.70 | 1 files|
| lz4 1.11.0              |   749 MB/s |  4306 MB/s |   100297438 | 47.32 | 1 files|
| lz4 1.11.0 --fast -17   |  1301 MB/s |  5173 MB/s |   131194546 | 61.90 | 1 files|
| lz4hc 1.11.0 -9         |  42.7 MB/s |  3890 MB/s |    77884448 | 36.75 | 1 files|
| lz4hc 1.11.0 -12        |  13.8 MB/s |  3973 MB/s |    77265767 | 36.46 | 1 files|
| lzav 7.2 -1             |   646 MB/s |  2950 MB/s |    83147688 | 39.23 | 1 files|
| snappy 1.3.1            |   567 MB/s |  2293 MB/s |   101415443 | 47.85 | 1 files|
| zstd 1.6.0 --fast --1   |   629 MB/s |  2323 MB/s |    86916294 | 41.01 | 1 files|
| zstd 1.6.0 -1           |   558 MB/s |  1681 MB/s |    73193704 | 34.53 | 1 files|
| zstd 1.6.0 -3           |   343 MB/s |  1547 MB/s |    66133500 | 31.20 | 1 files|
| zlib 1.4 -1             |   115 MB/s |   389 MB/s |    77259029 | 36.45 | 1 files|


#### 7.5.3 x86_64 Architecture (AMD EPYC 9B45)

| Compressor name         | Compression| Decompress.| Compr. size | Ratio | Filename |
| ---------------         | -----------| -----------| ----------- | ----- | -------- |
| memcpy                  | 28186 MB/s | 28215 MB/s |   211947520 |100.00 | 1 files|
| **zxc 1.1.0 -1**           |   957 MB/s | **11331 MB/s** |   130896288 | **61.76** | 1 files|
| **zxc 1.1.0 -2**           |   638 MB/s | **10024 MB/s** |   114152506 | **53.86** | 1 files|
| **zxc 1.1.0 -3**           |   329 MB/s |  **8383 MB/s** |    97928142 | **46.20** | 1 files|
| **zxc 1.1.0 -4**           |   256 MB/s |  **7512 MB/s** |    89323709 | **42.14** | 1 files|
| **zxc 1.1.0 -5**           |   188 MB/s |  **6938 MB/s** |    84774649 | **40.00** | 1 files|
| **zxc 1.1.0 -6**           |  20.3 MB/s |  **5913 MB/s** |    76724295 | **36.20** | 1 files|
| **zxc 1.1.0 -7**           |  15.7 MB/s |  **4768 MB/s** |    70060671 | **33.06** | 1 files|
| zxc 1.1.0 -es -3        |   382 MB/s |  7001 MB/s |    97955871 | 46.22 | 1 files|
| zxc 1.1.0 -es -4        |   308 MB/s |  6438 MB/s |    89065168 | 42.02 | 1 files|
| zxc 1.1.0 -es -5        |   229 MB/s |  6192 MB/s |    84961579 | 40.09 | 1 files|
| zxc 1.1.0 -es -6        |  28.6 MB/s |  5833 MB/s |    77189929 | 36.42 | 1 files|
| zxc 1.1.0 -es -7        |  22.9 MB/s |  4712 MB/s |    70335357 | 33.19 | 1 files|
| zxc 1.1.0 -ds -3        |   315 MB/s |  9413 MB/s |   100478269 | 47.41 | 1 files|
| zxc 1.1.0 -ds -4        |   247 MB/s |  8723 MB/s |    92499277 | 43.64 | 1 files|
| zxc 1.1.0 -ds -5        |   182 MB/s |  8560 MB/s |    88491284 | 41.75 | 1 files|
| zxc 1.1.0 -ds -6        |  20.2 MB/s |  7601 MB/s |    81009981 | 38.22 | 1 files|
| zxc 1.1.0 -ds -7        |  15.7 MB/s |  5826 MB/s |    73550371 | 34.70 | 1 files|
| lz4 1.11.0              |   805 MB/s |  5444 MB/s |   100297438 | 47.32 | 1 files|
| lz4 1.11.0 --fast -17   |  1331 MB/s |  6085 MB/s |   131194546 | 61.90 | 1 files|
| lz4hc 1.11.0 -9         |  42.8 MB/s |  5252 MB/s |    77884448 | 36.75 | 1 files|
| lz4hc 1.11.0 -12        |  16.7 MB/s |  5482 MB/s |    77265767 | 36.46 | 1 files|
| lzav 7.2 -1             |   722 MB/s |  3660 MB/s |    83147688 | 39.23 | 1 files|
| snappy 1.3.1            |   574 MB/s |  2438 MB/s |   101512076 | 47.89 | 1 files|
| zstd 1.6.0 --fast --1   |   669 MB/s |  2432 MB/s |    86916294 | 41.01 | 1 files|
| zstd 1.6.0 -1           |   607 MB/s |  1890 MB/s |    73193704 | 34.53 | 1 files|
| zstd 1.6.0 -3           |   370 MB/s |  1719 MB/s |    66133500 | 31.20 | 1 files|
| zlib 1.4 -1             |   137 MB/s |   399 MB/s |    77259029 | 36.45 | 1 files|


#### 7.5.4 x86_64 Architecture (AMD EPYC 7B13, Zen 3)

| Compressor name         | Compression| Decompress.| Compr. size | Ratio | Filename |
| ---------------         | -----------| -----------| ----------- | ----- | -------- |
| memcpy                  | 24200 MB/s | 24235 MB/s |   211947520 |100.00 | 1 files|
| **zxc 1.1.0 -1**           |   797 MB/s |  **7941 MB/s** |   130896288 | **61.76** | 1 files|
| **zxc 1.1.0 -2**           |   534 MB/s |  **6656 MB/s** |   114152506 | **53.86** | 1 files|
| **zxc 1.1.0 -3**           |   263 MB/s |  **5332 MB/s** |    97928142 | **46.20** | 1 files|
| **zxc 1.1.0 -4**           |   207 MB/s |  **4877 MB/s** |    89323709 | **42.14** | 1 files|
| **zxc 1.1.0 -5**           |   147 MB/s |  **4839 MB/s** |    84774649 | **40.00** | 1 files|
| **zxc 1.1.0 -6**           |  13.5 MB/s |  **4271 MB/s** |    76724295 | **36.20** | 1 files|
| **zxc 1.1.0 -7**           |  11.0 MB/s |  **3185 MB/s** |    70060671 | **33.06** | 1 files|
| zxc 1.1.0 -es -3        |   313 MB/s |  4895 MB/s |    97955871 | 46.22 | 1 files|
| zxc 1.1.0 -es -4        |   242 MB/s |  4537 MB/s |    89065168 | 42.02 | 1 files|
| zxc 1.1.0 -es -5        |   188 MB/s |  4545 MB/s |    84961579 | 40.09 | 1 files|
| zxc 1.1.0 -es -6        |  18.9 MB/s |  4198 MB/s |    77189929 | 36.42 | 1 files|
| zxc 1.1.0 -es -7        |  15.6 MB/s |  3162 MB/s |    70335357 | 33.19 | 1 files|
| zxc 1.1.0 -ds -3        |   256 MB/s |  5458 MB/s |   100478269 | 47.41 | 1 files|
| zxc 1.1.0 -ds -4        |   199 MB/s |  5026 MB/s |    92499277 | 43.64 | 1 files|
| zxc 1.1.0 -ds -5        |   144 MB/s |  5115 MB/s |    88491284 | 41.75 | 1 files|
| zxc 1.1.0 -ds -6        |  13.8 MB/s |  4641 MB/s |    81009981 | 38.22 | 1 files|
| zxc 1.1.0 -ds -7        |  11.0 MB/s |  3351 MB/s |    73550371 | 34.70 | 1 files|
| lz4 1.11.0              |   673 MB/s |  4102 MB/s |   100297438 | 47.32 | 1 files|
| lz4 1.11.0 --fast -17   |  1148 MB/s |  4962 MB/s |   131194546 | 61.90 | 1 files|
| lz4hc 1.11.0 -9         |  35.3 MB/s |  3941 MB/s |    77884448 | 36.75 | 1 files|
| lz4hc 1.11.0 -12        |  12.4 MB/s |  4074 MB/s |    77265767 | 36.46 | 1 files|
| lzav 7.2 -1             |   513 MB/s |  3011 MB/s |    83147688 | 39.23 | 1 files|
| snappy 1.3.1            |   507 MB/s |  1832 MB/s |   101512076 | 47.89 | 1 files|
| zstd 1.6.0 --fast --1   |   485 MB/s |  1852 MB/s |    86916294 | 41.01 | 1 files|
| zstd 1.6.0 -1           |   445 MB/s |  1371 MB/s |    73193704 | 34.53 | 1 files|
| zstd 1.6.0 -3           |   233 MB/s |  1248 MB/s |    66133500 | 31.20 | 1 files|
| zlib 1.4 -1             |   106 MB/s |   355 MB/s |    77259029 | 36.45 | 1 files|


### 7.6 Memory Usage per Compression Context

| Block Size            | Levels -1 to -5 | Levels -6 and -7   |
|:---------------------:|----------------:|-------------------:|
| 256 KB                |        ~1.04 MB |           ~3.82 MB |
| **512 KB** *(default)*|    **~1.79 MB** |       **~6.60 MB** |
| 2 MB *(max)*          |        ~6.29 MB |          ~23.29 MB |

Levels -1 to -5 share one layout (hash, chain, sequence and literal buffers) that scales linearly with block size. Levels -6 and -7 add the optimal parser's scratch, about 3x more, and its long-match chains (768 KB), allocated lazily. `zxc_estimate_cctx_memory(block_size, level, dict_size)` gives the exact figure, dictionary included.

> **Guideline:** at the default 512 KB, a context stays under 7 MB even at levels -6 and -7. For streaming, embedded or memory-constrained use, take `-B 256K` or smaller and levels -1 to -5; keep -6 and -7 for offline encoding.

### 7.7 In-Place Decompression

Firmware unpackers, asset loaders and FOTA payloads that hold the whole archive in RAM can decode inside one buffer: the archive sits flush-right in a buffer of `zxc_decompress_inplace_bound(...)` bytes, and `zxc_decompress_inplace()` decodes left to right into the same memory.

A block payload never expands (the encoder falls back to RAW), but each block adds its framing, so on incompressible input the compressed stream is `nblocks × framing` bytes longer than the output. The margin, `block_size + nblocks × (header + optional checksum) + EOF block + optional seek table + footer + ZXC_DECOMPRESS_TAIL_PAD`, keeps every block's output behind its compressed start, and comes from the header and footer without decoding. The decoder also caps each block's output by the input still unread and returns `ZXC_ERROR_CORRUPT_DATA` or `ZXC_ERROR_DST_TOO_SMALL` rather than corrupting memory.

Peak decode memory drops from *compressed + decompressed* to *decompressed + about 1 %*, as with the in-place modes of LZ4 and Zstandard. Dictionary archives work through the context's own bounce buffer. The CLI does not need it: its block-at-a-time decode is already memory-bounded.

## 8. Choosing a Level

*   **Interactive media and gaming (1 to 3)**: hard real-time budgets, texture streaming, asset loading; faster decode than LZ4.
*   **Embedded and firmware (3 to 5)**: density on limited flash (kernel, initramfs) with instant-on boot.
*   **Archival (5 and 6)**: a better ratio than LZ4 and far faster retrieval than Zstandard. Level 6 beats LZ4HC on both axes: 36.20 % on silesia against 36.46 % for `lz4hc -12`, and faster decode on every platform measured.
*   **Maximum density (7)**: deep parse (search depth 128), 11-bit codes and Huffman-coded tokens. 33.06 % on silesia, better than `zstd -1` (34.53 %), decoded 2.2x to 3.3x faster. It fills the gap between LZ4HC and Zstandard.
*   **Encode-bound pipelines (3 to 7)**: `ZXC_C_FAVOR_ENCODE_SPEED` drops the match split at levels 3 to 5 and the lazy step at levels 3 and 4, gives level 5 the rows of level 4 and quarters the optimal parser's search at 6 and 7. On silesia it compresses 16 % to 54 % faster for at most 0.6 % larger output; levels 3 to 5 decode 3 % to 17 % slower.
*   **Read-mostly data (3 to 7)**: `ZXC_C_FAVOR_DECODE_SPEED` re-emits escaped matches of up to 128 bytes as sequences the decoder's fast path handles, within a growth budget per block (25 % by default). On silesia it decodes 2 % to 29 % faster for 3 % to 6 % larger output, most on Apple M3 and Zen 5.
*   **Small homogeneous payloads, any level**: a pre-trained dictionary (§5.7) restores the ratio that 4 KB to 128 KB blocks lose (API responses, RPC messages, key-value records, logs, small assets). One dictionary, trained offline, serves millions of independently decodable payloads.

Neither mode changes the format: any v9 decoder reads the result.

## 9. Conclusion

ZXC moves the cost of compression to the build pipeline, where it is paid once, and gives the decoder a layout built for modern CPUs: faster loads, lower battery drain and less heat on every device that reads the data, ARM first.
