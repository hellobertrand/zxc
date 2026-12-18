// SPDX-License-Identifier: BSD-3-Clause
// ZXC - High-performance lossless compression
//
// Copyright (c) Bertrand Lebonnois and contributors.

package zxc

/*
#include "zxc.h"
*/
import "C"
import (
	"runtime"
	"unsafe"
)

// ============================================================================
// Block API (single block, no file framing)
// ============================================================================

// CompressBlockBound returns the maximum compressed size for a single block
// of inputSize bytes (no file framing, no EOF, no footer).
func CompressBlockBound(inputSize int) uint64 {
	if inputSize < 0 {
		return 0
	}
	return uint64(C.zxc_compress_block_bound(C.size_t(inputSize)))
}

// DecompressBlockBound returns the minimum destination buffer size required
// by [Dctx.DecompressBlock] for a block of uncompressedSize bytes.
//
// The fast decoder uses speculative wild-copy writes and needs a small tail
// pad beyond the declared uncompressed size. Callers that cannot oversize
// their destination buffer should use [Dctx.DecompressBlockSafe] instead.
func DecompressBlockBound(uncompressedSize int) uint64 {
	if uncompressedSize < 0 {
		return 0
	}
	return uint64(C.zxc_decompress_block_bound(C.size_t(uncompressedSize)))
}

// EstimateCctxMemory estimates the peak memory of a [Cctx] compressing blocks
// of up to srcSize bytes at level, with a dictionary of dictSize bytes (0 for
// none). srcSize is raised to the 512 KiB block a Cctx carves. A per-call
// [WithDict] briefly holds two dictionary copies, not counted.
//
// Returns 0 if srcSize is not positive or too large, level is outside 1..7,
// or dictSize is negative or too large.
func EstimateCctxMemory(srcSize, level, dictSize int) uint64 {
	if srcSize <= 0 || dictSize < 0 {
		return 0
	}
	if srcSize < C.ZXC_BLOCK_SIZE_DEFAULT {
		srcSize = C.ZXC_BLOCK_SIZE_DEFAULT
	}
	return uint64(C.zxc_estimate_cctx_memory(C.size_t(srcSize), C.int(level), C.size_t(dictSize)))
}

// EstimateCctxSize returns [EstimateCctxMemory](srcSize, level, 0).
//
// Deprecated: Use [EstimateCctxMemory], which also accounts for a dictionary.
func EstimateCctxSize(srcSize, level int) uint64 {
	return EstimateCctxMemory(srcSize, level, 0)
}

// Cctx is a reusable compression context for the Block API.
//
// It wraps an opaque C handle that is freed by [Cctx.Close]. Create with
// [NewCctx] and always defer a call to Close to release the native memory.
// A context dropped without Close is freed by a finalizer, but only once the
// garbage collector runs, which native memory alone never triggers.
//
// Cctx is not safe for concurrent use; one goroutine per context.
type Cctx struct {
	ptr *C.zxc_cctx

	// Creation-time settings, used as the fallback for CompressBlock calls
	// that do not override them explicitly.
	level            Level
	checksum         bool
	favorDecodeSpeed int
	favorEncodeSpeed bool
	dict             []byte
	dictHuf          []byte
	// The native context holds a per-call dictionary instead of the
	// creation-time one, which the next call without one puts back.
	overridden bool
}

// NewCctx creates a new compression context.
//
// [WithLevel], [WithChecksum], [WithFavorDecodeSpeed], [WithFavorEncodeSpeed],
// [WithDict] and [WithDictHuf] become the defaults for every
// [Cctx.CompressBlock] / [Cctx.CompressBlockDestSize] call that does not
// override them. The level, speed parameters and table length are validated
// here; the context carves for a dictionary on first use.
func NewCctx(opts ...Option) (*Cctx, error) {
	o := applyOptions(opts)
	if len(o.dictHuf) > 0 && len(o.dictHuf) != HufTableSize {
		return nil, ErrBadHufTable
	}
	ptr := C.zxc_create_cctx()
	if ptr == nil {
		return nil, ErrMemory
	}
	// The level and speed bias are refused here rather than on the first call.
	// Block size is left at the library default. The context copies the dictionary.
	if err := setCParam(ptr, C.ZXC_C_LEVEL, int64(o.level)); err != nil {
		C.zxc_free_cctx(ptr)
		return nil, err
	}
	if err := setSpeedParams(ptr, o.favorDecodeSpeed, o.favorEncodeSpeed); err != nil {
		C.zxc_free_cctx(ptr)
		return nil, err
	}
	if err := attachCompressDict(ptr, o); err != nil {
		C.zxc_free_cctx(ptr)
		return nil, err
	}
	c := &Cctx{
		ptr:              ptr,
		level:            o.level,
		checksum:         o.checksum,
		favorDecodeSpeed: o.favorDecodeSpeed,
		favorEncodeSpeed: o.favorEncodeSpeed,
		dict:             o.dict,
		dictHuf:          o.dictHuf,
	}
	runtime.SetFinalizer(c, (*Cctx).Close)
	return c, nil
}

// Close releases the native resources held by the context. Safe to call
// multiple times.
func (c *Cctx) Close() error {
	if c == nil || c.ptr == nil {
		return nil
	}
	C.zxc_free_cctx(c.ptr)
	c.ptr = nil
	runtime.SetFinalizer(c, nil)
	return nil
}

func (c *Cctx) prepareBlock(opts []Option) error {
	// Merge per-call options over the creation-time settings, then set the
	// result on the native context for this call.
	o := applyOptions(opts)
	if !o.levelSet {
		o.level = c.level
	}
	if !o.checksumSet {
		o.checksum = c.checksum
	}
	if !o.favorDecodeSpeedSet && !(o.favorEncodeSpeedSet && o.favorEncodeSpeed) {
		o.favorDecodeSpeed = c.favorDecodeSpeed
	}
	if !o.favorEncodeSpeedSet && !(o.favorDecodeSpeedSet && o.favorDecodeSpeed != 0) {
		o.favorEncodeSpeed = c.favorEncodeSpeed
	}
	o.inheritDict(c.dict, c.dictHuf)
	if err := setCParam(c.ptr, C.ZXC_C_LEVEL, int64(o.level)); err != nil {
		return err
	}
	if err := setCParam(c.ptr, C.ZXC_C_CHECKSUM, boolParam(o.checksum)); err != nil {
		return err
	}
	if err := setSpeedParams(c.ptr, o.favorDecodeSpeed, o.favorEncodeSpeed); err != nil {
		return err
	}
	if override := o.dictSet || o.dictHufSet; override || c.overridden {
		if err := attachCompressDict(c.ptr, o); err != nil {
			return err
		}
		c.overridden = override
	}
	return nil
}

// CompressBlock compresses a single block using the context. Output format
// is [block_header(8B) + payload (+ optional checksum 4B)]. Use
// [CompressBlockBound] to size dst.
//
// Per-call [WithLevel] / [WithChecksum] / [WithFavorDecodeSpeed] /
// [WithFavorEncodeSpeed] override the values given to [NewCctx]; when omitted,
// the creation-time settings apply. Enabling one speed-bias option per call
// clears an inherited opposite speed-bias option, while enabling both in the
// same call returns [ErrBadParam].
// [WithDict]/[WithDictHuf] fall back to [NewCctx]'s, except that a per-call
// [WithDict] takes only the table given with it. A block carries no
// dictionary id, so pass the same pair to [Dctx.DecompressBlock]. Nor does it say
// whether it has a checksum, off by default: enable [WithChecksum] on both sides
// or neither.
func (c *Cctx) CompressBlock(src, dst []byte, opts ...Option) (int, error) {
	if c == nil || c.ptr == nil {
		return 0, ErrNullInput
	}
	if len(src) == 0 {
		return 0, ErrSrcTooSmall
	}
	if len(dst) == 0 {
		return 0, ErrDstTooSmall
	}

	if err := c.prepareBlock(opts); err != nil {
		return 0, err
	}

	n := C.zxc_compress_block(
		c.ptr,
		unsafe.Pointer(&src[0]),
		C.size_t(len(src)),
		unsafe.Pointer(&dst[0]),
		C.size_t(len(dst)),
	)
	runtime.KeepAlive(c)
	if n < 0 {
		return 0, errorFromCode(n)
	}
	return int(n), nil
}

// CompressBlockDestSize compresses as much of src as fits in dst into a single
// block (fixed-output compression).
//
// It returns written (compressed block size, <= len(dst)) and consumed (number
// of input bytes held by the block, <= len(src)). Decode with
// [Dctx.DecompressBlock] or [Dctx.DecompressBlockSafe], using consumed as the
// decompressed size.
func (c *Cctx) CompressBlockDestSize(src, dst []byte, opts ...Option) (written, consumed int, err error) {
	if c == nil || c.ptr == nil {
		return 0, 0, ErrNullInput
	}
	if len(src) == 0 {
		return 0, 0, ErrSrcTooSmall
	}
	if len(dst) == 0 {
		return 0, 0, ErrDstTooSmall
	}

	if err := c.prepareBlock(opts); err != nil {
		return 0, 0, err
	}

	srcSize := C.size_t(len(src))
	n := C.zxc_compress_block_destsize(
		c.ptr,
		unsafe.Pointer(&src[0]),
		&srcSize,
		unsafe.Pointer(&dst[0]),
		C.size_t(len(dst)),
	)
	runtime.KeepAlive(c)
	if n < 0 {
		return 0, 0, errorFromCode(n)
	}
	return int(n), int(srcSize), nil
}

// Dctx is a reusable decompression context for the Block API. Always defer a
// call to [Dctx.Close]; as with [Cctx], a finalizer is only a safety net.
//
// Dctx is not safe for concurrent use; one goroutine per context.
type Dctx struct {
	ptr *C.zxc_dctx

	// Creation-time settings, used by decode calls that do not carry their own.
	checksum bool
	dict     []byte
	dictHuf  []byte
	// See Cctx.overridden.
	overridden bool
}

// NewDctx creates a new decompression context.
//
// [WithChecksum], [WithDict] and [WithDictHuf] become the defaults for every
// decode call that does not override them, mirroring [NewCctx]. Unlike frame
// decoding, verification is off unless requested: see [Dctx.DecompressBlock].
func NewDctx(opts ...Option) (*Dctx, error) {
	o := applyOptions(opts)
	if len(o.dictHuf) > 0 && len(o.dictHuf) != HufTableSize {
		return nil, ErrBadHufTable
	}
	ptr := C.zxc_create_dctx()
	if ptr == nil {
		return nil, ErrMemory
	}
	if err := attachDecompressDict(ptr, o); err != nil {
		C.zxc_free_dctx(ptr)
		return nil, err
	}
	d := &Dctx{ptr: ptr, checksum: o.checksum, dict: o.dict, dictHuf: o.dictHuf}
	runtime.SetFinalizer(d, (*Dctx).Close)
	return d, nil
}

// inheritDict falls back to a context's creation-time dictionary. Its table
// belongs to it, so a call's own dictionary never pairs with that table.
func (o *options) inheritDict(dict, huf []byte) {
	if o.dictSet {
		return
	}
	o.dict = dict
	if !o.dictHufSet {
		o.dictHuf = huf
	}
}

// prepare sets a decode call's options on the native context: the checksum
// flag, and the dictionary when the call carries one or the previous call did
// (the creation-time one is put back).
func (d *Dctx) prepare(opts []Option) error {
	o := applyOptions(opts)
	if !o.checksumSet {
		o.checksum = d.checksum
	}
	o.inheritDict(d.dict, d.dictHuf)
	if err := setDParam(d.ptr, C.ZXC_D_CHECKSUM, boolParam(o.checksum)); err != nil {
		return err
	}
	if override := o.dictSet || o.dictHufSet; override || d.overridden {
		if err := attachDecompressDict(d.ptr, o); err != nil {
			return err
		}
		d.overridden = override
	}
	return nil
}

// Close releases the native resources held by the context.
func (d *Dctx) Close() error {
	if d == nil || d.ptr == nil {
		return nil
	}
	C.zxc_free_dctx(d.ptr)
	d.ptr = nil
	runtime.SetFinalizer(d, nil)
	return nil
}

// DecompressBlock decompresses a single block produced by
// [Cctx.CompressBlock].
//
// dst should be at least [DecompressBlockBound](uncompressedSize) to enable
// the fast decode path. For a strictly-sized destination buffer use
// [Dctx.DecompressBlockSafe] instead. [WithDict]/[WithDictHuf] fall back to
// [NewDctx]'s, except that a per-call [WithDict] takes only the table given with
// it, and must match those used at compression: a block carries no
// dictionary id. Nor does it say whether it has a checksum, so nothing is
// verified by default: enable [WithChecksum] on both sides or neither.
func (d *Dctx) DecompressBlock(src, dst []byte, opts ...Option) (int, error) {
	if d == nil || d.ptr == nil {
		return 0, ErrNullInput
	}
	if len(src) == 0 {
		return 0, ErrSrcTooSmall
	}
	if len(dst) == 0 {
		return 0, ErrDstTooSmall
	}

	if err := d.prepare(opts); err != nil {
		return 0, err
	}

	n := C.zxc_decompress_block(
		d.ptr,
		unsafe.Pointer(&src[0]),
		C.size_t(len(src)),
		unsafe.Pointer(&dst[0]),
		C.size_t(len(dst)),
	)
	runtime.KeepAlive(d)
	if n < 0 {
		return 0, errorFromCode(n)
	}
	return int(n), nil
}

// DecompressBlockSafe is a strict-sized variant of [Dctx.DecompressBlock]:
// it accepts a destination buffer sized exactly to the uncompressed length,
// with no tail-pad required. Slightly slower than the fast path; output is
// bit-identical. Takes the same [WithChecksum] and [WithDict]/[WithDictHuf]; a
// dictionary decodes through the bounce path, so dst may hold more than the
// strict tail.
func (d *Dctx) DecompressBlockSafe(src, dst []byte, opts ...Option) (int, error) {
	if d == nil || d.ptr == nil {
		return 0, ErrNullInput
	}
	if len(src) == 0 {
		return 0, ErrSrcTooSmall
	}
	if len(dst) == 0 {
		return 0, ErrDstTooSmall
	}

	if err := d.prepare(opts); err != nil {
		return 0, err
	}

	n := C.zxc_decompress_block_safe(
		d.ptr,
		unsafe.Pointer(&src[0]),
		C.size_t(len(src)),
		unsafe.Pointer(&dst[0]),
		C.size_t(len(dst)),
	)
	runtime.KeepAlive(d)
	if n < 0 {
		return 0, errorFromCode(n)
	}
	return int(n), nil
}
