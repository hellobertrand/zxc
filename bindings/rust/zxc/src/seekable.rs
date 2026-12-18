// SPDX-License-Identifier: BSD-3-Clause
/*
 * ZXC - High-performance lossless compression
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */

//! Seekable API: random-access decompression (single-threaded).
//!
//! A seekable ZXC archive ships with a side seek table that maps
//! uncompressed offsets to the blocks containing them. This lets a
//! decoder fetch only the blocks overlapping a requested byte range,
//! which is much cheaper than decompressing the whole archive.
//!
//! Build a seekable archive by setting [`CompressOptions::seekable`](crate::CompressOptions::seekable)
//! to `true` before passing the options to the streaming or file APIs.
//!
//! # Example
//!
//! ```rust,ignore
//! use zxc::seekable::Seekable;
//!
//! let mut s = Seekable::open("archive.zxc")?;
//! let total = s.decompressed_size();
//! let mut buf = vec![0u8; 1024];
//! let n = s.decompress_range(&mut buf, 0, 1024)?;
//! assert_eq!(n, 1024);
//! ```
//!
//! Multi-threaded range decompression is intentionally not exposed
//! by this crate yet; the underlying `zxc_seekable_decompress_range_mt`
//! symbol is reserved for a future addition.

use std::ffi::{CString, c_void};
use std::path::Path;
use std::ptr::NonNull;

use crate::error::error_from_code;
use crate::{Error, Result};

/// Handle to a seekable ZXC archive.
///
/// Created with [`Seekable::open`] (file-backed) or
/// [`Seekable::from_bytes`] (in-memory). The handle automatically
/// releases its underlying C resources on drop.
pub struct Seekable {
    inner: NonNull<zxc_sys::zxc_seekable>,
    /// When opened via `open`, we own the `FILE*` and must `fclose` it
    /// after the handle is freed.
    file: Option<*mut libc::FILE>,
    /// When opened via `from_bytes`, we own the source buffer for the
    /// lifetime of the handle.
    _buf: Option<Vec<u8>>,
    /// When opened via `open_reader`, we own a heap-allocated
    /// `Box<dyn ReadAt>` whose address is passed as the C `ctx`. Must be
    /// freed after the C handle is released.
    reader_ctx: Option<*mut Box<dyn ReadAt>>,
}

// SAFETY: the underlying handle is opaque and the library guarantees
// per-handle thread affinity. `Send` is safe (move the handle to another
// thread is fine); `Sync` is not (no concurrent calls on the same handle).
// The reader stored behind `reader_ctx` is `Send` by construction:
// `open_reader` requires `R: Send`, so moving the handle (and invoking
// `read_at` from the destination thread) cannot race thread-bound state.
unsafe impl Send for Seekable {}

impl Seekable {
    /// The handle, with the C default of no verification turned on.
    fn verifying(
        inner: NonNull<zxc_sys::zxc_seekable>,
        file: Option<*mut libc::FILE>,
        _buf: Option<Vec<u8>>,
        reader_ctx: Option<*mut Box<dyn ReadAt>>,
    ) -> Self {
        unsafe { zxc_sys::zxc_seekable_set_checksum(inner.as_ptr(), 1) };
        Self {
            inner,
            file,
            _buf,
            reader_ctx,
        }
    }

    /// Opens a seekable archive from an owned in-memory buffer.
    ///
    /// The buffer is held alive for the lifetime of the returned handle.
    /// Use this when the archive is already in memory.
    pub fn from_bytes(data: Vec<u8>) -> Result<Self> {
        let ptr = unsafe { zxc_sys::zxc_seekable_open(data.as_ptr() as *const c_void, data.len()) };
        let inner = NonNull::new(ptr).ok_or(Error::InvalidData)?;
        Ok(Self::verifying(inner, None, Some(data), None))
    }

    /// Opens a seekable archive from a file path.
    ///
    /// The file is opened in binary read mode and remains open for the
    /// lifetime of the returned handle.
    pub fn open<P: AsRef<Path>>(path: P) -> Result<Self> {
        let path_bytes = path_to_cstring(path.as_ref())?;
        let mode = CString::new("rb").map_err(|_| Error::Io)?;
        // SAFETY: both pointers point to valid NUL-terminated strings.
        let f = unsafe { libc::fopen(path_bytes.as_ptr(), mode.as_ptr()) };
        if f.is_null() {
            return Err(Error::Io);
        }
        let ptr = unsafe { zxc_sys::zxc_seekable_open_file(f) };
        let inner = match NonNull::new(ptr) {
            Some(p) => p,
            None => {
                // SAFETY: f was just returned by fopen and not yet freed.
                unsafe { libc::fclose(f) };
                return Err(Error::InvalidData);
            }
        };
        Ok(Self::verifying(inner, Some(f), None, None))
    }

    /// Opens a seekable archive backed by a user-supplied [`ReadAt`]
    /// implementation.
    ///
    /// Use this to plug any storage that supports positional reads behind
    /// the seekable API: an mmap'd region, an HTTP `Range:` client, an S3
    /// object, a custom VFS. The reader is moved into the handle and freed
    /// when the handle is dropped.
    ///
    /// `read_at` is invoked exactly three times during this call (file
    /// header, footer, EOF/SEK block headers), then by each
    /// [`Seekable::decompress_range`] once per seek table group the range
    /// covers and once per block; [`Seekable::block_compressed_size`] reads
    /// the block's group per call.
    ///
    /// # Errors
    ///
    /// Returns [`Error::InvalidData`] if the archive is not a valid
    /// seekable ZXC archive, or if any of the open-time reads fail.
    pub fn open_reader<R: ReadAt + Send + 'static>(reader: R) -> Result<Self> {
        // Heap-allocate the trait object so its address is stable across
        // the FFI boundary. The outer Box gives us a thin pointer to pass
        // as the C `ctx`.
        let boxed: Box<dyn ReadAt> = Box::new(reader);
        let outer: Box<Box<dyn ReadAt>> = Box::new(boxed);
        let size = outer.size();
        let ctx_raw = Box::into_raw(outer);

        let c_reader = zxc_sys::zxc_reader_t {
            read_at: Some(reader_trampoline),
            ctx: ctx_raw as *mut c_void,
            size,
        };

        // SAFETY: `c_reader` is a valid stack-allocated struct; the C library
        // copies its contents at open time.
        let ptr = unsafe { zxc_sys::zxc_seekable_open_reader(&c_reader) };
        let inner = match NonNull::new(ptr) {
            Some(p) => p,
            None => {
                // SAFETY: ctx_raw was just produced by Box::into_raw above
                // and has not been freed. Reclaim ownership to drop it.
                unsafe {
                    drop(Box::from_raw(ctx_raw));
                }
                return Err(Error::InvalidData);
            }
        };
        Ok(Self::verifying(inner, None, None, Some(ctx_raw)))
    }

    /// Total number of data blocks (excludes the EOF marker block).
    ///
    /// Derived from the footer, never stored, so only the archive size bounds it.
    pub fn num_blocks(&self) -> u64 {
        unsafe { zxc_sys::zxc_seekable_get_num_blocks(self.inner.as_ptr()) }
    }

    /// Total decompressed size of the archive in bytes.
    pub fn decompressed_size(&self) -> u64 {
        unsafe { zxc_sys::zxc_seekable_get_decompressed_size(self.inner.as_ptr()) }
    }

    /// On-disk compressed size of a specific block (block header +
    /// payload + optional per-block checksum), read from its seek table
    /// group and checked against bounds only.
    ///
    /// Returns `Ok(None)` if `block_idx` is out of range, and
    /// [`Error::InvalidData`] if the group is unreadable or invalid.
    pub fn block_compressed_size(&self, block_idx: u64) -> Result<Option<u32>> {
        if block_idx >= self.num_blocks() {
            return Ok(None);
        }
        let sz =
            unsafe { zxc_sys::zxc_seekable_get_block_comp_size(self.inner.as_ptr(), block_idx) };
        // 0 is never a real size: the group is unreadable or invalid.
        if sz == 0 {
            Err(Error::InvalidData)
        } else {
            Ok(Some(sz))
        }
    }

    /// Decompressed size of a specific block.
    ///
    /// Returns `None` if `block_idx` is out of range.
    pub fn block_decompressed_size(&self, block_idx: u64) -> Option<u32> {
        if block_idx >= self.num_blocks() {
            return None;
        }
        let sz =
            unsafe { zxc_sys::zxc_seekable_get_block_decomp_size(self.inner.as_ptr(), block_idx) };
        Some(sz)
    }

    /// Attaches a pre-trained dictionary to this seekable handle.
    ///
    /// Required to decompress a frame that was produced with a dictionary; call
    /// it once per dictionary when concatenated frames use several. Pass the
    /// same raw dictionary content used at compression
    /// time, plus its shared literal Huffman table (128 bytes) when the
    /// archive was compressed with one — the archive's dict_id binds the
    /// (dict, table) pair. Both are copied internally by the library, so the
    /// slices need not outlive the call.
    ///
    /// # Errors
    ///
    /// Returns an [`Error`] if the dictionary is invalid or its ID matches no
    /// frame of the archive (ignored when no frame needs one).
    pub fn set_dict(&mut self, dict: &[u8], dict_huf: Option<&[u8]>) -> Result<()> {
        let (dict, huf) = crate::dict_parts(Some(dict), dict_huf)?;
        let rc = unsafe {
            zxc_sys::zxc_seekable_set_dict(
                self.inner.as_ptr(),
                crate::dict_ptr(dict),
                dict.len(),
                crate::dict_ptr(huf),
            )
        };
        if rc < 0 {
            Err(error_from_code(rc as i64))
        } else {
            Ok(())
        }
    }

    /// Turns per-block checksum verification on or off.
    ///
    /// On by default, as in [`decompress`](crate::decompress). No effect on an
    /// archive without checksums. Applies from the next call.
    ///
    /// # Errors
    ///
    /// Returns an [`Error`] if the handle is rejected by the library.
    pub fn set_checksum(&mut self, enabled: bool) -> Result<()> {
        let rc =
            unsafe { zxc_sys::zxc_seekable_set_checksum(self.inner.as_ptr(), i32::from(enabled)) };
        if rc < 0 {
            Err(error_from_code(rc as i64))
        } else {
            Ok(())
        }
    }

    /// Decompresses `len` bytes starting at `offset` (in the original
    /// uncompressed byte stream) into `dst`.
    ///
    /// Only the blocks overlapping the requested range are read and
    /// decompressed. Returns the number of bytes actually written.
    pub fn decompress_range(&mut self, dst: &mut [u8], offset: u64, len: usize) -> Result<usize> {
        let res = unsafe {
            zxc_sys::zxc_seekable_decompress_range(
                self.inner.as_ptr(),
                dst.as_mut_ptr() as *mut c_void,
                dst.len(),
                offset,
                len,
            )
        };
        if res < 0 {
            Err(error_from_code(res))
        } else {
            Ok(res as usize)
        }
    }
}

impl Drop for Seekable {
    fn drop(&mut self) {
        // SAFETY: inner was created by zxc_seekable_open / _open_file /
        // _open_reader and has not been freed yet. Free the C handle
        // first so no in-flight `read_at` calls reference our reader_ctx.
        unsafe { zxc_sys::zxc_seekable_free(self.inner.as_ptr()) };
        if let Some(f) = self.file.take() {
            // SAFETY: f was returned by libc::fopen above.
            unsafe { libc::fclose(f) };
        }
        if let Some(ctx) = self.reader_ctx.take() {
            // SAFETY: ctx was produced by Box::into_raw in open_reader
            // and has not been freed. The C handle was just freed above,
            // so no further read_at calls are possible.
            unsafe {
                drop(Box::from_raw(ctx));
            }
        }
    }
}

/// Storage-agnostic positional reader for [`Seekable::open_reader`].
///
/// Implement this trait on any type that can serve byte ranges of a ZXC
/// archive: an mmap'd region, an HTTP range-request client, an S3 object, a
/// custom VFS, or any kernel-space file descriptor.
///
/// # Contract
///
/// - [`ReadAt::size`] returns the total size of the archive in bytes and
///   should be constant for the lifetime of the reader.
/// - [`ReadAt::read_at`] must fill `dst` completely from the requested
///   `offset`. Short reads are reported as errors by the library.
///
/// # Thread safety (future)
///
/// The current Rust crate only exposes the single-threaded
/// [`Seekable::decompress_range`], so implementations do not need to be
/// thread-safe. A future multi-threaded entry point will require
/// `Send + Sync`.
pub trait ReadAt {
    /// Total size of the archive in bytes.
    fn size(&self) -> u64;

    /// Reads exactly `dst.len()` bytes at `offset` into `dst`.
    ///
    /// Returning `Err` (or panicking) causes the surrounding ZXC operation
    /// to fail with an I/O error.
    fn read_at(&self, dst: &mut [u8], offset: u64) -> std::io::Result<()>;
}

/// Trampoline invoked by the C library on every read. Translates the
/// C-level `(ctx, dst, len, offset)` call into a Rust [`ReadAt::read_at`]
/// invocation. Panics across the FFI boundary are caught and surfaced as
/// `ZXC_ERROR_IO`.
unsafe extern "C" fn reader_trampoline(
    ctx: *mut c_void,
    dst: *mut c_void,
    len: usize,
    offset: u64,
) -> i64 {
    let result = std::panic::catch_unwind(|| {
        // SAFETY: ctx is the `Box<Box<dyn ReadAt>>` raw pointer we stored
        // in `Seekable::reader_ctx`. It remains valid for the lifetime of
        // the seekable handle, and `read_at` is only called between
        // `open_reader` and `Drop`.
        let reader: &Box<dyn ReadAt> = unsafe { &*(ctx as *const Box<dyn ReadAt>) };
        // SAFETY: the C library guarantees `dst` points to `len` writable
        // bytes for the duration of the call. They start uninitialized, and a
        // safe `read_at` may read them: zero them first.
        let buf = unsafe {
            std::ptr::write_bytes(dst as *mut u8, 0, len);
            std::slice::from_raw_parts_mut(dst as *mut u8, len)
        };
        match reader.read_at(buf, offset) {
            Ok(()) => len as i64,
            Err(_) => zxc_sys::ZXC_ERROR_IO as i64,
        }
    });
    result.unwrap_or(zxc_sys::ZXC_ERROR_IO as i64)
}

/// Encoded byte size of a seek table covering `num_blocks` data blocks,
/// or 0 when that size does not fit a `usize`.
///
/// Use this to size a destination buffer for [`write_seek_table`].
pub fn seek_table_size(num_blocks: u64) -> usize {
    unsafe { zxc_sys::zxc_seek_table_size(num_blocks) }
}

/// Low-level: writes a seek table (header + entries) into `dst`.
///
/// `comp_sizes` is the slice of per-block on-disk compressed sizes, in
/// order. Most callers do not need this directly - the streaming and
/// file APIs already emit a seek table when
/// [`CompressOptions::seekable`](crate::CompressOptions::seekable) is set.
pub fn write_seek_table(dst: &mut [u8], comp_sizes: &[u32]) -> Result<usize> {
    let res = unsafe {
        zxc_sys::zxc_write_seek_table(
            dst.as_mut_ptr(),
            dst.len(),
            comp_sizes.as_ptr(),
            comp_sizes.len() as u64,
        )
    };
    if res < 0 {
        Err(error_from_code(res))
    } else {
        Ok(res as usize)
    }
}

#[cfg(unix)]
fn path_to_cstring(path: &Path) -> Result<CString> {
    use std::os::unix::ffi::OsStrExt;
    CString::new(path.as_os_str().as_bytes()).map_err(|_| Error::Io)
}

#[cfg(windows)]
fn path_to_cstring(path: &Path) -> Result<CString> {
    // libc::fopen on Windows expects an ANSI path. Round-trip through
    // the lossy UTF-8 representation - paths with characters outside
    // the active code page are not supported by this convenience entry
    // point; use `from_bytes` after reading the file yourself if you
    // need full Unicode path support.
    let s = path.to_str().ok_or(Error::Io)?;
    CString::new(s).map_err(|_| Error::Io)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{CompressOptions, Level, compress_with_options};

    fn build_archive(data: &[u8]) -> Vec<u8> {
        let opts = CompressOptions {
            level: Level::Default,
            checksum: true,
            seekable: true,
            ..Default::default()
        };
        compress_with_options(data, &opts).expect("compression failed")
    }

    #[test]
    fn a_corrupted_block_is_silent_without_verification() {
        // Incompressible on purpose: a RAW block memcpys a flipped byte straight
        // through, so the decode succeeds and only the checksum objects. A
        // compressible payload would pin this test to today's encoder output.
        let mut rng: u32 = 0x2E5B_9A17;
        let payload: Vec<u8> = (0..262_144)
            .map(|_| {
                rng = rng.wrapping_mul(1_103_515_245).wrapping_add(12_345);
                (rng >> 16) as u8
            })
            .collect();
        let mut arc = build_archive(&payload);
        assert_eq!(arc[16], 0, "block 0 must be RAW for this test");
        // 16-byte file header, then block 0's header (8 bytes), then payload.
        arc[16 + 8 + 4] ^= 0xFF;

        let mut out = vec![0u8; 512];
        // Default is on.
        let mut on = Seekable::from_bytes(arc.clone()).expect("open failed");
        assert!(matches!(
            on.decompress_range(&mut out, 0, 512),
            Err(Error::BadChecksum)
        ));

        // Opted out: bytes come back, wrong.
        let mut off = Seekable::from_bytes(arc).expect("open failed");
        off.set_checksum(false).expect("set_checksum(false)");
        assert_eq!(off.decompress_range(&mut out, 0, 512).unwrap(), 512);
        assert_ne!(&out[..], &payload[..512]);
    }

    #[test]
    fn from_bytes_roundtrip() {
        let payload: Vec<u8> = (0..32_768).map(|i| (i as u8).wrapping_mul(31)).collect();
        let compressed = build_archive(&payload);

        let mut s = Seekable::from_bytes(compressed).expect("open failed");
        assert_eq!(s.decompressed_size(), payload.len() as u64);
        assert!(s.num_blocks() >= 1);

        // Block accessors must round-trip on the first block.
        assert!(s.block_compressed_size(0).unwrap().unwrap() > 0);
        assert!(s.block_decompressed_size(0).unwrap() > 0);
        assert!(s.block_compressed_size(s.num_blocks()).unwrap().is_none());

        // Full-range decompression.
        let mut out = vec![0u8; payload.len()];
        let n = s
            .decompress_range(&mut out, 0, payload.len())
            .expect("decompress_range failed");
        assert_eq!(n, payload.len());
        assert_eq!(out, payload);
    }

    #[test]
    fn partial_range() {
        let payload: Vec<u8> = (0..16_384).map(|i| (i as u8) ^ 0xA5).collect();
        let compressed = build_archive(&payload);

        let mut s = Seekable::from_bytes(compressed).expect("open failed");
        let start = 1024usize;
        let len = 4096usize;
        let mut out = vec![0u8; len];
        let n = s
            .decompress_range(&mut out, start as u64, len)
            .expect("decompress_range failed");
        assert_eq!(n, len);
        assert_eq!(out, payload[start..start + len]);
    }

    #[test]
    fn forged_group_is_an_error_not_out_of_range() {
        let payload: Vec<u8> = (0..32_768).map(|i| (i as u8).wrapping_mul(31)).collect();
        let mut arc = build_archive(&payload);
        let n = Seekable::from_bytes(arc.clone())
            .expect("open failed")
            .num_blocks() as usize;
        // Group 0's anchor opens the table, before the footer, whose length the
        // last byte gives.
        let table = n.div_ceil(64) * 8 + n * 4;
        let lens = arc[arc.len() - 1] as usize;
        let footer = (lens & 7) + (lens >> 4) + 3 + if arc[6] & 0x80 != 0 { 8 } else { 0 };
        let anchor = arc.len() - footer - table;
        assert_eq!(arc[anchor], 16, "not group 0's anchor");
        arc[anchor] ^= 0xFF;

        // Groups are checked on access, not at open.
        let s = Seekable::from_bytes(arc).expect("open must not scan the table");
        assert!(matches!(
            s.block_compressed_size(0),
            Err(Error::InvalidData)
        ));
        assert!(s.block_compressed_size(s.num_blocks()).unwrap().is_none());
    }

    #[test]
    fn invalid_buffer_fails() {
        let garbage = vec![0u8; 32];
        assert!(Seekable::from_bytes(garbage).is_err());
    }

    /// In-memory `ReadAt` impl backed by a Vec. The cell counts invocations
    /// so the test can assert lazy I/O at open and per-block reads.
    struct VecReader {
        data: Vec<u8>,
        calls: std::cell::Cell<u32>,
    }

    impl VecReader {
        fn new(data: Vec<u8>) -> Self {
            Self {
                data,
                calls: std::cell::Cell::new(0),
            }
        }
    }

    impl ReadAt for VecReader {
        fn size(&self) -> u64 {
            self.data.len() as u64
        }
        fn read_at(&self, dst: &mut [u8], offset: u64) -> std::io::Result<()> {
            self.calls.set(self.calls.get() + 1);
            let off = offset as usize;
            if off
                .checked_add(dst.len())
                .map_or(true, |end| end > self.data.len())
            {
                return Err(std::io::Error::new(
                    std::io::ErrorKind::UnexpectedEof,
                    "out of bounds",
                ));
            }
            dst.copy_from_slice(&self.data[off..off + dst.len()]);
            Ok(())
        }
    }

    #[test]
    fn open_reader_roundtrip() {
        let payload: Vec<u8> = (0..64_000).map(|i| (i as u8) ^ 0x5A).collect();
        let archive = build_archive(&payload);
        let archive_len = archive.len();

        let mut s = Seekable::open_reader(VecReader::new(archive)).expect("open_reader failed");
        assert_eq!(s.decompressed_size(), payload.len() as u64);
        assert!(s.num_blocks() >= 1);
        let _ = archive_len; // silence unused

        let mut out = vec![0u8; payload.len()];
        let n = s
            .decompress_range(&mut out, 0, payload.len())
            .expect("decompress_range failed");
        assert_eq!(n, payload.len());
        assert_eq!(out, payload);

        // Sub-range read.
        let start = 1024usize;
        let len = 8192usize;
        let mut out = vec![0u8; len];
        let n = s
            .decompress_range(&mut out, start as u64, len)
            .expect("decompress_range failed");
        assert_eq!(n, len);
        assert_eq!(out, payload[start..start + len]);
    }

    /// Fails if the buffer `read_at` is handed holds anything but zeros.
    struct ZeroedDstReader(Vec<u8>);

    impl ReadAt for ZeroedDstReader {
        fn size(&self) -> u64 {
            self.0.len() as u64
        }
        fn read_at(&self, dst: &mut [u8], offset: u64) -> std::io::Result<()> {
            if dst.iter().any(|&b| b != 0) {
                return Err(std::io::Error::other("uninitialized dst"));
            }
            let off = offset as usize;
            dst.copy_from_slice(&self.0[off..off + dst.len()]);
            Ok(())
        }
    }

    #[test]
    fn open_reader_hands_out_zeroed_buffers() {
        let payload = b"seekable record payload ".repeat(40_000);
        let reader = ZeroedDstReader(build_archive(&payload));
        let mut s = Seekable::open_reader(reader).expect("open_reader failed");
        let mut out = vec![0xAAu8; 4096];
        s.decompress_range(&mut out, 100_000, 4096)
            .expect("decompress_range failed");
        assert_eq!(out, payload[100_000..104_096]);
    }

    #[test]
    fn open_reader_invalid_archive_releases_reader() {
        // 64 bytes of zeros: passes the minimum-size check but parses as
        // invalid. open_reader must fail and free our reader_ctx box
        // (verified at runtime by miri / address sanitizer; here we just
        // check the Err path).
        let r = VecReader::new(vec![0u8; 64]);
        assert!(Seekable::open_reader(r).is_err());
    }

    #[test]
    fn set_dict_range_roundtrip() {
        use crate::{ZXC_DICT_SIZE_MAX, train_dict};

        // Train a dictionary from repetitive records, then build a seekable,
        // dict-compressed archive over many such records.
        let records: Vec<Vec<u8>> = (0..64)
            .map(|i| {
                format!("record#{i:04}:status=ok;region=eu-west;payload=AAAAAAAAAAAAAAAA;\n")
                    .into_bytes()
            })
            .collect();
        let refs: Vec<&[u8]> = records.iter().map(|r| r.as_slice()).collect();
        let dict = train_dict(&refs, ZXC_DICT_SIZE_MAX).expect("train_dict failed");

        let mut payload = Vec::new();
        for _ in 0..512 {
            for r in &records {
                payload.extend_from_slice(r);
            }
        }

        let opts = CompressOptions {
            level: Level::Default,
            checksum: true,
            seekable: true,
            dict: Some(dict.clone()),
            ..Default::default()
        };
        let archive = compress_with_options(&payload, &opts).expect("compression failed");

        let mut s = Seekable::from_bytes(archive).expect("open failed");
        s.set_dict(&dict, None).expect("set_dict failed");

        assert_eq!(s.decompressed_size(), payload.len() as u64);

        // Full-range roundtrip.
        let mut out = vec![0u8; payload.len()];
        let n = s
            .decompress_range(&mut out, 0, payload.len())
            .expect("full range failed");
        assert_eq!(n, payload.len());
        assert_eq!(out, payload);

        // Sub-range roundtrip.
        let start = 5000usize;
        let len = 8192usize;
        let mut out = vec![0u8; len];
        let n = s
            .decompress_range(&mut out, start as u64, len)
            .expect("sub range failed");
        assert_eq!(n, len);
        assert_eq!(out, payload[start..start + len]);
    }

    #[test]
    fn seek_table_size_matches_write() {
        let comp_sizes = [128u32, 256, 200, 4];
        let expected = seek_table_size(comp_sizes.len() as u64);
        let mut buf = vec![0u8; expected];
        let written = write_seek_table(&mut buf, &comp_sizes).expect("write failed");
        assert_eq!(written, expected);
    }
}
