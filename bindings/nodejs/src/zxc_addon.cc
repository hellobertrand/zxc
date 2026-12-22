// SPDX-License-Identifier: BSD-3-Clause
/*
 * ZXC - High-performance lossless compression
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */

#include <napi.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <vector>

extern "C" {
#include "zxc.h"
#include "zxc_seekable.h"
}

static Napi::Value ThrowZxcError(Napi::Env env, int code);

// =============================================================================
// Context configuration helpers
// =============================================================================
//
// The C API carries every parameter on a context: the JS option objects
// ({ level, checksum, seekable, blockSize, dict, dictHuf }) are translated
// into setter calls on a zxc_cctx / zxc_dctx, which is then either used for
// the call (one-shot, Cctx, Dctx) or handed to a stream creator as
// configuration and freed (CStream, DStream).

using CctxPtr = std::unique_ptr<zxc_cctx, decltype(&zxc_free_cctx)>;
using DctxPtr = std::unique_ptr<zxc_dctx, decltype(&zxc_free_dctx)>;

// Each setter throws the zxc error (with its `code`) and returns false when
// the library refuses the value, so a constructor or call can bail out.
static bool SetCParam(Napi::Env env, zxc_cctx* c, zxc_cparam_t param, int64_t value) {
    const int r = zxc_cctx_set_param(c, param, value);
    if (r != ZXC_OK) {
        ThrowZxcError(env, r);
        return false;
    }
    return true;
}

// An absent (undefined or null) `level` keeps *level; anything but an integer
// (7.9, NaN, 2^32 + 5, "3") is refused as ERROR_BAD_LEVEL rather than coerced.
static bool ReadLevel(Napi::Env env, Napi::Value v, int64_t* level) {
    if (v.IsUndefined() || v.IsNull()) return true;
    const double d = v.IsNumber() ? v.As<Napi::Number>().DoubleValue()
                                  : std::numeric_limits<double>::quiet_NaN();
    if (!(std::trunc(d) == d && std::fabs(d) <= std::numeric_limits<int32_t>::max())) {
        ThrowZxcError(env, ZXC_ERROR_BAD_LEVEL);
        return false;
    }
    *level = static_cast<int64_t>(d);
    return true;
}

// An absent (undefined or null) `checksum` keeps *checksum; anything but a boolean
// is refused rather than coerced.
static bool ReadChecksum(Napi::Env env, Napi::Value v, int* checksum) {
    if (v.IsUndefined() || v.IsNull()) return true;
    if (!v.IsBoolean()) {
        Napi::TypeError::New(env, "checksum must be a boolean").ThrowAsJavaScriptException();
        return false;
    }
    *checksum = v.As<Napi::Boolean>().Value() ? 1 : 0;
    return true;
}

// An absent (undefined or null) `favorDecodeSpeed` keeps *out; anything but an
// integer is refused as ERROR_BAD_PARAM rather than coerced.
static bool ReadFavorDecodeSpeed(Napi::Env env, Napi::Value v, int64_t* out) {
    if (v.IsUndefined() || v.IsNull()) return true;
    const double d = v.IsNumber() ? v.As<Napi::Number>().DoubleValue()
                                  : std::numeric_limits<double>::quiet_NaN();
    if (!(std::trunc(d) == d && std::fabs(d) <= std::numeric_limits<int32_t>::max())) {
        ThrowZxcError(env, ZXC_ERROR_BAD_PARAM);
        return false;
    }
    *out = static_cast<int64_t>(d);
    return true;
}

// An absent (undefined or null) `favorEncodeSpeed` keeps *out; anything but a
// boolean is refused rather than coerced.
static bool ReadFavorEncodeSpeed(Napi::Env env, Napi::Value v, int* out) {
    if (v.IsUndefined() || v.IsNull()) return true;
    if (!v.IsBoolean()) {
        Napi::TypeError::New(env, "favorEncodeSpeed must be a boolean")
            .ThrowAsJavaScriptException();
        return false;
    }
    *out = v.As<Napi::Boolean>().Value() ? 1 : 0;
    return true;
}

static bool SetDParam(Napi::Env env, zxc_dctx* d, zxc_dparam_t param, int64_t value) {
    const int r = zxc_dctx_set_param(d, param, value);
    if (r != ZXC_OK) {
        ThrowZxcError(env, r);
        return false;
    }
    return true;
}

// A NULL / empty dictionary is a no-op: the context stays without one.
static bool SetCDict(Napi::Env env, zxc_cctx* c, const void* dict, size_t dict_size,
                     const void* dict_huf) {
    if (!dict || dict_size == 0) return true;
    const int r = zxc_cctx_set_dict(c, dict, dict_size, dict_huf);
    if (r != ZXC_OK) {
        ThrowZxcError(env, r);
        return false;
    }
    return true;
}

static bool SetDDict(Napi::Env env, zxc_dctx* d, const void* dict, size_t dict_size,
                     const void* dict_huf) {
    if (!dict || dict_size == 0) return true;
    const int r = zxc_dctx_set_dict(d, dict, dict_size, dict_huf);
    if (r != ZXC_OK) {
        ThrowZxcError(env, r);
        return false;
    }
    return true;
}

// node::Buffer::New aborts the process when the allocation fails, and these sizes
// can come from an unverified footer: Buffer.allocUnsafeSlow throws a RangeError.
static Napi::Buffer<uint8_t> NewBufferOrThrow(Napi::Env env, size_t size) {
    // The JS call costs about 100 ns, measurable on small payloads.
    if (size <= (size_t{1} << 20)) return Napi::Buffer<uint8_t>::New(env, size);
    Napi::Object buffer = env.Global().Get("Buffer").As<Napi::Object>();
    return buffer.Get("allocUnsafeSlow")
        .As<Napi::Function>()
        .Call(buffer, {Napi::Number::New(env, static_cast<double>(size))})
        .As<Napi::Buffer<uint8_t>>();
}

// =============================================================================
// compressBound(inputSize: number): number
// =============================================================================
static Napi::Value CompressBound(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();

    if (info.Length() < 1 || !info[0].IsNumber()) {
        Napi::TypeError::New(env, "Expected a number (inputSize)").ThrowAsJavaScriptException();
        return env.Undefined();
    }

    uint64_t input_size = info[0].As<Napi::Number>().Int64Value();
    uint64_t bound = zxc_compress_bound(static_cast<size_t>(input_size));

    return Napi::Number::New(env, static_cast<double>(bound));
}

// =============================================================================
// estimateCctxMemory(srcSize: number, level?: number, dictSize?: number): number
// =============================================================================
static Napi::Value EstimateCctxMemory(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();

    if (info.Length() < 1 || !info[0].IsNumber()) {
        Napi::TypeError::New(env, "Expected a number (srcSize)").ThrowAsJavaScriptException();
        return env.Undefined();
    }

    constexpr double kMaxExactSize = sizeof(size_t) >= 8
                                         ? 9007199254740991.0
                                         : static_cast<double>(std::numeric_limits<size_t>::max());

    bool valid = true;
    size_t src_size = 0;
    const double src_d = info[0].As<Napi::Number>().DoubleValue();
    if (std::isfinite(src_d) && std::trunc(src_d) == src_d && src_d >= 1.0 &&
        src_d <= kMaxExactSize) {
        src_size = static_cast<size_t>(src_d);
    } else {
        valid = false;
    }

    int level = ZXC_LEVEL_DEFAULT;
    if (info.Length() >= 2 && !info[1].IsUndefined()) {
        if (!info[1].IsNumber()) {
            Napi::TypeError::New(env, "Expected a number (level)").ThrowAsJavaScriptException();
            return env.Undefined();
        }
        const double level_d = info[1].As<Napi::Number>().DoubleValue();
        if (std::trunc(level_d) == level_d && level_d >= zxc_min_level() &&
            level_d <= zxc_max_level()) {
            level = static_cast<int>(level_d);
        } else {
            valid = false;
        }
    }

    size_t dict_size = 0;
    if (info.Length() >= 3 && !info[2].IsUndefined()) {
        if (!info[2].IsNumber()) {
            Napi::TypeError::New(env, "Expected a number (dictSize)").ThrowAsJavaScriptException();
            return env.Undefined();
        }
        const double dict_d = info[2].As<Napi::Number>().DoubleValue();
        if (std::isfinite(dict_d) && std::trunc(dict_d) == dict_d && dict_d >= 0.0 &&
            dict_d <= kMaxExactSize) {
            dict_size = static_cast<size_t>(dict_d);
        } else {
            valid = false;
        }
    }

    if (!valid) {
        return Napi::Number::New(env, 0);
    }

    size_t sz = src_size;
    if (sz < ZXC_BLOCK_SIZE_DEFAULT) {
        sz = ZXC_BLOCK_SIZE_DEFAULT;
    }

    const size_t est = zxc_estimate_cctx_memory(sz, level, dict_size);
    return Napi::Number::New(env, static_cast<double>(est));
}

// =============================================================================
// compress(buffer: Buffer, level?: number, checksum?: boolean, seekable?: boolean,
//          dict?: Buffer): Buffer
// =============================================================================
static Napi::Value Compress(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();

    if (info.Length() < 1 || !info[0].IsBuffer()) {
        Napi::TypeError::New(env, "Expected a Buffer as first argument")
            .ThrowAsJavaScriptException();
        return env.Undefined();
    }

    Napi::Buffer<uint8_t> src_buf = info[0].As<Napi::Buffer<uint8_t>>();
    size_t src_size = src_buf.Length();

    static const uint8_t kEmptySrc = 0;
    const void* src = src_size > 0 ? static_cast<const void*>(src_buf.Data()) : &kEmptySrc;

    int64_t level = ZXC_LEVEL_DEFAULT;
    if (!ReadLevel(env, info[1], &level)) return env.Undefined();

    int checksum = 0;
    if (!ReadChecksum(env, info[2], &checksum)) return env.Undefined();

    int seekable = 0;
    if (info.Length() >= 4 && info[3].IsBoolean()) {
        seekable = info[3].As<Napi::Boolean>().Value() ? 1 : 0;
    }

    const void* dict = nullptr;
    size_t dict_size = 0;
    if (info.Length() >= 5 && info[4].IsBuffer()) {
        Napi::Buffer<uint8_t> dict_buf = info[4].As<Napi::Buffer<uint8_t>>();
        if (dict_buf.Length() > 0) {
            dict = dict_buf.Data();
            dict_size = dict_buf.Length();
        }
    }

    const void* dict_huf = nullptr;
    if (info.Length() >= 6 && info[5].IsBuffer()) {
        Napi::Buffer<uint8_t> huf_buf = info[5].As<Napi::Buffer<uint8_t>>();
        if (huf_buf.Length() != ZXC_HUF_TABLE_SIZE) {
            Napi::TypeError::New(env, "dictHuf must be exactly 128 bytes")
                .ThrowAsJavaScriptException();
            return env.Undefined();
        }
        dict_huf = huf_buf.Data();
    }

    int64_t favor_decode_speed = 0;
    if (info.Length() >= 7 && !ReadFavorDecodeSpeed(env, info[6], &favor_decode_speed)) {
        return env.Undefined();
    }

    int favor_encode_speed = 0;
    if (info.Length() >= 8 && !ReadFavorEncodeSpeed(env, info[7], &favor_encode_speed)) {
        return env.Undefined();
    }

    uint64_t bound = zxc_compress_bound(src_size);
    // Uninitialised native scratch instead of a bound-size JS Buffer: the
    // bound is >= src_size, and a JS allocation of that size would be
    // registered as external GC memory only to be discarded after the
    // copy-slice below.
    std::unique_ptr<uint8_t[]> dst(new (std::nothrow) uint8_t[static_cast<size_t>(bound)]);
    if (!dst) {
        Napi::Error::New(env, "zxc: allocation failed for compression scratch")
            .ThrowAsJavaScriptException();
        return env.Undefined();
    }

    CctxPtr cctx(zxc_create_cctx(), &zxc_free_cctx);
    if (!cctx) {
        Napi::Error::New(env, "zxc_create_cctx failed").ThrowAsJavaScriptException();
        return env.Undefined();
    }
    if (!SetCParam(env, cctx.get(), ZXC_C_LEVEL, level) ||
        !SetCParam(env, cctx.get(), ZXC_C_CHECKSUM, checksum) ||
        !SetCParam(env, cctx.get(), ZXC_C_SEEKABLE, seekable) ||
        !SetCParam(env, cctx.get(), ZXC_C_FAVOR_DECODE_SPEED, favor_decode_speed) ||
        !SetCParam(env, cctx.get(), ZXC_C_FAVOR_ENCODE_SPEED, favor_encode_speed) ||
        !SetCDict(env, cctx.get(), dict, dict_size, dict_huf)) {
        return env.Undefined();
    }

    int64_t nwritten =
        zxc_compress_cctx(cctx.get(), src, src_size, dst.get(), static_cast<size_t>(bound));

    if (nwritten < 0) {
        auto err_code = static_cast<int>(nwritten);
        Napi::Error err = Napi::Error::New(env, zxc_error_name(err_code));
        err.Set("code", Napi::Number::New(env, err_code));
        err.ThrowAsJavaScriptException();
        return env.Undefined();
    }

    // Return a slice of the buffer with the actual size
    return Napi::Buffer<uint8_t>::Copy(env, dst.get(), static_cast<size_t>(nwritten));
}

// =============================================================================
// decompress(buffer: Buffer, decompressSize: number, checksum?: boolean,
//            dict?: Buffer): Buffer
// =============================================================================
static Napi::Value Decompress(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();

    if (info.Length() < 2 || !info[0].IsBuffer() || !info[1].IsNumber()) {
        Napi::TypeError::New(env, "Expected (Buffer, number) as arguments")
            .ThrowAsJavaScriptException();
        return env.Undefined();
    }

    Napi::Buffer<uint8_t> src_buf = info[0].As<Napi::Buffer<uint8_t>>();
    const void* src = src_buf.Data();
    size_t src_size = src_buf.Length();
    size_t decompress_size = static_cast<size_t>(info[1].As<Napi::Number>().Int64Value());

    int checksum = 1;
    if (!ReadChecksum(env, info[2], &checksum)) return env.Undefined();

    const void* dict = nullptr;
    size_t dict_size = 0;
    if (info.Length() >= 4 && info[3].IsBuffer()) {
        Napi::Buffer<uint8_t> dict_buf = info[3].As<Napi::Buffer<uint8_t>>();
        if (dict_buf.Length() > 0) {
            dict = dict_buf.Data();
            dict_size = dict_buf.Length();
        }
    }

    const void* dict_huf = nullptr;
    if (info.Length() >= 5 && info[4].IsBuffer()) {
        Napi::Buffer<uint8_t> huf_buf = info[4].As<Napi::Buffer<uint8_t>>();
        if (huf_buf.Length() != ZXC_HUF_TABLE_SIZE) {
            Napi::TypeError::New(env, "dictHuf must be exactly 128 bytes")
                .ThrowAsJavaScriptException();
            return env.Undefined();
        }
        dict_huf = huf_buf.Data();
    }

    Napi::Buffer<uint8_t> dst_buf = NewBufferOrThrow(env, decompress_size);

    static uint8_t kEmptyDst = 0;
    void* dst =
        decompress_size > 0 ? static_cast<void*>(dst_buf.Data()) : static_cast<void*>(&kEmptyDst);

    DctxPtr dctx(zxc_create_dctx(), &zxc_free_dctx);
    if (!dctx) {
        Napi::Error::New(env, "zxc_create_dctx failed").ThrowAsJavaScriptException();
        return env.Undefined();
    }
    if (!SetDParam(env, dctx.get(), ZXC_D_CHECKSUM, checksum) ||
        !SetDDict(env, dctx.get(), dict, dict_size, dict_huf)) {
        return env.Undefined();
    }

    int64_t nwritten = zxc_decompress_dctx(dctx.get(), src, src_size, dst, decompress_size);

    if (nwritten < 0) {
        auto err_code = static_cast<int>(nwritten);
        Napi::Error err = Napi::Error::New(env, zxc_error_name(err_code));
        err.Set("code", Napi::Number::New(env, err_code));
        err.ThrowAsJavaScriptException();
        return env.Undefined();
    }

    // decompress_size is an upper bound from the caller: when fewer bytes
    // were written, slice to the actual size; napi buffers are allocated
    // uninitialized, so returning the full-length buffer would expose stale
    // heap contents past nwritten.
    if (static_cast<size_t>(nwritten) == decompress_size) return dst_buf;
    return Napi::Buffer<uint8_t>::Copy(env, dst_buf.Data(), static_cast<size_t>(nwritten));
}

// =============================================================================
// getDecompressedSize(buffer: Buffer): number
// =============================================================================
static Napi::Value GetDecompressedSize(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();

    if (info.Length() < 1 || !info[0].IsBuffer()) {
        Napi::TypeError::New(env, "Expected a Buffer as first argument")
            .ThrowAsJavaScriptException();
        return env.Undefined();
    }

    Napi::Buffer<uint8_t> src_buf = info[0].As<Napi::Buffer<uint8_t>>();
    uint64_t size = zxc_get_decompressed_size(src_buf.Data(), src_buf.Length());

    return Napi::Number::New(env, static_cast<double>(size));
}

// =============================================================================
// getFrameInfo(buffer: Buffer): object (throws on an invalid frame)
// =============================================================================
static Napi::Value GetFrameInfo(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();

    if (info.Length() < 1 || !info[0].IsBuffer()) {
        Napi::TypeError::New(env, "Expected a Buffer as first argument")
            .ThrowAsJavaScriptException();
        return env.Undefined();
    }

    Napi::Buffer<uint8_t> src_buf = info[0].As<Napi::Buffer<uint8_t>>();
    zxc_frame_info_t fi;
    const int rc = zxc_get_frame_info(src_buf.Data(), src_buf.Length(), &fi, sizeof(fi));
    if (rc != ZXC_OK) {
        Napi::Error err = Napi::Error::New(env, zxc_error_name(rc));
        err.Set("code", Napi::Number::New(env, rc));
        err.ThrowAsJavaScriptException();
        return env.Undefined();
    }

    // Sizes as numbers, like getDecompressedSize; the 64-bit digest as a BigInt.
    Napi::Object out = Napi::Object::New(env);
    out.Set("decompressedSize", Napi::Number::New(env, static_cast<double>(fi.decompressed_size)));
    out.Set("compressedSize", Napi::Number::New(env, static_cast<double>(fi.compressed_size)));
    out.Set("digest", Napi::BigInt::New(env, static_cast<uint64_t>(fi.digest)));
    out.Set("blockSize", Napi::Number::New(env, static_cast<double>(fi.block_size)));
    out.Set("dictId", Napi::Number::New(env, fi.dict_id));
    out.Set("formatVersion", Napi::Number::New(env, fi.format_version));
    out.Set("hasChecksum", Napi::Boolean::New(env, fi.has_checksum != 0));
    out.Set("hasSeekTable", Napi::Boolean::New(env, fi.has_seek_table != 0));
    return out;
}

// =============================================================================
// Dictionary API
// =============================================================================

// trainDict(samples: Buffer[], maxSize?: number): Buffer
static Napi::Value TrainDict(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (info.Length() < 1 || !info[0].IsArray()) {
        Napi::TypeError::New(env, "Expected an array of Buffers (samples)")
            .ThrowAsJavaScriptException();
        return env.Undefined();
    }
    Napi::Array arr = info[0].As<Napi::Array>();
    uint32_t n = arr.Length();
    if (n == 0) {
        Napi::TypeError::New(env, "samples must be a non-empty array").ThrowAsJavaScriptException();
        return env.Undefined();
    }

    std::vector<const void*> samples(n);
    std::vector<size_t> sizes(n);
    for (uint32_t i = 0; i < n; ++i) {
        Napi::Value v = arr.Get(i);
        if (!v.IsBuffer()) {
            Napi::TypeError::New(env, "samples entries must be Buffers")
                .ThrowAsJavaScriptException();
            return env.Undefined();
        }
        Napi::Buffer<uint8_t> b = v.As<Napi::Buffer<uint8_t>>();
        samples[i] = b.Data();
        sizes[i] = b.Length();
    }

    size_t capacity = ZXC_DICT_SIZE_MAX;
    if (info.Length() >= 2 && info[1].IsNumber()) {
        int64_t requested = info[1].As<Napi::Number>().Int64Value();
        if (requested > 0 && static_cast<size_t>(requested) < capacity) {
            capacity = static_cast<size_t>(requested);
        }
    }

    std::vector<uint8_t> dict_buf(capacity);
    int64_t r = zxc_dict_train_content(samples.data(), sizes.data(), n, dict_buf.data(), capacity);
    if (r < 0) {
        return ThrowZxcError(env, static_cast<int>(r));
    }
    return Napi::Buffer<uint8_t>::Copy(env, dict_buf.data(), static_cast<size_t>(r));
}

// dictId(content: Buffer): number
static Napi::Value DictId(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (info.Length() < 1 || !info[0].IsBuffer()) {
        Napi::TypeError::New(env, "Expected a Buffer (content)").ThrowAsJavaScriptException();
        return env.Undefined();
    }
    Napi::Buffer<uint8_t> b = info[0].As<Napi::Buffer<uint8_t>>();
    uint32_t id = zxc_dict_compute_id(b.Data(), b.Length(), nullptr);
    return Napi::Number::New(env, static_cast<double>(id));
}

// getDictId(archive: Buffer): number  (from .zxc)
static Napi::Value GetDictId(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (info.Length() < 1 || !info[0].IsBuffer()) {
        Napi::TypeError::New(env, "Expected a Buffer (archive)").ThrowAsJavaScriptException();
        return env.Undefined();
    }
    Napi::Buffer<uint8_t> b = info[0].As<Napi::Buffer<uint8_t>>();
    uint32_t id = zxc_get_dict_id(b.Data(), b.Length());
    return Napi::Number::New(env, static_cast<double>(id));
}

// requiresDict(archive: Buffer): boolean  (from .zxc)
static Napi::Value RequiresDict(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (info.Length() < 1 || !info[0].IsBuffer()) {
        Napi::TypeError::New(env, "Expected a Buffer (archive)").ThrowAsJavaScriptException();
        return env.Undefined();
    }
    Napi::Buffer<uint8_t> b = info[0].As<Napi::Buffer<uint8_t>>();
    const int rc = zxc_requires_dict(b.Data(), b.Length());
    if (rc < 0) {
        Napi::Error err = Napi::Error::New(env, zxc_error_name(rc));
        err.Set("code", Napi::Number::New(env, rc));
        err.ThrowAsJavaScriptException();
        return env.Undefined();
    }
    return Napi::Boolean::New(env, rc != 0);
}

// dictGetId(zxd: Buffer): number  (from .zxd)
static Napi::Value DictGetId(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (info.Length() < 1 || !info[0].IsBuffer()) {
        Napi::TypeError::New(env, "Expected a Buffer (.zxd)").ThrowAsJavaScriptException();
        return env.Undefined();
    }
    Napi::Buffer<uint8_t> b = info[0].As<Napi::Buffer<uint8_t>>();
    uint32_t id = zxc_dict_read_id(b.Data(), b.Length());
    return Napi::Number::New(env, static_cast<double>(id));
}

// dictSave(content: Buffer, hufLengths: Buffer): Buffer  (.zxd)
static Napi::Value DictSave(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (info.Length() < 2 || !info[0].IsBuffer() || !info[1].IsBuffer()) {
        Napi::TypeError::New(env, "Expected (content: Buffer, hufLengths: Buffer)")
            .ThrowAsJavaScriptException();
        return env.Undefined();
    }
    Napi::Buffer<uint8_t> b = info[0].As<Napi::Buffer<uint8_t>>();
    Napi::Buffer<uint8_t> huf = info[1].As<Napi::Buffer<uint8_t>>();
    if (huf.Length() != ZXC_HUF_TABLE_SIZE) {
        Napi::TypeError::New(env, "hufLengths must be exactly 128 bytes")
            .ThrowAsJavaScriptException();
        return env.Undefined();
    }
    size_t cap = zxc_dict_save_bound(b.Length());
    std::vector<uint8_t> out(cap);
    int64_t r = zxc_dict_save(b.Data(), b.Length(), huf.Data(), out.data(), cap);
    if (r < 0) {
        return ThrowZxcError(env, static_cast<int>(r));
    }
    return Napi::Buffer<uint8_t>::Copy(env, out.data(), static_cast<size_t>(r));
}

// trainDictHuf(samples: Buffer[], dict: Buffer): Buffer (128 bytes)
static Napi::Value TrainDictHuf(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (info.Length() < 2 || !info[0].IsArray() || !info[1].IsBuffer()) {
        Napi::TypeError::New(env, "Expected (samples: Buffer[], dict: Buffer)")
            .ThrowAsJavaScriptException();
        return env.Undefined();
    }
    Napi::Array arr = info[0].As<Napi::Array>();
    uint32_t n = arr.Length();
    if (n == 0) {
        Napi::TypeError::New(env, "samples must be a non-empty array").ThrowAsJavaScriptException();
        return env.Undefined();
    }

    std::vector<const void*> samples(n);
    std::vector<size_t> sizes(n);
    for (uint32_t i = 0; i < n; ++i) {
        Napi::Value v = arr.Get(i);
        if (!v.IsBuffer()) {
            Napi::TypeError::New(env, "samples entries must be Buffers")
                .ThrowAsJavaScriptException();
            return env.Undefined();
        }
        Napi::Buffer<uint8_t> b = v.As<Napi::Buffer<uint8_t>>();
        samples[i] = b.Data();
        sizes[i] = b.Length();
    }

    Napi::Buffer<uint8_t> dict = info[1].As<Napi::Buffer<uint8_t>>();
    std::array<uint8_t, ZXC_HUF_TABLE_SIZE> huf;
    int r =
        zxc_dict_train_huf(samples.data(), sizes.data(), n, dict.Data(), dict.Length(), huf.data());
    if (r < 0) {
        return ThrowZxcError(env, r);
    }
    return Napi::Buffer<uint8_t>::Copy(env, huf.data(), huf.size());
}

// dictHuf(zxd: Buffer): Buffer | null  (128-byte shared Huffman table)
static Napi::Value DictHuf(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (info.Length() < 1 || !info[0].IsBuffer()) {
        Napi::TypeError::New(env, "Expected a Buffer (.zxd)").ThrowAsJavaScriptException();
        return env.Undefined();
    }
    Napi::Buffer<uint8_t> b = info[0].As<Napi::Buffer<uint8_t>>();
    const void* huf = zxc_dict_huf(b.Data(), b.Length());
    if (!huf) return env.Null();
    return Napi::Buffer<uint8_t>::Copy(env, static_cast<const uint8_t*>(huf), ZXC_HUF_TABLE_SIZE);
}

// dictLoad(zxd: Buffer): { content: Buffer, huf: Buffer, id: number }
static Napi::Value DictLoad(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (info.Length() < 1 || !info[0].IsBuffer()) {
        Napi::TypeError::New(env, "Expected a Buffer (.zxd)").ThrowAsJavaScriptException();
        return env.Undefined();
    }
    Napi::Buffer<uint8_t> b = info[0].As<Napi::Buffer<uint8_t>>();
    const void* content = nullptr;
    size_t content_size = 0;
    const void* huf = nullptr;
    uint32_t dict_id = 0;
    int r = zxc_dict_load(b.Data(), b.Length(), &content, &content_size, &huf, &dict_id);
    if (r < 0) {
        return ThrowZxcError(env, r);
    }
    // content/huf point INTO b's data (zero-copy); copy into new Buffers.
    Napi::Object result = Napi::Object::New(env);
    result.Set("content", Napi::Buffer<uint8_t>::Copy(env, static_cast<const uint8_t*>(content),
                                                      content_size));
    result.Set("huf", Napi::Buffer<uint8_t>::Copy(env, static_cast<const uint8_t*>(huf),
                                                  ZXC_HUF_TABLE_SIZE));
    result.Set("id", Napi::Number::New(env, static_cast<double>(dict_id)));
    return result;
}

// dictTrain(samples: Buffer[]): Buffer  (one-call .zxd creation)
static Napi::Value DictTrain(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (info.Length() < 1 || !info[0].IsArray()) {
        Napi::TypeError::New(env, "Expected an array of Buffers (samples)")
            .ThrowAsJavaScriptException();
        return env.Undefined();
    }
    Napi::Array arr = info[0].As<Napi::Array>();
    uint32_t n = arr.Length();
    if (n == 0) {
        Napi::TypeError::New(env, "samples must be a non-empty array").ThrowAsJavaScriptException();
        return env.Undefined();
    }

    std::vector<const void*> samples(n);
    std::vector<size_t> sizes(n);
    for (uint32_t i = 0; i < n; ++i) {
        Napi::Value v = arr.Get(i);
        if (!v.IsBuffer()) {
            Napi::TypeError::New(env, "samples entries must be Buffers")
                .ThrowAsJavaScriptException();
            return env.Undefined();
        }
        Napi::Buffer<uint8_t> b = v.As<Napi::Buffer<uint8_t>>();
        samples[i] = b.Data();
        sizes[i] = b.Length();
    }

    const size_t cap = zxc_dict_save_bound(ZXC_DICT_SIZE_MAX);
    std::vector<uint8_t> zxd(cap);
    int64_t r = zxc_dict_train(samples.data(), sizes.data(), n, zxd.data(), cap);
    if (r <= 0) {
        return ThrowZxcError(env, static_cast<int>(r));
    }
    return Napi::Buffer<uint8_t>::Copy(env, zxd.data(), static_cast<size_t>(r));
}

// =============================================================================
// minLevel(): number
// maxLevel(): number
// defaultLevel(): number
// libraryVersion(): string
// =============================================================================
static Napi::Value MinLevel(const Napi::CallbackInfo& info) {
    return Napi::Number::New(info.Env(), zxc_min_level());
}

static Napi::Value MaxLevel(const Napi::CallbackInfo& info) {
    return Napi::Number::New(info.Env(), zxc_max_level());
}

static Napi::Value DefaultLevel(const Napi::CallbackInfo& info) {
    return Napi::Number::New(info.Env(), zxc_default_level());
}

static Napi::Value LibraryVersion(const Napi::CallbackInfo& info) {
    const char* v = zxc_version_string();
    return Napi::String::New(info.Env(), v ? v : "");
}

// =============================================================================
// Push Streaming API (single-threaded, caller-driven)
// =============================================================================
//
// The C contract drives input/output via mutable structs and reentrant
// calls. We expose this to JS as two classes (CStream / DStream) whose
// methods take a Buffer in and return a Buffer out, hiding the loop. A
// thin Buffer over std::vector<uint8_t> growing on demand is used to
// accumulate the output across multiple drain rounds.

static Napi::Value ThrowZxcError(Napi::Env env, int code) {
    Napi::Error err = Napi::Error::New(env, zxc_error_name(code));
    err.Set("code", Napi::Number::New(env, code));
    err.ThrowAsJavaScriptException();
    return env.Undefined();
}

/* Grow `out` so at least `out_len + want` bytes are addressable. Doubles when
 * possible, caps at vector::max_size(), and throws if the request can't fit. */
static bool GrowOutput(Napi::Env env, std::vector<uint8_t>& out, size_t out_len, size_t want) {
    const size_t cap = out.max_size();
    if (want > cap - out_len) {
        Napi::Error::New(env, "output buffer size overflow").ThrowAsJavaScriptException();
        return false;
    }
    const size_t needed = out_len + want;
    size_t new_size = (out.size() > cap / 2) ? cap : out.size() * 2;
    if (new_size < needed) new_size = needed;
    out.resize(new_size);
    return true;
}

// =============================================================================
// Reusable Context API (one archive per call, buffers carved once)
// =============================================================================

// Reads {level, checksum, dict, dictHuf}. The dictionary pointers are only
// good for the call: the context copies the bytes it is given. `level` is left
// untouched (0) when absent, which the setter reads as the default.
static bool ReadCtxOptions(Napi::Env env, const Napi::CallbackInfo& info, int64_t* level,
                           int* checksum, const uint8_t** dict, size_t* dict_size,
                           const uint8_t** huf, int64_t* favor_decode_speed = nullptr,
                           int* favor_encode_speed = nullptr) {
    if (info.Length() < 1 || !info[0].IsObject()) return true;
    Napi::Object o = info[0].As<Napi::Object>();
    if (level && o.Has("level") && !ReadLevel(env, o.Get("level"), level)) return false;
    if (!ReadChecksum(env, o.Get("checksum"), checksum)) return false;
    if (favor_decode_speed && o.Has("favorDecodeSpeed") &&
        !ReadFavorDecodeSpeed(env, o.Get("favorDecodeSpeed"), favor_decode_speed)) {
        return false;
    }
    if (favor_encode_speed && o.Has("favorEncodeSpeed") &&
        !ReadFavorEncodeSpeed(env, o.Get("favorEncodeSpeed"), favor_encode_speed)) {
        return false;
    }
    if (o.Has("dict") && o.Get("dict").IsBuffer()) {
        Napi::Buffer<uint8_t> b = o.Get("dict").As<Napi::Buffer<uint8_t>>();
        *dict = b.Data();
        *dict_size = b.Length();
    }
    if (o.Has("dictHuf") && o.Get("dictHuf").IsBuffer()) {
        Napi::Buffer<uint8_t> b = o.Get("dictHuf").As<Napi::Buffer<uint8_t>>();
        if (b.Length() != ZXC_HUF_TABLE_SIZE) {
            Napi::TypeError::New(env, "dictHuf must be exactly 128 bytes")
                .ThrowAsJavaScriptException();
            return false;
        }
        *huf = b.Data();
    }
    return true;
}

class CctxWrap : public Napi::ObjectWrap<CctxWrap> {
   public:
    static Napi::Function GetClass(Napi::Env env) {
        return DefineClass(env, "Cctx",
                           {
                               InstanceMethod("compress", &CctxWrap::Compress),
                               InstanceMethod("close", &CctxWrap::Close),
                           });
    }

    explicit CctxWrap(const Napi::CallbackInfo& info) : Napi::ObjectWrap<CctxWrap>(info) {
        Napi::Env env = info.Env();
        int64_t level = 0;
        int checksum = 0;
        int64_t favor_decode_speed = 0;
        int favor_encode_speed = 0;
        const uint8_t* dict = nullptr;
        size_t dict_size = 0;
        const uint8_t* huf = nullptr;
        if (!ReadCtxOptions(env, info, &level, &checksum, &dict, &dict_size, &huf,
                            &favor_decode_speed, &favor_encode_speed)) {
            return;
        }

        cctx_ = zxc_create_cctx();
        if (!cctx_) {
            Napi::Error::New(env, "zxc_create_cctx failed").ThrowAsJavaScriptException();
            return;
        }
        // The parameters live on the context from here on; every compress()
        // call reads them. A refused value (ERROR_BAD_LEVEL, ...) throws
        // from the constructor, the destructor frees the half-built context.
        if (!SetCParam(env, cctx_, ZXC_C_LEVEL, level) ||
            !SetCParam(env, cctx_, ZXC_C_CHECKSUM, checksum) ||
            !SetCParam(env, cctx_, ZXC_C_FAVOR_DECODE_SPEED, favor_decode_speed) ||
            !SetCParam(env, cctx_, ZXC_C_FAVOR_ENCODE_SPEED, favor_encode_speed)) {
            return;
        }
        SetCDict(env, cctx_, dict, dict_size, huf);
    }

    ~CctxWrap() {
        if (cctx_) zxc_free_cctx(cctx_);
    }

   private:
    zxc_cctx* cctx_ = nullptr;

    Napi::Value Compress(const Napi::CallbackInfo& info) {
        Napi::Env env = info.Env();
        if (!cctx_) {
            Napi::Error::New(env, "Cctx is closed").ThrowAsJavaScriptException();
            return env.Undefined();
        }
        if (info.Length() < 1 || !info[0].IsBuffer()) {
            Napi::TypeError::New(env, "Expected a Buffer").ThrowAsJavaScriptException();
            return env.Undefined();
        }
        Napi::Buffer<uint8_t> src = info[0].As<Napi::Buffer<uint8_t>>();
        const size_t src_size = src.Length();
        const uint64_t bound = zxc_compress_bound(src_size);
        std::unique_ptr<uint8_t[]> dst(new (std::nothrow) uint8_t[static_cast<size_t>(bound)]);
        if (!dst) {
            Napi::Error::New(env, "zxc: allocation failed for compression scratch")
                .ThrowAsJavaScriptException();
            return env.Undefined();
        }

        int64_t n = zxc_compress_cctx(cctx_, src.Data(), src_size, dst.get(), bound);
        if (n < 0) return ThrowZxcError(env, static_cast<int>(n));
        return Napi::Buffer<uint8_t>::Copy(env, dst.get(), static_cast<size_t>(n));
    }

    Napi::Value Close(const Napi::CallbackInfo& info) {
        if (cctx_) {
            zxc_free_cctx(cctx_);
            cctx_ = nullptr;
        }
        return info.Env().Undefined();
    }
};

class DctxWrap : public Napi::ObjectWrap<DctxWrap> {
   public:
    static Napi::Function GetClass(Napi::Env env) {
        return DefineClass(env, "Dctx",
                           {
                               InstanceMethod("decompress", &DctxWrap::Decompress),
                               InstanceMethod("close", &DctxWrap::Close),
                           });
    }

    explicit DctxWrap(const Napi::CallbackInfo& info) : Napi::ObjectWrap<DctxWrap>(info) {
        Napi::Env env = info.Env();
        int checksum = 1;
        const uint8_t* dict = nullptr;
        size_t dict_size = 0;
        const uint8_t* huf = nullptr;
        if (!ReadCtxOptions(env, info, nullptr, &checksum, &dict, &dict_size, &huf)) return;

        dctx_ = zxc_create_dctx();
        if (!dctx_) {
            Napi::Error::New(env, "zxc_create_dctx failed").ThrowAsJavaScriptException();
            return;
        }
        if (!SetDParam(env, dctx_, ZXC_D_CHECKSUM, checksum)) return;
        SetDDict(env, dctx_, dict, dict_size, huf);
    }

    ~DctxWrap() {
        if (dctx_) zxc_free_dctx(dctx_);
    }

   private:
    zxc_dctx* dctx_ = nullptr;

    Napi::Value Decompress(const Napi::CallbackInfo& info) {
        Napi::Env env = info.Env();
        if (!dctx_) {
            Napi::Error::New(env, "Dctx is closed").ThrowAsJavaScriptException();
            return env.Undefined();
        }
        if (info.Length() < 1 || !info[0].IsBuffer()) {
            Napi::TypeError::New(env, "Expected a Buffer").ThrowAsJavaScriptException();
            return env.Undefined();
        }
        Napi::Buffer<uint8_t> src = info[0].As<Napi::Buffer<uint8_t>>();
        const size_t orig =
            static_cast<size_t>(zxc_get_decompressed_size(src.Data(), src.Length()));
        Napi::Buffer<uint8_t> dst_buf = NewBufferOrThrow(env, orig);

        static uint8_t kEmptyDst = 0;
        void* dst = orig > 0 ? static_cast<void*>(dst_buf.Data()) : static_cast<void*>(&kEmptyDst);

        int64_t n = zxc_decompress_dctx(dctx_, src.Data(), src.Length(), dst, orig);
        if (n < 0) return ThrowZxcError(env, static_cast<int>(n));
        // napi buffers come uninitialised: slice a short write, never expose
        // the stale tail.
        if (static_cast<size_t>(n) == orig) return dst_buf;
        return Napi::Buffer<uint8_t>::Copy(env, dst_buf.Data(), static_cast<size_t>(n));
    }

    Napi::Value Close(const Napi::CallbackInfo& info) {
        if (dctx_) {
            zxc_free_dctx(dctx_);
            dctx_ = nullptr;
        }
        return info.Env().Undefined();
    }
};

class CStreamWrap : public Napi::ObjectWrap<CStreamWrap> {
   public:
    static Napi::Function GetClass(Napi::Env env) {
        return DefineClass(env, "CStream",
                           {
                               InstanceMethod("compress", &CStreamWrap::Compress),
                               InstanceMethod("end", &CStreamWrap::End),
                               InstanceMethod("close", &CStreamWrap::Close),
                               InstanceMethod("inSize", &CStreamWrap::InSize),
                               InstanceMethod("outSize", &CStreamWrap::OutSize),
                           });
    }

    explicit CStreamWrap(const Napi::CallbackInfo& info) : Napi::ObjectWrap<CStreamWrap>(info) {
        Napi::Env env = info.Env();
        int64_t level = 0;
        int checksum = 0;
        int64_t block_size = 0;
        int64_t favor_decode_speed = 0;
        int favor_encode_speed = 0;

        if (info.Length() >= 1 && info[0].IsObject()) {
            Napi::Object o = info[0].As<Napi::Object>();
            if (o.Has("level") && !ReadLevel(env, o.Get("level"), &level)) return;
            if (!ReadChecksum(env, o.Get("checksum"), &checksum)) return;
            if (o.Has("blockSize") && o.Get("blockSize").IsNumber()) {
                block_size = o.Get("blockSize").As<Napi::Number>().Int64Value();
            }
            if (o.Has("favorDecodeSpeed") &&
                !ReadFavorDecodeSpeed(env, o.Get("favorDecodeSpeed"), &favor_decode_speed)) {
                return;
            }
            if (o.Has("favorEncodeSpeed") &&
                !ReadFavorEncodeSpeed(env, o.Get("favorEncodeSpeed"), &favor_encode_speed)) {
                return;
            }
        }

        // The stream copies the configuration at creation: the context is
        // only the carrier of the parameters and is freed right after.
        CctxPtr cfg(zxc_create_cctx(), &zxc_free_cctx);
        if (!cfg) {
            Napi::Error::New(env, "zxc_create_cctx failed").ThrowAsJavaScriptException();
            return;
        }
        if (!SetCParam(env, cfg.get(), ZXC_C_LEVEL, level) ||
            !SetCParam(env, cfg.get(), ZXC_C_CHECKSUM, checksum) ||
            !SetCParam(env, cfg.get(), ZXC_C_BLOCK_SIZE, block_size) ||
            !SetCParam(env, cfg.get(), ZXC_C_FAVOR_DECODE_SPEED, favor_decode_speed) ||
            !SetCParam(env, cfg.get(), ZXC_C_FAVOR_ENCODE_SPEED, favor_encode_speed)) {
            return;
        }

        cs_ = zxc_cstream_create(cfg.get());
        if (!cs_) {
            Napi::Error::New(env, "zxc_cstream_create failed").ThrowAsJavaScriptException();
        }
    }

    ~CStreamWrap() {
        if (cs_) zxc_cstream_free(cs_);
    }

   private:
    zxc_cstream* cs_ = nullptr;
    // Reusable staging buffer: sized on first use and kept across calls, so
    // the malloc + value-initialising memset of a full block (~512 KB) is
    // paid once per stream instead of once per streamed chunk.
    std::vector<uint8_t> stage_;

    bool requireOpen(Napi::Env env) {
        if (!cs_) {
            Napi::Error::New(env, "CStream is closed").ThrowAsJavaScriptException();
            return false;
        }
        return true;
    }

    /* Drains from `cs` until either a stop condition is reached. The
     * caller-supplied `step` decides whether one iteration of
     * zxc_cstream_compress / _end has fully drained. */
    Napi::Value DrainCompress(Napi::Env env, const uint8_t* src, size_t srcLen) {
        size_t cap = zxc_cstream_out_size(cs_);
        if (cap < 4096) cap = 4096;
        if (stage_.size() < cap) stage_.resize(cap);
        size_t out_len = 0;

        zxc_inbuf_t in = {src, srcLen, 0};
        for (;;) {
            size_t want = zxc_cstream_out_size(cs_);
            if (want < 4096) want = 4096;
            if (stage_.size() - out_len < want) {
                if (!GrowOutput(env, stage_, out_len, want)) return env.Undefined();
            }
            zxc_outbuf_t obuf = {stage_.data() + out_len, stage_.size() - out_len, 0};
            int64_t r = zxc_cstream_compress(cs_, &obuf, &in);
            out_len += obuf.pos;
            if (r < 0) return ThrowZxcError(env, static_cast<int>(r));
            if (r == 0 && in.pos == in.size) break;
        }
        return Napi::Buffer<uint8_t>::Copy(env, stage_.data(), out_len);
    }

    Napi::Value DrainEnd(Napi::Env env) {
        size_t cap = zxc_cstream_out_size(cs_);
        if (cap < 4096) cap = 4096;
        if (stage_.size() < cap) stage_.resize(cap);
        size_t out_len = 0;

        for (;;) {
            if (stage_.size() - out_len < 4096) {
                if (!GrowOutput(env, stage_, out_len, 4096)) return env.Undefined();
            }
            zxc_outbuf_t obuf = {stage_.data() + out_len, stage_.size() - out_len, 0};
            int64_t r = zxc_cstream_end(cs_, &obuf);
            out_len += obuf.pos;
            if (r < 0) return ThrowZxcError(env, static_cast<int>(r));
            if (r == 0) break;
        }
        return Napi::Buffer<uint8_t>::Copy(env, stage_.data(), out_len);
    }

    Napi::Value Compress(const Napi::CallbackInfo& info) {
        Napi::Env env = info.Env();
        if (!requireOpen(env)) return env.Undefined();
        if (info.Length() < 1 || !info[0].IsBuffer()) {
            Napi::TypeError::New(env, "Expected a Buffer").ThrowAsJavaScriptException();
            return env.Undefined();
        }
        Napi::Buffer<uint8_t> buf = info[0].As<Napi::Buffer<uint8_t>>();
        return DrainCompress(env, buf.Data(), buf.Length());
    }

    Napi::Value End(const Napi::CallbackInfo& info) {
        Napi::Env env = info.Env();
        if (!requireOpen(env)) return env.Undefined();
        return DrainEnd(env);
    }

    Napi::Value Close(const Napi::CallbackInfo& info) {
        if (cs_) {
            zxc_cstream_free(cs_);
            cs_ = nullptr;
        }
        // Release the staging memory too; the JS wrapper object may outlive
        // the stream by a long time.
        std::vector<uint8_t>().swap(stage_);
        return info.Env().Undefined();
    }

    Napi::Value InSize(const Napi::CallbackInfo& info) {
        return Napi::Number::New(info.Env(),
                                 static_cast<double>(cs_ ? zxc_cstream_in_size(cs_) : 0));
    }

    Napi::Value OutSize(const Napi::CallbackInfo& info) {
        return Napi::Number::New(info.Env(),
                                 static_cast<double>(cs_ ? zxc_cstream_out_size(cs_) : 0));
    }
};

class DStreamWrap : public Napi::ObjectWrap<DStreamWrap> {
   public:
    static Napi::Function GetClass(Napi::Env env) {
        return DefineClass(env, "DStream",
                           {
                               InstanceMethod("decompress", &DStreamWrap::Decompress),
                               InstanceMethod("close", &DStreamWrap::Close),
                               InstanceMethod("finished", &DStreamWrap::Finished),
                               InstanceMethod("inSize", &DStreamWrap::InSize),
                               InstanceMethod("outSize", &DStreamWrap::OutSize),
                           });
    }

    explicit DStreamWrap(const Napi::CallbackInfo& info) : Napi::ObjectWrap<DStreamWrap>(info) {
        Napi::Env env = info.Env();
        int checksum = 1;
        if (info.Length() >= 1 && info[0].IsObject() &&
            !ReadChecksum(env, info[0].As<Napi::Object>().Get("checksum"), &checksum)) {
            return;
        }

        // Configuration carrier only, freed once the stream has copied it.
        DctxPtr cfg(zxc_create_dctx(), &zxc_free_dctx);
        if (!cfg) {
            Napi::Error::New(env, "zxc_create_dctx failed").ThrowAsJavaScriptException();
            return;
        }
        if (!SetDParam(env, cfg.get(), ZXC_D_CHECKSUM, checksum)) return;

        ds_ = zxc_dstream_create(cfg.get());
        if (!ds_) {
            Napi::Error::New(env, "zxc_dstream_create failed").ThrowAsJavaScriptException();
        }
    }

    ~DStreamWrap() {
        if (ds_) zxc_dstream_free(ds_);
    }

   private:
    zxc_dstream* ds_ = nullptr;
    // Reusable staging buffer; see CStreamWrap::stage_.
    std::vector<uint8_t> stage_;

    bool requireOpen(Napi::Env env) {
        if (!ds_) {
            Napi::Error::New(env, "DStream is closed").ThrowAsJavaScriptException();
            return false;
        }
        return true;
    }

    Napi::Value Decompress(const Napi::CallbackInfo& info) {
        Napi::Env env = info.Env();
        if (!requireOpen(env)) return env.Undefined();
        if (info.Length() < 1 || !info[0].IsBuffer()) {
            Napi::TypeError::New(env, "Expected a Buffer").ThrowAsJavaScriptException();
            return env.Undefined();
        }
        Napi::Buffer<uint8_t> buf = info[0].As<Napi::Buffer<uint8_t>>();

        size_t cap = zxc_dstream_out_size(ds_);
        if (cap < 4096) cap = 4096;
        if (stage_.size() < cap) stage_.resize(cap);
        size_t out_len = 0;

        zxc_inbuf_t in = {buf.Data(), buf.Length(), 0};
        size_t validated = 0;  // output up to the last footer this call validated
        for (;;) {
            size_t want = zxc_dstream_out_size(ds_);
            if (want < 4096) want = 4096;
            if (stage_.size() - out_len < want) {
                if (!GrowOutput(env, stage_, out_len, want)) return env.Undefined();
            }
            zxc_outbuf_t obuf = {stage_.data() + out_len, stage_.size() - out_len, 0};
            zxc_inbuf_t empty_in = {nullptr, 0, 0};
            zxc_inbuf_t* cur_in = (in.pos < in.size) ? &in : &empty_in;
            const size_t before_in = cur_in->pos;
            const size_t before_out = obuf.pos;
            const int64_t r = zxc_dstream_decompress(ds_, &obuf, cur_in);
            out_len += obuf.pos;
            if (r < 0) {
                // Hand over validated frames; the stream keeps the error for later.
                if (validated == 0) return ThrowZxcError(env, static_cast<int>(r));
                out_len = validated;
                break;
            }
            if (zxc_dstream_finished(ds_)) validated = out_len;
            /* Keep draining even after input is exhausted; stop only when
             * no progress was made (no input consumed AND no output produced). */
            if (cur_in->pos == before_in && obuf.pos == before_out) break;
        }
        return Napi::Buffer<uint8_t>::Copy(env, stage_.data(), out_len);
    }

    Napi::Value Finished(const Napi::CallbackInfo& info) {
        return Napi::Boolean::New(info.Env(), ds_ ? zxc_dstream_finished(ds_) != 0 : false);
    }

    Napi::Value Close(const Napi::CallbackInfo& info) {
        if (ds_) {
            zxc_dstream_free(ds_);
            ds_ = nullptr;
        }
        std::vector<uint8_t>().swap(stage_);
        return info.Env().Undefined();
    }

    Napi::Value InSize(const Napi::CallbackInfo& info) {
        return Napi::Number::New(info.Env(),
                                 static_cast<double>(ds_ ? zxc_dstream_in_size(ds_) : 0));
    }

    Napi::Value OutSize(const Napi::CallbackInfo& info) {
        return Napi::Number::New(info.Env(),
                                 static_cast<double>(ds_ ? zxc_dstream_out_size(ds_) : 0));
    }
};

// =============================================================================
// errorName(code: number): string
// =============================================================================
static Napi::Value ErrorName(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();

    if (info.Length() < 1 || !info[0].IsNumber()) {
        Napi::TypeError::New(env, "Expected a number (error code)").ThrowAsJavaScriptException();
        return env.Undefined();
    }

    int code = info[0].As<Napi::Number>().Int32Value();
    const char* name = zxc_error_name(code);

    return Napi::String::New(env, name);
}

// =============================================================================
// Seekable API: random-access decompression (single-threaded)
// =============================================================================

// Number.MAX_SAFE_INTEGER
static constexpr double kMaxSafeInteger =
    static_cast<double>((uint64_t{1} << std::numeric_limits<double>::digits) - 1);

// Reads a 64-bit block count or index from a JS number. Those are doubles, so a
// value above kMaxSafeInteger would arrive already rounded.
static bool ExactUint64FromJs(Napi::Env env, Napi::Value v, const char* what, uint64_t* out) {
    const double d = v.As<Napi::Number>().DoubleValue();
    // Rejects NaN too: every comparison against it is false.
    if (!(d >= 0.0) || !(d <= kMaxSafeInteger) || d != std::trunc(d)) {
        std::string msg = std::string(what) + " must be an integer in [0, 2^53)";
        Napi::RangeError::New(env, msg).ThrowAsJavaScriptException();
        return false;
    }
    *out = static_cast<uint64_t>(d);
    return true;
}

class SeekableWrap : public Napi::ObjectWrap<SeekableWrap> {
   public:
    static Napi::Function GetClass(Napi::Env env) {
        return DefineClass(
            env, "Seekable",
            {
                InstanceMethod("numBlocks", &SeekableWrap::NumBlocks),
                InstanceMethod("decompressedSize", &SeekableWrap::DecompressedSize),
                InstanceMethod("blockCompressedSize", &SeekableWrap::BlockCompressedSize),
                InstanceMethod("blockDecompressedSize", &SeekableWrap::BlockDecompressedSize),
                InstanceMethod("decompressRange", &SeekableWrap::DecompressRange),
                InstanceMethod("setDict", &SeekableWrap::SetDict),
                InstanceMethod("setChecksum", &SeekableWrap::SetChecksum),
                InstanceMethod("close", &SeekableWrap::Close),
            });
    }

    explicit SeekableWrap(const Napi::CallbackInfo& info) : Napi::ObjectWrap<SeekableWrap>(info) {
        Napi::Env env = info.Env();
        if (info.Length() < 1) {
            Napi::TypeError::New(env, "Expected a Buffer or { size, readAt } object")
                .ThrowAsJavaScriptException();
            return;
        }

        // Reader-callback form: { size: number, readAt: (buf, offset) => void }.
        // Single-threaded only: the JS callback is invoked synchronously on
        // the calling thread.
        if (info[0].IsObject() && !info[0].IsBuffer()) {
            Napi::Object opts = info[0].As<Napi::Object>();
            if (!opts.Has("size") || !opts.Has("readAt") || !opts.Get("size").IsNumber() ||
                !opts.Get("readAt").IsFunction()) {
                Napi::TypeError::New(env,
                                     "Reader object must have { size: number, readAt: function }")
                    .ThrowAsJavaScriptException();
                return;
            }
            int64_t sz = opts.Get("size").As<Napi::Number>().Int64Value();
            if (sz <= 0) {
                Napi::TypeError::New(env, "size must be > 0").ThrowAsJavaScriptException();
                return;
            }
            env_ = env;
            read_at_ref_ = Napi::Persistent(opts.Get("readAt").As<Napi::Function>());
            zxc_reader_t r;
            r.read_at = &SeekableWrap::ReadAtTrampoline;
            r.ctx = this;
            r.size = static_cast<uint64_t>(sz);
            s_ = zxc_seekable_open_reader(&r);
            if (!s_) {
                read_at_ref_.Reset();
                Napi::Error::New(env, "zxc_seekable_open_reader failed (invalid archive?)")
                    .ThrowAsJavaScriptException();
                return;
            }
            zxc_seekable_set_checksum(s_, 1);
            return;
        }

        if (!info[0].IsBuffer()) {
            Napi::TypeError::New(env, "Expected a Buffer or { size, readAt } object")
                .ThrowAsJavaScriptException();
            return;
        }

        Napi::Buffer<uint8_t> src_buf = info[0].As<Napi::Buffer<uint8_t>>();
        if (src_buf.Length() == 0) {
            Napi::TypeError::New(env, "Seekable buffer must be non-empty")
                .ThrowAsJavaScriptException();
            return;
        }

        // Copy the source so the JS-side Buffer doesn't have to outlive us.
        src_.assign(src_buf.Data(), src_buf.Data() + src_buf.Length());

        s_ = zxc_seekable_open(src_.data(), src_.size());
        if (!s_) {
            Napi::Error::New(env, "zxc_seekable_open failed (invalid archive?)")
                .ThrowAsJavaScriptException();
            return;
        }
        zxc_seekable_set_checksum(s_, 1);
    }

    ~SeekableWrap() {
        if (s_) zxc_seekable_free(s_);
        if (!read_at_ref_.IsEmpty()) read_at_ref_.Reset();
    }

   private:
    zxc_seekable* s_ = nullptr;
    std::vector<uint8_t> src_;
    // Reader-callback state. read_at_ref_.IsEmpty() == true when not in
    // reader mode.
    Napi::FunctionReference read_at_ref_;
    Napi::Env env_{nullptr};
    // True while a native call that may re-enter JS (via ReadAtTrampoline)
    // is on the stack. Guards close(), setDict(), decompressRange() and
    // blockCompressedSize() against reentrant calls from the readAt callback,
    // which would free or corrupt the handle the C library is still using.
    bool in_native_call_ = false;

    // C trampoline invoked by the library for every positional read against
    // a user-supplied JS `readAt`. Always called on the V8 main thread,
    // never use this binding with the multi-threaded decompress_range_mt
    // entry point. The whole body is guarded: any C++ exception (from the
    // JS callback, buffer allocation, or env teardown) is swallowed and
    // surfaced as ZXC_ERROR_IO so it never unwinds through the C frames.
    static int64_t ReadAtTrampoline(void* ctx, void* dst, size_t len, uint64_t offset) {
        auto* self = static_cast<SeekableWrap*>(ctx);
        if (!self || self->read_at_ref_.IsEmpty()) return ZXC_ERROR_IO;
        if (len == 0) return 0;
        try {
            Napi::Env env = self->env_;
            Napi::HandleScope scope(env);
            // Allocate a fresh JS Buffer of `len` bytes for the callback to
            // fill, then memcpy back into `dst`. This avoids exposing the
            // C-side pointer to JS lifetime hazards.
            Napi::Buffer<uint8_t> jsbuf = Napi::Buffer<uint8_t>::New(env, len);
            // napi buffers are uninitialised: a partial fill must not expose the heap.
            std::memset(jsbuf.Data(), 0, len);
            Napi::Value ret = self->read_at_ref_.Call(
                {jsbuf, Napi::Number::New(env, static_cast<double>(offset))});
            if (!ret.IsUndefined() && (!ret.IsNumber() || ret.As<Napi::Number>().DoubleValue() !=
                                                              static_cast<double>(len)))
                return ZXC_ERROR_IO;
            // Not jsbuf.Data(): it was cached at construction and dangles if the
            // callback detached or transferred the ArrayBuffer.
            void* data = nullptr;
            size_t avail = 0;
            if (napi_get_buffer_info(env, jsbuf, &data, &avail) != napi_ok || !data || avail != len)
                return ZXC_ERROR_IO;
            std::memcpy(dst, data, len);
            return static_cast<int64_t>(len);
        } catch (const std::exception&) {
            return ZXC_ERROR_IO;
        }
    }

    bool requireOpen(Napi::Env env) {
        if (!s_) {
            Napi::Error::New(env, "Seekable is closed").ThrowAsJavaScriptException();
            return false;
        }
        return true;
    }

    Napi::Value NumBlocks(const Napi::CallbackInfo& info) {
        if (!requireOpen(info.Env())) return info.Env().Undefined();
        const uint64_t n = zxc_seekable_get_num_blocks(s_);
        return Napi::Number::New(info.Env(), static_cast<double>(n));
    }

    Napi::Value DecompressedSize(const Napi::CallbackInfo& info) {
        if (!requireOpen(info.Env())) return info.Env().Undefined();
        uint64_t v = zxc_seekable_get_decompressed_size(s_);
        return Napi::Number::New(info.Env(), static_cast<double>(v));
    }

    Napi::Value BlockCompressedSize(const Napi::CallbackInfo& info) {
        Napi::Env env = info.Env();
        if (!requireOpen(env)) return env.Undefined();
        if (info.Length() < 1 || !info[0].IsNumber()) {
            Napi::TypeError::New(env, "Expected a block index").ThrowAsJavaScriptException();
            return env.Undefined();
        }
        uint64_t idx = 0;
        if (!ExactUint64FromJs(env, info[0], "block index", &idx)) return env.Undefined();
        if (idx >= zxc_seekable_get_num_blocks(s_)) return env.Null();
        // The group is read through readAt, so this re-enters JS just as
        // decompressRange does and needs the same guard: a close() from the
        // callback must not free the handle the library is still using.
        if (in_native_call_) {
            Napi::Error::New(env, "reentrant blockCompressedSize from readAt callback")
                .ThrowAsJavaScriptException();
            return env.Undefined();
        }
        in_native_call_ = true;
        const uint32_t sz = zxc_seekable_get_block_comp_size(s_, idx);
        in_native_call_ = false;
        if (sz == 0) {
            // 0 is never a real size: the group could not be read or is invalid.
            Napi::Error::New(env, "seek table group unreadable or invalid")
                .ThrowAsJavaScriptException();
            return env.Undefined();
        }
        return Napi::Number::New(env, sz);
    }

    Napi::Value BlockDecompressedSize(const Napi::CallbackInfo& info) {
        Napi::Env env = info.Env();
        if (!requireOpen(env)) return env.Undefined();
        if (info.Length() < 1 || !info[0].IsNumber()) {
            Napi::TypeError::New(env, "Expected a block index").ThrowAsJavaScriptException();
            return env.Undefined();
        }
        uint64_t idx = 0;
        if (!ExactUint64FromJs(env, info[0], "block index", &idx)) return env.Undefined();
        if (idx >= zxc_seekable_get_num_blocks(s_)) return env.Null();
        return Napi::Number::New(env, zxc_seekable_get_block_decomp_size(s_, idx));
    }

    Napi::Value DecompressRange(const Napi::CallbackInfo& info) {
        Napi::Env env = info.Env();
        if (!requireOpen(env)) return env.Undefined();
        if (info.Length() < 2 || !info[0].IsNumber() || !info[1].IsNumber()) {
            Napi::TypeError::New(env, "Expected (offset: number, length: number)")
                .ThrowAsJavaScriptException();
            return env.Undefined();
        }
        uint64_t offset = 0;
        uint64_t length = 0;
        if (!ExactUint64FromJs(env, info[0], "offset", &offset) ||
            !ExactUint64FromJs(env, info[1], "length", &length)) {
            return env.Undefined();
        }
        if (in_native_call_) {
            Napi::Error::New(env, "reentrant decompressRange from readAt callback")
                .ThrowAsJavaScriptException();
            return env.Undefined();
        }
        Napi::Buffer<uint8_t> out = NewBufferOrThrow(env, static_cast<size_t>(length));
        if (length == 0) return out;

        in_native_call_ = true;
        int64_t r = zxc_seekable_decompress_range(s_, out.Data(), static_cast<size_t>(length),
                                                  offset, static_cast<size_t>(length));
        in_native_call_ = false;
        if (r < 0) {
            return ThrowZxcError(env, static_cast<int>(r));
        }
        // On success the library fills the whole range; slice defensively if
        // fewer bytes were produced (napi buffers are uninitialized).
        if (static_cast<uint64_t>(r) == length) return out;
        return Napi::Buffer<uint8_t>::Copy(env, out.Data(), static_cast<size_t>(r));
    }

    Napi::Value SetChecksum(const Napi::CallbackInfo& info) {
        Napi::Env env = info.Env();
        if (!requireOpen(env)) return env.Undefined();
        if (info.Length() < 1 || !info[0].IsBoolean()) {
            Napi::TypeError::New(env, "Expected a boolean (enabled)").ThrowAsJavaScriptException();
            return env.Undefined();
        }
        const int r = zxc_seekable_set_checksum(s_, info[0].As<Napi::Boolean>().Value() ? 1 : 0);
        if (r < 0) {
            return ThrowZxcError(env, r);
        }
        return env.Undefined();
    }

    Napi::Value SetDict(const Napi::CallbackInfo& info) {
        Napi::Env env = info.Env();
        if (!requireOpen(env)) return env.Undefined();
        if (in_native_call_) {
            // The running call decodes with the dictionary this would free.
            Napi::Error::New(env, "cannot setDict from inside its readAt callback")
                .ThrowAsJavaScriptException();
            return env.Undefined();
        }
        if (info.Length() < 1 || !info[0].IsBuffer()) {
            Napi::TypeError::New(env, "Expected a Buffer (dict)").ThrowAsJavaScriptException();
            return env.Undefined();
        }
        Napi::Buffer<uint8_t> dict_buf = info[0].As<Napi::Buffer<uint8_t>>();
        const void* dict_huf = nullptr;
        if (info.Length() >= 2 && info[1].IsBuffer()) {
            Napi::Buffer<uint8_t> huf_buf = info[1].As<Napi::Buffer<uint8_t>>();
            if (huf_buf.Length() != ZXC_HUF_TABLE_SIZE) {
                Napi::TypeError::New(env, "dictHuf must be exactly 128 bytes")
                    .ThrowAsJavaScriptException();
                return env.Undefined();
            }
            dict_huf = huf_buf.Data();
        }
        int r = zxc_seekable_set_dict(s_, dict_buf.Data(), dict_buf.Length(), dict_huf);
        if (r < 0) {
            return ThrowZxcError(env, r);
        }
        return env.Undefined();
    }

    Napi::Value Close(const Napi::CallbackInfo& info) {
        if (in_native_call_) {
            Napi::Error::New(info.Env(), "cannot close Seekable from inside its readAt callback")
                .ThrowAsJavaScriptException();
            return info.Env().Undefined();
        }
        if (s_) {
            zxc_seekable_free(s_);
            s_ = nullptr;
        }
        // The wrapper can outlive close() for long, and V8 does not see src_.
        std::vector<uint8_t>().swap(src_);
        read_at_ref_.Reset();
        return info.Env().Undefined();
    }
};

// =============================================================================
// seekTableSize(numBlocks: number): number
// =============================================================================
static Napi::Value SeekTableSize(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (info.Length() < 1 || !info[0].IsNumber()) {
        Napi::TypeError::New(env, "Expected a number (numBlocks)").ThrowAsJavaScriptException();
        return env.Undefined();
    }
    uint64_t n = 0;
    if (!ExactUint64FromJs(env, info[0], "numBlocks", &n)) return env.Undefined();
    return Napi::Number::New(env, static_cast<double>(zxc_seek_table_size(n)));
}

// =============================================================================
// writeSeekTable(compSizes: number[]): Buffer
// =============================================================================
static Napi::Value WriteSeekTable(const Napi::CallbackInfo& info) {
    Napi::Env env = info.Env();
    if (info.Length() < 1 || !info[0].IsArray()) {
        Napi::TypeError::New(env, "Expected an array of per-block compressed sizes")
            .ThrowAsJavaScriptException();
        return env.Undefined();
    }
    Napi::Array arr = info[0].As<Napi::Array>();
    uint32_t n = arr.Length();
    if (n == 0) {
        Napi::TypeError::New(env, "compSizes must be non-empty").ThrowAsJavaScriptException();
        return env.Undefined();
    }

    std::vector<uint32_t> sizes(n);
    for (uint32_t i = 0; i < n; ++i) {
        Napi::Value v = arr.Get(i);
        if (!v.IsNumber()) {
            Napi::TypeError::New(env, "compSizes entries must be numbers")
                .ThrowAsJavaScriptException();
            return env.Undefined();
        }
        uint64_t size = 0;
        if (!ExactUint64FromJs(env, v, "compSizes entry", &size)) return env.Undefined();
        if (size > std::numeric_limits<uint32_t>::max()) {
            Napi::RangeError::New(env, "compSizes entry must fit in 32 bits")
                .ThrowAsJavaScriptException();
            return env.Undefined();
        }
        sizes[i] = static_cast<uint32_t>(size);
    }

    size_t sz = zxc_seek_table_size(n);
    Napi::Buffer<uint8_t> out = Napi::Buffer<uint8_t>::New(env, sz);
    int64_t r = zxc_write_seek_table(out.Data(), sz, sizes.data(), n);
    if (r < 0) {
        return ThrowZxcError(env, static_cast<int>(r));
    }
    // On success the table fills the buffer exactly; slice only if it ever
    // came back shorter (napi buffers are uninitialized past r).
    if (static_cast<size_t>(r) == sz) return out;
    return Napi::Buffer<uint8_t>::Copy(env, out.Data(), static_cast<size_t>(r));
}

// =============================================================================
// Module initialization
// =============================================================================
static Napi::Object Init(Napi::Env env, Napi::Object exports) {
    // Functions
    exports.Set("compressBound", Napi::Function::New(env, CompressBound, "compressBound"));
    exports.Set("estimateCctxMemory",
                Napi::Function::New(env, EstimateCctxMemory, "estimateCctxMemory"));
    exports.Set("compress", Napi::Function::New(env, Compress, "compress"));
    exports.Set("decompress", Napi::Function::New(env, Decompress, "decompress"));
    exports.Set("getDecompressedSize",
                Napi::Function::New(env, GetDecompressedSize, "getDecompressedSize"));
    exports.Set("getFrameInfo", Napi::Function::New(env, GetFrameInfo, "getFrameInfo"));
    exports.Set("errorName", Napi::Function::New(env, ErrorName, "errorName"));

    // Dictionary API
    exports.Set("trainDict", Napi::Function::New(env, TrainDict, "trainDict"));
    exports.Set("dictId", Napi::Function::New(env, DictId, "dictId"));
    exports.Set("getDictId", Napi::Function::New(env, GetDictId, "getDictId"));
    exports.Set("requiresDict", Napi::Function::New(env, RequiresDict, "requiresDict"));
    exports.Set("dictGetId", Napi::Function::New(env, DictGetId, "dictGetId"));
    exports.Set("dictSave", Napi::Function::New(env, DictSave, "dictSave"));
    exports.Set("trainDictHuf", Napi::Function::New(env, TrainDictHuf, "trainDictHuf"));
    exports.Set("dictHuf", Napi::Function::New(env, DictHuf, "dictHuf"));
    exports.Set("dictLoad", Napi::Function::New(env, DictLoad, "dictLoad"));
    exports.Set("dictTrain", Napi::Function::New(env, DictTrain, "dictTrain"));
    exports.Set("DICT_SIZE_MAX", Napi::Number::New(env, ZXC_DICT_SIZE_MAX));

    // Library info helpers
    exports.Set("minLevel", Napi::Function::New(env, MinLevel, "minLevel"));
    exports.Set("maxLevel", Napi::Function::New(env, MaxLevel, "maxLevel"));
    exports.Set("defaultLevel", Napi::Function::New(env, DefaultLevel, "defaultLevel"));
    exports.Set("libraryVersion", Napi::Function::New(env, LibraryVersion, "libraryVersion"));

    // Push streaming classes
    exports.Set("Cctx", CctxWrap::GetClass(env));
    exports.Set("Dctx", DctxWrap::GetClass(env));
    exports.Set("CStream", CStreamWrap::GetClass(env));
    exports.Set("DStream", DStreamWrap::GetClass(env));

    // Seekable random-access decompression
    exports.Set("Seekable", SeekableWrap::GetClass(env));
    exports.Set("seekTableSize", Napi::Function::New(env, SeekTableSize, "seekTableSize"));
    exports.Set("writeSeekTable", Napi::Function::New(env, WriteSeekTable, "writeSeekTable"));

    // Compression level constants
    exports.Set("LEVEL_FASTEST", Napi::Number::New(env, ZXC_LEVEL_FASTEST));
    exports.Set("LEVEL_FAST", Napi::Number::New(env, ZXC_LEVEL_FAST));
    exports.Set("LEVEL_DEFAULT", Napi::Number::New(env, ZXC_LEVEL_DEFAULT));
    exports.Set("LEVEL_BALANCED", Napi::Number::New(env, ZXC_LEVEL_BALANCED));
    exports.Set("LEVEL_COMPACT", Napi::Number::New(env, ZXC_LEVEL_COMPACT));
    exports.Set("LEVEL_DENSITY", Napi::Number::New(env, ZXC_LEVEL_DENSITY));
    exports.Set("LEVEL_ULTRA", Napi::Number::New(env, ZXC_LEVEL_ULTRA));
    exports.Set("FAVOR_DECODE_SPEED_DEFAULT",
                Napi::Number::New(env, ZXC_FAVOR_DECODE_SPEED_DEFAULT));
    exports.Set("FAVOR_DECODE_SPEED_MAX", Napi::Number::New(env, ZXC_FAVOR_DECODE_SPEED_MAX));

    // Error constants
    exports.Set("ERROR_MEMORY", Napi::Number::New(env, ZXC_ERROR_MEMORY));
    exports.Set("ERROR_DST_TOO_SMALL", Napi::Number::New(env, ZXC_ERROR_DST_TOO_SMALL));
    exports.Set("ERROR_SRC_TOO_SMALL", Napi::Number::New(env, ZXC_ERROR_SRC_TOO_SMALL));
    exports.Set("ERROR_BAD_MAGIC", Napi::Number::New(env, ZXC_ERROR_BAD_MAGIC));
    exports.Set("ERROR_BAD_VERSION", Napi::Number::New(env, ZXC_ERROR_BAD_VERSION));
    exports.Set("ERROR_BAD_HEADER", Napi::Number::New(env, ZXC_ERROR_BAD_HEADER));
    exports.Set("ERROR_BAD_CHECKSUM", Napi::Number::New(env, ZXC_ERROR_BAD_CHECKSUM));
    exports.Set("ERROR_CORRUPT_DATA", Napi::Number::New(env, ZXC_ERROR_CORRUPT_DATA));
    exports.Set("ERROR_BAD_OFFSET", Napi::Number::New(env, ZXC_ERROR_BAD_OFFSET));
    exports.Set("ERROR_OVERFLOW", Napi::Number::New(env, ZXC_ERROR_OVERFLOW));
    exports.Set("ERROR_IO", Napi::Number::New(env, ZXC_ERROR_IO));
    exports.Set("ERROR_NULL_INPUT", Napi::Number::New(env, ZXC_ERROR_NULL_INPUT));
    exports.Set("ERROR_BAD_BLOCK_TYPE", Napi::Number::New(env, ZXC_ERROR_BAD_BLOCK_TYPE));
    exports.Set("ERROR_BAD_BLOCK_SIZE", Napi::Number::New(env, ZXC_ERROR_BAD_BLOCK_SIZE));
    exports.Set("ERROR_DICT_REQUIRED", Napi::Number::New(env, ZXC_ERROR_DICT_REQUIRED));
    exports.Set("ERROR_DICT_MISMATCH", Napi::Number::New(env, ZXC_ERROR_DICT_MISMATCH));
    exports.Set("ERROR_DICT_TOO_LARGE", Napi::Number::New(env, ZXC_ERROR_DICT_TOO_LARGE));
    exports.Set("ERROR_BAD_LEVEL", Napi::Number::New(env, ZXC_ERROR_BAD_LEVEL));
    exports.Set("ERROR_DICT_UNSUPPORTED", Napi::Number::New(env, ZXC_ERROR_DICT_UNSUPPORTED));
    exports.Set("ERROR_BAD_PARAM", Napi::Number::New(env, ZXC_ERROR_BAD_PARAM));

    return exports;
}

NODE_API_MODULE(zxc_nodejs, Init)
