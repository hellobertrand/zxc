// SPDX-License-Identifier: BSD-3-Clause
/*
 * ZXC - High-performance lossless compression
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */

#![doc = include_str!("../README.md")]
#![warn(missing_docs)]
#![warn(rust_2018_idioms)]

pub use zxc_sys::{
    ZXC_ERROR_BAD_BLOCK_SIZE,
    ZXC_ERROR_BAD_BLOCK_TYPE,
    ZXC_ERROR_BAD_CHECKSUM,
    ZXC_ERROR_BAD_HEADER,
    ZXC_ERROR_BAD_MAGIC,
    ZXC_ERROR_BAD_OFFSET,
    ZXC_ERROR_BAD_VERSION,
    ZXC_ERROR_CORRUPT_DATA,
    ZXC_ERROR_DST_TOO_SMALL,
    ZXC_ERROR_IO,
    ZXC_ERROR_MEMORY,
    ZXC_ERROR_NULL_INPUT,
    ZXC_ERROR_OVERFLOW,
    ZXC_ERROR_SRC_TOO_SMALL,
    ZXC_FAVOR_DECODE_SPEED_DEFAULT,
    ZXC_FAVOR_DECODE_SPEED_MAX,
    ZXC_LEVEL_BALANCED,
    ZXC_LEVEL_COMPACT,
    ZXC_LEVEL_DEFAULT,
    ZXC_LEVEL_DENSITY,
    ZXC_LEVEL_FAST,
    ZXC_LEVEL_FASTEST,
    ZXC_LEVEL_ULTRA,
    // Error codes
    ZXC_OK,
    ZXC_VERSION_MAJOR,
    ZXC_VERSION_MINOR,
    ZXC_VERSION_PATCH,
};

// =============================================================================
// Compression Levels
// =============================================================================

/// Compression level presets.
///
/// Higher levels produce smaller output but compress more slowly.
/// Decompression speed is similar across most levels; levels 6-7 sit a notch
/// below the others because Huffman-coded literals (and, at level 7, tokens)
/// add a per-block decode cost relative to RAW/RLE literals.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
#[repr(i32)]
pub enum Level {
    /// Fastest compression, best for real-time applications (level 1)
    Fastest = 1,

    /// Fast compression, good for real-time applications (level 2)
    Fast = 2,

    /// Recommended default: ratio > LZ4, decode speed > LZ4 (level 3)
    #[default]
    Default = 3,

    /// Good ratio, good decode speed (level 4)
    Balanced = 4,

    /// High density: storage / firmware / assets (level 5)
    Compact = 5,

    /// High density: Huffman-coded literals on top of COMPACT plus a
    /// price-based optimal LZ77 parser (level 6).
    Density = 6,

    /// Maximum density: Huffman-coded literals *and* sequence tokens with a
    /// deep parse. Slowest compression, best ratio (level 7 / ULTRA).
    Ultra = 7,
}

impl Level {
    /// Returns all available compression levels.
    pub fn all() -> &'static [Level] {
        &[
            Level::Fastest,
            Level::Fast,
            Level::Default,
            Level::Balanced,
            Level::Compact,
            Level::Density,
            Level::Ultra,
        ]
    }
}

impl From<Level> for i32 {
    fn from(level: Level) -> i32 {
        level as i32
    }
}

// =============================================================================
// Compression Options
// =============================================================================

/// Options for compression operations.
#[derive(Debug, Clone)]
pub struct CompressOptions {
    /// Compression level (default: `Level::Default`)
    pub level: Level,

    /// Write checksums for data integrity (default: `false`)
    pub checksum: bool,

    /// Enable seek table for random-access decompression (default: `false`)
    pub seekable: bool,

    /// Pre-trained dictionary content (default: `None`).
    ///
    /// Set to the raw dictionary content bytes (as returned by
    /// [`train_dict`] or [`dict_load`]). The decoder must be given the same
    /// dictionary to decompress the resulting archive.
    pub dict: Option<Vec<u8>>,

    /// Shared literal Huffman table (default: `None`; ignored without `dict`).
    ///
    /// The 128-byte packed code-lengths table from [`train_dict_huf`] or
    /// [`dict_huf`]. Becomes part of the archive's dictionary binding: the
    /// decoder must be given the same (dict, table) pair.
    pub dict_huf: Option<Vec<u8>>,

    /// Favor decode speed over size at levels 3 to 7 (default: `0`, off).
    ///
    /// When non-zero, gives the allowed block growth budget in percent
    /// (`1..=ZXC_FAVOR_DECODE_SPEED_MAX`; [`ZXC_FAVOR_DECODE_SPEED_DEFAULT`] is
    /// the knee). Note that this field is a `u8`, so narrowing casts such as
    /// `256 as u8` wrap silently to `0` (off) rather than failing validation.
    /// Exclusive with `favor_encode_speed`: setting both returns
    /// [`Error::BadParam`].
    pub favor_decode_speed: u8,

    /// Favor encode speed over size at levels 3 to 7 (default: `false`).
    ///
    /// Exclusive with `favor_decode_speed`: setting both returns
    /// [`Error::BadParam`].
    pub favor_encode_speed: bool,
}

impl Default for CompressOptions {
    fn default() -> Self {
        Self {
            level: Level::Default,
            checksum: false,
            seekable: false,
            dict: None,
            dict_huf: None,
            favor_decode_speed: 0,
            favor_encode_speed: false,
        }
    }
}

impl CompressOptions {
    /// Create options with the specified compression level.
    pub fn with_level(level: Level) -> Self {
        Self {
            level,
            ..Default::default()
        }
    }

    /// Writes checksums for data integrity.
    pub fn with_checksum(mut self) -> Self {
        self.checksum = true;
        self
    }

    /// Writes no checksums, which is the default.
    #[deprecated(note = "checksums are off by default: drop this call")]
    pub fn without_checksum(mut self) -> Self {
        self.checksum = false;
        self
    }

    /// Enable seek table for random-access decompression.
    pub fn with_seekable(mut self) -> Self {
        self.seekable = true;
        self
    }

    /// Attach a pre-trained dictionary (raw content bytes).
    pub fn with_dict(mut self, dict: impl Into<Vec<u8>>) -> Self {
        self.dict = Some(dict.into());
        self
    }

    /// Attach the dictionary's shared literal Huffman table (128 bytes).
    pub fn with_dict_huf(mut self, huf: impl Into<Vec<u8>>) -> Self {
        self.dict_huf = Some(huf.into());
        self
    }

    /// Attach a [`Dictionary`] (content + shared table) in one call.
    pub fn with_dictionary(mut self, dictionary: &Dictionary) -> Self {
        self.dict = Some(dictionary.content().to_vec());
        self.dict_huf = Some(dictionary.huf().to_vec());
        self
    }

    /// Favor decode speed over size at levels 3 to 7 with a block growth
    /// budget in percent (`1..=ZXC_FAVOR_DECODE_SPEED_MAX`, `0` disables).
    pub fn with_favor_decode_speed(mut self, budget: u8) -> Self {
        self.favor_decode_speed = budget;
        self
    }

    /// Favor encode speed over size at levels 3 to 7.
    pub fn with_favor_encode_speed(mut self) -> Self {
        self.favor_encode_speed = true;
        self
    }
}

// =============================================================================
// Decompression Options
// =============================================================================

/// Options for decompression operations.
#[derive(Debug, Clone)]
pub struct DecompressOptions {
    /// Verify checksums. `None` (the default) verifies them when the archive
    /// carries them, except on the block API, whose blocks cannot say so: see
    /// [`Dctx::decompress_block`].
    pub verify_checksum: Option<bool>,

    /// Pre-trained dictionary content (default: `None`).
    ///
    /// Must match the dictionary used at compression time. Required to
    /// decompress an archive that was produced with a dictionary.
    pub dict: Option<Vec<u8>>,

    /// Shared literal Huffman table (default: `None`; ignored without `dict`).
    ///
    /// Must match the table used at compression time (the archive's dict_id
    /// binds the (dict, table) pair).
    pub dict_huf: Option<Vec<u8>>,
}

impl Default for DecompressOptions {
    fn default() -> Self {
        Self {
            verify_checksum: None,
            dict: None,
            dict_huf: None,
        }
    }
}

impl DecompressOptions {
    /// Create options that skip checksum verification.
    pub fn skip_checksum() -> Self {
        Self {
            verify_checksum: Some(false),
            ..Default::default()
        }
    }

    /// Attach a pre-trained dictionary (raw content bytes).
    pub fn with_dict(mut self, dict: impl Into<Vec<u8>>) -> Self {
        self.dict = Some(dict.into());
        self
    }

    /// Attach the dictionary's shared literal Huffman table (128 bytes).
    pub fn with_dict_huf(mut self, huf: impl Into<Vec<u8>>) -> Self {
        self.dict_huf = Some(huf.into());
        self
    }

    /// Attach a [`Dictionary`] (content + shared table) in one call.
    pub fn with_dictionary(mut self, dictionary: &Dictionary) -> Self {
        self.dict = Some(dictionary.content().to_vec());
        self.dict_huf = Some(dictionary.huf().to_vec());
        self
    }

    /// The setting for a frame, whose header says whether it carries checksums.
    pub(crate) fn verify_frame(&self) -> bool {
        self.verify_checksum.unwrap_or(true)
    }
}

// =============================================================================
// Submodules
// =============================================================================

mod ctx;
mod dict;
mod error;
mod file;
mod oneshot;
mod pstream;
pub mod seekable;
mod stdio;

pub use dict::{
    Dictionary, dict_get_id, dict_huf, dict_id, dict_load, dict_save, get_dict_id, requires_dict,
    train_dict, train_dict_huf,
};
pub use zxc_sys::{ZXC_DICT_SIZE_MAX, ZXC_HUF_TABLE_SIZE};

/// The dictionary content and shared table to attach to a C context, as slices
/// borrowed from the caller's options: empty means absent, and a table only
/// accompanies a dictionary, then in `ZXC_HUF_TABLE_SIZE` bytes. Slices rather
/// than pointers keep the borrow checker in charge of the FFI call's lifetime.
pub(crate) fn dict_parts<'a>(
    dict: Option<&'a [u8]>,
    dict_huf: Option<&'a [u8]>,
) -> Result<(&'a [u8], &'a [u8])> {
    let content: &[u8] = dict.unwrap_or(&[]);
    let table: &[u8] = match dict_huf {
        // A wrong length is a programming error, dictionary or not.
        Some(h) if !h.is_empty() => {
            if h.len() != ZXC_HUF_TABLE_SIZE {
                return Err(Error::BadHufTable);
            }
            if content.is_empty() { &[] } else { h }
        }
        _ => &[],
    };
    Ok((content, table))
}

/// The C pointer for a dictionary slice: NULL when the slice is empty.
pub(crate) fn dict_ptr(slice: &[u8]) -> *const std::ffi::c_void {
    if slice.is_empty() {
        std::ptr::null()
    } else {
        slice.as_ptr() as *const std::ffi::c_void
    }
}

pub use ctx::{Cctx, Dctx, compress_block_bound, decompress_block_bound, estimate_cctx_memory};
pub use error::{Error, Result};
pub use file::{
    StreamCompressOptions, StreamDecompressOptions, StreamError, StreamResult, compress_file,
    compress_file_with_options, decompress_file, decompress_file_with_options,
    file_decompressed_size,
};
pub use oneshot::{
    FrameInfo, compress, compress_bound, compress_to, compress_with_options, decompress,
    decompress_to, decompress_with_options, decompressed_size, default_level, frame_info,
    max_level, min_level, runtime_codename, runtime_version, version, version_string,
};
pub use pstream::{CStream, CStreamProgress, DStream, DStreamProgress};
pub use seekable::{Seekable, seek_table_size, write_seek_table};
pub use stdio::{Decoder, Encoder, detect_zxc};
