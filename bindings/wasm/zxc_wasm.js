// SPDX-License-Identifier: BSD-3-Clause
/**
 * ZXC WebAssembly Wrapper
 *
 * High-level JavaScript API for ZXC compression/decompression via WASM.
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */

/**
 * Returns true if `buf` starts with the ZXC file magic word
 * (little-endian 0x9CB02EF5).
 *
 * Side-effect free, synchronous, does not require WASM initialisation —
 * suitable for content-type sniffing in fetch/Service Worker pipelines and
 * for OCI media-type negotiation.
 *
 * @param {Uint8Array | ArrayBuffer | null | undefined} buf
 * @returns {boolean}
 */
export function detectZxc(buf) {
  if (!buf) return false;
  const view = buf instanceof ArrayBuffer ? new Uint8Array(buf) : buf;
  if (!view || view.length < 4) return false;
  return (
    view[0] === 0xf5 && view[1] === 0x2e && view[2] === 0xb0 && view[3] === 0x9c
  );
}

/**
 * Initialise the ZXC WASM module and return an ergonomic API object.
 *
 * @param {object} [moduleOverrides] - Optional Emscripten module overrides
 *        (e.g. { locateFile: ... } for custom .wasm path resolution).
 * @param {Function} [factory] - Optional Emscripten module factory. If
 *        omitted, the default sibling `./zxc.js` is dynamically imported.
 * @returns {Promise<ZXC>} Resolved API object.
 */
export default async function createZXC(moduleOverrides, factory) {
  let ZXCModule = factory;
  if (!ZXCModule) {
    ZXCModule = (await import("./zxc.js")).default;
    if (typeof ZXCModule !== "function") {
      try {
        const { createRequire } = await import("node:module");
        ZXCModule = createRequire(import.meta.url)("./zxc.js");
      } catch (_) {
        throw new Error(
          "ZXC: could not load ./zxc.js as a module factory; " +
            "pass the Emscripten factory explicitly: createZXC({}, factory)",
        );
      }
    }
  }
  const Module = await ZXCModule(moduleOverrides || {});

  // --- Wrap C functions via cwrap ------------------------------------------
  // The one-shot zxc_compress / zxc_decompress are exported too, but every
  // option object of this wrapper goes through a configured context: see the
  // "Context parameters" section below.
  const _compress_bound = Module.cwrap("zxc_compress_bound", "number", [
    "number",
  ]);
  const _estimate_cctx_memory = Module.cwrap(
    "zxc_estimate_cctx_memory",
    "number",
    ["number", "number", "number"],
  );
  const _get_decompressed_size = Module.cwrap(
    "zxc_get_decompressed_size",
    "number",
    ["number", "number"],
  );
  const _get_frame_info = Module.cwrap("zxc_get_frame_info", "number", [
    "number",
    "number",
    "number",
    "number",
  ]);

  // Contexts carry every parameter (zxc_opts.h): the option objects of the
  // public API are translated into setter calls on a context. The value of
  // zxc_cctx_set_param / zxc_dctx_set_param is an int64_t, which cwrap cannot
  // pass without -sWASM_BIGINT=1: the zxcw_* shims in wasm_entry.c take an
  // i32, enough for every parameter (level, block size, threads, flags).
  const _create_cctx = Module.cwrap("zxc_create_cctx", "number", []);
  const _free_cctx = Module.cwrap("zxc_free_cctx", "void", ["number"]);
  const _cctx_set_param = Module.cwrap("zxcw_cctx_set_param", "number", [
    "number",
    "number",
    "number",
  ]);
  const _cctx_set_dict = Module.cwrap("zxc_cctx_set_dict", "number", [
    "number",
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
  const _dctx_set_dict = Module.cwrap("zxc_dctx_set_dict", "number", [
    "number",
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

  // Push streaming API
  const _cstream_create = Module.cwrap("zxc_cstream_create", "number", [
    "number",
  ]);
  const _cstream_free = Module.cwrap("zxc_cstream_free", "void", ["number"]);
  const _cstream_compress = Module.cwrap("zxc_cstream_compress", "number", [
    "number",
    "number",
    "number",
  ]);
  const _cstream_end = Module.cwrap("zxc_cstream_end", "number", [
    "number",
    "number",
  ]);
  const _cstream_in_size = Module.cwrap("zxc_cstream_in_size", "number", [
    "number",
  ]);
  const _cstream_out_size = Module.cwrap("zxc_cstream_out_size", "number", [
    "number",
  ]);

  const _dstream_create = Module.cwrap("zxc_dstream_create", "number", [
    "number",
  ]);
  const _dstream_free = Module.cwrap("zxc_dstream_free", "void", ["number"]);
  const _dstream_decompress = Module.cwrap("zxc_dstream_decompress", "number", [
    "number",
    "number",
    "number",
  ]);
  const _dstream_finished = Module.cwrap("zxc_dstream_finished", "number", [
    "number",
  ]);
  const _dstream_in_size = Module.cwrap("zxc_dstream_in_size", "number", [
    "number",
  ]);
  const _dstream_out_size = Module.cwrap("zxc_dstream_out_size", "number", [
    "number",
  ]);

  // Seekable API (random-access decompression, single-threaded)
  const _seekable_open = Module.cwrap("zxc_seekable_open", "number", [
    "number",
    "number",
  ]);
  const _seekable_free = Module.cwrap("zxc_seekable_free", "void", ["number"]);
  const _seekable_decompressed_size = Module.cwrap(
    "zxc_seekable_get_decompressed_size",
    "number",
    ["number"],
  );
  // Use the i32 shims from wasm_entry.c: cwrap cannot carry a uint64_t without
  // -sWASM_BIGINT=1. Block counts fit 32 bits, since the archive itself fits the
  // heap; the range offset addresses decompressed bytes and goes in two words.
  const _seekable_num_blocks = Module.cwrap(
    "zxcw_seekable_get_num_blocks",
    "number",
    ["number"],
  );
  const _seekable_block_comp_size = Module.cwrap(
    "zxcw_seekable_get_block_comp_size",
    "number",
    ["number", "number"],
  );
  const _seekable_block_decomp_size = Module.cwrap(
    "zxcw_seekable_get_block_decomp_size",
    "number",
    ["number", "number"],
  );
  const _seekable_decompress_range = Module.cwrap(
    "zxcw_seekable_decompress_range",
    "number",
    ["number", "number", "number", "number", "number", "number"],
  );
  const _seek_table_size = Module.cwrap("zxcw_seek_table_size", "number", [
    "number",
  ]);
  const _write_seek_table = Module.cwrap("zxcw_write_seek_table", "number", [
    "number",
    "number",
    "number",
    "number",
  ]);
  const _seekable_set_dict = Module.cwrap("zxc_seekable_set_dict", "number", [
    "number",
    "number",
    "number",
    "number",
  ]);
  const _seekable_set_checksum = Module.cwrap(
    "zxc_seekable_set_checksum",
    "number",
    ["number", "number"],
  );

  // Dictionary API. zxc_dict_train_content / zxc_dict_save / zxc_dict_load return
  // int64_t; on wasm32 cwrap('number') reads the low 32 bits, which is
  // sufficient since results are bounded by ZXC_DICT_SIZE_MAX (65535) and
  // pointers are 32-bit.
  const _train_dict = Module.cwrap("zxc_dict_train_content", "number", [
    "number",
    "number",
    "number",
    "number",
    "number",
  ]);
  const _dict_id = Module.cwrap("zxc_dict_compute_id", "number", [
    "number",
    "number",
    "number",
  ]);
  const _get_dict_id = Module.cwrap("zxc_get_dict_id", "number", [
    "number",
    "number",
  ]);
  const _requires_dict = Module.cwrap("zxc_requires_dict", "number", [
    "number",
    "number",
  ]);
  const _dict_get_id = Module.cwrap("zxc_dict_read_id", "number", [
    "number",
    "number",
  ]);
  const _dict_save = Module.cwrap("zxc_dict_save", "number", [
    "number",
    "number",
    "number",
    "number",
    "number",
  ]);
  const _train_dict_huf = Module.cwrap("zxc_dict_train_huf", "number", [
    "number",
    "number",
    "number",
    "number",
    "number",
    "number",
  ]);
  const _dict_huf = Module.cwrap("zxc_dict_huf", "number", [
    "number",
    "number",
  ]);
  const _dict_save_bound = Module.cwrap("zxc_dict_save_bound", "number", [
    "number",
  ]);
  const _dict_load = Module.cwrap("zxc_dict_load", "number", [
    "number",
    "number",
    "number",
    "number",
    "number",
    "number",
  ]);
  const _dict_train = Module.cwrap("zxc_dict_train", "number", [
    "number",
    "number",
    "number",
    "number",
    "number",
  ]);

  const ZXC_DICT_SIZE_MAX = 65535;
  const ZXC_HUF_TABLE_SIZE = 128;

  const _version_string = Module.cwrap("zxc_version_string", "string", []);
  const _version_codename = Module.cwrap("zxc_version_codename", "string", []);
  const _error_name = Module.cwrap("zxc_error_name", "string", ["number"]);
  const _min_level = Module.cwrap("zxc_min_level", "number", []);
  const _max_level = Module.cwrap("zxc_max_level", "number", []);
  const _default_level = Module.cwrap("zxc_default_level", "number", []);

  const _malloc = Module._malloc;
  const _free = Module._free;

  /**
   * Allocate `size` bytes on the WASM heap or throw.
   *
   * Built with ALLOW_MEMORY_GROWTH, malloc returns 0 on exhaustion instead
   * of aborting; copying input to that pointer would overwrite the bottom
   * of linear memory. Sizes past the 2 GB wasm32 heap are refused up front,
   * since malloc takes a uint32 and would wrap them to a small request.
   * @param {number} size
   * @returns {number} Non-zero pointer (caller must free).
   */
  function _alloc(size) {
    if (size > 0x7fffffff) {
      throw new Error(
        `ZXC: allocation of ${size} bytes exceeds wasm32 addressable memory`,
      );
    }
    const ptr = _malloc(size || 1);
    if (!ptr) {
      throw new Error(`ZXC: out of WASM memory allocating ${size} bytes`);
    }
    return ptr;
  }

  /**
   * The bytes of `data` as a Uint8Array, or a TypeError. `HEAPU8.set` would take
   * anything array-like, silently wrapping elements to bytes.
   */
  function _bytes(data, what = "data") {
    if (data instanceof Uint8Array) return data;
    if (data instanceof ArrayBuffer) return new Uint8Array(data);
    if (ArrayBuffer.isView(data)) {
      return new Uint8Array(data.buffer, data.byteOffset, data.byteLength);
    }
    throw new TypeError(
      `ZXC: ${what} must be a Uint8Array, ArrayBuffer or ArrayBufferView`,
    );
  }

  const _getTempRet0 =
    typeof Module.getTempRet0 === "function" ? Module.getTempRet0 : null;
  function _u64(low) {
    const lo = low >>> 0;
    const hi = _getTempRet0 ? _getTempRet0() >>> 0 : 0;
    return hi * 0x100000000 + lo;
  }

  // --- Struct layouts ------------------------------------------------------
  // zxc_frame_info_t:
  //   u64 decompressed_size (0) | u64 compressed_size (8) | u64 digest (16)
  //   size_t block_size (24) | u32 dict_id (28)
  //   u8 format_version (32) | u8 has_checksum (33) | u8 has_seek_table (34)
  // Total: 40 bytes in WASM32 (8-byte alignment)
  const FRAME_INFO_SIZE = 40;

  // Layout guard: the offsets above are hand-mirrored from zxc_buffer.h. The
  // library exports its compiled sizeof(); a mismatch means the C struct
  // changed without this file being updated -- fail loudly at load time
  // instead of silently reading fields at wrong offsets.
  {
    const _finfo_size = Module.cwrap("zxc_frame_info_size", "number", []);
    const fSize = _finfo_size();
    if (fSize !== FRAME_INFO_SIZE) {
      throw new Error(
        `ZXC: struct layout drift detected -- zxc_frame_info_t is ${fSize} ` +
          `bytes (wrapper assumes ${FRAME_INFO_SIZE}). ` +
          `Update the struct layout section of zxc_wasm.js.`,
      );
    }
  }

  // zxc_inbuf_t / zxc_outbuf_t (WASM32 layout):
  //   ptr src/dst (4) | size_t size (4) | size_t pos (4)
  // Total: 12 bytes in WASM32
  const IO_BUF_SIZE = 12;

  // --- Context parameters --------------------------------------------------
  // Identifiers from zxc_opts.h; stable by contract (new ones are appended).
  const ZXC_C_LEVEL = 1;
  const ZXC_C_CHECKSUM = 4;
  const ZXC_C_SEEKABLE = 5;
  const ZXC_C_FAVOR_DECODE_SPEED = 6;
  const ZXC_C_FAVOR_ENCODE_SPEED = 7;
  const ZXC_D_CHECKSUM = 2;
  const ZXC_FAVOR_DECODE_SPEED_DEFAULT = 25;
  const ZXC_FAVOR_DECODE_SPEED_MAX = 100;
  const ZXC_ERROR_SRC_TOO_SMALL = -3;
  const ZXC_ERROR_BAD_LEVEL = -18;
  const ZXC_ERROR_BAD_PARAM = -20;

  /** Throw a descriptive error when a context setter returns a code. */
  function _checkParam(r, what) {
    if (r < 0) {
      throw new Error(`ZXC ${what} error: ${_error_name(r)} (${r})`);
    }
  }

  /** `opts.checksum`, or `absent` when not given; a non-boolean is refused. */
  function _readChecksum(opts, absent) {
    const checksum = opts == null ? null : opts.checksum;
    if (checksum == null) return absent;
    if (typeof checksum !== "boolean") {
      throw new TypeError("ZXC: checksum must be a boolean");
    }
    return checksum;
  }

  /**
   * Accept a {@link Dictionary} or raw `(dict, dictHuf)` pieces in options.
   * @returns {{dict: Uint8Array|null, dictHuf: Uint8Array|null}}
   */
  function _splitDictOption(opts) {
    const d = (opts && opts.dict) || null;
    const fromObject = d instanceof Dictionary;
    const rawHuf = fromObject ? d.huf : (opts && opts.dictHuf) || null;
    const dictHuf = rawHuf && _bytes(rawHuf, "dictHuf");
    // Both branches: a Dictionary's huf is public and mutable, and the copy
    // writes its length into a 128-byte allocation.
    if (dictHuf && dictHuf.length !== ZXC_HUF_TABLE_SIZE) {
      throw new Error("ZXC: dictHuf must be exactly 128 bytes");
    }
    return { dict: d && _bytes(fromObject ? d.content : d, "dict"), dictHuf };
  }

  /**
   * Stage a dictionary in WASM memory for the time of a setter call: the
   * context keeps its own copy.
   *
   * @param {{dict: Uint8Array|null, dictHuf: Uint8Array|null}} split
   * @param {Function} setDict - (dictPtr, dictSize, dictHufPtr) -> int.
   */
  function _attachDict(split, setDict) {
    const { dict, dictHuf } = split;
    if (!dict || dict.length === 0) return;
    let dictPtr = 0;
    let dictHufPtr = 0;
    try {
      dictPtr = _alloc(dict.length);
      Module.HEAPU8.set(dict, dictPtr);
      // A table only travels with a dictionary, as the C side reads it.
      if (dictHuf) {
        dictHufPtr = _alloc(ZXC_HUF_TABLE_SIZE);
        Module.HEAPU8.set(dictHuf, dictHufPtr);
      }
      _checkParam(setDict(dictPtr, dict.length, dictHufPtr), "set_dict");
    } finally {
      if (dictPtr) _free(dictPtr);
      if (dictHufPtr) _free(dictHufPtr);
    }
  }

  /**
   * Create a compression context configured from an option object
   * ({level, checksum, seekable, dict, dictHuf}).
   *
   * Every parameter not given keeps the library default (0 restores it).
   * A value the library refuses (level out of range, ...) throws with
   * its error name.
   *
   * @returns {{cctx: number, release: Function}} `release()` frees the
   *   context.
   */
  /**
   * An absent (undefined or null) level selects the default; anything but an
   * integer (2.5, NaN, 2 ** 32 + 3, "3") is refused rather than truncated by
   * the i32 shim.
   */
  function _readLevel(opts) {
    const level = opts == null ? null : opts.level;
    if (level == null) return 0;
    if (!Number.isInteger(level) || Math.abs(level) > 0x7fffffff) {
      _checkParam(ZXC_ERROR_BAD_LEVEL, "set_param");
    }
    return level;
  }

  function _readFavorDecodeSpeed(opts) {
    const v = opts == null ? null : opts.favorDecodeSpeed;
    if (v == null) return 0;
    if (!Number.isInteger(v) || Math.abs(v) > 0x7fffffff) {
      _checkParam(ZXC_ERROR_BAD_PARAM, "set_param");
    }
    return v;
  }

  function _readFavorEncodeSpeed(opts) {
    const v = opts == null ? null : opts.favorEncodeSpeed;
    if (v == null) return false;
    if (typeof v !== "boolean") {
      throw new TypeError("ZXC: favorEncodeSpeed must be a boolean");
    }
    return v;
  }

  function _createCctx(opts) {
    // Validated before anything is allocated, so a rejected option leaks nothing.
    const split = _splitDictOption(opts);
    const level = _readLevel(opts);
    const checksum = _readChecksum(opts, false);
    const seekable = (opts && opts.seekable) || false;
    const favorDecodeSpeed = _readFavorDecodeSpeed(opts);
    const favorEncodeSpeed = _readFavorEncodeSpeed(opts);

    const cctx = _create_cctx();
    if (cctx === 0) {
      throw new Error("ZXC: failed to create compression context");
    }
    try {
      if (level) {
        _checkParam(_cctx_set_param(cctx, ZXC_C_LEVEL, level), "set_param");
      }
      if (checksum) {
        _checkParam(_cctx_set_param(cctx, ZXC_C_CHECKSUM, 1), "set_param");
      }
      if (seekable) {
        _checkParam(_cctx_set_param(cctx, ZXC_C_SEEKABLE, 1), "set_param");
      }
      if (favorDecodeSpeed) {
        _checkParam(
          _cctx_set_param(cctx, ZXC_C_FAVOR_DECODE_SPEED, favorDecodeSpeed),
          "set_param",
        );
      }
      if (favorEncodeSpeed) {
        _checkParam(
          _cctx_set_param(cctx, ZXC_C_FAVOR_ENCODE_SPEED, 1),
          "set_param",
        );
      }
      _attachDict(split, (d, n, h) => _cctx_set_dict(cctx, d, n, h));
    } catch (e) {
      _free_cctx(cctx);
      throw e;
    }
    return { cctx, release: () => _free_cctx(cctx) };
  }

  /**
   * Create a decompression context configured from an option object
   * ({checksum, dict, dictHuf}).
   *
   * @returns {{dctx: number, release: Function}} `release()` frees the
   *   context.
   */
  function _createDctx(opts) {
    const split = _splitDictOption(opts);
    const checksum = _readChecksum(opts, true);

    const dctx = _create_dctx();
    if (dctx === 0) {
      throw new Error("ZXC: failed to create decompression context");
    }
    try {
      if (checksum) {
        _checkParam(_dctx_set_param(dctx, ZXC_D_CHECKSUM, 1), "set_param");
      }
      _attachDict(split, (d, n, h) => _dctx_set_dict(dctx, d, n, h));
    } catch (e) {
      _free_dctx(dctx);
      throw e;
    }
    return { dctx, release: () => _free_dctx(dctx) };
  }

  /** `opts.maxOutputSize`, or Infinity when absent. */
  function _readMaxOutput(opts) {
    const max = opts == null ? null : opts.maxOutputSize;
    if (max == null) return Infinity;
    if (!Number.isSafeInteger(max) || max < 0) {
      throw new RangeError(
        "ZXC: maxOutputSize must be an integer in [0, 2^53)",
      );
    }
    return max;
  }

  /**
   * The size the footers declare, refused before it is allocated: linear memory
   * never shrinks, so even a forged size that fails to decode stays paid for.
   */
  function _declaredSize(srcPtr, srcLen, maxOutput) {
    const size = _u64(_get_decompressed_size(srcPtr, srcLen));
    if (size > 0x7fffffff) {
      // A wasm32 heap cannot address it; name the real cause rather
      // than a generic allocation failure.
      throw new Error(
        `ZXC: decompressed size (${size} bytes) exceeds wasm32 addressable memory`,
      );
    }
    if (size > maxOutput) {
      throw new Error(
        `ZXC: decompressed size (${size} bytes) exceeds maxOutputSize (${maxOutput})`,
      );
    }
    return size;
  }

  // --- Public API ----------------------------------------------------------

  /**
   * Compress a Uint8Array.
   *
   * @param {Uint8Array} data - Input data to compress.
   * @param {object} [opts] - Options.
   * @param {number} [opts.level=3] - Compression level (1-7).
   * @param {boolean} [opts.checksum=false] - Write checksums.
   * @param {boolean} [opts.seekable=false] - Append seek table for random-access.
   * @param {Dictionary|Uint8Array} [opts.dict] - A {@link Dictionary}, or raw
   *   pre-trained dictionary content.
   * @param {Uint8Array} [opts.dictHuf] - Shared literal Huffman table
   *   (128 bytes, from {@link trainDictHuf} or {@link dictHuf}); ignored
   *   without `opts.dict`, redundant with a {@link Dictionary}.
   * @param {number} [opts.favorDecodeSpeed=0] - Block growth budget in percent
   *   (1-100; 0 disables) to favor decode speed over size at levels 3-7.
   *   Exclusive with `opts.favorEncodeSpeed`.
   * @param {boolean} [opts.favorEncodeSpeed=false] - Favor encode speed over
   *   size at levels 3-7. Exclusive with `opts.favorDecodeSpeed`.
   * @returns {Uint8Array} Compressed data.
   * @throws {Error} On compression failure, or on a level outside 1-7
   *   (`ZXC_ERROR_BAD_LEVEL`: the context parameters are not clamped).
   */
  function compress(data, opts) {
    data = _bytes(data);
    const bound = _compress_bound(data.length);
    if (bound === 0) throw new Error("ZXC: compress_bound returned 0");

    // The options become parameters of a context that lives for this call.
    const { cctx, release } = _createCctx(opts);
    let srcPtr = 0;
    let dstPtr = 0;

    try {
      srcPtr = _alloc(data.length);
      dstPtr = _alloc(bound);
      Module.HEAPU8.set(data, srcPtr);
      const result = _compress_cctx(cctx, srcPtr, data.length, dstPtr, bound);
      if (result < 0) {
        throw new Error(
          `ZXC compress error: ${_error_name(result)} (${result})`,
        );
      }
      return new Uint8Array(Module.HEAPU8.buffer, dstPtr, result).slice();
    } finally {
      if (srcPtr) _free(srcPtr);
      if (dstPtr) _free(dstPtr);
      release();
    }
  }

  /**
   * Decompress a Uint8Array.
   *
   * @param {Uint8Array} data - Compressed data.
   * @param {object} [opts] - Options.
   * @param {boolean} [opts.checksum=true] - Verify the checksums the archive
   *   carries.
   * @param {Dictionary|Uint8Array} [opts.dict] - A {@link Dictionary}, or raw
   *   pre-trained dictionary content.
   * @param {Uint8Array} [opts.dictHuf] - Shared literal Huffman table
   *   (128 bytes) when the archive was compressed with one; redundant with a
   *   {@link Dictionary}.
   * @param {number} [opts.maxOutputSize] - Refuse an archive declaring more
   *   decompressed bytes, before allocating. No limit by default.
   * @returns {Uint8Array} Decompressed data.
   * @throws {Error} On decompression failure.
   */
  function decompress(data, opts) {
    data = _bytes(data);
    const maxOutput = _readMaxOutput(opts);
    // The options become parameters of a context that lives for this call.
    const { dctx, release } = _createDctx(opts);

    let srcPtr = 0;
    let dstPtr = 0;

    try {
      srcPtr = _alloc(data.length);
      Module.HEAPU8.set(data, srcPtr);

      const origSize = _declaredSize(srcPtr, data.length, maxOutput);
      dstPtr = _alloc(origSize);

      const result = _decompress_dctx(
        dctx,
        srcPtr,
        data.length,
        dstPtr,
        origSize,
      );
      if (result < 0) {
        throw new Error(
          `ZXC decompress error: ${_error_name(result)} (${result})`,
        );
      }
      return new Uint8Array(Module.HEAPU8.buffer, dstPtr, result).slice();
    } finally {
      if (srcPtr) _free(srcPtr);
      if (dstPtr) _free(dstPtr);
      release();
    }
  }

  /**
   * Returns the maximum compressed output size for a given input size.
   * @param {number} inputSize
   * @returns {number}
   */
  function compressBound(inputSize) {
    return _compress_bound(inputSize);
  }

  /**
   * Estimates peak memory of a compression context compressing blocks of up to
   * `srcSize` bytes at `level`, with a dictionary of `dictSize` bytes (0 for
   * none).
   *
   * Non-zero `srcSize` is raised to the 512 KiB default block size carved by
   * a compression context. Returns 0 if `srcSize` is not positive or too large,
   * `level` is outside 1-7, or `dictSize` is negative or too large.
   *
   * @param {number} srcSize - Maximum block size in bytes.
   * @param {number} [level=3] - Compression level (1-7).
   * @param {number} [dictSize=0] - Dictionary size in bytes (0 for none).
   * @returns {number} Estimated peak memory in bytes, or 0 on invalid arguments.
   */
  function estimateCctxMemory(srcSize, level = _default_level(), dictSize = 0) {
    if (
      typeof srcSize !== "number" ||
      typeof level !== "number" ||
      typeof dictSize !== "number" ||
      !Number.isInteger(srcSize) ||
      !Number.isInteger(level) ||
      !Number.isInteger(dictSize) ||
      srcSize <= 0 ||
      level < _min_level() ||
      level > _max_level() ||
      dictSize < 0 ||
      srcSize > 0xffffffff ||
      dictSize > 0xffffffff
    ) {
      return 0;
    }
    const sz = srcSize < 512 * 1024 ? 512 * 1024 : srcSize;
    return _estimate_cctx_memory(sz, level, dictSize) >>> 0;
  }

  /**
   * Reads the decompressed size from a compressed buffer without decompressing,
   * summed over concatenated archives.
   * @param {Uint8Array} data - Compressed data.
   * @returns {number} Original uncompressed size, or 0 if invalid.
   */
  function getDecompressedSize(data) {
    data = _bytes(data);
    const ptr = _alloc(data.length);
    try {
      Module.HEAPU8.set(data, ptr);
      return _u64(_get_decompressed_size(ptr, data.length));
    } finally {
      _free(ptr);
    }
  }

  /**
   * Reads a frame's header and footer, without decoding. The frame must span
   * all of `data`: concatenated archives throw, getDecompressedSize gives their
   * total.
   * @param {Uint8Array} data - Compressed data.
   * @returns {{decompressedSize: number, compressedSize: number, digest: bigint,
   *   blockSize: number, dictId: number, formatVersion: number,
   *   hasChecksum: boolean, hasSeekTable: boolean}} `digest` is 0n without checksums.
   * @throws {Error} On an invalid frame.
   */
  function getFrameInfo(data) {
    data = _bytes(data);
    const src = _alloc(data.length);
    const out = _alloc(FRAME_INFO_SIZE);
    try {
      Module.HEAPU8.set(data, src);
      const rc = _get_frame_info(src, data.length, out, FRAME_INFO_SIZE);
      if (rc < 0) {
        throw new Error(`ZXC frame info error: ${_error_name(rc)} (${rc})`);
      }
      const w = out >> 2;
      const u32 = Module.HEAPU32;
      return {
        decompressedSize: u32[w + 1] * 0x100000000 + u32[w],
        compressedSize: u32[w + 3] * 0x100000000 + u32[w + 2],
        digest: (BigInt(u32[w + 5]) << 32n) | BigInt(u32[w + 4]),
        blockSize: u32[w + 6],
        dictId: u32[w + 7],
        formatVersion: Module.HEAPU8[out + 32],
        hasChecksum: Module.HEAPU8[out + 33] !== 0,
        hasSeekTable: Module.HEAPU8[out + 34] !== 0,
      };
    } finally {
      _free(out);
      _free(src);
    }
  }

  /**
   * Create a reusable compression context for high-frequency usage.
   * Call .free() when done to release WASM memory.
   *
   * @param {object} [opts] - Default options.
   * @param {number} [opts.level=3] - Default compression level.
   * @param {boolean} [opts.checksum=false] - Default checksum setting.
   * @param {boolean} [opts.seekable=false] - Append a seek table to every archive.
   * @param {Dictionary|Uint8Array} [opts.dict] - Dictionary used by every
   *   compress() call; the decoder must be given the same one.
   * @param {Uint8Array} [opts.dictHuf] - Shared literal Huffman table.
   * @param {number} [opts.favorDecodeSpeed=0] - Block growth budget in percent
   *   (1-100; 0 disables) to favor decode speed over size at levels 3-7.
   *   Exclusive with `opts.favorEncodeSpeed`.
   * @param {boolean} [opts.favorEncodeSpeed=false] - Favor encode speed over
   *   size at levels 3-7. Exclusive with `opts.favorDecodeSpeed`.
   * @returns {{ compress: Function, free: Function }}
   */
  function createCompressContext(opts) {
    // The parameters and the dictionary copies live as long as the context.
    let { cctx, release } = _createCctx(opts);

    return {
      /**
       * Compress data using this reusable context.
       * @param {Uint8Array} data
       * @returns {Uint8Array}
       */
      compress(data) {
        if (!cctx) throw new Error("ZXC: compression context already freed");
        data = _bytes(data);
        const bound = _compress_bound(data.length);
        let srcPtr = 0;
        let dstPtr = 0;
        try {
          srcPtr = _alloc(data.length);
          dstPtr = _alloc(bound);
          Module.HEAPU8.set(data, srcPtr);
          const result = _compress_cctx(
            cctx,
            srcPtr,
            data.length,
            dstPtr,
            bound,
          );
          if (result < 0) {
            throw new Error(
              `ZXC cctx compress error: ${_error_name(result)} (${result})`,
            );
          }
          return new Uint8Array(Module.HEAPU8.buffer, dstPtr, result).slice();
        } finally {
          if (srcPtr) _free(srcPtr);
          if (dstPtr) _free(dstPtr);
        }
      },
      /** Free the context and release WASM memory. Idempotent. */
      free() {
        if (!cctx) return;
        cctx = 0;
        release();
      },
    };
  }

  /**
   * Create a reusable decompression context for high-frequency usage.
   * Call .free() when done to release WASM memory.
   *
   * @param {object} [opts] - Options applied to every decompress() call.
   * @param {boolean} [opts.checksum=true] - Verify checksums when present.
   * @param {Dictionary|Uint8Array} [opts.dict] - Dictionary the archives
   *   were compressed with.
   * @param {Uint8Array} [opts.dictHuf] - Shared literal Huffman table.
   * @param {number} [opts.maxOutputSize] - As in {@link decompress}.
   * @returns {{ decompress: Function, free: Function }}
   */
  function createDecompressContext(opts) {
    const maxOutput = _readMaxOutput(opts);
    // The parameters and the dictionary copies live as long as the context.
    let { dctx, release } = _createDctx(opts);

    return {
      /**
       * Decompress data using this reusable context.
       * @param {Uint8Array} data
       * @returns {Uint8Array}
       */
      decompress(data) {
        if (!dctx) throw new Error("ZXC: decompression context already freed");
        data = _bytes(data);
        let srcPtr = 0;
        let dstPtr = 0;
        try {
          srcPtr = _alloc(data.length);
          Module.HEAPU8.set(data, srcPtr);
          const origSize = _declaredSize(srcPtr, data.length, maxOutput);
          dstPtr = _alloc(origSize);
          const result = _decompress_dctx(
            dctx,
            srcPtr,
            data.length,
            dstPtr,
            origSize,
          );
          if (result < 0) {
            throw new Error(
              `ZXC dctx decompress error: ${_error_name(result)} (${result})`,
            );
          }
          return new Uint8Array(Module.HEAPU8.buffer, dstPtr, result).slice();
        } finally {
          if (srcPtr) _free(srcPtr);
          if (dstPtr) _free(dstPtr);
        }
      },
      /** Free the context and release WASM memory. Idempotent. */
      free() {
        if (!dctx) return;
        dctx = 0;
        release();
      },
    };
  }

  // --- Push streaming helpers ----------------------------------------------

  /** Write a zxc_inbuf_t at `bufPtr` pointing to `srcPtr` (size bytes, pos=0). */
  function _writeInbuf(bufPtr, srcPtr, size) {
    Module.HEAP32[(bufPtr >> 2) + 0] = srcPtr;
    Module.HEAPU32[(bufPtr >> 2) + 1] = size;
    Module.HEAPU32[(bufPtr >> 2) + 2] = 0;
  }
  /** Write a zxc_outbuf_t at `bufPtr` pointing to `dstPtr` (size bytes, pos=0). */
  function _writeOutbuf(bufPtr, dstPtr, size) {
    Module.HEAP32[(bufPtr >> 2) + 0] = dstPtr;
    Module.HEAPU32[(bufPtr >> 2) + 1] = size;
    Module.HEAPU32[(bufPtr >> 2) + 2] = 0;
  }
  function _readPos(bufPtr) {
    return Module.HEAPU32[(bufPtr >> 2) + 2];
  }

  /* Concatenate JS-side slices into a single Uint8Array. A single chunk is
   * the common case (the staging buffer holds a full block): return it
   * as-is and skip the concat copy (chunks are already heap-independent
   * .slice() copies). */
  function _concatChunks(chunks, totalLen) {
    if (chunks.length === 1) return chunks[0];
    const out = new Uint8Array(totalLen);
    let off = 0;
    for (const c of chunks) {
      out.set(c, off);
      off += c.length;
    }
    return out;
  }

  /**
   * Create a push-based, single-threaded compression stream.
   * @param {object} [opts]
   * @param {number} [opts.level=3]
   * @param {boolean} [opts.checksum=false]
   * @param {number} [opts.favorDecodeSpeed=0] - Block growth budget in percent
   *   (1-100; 0 disables) to favor decode speed over size at levels 3-7.
   *   Exclusive with `opts.favorEncodeSpeed`.
   * @param {boolean} [opts.favorEncodeSpeed=false] - Favor encode speed over
   *   size at levels 3-7. Exclusive with `opts.favorDecodeSpeed`.
   * @returns {{ compress(Uint8Array): Uint8Array, end(): Uint8Array, free(): void, inSize(): number, outSize(): number }}
   */
  function createCStream(opts) {
    // The stream copies the parameters of a configuration context at
    // creation; only level, checksum, and speed-bias options apply here (push
    // streams take no dictionary and no seek table), and the context is freed
    // right after.
    const cfg = _createCctx({
      level: opts && opts.level,
      checksum: opts && opts.checksum,
      favorDecodeSpeed: opts && opts.favorDecodeSpeed,
      favorEncodeSpeed: opts && opts.favorEncodeSpeed,
    });
    let cs;
    try {
      cs = _cstream_create(cfg.cctx);
    } finally {
      cfg.release();
    }
    if (cs === 0) throw new Error("ZXC: failed to create cstream");

    // Reusable scratch buffers in the WASM heap. The compress/end calls
    // never reallocate, so these pointers stay valid for the stream's
    // lifetime even if the heap grows (cwrap re-reads HEAPU8 internally).
    let inDescPtr = 0;
    let outDescPtr = 0;
    let stagePtr = 0;
    const stageCap = Math.max(_cstream_out_size(cs), 64 * 1024);
    try {
      inDescPtr = _alloc(IO_BUF_SIZE);
      outDescPtr = _alloc(IO_BUF_SIZE);
      stagePtr = _alloc(stageCap);
    } catch (e) {
      _cstream_free(cs);
      if (inDescPtr) _free(inDescPtr);
      if (outDescPtr) _free(outDescPtr);
      throw e;
    }

    function drainCompress(srcPtr, srcLen) {
      const chunks = [];
      let total = 0;
      _writeInbuf(inDescPtr, srcPtr, srcLen);
      for (;;) {
        _writeOutbuf(outDescPtr, stagePtr, stageCap);
        const r = _cstream_compress(cs, outDescPtr, inDescPtr);
        if (r < 0) {
          throw new Error(
            `ZXC cstream compress error: ${_error_name(r)} (${r})`,
          );
        }
        const produced = _readPos(outDescPtr);
        if (produced > 0) {
          chunks.push(
            new Uint8Array(Module.HEAPU8.buffer, stagePtr, produced).slice(),
          );
          total += produced;
        }
        if (r === 0 && _readPos(inDescPtr) === srcLen) break;
      }
      return _concatChunks(chunks, total);
    }

    function drainEnd() {
      const chunks = [];
      let total = 0;
      for (;;) {
        _writeOutbuf(outDescPtr, stagePtr, stageCap);
        const r = _cstream_end(cs, outDescPtr);
        if (r < 0) {
          throw new Error(`ZXC cstream end error: ${_error_name(r)} (${r})`);
        }
        const produced = _readPos(outDescPtr);
        if (produced > 0) {
          chunks.push(
            new Uint8Array(Module.HEAPU8.buffer, stagePtr, produced).slice(),
          );
          total += produced;
        }
        if (r === 0) break;
      }
      return _concatChunks(chunks, total);
    }

    return {
      /** Push input and return any compressed bytes produced. */
      compress(data) {
        if (!cs) throw new Error("ZXC: compression stream already freed");
        data = _bytes(data);
        if (data.length === 0) return drainCompress(stagePtr, 0);
        const srcPtr = _alloc(data.length);
        try {
          Module.HEAPU8.set(data, srcPtr);
          return drainCompress(srcPtr, data.length);
        } finally {
          _free(srcPtr);
        }
      },
      /** Finalise: residual block + EOF + footer. */
      end() {
        if (!cs) throw new Error("ZXC: compression stream already freed");
        return drainEnd();
      },
      /** Free the stream and its scratch buffers. Idempotent. */
      free() {
        if (!cs) return;
        _cstream_free(cs);
        _free(inDescPtr);
        _free(outDescPtr);
        _free(stagePtr);
        cs = 0;
      },
      inSize() {
        return _cstream_in_size(cs);
      },
      outSize() {
        return _cstream_out_size(cs);
      },
    };
  }

  /**
   * Create a push-based, single-threaded decompression stream.
   * @param {object} [opts]
   * @param {boolean} [opts.checksum=true]
   * @returns {{ decompress(Uint8Array): Uint8Array, finished(): boolean, free(): void, inSize(): number, outSize(): number }}
   */
  function createDStream(opts) {
    // Same as createCStream: only checksum applies to a push stream.
    const cfg = _createDctx({ checksum: opts && opts.checksum });
    let ds;
    try {
      ds = _dstream_create(cfg.dctx);
    } finally {
      cfg.release();
    }
    if (ds === 0) throw new Error("ZXC: failed to create dstream");

    let inDescPtr = 0;
    let outDescPtr = 0;
    let stagePtr = 0;
    const stageCap = Math.max(_dstream_out_size(ds), 4096);
    try {
      inDescPtr = _alloc(IO_BUF_SIZE);
      outDescPtr = _alloc(IO_BUF_SIZE);
      stagePtr = _alloc(stageCap);
    } catch (e) {
      _dstream_free(ds);
      if (inDescPtr) _free(inDescPtr);
      if (outDescPtr) _free(outDescPtr);
      throw e;
    }

    return {
      /** Push compressed bytes; return any decompressed bytes produced. An error
       *  that follows a frame validated in the same call is thrown by the next
       *  call, that frame's output first. */
      decompress(data) {
        if (!ds) throw new Error("ZXC: decompression stream already freed");
        data = _bytes(data);
        const srcPtr = data.length > 0 ? _alloc(data.length) : 0;
        try {
          if (srcPtr) Module.HEAPU8.set(data, srcPtr);
          _writeInbuf(inDescPtr, srcPtr, data.length);

          const chunks = [];
          let total = 0;
          // Output up to the last footer this call validated.
          let validChunks = 0;
          let validTotal = 0;
          let exhausted = data.length === 0;
          for (;;) {
            const beforeIn = _readPos(inDescPtr);
            _writeOutbuf(outDescPtr, stagePtr, stageCap);
            const r = _dstream_decompress(ds, outDescPtr, inDescPtr);
            const produced = _readPos(outDescPtr);
            if (r < 0) {
              // Hand over validated frames; the stream keeps the error for later.
              if (validTotal === 0) {
                throw new Error(`ZXC dstream error: ${_error_name(r)} (${r})`);
              }
              chunks.length = validChunks;
              total = validTotal;
              break;
            }
            if (produced > 0) {
              chunks.push(
                new Uint8Array(
                  Module.HEAPU8.buffer,
                  stagePtr,
                  produced,
                ).slice(),
              );
              total += produced;
            }
            if (_dstream_finished(ds) !== 0) {
              validChunks = chunks.length;
              validTotal = total;
            }
            const afterIn = _readPos(inDescPtr);
            // Stop only when the call made no progress at all
            // (no input consumed AND no output produced).
            if (afterIn === beforeIn && produced === 0) break;
            if (!exhausted && afterIn === data.length) {
              _writeInbuf(inDescPtr, 0, 0);
              exhausted = true;
            }
          }
          return _concatChunks(chunks, total);
        } finally {
          if (srcPtr) _free(srcPtr);
        }
      },
      /** True iff the input so far ends on a validated footer. */
      finished() {
        return _dstream_finished(ds) !== 0;
      },
      /** Free the stream and its scratch buffers. Idempotent. */
      free() {
        if (!ds) return;
        _dstream_free(ds);
        _free(inDescPtr);
        _free(outDescPtr);
        _free(stagePtr);
        ds = 0;
      },
      inSize() {
        return _dstream_in_size(ds);
      },
      outSize() {
        return _dstream_out_size(ds);
      },
    };
  }

  // --- Seekable API --------------------------------------------------------

  /**
   * Open a seekable ZXC archive for random-access decompression.
   *
   * The compressed buffer is copied into the WASM heap and held alive
   * for the lifetime of the handle. Call `.free()` to release both the
   * native handle and the WASM-side copy.
   *
   * Throws if the buffer is not a seekable archive; a corrupt seek table
   * group throws on access instead.
   *
   * @param {Uint8Array} data - Compressed buffer, ideally produced with
   *        `{ seekable: true }` so it carries an embedded seek table.
   * @returns {{
   *   numBlocks(): number,
   *   decompressedSize(): number,
   *   blockCompressedSize(idx: number): (number | null),
   *   blockDecompressedSize(idx: number): (number | null),
   *   setDict(dict: (Dictionary | Uint8Array), dictHuf?: Uint8Array): void,
   *   setChecksum(enabled: boolean): void,
   *   decompressRange(offset: number, length: number): Uint8Array,
   *   free(): void
   * }}
   */
  function createSeekable(data) {
    data = data && _bytes(data);
    if (!data || data.length === 0) {
      throw new Error("ZXC: createSeekable requires a non-empty buffer");
    }

    const srcLen = data.length;
    const srcPtr = _alloc(srcLen);
    Module.HEAPU8.set(data, srcPtr);

    let handle = _seekable_open(srcPtr, srcLen);
    if (handle === 0) {
      _free(srcPtr);
      throw new Error("ZXC: invalid seekable archive");
    }

    _seekable_set_checksum(handle, 1);

    const requireOpen = () => {
      if (!handle) throw new Error("ZXC: seekable handle already freed");
    };

    return {
      numBlocks() {
        requireOpen();
        return _seekable_num_blocks(handle);
      },
      decompressedSize() {
        requireOpen();
        return _u64(_seekable_decompressed_size(handle));
      },
      blockCompressedSize(idx) {
        requireOpen();
        if (idx < 0 || idx >= _seekable_num_blocks(handle)) return null;
        const sz = _seekable_block_comp_size(handle, idx);
        // 0 is never a real size: the group is invalid.
        if (sz === 0) throw new Error("ZXC: seek table group invalid");
        return sz;
      },
      blockDecompressedSize(idx) {
        requireOpen();
        if (idx < 0 || idx >= _seekable_num_blocks(handle)) return null;
        return _seekable_block_decomp_size(handle, idx);
      },
      /**
       * Attach a pre-trained dictionary to this seekable handle.
       * Must be called before any decompressRange() call.
       *
       * When the archive was compressed with a shared literal Huffman
       * table (or with a {@link Dictionary}), the same table must be
       * supplied: the archive's dict_id binds the (content, table)
       * pair, so content alone would be rejected with DICT_MISMATCH.
       *
       * @param {Dictionary|Uint8Array} dict - A {@link Dictionary}, or
       *        raw dictionary content.
       * @param {Uint8Array} [dictHuf] - Shared literal Huffman table
       *        (128 bytes); redundant when `dict` is a {@link Dictionary}.
       */
      setDict(dict, dictHuf) {
        requireOpen();
        if (dict instanceof Dictionary) {
          dictHuf = dict.huf;
          dict = dict.content;
        }
        dict = dict && _bytes(dict, "dict");
        dictHuf = dictHuf && _bytes(dictHuf, "dictHuf");
        if (!dict || dict.length === 0) {
          throw new Error("ZXC: setDict requires a non-empty dictionary");
        }
        if (dictHuf && dictHuf.length !== ZXC_HUF_TABLE_SIZE) {
          throw new Error("ZXC: dictHuf must be exactly 128 bytes");
        }
        let dictPtr = 0;
        let hufPtr = 0;
        try {
          dictPtr = _alloc(dict.length);
          hufPtr = dictHuf ? _alloc(ZXC_HUF_TABLE_SIZE) : 0;
          Module.HEAPU8.set(dict, dictPtr);
          if (hufPtr) Module.HEAPU8.set(dictHuf, hufPtr);
          const r = _seekable_set_dict(handle, dictPtr, dict.length, hufPtr);
          if (r < 0) {
            throw new Error(
              `ZXC seekable set_dict error: ${_error_name(r)} (${r})`,
            );
          }
        } finally {
          if (dictPtr) _free(dictPtr);
          if (hufPtr) _free(hufPtr);
        }
      },
      /**
       * Turns per-block checksum verification on or off.
       *
       * On by default, as in `decompress`. No effect without checksums in
       * the archive. Applies from the next call.
       *
       * @param {boolean} enabled - `false` to skip verification.
       */
      setChecksum(enabled) {
        requireOpen();
        // The Node addon throws on a non-boolean; match it so code ported
        // between the two builds behaves the same.
        if (typeof enabled !== "boolean") {
          throw new TypeError("ZXC: setChecksum expects a boolean");
        }
        const r = _seekable_set_checksum(handle, enabled ? 1 : 0);
        if (r < 0) {
          throw new Error(
            `ZXC seekable set_checksum error: ${_error_name(r)} (${r})`,
          );
        }
      },
      decompressRange(offset, length) {
        requireOpen();
        if (!Number.isSafeInteger(offset) || offset < 0) {
          throw new RangeError("ZXC: offset must be an integer in [0, 2^53)");
        }
        if (!Number.isSafeInteger(length) || length < 0) {
          throw new RangeError("ZXC: length must be an integer in [0, 2^53)");
        }
        if (length === 0) return new Uint8Array(0);
        // Before _alloc: the heap never shrinks, so a wild length would cost it for good.
        const total = _u64(_seekable_decompressed_size(handle));
        if (offset > total || length > total - offset) {
          const r = ZXC_ERROR_SRC_TOO_SMALL;
          throw new Error(
            `ZXC seekable decompress error: ${_error_name(r)} (${r})`,
          );
        }
        const dstPtr = _alloc(length);
        try {
          const r = _seekable_decompress_range(
            handle,
            dstPtr,
            length,
            offset >>> 0,
            Math.floor(offset / 0x100000000),
            length,
          );
          if (r < 0) {
            throw new Error(
              `ZXC seekable decompress error: ${_error_name(r)} (${r})`,
            );
          }
          return new Uint8Array(Module.HEAPU8.buffer, dstPtr, r).slice();
        } finally {
          _free(dstPtr);
        }
      },
      /** Release the native handle and the WASM-side copy. Idempotent. */
      free() {
        if (!handle) return;
        _seekable_free(handle);
        _free(srcPtr);
        handle = 0;
      },
    };
  }

  /**
   * Encoded byte size of a seek table covering `numBlocks` data blocks.
   * Use this to size a destination buffer for [writeSeekTable].
   * @param {number} numBlocks
   * @returns {number}
   */
  function seekTableSize(numBlocks) {
    return _seek_table_size(numBlocks >>> 0);
  }

  /**
   * Low-level: write a seek table (header + entries) for the given
   * per-block on-disk compressed sizes.
   *
   * Most callers do not need this directly; the buffer and streaming
   * APIs emit a seek table when `seekable: true` is set.
   *
   * @param {ArrayLike<number>} compSizes - Per-block compressed sizes,
   *        in order, each an integer in [0, 2^32).
   * @returns {Uint8Array} The encoded seek table.
   */
  function writeSeekTable(compSizes) {
    if (!compSizes || compSizes.length === 0) {
      throw new Error("ZXC: compSizes must be non-empty");
    }
    const numBlocks = compSizes.length;
    const sz = _seek_table_size(numBlocks);
    let dstPtr = 0;
    let csPtr = 0;

    try {
      dstPtr = _alloc(sz);
      csPtr = _alloc(numBlocks * 4);
      for (let i = 0; i < numBlocks; i++) {
        const size = compSizes[i];
        if (!Number.isInteger(size) || size < 0 || size > 0xffffffff) {
          throw new RangeError("ZXC: compSizes entries must fit in a uint32");
        }
        Module.HEAPU32[(csPtr >> 2) + i] = size;
      }
      const r = _write_seek_table(dstPtr, sz, csPtr, numBlocks);
      if (r < 0) {
        throw new Error(`ZXC write_seek_table error: ${_error_name(r)} (${r})`);
      }
      return new Uint8Array(Module.HEAPU8.buffer, dstPtr, r).slice();
    } finally {
      if (dstPtr) _free(dstPtr);
      if (csPtr) _free(csPtr);
    }
  }

  // --- Dictionary API ------------------------------------------------------

  /**
   * Train a dictionary from a corpus of samples.
   *
   * @param {Uint8Array[]} samples - Array of sample buffers (similar payloads).
   * @param {number} [maxSize=65535] - Maximum dictionary size in bytes
   *        (capped at ZXC_DICT_SIZE_MAX).
   * @returns {Uint8Array} Raw trained dictionary content.
   * @throws {Error} On training failure.
   */
  function trainDict(samples, maxSize = ZXC_DICT_SIZE_MAX) {
    if (!samples || samples.length === 0) {
      throw new Error("ZXC: trainDict requires at least one sample");
    }
    const cap = Math.min(maxSize >>> 0, ZXC_DICT_SIZE_MAX);
    const n = samples.length;

    // Heap arrays: pointers (4 bytes each) + sizes (size_t = 4 bytes on wasm32).
    let ptrsPtr = 0;
    let sizesPtr = 0;
    const samplePtrs = [];
    let dictPtr = 0;

    try {
      ptrsPtr = _alloc(n * 4);
      sizesPtr = _alloc(n * 4);
      dictPtr = _alloc(cap);
      for (let i = 0; i < n; i++) {
        const s = _bytes(samples[i], "sample");
        const sp = _alloc(s.length);
        if (s.length > 0) Module.HEAPU8.set(s, sp);
        samplePtrs.push(sp);
        Module.HEAPU32[(ptrsPtr >> 2) + i] = sp;
        Module.HEAPU32[(sizesPtr >> 2) + i] = s.length;
      }
      const r = _train_dict(ptrsPtr, sizesPtr, n, dictPtr, cap);
      if (r < 0) {
        throw new Error(`ZXC train_dict error: ${_error_name(r)} (${r})`);
      }
      return new Uint8Array(Module.HEAPU8.buffer, dictPtr, r).slice();
    } finally {
      for (const sp of samplePtrs) _free(sp);
      if (ptrsPtr) _free(ptrsPtr);
      if (sizesPtr) _free(sizesPtr);
      if (dictPtr) _free(dictPtr);
    }
  }

  /* Shared helper: copy a Uint8Array into the heap and call an id getter. */
  function _callIdOnBuffer(fn, data) {
    data = data && _bytes(data);
    if (!data || data.length === 0) return 0;
    const ptr = _alloc(data.length);
    try {
      Module.HEAPU8.set(data, ptr);
      return fn(ptr, data.length) >>> 0;
    } finally {
      _free(ptr);
    }
  }

  /**
   * Compute the 32-bit dictionary ID for raw dictionary content.
   * @param {Uint8Array} content
   * @returns {number} Unsigned 32-bit ID (0 if empty).
   */
  function dictId(content) {
    // Third arg: NULL huf table -> content-only id.
    return _callIdOnBuffer((ptr, len) => _dict_id(ptr, len, 0), content);
  }

  /**
   * Read the dictionary ID referenced by a compressed `.zxc` archive.
   * @param {Uint8Array} archive
   * @returns {number} Unsigned 32-bit ID (0 if no dictionary required). 0 is
   *   also a valid ID: `requiresDict` tells them apart.
   */
  function getDictId(archive) {
    return _callIdOnBuffer(_get_dict_id, archive);
  }

  /**
   * Tell whether a `.zxc` archive requires a dictionary, from its header flag
   * alone: a required dictionary may have ID 0. Only the first 16 bytes are read.
   * @param {Uint8Array} archive
   * @returns {boolean}
   * @throws {Error} On an invalid header.
   */
  function requiresDict(archive) {
    const head = _bytes(archive).subarray(0, 16);
    const ptr = _alloc(head.length || 1);
    try {
      Module.HEAPU8.set(head, ptr);
      const rc = _requires_dict(ptr, head.length);
      if (rc < 0) {
        throw new Error(`ZXC header error: ${_error_name(rc)} (${rc})`);
      }
      return rc !== 0;
    } finally {
      _free(ptr);
    }
  }

  /**
   * Read the dictionary ID stored in a serialized `.zxd` file buffer.
   * @param {Uint8Array} zxd
   * @returns {number} Unsigned 32-bit ID (0 if not a valid .zxd). 0 is also
   *   a valid ID: `dictLoad` tells them apart.
   */
  function dictGetId(zxd) {
    return _callIdOnBuffer(_dict_get_id, zxd);
  }

  /**
   * Serialize dictionary content and its shared literal Huffman table
   * (128 bytes, from {@link trainDictHuf}) to the `.zxd` file format.
   * The stored dictionary ID covers both content and table.
   * @param {Uint8Array} content - Raw dictionary content.
   * @param {Uint8Array} hufLengths - 128-byte packed code-lengths table.
   * @returns {Uint8Array} The encoded `.zxd` file.
   * @throws {Error} On failure.
   */
  function dictSave(content, hufLengths) {
    content = content && _bytes(content, "content");
    hufLengths = hufLengths && _bytes(hufLengths, "hufLengths");
    if (!content || content.length === 0) {
      throw new Error("ZXC: dictSave requires non-empty content");
    }
    if (!hufLengths || hufLengths.length !== ZXC_HUF_TABLE_SIZE) {
      throw new Error("ZXC: dictSave requires a 128-byte hufLengths table");
    }
    const cap = _dict_save_bound(content.length);
    let contentPtr = 0;
    let hufPtr = 0;
    let bufPtr = 0;
    try {
      contentPtr = _alloc(content.length);
      hufPtr = _alloc(ZXC_HUF_TABLE_SIZE);
      bufPtr = _alloc(cap);
      Module.HEAPU8.set(content, contentPtr);
      Module.HEAPU8.set(hufLengths, hufPtr);
      const r = _dict_save(contentPtr, content.length, hufPtr, bufPtr, cap);
      if (r < 0) {
        throw new Error(`ZXC dict_save error: ${_error_name(r)} (${r})`);
      }
      return new Uint8Array(Module.HEAPU8.buffer, bufPtr, r).slice();
    } finally {
      if (contentPtr) _free(contentPtr);
      if (hufPtr) _free(hufPtr);
      if (bufPtr) _free(bufPtr);
    }
  }

  /**
   * Train the shared literal Huffman table for an already-trained
   * dictionary (see {@link trainDict}).
   * @param {Uint8Array[]} samples - Training corpus.
   * @param {Uint8Array} dict - Trained dictionary content.
   * @returns {Uint8Array} 128-byte packed table for {@link dictSave} /
   *   `opts.dictHuf`.
   * @throws {Error} On failure.
   */
  function trainDictHuf(samples, dict) {
    if (!samples || samples.length === 0) {
      throw new Error("ZXC: trainDictHuf requires at least one sample");
    }
    dict = dict && _bytes(dict, "dict");
    if (!dict || dict.length === 0) {
      throw new Error("ZXC: trainDictHuf requires a non-empty dictionary");
    }
    const n = samples.length;
    let ptrsPtr = 0;
    let sizesPtr = 0;
    const samplePtrs = [];
    let dictPtr = 0;
    let hufPtr = 0;
    try {
      ptrsPtr = _alloc(n * 4);
      sizesPtr = _alloc(n * 4);
      dictPtr = _alloc(dict.length);
      hufPtr = _alloc(ZXC_HUF_TABLE_SIZE);
      for (let i = 0; i < n; i++) {
        const s = _bytes(samples[i], "sample");
        const sp = _alloc(s.length);
        samplePtrs.push(sp);
        if (s.length > 0) Module.HEAPU8.set(s, sp);
        Module.HEAPU32[(ptrsPtr >> 2) + i] = sp;
        Module.HEAPU32[(sizesPtr >> 2) + i] = s.length;
      }
      Module.HEAPU8.set(dict, dictPtr);
      const r = _train_dict_huf(
        ptrsPtr,
        sizesPtr,
        n,
        dictPtr,
        dict.length,
        hufPtr,
      );
      if (r < 0) {
        throw new Error(`ZXC train_dict_huf error: ${_error_name(r)} (${r})`);
      }
      return new Uint8Array(
        Module.HEAPU8.buffer,
        hufPtr,
        ZXC_HUF_TABLE_SIZE,
      ).slice();
    } finally {
      for (const sp of samplePtrs) _free(sp);
      if (ptrsPtr) _free(ptrsPtr);
      if (sizesPtr) _free(sizesPtr);
      if (dictPtr) _free(dictPtr);
      if (hufPtr) _free(hufPtr);
    }
  }

  /**
   * Return the 128-byte shared Huffman table stored in a `.zxd` file, or
   * `null` if the buffer is not a valid `.zxd` file.
   * @param {Uint8Array} zxd - The `.zxd` file bytes.
   * @returns {Uint8Array | null}
   */
  function dictHuf(zxd) {
    zxd = zxd && _bytes(zxd, "zxd");
    if (!zxd || zxd.length === 0) return null;
    const bufPtr = _alloc(zxd.length);
    try {
      Module.HEAPU8.set(zxd, bufPtr);
      const p = _dict_huf(bufPtr, zxd.length);
      if (!p) return null;
      return new Uint8Array(
        Module.HEAPU8.buffer,
        p,
        ZXC_HUF_TABLE_SIZE,
      ).slice();
    } finally {
      _free(bufPtr);
    }
  }

  /**
   * Load and validate a `.zxd` file buffer.
   * @param {Uint8Array} zxd - The `.zxd` file bytes.
   * @returns {{ content: Uint8Array, huf: Uint8Array, id: number }}
   * @throws {Error} On invalid input.
   */
  function dictLoad(zxd) {
    zxd = zxd && _bytes(zxd, "zxd");
    if (!zxd || zxd.length === 0) {
      throw new Error("ZXC: dictLoad requires a non-empty buffer");
    }
    let bufPtr = 0;
    // out params: content ptr, content size, huf ptr, dict id (4 bytes each)
    let outPtr = 0;
    try {
      bufPtr = _alloc(zxd.length);
      outPtr = _alloc(16);
      const contentOutPtr = outPtr;
      const sizeOutPtr = outPtr + 4;
      const hufOutPtr = outPtr + 8;
      const idOutPtr = outPtr + 12;
      Module.HEAPU8.set(zxd, bufPtr);
      const r = _dict_load(
        bufPtr,
        zxd.length,
        contentOutPtr,
        sizeOutPtr,
        hufOutPtr,
        idOutPtr,
      );
      if (r < 0) {
        throw new Error(`ZXC dict_load error: ${_error_name(r)} (${r})`);
      }
      const contentPtr = Module.HEAPU32[contentOutPtr >> 2];
      const contentSize = Module.HEAPU32[sizeOutPtr >> 2];
      const hufPtr = Module.HEAPU32[hufOutPtr >> 2];
      const id = Module.HEAPU32[idOutPtr >> 2] >>> 0;
      // content/huf point into bufPtr (zero-copy); copy out before freeing.
      const content = new Uint8Array(
        Module.HEAPU8.buffer,
        contentPtr,
        contentSize,
      ).slice();
      const huf = new Uint8Array(
        Module.HEAPU8.buffer,
        hufPtr,
        ZXC_HUF_TABLE_SIZE,
      ).slice();
      return { content, huf, id };
    } finally {
      if (bufPtr) _free(bufPtr);
      if (outPtr) _free(outPtr);
    }
  }

  /**
   * Train a complete dictionary (content + shared Huffman table) and
   * serialize it to `.zxd` bytes in one call. One-call equivalent of
   * {@link trainDict} + {@link trainDictHuf} + {@link dictSave}.
   * @param {Uint8Array[]} samples - Training corpus.
   * @returns {Uint8Array} The encoded `.zxd` file.
   * @throws {Error} On failure.
   */
  function dictTrain(samples) {
    if (!samples || samples.length === 0) {
      throw new Error("ZXC: dictTrain requires at least one sample");
    }
    const n = samples.length;
    let ptrsPtr = 0;
    let sizesPtr = 0;
    const samplePtrs = [];
    const cap = _dict_save_bound(ZXC_DICT_SIZE_MAX);
    let zxdPtr = 0;
    try {
      ptrsPtr = _alloc(n * 4);
      sizesPtr = _alloc(n * 4);
      zxdPtr = _alloc(cap);
      for (let i = 0; i < n; i++) {
        const s = _bytes(samples[i], "sample");
        const sp = _alloc(s.length);
        if (s.length > 0) Module.HEAPU8.set(s, sp);
        samplePtrs.push(sp);
        Module.HEAPU32[(ptrsPtr >> 2) + i] = sp;
        Module.HEAPU32[(sizesPtr >> 2) + i] = s.length;
      }
      const r = _dict_train(ptrsPtr, sizesPtr, n, zxdPtr, cap);
      if (r < 0) {
        throw new Error(`ZXC dict_train error: ${_error_name(r)} (${r})`);
      }
      return new Uint8Array(Module.HEAPU8.buffer, zxdPtr, r).slice();
    } finally {
      for (const sp of samplePtrs) _free(sp);
      if (ptrsPtr) _free(ptrsPtr);
      if (sizesPtr) _free(sizesPtr);
      if (zxdPtr) _free(zxdPtr);
    }
  }

  /**
   * A trained dictionary: content bytes, its shared literal Huffman table
   * and the ID binding the pair. Pass an instance as `opts.dict` to
   * `compress` / `decompress` instead of juggling `dict` + `dictHuf`.
   */
  class Dictionary {
    /**
     * @param {Uint8Array} content - Raw LZ-window content bytes.
     * @param {Uint8Array} huf - 128-byte shared literal Huffman table.
     * @param {number} id - Dictionary ID binding the (content, table) pair.
     */
    constructor(content, huf, id) {
      if (!content || !huf || huf.length !== ZXC_HUF_TABLE_SIZE) {
        throw new Error(
          "ZXC: Dictionary requires (content, 128-byte huf table)",
        );
      }
      this.content = content;
      this.huf = huf;
      this.id = id >>> 0;
    }

    /**
     * Train a complete dictionary (content + shared table) from samples.
     * @param {Uint8Array[]} samples
     * @returns {Dictionary}
     */
    static train(samples) {
      return Dictionary.load(dictTrain(samples));
    }

    /**
     * Parse `.zxd` bytes into a Dictionary (owned copies).
     * @param {Uint8Array} zxd
     * @returns {Dictionary}
     */
    static load(zxd) {
      const { content, huf, id } = dictLoad(zxd);
      return new Dictionary(content, huf, id);
    }

    /**
     * Serialize back to `.zxd` file bytes.
     * @returns {Uint8Array}
     */
    save() {
      return dictSave(this.content, this.huf);
    }
  }

  // --- WHATWG TransformStream adapters -------------------------------------
  //
  // Mirror of the wrappers shipped by the Go, Rust, Python and Node bindings:
  // turn a CStream / DStream pair into a `TransformStream` so ZXC can be
  // wired into fetch pipelines, Service Workers, Deno, Bun, Node ≥18 — any
  // host that exposes the Streams API. Useful for OCI use cases such as
  // streaming a compressed layer through `fetch().body.pipeThrough(...)`.

  /**
   * Returns a WHATWG TransformStream that compresses bytes through a ZXC
   * frame. Pipe a ReadableStream<Uint8Array> through it to produce a
   * compressed ReadableStream<Uint8Array>.
   *
   * @param {object} [opts]
   * @param {number} [opts.level]
   * @param {boolean} [opts.checksum]
   * @param {number} [opts.favorDecodeSpeed]
   * @param {boolean} [opts.favorEncodeSpeed]
   * @returns {TransformStream<Uint8Array, Uint8Array>}
   */
  function createCompressTransformStream(opts) {
    let cs;
    return new TransformStream({
      start() {
        cs = createCStream(opts);
      },
      transform(chunk, controller) {
        try {
          const out = cs.compress(chunk);
          if (out.length > 0) controller.enqueue(out);
        } catch (e) {
          controller.error(e);
          try {
            cs.free();
          } catch (_) {
            /* idempotent */
          }
        }
      },
      flush(controller) {
        try {
          const tail = cs.end();
          if (tail.length > 0) controller.enqueue(tail);
        } catch (e) {
          controller.error(e);
        } finally {
          try {
            cs.free();
          } catch (_) {
            /* idempotent */
          }
        }
      },
      // Reader cancelled / writable aborted: flush() never runs, so the
      // wasm stream context and staging buffers must be freed here.
      cancel() {
        try {
          cs.free();
        } catch (_) {
          /* idempotent */
        }
      },
    });
  }

  /**
   * Returns a WHATWG TransformStream that decompresses ZXC frames, concatenated
   * archives as one stream.
   *
   * Errors the stream with a `'ZXC_TRUNCATED'`-tagged Error if the input
   * ends before the footer is reached.
   *
   * @param {object} [opts]
   * @param {boolean} [opts.checksum=true]
   * @returns {TransformStream<Uint8Array, Uint8Array>}
   */
  function createDecompressTransformStream(opts) {
    let ds;
    return new TransformStream({
      start() {
        ds = createDStream(opts);
      },
      transform(chunk, controller) {
        try {
          const out = ds.decompress(chunk);
          if (out.length > 0) controller.enqueue(out);
        } catch (e) {
          controller.error(e);
          try {
            ds.free();
          } catch (_) {
            /* idempotent */
          }
        }
      },
      flush(controller) {
        try {
          // An error kept behind the last output surfaces here, not as truncation.
          ds.decompress(new Uint8Array(0));
          if (!ds.finished()) {
            const err = new Error(
              "ZXC: input drained before footer (truncated frame)",
            );
            err.code = "ZXC_TRUNCATED";
            controller.error(err);
            return;
          }
        } catch (e) {
          controller.error(e);
        } finally {
          try {
            ds.free();
          } catch (_) {
            /* idempotent */
          }
        }
      },
      // Reader cancelled / writable aborted: flush() never runs, so the
      // wasm stream context and staging buffers must be freed here.
      cancel() {
        try {
          ds.free();
        } catch (_) {
          /* idempotent */
        }
      },
    });
  }

  // --- Exposed API object --------------------------------------------------
  return Object.freeze({
    compress,
    decompress,
    compressBound,
    estimateCctxMemory,
    getDecompressedSize,
    getFrameInfo,
    createCompressContext,
    createDecompressContext,
    createCStream,
    createDStream,
    createCompressTransformStream,
    createDecompressTransformStream,
    createSeekable,
    seekTableSize,
    writeSeekTable,
    detectZxc,

    // Dictionary API
    Dictionary,
    dictTrain,
    trainDict,
    trainDictHuf,
    dictId,
    getDictId,
    requiresDict,
    dictGetId,
    dictSave,
    dictLoad,
    dictHuf,

    /** Library version string. */
    version: _version_string(),
    /** Release code name (informational). */
    codename: _version_codename(),
    /** Minimum compression level. */
    minLevel: _min_level(),
    /** Maximum compression level. */
    maxLevel: _max_level(),
    /** Default compression level. */
    defaultLevel: _default_level(),
    /** Default favorDecodeSpeed budget in percent (25). */
    favorDecodeSpeedDefault: ZXC_FAVOR_DECODE_SPEED_DEFAULT,
    /** Maximum favorDecodeSpeed budget in percent (100). */
    favorDecodeSpeedMax: ZXC_FAVOR_DECODE_SPEED_MAX,

    /** Raw Emscripten Module (for advanced use). */
    _module: Module,
  });
}
