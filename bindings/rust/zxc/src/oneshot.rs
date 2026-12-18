// SPDX-License-Identifier: BSD-3-Clause
/*
 * ZXC - High-performance lossless compression
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */

//! One-shot compress / decompress entry points and library version helpers.

use std::ffi::c_void;

use zxc_sys::{ZXC_VERSION_MAJOR, ZXC_VERSION_MINOR, ZXC_VERSION_PATCH};

use crate::ctx::{RawCctx, RawDctx};
use crate::error::error_from_code;
use crate::{CompressOptions, DecompressOptions, Error, Level, Result};

/// Returns the maximum compressed size for an input of the given size.
///
/// Use this to allocate a buffer before calling [`compress_to`].
///
/// # Example
///
/// ```rust
/// let bound = zxc::compress_bound(1024);
/// assert!(bound > 1024); // Accounts for headers and worst-case expansion
/// ```
#[inline]
pub fn compress_bound(input_size: usize) -> usize {
    unsafe { zxc_sys::zxc_compress_bound(input_size) }
}

/// Compresses data with the specified level.
///
/// This is a convenience function that allocates the output buffer automatically.
/// For zero-allocation usage, see [`compress_to`].
///
/// # Arguments
///
/// * `data` - The data to compress
/// * `level` - Compression level
/// * `checksum` - Optional checksum for data integrity (`None` = disabled for maximum performance)
///
/// # Example
///
/// ```rust
/// use zxc::{compress, Level};
///
/// let data = b"Hello, world!";
///
/// // Maximum performance (no checksum)
/// let compressed = compress(data, Level::Default, None)?;
///
/// // With data integrity verification
/// let compressed = compress(data, Level::Default, Some(true))?;
/// # Ok::<(), zxc::Error>(())
/// ```
pub fn compress(data: &[u8], level: Level, checksum: Option<bool>) -> Result<Vec<u8>> {
    let opts = CompressOptions {
        level,
        checksum: checksum.unwrap_or(false),
        ..Default::default()
    };
    compress_with_options(data, &opts)
}

/// Compresses data with full options control.
///
/// # Example
///
/// ```rust
/// use zxc::{compress_with_options, CompressOptions, Level};
///
/// let data = b"Hello, world!";
/// let opts = CompressOptions::with_level(Level::Compact);
/// let compressed = compress_with_options(data, &opts)?;
/// # Ok::<(), zxc::Error>(())
/// ```
pub fn compress_with_options(data: &[u8], options: &CompressOptions) -> Result<Vec<u8>> {
    let bound = compress_bound(data.len());
    let mut output = Vec::with_capacity(bound);

    let written = unsafe { impl_compress(data, output.as_mut_ptr(), output.capacity(), options)? };

    unsafe {
        output.set_len(written);
    }
    Ok(output)
}

/// Helper to handle the raw compression call.
///
/// # Safety
///
/// `dst_ptr` must be valid for writes up to `dst_cap` bytes.
#[inline(always)]
unsafe fn impl_compress(
    data: &[u8],
    dst_ptr: *mut u8,
    dst_cap: usize,
    options: &CompressOptions,
) -> Result<usize> {
    // A wrong table length is refused before anything is allocated.
    crate::dict_parts(options.dict.as_deref(), options.dict_huf.as_deref())?;
    let simple = !options.checksum
        && !options.seekable
        && options.dict.is_none()
        && options.favor_decode_speed == 0
        && !options.favor_encode_speed;
    let written = if simple {
        // The simple form: one level, every other parameter at its default.
        unsafe {
            zxc_sys::zxc_compress(
                data.as_ptr() as *const c_void,
                data.len(),
                dst_ptr as *mut c_void,
                dst_cap,
                options.level as i32,
            )
        }
    } else {
        let mut cctx = RawCctx::new()?;
        cctx.configure(options, 0)?;
        unsafe {
            zxc_sys::zxc_compress_cctx(
                cctx.as_ptr(),
                data.as_ptr() as *const c_void,
                data.len(),
                dst_ptr as *mut c_void,
                dst_cap,
            )
        }
    };

    if written < 0 {
        return Err(error_from_code(written));
    }

    if written == 0 && !data.is_empty() {
        return Err(Error::InvalidData);
    }

    Ok(written as usize)
}

/// Compresses data into a pre-allocated buffer.
///
/// Returns the number of bytes written to `output`.
///
/// # Errors
///
/// Returns an [`Error`] if the output buffer is too small or an internal
/// error occurs.
///
/// # Example
///
/// ```rust
/// use zxc::{compress_to, compress_bound, CompressOptions};
///
/// let data = b"Hello, world!";
/// let mut output = vec![0u8; compress_bound(data.len())];
/// let size = compress_to(data, &mut output, &CompressOptions::default())?;
/// output.truncate(size);
/// # Ok::<(), zxc::Error>(())
/// ```
pub fn compress_to(data: &[u8], output: &mut [u8], options: &CompressOptions) -> Result<usize> {
    unsafe { impl_compress(data, output.as_mut_ptr(), output.len(), options) }
}

/// Returns the original uncompressed size from compressed data, summed over
/// concatenated archives.
///
/// This reads the footers without performing decompression.
/// Returns `None` if the data is invalid or truncated.
///
/// # Example
///
/// ```rust
/// use zxc::{compress, decompressed_size, Level};
///
/// let data = b"Hello, world!";
/// let compressed = compress(data, Level::Default, None)?;
/// let size = decompressed_size(&compressed);
/// assert_eq!(size, Some(data.len() as u64));
/// # Ok::<(), zxc::Error>(())
/// ```
pub fn decompressed_size(compressed: &[u8]) -> Option<u64> {
    let size = unsafe {
        zxc_sys::zxc_get_decompressed_size(compressed.as_ptr() as *const c_void, compressed.len())
    };

    if size != 0 {
        return Some(size);
    }
    // The C call also returns 0 on failure. The probe covers concatenated empty
    // frames, which frame_info refuses, but not a dictionary-bound frame, which it
    // would have to decode: hence both.
    let probe = unsafe {
        zxc_sys::zxc_decompress(
            compressed.as_ptr() as *const c_void,
            compressed.len(),
            std::ptr::null_mut(),
            0,
        )
    };
    (frame_info(compressed).is_ok() || probe == 0).then_some(0)
}

/// What a frame's header and footer declare, read by [`frame_info`].
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct FrameInfo {
    /// Source bytes the frame decodes to.
    pub decompressed_size: u64,
    /// Compressed bytes of the frame, footer included.
    pub compressed_size: u64,
    /// Archive digest; 0 when `has_checksum` is false.
    pub digest: u64,
    /// Block size in bytes.
    pub block_size: usize,
    /// Dictionary the frame needs; 0 for none.
    pub dict_id: u32,
    /// Format version of the frame.
    pub format_version: u8,
    /// Blocks carry checksums and the footer a digest.
    pub has_checksum: bool,
    /// A seek table precedes the footer.
    pub has_seek_table: bool,
}

/// Reads a frame's header and footer, without decoding.
///
/// The frame must span all of `compressed`: concatenated archives are refused,
/// [`decompressed_size`] gives their total. Blocks are not read, so a frame that
/// passes may still fail to decode.
///
/// # Example
///
/// ```rust
/// use zxc::{compress, frame_info, Level};
///
/// let data = b"Hello, world!";
/// let compressed = compress(data, Level::Default, None)?;
/// let info = frame_info(&compressed)?;
/// assert_eq!(info.decompressed_size, data.len() as u64);
/// assert_eq!(info.compressed_size, compressed.len() as u64);
/// # Ok::<(), zxc::Error>(())
/// ```
pub fn frame_info(compressed: &[u8]) -> Result<FrameInfo> {
    let mut fi = zxc_sys::zxc_frame_info_t::default();
    let rc = unsafe {
        zxc_sys::zxc_get_frame_info(
            compressed.as_ptr() as *const c_void,
            compressed.len(),
            &mut fi,
            std::mem::size_of::<zxc_sys::zxc_frame_info_t>(),
        )
    };
    if rc < 0 {
        return Err(error_from_code(rc as i64));
    }
    Ok(FrameInfo {
        decompressed_size: fi.decompressed_size,
        compressed_size: fi.compressed_size,
        digest: fi.digest,
        block_size: fi.block_size,
        dict_id: fi.dict_id,
        format_version: fi.format_version,
        has_checksum: fi.has_checksum != 0,
        has_seek_table: fi.has_seek_table != 0,
    })
}

/// Decompresses ZXC-compressed data.
///
/// This is a convenience function that queries the output size and allocates
/// the buffer automatically. For zero-allocation usage, see [`decompress_to`].
/// Checksums are verified when the archive carries them.
///
/// # Example
///
/// ```rust
/// use zxc::{compress, decompress, Level};
///
/// let data = b"Hello, world!";
/// let compressed = compress(data, Level::Default, None)?;
/// let decompressed = decompress(&compressed)?;
/// assert_eq!(&decompressed[..], &data[..]);
/// # Ok::<(), zxc::Error>(())
/// ```
pub fn decompress(compressed: &[u8]) -> Result<Vec<u8>> {
    decompress_with_options(compressed, &DecompressOptions::default())
}

/// Decompresses data with full options control.
pub fn decompress_with_options(compressed: &[u8], options: &DecompressOptions) -> Result<Vec<u8>> {
    // Invalid input falls through with size 0, for the C decoder to name the error.
    let claimed = decompressed_size(compressed).unwrap_or(0);
    // The footer is untrusted: its claim can exceed usize, or what the allocator grants.
    let size = usize::try_from(claimed).map_err(|_| Error::Memory)?;
    let mut output: Vec<u8> = Vec::new();
    output.try_reserve_exact(size).map_err(|_| Error::Memory)?;

    let written =
        unsafe { impl_decompress(compressed, output.as_mut_ptr(), output.capacity(), options)? };

    if written != size {
        return Err(Error::InvalidData);
    }

    unsafe {
        output.set_len(written);
    }
    Ok(output)
}

/// Helper to handle the raw decompression call.
///
/// # Safety
///
/// `dst_ptr` must be valid for writes up to `dst_cap` bytes.
#[inline(always)]
unsafe fn impl_decompress(
    compressed: &[u8],
    dst_ptr: *mut u8,
    dst_cap: usize,
    options: &DecompressOptions,
) -> Result<usize> {
    crate::dict_parts(options.dict.as_deref(), options.dict_huf.as_deref())?;
    let simple = !options.verify_frame() && options.dict.is_none();
    let written = if simple {
        // The simple form: no checksum verification, no dictionary.
        unsafe {
            zxc_sys::zxc_decompress(
                compressed.as_ptr() as *const c_void,
                compressed.len(),
                dst_ptr as *mut c_void,
                dst_cap,
            )
        }
    } else {
        let mut dctx = RawDctx::new()?;
        dctx.configure(options, options.verify_frame())?;
        unsafe {
            zxc_sys::zxc_decompress_dctx(
                dctx.as_ptr(),
                compressed.as_ptr() as *const c_void,
                compressed.len(),
                dst_ptr as *mut c_void,
                dst_cap,
            )
        }
    };

    if written < 0 {
        return Err(error_from_code(written));
    }

    // A non-negative return is a success: `written == 0` is valid (empty payload).
    Ok(written as usize)
}

/// Decompresses data into a pre-allocated buffer.
///
/// Returns the number of bytes written to `output`.
///
/// # Errors
///
/// Returns an error if decompression fails due to invalid data, corruption,
/// or insufficient output buffer size.
pub fn decompress_to(
    compressed: &[u8],
    output: &mut [u8],
    options: &DecompressOptions,
) -> Result<usize> {
    unsafe { impl_decompress(compressed, output.as_mut_ptr(), output.len(), options) }
}

/// Returns the library version as a tuple (major, minor, patch).
pub fn version() -> (u32, u32, u32) {
    (ZXC_VERSION_MAJOR, ZXC_VERSION_MINOR, ZXC_VERSION_PATCH)
}

/// Returns the library version as a string.
///
/// This value is the compile-time version baked into the `zxc-sys` crate.
/// For the runtime-linked library version (useful to detect a mismatched
/// shared library), call [`runtime_version`].
pub fn version_string() -> String {
    format!(
        "{}.{}.{}",
        ZXC_VERSION_MAJOR, ZXC_VERSION_MINOR, ZXC_VERSION_PATCH
    )
}

/// Returns the version string reported by the linked native library
/// (e.g. `"0.10.0"`). Useful for verifying that the dynamically-linked
/// libzxc matches the version `zxc-sys` was built against.
pub fn runtime_version() -> &'static str {
    unsafe {
        let ptr = zxc_sys::zxc_version_string();
        std::ffi::CStr::from_ptr(ptr).to_str().unwrap_or("")
    }
}

/// Returns the release code name reported by the linked native library
/// (e.g. `"Hydrogen"`). Informational only; compare versions with
/// [`runtime_version`].
pub fn runtime_codename() -> &'static str {
    unsafe {
        let ptr = zxc_sys::zxc_version_codename();
        std::ffi::CStr::from_ptr(ptr).to_str().unwrap_or("")
    }
}

/// Returns the minimum supported compression level (currently `1`).
///
/// Equivalent to [`Level::Fastest`] as an integer.
pub fn min_level() -> i32 {
    unsafe { zxc_sys::zxc_min_level() }
}

/// Returns the maximum supported compression level (currently `7`).
///
/// Equivalent to [`Level::Ultra`] as an integer.
pub fn max_level() -> i32 {
    unsafe { zxc_sys::zxc_max_level() }
}

/// Returns the default compression level (currently `3`).
///
/// Equivalent to [`Level::Default`] as an integer.
pub fn default_level() -> i32 {
    unsafe { zxc_sys::zxc_default_level() }
}

#[cfg(test)]
mod tests {
    use crate::*;

    #[test]
    fn frame_info_reads_header_and_footer() {
        let data = b"frame info ".repeat(500);
        for checksum in [false, true] {
            let comp = compress(&data, Level::Default, Some(checksum)).unwrap();
            let fi = frame_info(&comp).unwrap();
            assert_eq!(fi.decompressed_size, data.len() as u64);
            assert_eq!(fi.compressed_size, comp.len() as u64);
            assert_eq!(fi.has_checksum, checksum);
            assert_eq!(fi.digest != 0, checksum);
            assert!(!fi.has_seek_table);
            assert_eq!(fi.dict_id, 0);
            assert!(fi.block_size >= 4096);
        }
        let mut comp = compress(&data, Level::Default, None).unwrap();
        comp.push(0);
        assert!(
            frame_info(&comp).is_err(),
            "a trailing byte must be refused"
        );
        assert!(frame_info(&[]).is_err());
    }

    #[test]
    fn test_roundtrip() {
        let data = b"Hello, ZXC! This is a test of the safe Rust wrapper.";
        let compressed = compress(data, Level::Default, None).unwrap();
        let decompressed = decompress(&compressed).unwrap();
        assert_eq!(&decompressed[..], &data[..]);
    }

    #[test]
    fn test_all_levels() {
        let data = b"Test data with repetition: CCCCCCCCCCCCCCCCCCCCCCCCCCCCCC";

        for level in Level::all() {
            let compressed = compress(data, *level, None).unwrap();
            let decompressed = decompress(&compressed).unwrap();
            assert_eq!(
                &decompressed[..],
                &data[..],
                "Roundtrip failed at level {:?}",
                level
            );
        }
    }

    #[test]
    fn test_empty() {
        // Empty input is valid: it produces a well-formed (header + EOF + footer)
        // archive that round-trips back to empty.
        let data: &[u8] = b"";
        let compressed = compress(data, Level::Default, None).expect("compress empty");
        let decompressed = decompress(&compressed).expect("decompress empty");
        assert!(
            decompressed.is_empty(),
            "empty data must round-trip to empty"
        );
    }

    #[test]
    fn test_checksum_options() {
        let data = b"Test with and without checksum";

        // With checksum
        let opts_with = CompressOptions::with_level(Level::Default).with_checksum();
        let compressed = compress_with_options(data, &opts_with).unwrap();
        let decompressed = decompress(&compressed).unwrap();
        assert_eq!(&decompressed[..], &data[..]);

        // Without checksum
        let opts_without = CompressOptions::with_level(Level::Fast);
        let compressed = compress_with_options(data, &opts_without).unwrap();
        let decompressed =
            decompress_with_options(&compressed, &DecompressOptions::skip_checksum()).unwrap();
        assert_eq!(&decompressed[..], &data[..]);
    }

    #[test]
    fn checksum_builders() {
        let has = |opts: &CompressOptions| {
            let frame = compress_with_options(b"builders", opts).unwrap();
            frame_info(&frame).unwrap().has_checksum
        };
        let on = CompressOptions::with_level(Level::Fast).with_checksum();
        assert!(has(&on));
        #[allow(deprecated)]
        let off = on.without_checksum();
        assert!(!has(&off));
    }

    #[test]
    fn test_decompressed_size() {
        let data = b"Hello, world! Testing decompressed_size function.";
        let compressed = compress(data, Level::Default, None).unwrap();
        let size = decompressed_size(&compressed);
        assert_eq!(size, Some(data.len() as u64));
    }

    #[test]
    fn decompressed_size_tells_empty_from_invalid() {
        let empty = compress(b"", Level::Default, None).unwrap();
        assert_eq!(decompressed_size(&empty), Some(0));
        assert_eq!(
            decompressed_size(&[empty.clone(), empty.clone()].concat()),
            Some(0)
        );

        let opts = CompressOptions::default().with_seekable();
        let seekable = compress_with_options(b"", &opts).unwrap();
        assert_eq!(decompressed_size(&seekable), Some(0));
        let opts = CompressOptions::default().with_dict(vec![7u8; 256]);
        let dict_bound = compress_with_options(b"", &opts).unwrap();
        assert_ne!(get_dict_id(&dict_bound), 0);
        assert_eq!(decompressed_size(&dict_bound), Some(0));

        assert_eq!(decompressed_size(&[]), None);
        assert_eq!(
            decompressed_size(b"not a zxc archive, not even close"),
            None
        );
        assert_eq!(decompressed_size(&empty[..empty.len() - 1]), None);

        // The README's sizing recipe, on the frame it used to panic on.
        let size = decompressed_size(&empty).expect("valid ZXC frame");
        let mut buffer = vec![0u8; size as usize];
        let n = decompress_to(&empty, &mut buffer, &DecompressOptions::default()).unwrap();
        assert_eq!(n, 0);
    }

    #[test]
    fn test_version() {
        let (major, minor, patch) = version();

        let expected = format!("{}.{}.{}", major, minor, patch);
        assert_eq!(version_string(), expected);

        let cargo_version = env!("CARGO_PKG_VERSION");
        assert_eq!(expected, cargo_version);
    }

    #[test]
    fn test_runtime_codename() {
        assert!(!runtime_codename().is_empty());
    }

    #[test]
    fn test_invalid_data() {
        let garbage = b"not valid zxc data";
        let result = decompress(garbage);
        assert!(result.is_err());
    }

    #[test]
    fn test_specific_error_codes() {
        // Test invalid magic - size detection should fail first and return InvalidData
        let invalid_magic = b"INVALID_DATA_NOT_ZXC";
        let result = decompress(invalid_magic);
        assert!(result.is_err(), "Should fail on invalid data");

        // Test truncated data - must fail (the exact error code is a decoder
        // implementation detail, so we only require that it errors).
        let data = b"Hello, world! Testing error codes with enough data to compress well.";
        let compressed = compress(data, Level::Default, None).unwrap();
        let truncated = &compressed[..10]; // Too short to be valid
        assert!(
            decompress(truncated).is_err(),
            "Truncated data must fail to decompress"
        );
    }

    #[test]
    fn test_error_messages() {
        // Verify error messages are descriptive
        let errors = vec![
            (Error::Memory, "memory allocation failed"),
            (Error::BadChecksum, "checksum verification failed"),
            (Error::CorruptData, "corrupted compressed data"),
            (Error::DstTooSmall, "destination buffer too small"),
        ];

        for (error, expected_msg) in errors {
            let msg = error.to_string();
            assert!(
                msg.contains(expected_msg),
                "Error message '{}' should contain '{}'",
                msg,
                expected_msg
            );
        }
    }

    #[test]
    fn test_compress_to_buffer() {
        let data = b"Testing compress_to with pre-allocated buffer";
        let mut output = vec![0u8; compress_bound(data.len())];

        let size = compress_to(data, &mut output, &CompressOptions::default()).unwrap();
        output.truncate(size);

        let decompressed = decompress(&output).unwrap();
        assert_eq!(&decompressed[..], &data[..]);
    }

    #[test]
    fn test_large_data() {
        // 1 MB of random-ish but compressible data
        let data: Vec<u8> = (0..1024 * 1024)
            .map(|i| ((i % 256) ^ ((i / 256) % 256)) as u8)
            .collect();

        let compressed = compress(&data, Level::Default, None).unwrap();
        assert!(compressed.len() < data.len()); // Should compress

        let decompressed = decompress(&compressed).unwrap();
        assert_eq!(decompressed, data);
    }
}
