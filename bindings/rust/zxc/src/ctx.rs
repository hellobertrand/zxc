// SPDX-License-Identifier: BSD-3-Clause
/*
 * ZXC - High-performance lossless compression
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */

//! Block API: reusable single-block compression / decompression contexts,
//! and the crate-private context handles every other API configures from
//! the option structs.

use std::ffi::{c_int, c_void};

use crate::error::error_from_code;
use crate::{CompressOptions, DecompressOptions, Error, Level, Result};

/// Maps a setter's return code to a `Result`.
fn check(rc: c_int) -> Result<()> {
    if rc < 0 {
        Err(error_from_code(rc as i64))
    } else {
        Ok(())
    }
}

/// Thread count for the `FILE*` pipeline: `None` is 0, auto-detect; a value
/// above `i64` is left to the library to refuse ([`Error::BadParam`]).
pub(crate) fn thread_param(threads: Option<usize>) -> i64 {
    threads.map_or(0, |n| i64::try_from(n).unwrap_or(i64::MAX))
}

/// Owned heap `zxc_cctx*`, freed on drop. The C context carries every
/// parameter: the option structs are translated into setter calls here, so
/// the one-shot, block, `FILE*` and push APIs share one translation.
pub(crate) struct RawCctx(*mut zxc_sys::zxc_cctx);

impl RawCctx {
    /// Creates a context with every parameter at its default.
    pub(crate) fn new() -> Result<Self> {
        let ptr = unsafe { zxc_sys::zxc_create_cctx() };
        if ptr.is_null() {
            Err(Error::Memory)
        } else {
            Ok(Self(ptr))
        }
    }

    pub(crate) fn as_ptr(&self) -> *mut zxc_sys::zxc_cctx {
        self.0
    }

    fn set_param(&mut self, param: zxc_sys::zxc_cparam_t, value: i64) -> Result<()> {
        check(unsafe { zxc_sys::zxc_cctx_set_param(self.0, param, value) })
    }

    /// Sets level, checksum, seek table, thread count and speed-bias
    /// parameters. `threads` is read by the `FILE*` pipeline only; the other
    /// APIs ignore it.
    pub(crate) fn set_params(
        &mut self,
        level: Level,
        checksum: bool,
        seekable: bool,
        threads: i64,
        favor_decode_speed: u8,
        favor_encode_speed: bool,
    ) -> Result<()> {
        self.set_param(zxc_sys::ZXC_C_LEVEL, level as i64)?;
        self.set_param(zxc_sys::ZXC_C_CHECKSUM, checksum as i64)?;
        self.set_param(zxc_sys::ZXC_C_SEEKABLE, seekable as i64)?;
        self.set_param(zxc_sys::ZXC_C_THREADS, threads)?;
        // Clear whichever exclusive speed parameter is off before setting the
        // active one, so switching modes on a reused context succeeds while
        // setting both still fails with BadParam.
        if favor_decode_speed == 0 {
            self.set_param(zxc_sys::ZXC_C_FAVOR_DECODE_SPEED, 0)?;
            self.set_param(zxc_sys::ZXC_C_FAVOR_ENCODE_SPEED, favor_encode_speed as i64)
        } else {
            self.set_param(zxc_sys::ZXC_C_FAVOR_ENCODE_SPEED, favor_encode_speed as i64)?;
            self.set_param(zxc_sys::ZXC_C_FAVOR_DECODE_SPEED, favor_decode_speed as i64)
        }
    }

    /// Attaches a copy of the dictionary slices from [`crate::dict_parts`]
    /// (empty detaches); the slices only have to live for this call.
    pub(crate) fn set_dict(&mut self, dict: &[u8], dict_huf: &[u8]) -> Result<()> {
        check(unsafe {
            zxc_sys::zxc_cctx_set_dict(
                self.0,
                crate::dict_ptr(dict),
                dict.len(),
                crate::dict_ptr(dict_huf),
            )
        })
    }

    /// Applies a whole [`CompressOptions`], dictionary included, plus the
    /// thread count the struct does not carry.
    pub(crate) fn configure(&mut self, opts: &CompressOptions, threads: i64) -> Result<()> {
        let (dict, dict_huf) = crate::dict_parts(opts.dict.as_deref(), opts.dict_huf.as_deref())?;
        self.set_params(
            opts.level,
            opts.checksum,
            opts.seekable,
            threads,
            opts.favor_decode_speed,
            opts.favor_encode_speed,
        )?;
        self.set_dict(dict, dict_huf)
    }
}

impl Drop for RawCctx {
    fn drop(&mut self) {
        unsafe { zxc_sys::zxc_free_cctx(self.0) };
    }
}

/// Owned heap `zxc_dctx*`, freed on drop; see [`RawCctx`].
pub(crate) struct RawDctx(*mut zxc_sys::zxc_dctx);

impl RawDctx {
    /// Creates a context with every parameter at its default.
    pub(crate) fn new() -> Result<Self> {
        let ptr = unsafe { zxc_sys::zxc_create_dctx() };
        if ptr.is_null() {
            Err(Error::Memory)
        } else {
            Ok(Self(ptr))
        }
    }

    pub(crate) fn as_ptr(&self) -> *mut zxc_sys::zxc_dctx {
        self.0
    }

    fn set_param(&mut self, param: zxc_sys::zxc_dparam_t, value: i64) -> Result<()> {
        check(unsafe { zxc_sys::zxc_dctx_set_param(self.0, param, value) })
    }

    /// Sets checksum verification and the thread count (`FILE*` pipeline only).
    pub(crate) fn set_params(&mut self, verify_checksum: bool, threads: i64) -> Result<()> {
        self.set_param(zxc_sys::ZXC_D_CHECKSUM, verify_checksum as i64)?;
        self.set_param(zxc_sys::ZXC_D_THREADS, threads)
    }

    /// Attaches a copy of the dictionary slices (empty detaches), as
    /// [`RawCctx::set_dict`] does.
    pub(crate) fn set_dict(&mut self, dict: &[u8], dict_huf: &[u8]) -> Result<()> {
        check(unsafe {
            zxc_sys::zxc_dctx_set_dict(
                self.0,
                crate::dict_ptr(dict),
                dict.len(),
                crate::dict_ptr(dict_huf),
            )
        })
    }

    /// Applies a [`DecompressOptions`]' dictionary, and `verify` as resolved by
    /// the caller for its API.
    pub(crate) fn configure(&mut self, opts: &DecompressOptions, verify: bool) -> Result<()> {
        let (dict, dict_huf) = crate::dict_parts(opts.dict.as_deref(), opts.dict_huf.as_deref())?;
        self.set_params(verify, 0)?;
        self.set_dict(dict, dict_huf)
    }
}

impl Drop for RawDctx {
    fn drop(&mut self) {
        unsafe { zxc_sys::zxc_free_dctx(self.0) };
    }
}

/// Reusable compression context for the Block API.
///
/// Eliminates per-call allocation overhead when compressing many blocks.
/// Internally wraps an opaque `zxc_cctx*` freed automatically on drop.
///
/// # Example
///
/// ```rust,ignore
/// use zxc::{Cctx, CompressOptions, Level};
///
/// let mut cctx = Cctx::new(None)?;
/// let opts = CompressOptions::default().with_level(Level::Default);
/// let mut out = vec![0u8; zxc::compress_block_bound(block.len())];
/// let n = cctx.compress_block(block, &mut out, &opts)?;
/// ```
pub struct Cctx {
    inner: RawCctx,
    dict: Option<Vec<u8>>,
    dict_huf: Option<Vec<u8>>,
    /// The context holds a per-call dictionary instead of the creation-time
    /// one, which the next call without one puts back.
    overridden: bool,
}

// SAFETY: the underlying handle is opaque and the library states contexts
// must not be shared between threads; `Send` is safe, `Sync` is not.
unsafe impl Send for Cctx {}

impl Cctx {
    /// Creates a new compression context.
    ///
    /// When `opts` is `Some`, its level, checksum and seek-table settings are
    /// set on the context (the working buffers are sized on the first call);
    /// `None` keeps the library defaults. A dictionary given here is copied
    /// onto the context and applies to every call that omits one, as in the
    /// Go, Python and Node bindings. Each [`Cctx::compress_block`] call sets
    /// its own options on top.
    pub fn new(opts: Option<&CompressOptions>) -> Result<Self> {
        let mut inner = RawCctx::new()?;
        if let Some(o) = opts {
            inner.configure(o, 0)?;
        }
        Ok(Self {
            inner,
            dict: opts.and_then(|o| o.dict.clone()),
            dict_huf: opts.and_then(|o| o.dict_huf.clone()),
            overridden: false,
        })
    }

    fn prepare_block(&mut self, opts: &CompressOptions) -> Result<()> {
        self.inner.set_params(
            opts.level,
            opts.checksum,
            opts.seekable,
            0,
            opts.favor_decode_speed,
            opts.favor_encode_speed,
        )?;
        let override_dict = opts.dict.is_some() || opts.dict_huf.is_some();
        if override_dict || self.overridden {
            // The creation-time table belongs to the creation-time dictionary.
            let (dict, created_huf) = match opts.dict.as_deref() {
                Some(d) => (Some(d), None),
                None => (self.dict.as_deref(), self.dict_huf.as_deref()),
            };
            let (dict, dict_huf) =
                crate::dict_parts(dict, opts.dict_huf.as_deref().or(created_huf))?;
            self.inner.set_dict(dict, dict_huf)?;
            self.overridden = override_dict;
        }
        Ok(())
    }

    /// Compresses a single block (no file framing).
    ///
    /// Output format: 8-byte block header + payload (+ optional 4-byte checksum).
    /// Use [`compress_block_bound`] to size `dst`. A block carries no dictionary
    /// id: give the decoder the same dictionary options.
    pub fn compress_block(
        &mut self,
        src: &[u8],
        dst: &mut [u8],
        opts: &CompressOptions,
    ) -> Result<usize> {
        self.prepare_block(opts)?;
        let res = unsafe {
            zxc_sys::zxc_compress_block(
                self.inner.as_ptr(),
                src.as_ptr() as *const c_void,
                src.len(),
                dst.as_mut_ptr() as *mut c_void,
                dst.len(),
            )
        };
        if res < 0 {
            Err(error_from_code(res))
        } else {
            Ok(res as usize)
        }
    }

    /// Compresses as much of `src` as fits in `dst` into a single block
    /// (fixed-output compression).
    ///
    /// Returns `(written, consumed)` where `written` is the compressed block
    /// size (`<= dst.len()`) and `consumed` is the number of input bytes the
    /// block holds (`<= src.len()`). Decode with [`Dctx::decompress_block`] or
    /// [`Dctx::decompress_block_safe`], using `consumed` as the decompressed
    /// size.
    pub fn compress_block_destsize(
        &mut self,
        src: &[u8],
        dst: &mut [u8],
        opts: &CompressOptions,
    ) -> Result<(usize, usize)> {
        self.prepare_block(opts)?;
        let mut src_size = src.len();
        let res = unsafe {
            zxc_sys::zxc_compress_block_destsize(
                self.inner.as_ptr(),
                src.as_ptr() as *const c_void,
                &mut src_size,
                dst.as_mut_ptr() as *mut c_void,
                dst.len(),
            )
        };
        if res < 0 {
            Err(error_from_code(res))
        } else {
            Ok((res as usize, src_size))
        }
    }
}

/// Reusable decompression context for the Block API.
///
/// Internally wraps an opaque `zxc_dctx*` freed automatically on drop.
pub struct Dctx {
    inner: RawDctx,
}

unsafe impl Send for Dctx {}

impl Dctx {
    /// Creates a new decompression context.
    pub fn new() -> Result<Self> {
        Ok(Self {
            inner: RawDctx::new()?,
        })
    }

    /// Sets `opts` on the context and runs `call` on the raw handle.
    fn with_options(
        &mut self,
        opts: &DecompressOptions,
        call: impl FnOnce(*mut zxc_sys::zxc_dctx) -> i64,
    ) -> Result<usize> {
        // A bare block cannot say whether it carries a checksum.
        let verify = opts.verify_checksum.unwrap_or(false);
        self.inner.configure(opts, verify)?;
        let res = call(self.inner.as_ptr());
        if res < 0 {
            Err(error_from_code(res))
        } else {
            Ok(res as usize)
        }
    }

    /// Decompresses a single block produced by [`Cctx::compress_block`].
    ///
    /// `dst` should be at least [`decompress_block_bound`]`(uncompressed_size)`
    /// to enable the fast path. For strictly-sized
    /// destinations, use [`Dctx::decompress_block_safe`]. A block carries no
    /// dictionary id: pass the same dictionary options as at compression.
    ///
    /// Nor does it say whether it carries a checksum, so both sides must agree:
    /// verification is off unless `opts.verify_checksum` is `Some(true)`, which
    /// fails on a block compressed without a checksum.
    pub fn decompress_block(
        &mut self,
        src: &[u8],
        dst: &mut [u8],
        opts: &DecompressOptions,
    ) -> Result<usize> {
        self.with_options(opts, |dctx| unsafe {
            zxc_sys::zxc_decompress_block(
                dctx,
                src.as_ptr() as *const c_void,
                src.len(),
                dst.as_mut_ptr() as *mut c_void,
                dst.len(),
            )
        })
    }

    /// Strict-sized variant of [`Dctx::decompress_block`]: accepts
    /// `dst.len() == uncompressed_size` exactly (no tail pad required).
    /// Slightly slower than the fast path; output is bit-identical. Same
    /// checksum and dictionary options as [`Dctx::decompress_block`]; a dictionary decodes
    /// through the bounce path, so `dst` may hold more than the strict tail.
    pub fn decompress_block_safe(
        &mut self,
        src: &[u8],
        dst: &mut [u8],
        opts: &DecompressOptions,
    ) -> Result<usize> {
        self.with_options(opts, |dctx| unsafe {
            zxc_sys::zxc_decompress_block_safe(
                dctx,
                src.as_ptr() as *const c_void,
                src.len(),
                dst.as_mut_ptr() as *mut c_void,
                dst.len(),
            )
        })
    }
}

/// Returns the maximum compressed size for a single block of `input_size`
/// bytes (no file framing).
pub fn compress_block_bound(input_size: usize) -> usize {
    unsafe { zxc_sys::zxc_compress_block_bound(input_size) }
}

/// Returns the minimum destination buffer size required by
/// [`Dctx::decompress_block`] for a block of `uncompressed_size` bytes.
///
/// Accounts for the wild-copy tail pad used by the fast decoder. For a
/// strictly-sized destination, use [`Dctx::decompress_block_safe`] instead
/// and size the buffer to exactly the uncompressed length.
pub fn decompress_block_bound(uncompressed_size: usize) -> usize {
    unsafe { zxc_sys::zxc_decompress_block_bound(uncompressed_size) }
}

/// Estimates peak memory of a [`Cctx`] compressing blocks of up to `src_size`
/// bytes at `level`, with a dictionary of `dict_size` bytes (`0` for none).
///
/// Non-zero `src_size` is raised to [`zxc_sys::ZXC_BLOCK_SIZE_DEFAULT`]
/// (512 KiB), matching the workspace carved by [`Cctx`].
///
/// Returns `0` if `src_size` is `0` or exceeds the native estimator's size
/// limit (2 GiB on 64-bit targets, or `usize::MAX / 32 + 1` on 32-bit), or if
/// `dict_size` exceeds [`crate::ZXC_DICT_SIZE_MAX`].
#[inline]
pub fn estimate_cctx_memory(src_size: usize, level: Level, dict_size: usize) -> usize {
    if src_size == 0 {
        return 0;
    }
    let src_size = src_size.max(zxc_sys::ZXC_BLOCK_SIZE_DEFAULT);
    unsafe { zxc_sys::zxc_estimate_cctx_memory(src_size, level as c_int, dict_size) }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::dict::{train_dict, train_dict_huf};
    use crate::{Error, Level};

    fn corpus() -> Vec<Vec<u8>> {
        (0..48)
            .map(|i| {
                format!(
                    "{{\"id\":{i},\"user\":\"alice_{i}\",\"mail\":\"alice{i}@example.com\",\"role\":\"member\",\"active\":true}}"
                )
                .into_bytes()
            })
            .collect()
    }

    fn trained() -> (Vec<Vec<u8>>, Vec<u8>, Vec<u8>) {
        let corpus = corpus();
        let samples: Vec<&[u8]> = corpus.iter().map(|s| s.as_slice()).collect();
        let dict = train_dict(&samples, 4096).expect("train_dict");
        let huf = train_dict_huf(&samples, &dict)
            .expect("train_dict_huf")
            .to_vec();
        (corpus, dict, huf)
    }

    #[test]
    fn creation_time_dictionary_applies_to_later_calls() {
        let (corpus, dict, huf) = trained();
        let block = &corpus[7];

        let create = CompressOptions::with_level(Level::Default)
            .with_dict(dict.clone())
            .with_dict_huf(huf.clone());
        let mut cctx = Cctx::new(Some(&create)).expect("Cctx::new");

        let mut inherited = vec![0u8; compress_block_bound(block.len())];
        let n_inherited = cctx
            .compress_block(block, &mut inherited, &CompressOptions::default())
            .expect("compress_block with inherited dict");

        // The same block through a dictionary-less context, for contrast.
        let mut plain_ctx = Cctx::new(None).expect("Cctx::new");
        let mut plain = vec![0u8; compress_block_bound(block.len())];
        let n_plain = plain_ctx
            .compress_block(block, &mut plain, &CompressOptions::default())
            .expect("compress_block without dict");

        assert_ne!(
            inherited[..n_inherited],
            plain[..n_plain],
            "the creation-time dictionary was dropped"
        );

        // And it must decode with that dictionary.
        let dopts = DecompressOptions::default()
            .with_dict(dict.clone())
            .with_dict_huf(huf.clone());
        let mut dctx = Dctx::new().expect("Dctx::new");
        let mut out = vec![0u8; block.len() + 64];
        let n = dctx
            .decompress_block(&inherited[..n_inherited], &mut out, &dopts)
            .expect("decompress_block");
        assert_eq!(&out[..n], &block[..]);
    }

    #[test]
    fn block_roundtrip_with_dict_and_table() {
        let (corpus, dict, huf) = trained();
        let block = &corpus[7];
        let mut cctx = Cctx::new(None).unwrap();
        let mut dctx = Dctx::new().unwrap();
        let mut comp = vec![0u8; compress_block_bound(block.len())];
        let mut out = vec![0u8; decompress_block_bound(block.len())];
        let mut exact = vec![0u8; block.len()];

        for (level, table) in [(Level::Default, false), (Level::Ultra, true)] {
            let mut copts = CompressOptions::with_level(level).with_dict(dict.clone());
            let mut dopts = DecompressOptions::default().with_dict(dict.clone());
            if table {
                copts = copts.with_dict_huf(huf.clone());
                dopts = dopts.with_dict_huf(huf.clone());
            }
            let n = cctx
                .compress_block(block, &mut comp, &copts)
                .expect("compress_block");
            let m = dctx
                .decompress_block(&comp[..n], &mut out, &dopts)
                .expect("decompress_block");
            assert_eq!(&out[..m], block.as_slice());
            let k = dctx
                .decompress_block_safe(&comp[..n], &mut exact, &dopts)
                .expect("decompress_block_safe");
            assert_eq!(&exact[..k], block.as_slice());
            // Undecodable without the dictionary.
            assert!(
                dctx.decompress_block(&comp[..n], &mut out, &DecompressOptions::default())
                    .is_err()
            );
        }
    }

    /// Literal-heavy text: small blocks of it prefer a shared table to their own.
    fn skewed(seed: u32, len: usize) -> Vec<u8> {
        const ALPHABET: &[u8] = b"eeeeeeeeeeeettttttttttaaaaaaaaooooooiiiiiinnnnnnsssssrrrrrhhhhlllddduuccmmffppggwwyybbvkxjqz   ";
        let mut rng = seed;
        (0..len)
            .map(|_| {
                rng = rng.wrapping_mul(1_103_515_245).wrapping_add(12_345);
                ALPHABET[(rng >> 16) as usize % ALPHABET.len()]
            })
            .collect()
    }

    #[test]
    fn per_call_dictionary_does_not_inherit_the_creation_table() {
        let samples: Vec<Vec<u8>> = (0..64).map(|i| skewed(100 + i, 1500)).collect();
        let refs: Vec<&[u8]> = samples.iter().map(|s| s.as_slice()).collect();
        let dict = train_dict(&refs, 4096).unwrap();
        let huf = train_dict_huf(&refs, &dict).unwrap().to_vec();
        let other: Vec<u8> = (0..2048u32)
            .map(|i| (i.wrapping_mul(2_654_435_761) >> 24) as u8)
            .collect();

        let block = skewed(9999, 1000);
        let mut comp = vec![0u8; compress_block_bound(block.len())];
        let mut plain = comp.clone();
        let mut out = vec![0u8; decompress_block_bound(block.len())];
        let created = CompressOptions::with_level(Level::Ultra)
            .with_dict(dict.clone())
            .with_dict_huf(huf.clone());
        let call = CompressOptions::with_level(Level::Ultra).with_dict(other.clone());
        let dopts = DecompressOptions::default().with_dict(other.clone());

        let mut cctx = Cctx::new(Some(&created)).unwrap();
        let n = cctx.compress_block(&block, &mut comp, &call).unwrap();
        let m = Cctx::new(None)
            .unwrap()
            .compress_block(&block, &mut plain, &call)
            .unwrap();
        assert_eq!(comp[..n], plain[..m], "the creation-time table leaked");
        let k = Dctx::new()
            .unwrap()
            .decompress_block(&comp[..n], &mut out, &dopts)
            .expect("decodable with the options given to compress");
        assert_eq!(&out[..k], block.as_slice());

        // A call without a dictionary still gets the creation-time pair back.
        let n = cctx
            .compress_block(
                &block,
                &mut comp,
                &CompressOptions::with_level(Level::Ultra),
            )
            .unwrap();
        let pair = DecompressOptions::default()
            .with_dict(dict.clone())
            .with_dict_huf(huf.clone());
        let k = Dctx::new()
            .unwrap()
            .decompress_block(&comp[..n], &mut out, &pair)
            .unwrap();
        assert_eq!(&out[..k], block.as_slice());
    }

    #[test]
    fn wrong_table_length_is_rejected_before_reaching_c() {
        let corpus = corpus();
        let samples: Vec<&[u8]> = corpus.iter().map(|s| s.as_slice()).collect();
        let dict = train_dict(&samples, 4096).expect("train_dict");
        let block = &corpus[3];
        let mut cctx = Cctx::new(None).unwrap();
        let mut comp = vec![0u8; compress_block_bound(block.len())];
        let copts = CompressOptions::default()
            .with_dict(dict.clone())
            .with_dict_huf(vec![0u8; 7]);
        assert!(matches!(
            cctx.compress_block(block, &mut comp, &copts),
            Err(Error::BadHufTable)
        ));
        assert!(matches!(
            crate::compress_with_options(block, &copts),
            Err(Error::BadHufTable)
        ));
        // A wrong length is an error even with no dictionary to attach it to.
        let no_dict = CompressOptions::default().with_dict_huf(vec![0u8; 7]);
        assert!(matches!(
            crate::compress_with_options(block, &no_dict),
            Err(Error::BadHufTable)
        ));
        assert!(matches!(Cctx::new(Some(&no_dict)), Err(Error::BadHufTable)));
    }

    #[test]
    fn compress_block_destsize_roundtrip_and_limits() {
        let data: Vec<u8> = b"The quick brown fox jumps over the lazy dog. 0123456789 "
            .iter()
            .copied()
            .cycle()
            .take(64 * 1024)
            .collect();
        let mut cctx = Cctx::new(None).unwrap();
        let mut dctx = Dctx::new().unwrap();
        let mut dst = vec![0u8; 4096];
        let opts = CompressOptions::with_level(Level::Default).with_checksum();
        let (written, consumed) = cctx
            .compress_block_destsize(&data, &mut dst, &opts)
            .expect("compress_block_destsize");
        assert!(written > 0 && written <= dst.len());
        assert!(consumed > 0 && consumed <= data.len());

        let mut decoded = vec![0u8; consumed];
        let dopts = DecompressOptions {
            verify_checksum: Some(true),
            ..Default::default()
        };
        let n = dctx
            .decompress_block_safe(&dst[..written], &mut decoded, &dopts)
            .expect("decompress_block_safe");
        assert_eq!(n, consumed);
        assert_eq!(&decoded[..n], &data[..consumed]);

        // Destination too small to even hold a header + 1 byte.
        let mut tiny = [0u8; 4];
        assert!(matches!(
            cctx.compress_block_destsize(&data, &mut tiny, &CompressOptions::default()),
            Err(Error::DstTooSmall)
        ));
    }

    #[test]
    fn estimate_cctx_memory_behaves_as_expected() {
        assert_eq!(estimate_cctx_memory(0, Level::Default, 0), 0);
        assert_eq!(
            estimate_cctx_memory(4096, Level::Default, crate::ZXC_DICT_SIZE_MAX + 1),
            0
        );
        // Non-zero src_size below 512 KiB is raised to the default block size.
        let small = estimate_cctx_memory(4096, Level::Default, 0);
        let floor = estimate_cctx_memory(zxc_sys::ZXC_BLOCK_SIZE_DEFAULT, Level::Default, 0);
        assert!(small > 0);
        assert_eq!(small, floor);

        let with_dict = estimate_cctx_memory(4096, Level::Default, 16384);
        assert!(with_dict > small + 16384);
    }

    #[test]
    fn favor_decode_and_encode_speed_options() {
        let data: Vec<u8> = b"repetitive payload for speed bias testing 1234567890 "
            .iter()
            .copied()
            .cycle()
            .take(16 * 1024)
            .collect();

        // One-shot roundtrips with favor_decode_speed and favor_encode_speed.
        let fds = CompressOptions::with_level(Level::Default)
            .with_favor_decode_speed(crate::ZXC_FAVOR_DECODE_SPEED_DEFAULT as u8);
        let c1 = crate::compress_with_options(&data, &fds).expect("favor_decode_speed");
        assert_eq!(crate::decompress(&c1).unwrap(), data);

        let fes = CompressOptions::with_level(Level::Default).with_favor_encode_speed();
        let c2 = crate::compress_with_options(&data, &fes).expect("favor_encode_speed");
        assert_eq!(crate::decompress(&c2).unwrap(), data);

        // Mutually exclusive: setting both returns BadParam.
        let both = CompressOptions::with_level(Level::Default)
            .with_favor_decode_speed(25)
            .with_favor_encode_speed();
        assert!(matches!(
            crate::compress_with_options(&data, &both),
            Err(Error::BadParam)
        ));

        // Out-of-range budget returns BadParam.
        let bad_budget = CompressOptions::with_level(Level::Default)
            .with_favor_decode_speed((crate::ZXC_FAVOR_DECODE_SPEED_MAX + 1) as u8);
        assert!(matches!(
            crate::compress_with_options(&data, &bad_budget),
            Err(Error::BadParam)
        ));

        // Switching between modes on a reused Cctx succeeds.
        let mut cctx = Cctx::new(None).unwrap();
        let mut out = vec![0u8; compress_block_bound(data.len())];
        let n1 = cctx.compress_block(&data, &mut out, &fds).unwrap();
        assert!(n1 > 0);
        let n2 = cctx.compress_block(&data, &mut out, &fes).unwrap();
        assert!(n2 > 0);
        let n3 = cctx.compress_block(&data, &mut out, &fds).unwrap();
        assert!(n3 > 0);

        // Exclusivity on CStream::new and compress_file_with_options.
        assert!(matches!(
            crate::CStream::new(Some(&both)),
            Err(Error::BadParam)
        ));
        assert!(matches!(
            crate::CStream::new(Some(&bad_budget)),
            Err(Error::BadParam)
        ));

        let file_both = crate::StreamCompressOptions::with_level(Level::Default)
            .with_favor_decode_speed(25)
            .with_favor_encode_speed();
        let tmp_in = std::env::temp_dir().join("zxc_rust_speed_in.bin");
        let tmp_out = std::env::temp_dir().join("zxc_rust_speed_out.zxc");
        assert!(matches!(
            crate::compress_file_with_options(&tmp_in, &tmp_out, &file_both),
            Err(crate::StreamError::BufferError(Error::BadParam))
        ));
    }
}
