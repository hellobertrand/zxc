// SPDX-License-Identifier: BSD-3-Clause
/**
 * ZXC WASM Roundtrip Test
 *
 * Validates compress -> decompress correctness via Node.js.
 * Run: node bindings/wasm/test.mjs
 *
 * Expects the built zxc.js + zxc.wasm to be in the build directory.
 * The BUILD_DIR environment variable can override the default path.
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */

import { join, dirname, resolve } from "path";
import { fileURLToPath, pathToFileURL } from "url";

const __dirname = dirname(fileURLToPath(import.meta.url));
// Resolve BUILD_DIR relative to CWD (not the test file location)
const buildDir = process.env.BUILD_DIR
  ? resolve(process.cwd(), process.env.BUILD_DIR)
  : join(__dirname, "..", "..", "build-wasm");

// The module is built with -sEXPORT_ES6=1; import it as ESM.
const ZXCModule = (await import(pathToFileURL(join(buildDir, "zxc.js"))))
  .default;

let passed = 0;
let failed = 0;

function assert(cond, msg) {
  if (!cond) {
    console.error(`  ✗ FAIL: ${msg}`);
    failed++;
  } else {
    console.log(`  ✓ ${msg}`);
    passed++;
  }
}

function arraysEqual(a, b) {
  if (a.length !== b.length) return false;
  for (let i = 0; i < a.length; i++) {
    if (a[i] !== b[i]) return false;
  }
  return true;
}

/** An archive whose footer claims `size`, its body padded to `padTo` bytes. */
function forgeFooter(zxc, size, padTo) {
  const le = (n) => {
    const out = [];
    let v = BigInt(n);
    do {
      out.push(Number(v & 255n));
      v >>= 8n;
    } while (v > 0n);
    return out;
  };
  const seed = zxc.compress(new Uint8Array(3));
  const lens = seed[seed.length - 1];
  const body = seed.subarray(
    0,
    seed.length - 1 - (lens & 7) - 1 - (lens >> 4) - 1,
  );
  const sz = le(size);
  for (let nf = 1; nf <= 8; nf++) {
    const total = padTo + sz.length + nf + 1;
    const frame = le(total);
    if (frame.length !== nf) continue;
    const out = new Uint8Array(total);
    out.set(body, 0);
    out.set(sz, padTo);
    out.set(frame, padTo + sz.length);
    out[total - 1] = (sz.length - 1) | ((nf - 1) << 4);
    return out;
  }
  throw new Error("unreachable");
}

async function main() {
  console.log("ZXC WASM Test Suite\n");

  // --- 1. Module initialisation ---
  console.log("1. Module Initialisation");
  const Module = await ZXCModule();
  assert(!!Module, "Module loaded successfully");

  // Wrap core functions
  const _compress = Module.cwrap("zxc_compress", "number", [
    "number",
    "number",
    "number",
    "number",
    "number",
  ]);
  const _decompress = Module.cwrap("zxc_decompress", "number", [
    "number",
    "number",
    "number",
    "number",
  ]);
  const _compress_bound = Module.cwrap("zxc_compress_bound", "number", [
    "number",
  ]);
  const _get_decompressed_size = Module.cwrap(
    "zxc_get_decompressed_size",
    "number",
    ["number", "number"],
  );
  const _version_string = Module.cwrap("zxc_version_string", "string", []);
  const _version_codename = Module.cwrap("zxc_version_codename", "string", []);
  const _min_level = Module.cwrap("zxc_min_level", "number", []);
  const _max_level = Module.cwrap("zxc_max_level", "number", []);
  const _default_level = Module.cwrap("zxc_default_level", "number", []);
  const _error_name = Module.cwrap("zxc_error_name", "string", ["number"]);

  // --- 2. Library info ---
  console.log("\n2. Library Info");
  const version = _version_string();
  assert(
    typeof version === "string" && version.length > 0,
    `Version: ${version}`,
  );
  const codename = _version_codename();
  assert(
    typeof codename === "string" && codename.length > 0,
    `Codename: ${codename}`,
  );
  assert(_min_level() === 1, `Min level: ${_min_level()}`);
  assert(_max_level() === 7, `Max level: ${_max_level()}`);
  assert(_default_level() === 3, `Default level: ${_default_level()}`);

  // --- 3. Compress bound ---
  console.log("\n3. Compress Bound");
  const bound1k = _compress_bound(1024);
  assert(bound1k > 1024, `Bound for 1KB: ${bound1k}`);
  const bound0 = _compress_bound(0);
  assert(bound0 > 0, `Bound for 0 bytes: ${bound0}`);

  // --- 4. Roundtrip: simple string ---
  console.log("\n4. Roundtrip: Simple String");
  {
    const input = new TextEncoder().encode(
      "Hello, ZXC WebAssembly! ".repeat(100),
    );
    const bound = _compress_bound(input.length);

    const srcPtr = Module._malloc(input.length);
    const dstPtr = Module._malloc(bound);
    Module.HEAPU8.set(input, srcPtr);

    // Level 0 selects the default.
    const csize = _compress(srcPtr, input.length, dstPtr, bound, 0);
    assert(csize > 0, `Compressed ${input.length} -> ${csize} bytes`);
    assert(
      csize < input.length,
      `Compression ratio: ${(input.length / csize).toFixed(2)}x`,
    );

    // Read back compressed data
    const compressed = new Uint8Array(
      Module.HEAPU8.buffer,
      dstPtr,
      csize,
    ).slice();

    // Get decompressed size
    const csrcPtr = Module._malloc(compressed.length);
    Module.HEAPU8.set(compressed, csrcPtr);
    const origSize = _get_decompressed_size(csrcPtr, compressed.length);
    assert(
      origSize === input.length,
      `Decompressed size: ${origSize} (expected ${input.length})`,
    );

    // Decompress
    const outPtr = Module._malloc(origSize);
    const dsize = _decompress(csrcPtr, compressed.length, outPtr, origSize);
    assert(dsize === input.length, `Decompressed ${dsize} bytes`);

    const output = new Uint8Array(Module.HEAPU8.buffer, outPtr, dsize).slice();
    assert(arraysEqual(input, output), "Roundtrip byte-exact match");

    Module._free(srcPtr);
    Module._free(dstPtr);
    Module._free(csrcPtr);
    Module._free(outPtr);
  }

  // Context API bindings, shared by sections 5 and 6. The parameter value of
  // zxc_cctx_set_param / zxc_dctx_set_param is an int64_t, which cwrap cannot
  // carry without -sWASM_BIGINT=1: use the i32 shims from wasm_entry.c.
  const _create_cctx = Module.cwrap("zxc_create_cctx", "number", []);
  const _free_cctx = Module.cwrap("zxc_free_cctx", "void", ["number"]);
  const _cctx_set_param = Module.cwrap("zxcw_cctx_set_param", "number", [
    "number",
    "number",
    "number",
  ]);
  const _compress_cctx = Module.cwrap("zxc_compress_cctx", "number", [
    "number",
    "number",
    "number",
    "number",
    "number",
  ]);
  const _create_dctx = Module.cwrap("zxc_create_dctx", "number", []);
  const _free_dctx = Module.cwrap("zxc_free_dctx", "void", ["number"]);
  const _dctx_set_param = Module.cwrap("zxcw_dctx_set_param", "number", [
    "number",
    "number",
    "number",
  ]);
  const _decompress_dctx = Module.cwrap("zxc_decompress_dctx", "number", [
    "number",
    "number",
    "number",
    "number",
    "number",
  ]);
  // Parameter identifiers (zxc_opts.h).
  const ZXC_C_LEVEL = 1;
  const ZXC_C_CHECKSUM = 4;
  const ZXC_D_CHECKSUM = 2;
  const ZXC_ERROR_BAD_LEVEL = -18;
  const ZXC_ERROR_BAD_PARAM = -20;

  // --- 5. Roundtrip: all compression levels ---
  console.log("\n5. Roundtrip: All Compression Levels");
  {
    const input = new Uint8Array(4096);
    // Fill with semi-compressible pattern
    for (let i = 0; i < input.length; i++) {
      input[i] = (i * 7 + 13) & 0xff;
    }
    const bound = _compress_bound(input.length);

    // One context per side; the level changes between calls.
    const cctx = _create_cctx();
    assert(_cctx_set_param(cctx, ZXC_C_CHECKSUM, 1) === 0, "cctx checksum on");
    const dctx = _create_dctx();
    assert(_dctx_set_param(dctx, ZXC_D_CHECKSUM, 1) === 0, "dctx checksum on");

    for (let level = 1; level <= 7; level++) {
      const srcPtr = Module._malloc(input.length);
      const dstPtr = Module._malloc(bound);
      Module.HEAPU8.set(input, srcPtr);

      assert(
        _cctx_set_param(cctx, ZXC_C_LEVEL, level) === 0,
        `Level ${level}: set on the context`,
      );
      const csize = _compress_cctx(cctx, srcPtr, input.length, dstPtr, bound);
      assert(csize > 0, `Level ${level}: compressed to ${csize} bytes`);

      // Decompress with checksum verification.
      const compressed = new Uint8Array(
        Module.HEAPU8.buffer,
        dstPtr,
        csize,
      ).slice();
      const csrcPtr = Module._malloc(compressed.length);
      Module.HEAPU8.set(compressed, csrcPtr);

      const outPtr = Module._malloc(input.length);
      const dsize = _decompress_dctx(
        dctx,
        csrcPtr,
        compressed.length,
        outPtr,
        input.length,
      );
      const output = new Uint8Array(
        Module.HEAPU8.buffer,
        outPtr,
        dsize,
      ).slice();
      assert(arraysEqual(input, output), `Level ${level}: roundtrip OK`);

      Module._free(srcPtr);
      Module._free(dstPtr);
      Module._free(csrcPtr);
      Module._free(outPtr);
    }

    // The setters refuse instead of clamping; unknown ids are BAD_PARAM.
    assert(
      _cctx_set_param(cctx, ZXC_C_LEVEL, 8) === ZXC_ERROR_BAD_LEVEL,
      "Level 8 refused by the setter (ZXC_ERROR_BAD_LEVEL)",
    );
    assert(
      _cctx_set_param(cctx, 999, 1) === ZXC_ERROR_BAD_PARAM,
      "Unknown compression parameter is ZXC_ERROR_BAD_PARAM",
    );
    assert(
      _dctx_set_param(dctx, ZXC_D_CHECKSUM, 2) === ZXC_ERROR_BAD_PARAM,
      "Checksum flag outside 0/1 is ZXC_ERROR_BAD_PARAM",
    );
    _free_cctx(cctx);
    _free_dctx(dctx);
  }

  // --- 6. Reusable context API ---
  console.log("\n6. Reusable Context API");
  {
    const cctx = _create_cctx();
    assert(cctx !== 0, "Created compression context");

    const dctx = _create_dctx();
    assert(dctx !== 0, "Created decompression context");

    // Compress two different payloads with same context
    for (let trial = 0; trial < 3; trial++) {
      const input = new TextEncoder().encode(
        `Trial ${trial}: ${"ABCDEFGH".repeat(200)}`,
      );
      const bound = _compress_bound(input.length);

      const srcPtr = Module._malloc(input.length);
      const dstPtr = Module._malloc(bound);
      Module.HEAPU8.set(input, srcPtr);

      const csize = _compress_cctx(cctx, srcPtr, input.length, dstPtr, bound);
      assert(csize > 0, `Context compress trial ${trial}: ${csize} bytes`);

      const compressed = new Uint8Array(
        Module.HEAPU8.buffer,
        dstPtr,
        csize,
      ).slice();
      const csrcPtr = Module._malloc(compressed.length);
      Module.HEAPU8.set(compressed, csrcPtr);

      const outPtr = Module._malloc(input.length);
      const dsize = _decompress_dctx(
        dctx,
        csrcPtr,
        compressed.length,
        outPtr,
        input.length,
      );
      const output = new Uint8Array(
        Module.HEAPU8.buffer,
        outPtr,
        dsize,
      ).slice();
      assert(
        arraysEqual(input, output),
        `Context roundtrip trial ${trial}: OK`,
      );

      Module._free(srcPtr);
      Module._free(dstPtr);
      Module._free(csrcPtr);
      Module._free(outPtr);
    }

    _free_cctx(cctx);
    _free_dctx(dctx);
    console.log("  Contexts freed.");
  }

  // --- 7. Error handling ---
  console.log("\n7. Error Handling");
  {
    const errorName = _error_name(-1);
    assert(typeof errorName === "string", `Error name for -1: ${errorName}`);

    // Attempt to decompress garbage
    const garbage = new Uint8Array([0, 1, 2, 3, 4, 5, 6, 7]);
    const gPtr = Module._malloc(garbage.length);
    const outPtr = Module._malloc(1024);
    Module.HEAPU8.set(garbage, gPtr);
    const result = _decompress(gPtr, garbage.length, outPtr, 1024);
    assert(
      result < 0,
      `Garbage decompression returns error: ${result} (${_error_name(result)})`,
    );
    Module._free(gPtr);
    Module._free(outPtr);
  }

  // --- 8. Push streaming API (high-level wrapper) -----------------------
  console.log("\n8. Push Streaming API (CStream / DStream)");
  {
    const { default: createZXC } = await import("./zxc_wasm.js");
    const zxc = await createZXC({}, ZXCModule);

    const cs = zxc.createCStream({ checksum: true });
    assert(
      cs.inSize() > 0 && cs.outSize() > 0,
      `cstream size hints: in=${cs.inSize()} out=${cs.outSize()}`,
    );

    // Multi-block payload to exercise > 1 block.
    const data = new Uint8Array(512 * 1024);
    for (let i = 0; i < data.length; i++) data[i] = (i * 7) & 0xff;

    const chunks = [];
    let totalC = 0;
    const step = 17_000;
    for (let i = 0; i < data.length; i += step) {
      const c = cs.compress(data.subarray(i, Math.min(i + step, data.length)));
      chunks.push(c);
      totalC += c.length;
    }
    const tail = cs.end();
    chunks.push(tail);
    totalC += tail.length;
    cs.free();

    const compressed = new Uint8Array(totalC);
    let off = 0;
    for (const c of chunks) {
      compressed.set(c, off);
      off += c.length;
    }
    assert(
      compressed.length > 0,
      `pstream compressed ${data.length} -> ${compressed.length} bytes`,
    );

    const ds = zxc.createDStream({ checksum: true });
    const outChunks = [];
    let totalD = 0;
    const dstep = 31_000;
    for (let i = 0; i < compressed.length; i += dstep) {
      const o = ds.decompress(
        compressed.subarray(i, Math.min(i + dstep, compressed.length)),
      );
      outChunks.push(o);
      totalD += o.length;
    }
    assert(ds.finished(), "dstream finished after full input");
    ds.free();

    const decoded = new Uint8Array(totalD);
    off = 0;
    for (const c of outChunks) {
      decoded.set(c, off);
      off += c.length;
    }
    assert(
      decoded.length === data.length,
      `pstream decoded ${decoded.length} bytes (expected ${data.length})`,
    );
    assert(arraysEqual(data, decoded), "pstream roundtrip byte-exact match");
  }

  // --- 8b. Frame info (header and footer, no decoding) -----------------
  console.log("\n8b. getFrameInfo");
  {
    const { default: createZXC } = await import("./zxc_wasm.js");
    const zxc = await createZXC({}, ZXCModule);
    const data = new Uint8Array(5000);
    for (let i = 0; i < data.length; i++) data[i] = (i * 13) & 0x3f;
    for (const checksum of [false, true]) {
      const comp = zxc.compress(data, { checksum });
      const fi = zxc.getFrameInfo(comp);
      assert(
        fi.decompressedSize === data.length &&
          fi.compressedSize === comp.length &&
          fi.hasChecksum === checksum &&
          (fi.digest !== 0n) === checksum &&
          !fi.hasSeekTable &&
          fi.dictId === 0 &&
          fi.blockSize >= 4096 &&
          fi.formatVersion > 0,
        `frame info, checksum ${checksum}: ${fi.decompressedSize} B in ${fi.compressedSize} B`,
      );
    }
    const comp = zxc.compress(data);
    const padded = new Uint8Array(comp.length + 1);
    padded.set(comp);
    let threw = false;
    try {
      zxc.getFrameInfo(padded);
    } catch {
      threw = true;
    }
    assert(threw, "frame info refuses a trailing byte");

    // A non-integer level is refused, not truncated by the i32 shim.
    for (const level of [2.5, NaN, Infinity, 2 ** 32 + 3, "3"]) {
      let msg = "";
      try {
        zxc.compress(data, { level });
      } catch (e) {
        msg = e.message;
      }
      assert(
        msg.includes("ZXC_ERROR_BAD_LEVEL"),
        `level ${String(level)} refused (${msg || "no throw"})`,
      );
    }
    assert(
      zxc.compress(data, { level: null }).length > 0,
      "level null selects the default",
    );
  }

  // --- 9. WHATWG TransformStream adapters -------------------------------
  console.log("\n9. WHATWG TransformStream adapters + detectZxc");
  {
    const { default: createZXC, detectZxc } = await import("./zxc_wasm.js");
    const zxc = await createZXC({}, ZXCModule);

    // detectZxc: works without WASM init too (pure JS), but check both
    // call sites as they share the same implementation.
    assert(
      detectZxc === zxc.detectZxc,
      "detectZxc exported at module + API level",
    );
    assert(!detectZxc(null), "detectZxc(null) === false");
    assert(
      !detectZxc(new Uint8Array([0xf5, 0x2e, 0xb0])),
      "detectZxc rejects 3-byte input",
    );
    assert(!detectZxc(new Uint8Array(4)), "detectZxc rejects zero buffer");

    // Build a frame with the buffer API and sniff it.
    const frame = zxc.compress(new Uint8Array([1, 2, 3, 4, 5]));
    assert(detectZxc(frame), "detectZxc accepts compress() output");
    assert(detectZxc(frame.buffer), "detectZxc accepts ArrayBuffer");

    // TransformStream roundtrip via pipeThrough().
    const data = new Uint8Array(64 * 1024);
    for (let i = 0; i < data.length; i++) data[i] = (i ^ 0x5a) & 0xff;

    const sourceCompressed = new ReadableStream({
      start(c) {
        c.enqueue(data);
        c.close();
      },
    }).pipeThrough(zxc.createCompressTransformStream());

    const compressedChunks = [];
    let cTotal = 0;
    for await (const c of sourceCompressed) {
      compressedChunks.push(c);
      cTotal += c.length;
    }
    const compressed = new Uint8Array(cTotal);
    {
      let off = 0;
      for (const c of compressedChunks) {
        compressed.set(c, off);
        off += c.length;
      }
    }
    assert(
      detectZxc(compressed),
      "TransformStream output is a valid ZXC frame",
    );

    const sourceDecompressed = new ReadableStream({
      start(c) {
        c.enqueue(compressed);
        c.close();
      },
    }).pipeThrough(zxc.createDecompressTransformStream());

    const outChunks = [];
    let dTotal = 0;
    for await (const c of sourceDecompressed) {
      outChunks.push(c);
      dTotal += c.length;
    }
    const decoded = new Uint8Array(dTotal);
    {
      let off = 0;
      for (const c of outChunks) {
        decoded.set(c, off);
        off += c.length;
      }
    }
    assert(
      decoded.length === data.length,
      `TransformStream decoded ${decoded.length} bytes (expected ${data.length})`,
    );
    assert(
      arraysEqual(data, decoded),
      "TransformStream roundtrip byte-exact match",
    );

    // Truncated frame must error the decode stream.
    const truncated = compressed.subarray(0, Math.floor(compressed.length / 2));
    const truncSource = new ReadableStream({
      start(c) {
        c.enqueue(truncated);
        c.close();
      },
    }).pipeThrough(zxc.createDecompressTransformStream());

    let didThrow = false;
    let errorCode = "";
    try {
      for await (const _ of truncSource) {
        /* drain */
      }
    } catch (e) {
      didThrow = true;
      errorCode = e?.code ?? "";
    }
    assert(didThrow, "truncated frame throws an error");
    assert(
      errorCode === "ZXC_TRUNCATED",
      "truncated frame error code is ZXC_TRUNCATED",
    );
  }

  // --- 10. Seekable API (random-access decompression) -------------------
  console.log("\n10. Seekable API");
  {
    const { default: createZXC } = await import("./zxc_wasm.js");
    const zxc = await createZXC({}, ZXCModule);

    // Build a payload that exercises both block-level and intra-block ranges.
    const payload = new Uint8Array(64 * 1024);
    for (let i = 0; i < payload.length; i++) payload[i] = (i * 31) & 0xff;

    const compressed = zxc.compress(payload, {
      seekable: true,
      checksum: true,
    });
    assert(
      compressed.length > 0,
      `seekable archive compressed to ${compressed.length} bytes`,
    );

    const s = zxc.createSeekable(compressed);
    try {
      assert(
        s.decompressedSize() === payload.length,
        `decompressedSize=${s.decompressedSize()} (expected ${payload.length})`,
      );
      assert(s.numBlocks() >= 1, `numBlocks=${s.numBlocks()}`);

      const cs0 = s.blockCompressedSize(0);
      const ds0 = s.blockDecompressedSize(0);
      assert(
        typeof cs0 === "number" && cs0 > 0,
        `block 0 compressed size=${cs0}`,
      );
      assert(
        typeof ds0 === "number" && ds0 > 0,
        `block 0 decompressed size=${ds0}`,
      );
      assert(
        s.blockCompressedSize(s.numBlocks()) === null,
        "out-of-range block index returns null",
      );

      // Full-range round-trip.
      const full = s.decompressRange(0, payload.length);
      assert(
        full.length === payload.length,
        `full range length=${full.length}`,
      );
      assert(
        arraysEqual(full, payload),
        "seekable full-range byte-exact match",
      );

      // Mid-range slice.
      const off = 1024,
        len = 8192;
      const mid = s.decompressRange(off, len);
      assert(mid.length === len, `mid range length=${mid.length}`);
      assert(
        arraysEqual(mid, payload.subarray(off, off + len)),
        "seekable mid-range byte-exact match",
      );
    } finally {
      s.free();
    }

    // Invalid archive throws.
    let didThrow = false;
    try {
      zxc.createSeekable(new Uint8Array([1, 2, 3, 4, 5, 6, 7, 8]));
    } catch (_) {
      didThrow = true;
    }
    assert(didThrow, "createSeekable on garbage throws");

    // A forged group still opens (groups are checked on access), then throws.
    {
      const probe = zxc.createSeekable(compressed);
      const n = probe.numBlocks();
      probe.free();
      const forged = compressed.slice();
      const tableBytes = Math.ceil(n / 64) * 8 + n * 4;
      // Group 0's anchor opens the table, before the footer, whose length the
      // last byte gives.
      const lens = forged[forged.length - 1];
      const footer = (lens & 7) + (lens >> 4) + 3 + (forged[6] & 0x80 ? 8 : 0);
      const anchor = forged.length - footer - tableBytes;
      assert(forged[anchor] === 16, "forged byte is group 0's anchor");
      forged[anchor] ^= 0xff;
      const sf = zxc.createSeekable(forged);
      try {
        let threw = false;
        try {
          sf.blockCompressedSize(0);
        } catch (_) {
          threw = true;
        }
        assert(threw, "blockCompressedSize on a forged group throws");
      } finally {
        sf.free();
      }
    }

    // Low-level seek table helpers.
    const compSizes = [128, 256, 200, 4];
    const tableSize = zxc.seekTableSize(compSizes.length);
    const table = zxc.writeSeekTable(compSizes);
    assert(
      table.length === tableSize,
      `writeSeekTable bytes=${table.length} (expected ${tableSize})`,
    );
  }

  // --- 11. Dictionary API ----------------------------------------------
  console.log("\n11. Dictionary API");
  {
    const { default: createZXC } = await import("./zxc_wasm.js");
    const zxc = await createZXC({}, ZXCModule);

    // Build a corpus of similar JSON-like samples so training has shared
    // structure to extract.
    const samples = [];
    for (let k = 0; k < 16; k++) {
      const s = `{"id":${k},"type":"event","payload":{"user":"alice","action":"login","region":"eu-west"}}`;
      samples.push(new TextEncoder().encode(s));
    }

    const dict = zxc.trainDict(samples);
    assert(
      dict instanceof Uint8Array && dict.length > 0,
      `trainDict produced ${dict.length}-byte dictionary`,
    );

    // Compress a fresh similar payload with the dict, decompress with it.
    const payload = new TextEncoder().encode(
      '{"id":999,"type":"event","payload":{"user":"alice","action":"login","region":"eu-west"}}',
    );
    const compressed = zxc.compress(payload, { dict });
    assert(
      compressed.length > 0,
      `dict-compressed to ${compressed.length} bytes`,
    );

    const decoded = zxc.decompress(compressed, { dict });
    assert(
      arraysEqual(decoded, payload),
      "dict compress/decompress byte-exact roundtrip",
    );

    // Decompressing a dict archive WITHOUT the dict must fail.
    let threwNoDict = false;
    try {
      zxc.decompress(compressed);
    } catch (_) {
      threwNoDict = true;
    }
    assert(threwNoDict, "decompress of dict archive without dict throws");

    // ID consistency: dictId(content) == getDictId(archive) == dictGetId(.zxd).
    const idContent = zxc.dictId(dict);
    const idArchive = zxc.getDictId(compressed);
    assert(idContent !== 0, `dictId(content)=${idContent}`);
    assert(
      idContent === idArchive,
      `dictId == getDictId(archive) (${idContent} == ${idArchive})`,
    );
    let shortThrew = false;
    try {
      zxc.requiresDict(compressed.subarray(0, 8));
    } catch {
      shortThrew = true;
    }
    assert(
      zxc.requiresDict(compressed) === true && shortThrew,
      "requiresDict: true for a dict archive, throws on a short header",
    );

    // trainDictHuf -> dictSave -> dictGetId / dictLoad / dictHuf roundtrip.
    const huf = zxc.trainDictHuf(samples, dict);
    assert(
      huf instanceof Uint8Array && huf.length === 128,
      `trainDictHuf produced ${huf.length}-byte table`,
    );
    const zxd = zxc.dictSave(dict, huf);
    assert(
      zxd instanceof Uint8Array && zxd.length > dict.length,
      `dictSave produced ${zxd.length}-byte .zxd`,
    );
    const idZxd = zxc.dictGetId(zxd);
    // The .zxd id binds (content, table): non-zero, distinct from the
    // content-only id.
    assert(
      idZxd !== 0 && idZxd !== idContent,
      `dictGetId(.zxd) binds the table (${idZxd} != ${idContent})`,
    );
    assert(
      arraysEqual(zxc.dictHuf(zxd), huf),
      "dictHuf(.zxd) returns the stored table",
    );

    const loaded = zxc.dictLoad(zxd);
    assert(loaded.id === idZxd, `dictLoad id matches (${loaded.id})`);
    assert(
      arraysEqual(loaded.content, dict),
      "dictSave -> dictLoad content roundtrip",
    );
    assert(
      arraysEqual(loaded.huf, huf),
      "dictLoad returns the stored huf table",
    );

    // dictTrain one-call creator: byte-identical to the 3-step sequence.
    const zxdOneCall = zxc.dictTrain(samples);
    assert(
      arraysEqual(zxdOneCall, zxd),
      "dictTrain == trainDict+trainDictHuf+dictSave",
    );

    // Dictionary object: train / save / load roundtrip, options routing.
    const d = zxc.Dictionary.train(samples);
    assert(
      arraysEqual(d.content, dict) && arraysEqual(d.huf, huf) && d.id === idZxd,
      "Dictionary.train carries (content, huf, id)",
    );
    const dReloaded = zxc.Dictionary.load(d.save());
    assert(
      arraysEqual(dReloaded.content, d.content) &&
        arraysEqual(dReloaded.huf, d.huf) &&
        dReloaded.id === d.id,
      "Dictionary save/load roundtrip",
    );
    const cObj = zxc.compress(payload, { dict: d });
    assert(
      arraysEqual(zxc.decompress(cObj, { dict: d }), payload),
      "compress/decompress with {dict: Dictionary} roundtrip",
    );
    let objRejected = false;
    try {
      zxc.decompress(cObj, { dict: d.content });
    } catch (e) {
      objRejected = true;
    }
    assert(
      objRejected,
      "Dictionary archive rejects content-only decode (id binding)",
    );

    // dictHuf round through compress/decompress (id binding both ways).
    const cHuf = zxc.compress(payload, { dict, dictHuf: huf });
    assert(
      arraysEqual(zxc.decompress(cHuf, { dict, dictHuf: huf }), payload),
      "compress/decompress with dictHuf roundtrip",
    );
    let rejected = false;
    try {
      zxc.decompress(cHuf, { dict });
    } catch (e) {
      rejected = true;
    }
    assert(rejected, "decompress without dictHuf is rejected (id binding)");

    // Reusable contexts honour the dictionary too.
    {
      const cc = zxc.createCompressContext({ dict: d });
      const dc = zxc.createDecompressContext({ dict: d });
      const dcNo = zxc.createDecompressContext();
      const cCtx = cc.compress(payload);
      assert(
        arraysEqual(dc.decompress(cCtx), payload),
        "context compress/decompress with {dict} roundtrip",
      );
      assert(
        arraysEqual(zxc.decompress(cCtx, { dict: d }), payload),
        "context archive decodes with the one-shot API",
      );
      let ctxRejected = false;
      try {
        dcNo.decompress(cCtx);
      } catch (e) {
        ctxRejected = true;
      }
      assert(ctxRejected, "context decompress without dict is rejected");
      cc.free();
      dc.free();
      dcNo.free();

      // Raw {dict, dictHuf} on the factories, plus their table check.
      const ccRaw = zxc.createCompressContext({ dict, dictHuf: huf });
      const dcRaw = zxc.createDecompressContext({ dict, dictHuf: huf });
      const cRaw = ccRaw.compress(payload);
      assert(
        arraysEqual(dcRaw.decompress(cRaw), payload),
        "context roundtrip with raw {dict, dictHuf}",
      );
      const dcNoTable = zxc.createDecompressContext({ dict });
      let rawRejected = false;
      try {
        dcNoTable.decompress(cRaw);
      } catch (e) {
        rawRejected = true;
      }
      dcNoTable.free();
      assert(rawRejected, "context decompress without the table is rejected");
      ccRaw.free();
      dcRaw.free();

      let shortTable = false;
      try {
        zxc.createCompressContext({ dict, dictHuf: new Uint8Array(3) });
      } catch (e) {
        shortTable = true;
      }
      assert(shortTable, "context factory rejects a 3-byte dictHuf");

      // A tampered Dictionary table is refused before any copy.
      const tampered = zxc.Dictionary.train(samples);
      tampered.huf = new Uint8Array(300);
      let tamperedRejected = false;
      try {
        zxc.createCompressContext({ dict: tampered });
      } catch (e) {
        tamperedRejected = true;
      }
      assert(tamperedRejected, "an over-long Dictionary.huf is refused");

      // A seekable context matches the one-shot and opens as seekable.
      const seekOpts = { seekable: true, checksum: true };
      const ccSeek = zxc.createCompressContext(seekOpts);
      const cSeek = ccSeek.compress(payload);
      ccSeek.free();
      assert(
        arraysEqual(cSeek, zxc.compress(payload, seekOpts)),
        "seekable context matches the one-shot",
      );
      const sCtx = zxc.createSeekable(cSeek);
      try {
        const off = payload.length >> 2;
        assert(
          arraysEqual(
            sCtx.decompressRange(off, off),
            payload.subarray(off, 2 * off),
          ),
          "seekable context archive serves a range",
        );
      } finally {
        sCtx.free();
      }

      const ccFreed = zxc.createCompressContext({ dict });
      ccFreed.free();
      let afterFree = false;
      try {
        ccFreed.compress(payload);
      } catch (e) {
        afterFree = true;
      }
      assert(afterFree, "a freed context refuses further calls");
    }

    // Seekable + setDict + range roundtrip on a dict-compressed archive.
    const bigPayload = new Uint8Array(48 * 1024);
    {
      const unit = new TextEncoder().encode(
        '{"user":"alice","action":"login","region":"eu-west"}',
      );
      for (let i = 0; i < bigPayload.length; i++)
        bigPayload[i] = unit[i % unit.length];
    }
    const seekArchive = zxc.compress(bigPayload, { dict, seekable: true });
    const s = zxc.createSeekable(seekArchive);
    try {
      s.setDict(dict);
      const full = s.decompressRange(0, bigPayload.length);
      assert(
        arraysEqual(full, bigPayload),
        "seekable+dict full-range byte-exact",
      );
      const off = 4096,
        len = 8192;
      const mid = s.decompressRange(off, len);
      assert(
        arraysEqual(mid, bigPayload.subarray(off, off + len)),
        "seekable+dict mid-range byte-exact",
      );
    } finally {
      s.free();
      s.free(); // idempotent: second call must be a no-op
    }

    // Seekable + Dictionary (content + huf table): regression for setDict
    // dropping the table argument, which made every (dict, huf)-bound
    // archive fail range decode with DICT_MISMATCH.
    const seekArchiveHuf = zxc.compress(bigPayload, {
      dict: d,
      seekable: true,
    });
    const sh = zxc.createSeekable(seekArchiveHuf);
    try {
      sh.setDict(d);
      const full = sh.decompressRange(0, bigPayload.length);
      assert(
        arraysEqual(full, bigPayload),
        "seekable+Dictionary(huf) full-range byte-exact",
      );
      let hufRejected = false;
      try {
        sh.setDict(d.content);
      } catch (e) {
        hufRejected = true;
      }
      assert(
        hufRejected,
        "seekable setDict(content-only) rejected on a Dictionary archive",
      );
    } finally {
      sh.free();
    }
  }

  // --- Seekable checksum switch ---
  {
    console.log("\n-- Seekable: checksum switch --");
    const { default: createZXC } = await import("./zxc_wasm.js");
    const zxc = await createZXC({}, ZXCModule);
    const payload = new Uint8Array(128 * 1024);
    for (let i = 0; i < payload.length; i++) payload[i] = (i * 37 + 11) & 0xff;
    const arc = zxc.compress(payload, { seekable: true, checksum: true });

    const s = zxc.createSeekable(arc);
    try {
      assert(
        arraysEqual(s.decompressRange(0, 512), payload.subarray(0, 512)),
        "intact block decodes with the default (off)",
      );
      s.setChecksum(false);
      assert(
        arraysEqual(s.decompressRange(0, 512), payload.subarray(0, 512)),
        "setChecksum(false) still decodes an intact block",
      );
      s.setChecksum(true);
      assert(
        arraysEqual(s.decompressRange(0, 512), payload.subarray(0, 512)),
        "setChecksum(true) again still decodes an intact block",
      );
    } finally {
      s.free();
    }

    // Incompressible on purpose: a RAW block memcpys a flipped byte straight
    // through, so the decode succeeds and only the checksum objects.
    let rng = 0x2e5b9a17;
    const rawPayload = new Uint8Array(128 * 1024);
    for (let i = 0; i < rawPayload.length; i++) {
      rng = (Math.imul(rng, 1103515245) + 12345) >>> 0;
      rawPayload[i] = (rng >>> 16) & 0xff;
    }
    const bad = Uint8Array.from(
      zxc.compress(rawPayload, { seekable: true, checksum: true }),
    );
    assert(bad[16] === 0, "block 0 is RAW (incompressible payload)");
    bad[16 + 8 + 4] ^= 0xff; // file header, block header, then payload

    let onErr = "";
    const sOn = zxc.createSeekable(bad);
    try {
      sOn.setChecksum(true);
      sOn.decompressRange(0, 512);
    } catch (e) {
      onErr = String(e.message);
    } finally {
      sOn.free();
    }
    // Opted out: bytes come back, wrong, with no error.
    let silent = null;
    const sOff = zxc.createSeekable(bad);
    try {
      sOff.setChecksum(false);
      silent = sOff.decompressRange(0, 512);
    } finally {
      sOff.free();
    }
    assert(
      silent !== null && !arraysEqual(silent, rawPayload.subarray(0, 512)),
      "not verifying returns wrong bytes with no error",
    );
    assert(
      onErr.includes("BAD_CHECKSUM"),
      `verifying names the checksum (got "${onErr}")`,
    );
  }

  // --- Allocation failure ---
  // Built with ALLOW_MEMORY_GROWTH, malloc returns 0 when the heap is
  // exhausted. Make the wrapper's Nth malloc fail, for every N an entry
  // point reaches, and check that it throws without writing through the
  // null pointer (bytes [0, 1024) sit below the static data) or leaking
  // the heap blocks and native handles it already made.
  {
    console.log(
      "\n-- Allocation failure: throws, no low-memory write, no leak --",
    );
    const { default: createZXC } = await import("./zxc_wasm.js");
    const fault = {
      failAt: 0,
      calls: 0,
      hit: false,
      live: new Set(),
      native: new Set(),
      nativeSeen: new Set(),
    };
    // Handles the C library allocates with its own malloc, out of reach of
    // the _malloc hook: track them through the wrapper's cwrap bindings.
    const NATIVE_CREATE = {
      zxc_create_cctx: "cctx",
      zxc_create_dctx: "dctx",
      zxc_cstream_create: "cstream",
      zxc_dstream_create: "dstream",
      zxc_seekable_open: "seekable",
    };
    const NATIVE_FREE = {
      zxc_free_cctx: "cctx",
      zxc_free_dctx: "dctx",
      zxc_cstream_free: "cstream",
      zxc_dstream_free: "dstream",
      zxc_seekable_free: "seekable",
    };
    let M = null;
    const faultyFactory = async (overrides) => {
      M = await ZXCModule(overrides);
      const realMalloc = M._malloc;
      const realFree = M._free;
      const realCwrap = M.cwrap;
      M._malloc = (n) => {
        if (fault.failAt && ++fault.calls === fault.failAt) {
          fault.hit = true;
          return 0;
        }
        const p = realMalloc(n);
        if (p) fault.live.add(p);
        return p;
      };
      M._free = (p) => {
        fault.live.delete(p);
        realFree(p);
      };
      M.cwrap = (name, ...rest) => {
        const fn = realCwrap(name, ...rest);
        if (name in NATIVE_CREATE) {
          const kind = NATIVE_CREATE[name];
          return (...args) => {
            const h = fn(...args);
            if (h) {
              fault.native.add(`${kind}@${h}`);
              fault.nativeSeen.add(kind);
            }
            return h;
          };
        }
        if (name in NATIVE_FREE) {
          const kind = NATIVE_FREE[name];
          return (h, ...args) => {
            fault.native.delete(`${kind}@${h}`);
            return fn(h, ...args);
          };
        }
        return fn;
      };
      return M;
    };
    const zxc = await createZXC({}, faultyFactory);

    // Fill [0, LOW) with a canary for the duration of fn, so any write
    // through a null pointer shows up, zeros included. The range is
    // restored afterwards.
    const LOW = 1024;
    const CANARY = 0xa5;
    const withCanary = (fn) => {
      const saved = M.HEAPU8.slice(0, LOW);
      M.HEAPU8.fill(CANARY, 0, LOW);
      let err = null;
      try {
        fn();
      } catch (e) {
        err = e;
      }
      // Re-read HEAPU8: the heap may have grown during fn.
      const touched = !M.HEAPU8.subarray(0, LOW).every((b) => b === CANARY);
      M.HEAPU8.set(saved, 0);
      return { err, touched };
    };

    // Non-zero bytes, so a copy to address 0 would show up.
    const payload = new Uint8Array(8192);
    for (let i = 0; i < payload.length; i++) payload[i] = (i % 251) + 1;
    const samples = [];
    for (let k = 0; k < 16; k++) {
      samples.push(
        new TextEncoder().encode(
          `{"id":${k},"type":"event","payload":{"user":"alice","region":"eu-west"}}`,
        ),
      );
    }
    const dict = zxc.trainDict(samples);
    const huf = zxc.trainDictHuf(samples, dict);
    const zxd = zxc.dictSave(dict, huf);
    const arc = zxc.compress(payload);
    const arcDict = zxc.compress(payload, { dict, dictHuf: huf });
    const arcSeek = zxc.compress(payload, { seekable: true });
    const arcSeekDict = zxc.compress(payload, {
      seekable: true,
      dict,
      dictHuf: huf,
    });

    const ops = {
      compress: () => zxc.compress(payload),
      "compress+dict": () => zxc.compress(payload, { dict, dictHuf: huf }),
      decompress: () => zxc.decompress(arc),
      "decompress+dict": () => zxc.decompress(arcDict, { dict, dictHuf: huf }),
      getDecompressedSize: () => zxc.getDecompressedSize(arc),
      "cctx.compress": () => {
        const c = zxc.createCompressContext({ dict, dictHuf: huf });
        try {
          c.compress(payload);
        } finally {
          c.free();
        }
      },
      "dctx.decompress": () => {
        const d = zxc.createDecompressContext({ dict, dictHuf: huf });
        try {
          d.decompress(arcDict);
        } finally {
          d.free();
        }
      },
      cstream: () => {
        const s = zxc.createCStream();
        try {
          s.compress(payload);
          s.end();
        } finally {
          s.free();
        }
      },
      dstream: () => {
        const s = zxc.createDStream();
        try {
          s.decompress(arc);
        } finally {
          s.free();
        }
      },
      "seekable.decompressRange": () => {
        const s = zxc.createSeekable(arcSeek);
        try {
          s.decompressRange(0, 512);
        } finally {
          s.free();
        }
      },
      "seekable.setDict": () => {
        const s = zxc.createSeekable(arcSeekDict);
        try {
          s.setDict(dict, huf);
          s.decompressRange(0, 512);
        } finally {
          s.free();
        }
      },
      writeSeekTable: () => zxc.writeSeekTable([100, 200, 300]),
      trainDict: () => zxc.trainDict(samples),
      trainDictHuf: () => zxc.trainDictHuf(samples, dict),
      dictTrain: () => zxc.dictTrain(samples),
      dictSave: () => zxc.dictSave(dict, huf),
      dictLoad: () => zxc.dictLoad(zxd),
      dictHuf: () => zxc.dictHuf(zxd),
      dictId: () => zxc.dictId(dict),
      getDictId: () => zxc.getDictId(arcDict),
      requiresDict: () => zxc.requiresDict(arcDict),
      dictGetId: () => zxc.dictGetId(zxd),
    };

    // The canary is only meaningful if the module never uses [0, LOW)
    // itself: run every entry point unfaulted and check that it holds.
    {
      const failures = [];
      for (const [name, op] of Object.entries(ops)) {
        const { err, touched } = withCanary(op);
        if (err) failures.push(`${name} threw: ${err.message}`);
        if (touched) failures.push(`${name} wrote [0, ${LOW})`);
      }
      assert(
        failures.length === 0,
        `module leaves [0, ${LOW}) alone on unfaulted runs` +
          (failures.length ? ` -- ${failures.join("; ")}` : ""),
      );
      const kinds = Object.values(NATIVE_CREATE);
      const unseen = kinds.filter((k) => !fault.nativeSeen.has(k));
      assert(
        unseen.length === 0,
        `native handle tracking sees every kind` +
          (unseen.length ? ` -- never saw ${unseen.join(", ")}` : ""),
      );
    }

    for (const [name, op] of Object.entries(ops)) {
      const problems = [];
      let exercised = 0;
      for (let k = 1; ; k++) {
        const liveBefore = new Set(fault.live);
        const nativeBefore = new Set(fault.native);
        fault.failAt = k;
        fault.calls = 0;
        fault.hit = false;
        const { err, touched } = withCanary(op);
        fault.failAt = 0;

        if (!fault.hit) {
          // k is past the last allocation: the call must now succeed.
          if (err) problems.push(`unfaulted run threw: ${err.message}`);
          break;
        }
        exercised++;
        if (!err || !String(err.message).includes("out of WASM memory")) {
          problems.push(
            `malloc #${k}: ${err ? `wrong error "${err.message}"` : "no error"}`,
          );
        }
        if (touched) {
          problems.push(`malloc #${k}: wrote through the null pointer`);
        }
        const leaked = [...fault.live].filter((p) => !liveBefore.has(p));
        if (leaked.length > 0) {
          problems.push(`malloc #${k}: leaked ${leaked.length} allocation(s)`);
        }
        const leakedNative = [...fault.native]
          .filter((h) => !nativeBefore.has(h))
          .map((h) => h.split("@")[0]);
        if (leakedNative.length > 0) {
          problems.push(
            `malloc #${k}: leaked native ${leakedNative.join(", ")}`,
          );
        }
      }
      assert(
        exercised > 0 && problems.length === 0,
        `${name}: ${exercised} failure point(s) handled` +
          (problems.length ? ` -- ${problems.join("; ")}` : ""),
      );
    }

    const back = zxc.decompress(zxc.compress(payload));
    assert(
      arraysEqual(back, payload),
      "roundtrip still works after the faults",
    );
  }

  // --- Oversized allocation ---
  // malloc takes a uint32: a size past the wasm32 heap must be refused, not
  // wrapped to a small request that the copy then overruns. 2 GiB is the
  // first size past the limit; 4 GiB + 16 would wrap to 16, so it fails if
  // the size is truncated before the check.
  {
    const { default: createZXC } = await import("./zxc_wasm.js");
    const zxc = await createZXC({}, ZXCModule);
    const cases = [
      [0x80000000, "2 GiB"],
      [0x100000010, "4 GiB + 16 (wraps to 16)"],
    ];
    for (const [length, label] of cases) {
      // Saves allocating the real thing; the length is all this path reads.
      class Sized extends Uint8Array {
        get length() {
          return length;
        }
      }
      let msg = "";
      try {
        zxc.getDecompressedSize(new Sized(0));
      } catch (e) {
        msg = String(e.message);
      }
      assert(
        msg.includes("exceeds wasm32 addressable memory"),
        `oversized ${label} refused before malloc (got "${msg}")`,
      );
    }
  }

  // --- Concatenated archives stream as one ---
  console.log("\nConcatenated Archives (streaming)");
  {
    const { default: createZXC } = await import("./zxc_wasm.js");
    const zxc = await createZXC({}, ZXCModule);
    const enc = new TextEncoder();
    const a = enc.encode("first frame ".repeat(5000));
    const b = enc.encode("second frame ".repeat(7000));
    const fa = zxc.compress(a);
    const fb = zxc.compress(b, { checksum: true });
    const joined = new Uint8Array(fa.length + fb.length);
    joined.set(fa);
    joined.set(fb, fa.length);
    const want = new Uint8Array(a.length + b.length);
    want.set(a);
    want.set(b, a.length);

    const ds = zxc.createDStream();
    const parts = [];
    for (let i = 0; i < joined.length; i += 7)
      parts.push(ds.decompress(joined.subarray(i, i + 7)));
    const got = new Uint8Array(parts.reduce((n, p) => n + p.length, 0));
    let off = 0;
    for (const p of parts) {
      got.set(p, off);
      off += p.length;
    }
    assert(
      ds.finished() && arraysEqual(got, want),
      "dstream decodes every frame, in 7-byte chunks",
    );
    ds.free();

    // A corrupt frame throws in the call that decodes it, even with output so far.
    const bad = zxc.compress(a, { checksum: true });
    bad[40] ^= 0xff;
    const bds = zxc.createDStream({ checksum: true });
    let badThrew = false;
    try {
      bds.decompress(bad);
    } catch (_) {
      badThrew = true;
    }
    bds.free();
    assert(badThrew, "a corrupt frame throws in the call that decodes it");

    // Junk after a frame: the frame comes out first, the error on the next call.
    const junk = zxc.createDStream();
    const first = junk.decompress(
      new Uint8Array([...fa, 0x6a, 0x75, 0x6e, 0x6b]),
    );
    let threw = false;
    try {
      junk.decompress(new Uint8Array(0));
    } catch (_) {
      threw = true;
    }
    junk.free();
    assert(
      arraysEqual(first, a) && threw,
      "bytes after a footer that start no frame: frame first, then an error",
    );
  }

  // --- Wrapper input and lifetime contracts ---
  {
    console.log("\n-- Input conversion --");
    const { default: createZXC } = await import("./zxc_wasm.js");
    const zxc = await createZXC({}, ZXCModule);
    const refuses = (fn) => {
      try {
        fn();
        return false;
      } catch (e) {
        return e instanceof TypeError;
      }
    };
    const bytes = new Uint8Array([1, 2, 3, 4, 5, 6, 7, 8]);
    const archive = zxc.compress(bytes);

    assert(
      arraysEqual(zxc.decompress(zxc.compress(bytes.buffer)), bytes),
      "compress(ArrayBuffer) keeps the bytes",
    );
    const wide = new Uint16Array(bytes.buffer);
    assert(
      arraysEqual(zxc.decompress(zxc.compress(wide)), bytes),
      "compress(Uint16Array) takes its bytes, not wrapped elements",
    );
    assert(
      arraysEqual(
        zxc.decompress(zxc.compress(new DataView(bytes.buffer, 2, 4))),
        bytes.subarray(2, 6),
      ),
      "compress(DataView) honours its window",
    );
    assert(
      arraysEqual(zxc.decompress(archive.buffer), bytes),
      "decompress(ArrayBuffer) reads the archive",
    );

    const dStream = zxc.createDStream();
    assert(
      arraysEqual(dStream.decompress(archive.buffer), bytes),
      "dstream takes an ArrayBuffer instead of dropping it",
    );
    dStream.free();

    const cStream = zxc.createCStream();
    const head = cStream.compress(bytes.buffer);
    const tail = cStream.end();
    cStream.free();
    assert(
      arraysEqual(zxc.decompress(new Uint8Array([...head, ...tail])), bytes),
      "cstream takes an ArrayBuffer instead of looping forever",
    );

    for (const [name, bad] of [
      ["string", "hello"],
      ["number[]", [1, 2, 300]],
      ["number", 7],
      ["plain object", { length: 3 }],
    ]) {
      const refused = {
        compress: () => zxc.compress(bad),
        decompress: () => zxc.decompress(bad),
        getDecompressedSize: () => zxc.getDecompressedSize(bad),
        getFrameInfo: () => zxc.getFrameInfo(bad),
        "cctx.compress": () => zxc.createCompressContext().compress(bad),
        "dctx.decompress": () => zxc.createDecompressContext().decompress(bad),
        "cstream.compress": () => zxc.createCStream().compress(bad),
        "dstream.decompress": () => zxc.createDStream().decompress(bad),
        createSeekable: () => zxc.createSeekable(bad),
        "opts.dict": () => zxc.compress(bytes, { dict: bad }),
        "opts.dictHuf": () => zxc.compress(bytes, { dictHuf: bad }),
        trainDict: () => zxc.trainDict([bad]),
        trainDictHuf: () => zxc.trainDictHuf([bad], bytes),
        dictTrain: () => zxc.dictTrain([bad]),
        dictSave: () => zxc.dictSave(bad, new Uint8Array(128)),
        dictLoad: () => zxc.dictLoad(bad),
        dictHuf: () => zxc.dictHuf(bad),
        dictId: () => zxc.dictId(bad),
      };
      const accepted = Object.entries(refused)
        .filter(([, fn]) => !refuses(fn))
        .map(([k]) => k);
      assert(
        accepted.length === 0,
        `a ${name} is refused everywhere` +
          (accepted.length ? ` -- accepted by ${accepted.join(", ")}` : ""),
      );
    }

    const reader = new ReadableStream({
      start(c) {
        c.enqueue("hello");
        c.close();
      },
    })
      .pipeThrough(zxc.createCompressTransformStream())
      .getReader();
    let streamError = null;
    try {
      while (!(await reader.read()).done);
    } catch (e) {
      streamError = e;
    }
    assert(
      streamError instanceof TypeError,
      "the compress TransformStream errors on a string chunk",
    );

    console.log("\n-- Seek table entries --");
    for (const bad of [2 ** 32 + 5, 2 ** 32, -1, 1.5, NaN, Infinity, "5"]) {
      let err = null;
      try {
        zxc.writeSeekTable([100, bad]);
      } catch (e) {
        err = e;
      }
      assert(
        err instanceof RangeError,
        `writeSeekTable refuses ${String(bad)}`,
      );
    }
    assert(
      zxc.writeSeekTable([0, 0xffffffff]).length === zxc.seekTableSize(2),
      "writeSeekTable takes the whole u32 range",
    );
  }

  {
    console.log("\n-- Seekable: offsets past 4 GiB --");
    const { default: createZXC } = await import("./zxc_wasm.js");
    const zxc = await createZXC({}, ZXCModule);
    // 2^26 x 64 frames put the marked frame at exactly 2^32: decompressed
    // bytes past 4 GiB, from an archive that fits the heap.
    const frameSize = 2 ** 26;
    const plain = new Uint8Array(frameSize);
    const zeros = zxc.compress(plain, { seekable: true, level: 1 });
    const marker = new TextEncoder().encode("PAST-4GIB");
    plain.set(marker, 5);
    const marked = zxc.compress(plain, { seekable: true, level: 1 });
    const archive = new Uint8Array(zeros.length * 64 + marked.length);
    for (let i = 0; i < 64; i++) archive.set(zeros, i * zeros.length);
    archive.set(marked, zeros.length * 64);

    const s = zxc.createSeekable(archive);
    try {
      assert(
        s.decompressedSize() === 65 * frameSize,
        "65 frames, 2^32 + 2^26 bytes",
      );
      assert(
        arraysEqual(s.decompressRange(2 ** 32 + 5, marker.length), marker),
        "a range past 2^32 reads the right bytes",
      );
      const across = s.decompressRange(2 ** 32 - 2, 2 + 5 + marker.length);
      assert(
        arraysEqual(across.subarray(7), marker) &&
          across.subarray(0, 7).every((b) => b === 0),
        "a range across 2^32 reads the right bytes",
      );
      for (const bad of [2 ** 53, -1, 1.5, NaN, Infinity]) {
        let threw = false;
        try {
          s.decompressRange(bad, 1);
        } catch (_) {
          threw = true;
        }
        assert(threw, `decompressRange refuses the offset ${bad}`);
      }
      for (const [offset, length] of [
        [0, NaN],
        [0, 1.5],
        [0, -1],
        [0, Infinity],
        [0, "10"],
        [0, undefined],
        [0, 2 ** 53],
        [NaN, 1],
        [1.5, 1],
        [-1, 1],
        [2 ** 53, 1],
      ]) {
        let err = null;
        try {
          s.decompressRange(offset, length);
        } catch (e) {
          err = e;
        }
        assert(
          err instanceof RangeError,
          `decompressRange(${offset}, ${String(length)}) throws a RangeError`,
        );
      }
      assert(
        s.decompressRange(2 ** 33, 0).length === 0,
        "a zero length stays valid at any offset",
      );
      let pastEnd = false;
      try {
        s.decompressRange(2 ** 33, 1);
      } catch (e) {
        pastEnd = /SRC_TOO_SMALL/.test(e.message);
      }
      assert(
        pastEnd,
        "an in-range integer past the end is the library's error",
      );

      const small = zxc.createSeekable(zeros);
      const heapBefore = zxc._module.HEAPU8.length;
      let wild = false;
      try {
        small.decompressRange(0, 0x7ffffff0);
      } catch (e) {
        wild = /SRC_TOO_SMALL/.test(e.message);
      }
      small.free();
      assert(
        wild && zxc._module.HEAPU8.length === heapBefore,
        "a length past the end is refused before the heap grows",
      );
    } finally {
      s.free();
    }
  }

  {
    console.log("\n-- maxOutputSize --");
    const { default: createZXC } = await import("./zxc_wasm.js");
    const zxc = await createZXC({}, ZXCModule);
    const payload = new Uint8Array(1000).fill(7);
    const archive = zxc.compress(payload);

    assert(
      zxc.decompress(archive, { maxOutputSize: 1000 }).length === 1000,
      "a size equal to maxOutputSize decodes",
    );
    let refused = false;
    try {
      zxc.decompress(archive, { maxOutputSize: 999 });
    } catch (e) {
      refused = /maxOutputSize/.test(e.message);
    }
    assert(refused, "a size above maxOutputSize is refused");

    const ctx = zxc.createDecompressContext({ maxOutputSize: 999 });
    refused = false;
    try {
      ctx.decompress(archive);
    } catch (e) {
      refused = /maxOutputSize/.test(e.message);
    }
    ctx.free();
    assert(refused, "the context applies maxOutputSize to every call");

    for (const bad of [-1, 1.5, NaN, "10"]) {
      let threw = false;
      try {
        zxc.decompress(archive, { maxOutputSize: bad });
      } catch (e) {
        threw = e instanceof RangeError;
      }
      assert(threw, `maxOutputSize ${String(bad)} is refused`);
    }

    // 1.9 GB claimed from 32 KB: 8 bytes for each of its 3800 blocks looks plausible.
    const forged = forgeFooter(zxc, 1900 * 1048576, 32000);
    assert(
      zxc.getDecompressedSize(forged) === 1900 * 1048576,
      "the forged footer passes the plausibility check",
    );
    const heapBefore = zxc._module.HEAPU8.length;
    refused = false;
    try {
      zxc.decompress(forged, { maxOutputSize: 1048576 });
    } catch (e) {
      refused = /maxOutputSize/.test(e.message);
    }
    assert(
      refused && zxc._module.HEAPU8.length === heapBefore,
      "maxOutputSize refuses a forged footer without growing the heap",
    );
  }

  {
    console.log("\n-- Freed handles --");
    const { default: createZXC } = await import("./zxc_wasm.js");
    let module;
    const stageMallocs = [];
    const zxc = await createZXC({}, async (o) => {
      module = await ZXCModule(o);
      const real = module._malloc;
      module.realMalloc = real;
      module._malloc = (n) => {
        const p = real(n);
        if (n === 12) stageMallocs.push(p);
        return p;
      };
      return module;
    });
    const archive = zxc.compress(new Uint8Array(100));
    const seekArchive = zxc.compress(new Uint8Array(100), { seekable: true });

    const throwsFreed = (fn) => {
      try {
        fn();
        return false;
      } catch (e) {
        return /already freed/.test(e.message);
      }
    };

    // The descriptors of a freed stream may belong to someone else by now.
    stageMallocs.length = 0;
    const cs = zxc.createCStream();
    const [, outDesc] = stageMallocs;
    cs.free();
    let owned = 0;
    for (let i = 0; i < 64 && owned !== outDesc; i++)
      owned = module.realMalloc(12);
    assert(owned === outDesc, "the freed descriptor has a new owner");
    module.HEAPU32[owned >> 2] = 0xdeadbeef;
    assert(
      throwsFreed(() => cs.end()),
      "cstream.end after free throws",
    );
    assert(
      throwsFreed(() => cs.compress(new Uint8Array(4))),
      "cstream.compress after free throws",
    );
    assert(
      module.HEAPU32[owned >> 2] === 0xdeadbeef,
      "a freed stream leaves the new owner's bytes alone",
    );

    const ds = zxc.createDStream();
    ds.free();
    assert(
      throwsFreed(() => ds.decompress(archive)),
      "dstream.decompress after free throws",
    );
    cs.free();
    ds.free();

    const s = zxc.createSeekable(seekArchive);
    s.free();
    for (const [name, fn] of Object.entries({
      numBlocks: () => s.numBlocks(),
      decompressedSize: () => s.decompressedSize(),
      blockCompressedSize: () => s.blockCompressedSize(0),
      blockDecompressedSize: () => s.blockDecompressedSize(0),
      setDict: () => s.setDict(new Uint8Array(4)),
      setChecksum: () => s.setChecksum(true),
      decompressRange: () => s.decompressRange(0, 1),
    })) {
      assert(throwsFreed(fn), `seekable.${name} after free throws`);
    }
  }

  {
    console.log("\n-- Checksum defaults --");
    const { default: createZXC } = await import("./zxc_wasm.js");
    const zxc = await createZXC({}, ZXCModule);
    // Incompressible, so the block is stored raw: a flipped payload byte decodes
    // fine and only the checksum can object.
    const payload = new Uint8Array(64 * 1024);
    let x = 0x12345678;
    for (let i = 0; i < payload.length; i++) {
      x ^= x << 13;
      x ^= x >>> 17;
      x ^= x << 5;
      payload[i] = x & 0xff;
    }
    const flip = (archive) => {
      const bad = archive.slice();
      bad[16 + 8 + 100] ^= 0xff;
      return bad;
    };
    const concat = (chunks) => {
      const out = new Uint8Array(chunks.reduce((n, c) => n + c.length, 0));
      let at = 0;
      for (const c of chunks) {
        out.set(c, at);
        at += c.length;
      }
      return out;
    };
    const pipe = async (transform, input) => {
      const reader = new ReadableStream({
        start(c) {
          c.enqueue(input);
          c.close();
        },
      })
        .pipeThrough(transform)
        .getReader();
      const chunks = [];
      for (;;) {
        const { done, value } = await reader.read();
        if (done) return concat(chunks);
        chunks.push(value);
      }
    };

    const cctx = zxc.createCompressContext();
    const cs = zxc.createCStream();
    const pushed = concat([cs.compress(payload), cs.end()]);
    cs.free();
    const written = [
      ["compress", zxc.compress(payload)],
      ["context", cctx.compress(payload)],
      ["cstream", pushed],
      ["transform", await pipe(zxc.createCompressTransformStream(), payload)],
    ];
    cctx.free();
    for (const [name, a] of written) {
      assert(
        !zxc.getFrameInfo(a).hasChecksum,
        `${name} writes none by default`,
      );
    }

    const paths = [
      ["decompress", false, (a, o) => zxc.decompress(a, o)],
      [
        "context",
        false,
        (a, o) => {
          const d = zxc.createDecompressContext(o);
          try {
            return d.decompress(a);
          } finally {
            d.free();
          }
        },
      ],
      [
        "dstream",
        false,
        (a, o) => {
          const d = zxc.createDStream(o);
          try {
            return d.decompress(a);
          } finally {
            d.free();
          }
        },
      ],
      [
        "transform",
        false,
        (a, o) => pipe(zxc.createDecompressTransformStream(o), a),
      ],
      [
        "seekable",
        true,
        (a, o) => {
          const s = zxc.createSeekable(a);
          try {
            if (o) s.setChecksum(o.checksum);
            return s.decompressRange(0, payload.length);
          } finally {
            s.free();
          }
        },
      ],
    ];
    for (const [name, seekable, read] of paths) {
      const opts = { level: 1, seekable };
      const signed = zxc.compress(payload, { ...opts, checksum: true });
      let msg = "";
      try {
        await read(flip(signed));
      } catch (e) {
        msg = e.message;
      }
      assert(/BAD_CHECKSUM/.test(msg), `${name} rejects corruption by default`);

      const out = await read(flip(signed), { checksum: false });
      assert(
        out.length === payload.length && !arraysEqual(out, payload),
        `${name} opts out without BAD_CHECKSUM`,
      );

      const plain = await read(zxc.compress(payload, opts));
      assert(arraysEqual(plain, payload), `${name} reads an unsigned archive`);
    }

    const plainArchive = zxc.compress(payload, { level: 1 });
    for (const bad of [1, 0, "yes", "no", {}]) {
      const opts = { checksum: bad };
      const accepted = Object.entries({
        compress: () => zxc.compress(payload, opts),
        decompress: () => zxc.decompress(plainArchive, opts),
        cctx: () => zxc.createCompressContext(opts),
        dctx: () => zxc.createDecompressContext(opts),
        cstream: () => zxc.createCStream(opts),
        dstream: () => zxc.createDStream(opts),
      })
        .filter(([, fn]) => {
          try {
            fn();
            return true;
          } catch (e) {
            return !(e instanceof TypeError);
          }
        })
        .map(([k]) => k);
      assert(
        accepted.length === 0,
        `checksum: ${JSON.stringify(bad)} is refused` +
          (accepted.length ? ` -- accepted by ${accepted.join(", ")}` : ""),
      );
    }
    assert(
      !zxc.getFrameInfo(zxc.compress(payload, { checksum: null })).hasChecksum,
      "a null checksum keeps the default",
    );
  }

  {
    console.log("\n-- favorDecodeSpeed / favorEncodeSpeed --");
    const { default: createZXC } = await import("./zxc_wasm.js");
    const zxc = await createZXC({}, ZXCModule);
    const payload = new TextEncoder().encode(
      "repetitive payload for speed bias testing 1234567890 ".repeat(320),
    );
    const c1 = zxc.compress(payload, {
      level: 3,
      favorDecodeSpeed: zxc.favorDecodeSpeedDefault,
    });
    assert(
      arraysEqual(zxc.decompress(c1), payload),
      "favorDecodeSpeed round-trip",
    );

    const c2 = zxc.compress(payload, {
      level: 3,
      favorEncodeSpeed: true,
    });
    assert(
      arraysEqual(zxc.decompress(c2), payload),
      "favorEncodeSpeed round-trip",
    );

    let bothFailed = false;
    try {
      zxc.compress(payload, { favorDecodeSpeed: 25, favorEncodeSpeed: true });
    } catch (_) {
      bothFailed = true;
    }
    assert(bothFailed, "favorDecodeSpeed and favorEncodeSpeed are exclusive");

    let badBudgetFailed = false;
    try {
      zxc.compress(payload, { favorDecodeSpeed: zxc.favorDecodeSpeedMax + 1 });
    } catch (_) {
      badBudgetFailed = true;
    }
    assert(badBudgetFailed, "favorDecodeSpeed > max is rejected");

    // createCompressContext: valid speed options + exclusivity + out-of-range.
    const ctxFds = zxc.createCompressContext({
      level: 3,
      favorDecodeSpeed: zxc.favorDecodeSpeedDefault,
    });
    assert(
      arraysEqual(zxc.decompress(ctxFds.compress(payload)), payload),
      "createCompressContext favorDecodeSpeed round-trip",
    );
    ctxFds.free();

    let ctxBothFailed = false;
    try {
      zxc.createCompressContext({
        favorDecodeSpeed: 25,
        favorEncodeSpeed: true,
      });
    } catch (_) {
      ctxBothFailed = true;
    }
    assert(
      ctxBothFailed,
      "createCompressContext rejects both speed options together",
    );

    // createCStream: valid speed options + exclusivity + out-of-range.
    for (const opts of [
      { level: 3, favorDecodeSpeed: zxc.favorDecodeSpeedDefault },
      { level: 3, favorEncodeSpeed: true },
    ]) {
      const cs = zxc.createCStream(opts);
      const a = cs.compress(payload);
      const b = cs.end();
      cs.free();
      const joined = new Uint8Array(a.length + b.length);
      joined.set(a, 0);
      joined.set(b, a.length);
      assert(
        arraysEqual(zxc.decompress(joined), payload),
        "createCStream speed option round-trip",
      );
    }

    let csBothFailed = false;
    try {
      zxc.createCStream({ favorDecodeSpeed: 25, favorEncodeSpeed: true });
    } catch (_) {
      csBothFailed = true;
    }
    assert(csBothFailed, "createCStream rejects both speed options together");

    let csBadBudgetFailed = false;
    try {
      zxc.createCStream({ favorDecodeSpeed: zxc.favorDecodeSpeedMax + 1 });
    } catch (_) {
      csBadBudgetFailed = true;
    }
    assert(csBadBudgetFailed, "createCStream rejects favorDecodeSpeed > max");

    // createCompressTransformStream: valid speed options + exclusivity + out-of-range.
    for (const opts of [
      { level: 3, favorDecodeSpeed: zxc.favorDecodeSpeedDefault },
      { level: 3, favorEncodeSpeed: true },
    ]) {
      const src = new ReadableStream({
        start(c) {
          c.enqueue(payload);
          c.close();
        },
      });
      const reader = src
        .pipeThrough(zxc.createCompressTransformStream(opts))
        .getReader();
      const chunks = [];
      let total = 0;
      for (;;) {
        const { value, done } = await reader.read();
        if (done) break;
        chunks.push(value);
        total += value.length;
      }
      const joined = new Uint8Array(total);
      let off = 0;
      for (const ch of chunks) {
        joined.set(ch, off);
        off += ch.length;
      }
      assert(
        arraysEqual(zxc.decompress(joined), payload),
        "createCompressTransformStream speed option round-trip",
      );
    }

    let tsBothFailed = false;
    try {
      zxc.createCompressTransformStream({
        favorDecodeSpeed: 25,
        favorEncodeSpeed: true,
      });
    } catch (_) {
      tsBothFailed = true;
    }
    assert(
      tsBothFailed,
      "createCompressTransformStream rejects both speed options together",
    );

    let tsBadBudgetFailed = false;
    try {
      zxc.createCompressTransformStream({
        favorDecodeSpeed: zxc.favorDecodeSpeedMax + 1,
      });
    } catch (_) {
      tsBadBudgetFailed = true;
    }
    assert(
      tsBadBudgetFailed,
      "createCompressTransformStream rejects favorDecodeSpeed > max",
    );

    // estimateCctxMemory
    assert(
      zxc.estimateCctxMemory(0, 3, 0) === 0,
      "estimateCctxMemory(0) returns 0",
    );
    assert(
      zxc.estimateCctxMemory(-1, 3, 0) === 0,
      "estimateCctxMemory(-1) returns 0",
    );
    assert(
      zxc.estimateCctxMemory(4096, 3, -1) === 0,
      "estimateCctxMemory negative dict returns 0",
    );
    assert(
      zxc.estimateCctxMemory(4096, 3, 1 << 16) === 0,
      "estimateCctxMemory oversized dict returns 0",
    );
    assert(
      zxc.estimateCctxMemory(4096, 8, 0) === 0,
      "estimateCctxMemory invalid level returns 0",
    );
    assert(
      zxc.estimateCctxMemory(4096, 2 ** 32 + 3, 0) === 0,
      "estimateCctxMemory wrapped positive level returns 0",
    );
    assert(
      zxc.estimateCctxMemory(4096, -(2 ** 32) + 3, 0) === 0,
      "estimateCctxMemory wrapped negative level returns 0",
    );
    assert(
      zxc.estimateCctxMemory(0.5, 3, 0) === 0,
      "estimateCctxMemory fractional srcSize returns 0",
    );
    assert(
      zxc.estimateCctxMemory(4096, 3, -0.5) === 0,
      "estimateCctxMemory negative fractional dictSize returns 0",
    );
    assert(
      zxc.estimateCctxMemory(4096, 3, 0.5) === 0,
      "estimateCctxMemory fractional dictSize returns 0",
    );
    const smallEst = zxc.estimateCctxMemory(4096, 3, 0);
    const floorEst = zxc.estimateCctxMemory(512 * 1024, 3, 0);
    assert(smallEst > 0, "estimateCctxMemory(4096) > 0");
    assert(
      zxc.estimateCctxMemory(4096) === smallEst,
      "estimateCctxMemory preserves default level",
    );
    assert(
      smallEst === floorEst,
      "estimateCctxMemory raises non-zero srcSize to 512 KiB floor",
    );
    assert(
      zxc.estimateCctxMemory(4096, 3, 16384) > smallEst + 16384,
      "estimateCctxMemory accounts for dictionary size",
    );
  }

  {
    console.log("\n-- Package metadata --");
    const { execSync } = await import("node:child_process");
    const out = execSync("npm pack --dry-run --json --ignore-scripts=false", {
      cwd: __dirname,
      encoding: "utf8",
      stdio: ["ignore", "pipe", "ignore"],
    });
    const files = JSON.parse(out.slice(out.indexOf("[")))[0].files.map(
      (f) => f.path,
    );
    assert(files.includes("LICENSE"), "the tarball carries a LICENSE");
    assert(
      files.includes("THIRD_PARTY_NOTICES"),
      "the tarball carries the third-party notices",
    );
  }

  // --- Summary ---
  console.log(`\n${"=".repeat(40)}`);
  console.log(`Results: ${passed} passed, ${failed} failed`);
  process.exit(failed > 0 ? 1 : 0);
}

main().catch((err) => {
  console.error("Fatal error:", err);
  process.exit(1);
});
