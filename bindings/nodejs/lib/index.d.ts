// SPDX-License-Identifier: BSD-3-Clause
/*
 * ZXC - High-performance lossless compression
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */

/** Fastest compression, best for real-time applications. */
export const LEVEL_FASTEST: number;
/** Fast compression, good for real-time applications. */
export const LEVEL_FAST: number;
/** Recommended: ratio > LZ4, decode speed > LZ4. */
export const LEVEL_DEFAULT: number;
/** Good ratio, good decode speed. */
export const LEVEL_BALANCED: number;
/** High density. Best for storage/firmware/assets. */
export const LEVEL_COMPACT: number;
/** High density: Huffman-coded literals on top of COMPACT. */
export const LEVEL_DENSITY: number;
/** Maximum density: Huffman-coded literals and sequence tokens (level 7 / ULTRA). */
export const LEVEL_ULTRA: number;
/** Default favorDecodeSpeed budget in percent (25). */
export const FAVOR_DECODE_SPEED_DEFAULT: number;
/** Maximum favorDecodeSpeed budget in percent (100). */
export const FAVOR_DECODE_SPEED_MAX: number;

/** Memory allocation failure. */
export const ERROR_MEMORY: number;
/** Destination buffer too small. */
export const ERROR_DST_TOO_SMALL: number;
/** Source buffer too small or truncated input. */
export const ERROR_SRC_TOO_SMALL: number;
/** Invalid magic word in file header. */
export const ERROR_BAD_MAGIC: number;
/** Unsupported file format version. */
export const ERROR_BAD_VERSION: number;
/** Corrupted or invalid header (checksum mismatch). */
export const ERROR_BAD_HEADER: number;
/** A block's decoded bytes fail its checksum, or the archive digest mismatches. */
export const ERROR_BAD_CHECKSUM: number;
/** Corrupted compressed data. */
export const ERROR_CORRUPT_DATA: number;
/** Invalid match offset during decompression. */
export const ERROR_BAD_OFFSET: number;
/** Buffer overflow detected during processing. */
export const ERROR_OVERFLOW: number;
/** Read/write/seek failure on file. */
export const ERROR_IO: number;
/** Required input pointer is NULL. */
export const ERROR_NULL_INPUT: number;
/** Unknown or unexpected block type. */
export const ERROR_BAD_BLOCK_TYPE: number;
/** Invalid block size. */
export const ERROR_BAD_BLOCK_SIZE: number;
/** File requires a dictionary but none was provided. */
export const ERROR_DICT_REQUIRED: number;
/** Provided dictionary ID does not match the file header. */
export const ERROR_DICT_MISMATCH: number;
/** Dictionary exceeds maximum allowed size. */
export const ERROR_DICT_TOO_LARGE: number;
/** Compression level not supported: outside 1-7 on a context or stream. */
export const ERROR_BAD_LEVEL: number;
/** Dictionary not supported by this context's workspace (static contexts). */
export const ERROR_DICT_UNSUPPORTED: number;
/** Unknown context parameter, or value out of its bounds (e.g. a checksum
 *  flag that is neither 0 nor 1 at the C level). */
export const ERROR_BAD_PARAM: number;

export interface CompressOptions {
  /** Compression level (1-7). Defaults to LEVEL_DEFAULT; an out-of-range
   *  value throws with `code === ERROR_BAD_LEVEL`. */
  level?: number;
  /** Write block checksums and the archive digest. Defaults to false. */
  checksum?: boolean;
  /** Enable seek table for random-access decompression. Defaults to false. */
  seekable?: boolean;
  /** Pre-trained dictionary: a {@link Dictionary} instance, or raw content
   *  bytes. Defaults to none. */
  dict?: Dictionary | Buffer | Uint8Array;
  /** Shared literal Huffman table (128 bytes, from {@link trainDictHuf} or
   *  {@link dictHuf}). Ignored without `dict`, and ignored when `dict` is a
   *  {@link Dictionary} (which carries its own table). */
  dictHuf?: Buffer | Uint8Array;
  /** Favor decode speed over size at levels 3-7: allowed block growth budget
   *  in percent (1-100; 0 disables). Exclusive with `favorEncodeSpeed`. */
  favorDecodeSpeed?: number;
  /** Favor encode speed over size at levels 3-7. Exclusive with
   *  `favorDecodeSpeed`. */
  favorEncodeSpeed?: boolean;
}

export interface DecompressOptions {
  /** Expected decompressed size. If omitted, read from header. */
  size?: number;
  /** Verify the checksums the archive carries. Defaults to true. */
  checksum?: boolean;
  /** Pre-trained dictionary: a {@link Dictionary} instance, or raw content
   *  bytes. Required when the archive references a dictionary. */
  dict?: Dictionary | Buffer | Uint8Array;
  /** Shared literal Huffman table (128 bytes) when the archive was compressed
   *  with one (the dictionary ID binds the pair). Ignored when `dict` is a
   *  {@link Dictionary}. */
  dictHuf?: Buffer | Uint8Array;
  /** Refuse a larger size, read from the footer or given as `size`, before
   *  allocating. No limit by default. */
  maxOutputSize?: number;
}

/**
 * Returns the maximum compressed size for a given input size.
 * Useful for pre-allocating output buffers.
 */
export function compressBound(inputSize: number): number;

/**
 * Estimates peak memory of a {@link Cctx} compressing blocks of up to
 * `srcSize` bytes at `level`, with a dictionary of `dictSize` bytes (0 for none).
 *
 * Non-zero `srcSize` is raised to the 512 KiB default block size carved by
 * `Cctx`. Returns 0 if `srcSize` is not positive or too large, `level` is
 * outside 1..7, or `dictSize` is negative or too large.
 */
export function estimateCctxMemory(
  srcSize: number,
  level?: number,
  dictSize?: number,
): number;

/**
 * Compress a Buffer using the ZXC algorithm.
 */
export function compress(data: Buffer, options?: CompressOptions): Buffer;

/**
 * Returns the original decompressed size from a ZXC compressed buffer, summed
 * over concatenated archives. Reads the footers without decompressing.
 */
export function getDecompressedSize(data: Buffer): number;

/** What a frame's header and footer declare (see getFrameInfo). */
export interface FrameInfo {
  decompressedSize: number;
  compressedSize: number;
  /** Archive digest; 0n when hasChecksum is false. */
  digest: bigint;
  blockSize: number;
  /** Dictionary the frame needs; 0 for none. */
  dictId: number;
  formatVersion: number;
  hasChecksum: boolean;
  hasSeekTable: boolean;
}

/**
 * Reads a frame's header and footer, without decoding. The frame must span
 * all of `data`: concatenated archives throw, getDecompressedSize gives their
 * total. Throws on an invalid frame.
 */
export function getFrameInfo(data: Buffer): FrameInfo;

/**
 * Decompress a ZXC compressed Buffer.
 */
export function decompress(data: Buffer, options?: DecompressOptions): Buffer;

/**
 * Returns a human-readable name for a given error code.
 */
export function errorName(code: number): string;

// ---------- Pre-trained dictionary support ----------

/** Result of {@link dictLoad}. */
export interface LoadedDict {
  /** Raw dictionary content bytes. */
  content: Buffer;
  /** 128-byte shared literal Huffman table. */
  huf: Buffer;
  /** 32-bit dictionary ID (binds the (content, table) pair). */
  id: number;
}

/**
 * A trained dictionary: LZ-window content plus its shared literal Huffman
 * table, bundled as one object. Pass an instance as `options.dict` to
 * {@link compress} / {@link decompress}, or to `Seekable#setDict`.
 */
export class Dictionary {
  constructor(content: Buffer, huf: Buffer, id: number);
  /** Train a complete dictionary (content + shared table) from samples. */
  static train(samples: Array<Buffer | Uint8Array>): Dictionary;
  /** Parse `.zxd` bytes into a Dictionary (owned copies). */
  static load(zxd: Buffer): Dictionary;
  /** Serialize back to `.zxd` file bytes. */
  save(): Buffer;
  /** Raw LZ-window content bytes. */
  content: Buffer;
  /** 128-byte shared literal Huffman table. */
  huf: Buffer;
  /** Dictionary ID binding the (content, table) pair. */
  id: number;
}

/**
 * Train a pre-trained dictionary from a corpus of sample buffers.
 * Improves compression ratio on small, similar payloads.
 *
 * @param samples - Non-empty array of representative sample buffers.
 * @param maxSize - Maximum dictionary content size in bytes (defaults to 65535).
 * @returns Raw dictionary content suitable for `CompressOptions.dict`.
 */
export function trainDict(
  samples: Array<Buffer | Uint8Array>,
  maxSize?: number,
): Buffer;

/** Compute the deterministic 32-bit dictionary ID for raw dictionary content. */
export function dictId(content: Buffer): number;

/**
 * Returns the dictionary ID referenced by a `.zxc` archive header, or 0 if the
 * archive does not require a dictionary. 0 is also a valid ID:
 * {@link requiresDict} tells them apart.
 */
export function getDictId(archive: Buffer): number;

/**
 * Tells whether a `.zxc` archive requires a dictionary, from its header flag
 * alone: a required dictionary may have ID 0. Only the first 16 bytes are
 * read. Throws on an invalid header.
 */
export function requiresDict(archive: Buffer): boolean;

/**
 * Returns the dictionary ID stored in a `.zxd` dictionary file, or 0 if the
 * buffer is not a valid `.zxd` file. 0 is also a valid ID: {@link dictLoad}
 * tells them apart.
 */
export function dictGetId(zxd: Buffer): number;

/**
 * Serialize dictionary content and its shared literal Huffman table
 * (128 bytes, from {@link trainDictHuf}) into the `.zxd` file format.
 * The stored dictionary ID covers both content and table.
 */
export function dictSave(content: Buffer, hufLengths: Buffer): Buffer;

/**
 * Train the shared literal Huffman table for an already-trained dictionary.
 * Returns the 128-byte packed table required by {@link dictSave} and usable
 * as `CompressOptions.dictHuf` / `DecompressOptions.dictHuf`.
 */
export function trainDictHuf(
  samples: Array<Buffer | Uint8Array>,
  dict: Buffer,
): Buffer;

/**
 * Return the 128-byte shared Huffman table stored in a `.zxd` file, or `null`
 * if the buffer is not a valid `.zxd` file.
 */
export function dictHuf(zxd: Buffer): Buffer | null;

/** Load and validate a `.zxd` dictionary file. */
export function dictLoad(zxd: Buffer): LoadedDict;

/** Returns the minimum supported compression level (currently 1). */
export function minLevel(): number;

/** Returns the maximum supported compression level (currently 7). */
export function maxLevel(): number;

/** Returns the default compression level (currently 3). */
export function defaultLevel(): number;

/**
 * Returns the version string reported by the linked native libzxc.
 * Distinct from the npm package version.
 */
export function libraryVersion(): string;

export interface CStreamOptions {
  /** Compression level (1-7). Defaults to LEVEL_DEFAULT; an out-of-range
   *  value throws with `code === ERROR_BAD_LEVEL`. */
  level?: number;
  /** Append a per-block checksum and the archive digest. Defaults to false. */
  checksum?: boolean;
  /** Block size in bytes (0 = default 512 KB). Power of 2, 4 KB – 2 MB;
   *  anything else throws with `code === ERROR_BAD_BLOCK_SIZE`. */
  blockSize?: number;
  /** Favor decode speed over size at levels 3-7 (1-100; 0 disables).
   *  Exclusive with `favorEncodeSpeed`. */
  favorDecodeSpeed?: number;
  /** Favor encode speed over size at levels 3-7. Exclusive with
   *  `favorDecodeSpeed`. */
  favorEncodeSpeed?: boolean;
}

export interface CctxOptions {
  /** Compression level (1-7). Defaults to LEVEL_DEFAULT; an out-of-range
   *  value throws with `code === ERROR_BAD_LEVEL` (no clamping). */
  level?: number;
  /** Append a per-block checksum and the archive digest. Defaults to false. */
  checksum?: boolean;
  /** A {@link Dictionary}, or raw dictionary content. */
  dict?: Dictionary | Buffer | Uint8Array;
  /** Shared literal table (128 bytes); a {@link Dictionary} carries its own. */
  dictHuf?: Buffer | Uint8Array;
  /** Favor decode speed over size at levels 3-7 (1-100; 0 disables).
   *  Exclusive with `favorEncodeSpeed`. */
  favorDecodeSpeed?: number;
  /** Favor encode speed over size at levels 3-7. Exclusive with
   *  `favorDecodeSpeed`. */
  favorEncodeSpeed?: boolean;
}

export interface DctxOptions {
  /** Verify the block checksums and archive digest when present. Defaults to true. */
  checksum?: boolean;
  /** A {@link Dictionary}, or raw dictionary content. */
  dict?: Dictionary | Buffer | Uint8Array;
  /** Shared literal table (128 bytes); a {@link Dictionary} carries its own. */
  dictHuf?: Buffer | Uint8Array;
  /** As in {@link DecompressOptions}: applies to every call. */
  maxOutputSize?: number;
}

/**
 * Reusable compression context: one archive per `compress()` call. The
 * options are set on the native context at construction and apply to every
 * call.
 */
export class Cctx {
  constructor(options?: CctxOptions);
  compress(data: Buffer): Buffer;
  close(): void;
}

/** Reusable decompression context, mirroring {@link Cctx}. */
export class Dctx {
  constructor(options?: DctxOptions);
  decompress(data: Buffer): Buffer;
  close(): void;
}

/**
 * Push-based, single-threaded compression stream.
 *
 * The Node.js counterpart of the C `zxc_cstream`. Each call to
 * `compress(buf)` returns the compressed bytes produced from that input
 * (may be empty if the bytes fit in the internal block accumulator).
 * Always call `end()` to flush the residual block, EOF marker and footer.
 */
export class CStream {
  constructor(options?: CStreamOptions);
  /** Push input and return any compressed bytes produced this call. */
  compress(data: Buffer): Buffer;
  /** Finalise the stream: residual block + EOF + file footer. */
  end(): Buffer;
  /** Release native resources. Idempotent. */
  close(): void;
  /** Suggested input chunk size in bytes. */
  inSize(): number;
  /** Suggested output chunk size in bytes. */
  outSize(): number;
}

export interface DStreamOptions {
  /** Verify the block checksums and archive digest when present. Defaults to true. */
  checksum?: boolean;
}

/**
 * Push-based, single-threaded decompression stream.
 */
export class DStream {
  constructor(options?: DStreamOptions);
  /**
   * Push compressed bytes and return any decompressed bytes produced. An error
   * that follows a frame validated in the same call is thrown by the next call,
   * that frame's output first.
   */
  decompress(data: Buffer): Buffer;
  /** True when the input so far ends on a validated footer. */
  finished(): boolean;
  /** Release native resources. Idempotent. */
  close(): void;
  /** Suggested input chunk size in bytes. */
  inSize(): number;
  /** Suggested output chunk size in bytes. */
  outSize(): number;
}

// ---------- stream.Transform adapters ----------

import { Transform, TransformOptions } from "node:stream";

/** Returns true if `buf` starts with the ZXC file magic word. */
export function detectZxc(buf: Buffer | Uint8Array): boolean;

export interface CompressStreamOptions
  extends TransformOptions, CStreamOptions {}
export interface DecompressStreamOptions
  extends TransformOptions, DStreamOptions {}

/**
 * `stream.Transform` that compresses bytes through a ZXC frame. Designed to
 * be piped between any Node Readable/Writable (fs, http, tar-stream, OCI
 * registry clients, etc.). Mirrors `zlib.createGzip()` ergonomics.
 */
export class CompressStream extends Transform {
  constructor(options?: CompressStreamOptions);
}

/**
 * `stream.Transform` that decompresses ZXC frames (concatenated archives as
 * one stream). Emits `'error'` with
 * `code === 'ZXC_TRUNCATED'` if the input ends before the footer.
 */
export class DecompressStream extends Transform {
  constructor(options?: DecompressStreamOptions);
}

export function createCompressStream(
  options?: CompressStreamOptions,
): CompressStream;
export function createDecompressStream(
  options?: DecompressStreamOptions,
): DecompressStream;

// ---------- Seekable random-access decompression ----------

/**
 * Storage-agnostic reader interface for {@link Seekable.constructor}.
 *
 * Supply this when the archive is too large to fit in a Buffer, or when
 * it lives behind a custom backend (file descriptor, HTTP range, S3, etc.).
 * `readAt` is invoked synchronously on the calling thread; do not perform
 * async I/O here. Use `fs.readSync(fd, buf, 0, buf.length, offset)` or
 * similar.
 */
export interface SeekableReader {
  /** Total size of the compressed archive in bytes. */
  size: number;
  /**
   * Fill `buf` with `buf.length` bytes starting at `offset` in the
   * archive. Throwing, returning anything but `undefined` or `buf.length`
   * (a Promise from an async function, for one), or detaching `buf` fails the
   * surrounding Seekable operation with an I/O error. `buf` starts zero-filled.
   */
  readAt(buf: Buffer, offset: number): number | void;
}

/**
 * Handle on a seekable ZXC archive.
 *
 * Two source modes:
 * - **Buffer**: pass a compressed Buffer carrying an embedded seek table
 *   (produced by `compress(..., { seekable: true })`). The Buffer is
 *   copied into the addon's heap.
 * - **Reader callback**: pass a {@link SeekableReader} to back the archive
 *   with any storage that supports positional reads (file descriptor,
 *   HTTP range, S3, custom VFS). `readAt` runs synchronously on the
 *   calling thread; this binding does not support multi-threaded
 *   decompression when a reader callback is used.
 *
 * Call `close()` to release native resources.
 *
 * A Seekable handle is single-threaded - do not share it across worker
 * threads.
 */
export class Seekable {
  constructor(compressed: Buffer);
  constructor(reader: SeekableReader);
  /** Total number of data blocks (excluding the EOF marker block). */
  numBlocks(): number;
  /** Total decompressed size of the archive in bytes. */
  decompressedSize(): number;
  /**
   * On-disk compressed size of a specific block (block header +
   * payload + optional per-block checksum), read from its seek table
   * group and checked against bounds only. Returns `null` if `blockIdx` is
   * out of range; throws if the group is unreadable or invalid, or a
   * `RangeError` if `blockIdx` is not an integer in `[0, 2**53)`.
   */
  blockCompressedSize(blockIdx: number): number | null;
  /**
   * Decompressed size of a specific block, or `null` if `blockIdx` is
   * out of range. Throws a `RangeError` if `blockIdx` is not an integer
   * in `[0, 2**53)`.
   */
  blockDecompressedSize(blockIdx: number): number | null;
  /**
   * Decompress `length` bytes starting at `offset` (in the original
   * uncompressed byte stream). Only the blocks overlapping the
   * requested range are read. Throws a `RangeError` unless both are
   * integers in `[0, 2**53)`.
   */
  decompressRange(offset: number, length: number): Buffer;
  /**
   * Attach a pre-trained dictionary to this handle. Required before
   * `decompressRange` reaches a frame compressed with a dictionary; call it
   * once per dictionary when concatenated frames use several. One no frame
   * uses throws, unless no frame needs one. The content is copied internally.
   */
  setDict(
    dict: Dictionary | Buffer | Uint8Array,
    dictHuf?: Buffer | Uint8Array,
  ): void;
  /**
   * Turns per-block checksum verification on or off.
   *
   * On by default, as in `decompress`. No effect without checksums in the
   * archive. Applies from the next call.
   */
  setChecksum(enabled: boolean): void;
  /** Release native resources. Idempotent. */
  close(): void;
}

/**
 * Encoded byte size of a seek table covering `numBlocks` data blocks.
 * Use this to size a destination buffer for {@link writeSeekTable}.
 * `numBlocks` must be an integer in `[0, 2**53)`.
 */
export function seekTableSize(numBlocks: number): number;

/**
 * Low-level: write a seek table (header + entries) for the given
 * per-block on-disk compressed sizes. Most callers do not need this -
 * the buffer and streaming APIs emit a seek table automatically when
 * `seekable: true` is set. Throws a `RangeError` on an entry that is not an
 * integer in `[0, 2**32)`.
 */
export function writeSeekTable(compSizes: number[]): Buffer;
