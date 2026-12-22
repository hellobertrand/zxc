// SPDX-License-Identifier: BSD-3-Clause
/*
 * ZXC - High-performance lossless compression
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */

"use strict";

const { Transform } = require("node:stream");
const native = require("../build/Release/zxc_nodejs.node");

// Re-export compression level constants
const LEVEL_FASTEST = native.LEVEL_FASTEST;
const LEVEL_FAST = native.LEVEL_FAST;
const LEVEL_DEFAULT = native.LEVEL_DEFAULT;
const LEVEL_BALANCED = native.LEVEL_BALANCED;
const LEVEL_COMPACT = native.LEVEL_COMPACT;
const LEVEL_DENSITY = native.LEVEL_DENSITY;
const LEVEL_ULTRA = native.LEVEL_ULTRA;
const FAVOR_DECODE_SPEED_DEFAULT = native.FAVOR_DECODE_SPEED_DEFAULT;
const FAVOR_DECODE_SPEED_MAX = native.FAVOR_DECODE_SPEED_MAX;

// Re-export error constants
const ERROR_MEMORY = native.ERROR_MEMORY;
const ERROR_DST_TOO_SMALL = native.ERROR_DST_TOO_SMALL;
const ERROR_SRC_TOO_SMALL = native.ERROR_SRC_TOO_SMALL;
const ERROR_BAD_MAGIC = native.ERROR_BAD_MAGIC;
const ERROR_BAD_VERSION = native.ERROR_BAD_VERSION;
const ERROR_BAD_HEADER = native.ERROR_BAD_HEADER;
const ERROR_BAD_CHECKSUM = native.ERROR_BAD_CHECKSUM;
const ERROR_CORRUPT_DATA = native.ERROR_CORRUPT_DATA;
const ERROR_BAD_OFFSET = native.ERROR_BAD_OFFSET;
const ERROR_OVERFLOW = native.ERROR_OVERFLOW;
const ERROR_IO = native.ERROR_IO;
const ERROR_NULL_INPUT = native.ERROR_NULL_INPUT;
const ERROR_BAD_BLOCK_TYPE = native.ERROR_BAD_BLOCK_TYPE;
const ERROR_BAD_BLOCK_SIZE = native.ERROR_BAD_BLOCK_SIZE;
const ERROR_DICT_REQUIRED = native.ERROR_DICT_REQUIRED;
const ERROR_DICT_MISMATCH = native.ERROR_DICT_MISMATCH;
const ERROR_DICT_TOO_LARGE = native.ERROR_DICT_TOO_LARGE;
const ERROR_BAD_LEVEL = native.ERROR_BAD_LEVEL;
const ERROR_DICT_UNSUPPORTED = native.ERROR_DICT_UNSUPPORTED;
const ERROR_BAD_PARAM = native.ERROR_BAD_PARAM;

/**
 * Returns the minimum supported compression level (currently 1).
 * @returns {number}
 */
function minLevel() {
  return native.minLevel();
}

/**
 * Returns the maximum supported compression level (currently 7).
 * @returns {number}
 */
function maxLevel() {
  return native.maxLevel();
}

/**
 * Returns the default compression level (currently 3).
 * @returns {number}
 */
function defaultLevel() {
  return native.defaultLevel();
}

/**
 * Returns the version string reported by the linked native libzxc.
 * Distinct from the npm package version.
 * @returns {string}
 */
function libraryVersion() {
  return native.libraryVersion();
}

/**
 * Returns a human-readable name for a given error code.
 *
 * @param {number} code - ZXC error code.
 * @returns {string} Error name (e.g., "ZXC_ERROR_DST_TOO_SMALL").
 */
function errorName(code) {
  if (typeof code !== "number") {
    throw new TypeError("code must be a number");
  }
  return native.errorName(code);
}

/**
 * Returns the maximum compressed size for a given input size.
 * Useful for pre-allocating output buffers.
 *
 * @param {number} inputSize - Size of the input data in bytes.
 * @returns {number} Maximum required buffer size in bytes.
 */
function compressBound(inputSize) {
  if (typeof inputSize !== "number" || inputSize < 0) {
    throw new TypeError("inputSize must be a non-negative number");
  }
  return native.compressBound(inputSize);
}

/**
 * Estimates peak memory of a {@link Cctx} compressing blocks of up to
 * `srcSize` bytes at `level`, with a dictionary of `dictSize` bytes (0 for none).
 *
 * Non-zero `srcSize` is raised to the 512 KiB default block size carved by
 * `Cctx`. Returns 0 if `srcSize` is not positive or too large, `level` is
 * outside 1..7, or `dictSize` is negative or too large.
 *
 * @param {number} srcSize - Maximum block size in bytes.
 * @param {number} [level=LEVEL_DEFAULT] - Compression level (1-7).
 * @param {number} [dictSize=0] - Dictionary size in bytes (0 for none).
 * @returns {number} Estimated peak memory in bytes, or 0 on invalid arguments.
 */
function estimateCctxMemory(
  srcSize,
  level = native.LEVEL_DEFAULT,
  dictSize = 0,
) {
  if (typeof srcSize !== "number" || !Number.isFinite(srcSize)) {
    throw new TypeError("srcSize must be a finite number");
  }
  if (typeof level !== "number" || !Number.isInteger(level)) {
    throw new TypeError("level must be an integer");
  }
  if (typeof dictSize !== "number" || !Number.isFinite(dictSize)) {
    throw new TypeError("dictSize must be a finite number");
  }
  return native.estimateCctxMemory(srcSize, level, dictSize);
}

/**
 * Normalize an optional dictionary value into a Buffer (or undefined).
 * Accepts a Buffer or Uint8Array; rejects other truthy types.
 * @param {Buffer|Uint8Array|undefined|null} dict
 * @returns {Buffer|undefined}
 */
function toDictBuffer(dict) {
  if (dict === undefined || dict === null) return undefined;
  if (Buffer.isBuffer(dict)) return dict;
  if (dict instanceof Uint8Array)
    return Buffer.from(dict.buffer, dict.byteOffset, dict.byteLength);
  throw new TypeError("dict must be a Buffer or Uint8Array");
}

/**
 * Train a pre-trained dictionary from a corpus of sample Buffers.
 *
 * @param {Array<Buffer|Uint8Array>} samples - Non-empty array of sample buffers.
 * @param {number} [maxSize=65535] - Maximum dictionary content size in bytes.
 * @returns {Buffer} Raw dictionary content suitable for `options.dict`.
 */
function trainDict(samples, maxSize = native.DICT_SIZE_MAX) {
  if (!Array.isArray(samples) || samples.length === 0) {
    throw new TypeError("samples must be a non-empty array of Buffers");
  }
  const bufs = samples.map((s) => {
    if (Buffer.isBuffer(s)) return s;
    if (s instanceof Uint8Array)
      return Buffer.from(s.buffer, s.byteOffset, s.byteLength);
    throw new TypeError("samples entries must be Buffers or Uint8Arrays");
  });
  return native.trainDict(bufs, maxSize);
}

/**
 * Compute the 32-bit dictionary ID for raw dictionary content.
 * @param {Buffer} content
 * @returns {number}
 */
function dictId(content) {
  if (!Buffer.isBuffer(content)) {
    throw new TypeError("content must be a Buffer");
  }
  return native.dictId(content);
}

/**
 * Returns the dictionary ID referenced by a `.zxc` archive, or 0 if none.
 * 0 is also a valid ID: {@link requiresDict} tells them apart.
 * @param {Buffer} archive
 * @returns {number}
 */
function getDictId(archive) {
  if (!Buffer.isBuffer(archive)) {
    throw new TypeError("archive must be a Buffer");
  }
  return native.getDictId(archive);
}

/**
 * Tells whether a `.zxc` archive requires a dictionary, from its header flag
 * alone: a required dictionary may have ID 0. Only the first 16 bytes are read.
 * @param {Buffer} archive
 * @returns {boolean}
 * @throws {Error} On an invalid header.
 */
function requiresDict(archive) {
  if (!Buffer.isBuffer(archive)) {
    throw new TypeError("archive must be a Buffer");
  }
  return native.requiresDict(archive);
}

/**
 * Returns the dictionary ID stored in a `.zxd` dictionary file, or 0 if invalid.
 * 0 is also a valid ID: {@link dictLoad} tells them apart.
 * @param {Buffer} zxd
 * @returns {number}
 */
function dictGetId(zxd) {
  if (!Buffer.isBuffer(zxd)) {
    throw new TypeError("zxd must be a Buffer");
  }
  return native.dictGetId(zxd);
}

/**
 * Serialize dictionary content and its shared literal Huffman table
 * (128 bytes, from {@link trainDictHuf}) into the `.zxd` file format.
 * The stored dictionary ID covers both content and table.
 * @param {Buffer} content
 * @param {Buffer} hufLengths - 128-byte packed code-lengths table.
 * @returns {Buffer} The encoded `.zxd` file.
 */
function dictSave(content, hufLengths) {
  if (!Buffer.isBuffer(content) || !Buffer.isBuffer(hufLengths)) {
    throw new TypeError("content and hufLengths must be Buffers");
  }
  return native.dictSave(content, hufLengths);
}

/**
 * Train the shared literal Huffman table for an already-trained dictionary.
 * Compresses the samples with the dictionary and derives canonical code
 * lengths from the real post-LZ literal distribution.
 * @param {Buffer[]} samples - Training corpus (typically the same as {@link trainDict}).
 * @param {Buffer} dict - Trained dictionary content.
 * @returns {Buffer} 128-byte packed table for {@link dictSave} / `options.dictHuf`.
 */
function trainDictHuf(samples, dict) {
  if (!Array.isArray(samples)) {
    throw new TypeError("samples must be an array of Buffers");
  }
  if (!Buffer.isBuffer(dict)) {
    throw new TypeError("dict must be a Buffer");
  }
  const bufs = samples.map((s, i) => {
    if (Buffer.isBuffer(s)) return s;
    if (s instanceof Uint8Array)
      return Buffer.from(s.buffer, s.byteOffset, s.byteLength);
    throw new TypeError(`samples[${i}] must be a Buffer or Uint8Array`);
  });
  return native.trainDictHuf(bufs, dict);
}

/**
 * Return the 128-byte shared Huffman table stored in a `.zxd` file,
 * or `null` if the buffer is not a valid `.zxd` file.
 * @param {Buffer} zxd
 * @returns {Buffer | null}
 */
function dictHuf(zxd) {
  if (!Buffer.isBuffer(zxd)) {
    throw new TypeError("zxd must be a Buffer");
  }
  return native.dictHuf(zxd);
}

/**
 * A trained dictionary: LZ-window content plus its shared literal Huffman
 * table, bundled so callers never juggle the pair by hand.
 *
 * Create with {@link Dictionary.train} (from samples) or
 * {@link Dictionary.load} (from `.zxd` bytes), then pass the instance as
 * `options.dict` to {@link compress} / {@link decompress}, or to
 * `Seekable#setDict`.
 */
class Dictionary {
  /**
   * @param {Buffer} content - Raw LZ-window content bytes.
   * @param {Buffer} huf - 128-byte shared literal Huffman table.
   * @param {number} id - Dictionary ID binding the (content, table) pair.
   */
  constructor(content, huf, id) {
    if (
      !Buffer.isBuffer(content) ||
      !Buffer.isBuffer(huf) ||
      huf.length !== 128
    ) {
      throw new TypeError(
        "Dictionary requires (content: Buffer, huf: 128-byte Buffer)",
      );
    }
    this.content = content;
    this.huf = huf;
    this.id = id >>> 0;
  }

  /**
   * Train a complete dictionary (content + shared table) from samples.
   * @param {Array<Buffer|Uint8Array>} samples
   * @returns {Dictionary}
   */
  static train(samples) {
    if (!Array.isArray(samples)) {
      throw new TypeError("samples must be an array of Buffers");
    }
    const bufs = samples.map((s, i) => {
      if (Buffer.isBuffer(s)) return s;
      if (s instanceof Uint8Array)
        return Buffer.from(s.buffer, s.byteOffset, s.byteLength);
      throw new TypeError(`samples[${i}] must be a Buffer or Uint8Array`);
    });
    return Dictionary.load(native.dictTrain(bufs));
  }

  /**
   * Parse `.zxd` bytes into a Dictionary (owned copies).
   * @param {Buffer} zxd
   * @returns {Dictionary}
   */
  static load(zxd) {
    if (!Buffer.isBuffer(zxd)) {
      throw new TypeError("zxd must be a Buffer");
    }
    const { content, huf, id } = native.dictLoad(zxd);
    return new Dictionary(content, huf, id);
  }

  /**
   * Serialize back to `.zxd` file bytes.
   * @returns {Buffer}
   */
  save() {
    return native.dictSave(this.content, this.huf);
  }
}

/**
 * Accept a Dictionary or raw (dict, dictHuf) pieces in options.
 * @returns {{dict: Buffer|undefined, dictHuf: Buffer|undefined}}
 */
function _splitDictOption(options) {
  if (options.dict instanceof Dictionary) {
    return { dict: options.dict.content, dictHuf: options.dict.huf };
  }
  return {
    dict: toDictBuffer(options.dict),
    dictHuf: toDictBuffer(options.dictHuf),
  };
}

/**
 * Load and validate a `.zxd` dictionary file.
 * @param {Buffer} zxd
 * @returns {{ content: Buffer, huf: Buffer, id: number }}
 */
function dictLoad(zxd) {
  if (!Buffer.isBuffer(zxd)) {
    throw new TypeError("zxd must be a Buffer");
  }
  return native.dictLoad(zxd);
}

/**
 * Compress a Buffer using the ZXC algorithm.
 *
 * @param {Buffer} data - Buffer to compress.
 * @param {object} [options] - Compression options.
 * @param {number} [options.level=LEVEL_DEFAULT] - Compression level (1-7); an out-of-range
 *   value throws with `code === ERROR_BAD_LEVEL`.
 * @param {boolean} [options.checksum=false] - Write block checksums and the archive digest.
 * @param {boolean} [options.seekable=false] - Enable seek table for random-access decompression.
 * @param {Buffer|Uint8Array} [options.dict] - Pre-trained dictionary content (raw bytes).
 * @returns {Buffer} Compressed data.
 */
function compress(data, options = {}) {
  if (!Buffer.isBuffer(data)) {
    throw new TypeError("data must be a Buffer");
  }

  const level = options.level ?? LEVEL_DEFAULT;
  const checksum = options.checksum ?? false;
  const seekable = options.seekable ?? false;
  const favorDecodeSpeed = options.favorDecodeSpeed;
  const favorEncodeSpeed = options.favorEncodeSpeed;
  const { dict, dictHuf } = _splitDictOption(options);

  return native.compress(
    data,
    level,
    checksum,
    seekable,
    dict,
    dictHuf,
    favorDecodeSpeed,
    favorEncodeSpeed,
  );
}

/**
 * Returns the original decompressed size from a ZXC compressed buffer.
 * Reads the footer without performing decompression.
 *
 * @param {Buffer} data - Compressed data buffer.
 * @returns {number} Original uncompressed size in bytes, or 0 if invalid.
 */
function getDecompressedSize(data) {
  if (!Buffer.isBuffer(data)) {
    throw new TypeError("data must be a Buffer");
  }
  return native.getDecompressedSize(data);
}

/**
 * Reads a frame's header and footer, without decoding. The frame must span
 * all of `data`: concatenated archives throw, getDecompressedSize gives their
 * total.
 *
 * @param {Buffer} data - Compressed data buffer.
 * @returns {FrameInfo} The declared fields; `digest` is a BigInt, 0n without checksums.
 * @throws {Error} On an invalid frame, with the zxc error name and `code`.
 */
function getFrameInfo(data) {
  if (!Buffer.isBuffer(data)) {
    throw new TypeError("data must be a Buffer");
  }
  return native.getFrameInfo(data);
}

/** `options.maxOutputSize`, or Infinity when absent. */
function _readMaxOutput(options) {
  const max = options.maxOutputSize;
  if (max === undefined || max === null) return Infinity;
  if (!Number.isSafeInteger(max) || max < 0) {
    throw new RangeError("maxOutputSize must be an integer in [0, 2^53)");
  }
  return max;
}

function _checkOutputSize(size, max) {
  if (size > max) {
    throw new Error(
      `zxc: decompressed size (${size} bytes) exceeds maxOutputSize (${max})`,
    );
  }
}

/**
 * Decompress a ZXC compressed Buffer.
 *
 * @param {Buffer} data - Compressed data.
 * @param {object} [options] - Decompression options.
 * @param {number} [options.size] - Expected decompressed size. If omitted, read from header.
 * @param {boolean} [options.checksum=true] - Verify the checksums the archive carries.
 * @param {Buffer|Uint8Array} [options.dict] - Pre-trained dictionary content (raw bytes).
 * @param {number} [options.maxOutputSize] - Refuse a larger size, read from the footer or
 *   given as `size`, before allocating. No limit by default.
 * @returns {Buffer} Decompressed data.
 */
function decompress(data, options = {}) {
  if (!Buffer.isBuffer(data)) {
    throw new TypeError("data must be a Buffer");
  }

  const checksum = options.checksum ?? true;
  const { dict, dictHuf } = _splitDictOption(options);
  const maxOutput = _readMaxOutput(options);

  let size = options.size;
  if (size === undefined) {
    size = getDecompressedSize(data);
  }
  _checkOutputSize(size, maxOutput);

  return native.decompress(data, size, checksum, dict, dictHuf);
}

/**
 * Reusable compression context: one archive per `compress()` call, buffers
 * carved once. Options: `level`, `checksum`, `dict`, `dictHuf`; a dictionary
 * applies to every call. The options are set on the native context at
 * construction: a `level` outside 1-7 throws with `code === ERROR_BAD_LEVEL`.
 * Not thread-safe;
 * `close()` when done.
 *
 * @example
 *   const cctx = new zxc.Cctx({ level: zxc.LEVEL_DEFAULT, dict });
 *   const archives = payloads.map((p) => cctx.compress(p));
 *   cctx.close();
 */
class Cctx extends native.Cctx {
  constructor(options = {}) {
    const { dict, dictHuf } = _splitDictOption(options);
    super({ ...options, dict, dictHuf });
  }
}

/**
 * Reusable decompression context, mirroring {@link Cctx}. Options:
 * `checksum` (verifies by default), `dict`, `dictHuf`, `maxOutputSize`.
 *
 * @example
 *   const dctx = new zxc.Dctx({ dict });
 *   const payloads = archives.map((a) => dctx.decompress(a));
 *   dctx.close();
 */
class Dctx extends native.Dctx {
  #maxOutput;

  constructor(options = {}) {
    const { dict, dictHuf } = _splitDictOption(options);
    const maxOutput = _readMaxOutput(options);
    super({ ...options, dict, dictHuf });
    this.#maxOutput = maxOutput;
  }

  decompress(data) {
    if (this.#maxOutput !== Infinity && ArrayBuffer.isView(data)) {
      _checkOutputSize(native.getDecompressedSize(data), this.#maxOutput);
    }
    return super.decompress(data);
  }
}

/**
 * Push-based, single-threaded compression stream.
 *
 * The Node.js counterpart of the C `zxc_cstream`. Use it when you cannot
 * block on a `FILE*` (event loops, web frameworks, network protocols).
 * Options: `level`, `checksum`, `blockSize`, `favorDecodeSpeed`,
 * `favorEncodeSpeed`; an invalid `level`, `blockSize`, or speed-bias option
 * throws with `code === ERROR_BAD_LEVEL` / `ERROR_BAD_BLOCK_SIZE` /
 * `ERROR_BAD_PARAM`.
 *
 * @example
 *   const cs = new zxc.CStream({ level: zxc.LEVEL_DEFAULT, checksum: true });
 *   const chunks = [];
 *   for await (const part of source) chunks.push(cs.compress(part));
 *   chunks.push(cs.end());
 *   cs.close();
 *   sink.write(Buffer.concat(chunks));
 */
const CStream = native.CStream;

/**
 * Push-based, single-threaded decompression stream.
 *
 * @example
 *   const ds = new zxc.DStream();
 *   for await (const part of compressed) sink.write(ds.decompress(part));
 *   if (!ds.finished()) throw new Error('truncated');
 *   ds.close();
 */
const DStream = native.DStream;

/**
 * Handle on a seekable ZXC archive, suitable for random-access
 * decompression of byte ranges.
 *
 * The constructor takes a compressed Buffer (must carry an embedded seek
 * table - produce one by passing `{ seekable: true }` to `compress`). The
 * Buffer is copied into the addon's heap and kept alive for the lifetime
 * of the handle; call `.close()` to release both the native handle and
 * the copy. Checksums are verified unless `setChecksum(false)` is called.
 *
 * @example
 *   const s = new zxc.Seekable(compressedBuf);
 *   try {
 *     const slice = s.decompressRange(1024, 4096);
 *     console.log(`first 16 bytes: ${slice.subarray(0, 16).toString('hex')}`);
 *   } finally {
 *     s.close();
 *   }
 */
class Seekable extends native.Seekable {
  /**
   * @param {Dictionary|Buffer|Uint8Array} dict
   * @param {Buffer|Uint8Array} [dictHuf] - Ignored when `dict` is a {@link Dictionary}.
   */
  setDict(dict, dictHuf) {
    return dict instanceof Dictionary
      ? super.setDict(dict.content, dict.huf)
      : super.setDict(dict, dictHuf);
  }
}

/**
 * Encoded byte size of a seek table covering `numBlocks` data blocks.
 * Use this to size a destination buffer for {@link writeSeekTable}.
 * @param {number} numBlocks
 * @returns {number}
 */
function seekTableSize(numBlocks) {
  if (typeof numBlocks !== "number" || numBlocks < 0) {
    throw new TypeError("numBlocks must be a non-negative number");
  }
  return native.seekTableSize(numBlocks);
}

/**
 * Low-level: write a seek table (header + entries) for the given
 * per-block on-disk compressed sizes.
 *
 * Most callers do not need this directly; the buffer and streaming APIs
 * emit a seek table when `seekable: true` is set.
 *
 * @param {number[]} compSizes - Per-block compressed sizes, in order.
 * @returns {Buffer} The encoded seek table.
 */
function writeSeekTable(compSizes) {
  if (!Array.isArray(compSizes) || compSizes.length === 0) {
    throw new TypeError("compSizes must be a non-empty array of numbers");
  }
  return native.writeSeekTable(compSizes);
}

// =============================================================================
// stream.Transform adapters over the push streaming API
// =============================================================================

/**
 * Returns true if `buf` starts with the ZXC file magic word.
 *
 * Useful for content-type sniffing in containers / object stores that need
 * to dispatch on media type (e.g. OCI). Cheap and side-effect free; does
 * not validate the rest of the header or the footer.
 *
 * Magic word identifying a ZXC file frame: little-endian 0x9CB02EF5.
 *
 * @param {Buffer|Uint8Array} buf
 * @returns {boolean}
 */
function detectZxc(buf) {
  if (!buf || buf.length < 4) return false;
  return (
    buf[0] === 0xf5 && buf[1] === 0x2e && buf[2] === 0xb0 && buf[3] === 0x9c
  );
}

/**
 * A Node.js `stream.Transform` that compresses bytes through a ZXC frame.
 *
 * @example
 *   const fs = require('node:fs');
 *   const { pipeline } = require('node:stream/promises');
 *   await pipeline(
 *     fs.createReadStream('input.bin'),
 *     zxc.createCompressStream({ level: zxc.LEVEL_DEFAULT }),
 *     fs.createWriteStream('output.zxc'),
 *   );
 */
class CompressStream extends Transform {
  constructor(options = {}) {
    const {
      level,
      checksum,
      blockSize,
      favorDecodeSpeed,
      favorEncodeSpeed,
      ...transformOpts
    } = options;
    super(transformOpts);
    this._cs = new CStream({
      ...(level === undefined ? {} : { level }),
      ...(checksum === undefined ? {} : { checksum }),
      ...(blockSize === undefined ? {} : { blockSize }),
      ...(favorDecodeSpeed === undefined ? {} : { favorDecodeSpeed }),
      ...(favorEncodeSpeed === undefined ? {} : { favorEncodeSpeed }),
    });
  }

  _transform(chunk, encoding, callback) {
    try {
      const enc = typeof encoding === "string" ? encoding : "utf8";
      const buf = Buffer.isBuffer(chunk) ? chunk : Buffer.from(chunk, enc);
      const out = this._cs.compress(buf);
      if (out.length > 0) this.push(out);
      callback();
    } catch (err) {
      callback(err);
    }
  }

  _flush(callback) {
    try {
      const tail = this._cs.end();
      if (tail.length > 0) this.push(tail);
      this._cs.close();
      callback();
    } catch (err) {
      callback(err);
    }
  }

  _destroy(err, callback) {
    this._cs.close();
    callback(err);
  }
}

/**
 * A Node.js `stream.Transform` that decompresses ZXC frames: concatenated
 * archives decode as one stream.
 *
 * Emits `'error'` with code `'ZXC_TRUNCATED'` if the input ends before the
 * footer is reached.
 *
 * @example
 *   const fs = require('node:fs');
 *   const { pipeline } = require('node:stream/promises');
 *   await pipeline(
 *     fs.createReadStream('input.zxc'),
 *     zxc.createDecompressStream(),
 *     fs.createWriteStream('output.bin'),
 *   );
 */
class DecompressStream extends Transform {
  constructor(options = {}) {
    const { checksum, ...transformOpts } = options;
    super(transformOpts);
    this._ds = new DStream({
      ...(checksum === undefined ? {} : { checksum }),
    });
  }

  _transform(chunk, encoding, callback) {
    try {
      const enc = typeof encoding === "string" ? encoding : "utf8";
      const buf = Buffer.isBuffer(chunk) ? chunk : Buffer.from(chunk, enc);
      const out = this._ds.decompress(buf);
      if (out.length > 0) this.push(out);
      callback();
    } catch (err) {
      callback(err);
    }
  }

  _flush(callback) {
    try {
      // An error kept behind the last output surfaces here, not as truncation.
      this._ds.decompress(Buffer.alloc(0));
      if (!this._ds.finished()) {
        const err = new Error(
          "zxc: input drained before footer (truncated frame)",
        );
        err.code = "ZXC_TRUNCATED";
        this._ds.close();
        callback(err);
        return;
      }
      this._ds.close();
      callback();
    } catch (err) {
      callback(err);
    }
  }

  _destroy(err, callback) {
    this._ds.close();
    callback(err);
  }
}

/**
 * Factory matching the `zlib.createGzip()` convention.
 * @param {object} [options]
 * @returns {CompressStream}
 */
function createCompressStream(options) {
  return new CompressStream(options);
}

/**
 * Factory matching the `zlib.createGunzip()` convention.
 * @param {object} [options]
 * @returns {DecompressStream}
 */
function createDecompressStream(options) {
  return new DecompressStream(options);
}

module.exports = {
  // Functions
  compress,
  decompress,
  compressBound,
  estimateCctxMemory,
  getDecompressedSize,
  getFrameInfo,

  // Dictionary API
  trainDict,
  dictId,
  getDictId,
  requiresDict,
  dictGetId,
  dictSave,
  dictLoad,
  trainDictHuf,
  dictHuf,
  Dictionary,

  // Reusable contexts
  Cctx,
  Dctx,

  // Push streaming classes
  CStream,
  DStream,

  // Seekable random-access decompression
  Seekable,
  seekTableSize,
  writeSeekTable,

  // stream.Transform adapters
  CompressStream,
  DecompressStream,
  createCompressStream,
  createDecompressStream,
  detectZxc,

  // Library info helpers
  minLevel,
  maxLevel,
  defaultLevel,
  libraryVersion,

  // Constants
  LEVEL_FASTEST,
  LEVEL_FAST,
  LEVEL_DEFAULT,
  LEVEL_BALANCED,
  LEVEL_COMPACT,
  LEVEL_DENSITY,
  LEVEL_ULTRA,
  FAVOR_DECODE_SPEED_DEFAULT,
  FAVOR_DECODE_SPEED_MAX,

  // Error handling
  errorName,
  ERROR_MEMORY,
  ERROR_DST_TOO_SMALL,
  ERROR_SRC_TOO_SMALL,
  ERROR_BAD_MAGIC,
  ERROR_BAD_VERSION,
  ERROR_BAD_HEADER,
  ERROR_BAD_CHECKSUM,
  ERROR_CORRUPT_DATA,
  ERROR_BAD_OFFSET,
  ERROR_OVERFLOW,
  ERROR_IO,
  ERROR_NULL_INPUT,
  ERROR_BAD_BLOCK_TYPE,
  ERROR_BAD_BLOCK_SIZE,
  ERROR_DICT_REQUIRED,
  ERROR_DICT_MISMATCH,
  ERROR_DICT_TOO_LARGE,
  ERROR_BAD_LEVEL,
  ERROR_DICT_UNSUPPORTED,
  ERROR_BAD_PARAM,
};
