# ZXC API Examples

This document provides complete, working examples for using the ZXC compression library in C.

## Table of Contents
- [Buffer API (In-Memory)](#buffer-api-in-memory)
- [Stream API (Multi-Threaded)](#stream-api-multi-threaded)
- [Reusable Context API](#reusable-context-api)
- [Seekable Reader (Custom Storage Backend)](#seekable-reader-custom-storage-backend)
- [Compressing Numeric Data (Pre-Filters)](#compressing-numeric-data-pre-filters)
- [Using a Pre-Trained Dictionary](#using-a-pre-trained-dictionary)
- [Meson Integration](#meson-integration)
- [Language Bindings](#language-bindings)

---

## Buffer API (In-Memory)

Ideal for small assets or simple integrations. Thread-safe and ready for highly concurrent environments (Go routines, Node.js workers, Python threads).

The simplest form takes a level and nothing else: 512 KB blocks, no checksum,
no dictionary.

```c
int64_t csize = zxc_compress(src, src_size, dst, zxc_compress_bound(src_size), ZXC_LEVEL_DEFAULT);
int64_t dsize = zxc_decompress(dst, (size_t)csize, out, src_size);   // verifies no checksum
```

Every other setting lives on a context. The program below enables checksums
at both ends, so it configures a `zxc_cctx` and a `zxc_dctx`:

```c
#include "zxc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
    // Original data to compress
    const char* original = "Hello, ZXC! This is a sample text for compression.";
    size_t original_size = strlen(original) + 1;  // Include null terminator

    // Step 1: Calculate maximum compressed size
    size_t max_compressed_size = zxc_compress_bound(original_size);

    // Step 2: Allocate buffers and contexts (each free below accepts NULL)
    int rc = 1;
    void* compressed   = malloc(max_compressed_size);
    void* decompressed = malloc(original_size);
    zxc_cctx* cctx = zxc_create_cctx();   // every parameter at its default
    zxc_dctx* dctx = zxc_create_dctx();

    if (!compressed || !decompressed || !cctx || !dctx) {
        fprintf(stderr, "Allocation failed\n");
        goto cleanup;
    }

    // Step 3: Compress data (level 3, checksum enabled, default 512 KB block size).
    // A setter refuses an out-of-range value instead of clamping it, so check it.
    if (zxc_cctx_set_param(cctx, ZXC_C_LEVEL, ZXC_LEVEL_DEFAULT) != ZXC_OK ||
        zxc_cctx_set_param(cctx, ZXC_C_CHECKSUM, 1) != ZXC_OK) {
        fprintf(stderr, "Bad compression parameter\n");
        goto cleanup;
    }
    int64_t compressed_size = zxc_compress_cctx(
        cctx,                // Configured context
        original,            // Source buffer
        original_size,       // Source size
        compressed,          // Destination buffer
        max_compressed_size  // Destination capacity
    );

    if (compressed_size <= 0) {
        fprintf(stderr, "Compression failed (error %lld)\n", (long long)compressed_size);
        goto cleanup;
    }

    printf("Original size:   %zu bytes\n", original_size);
    printf("Compressed size: %lld bytes (%.1f%% ratio)\n",
           (long long)compressed_size,
           100.0 * (double)compressed_size / (double)original_size);

    // Step 4: Decompress data (checksum verification enabled)
    if (zxc_dctx_set_param(dctx, ZXC_D_CHECKSUM, 1) != ZXC_OK) {
        fprintf(stderr, "Bad decompression parameter\n");
        goto cleanup;
    }
    int64_t decompressed_size = zxc_decompress_dctx(
        dctx,                // Configured context
        compressed,          // Source buffer
        (size_t)compressed_size,
        decompressed,        // Destination buffer
        original_size        // Destination capacity
    );

    if (decompressed_size <= 0) {
        fprintf(stderr, "Decompression failed (error %lld)\n", (long long)decompressed_size);
        goto cleanup;
    }

    // Step 5: Verify integrity
    if ((size_t)decompressed_size != original_size ||
        memcmp(original, decompressed, original_size) != 0) {
        fprintf(stderr, "Data mismatch after decompression\n");
        goto cleanup;
    }
    printf("Success! Data integrity verified.\n");
    printf("Decompressed: %s\n", (char*)decompressed);
    rc = 0;

cleanup:
    zxc_free_cctx(cctx);
    zxc_free_dctx(dctx);
    free(compressed);
    free(decompressed);
    return rc;
}
```

**Compilation:**
```bash
gcc -o buffer_example buffer_example.c -I include -L build -lzxc_lib
```

---

## Stream API (Multi-Threaded)

For large files, use the streaming API to process data in parallel chunks.
The `FILE*`-based entry points live in `zxc_stream.h`, which the freestanding
`<zxc.h>` umbrella does *not* pull (so kernel/embedded builds stay clean of
`<stdio.h>`). Userspace consumers include it explicitly.

```c
#include "zxc.h"
#include "zxc_stream.h"   // FILE*-based streaming, opt-in
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char* argv[]) {
    if (argc != 4) {
        fprintf(stderr, "Usage: %s <input_file> <compressed_file> <output_file>\n", argv[0]);
        return 1;
    }

    const char* input_path      = argv[1];
    const char* compressed_path = argv[2];
    const char* output_path     = argv[3];

    /* ------------------------------------------------------------------ */
    /* Step 1: Compress                                                     */
    /* ------------------------------------------------------------------ */
    printf("Compressing '%s' to '%s'...\n", input_path, compressed_path);

    FILE* f_in = fopen(input_path, "rb");
    if (!f_in) {
        fprintf(stderr, "Error: cannot open '%s'\n", input_path);
        return 1;
    }

    FILE* f_out = fopen(compressed_path, "wb");
    if (!f_out) {
        fprintf(stderr, "Error: cannot create '%s'\n", compressed_path);
        fclose(f_in);
        return 1;
    }

    // The pipeline reads its configuration from a context: level, block size,
    // threads, checksum, seek table, dictionary, progress callback. Defaults:
    // level 3, 512 KB blocks, threads auto-detected (ZXC_C_THREADS = 0).
    zxc_cctx* cfg = zxc_create_cctx();
    if (!cfg) { fclose(f_in); fclose(f_out); return 1; }
    zxc_cctx_set_param(cfg, ZXC_C_LEVEL, ZXC_LEVEL_DEFAULT);
    zxc_cctx_set_param(cfg, ZXC_C_CHECKSUM, 1);
    int64_t compressed_bytes = zxc_stream_compress(f_in, f_out, cfg);
    zxc_free_cctx(cfg);   // only read by the pipeline; its buffers are never used

    fclose(f_in);
    fclose(f_out);

    if (compressed_bytes < 0) {
        fprintf(stderr, "Compression failed (error %lld)\n", (long long)compressed_bytes);
        return 1;
    }
    printf("Compression complete: %lld bytes written\n", (long long)compressed_bytes);

    /* ------------------------------------------------------------------ */
    /* Step 2: Decompress                                                   */
    /* ------------------------------------------------------------------ */
    printf("\nDecompressing '%s' to '%s'...\n", compressed_path, output_path);

    FILE* f_compressed = fopen(compressed_path, "rb");
    if (!f_compressed) {
        fprintf(stderr, "Error: cannot open '%s'\n", compressed_path);
        return 1;
    }

    FILE* f_decompressed = fopen(output_path, "wb");
    if (!f_decompressed) {
        fprintf(stderr, "Error: cannot create '%s'\n", output_path);
        fclose(f_compressed);
        return 1;
    }

    // NULL would mean defaults: threads auto, no checksum verification.
    zxc_dctx* dcfg = zxc_create_dctx();
    if (!dcfg) { fclose(f_compressed); fclose(f_decompressed); return 1; }
    zxc_dctx_set_param(dcfg, ZXC_D_CHECKSUM, 1);
    int64_t decompressed_bytes = zxc_stream_decompress(f_compressed, f_decompressed, dcfg);
    zxc_free_dctx(dcfg);

    fclose(f_compressed);
    fclose(f_decompressed);

    if (decompressed_bytes < 0) {
        fprintf(stderr, "Decompression failed (error %lld)\n", (long long)decompressed_bytes);
        return 1;
    }

    printf("Decompression complete: %lld bytes written\n", (long long)decompressed_bytes);
    printf("\nSuccess! Verify the output file matches the original.\n");

    return 0;
}
```

**Compilation:**
```bash
gcc -o stream_example stream_example.c -I include -L build -lzxc_lib -lpthread -lm
```

**Usage:**
```bash
./stream_example large_file.bin compressed.zxc decompressed.bin
```

**Features demonstrated:**
- Multi-threaded parallel processing (auto-detects CPU cores)
- Checksum validation for data integrity
- Error handling for file operations

---

## Reusable Context API

For tight loops - such as filesystem plug-ins (squashfs, dwarfs, erofs) -
where allocating and freeing internal buffers on every call would add latency,
ZXC provides opaque reusable contexts.

Internal buffers are only reallocated when the **block size changes**, so the
common case (same block size, different data) is completely allocation-free.

A context **carries its configuration**: `zxc_create_cctx()` returns one with
every parameter at its default, `zxc_cctx_set_param()` changes one parameter at
a time, and the setting stays in force for every later call until changed again
(`zxc_cctx_reset()` restores all defaults). `0` restores a parameter's default;
an out-of-bounds value is refused (`ZXC_ERROR_BAD_LEVEL`,
`ZXC_ERROR_BAD_BLOCK_SIZE`, `ZXC_ERROR_BAD_PARAM`) and leaves it unchanged.

```c
#include "zxc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BLOCK_SIZE   (64 * 1024)   // 64 KB - typical squashfs block size
#define NUM_BLOCKS   32

int main(void) {
    // Create the contexts, then configure the compressor: level 3, 64 KB
    // blocks, no checksum (the default). The settings persist across calls.
    int rc = 1;
    zxc_cctx* cctx = zxc_create_cctx();
    zxc_dctx* dctx = zxc_create_dctx();
    const size_t comp_cap = zxc_compress_bound(BLOCK_SIZE);
    uint8_t* comp = malloc(comp_cap);
    uint8_t* src  = malloc(BLOCK_SIZE);
    uint8_t* dec  = malloc(BLOCK_SIZE);

    if (!cctx || !dctx || !comp || !src || !dec) {
        fprintf(stderr, "Allocation failed\n");
        goto cleanup;
    }
    if (zxc_cctx_set_param(cctx, ZXC_C_LEVEL, 3) != ZXC_OK ||
        zxc_cctx_set_param(cctx, ZXC_C_BLOCK_SIZE, BLOCK_SIZE) != ZXC_OK) {
        fprintf(stderr, "Bad parameter\n");
        goto cleanup;
    }

    for (int i = 0; i < NUM_BLOCKS; i++) {
        // Fill block with pseudo-random data
        for (size_t j = 0; j < BLOCK_SIZE; j++) src[j] = (uint8_t)(i ^ j);

        // Compress under the context's configuration. The working buffers are
        // carved on the first call and reused afterwards: no malloc/free inside.
        int64_t csz = zxc_compress_cctx(cctx, src, BLOCK_SIZE, comp, comp_cap);
        if (csz <= 0) {
            fprintf(stderr, "Block %d: compress error %lld\n", i, (long long)csz);
            goto cleanup;
        }

        // Decompress - no malloc/free inside
        int64_t dsz = zxc_decompress_dctx(dctx, comp, (size_t)csz, dec, BLOCK_SIZE);
        if (dsz != BLOCK_SIZE || memcmp(src, dec, BLOCK_SIZE) != 0) {
            fprintf(stderr, "Block %d: roundtrip mismatch\n", i);
            goto cleanup;
        }
    }
    printf("Processed %d blocks of %d KB - no per-block allocation.\n",
           NUM_BLOCKS, BLOCK_SIZE / 1024);

    // Switch to level 5. The block size is untouched, so no re-allocation;
    // every later call runs at level 5 until the parameter changes again.
    if (zxc_cctx_set_param(cctx, ZXC_C_LEVEL, 5) != ZXC_OK) {
        fprintf(stderr, "Bad parameter\n");
        goto cleanup;
    }
    int64_t csz = zxc_compress_cctx(cctx, src, BLOCK_SIZE, comp, comp_cap);
    if (csz <= 0) {
        fprintf(stderr, "Level-5 compress error %lld\n", (long long)csz);
        goto cleanup;
    }
    printf("Level-5 compressed: %lld bytes\n", (long long)csz);
    rc = 0;

cleanup:
    zxc_free_cctx(cctx);
    zxc_free_dctx(dctx);
    free(src); free(comp); free(dec);
    return rc;
}
```

**Compilation:**
```bash
gcc -o ctx_example ctx_example.c -I include -L build -lzxc_lib
```

---

## Seekable Reader (Custom Storage Backend)

The seekable API also accepts a user-supplied **reader callback**, letting you
back random-access decompression with any storage that supports positional
reads: `mmap`, an HTTP range-request client, an S3 object, a custom VFS,
`vfs_read()` in kernel space, etc.

The reader exposes a single primitive:

```c
typedef struct {
    int64_t (*read_at)(void* ctx, void* dst, size_t len, uint64_t offset);
    void*    ctx;
    uint64_t size;   // total size of the compressed archive
} zxc_reader_t;
```

`read_at` MUST be safe to call concurrently from multiple threads if you intend
to use `zxc_seekable_decompress_range_mt()`. The single-threaded path makes no
concurrent calls.

The example below wires the reader to an `mmap()`'d archive file, then
decompresses an arbitrary byte range — no `FILE*` is involved.

```c
#include "zxc.h"
#include "zxc_seekable.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    const uint8_t* base;   // mmap'd start of the archive
    uint64_t       size;
} mmap_reader_ctx_t;

// read_at: just memcpy from the mapping. Naturally thread-safe.
static int64_t mmap_read_at(void* ctx, void* dst, size_t len, uint64_t offset) {
    mmap_reader_ctx_t* m = (mmap_reader_ctx_t*)ctx;
    if (offset > m->size || len > m->size - offset) return -1;  // bounds check
    memcpy(dst, m->base + offset, len);
    return (int64_t)len;
}

int main(int argc, char** argv) {
    if (argc != 4) {
        fprintf(stderr, "Usage: %s <archive.zxc> <offset> <length>\n", argv[0]);
        return 1;
    }

    // Open and mmap the seekable archive.
    int fd = open(argv[1], O_RDONLY);
    if (fd < 0) { perror("open"); return 1; }

    struct stat st;
    if (fstat(fd, &st) != 0) { perror("fstat"); close(fd); return 1; }

    void* mapping = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (mapping == MAP_FAILED) { perror("mmap"); close(fd); return 1; }

    // Wire the reader callback to the mmap'd region.
    mmap_reader_ctx_t mctx = { .base = (const uint8_t*)mapping,
                               .size = (uint64_t)st.st_size };
    zxc_reader_t reader = { .read_at = mmap_read_at,
                            .ctx     = &mctx,
                            .size    = (uint64_t)st.st_size };

    zxc_seekable* s = zxc_seekable_open_reader(&reader);
    if (!s) {
        fprintf(stderr, "Not a valid seekable ZXC archive\n");
        munmap(mapping, (size_t)st.st_size);
        close(fd);
        return 1;
    }

    fprintf(stderr, "Archive: %llu blocks, %llu bytes decompressed.\n",
            (unsigned long long)zxc_seekable_get_num_blocks(s),
            (unsigned long long)zxc_seekable_get_decompressed_size(s));

    // Decompress a user-requested byte range.
    const uint64_t offset = strtoull(argv[2], NULL, 0);
    const size_t   length = (size_t)strtoull(argv[3], NULL, 0);
    uint8_t* out = malloc(length);
    if (!out) { zxc_seekable_free(s); munmap(mapping, st.st_size); close(fd); return 1; }

    // The MT path is safe here because mmap_read_at is reentrant.
    int64_t n = zxc_seekable_decompress_range_mt(s, out, length, offset, length, 0);
    if (n < 0) {
        fprintf(stderr, "decompress_range failed: %lld\n", (long long)n);
        free(out); zxc_seekable_free(s); munmap(mapping, st.st_size); close(fd);
        return 1;
    }

    fwrite(out, 1, (size_t)n, stdout);

    free(out);
    zxc_seekable_free(s);
    munmap(mapping, (size_t)st.st_size);
    close(fd);
    return 0;
}
```

**Compilation:**
```bash
gcc -o seekable_reader seekable_reader.c -I include -L build -lzxc -lpthread
```

**Other backends.** The same pattern applies to anything addressable by
offset: an HTTP `Range:` GET (return `-1` on a non-`206` response), an S3
`GetObject` with `--range`, a kernel `vfs_read(file, ..., &pos)`, a custom VFS
plug-in. As long as `read_at` returns exactly the requested length (or a
negative `zxc_error_t` code), the seekable API treats it as a transparent
backend.

---

## Compressing Numeric Data (Pre-Filters)

ZXC is a **pure LZ byte codec**: it compresses by finding repeated byte sequences
and entropy-coding the residue. Arrays of numbers (timestamps, IDs, counters,
sensor readings, floats) carry a lot of redundancy — but it lives in their
*numeric* structure (smooth progression, shared magnitude), which is invisible at
the byte level, so a raw `zxc_compress` often barely compresses them.

The fix is a **reversible pre-filter**: a cheap, lossless transform applied
**before** compression and inverted **after** decompression. It does not compress
anything itself — it re-expresses the numeric structure as byte-level redundancy
that ZXC can then exploit:

```
compress :  data -> [filter] -> zxc_compress  -> archive
decompress: archive -> zxc_decompress -> [inverse filter] -> data
```

ZXC keeps the filter **out of the format on purpose**: the codec
stays pure, and *you* own the transform — including remembering which one you
applied, in your own schema/metadata, so you can invert it. The two most useful
filters are **delta** (correlated sequences) and **byte-shuffle** (wide values
whose high bytes are similar, e.g. floats).

```c
#include "zxc.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* --- Delta: each element becomes its difference from the previous one.
 *     Great for monotonic / smooth sequences (timestamps, IDs, counters). --- */
static void delta_encode_i64(int64_t *a, size_t n) {
    for (size_t i = n; i-- > 1;) a[i] -= a[i - 1];     /* back to front */
}
static void delta_decode_i64(int64_t *a, size_t n) {
    for (size_t i = 1; i < n; i++) a[i] += a[i - 1];   /* prefix sum */
}

/* --- Byte-shuffle: group byte k of every element together, plane by plane.
 *     Great for float/double columns: similar sign/exponent bytes become
 *     contiguous runs. src and dst must not overlap; w = element size. --- */
static void shuffle_encode(const uint8_t *src, uint8_t *dst, size_t n, size_t w) {
    for (size_t b = 0; b < w; b++)
        for (size_t i = 0; i < n; i++) dst[b * n + i] = src[i * w + b];
}
static void shuffle_decode(const uint8_t *src, uint8_t *dst, size_t n, size_t w) {
    for (size_t b = 0; b < w; b++)
        for (size_t i = 0; i < n; i++) dst[i * w + b] = src[b * n + i];
}

int main(void) {
    /* A column of ~1 ms timestamps: huge values, tiny differences. */
    const size_t n = 100000;
    int64_t *ts = malloc(n * sizeof *ts);
    int64_t t = 1700000000000000LL;
    for (size_t i = 0; i < n; i++) { t += 1000000 + (int64_t)(i % 7); ts[i] = t; }

    const size_t raw = n * sizeof *ts;
    size_t cap = zxc_compress_bound(raw);
    void *comp = malloc(cap);

    /* 1. Filter, then compress (one-shot form: level 3, everything else default). */
    delta_encode_i64(ts, n);                       /* numeric struct -> small repeated deltas */
    int64_t csize = zxc_compress(ts, raw, comp, cap, 3);

    /* 2. Decompress, then invert the filter. */
    int64_t *out = malloc(raw);
    zxc_decompress(comp, (size_t)csize, out, raw);
    delta_decode_i64(out, n);                      /* exact original timestamps restored */

    free(ts); free(comp); free(out);
    return 0;
}
```

**Choosing a filter (you must record this choice yourself):**

| Data | Filter | Inverse |
|---|---|---|
| Monotonic / correlated integers (timestamps, IDs, counters) | `delta` | prefix sum |
| Fixed-cadence series (drifting stride) | `delta` twice (delta-of-delta) | prefix sum twice |
| Float/double columns, wide integers | `shuffle` (byte transpose) | un-shuffle |
| Floats varying slightly between samples | XOR with previous | XOR again |

> **The archive does not record the filter.** ZXC stores only the compressed
> bytes; it has no idea a filter was applied. Your application is responsible for
> remembering — in its own schema or metadata — which filter and `elem_size` it
> used, so it can run the matching inverse after `zxc_decompress`. Apply the
> filter only to genuinely numeric, type-known data; on arbitrary bytes it will
> not help (and may hurt).

---

## Using a Pre-Trained Dictionary

For corpora of **small, similar payloads** (JSON records, log lines, RPC
messages, small files), a pre-trained dictionary substantially improves the
ratio. The dictionary is logically **prepended to the LZ window** at the start of
each block, so even the first bytes of a tiny payload can match against it.

How it ties together:

- A dictionary is up to **64 KB** of content plus a **shared literal Huffman
  table** (128 bytes, derived from the real post-LZ literal distribution). A
  `.zxd` file always carries both. `zxc_dict_train()` builds the whole thing
  from samples in one call; `zxc_dict_load()` unpacks it in one call.
- It is identified by a **`dict_id`** that binds the **(content, table)** pair,
  stored in the `.zxd` file and in every archive compressed with it.
- A dictionary-compressed archive records `HAS_DICTIONARY` + the `dict_id` in its
  header, but **not the dictionary itself** — you must provide the same
  dictionary (content **and** table) to decompress. A decoder reads the required
  id with `zxc_get_dict_id()`.
- The biggest gains are on **small blocks** (4–128 KB): at level 6 the shared
  table lets literal sections skip their 128-byte per-block Huffman header, and
  the decoder builds the table once instead of once per block. On large blocks
  the data builds its own match history, so a dictionary helps little.
- **Raw content-only dictionaries** are still possible via the library API
  (`zxc_cctx_set_dict(cctx, dict, dict_size, NULL)`) for ad-hoc priming where a
  trained table adds nothing (binary data, levels 1–5). Such archives never use
  the shared-table literal encoding. The `.zxd` *file* format always includes
  the table.

### CLI quickstart

```sh
# Train from a corpus of files -> writes dictionary_<dict_id>.zxd in the
# current directory (use -o DIR/ or -o FILE to choose the destination).
zxc --train ./corpus/*

# Compress / decompress with the dictionary (required at both ends).
zxc -D dictionary_1a2b3c4d.zxd -z record.json
zxc -D dictionary_1a2b3c4d.zxd -d record.json.zxc -o record.json
```

### C API

```c
#include "zxc.h"
#include "zxc_dict.h"   // training, save/load, identification
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
    /* 1. Build a dictionary from representative samples: produces the
     *    complete .zxd bytes (trains content + shared table, serializes). */
    const char *s0 = "{\"event\":\"login\",\"user_id\":1001,\"ok\":true}";
    const char *s1 = "{\"event\":\"logout\",\"user_id\":1002,\"ok\":true}";
    const void  *samples[] = { s0, s1 };
    const size_t sizes[]   = { strlen(s0), strlen(s1) };

    size_t   zbnd     = zxc_dict_save_bound(ZXC_DICT_SIZE_MAX);   /* always-safe upper bound */
    uint8_t *zxd      = malloc(zbnd);
    int64_t  zxd_size = zxc_dict_train(samples, sizes, 2, zxd, zbnd);
    if (zxd_size < 0) { fprintf(stderr, "dict train failed\n"); return 1; }
    /* ... write zxd[0..zxd_size) to "samples.zxd" and ship it to decoders ... */

    /* 2. Unpack the .zxd: content + table + id (zero-copy). */
    const void *content, *table; size_t content_size; uint32_t dict_id;
    zxc_dict_load(zxd, (size_t)zxd_size, &content, &content_size, &table, &dict_id);

    /* 3. Compress WITH the dictionary (level 6 to engage the shared table).
     *    The dictionary is attached to a context; the context keeps the
     *    pointers only, so zxd must outlive every call that uses them. */
    const char *msg  = "{\"event\":\"login\",\"user_id\":2003,\"ok\":true}";
    size_t      n    = strlen(msg) + 1;
    size_t      cap  = zxc_compress_bound(n);
    uint8_t    *comp = malloc(cap);

    zxc_cctx *cctx = zxc_create_cctx();
    zxc_cctx_set_param(cctx, ZXC_C_LEVEL, 6);
    zxc_cctx_set_dict(cctx, content, content_size, table);
    int64_t csize = zxc_compress_cctx(cctx, msg, n, comp, cap);
    if (csize < 0) { fprintf(stderr, "compress failed\n"); return 1; }

    /* The archive header now carries HAS_DICTIONARY + dict_id; a decoder reads
     * whether it needs one with zxc_requires_dict(comp, csize), then which with
     * zxc_get_dict_id(comp, csize). ID 0 is valid, so test the first. */

    /* 4. Decompress WITH the same dictionary (content + table). The simple
     *    zxc_decompress() takes no dictionary: use a configured dctx. */
    uint8_t *out = malloc(n);
    zxc_dctx *dctx = zxc_create_dctx();
    zxc_dctx_set_dict(dctx, content, content_size, table);
    int64_t dsize = zxc_decompress_dctx(dctx, comp, (size_t)csize, out, n);
    if (dsize != (int64_t)n || memcmp(msg, out, n) != 0) {
        fprintf(stderr, "round-trip failed\n");
        return 1;
    }

    zxc_free_cctx(cctx); zxc_free_dctx(dctx);
    free(zxd); free(comp); free(out);  /* content/table point INTO zxd; freed last */
    return 0;
}
```

> The `content` and `table` pointers returned by `zxc_dict_load()` aim **into**
> `zxd` (zero-copy), and the contexts keep those pointers rather than copies,
> so keep `zxd` alive until you're done compressing or decompressing. The
> lower-level primitives (`zxc_dict_train_content` + `zxc_dict_train_huf` +
> `zxc_dict_save`, and `zxc_dict_huf`) remain available for advanced use —
> e.g. a **raw content-only dictionary** with no table
> (`zxc_cctx_set_dict(cctx, dict, size, NULL)`) for ad-hoc window priming
> where a trained table adds nothing.

```c
/* What zxc_dict_train() does internally, split into its three primitives.
   Returns the .zxd size, or a negative zxc_error_t. */
static int64_t build_zxd(const void* const* samples, const size_t* sizes, size_t n_samples,
                         void* zxd_buf, size_t zxd_cap) {
    uint8_t table[ZXC_HUF_TABLE_SIZE];
    uint8_t* content = malloc(ZXC_DICT_SIZE_MAX);   /* 64 KB: too big for the stack */
    if (!content) return ZXC_ERROR_MEMORY;

    const int64_t csize = zxc_dict_train_content(samples, sizes, n_samples, content, ZXC_DICT_SIZE_MAX);
    if (csize <= 0) { free(content); return csize; }

    const int rc = zxc_dict_train_huf(samples, sizes, n_samples, content, (size_t)csize, table);
    if (rc != ZXC_OK) { free(content); return rc; }

    const int64_t zsize = zxc_dict_save(content, (size_t)csize, table, zxd_buf, zxd_cap);
    free(content);
    return zsize;
}
```

### Error contract

Decoding a dictionary archive enforces that the right dictionary is supplied:

| Situation | Result |
|---|---|
| No dictionary attached (the simple `zxc_decompress()`, or a `dctx` without `zxc_dctx_set_dict()`) | `ZXC_ERROR_DICT_REQUIRED` |
| Wrong dictionary, or table missing/mismatched (`dict_id` mismatch) | `ZXC_ERROR_DICT_MISMATCH` |
| Dictionary larger than `ZXC_DICT_SIZE_MAX` (64 KB) | `ZXC_ERROR_DICT_TOO_LARGE`, from `zxc_cctx_set_dict()` / `zxc_dctx_set_dict()` |
| Dictionary on a static context | `ZXC_ERROR_DICT_UNSUPPORTED`, from the setter |

Because the `dict_id` binds the **(content, table)** pair, decoding an
archive that was compressed with a table requires passing that same table as
`dict_huf` — omitting it (or supplying a different one) fails the id check with
`ZXC_ERROR_DICT_MISMATCH`. So a decoder reads `zxc_requires_dict()` first, then
`zxc_get_dict_id()` (0 is a valid ID), fetches the matching `.zxd`, and attaches its loaded `content` + `zxc_dict_huf()` table
with `zxc_dctx_set_dict()`. See [Pre-Trained Dictionary Support](https://github.com/hellobertrand/zxc/blob/main/docs/FORMAT.md#pre-trained-dictionary-support)
in `docs/FORMAT.md` for the on-disk dictionary format and
[File Header](https://github.com/hellobertrand/zxc/blob/main/docs/FORMAT.md#file-header)
for the header fields.

---

## Meson Integration

Consuming zxc as a Meson subproject or through WrapDB — the `.wrap` file, the
`meson.build` dependency and the build commands — is documented in
[INSTALL.md](https://github.com/hellobertrand/zxc/blob/main/docs/INSTALL.md#meson-subproject-or-wrapdb).

---

## Language Bindings

For non-C languages, see the official bindings:

| Language | Package | Install Command | Documentation |
|----------|---------|-----------------|---------------|
| **Rust** | [`crates.io`](https://crates.io/crates/zxc-compress) | `cargo add zxc-compress` | [README](https://github.com/hellobertrand/zxc/blob/main/bindings/rust/zxc/README.md) |
| **Python**| [`PyPI`](https://pypi.org/project/zxc-compress) | `pip install zxc-compress` | [README](https://github.com/hellobertrand/zxc/blob/main/bindings/python/README.md) |
| **Node.js**| [`npm`](https://www.npmjs.com/package/zxc-compress) | `npm install zxc-compress` | [README](https://github.com/hellobertrand/zxc/blob/main/bindings/nodejs/README.md) |
| **Go** | `go get` | `go get github.com/hellobertrand/zxc/bindings/go` | [README](https://github.com/hellobertrand/zxc/blob/main/bindings/go/README.md) |

Community-maintained:
- **Go** (native, no cgo): https://github.com/chmike/zxc-go
- **Nim**: https://github.com/openpeeps/zxc-nim
- **Free Pascal**: https://github.com/Xelitan/Free-Pascal-port-of-ZXC-compressor-decompressor
- **C++** (C++23, header-only): https://github.com/toge/zxcpp
