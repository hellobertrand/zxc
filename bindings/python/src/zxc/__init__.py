# SPDX-License-Identifier: BSD-3-Clause
"""
ZXC - High-performance lossless compression

Copyright (c) Bertrand Lebonnois and contributors.
"""

from __future__ import annotations

import errno as _errno
import io as _io
import os as _os
import stat as _stat
from typing import NamedTuple

from ._zxc import (
    pyzxc_compress,
    pyzxc_decompress,
    pyzxc_stream_compress,
    pyzxc_stream_decompress,
    pyzxc_get_decompressed_size,
    pyzxc_get_frame_info,
    pyzxc_estimate_cctx_memory,
    pyzxc_min_level,
    pyzxc_max_level,
    pyzxc_default_level,
    pyzxc_version_string,
    pyzxc_version_codename,
    pyzxc_train_dict,
    pyzxc_dict_id,
    pyzxc_get_dict_id,
    pyzxc_requires_dict,
    pyzxc_dict_get_id,
    pyzxc_dict_save,
    pyzxc_dict_load,
    pyzxc_train_dict_huf,
    pyzxc_dict_huf,
    pyzxc_dict_train,
    pyzxc_seekable_set_checksum,
    pyzxc_seekable_set_dict,
    pyzxc_cctx_create,
    pyzxc_cctx_compress,
    pyzxc_cctx_free,
    pyzxc_dctx_create,
    pyzxc_dctx_decompress,
    pyzxc_dctx_free,
    pyzxc_cstream_create,
    pyzxc_cstream_compress,
    pyzxc_cstream_end,
    pyzxc_cstream_in_size,
    pyzxc_cstream_out_size,
    pyzxc_cstream_free,
    pyzxc_dstream_create,
    pyzxc_dstream_decompress,
    pyzxc_dstream_finished,
    pyzxc_dstream_in_size,
    pyzxc_dstream_out_size,
    pyzxc_dstream_free,
    pyzxc_seekable_open,
    pyzxc_seekable_open_reader,
    pyzxc_seekable_num_blocks,
    pyzxc_seekable_decompressed_size,
    pyzxc_seekable_block_comp_size,
    pyzxc_seekable_block_decomp_size,
    pyzxc_seekable_decompress_range,
    pyzxc_seekable_free,
    pyzxc_seek_table_size,
    pyzxc_write_seek_table,
    LEVEL_FASTEST,
    LEVEL_FAST,
    LEVEL_DEFAULT,
    LEVEL_BALANCED,
    LEVEL_COMPACT,
    LEVEL_DENSITY,
    LEVEL_ULTRA,
    FAVOR_DECODE_SPEED_DEFAULT,
    FAVOR_DECODE_SPEED_MAX,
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
)

try:
    from ._version import __version__
except ImportError:
    __version__ = "0.0.0-dev"

__all__ = [
    # Functions
    "compress",
    "decompress",
    "stream_compress",
    "stream_decompress",
    "get_decompressed_size",
    "get_frame_info",
    "FrameInfo",
    "estimate_cctx_memory",
    # Reusable contexts
    "Cctx",
    "Dctx",
    # Dictionary
    "train_dict",
    "dict_id",
    "get_dict_id",
    "requires_dict",
    "dict_get_id",
    "dict_save",
    "dict_load",
    "train_dict_huf",
    "dict_huf",
    "Dictionary",
    # Push streaming
    "CStream",
    "DStream",
    # Seekable random-access decompression
    "Seekable",
    "seek_table_size",
    "write_seek_table",
    # io.RawIOBase adapters
    "ZxcReader",
    "ZxcWriter",
    "detect_zxc",
    # Library info helpers
    "min_level",
    "max_level",
    "default_level",
    "library_version",
    "library_codename",
    # Constants
    "LEVEL_FASTEST",
    "LEVEL_FAST",
    "LEVEL_DEFAULT",
    "LEVEL_BALANCED",
    "LEVEL_COMPACT",
    "LEVEL_DENSITY",
    "LEVEL_ULTRA",
    "FAVOR_DECODE_SPEED_DEFAULT",
    "FAVOR_DECODE_SPEED_MAX",
    # Error Constants
    "ERROR_MEMORY",
    "ERROR_DST_TOO_SMALL",
    "ERROR_SRC_TOO_SMALL",
    "ERROR_BAD_MAGIC",
    "ERROR_BAD_VERSION",
    "ERROR_BAD_HEADER",
    "ERROR_BAD_CHECKSUM",
    "ERROR_CORRUPT_DATA",
    "ERROR_BAD_OFFSET",
    "ERROR_OVERFLOW",
    "ERROR_IO",
    "ERROR_NULL_INPUT",
    "ERROR_BAD_BLOCK_TYPE",
    "ERROR_BAD_BLOCK_SIZE",
    "ERROR_DICT_REQUIRED",
    "ERROR_DICT_MISMATCH",
    "ERROR_DICT_TOO_LARGE",
    "ERROR_BAD_LEVEL",
    "ERROR_DICT_UNSUPPORTED",
    "ERROR_BAD_PARAM",
]


def min_level() -> int:
    """Return the minimum supported compression level (currently 1)."""
    return pyzxc_min_level()


def max_level() -> int:
    """Return the maximum supported compression level (currently 7)."""
    return pyzxc_max_level()


def default_level() -> int:
    """Return the default compression level (currently 3)."""
    return pyzxc_default_level()


def library_version() -> str:
    """Return the version string reported by the linked native libzxc.
    Distinct from the Python package ``__version__``."""
    return pyzxc_version_string()


def library_codename() -> str:
    """Return the release code name reported by the linked native libzxc
    (e.g. ``"Hydrogen"``). Informational only."""
    return pyzxc_version_codename()


def estimate_cctx_memory(
    src_size: int, level: int = LEVEL_DEFAULT, dict_size: int = 0
) -> int:
    """Estimate peak memory of a :class:`Cctx` compressing blocks of up to
    *src_size* bytes at *level* with a dictionary of *dict_size* bytes (0 for none).

    Non-zero *src_size* is raised to the 512 KiB default block size carved by
    :class:`Cctx`. Returns 0 if *src_size* is not positive or too large, *level*
    is outside ``1..7``, or *dict_size* is negative or too large.
    """
    return pyzxc_estimate_cctx_memory(src_size, level, dict_size)


def train_dict(samples, max_size: int = 65535) -> bytes:
    """Train a dictionary from a corpus of sample buffers.

    Args:
        samples: A sequence (list/tuple) of bytes-like objects to train from.
        max_size: Maximum dictionary size in bytes (<= 65535).

    Returns:
        Raw dictionary content bytes, suitable for ``compress(..., dict=...)``
        or serialization with :func:`dict_save`.
    """
    return pyzxc_train_dict(samples, max_size)


def dict_id(content: bytes) -> int:
    """Return the 32-bit dictionary ID for raw dictionary *content*.

    Returns 0 if *content* is empty.
    """
    return pyzxc_dict_id(content)


def get_dict_id(archive: bytes) -> int:
    """Return the dictionary ID a ``.zxc`` *archive* requires (0 if none).

    0 is also a valid ID: `requires_dict` tells them apart. Only the first
    16 bytes of the archive are needed.
    """
    return pyzxc_get_dict_id(archive)


def requires_dict(archive: bytes) -> bool:
    """Return whether a ``.zxc`` *archive* requires a dictionary.

    The header flag alone decides: a required dictionary may have ID 0. Only
    the first 16 bytes of the archive are needed.

    Raises:
        RuntimeError: If the header is invalid.
    """
    return pyzxc_requires_dict(archive)


def dict_get_id(zxd: bytes) -> int:
    """Return the dictionary ID stored in a ``.zxd`` file (0 if not valid).

    0 is also a valid ID: `dict_load` tells them apart.
    """
    return pyzxc_dict_get_id(zxd)


def dict_save(content: bytes, huf_lengths: bytes) -> bytes:
    """Serialize dictionary *content* and its shared literal Huffman table
    (128 bytes, from :func:`train_dict_huf`) into ``.zxd`` file bytes.

    The stored dictionary ID covers both content and table.
    """
    return pyzxc_dict_save(content, huf_lengths)


def train_dict_huf(samples, dict: bytes) -> bytes:
    """Train the shared literal Huffman table for an already-trained *dict*.

    Compresses *samples* with the dictionary and derives canonical code
    lengths from the real post-LZ literal distribution. Returns the 128-byte
    packed table required by :func:`dict_save` and usable as the ``dict_huf``
    argument of :func:`compress` / :func:`decompress`.
    """
    return pyzxc_train_dict_huf(samples, dict)


def dict_huf(zxd: bytes):
    """Return the 128-byte shared Huffman table stored in a ``.zxd`` file,
    or ``None`` if the buffer is not a valid ``.zxd`` file."""
    return pyzxc_dict_huf(zxd)


def dict_load(zxd: bytes):
    """Parse a ``.zxd`` file and return ``(content, dict_id)``.

    The returned content is an owned copy of the dictionary bytes. Prefer
    :class:`Dictionary` (``Dictionary.load(zxd)``) for the full
    (content, table, id) bundle.
    """
    content, _huf, dict_id = pyzxc_dict_load(zxd)
    return content, dict_id


class Dictionary:
    """A trained dictionary: LZ-window content plus its shared literal Huffman
    table, bundled so callers never juggle the pair by hand.

    Create with :meth:`Dictionary.train` (from samples) or
    :meth:`Dictionary.load` (from ``.zxd`` bytes), then pass the instance as
    the ``dict`` argument of :func:`compress` / :func:`decompress` /
    :func:`stream_compress` / :func:`stream_decompress` or
    :meth:`Seekable.set_dict`.
    """

    __slots__ = ("content", "huf", "id")

    def __init__(self, content: bytes, huf: bytes, id: int):
        if len(huf) != 128:
            raise ValueError("huf must be exactly 128 bytes")
        self.content = content
        self.huf = huf
        self.id = id

    @classmethod
    def train(cls, samples) -> "Dictionary":
        """Train a complete dictionary (content + shared table) from samples."""
        return cls.load(pyzxc_dict_train(samples))

    @classmethod
    def load(cls, zxd: bytes) -> "Dictionary":
        """Parse ``.zxd`` bytes into a Dictionary (owned copies)."""
        content, huf, dict_id = pyzxc_dict_load(zxd)
        return cls(content, huf, dict_id)

    def save(self) -> bytes:
        """Serialize back to ``.zxd`` file bytes."""
        return dict_save(self.content, self.huf)

    def __eq__(self, other):
        return (
            isinstance(other, Dictionary)
            and self.content == other.content
            and self.huf == other.huf
        )

    def __repr__(self):
        return f"Dictionary(id=0x{self.id:08X}, content={len(self.content)} bytes)"


def _split_dict_arg(dict, dict_huf):
    """Accept either a Dictionary or raw (content, table) pieces."""
    if isinstance(dict, Dictionary):
        return dict.content, dict.huf
    return dict, dict_huf


def compress(
    data,
    level=LEVEL_DEFAULT,
    checksum=False,
    dict=None,
    dict_huf=None,
    seekable=False,
    favor_decode_speed=0,
    favor_encode_speed=False,
) -> bytes:
    """Compress a bytes object.

    Args:
        data: Bytes-like object to compress.
        level: Compression level. Use constants like LEVEL_FASTEST, LEVEL_DEFAULT, etc.
            0 selects the default; a value outside LEVEL_FASTEST..LEVEL_ULTRA
            raises RuntimeError("ZXC_ERROR_BAD_LEVEL").
        checksum: If True, append a checksum for integrity verification.
        dict: Optional pre-trained dictionary content (bytes) to prime the
            compressor. Must be passed (matching by ID) to `decompress`.
        dict_huf: Optional shared literal Huffman table (128 bytes, from
            `train_dict_huf` or `dict_huf`). Ignored without `dict`; becomes
            part of the archive's dictionary binding.
        seekable: If True, append a seek table for random-access decompression
            with `Seekable`.
        favor_decode_speed: Block growth budget in percent
            (1..FAVOR_DECODE_SPEED_MAX; 0 disables) to favor decode speed over
            size at levels 3..7. Exclusive with `favor_encode_speed`.
        favor_encode_speed: If True, favor encode speed over size at levels
            3..7. Exclusive with `favor_decode_speed`.

    Returns:
        Compressed bytes.

    Note:
        This function operates entirely in-memory. For streaming files, use `stream_compress`.
    """
    dict, dict_huf = _split_dict_arg(dict, dict_huf)
    return pyzxc_compress(
        data,
        level,
        checksum,
        dict,
        dict_huf,
        seekable,
        favor_decode_speed,
        favor_encode_speed,
    )


def get_decompressed_size(data: bytes) -> int:
    """Get the original decompressed size of a ZXC compressed buffer, summed
    over concatenated archives.

    Args:
        data (bytes): Compressed bytes buffer.

    Returns:
        int: Original uncompressed size in bytes, or 0 if the buffer is invalid or too small.

    Note:
        This function does not decompress the data, it only reads the footer for size info.
    """
    return pyzxc_get_decompressed_size(data)


class FrameInfo(NamedTuple):
    """What a frame's header and footer declare (see `get_frame_info`)."""

    decompressed_size: int
    compressed_size: int
    digest: int
    """Archive digest; 0 when `has_checksum` is False."""
    block_size: int
    dict_id: int
    """Dictionary the frame needs; 0 for none."""
    format_version: int
    has_checksum: bool
    has_seek_table: bool


def get_frame_info(data: bytes) -> FrameInfo:
    """Read a frame's header and footer, without decoding.

    The header is validated as a decoder would, the footer parsed back from the
    end, and the frame must span all of ``data``: concatenated archives are
    refused, :func:`get_decompressed_size` gives their total. Blocks are not
    read, so a frame that passes may still fail to decode.

    Raises:
        RuntimeError: on an invalid frame, with the zxc error name.
    """
    return FrameInfo(*pyzxc_get_frame_info(data))


def decompress(
    data, decompress_size=None, checksum=True, dict=None, dict_huf=None
) -> bytes:
    """Decompress a bytes object.

    Args:
        data: Compressed bytes.
        decompress_size: Expected size. If None, read from the archive footer.
        checksum: Verify the checksums the archive carries, if any. False skips them.
        dict: Pre-trained dictionary content (bytes) required if the archive
            was compressed with one. Must match the dictionary ID stored in
            the archive header.
        dict_huf: Shared literal Huffman table (128 bytes) when the archive
            was compressed with one (the dictionary ID binds the pair).

    Returns:
        Decompressed bytes.
    """
    if decompress_size is None:
        decompress_size = get_decompressed_size(data)

    dict, dict_huf = _split_dict_arg(dict, dict_huf)
    return pyzxc_decompress(
        data, decompress_size, checksum is not False, dict, dict_huf
    )


def _prepare_files(src, dst) -> bool:
    """Validates a stream_* pair and moves the fd to src's logical position.

    Returns True if src is seekable, so that :func:`_resync_src` applies.
    """
    if not hasattr(src, "fileno") or not hasattr(dst, "fileno"):
        raise ValueError("src and dst must be open file-like objects")

    if not src.readable():
        raise ValueError("Source file must be readable")

    if not dst.writable():
        raise ValueError("Destination file must be writable")

    if hasattr(src, "encoding"):
        raise ValueError("Source file must be opened in binary mode")

    # CRITICAL: Flush Python buffers before passing FDs to C
    # to prevent data reordering/corruption.
    if hasattr(src, "flush"):
        src.flush()
    if hasattr(dst, "flush"):
        dst.flush()

    if not (hasattr(src, "seekable") and src.seekable()):
        return False
    # Windows calls pipes seekable, and what is read from one below would be lost.
    mode = _os.fstat(src.fileno()).st_mode
    if not (_stat.S_ISREG(mode) or _stat.S_ISBLK(mode)):
        return False
    pos = src.tell()
    # A seek inside the read-ahead keeps it: read it out so the seek reaches the fd.
    # Not SEEK_END, which /proc files refuse.
    if hasattr(src, "peek"):
        src.read(len(src.peek()))
    src.seek(pos)
    return True


def _resync_src(src) -> None:
    src.seek(_os.lseek(src.fileno(), 0, _os.SEEK_CUR))


def stream_compress(
    src,
    dst,
    n_threads=0,
    level=LEVEL_DEFAULT,
    checksum=False,
    seekable=False,
    dict=None,
    dict_huf=None,
    favor_decode_speed=0,
    favor_encode_speed=False,
) -> int:
    """Compress data from src to dst (file-like objects).

    Args:
        src: Readable file-like object with `fileno()` support (e.g., open file).
        dst: Writable file-like object with `fileno()` support.
        n_threads: Number of threads to use for compression. 0 uses default.
        level: Compression level. Use constants like LEVEL_FASTEST, LEVEL_DEFAULT, etc.
        checksum: If True, append a checksum for integrity verification.
        seekable: If True, append a seek table for random-access decompression.
        dict: Optional pre-trained dictionary content (bytes). The archive
            records its dictionary ID; decompression must supply the same dict.
        dict_huf: Optional shared literal Huffman table (128 bytes) trained
            alongside the dictionary; ignored without `dict`. The dictionary
            ID binds the (dict, table) pair.
        favor_decode_speed: Block growth budget in percent
            (1..FAVOR_DECODE_SPEED_MAX; 0 disables) to favor decode speed over
            size at levels 3..7. Exclusive with `favor_encode_speed`.
        favor_encode_speed: If True, favor encode speed over size at levels
            3..7. Exclusive with `favor_decode_speed`.

    Returns:
        Number of bytes written to `dst`.

    Note:
        Reads from the current position of `src`, which must be a binary file.
        Read nothing from a non-seekable `src` first: bytes it holds in its
        buffer are not seen, and no error tells so.
        In-memory streams like `io.BytesIO` are not supported.
        Use the in-memory `compress`/`decompress` functions for buffers.
    """
    resync = _prepare_files(src, dst)
    dict, dict_huf = _split_dict_arg(dict, dict_huf)
    try:
        return pyzxc_stream_compress(
            src,
            dst,
            n_threads,
            level,
            checksum,
            seekable,
            dict,
            dict_huf,
            favor_decode_speed,
            favor_encode_speed,
        )
    finally:
        if resync:
            _resync_src(src)


def stream_decompress(
    src, dst, n_threads=0, checksum=True, dict=None, dict_huf=None
) -> int:
    """Decompress data from src to dst (file-like objects).

    Args:
        src: Readable file-like object with `fileno()` support.
        dst: Writable file-like object with `fileno()` support.
        n_threads: Number of threads to use for decompression. 0 uses default.
        checksum: Verify the checksums the archive carries, if any. False skips them.
        dict: Pre-trained dictionary content (bytes) required if the archive
            was compressed with one.
        dict_huf: Shared literal Huffman table (128 bytes) when the archive
            was compressed with one.

    Returns:
        Number of bytes written to `dst`.

    Note:
        Reads from the current position of `src`, which must be a binary file.
        Read nothing from a non-seekable `src` first: bytes it holds in its
        buffer are not seen, and no error tells so.
        In-memory streams like `io.BytesIO` are not supported.
        Use the in-memory `compress`/`decompress` functions for buffers.
    """
    resync = _prepare_files(src, dst)
    dict, dict_huf = _split_dict_arg(dict, dict_huf)
    try:
        return pyzxc_stream_decompress(
            src, dst, n_threads, checksum is not False, dict, dict_huf
        )
    finally:
        if resync:
            _resync_src(src)


class Seekable:
    """Random-access decompression of a seekable ZXC archive.

    Opens a seekable archive (one created with ``seekable=True``) and lets
    you decompress arbitrary byte ranges without reading the whole file.

    Two construction modes:

    **From bytes** (zero-copy: the buffer is pinned, not copied — do not
    mutate it while the handle is open; a ``bytearray`` source cannot be
    resized until :meth:`close`)::

        with zxc.Seekable(compressed_bytes) as s:
            chunk = s.decompress_range(offset, length)

    **From a reader object** with ``size`` (int) and
    ``read_at(length, offset) -> bytes`` attributes::

        class MyReader:
            size = total_compressed_bytes
            def read_at(self, length, offset):
                ...  # return `length` bytes from `offset`

        with zxc.Seekable(MyReader()) as s:
            chunk = s.decompress_range(0, s.decompressed_size)
    """

    __slots__ = ("_handle",)

    def __init__(self, source, checksum: bool = True):
        if isinstance(source, (bytes, bytearray, memoryview)):
            self._handle = pyzxc_seekable_open(source)
        elif hasattr(source, "size") and hasattr(source, "read_at"):
            self._handle = pyzxc_seekable_open_reader(source)
        else:
            raise TypeError(
                "expected bytes/bytearray/memoryview or an object with "
                "'size' (int) and 'read_at(length, offset)' attributes"
            )
        pyzxc_seekable_set_checksum(self._handle, checksum is not False)

    def _ensure_open(self) -> None:
        if self._handle is None:
            raise ValueError("Seekable is closed")

    @property
    def num_blocks(self) -> int:
        self._ensure_open()
        return pyzxc_seekable_num_blocks(self._handle)

    @property
    def decompressed_size(self) -> int:
        self._ensure_open()
        return pyzxc_seekable_decompressed_size(self._handle)

    def block_compressed_size(self, block_idx: int):
        self._ensure_open()
        return pyzxc_seekable_block_comp_size(self._handle, block_idx)

    def block_decompressed_size(self, block_idx: int):
        self._ensure_open()
        return pyzxc_seekable_block_decomp_size(self._handle, block_idx)

    def set_dict(self, dict: bytes, dict_huf: bytes | None = None) -> None:
        """Attach a pre-trained dictionary to this seekable handle.

        Required before :meth:`decompress_range` reaches a frame compressed
        with a dictionary. Call it once per dictionary when concatenated frames
        use several; one no frame uses raises (ignored when no frame needs one). The content is copied
        internally, so *dict* may be freed after this call.
        """
        self._ensure_open()
        dict, dict_huf = _split_dict_arg(dict, dict_huf)
        pyzxc_seekable_set_dict(self._handle, dict, dict_huf)

    def set_checksum(self, enabled: bool) -> None:
        """Turn per-block checksum verification on or off.

        On by default, as ``Seekable(..., checksum=True)``. No effect without
        checksums in the archive. Applies from the next call.
        """
        self._ensure_open()
        # None keeps the default in the constructor: here it would turn it off.
        if enabled is None:
            raise TypeError("enabled must be a boolean, not None")
        pyzxc_seekable_set_checksum(self._handle, bool(enabled))

    def decompress_range(
        self, offset: int, length: int, *, n_threads: int = 0
    ) -> bytes:
        self._ensure_open()
        return pyzxc_seekable_decompress_range(self._handle, offset, length, n_threads)

    def close(self) -> None:
        if self._handle is not None:
            pyzxc_seekable_free(self._handle)
            self._handle = None

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc, tb):
        self.close()
        return False

    def __del__(self):
        try:
            self.close()
        except Exception:
            # Destructors must not raise: this is best-effort cleanup only.
            return


def seek_table_size(num_blocks: int) -> int:
    """Return the encoded byte size of a seek table for *num_blocks* blocks."""
    return pyzxc_seek_table_size(num_blocks)


def write_seek_table(comp_sizes: list) -> bytes:
    """Write a raw seek table from a list of per-block compressed sizes.

    Low-level helper — most callers should simply pass ``seekable=True`` to
    :func:`compress`, :class:`Cctx` or :func:`stream_compress` instead.
    """
    return pyzxc_write_seek_table(comp_sizes)


class Cctx:
    """Reusable compression context.

    The Python counterpart of the C ``zxc_cctx``: one archive per
    :meth:`compress` call, with the working buffers carved once. A dictionary
    or ``seekable=True`` given here applies to every call. Not thread-safe.

    Example::

        with zxc.Cctx(level=zxc.LEVEL_DEFAULT, dict=d) as cctx:
            archives = [cctx.compress(p) for p in payloads]
    """

    __slots__ = ("_handle",)

    def __init__(
        self,
        level: int = LEVEL_DEFAULT,
        checksum: bool = False,
        dict=None,
        dict_huf=None,
        seekable: bool = False,
        favor_decode_speed: int = 0,
        favor_encode_speed: bool = False,
    ):
        dict, dict_huf = _split_dict_arg(dict, dict_huf)
        self._handle = pyzxc_cctx_create(
            level,
            checksum,
            dict,
            dict_huf,
            seekable,
            favor_decode_speed,
            favor_encode_speed,
        )

    def compress(self, data) -> bytes:
        """Compress *data* into a complete archive."""
        if self._handle is None:
            raise ValueError("Cctx is closed")
        return pyzxc_cctx_compress(self._handle, data)

    def close(self) -> None:
        """Release native resources. Idempotent."""
        if self._handle is not None:
            pyzxc_cctx_free(self._handle)
            self._handle = None

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc, tb):
        self.close()
        return False

    def __del__(self):
        try:
            self.close()
        except Exception:
            return


class Dctx:
    """Reusable decompression context.

    The Python counterpart of the C ``zxc_dctx``, mirroring :class:`Cctx`.
    Pass the dictionary the archives were compressed with. Checksums the
    archives carry are verified unless ``checksum=False``. Not thread-safe.
    """

    __slots__ = ("_handle",)

    def __init__(self, checksum: bool = True, dict=None, dict_huf=None):
        dict, dict_huf = _split_dict_arg(dict, dict_huf)
        self._handle = pyzxc_dctx_create(checksum is not False, dict, dict_huf)

    def decompress(self, data, decompress_size=None) -> bytes:
        """Decompress one archive produced by :meth:`Cctx.compress`.

        *decompress_size* defaults to the size stored in the archive footer.
        """
        if self._handle is None:
            raise ValueError("Dctx is closed")
        if decompress_size is None:
            decompress_size = get_decompressed_size(data)
        return pyzxc_dctx_decompress(self._handle, data, decompress_size)

    def close(self) -> None:
        """Release native resources. Idempotent."""
        if self._handle is not None:
            pyzxc_dctx_free(self._handle)
            self._handle = None

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc, tb):
        self.close()
        return False

    def __del__(self):
        try:
            self.close()
        except Exception:
            return


class CStream:
    """Push-based, single-threaded compression stream.

    The Python counterpart of the C ``zxc_cstream``. Use this when the
    multi-threaded ``stream_compress`` (which takes ``FILE*``) is not
    appropriate - e.g. async event loops, in-memory streams (``io.BytesIO``),
    network protocols, or callback-driven libraries.

    The stream is not thread-safe. Each call to :meth:`compress` returns the
    compressed bytes produced from the input fed in this call (may be empty
    if the input was small enough to stay inside the internal block
    accumulator). :meth:`end` flushes the residual block, the EOF marker and
    the file footer; you MUST call it to produce a valid ZXC archive.

    Example::

        cs = zxc.CStream(level=zxc.LEVEL_DEFAULT, checksum=True)
        chunks = [cs.compress(part) for part in source]
        chunks.append(cs.end())
        archive = b"".join(chunks)
        cs.close()

    Supports the context-manager protocol::

        with zxc.CStream(level=3) as cs:
            out = cs.compress(data) + cs.end()
    """

    __slots__ = ("_handle",)

    def __init__(
        self,
        level: int = LEVEL_DEFAULT,
        checksum: bool = False,
        block_size: int = 0,
        favor_decode_speed: int = 0,
        favor_encode_speed: bool = False,
    ):
        self._handle = pyzxc_cstream_create(
            level, checksum, block_size, favor_decode_speed, favor_encode_speed
        )

    def compress(self, data) -> bytes:
        """Push *data* into the stream and return any compressed bytes
        produced this call.

        May return ``b""`` if the input fit entirely into the internal block
        accumulator. The returned bytes must be written verbatim to the sink
        in order.
        """
        if self._handle is None:
            raise ValueError("CStream is closed")
        return pyzxc_cstream_compress(self._handle, data)

    def end(self) -> bytes:
        """Finalise the stream and return the trailing bytes (residual
        block + EOF + file footer). Call exactly once after the last
        :meth:`compress`.
        """
        if self._handle is None:
            raise ValueError("CStream is closed")
        return pyzxc_cstream_end(self._handle)

    @property
    def in_size(self) -> int:
        """Suggested input chunk size (block size, in bytes)."""
        if self._handle is None:
            return 0
        return pyzxc_cstream_in_size(self._handle)

    @property
    def out_size(self) -> int:
        """Suggested output chunk size to never trigger a partial drain."""
        if self._handle is None:
            return 0
        return pyzxc_cstream_out_size(self._handle)

    def close(self) -> None:
        """Release native resources. Idempotent."""
        if self._handle is not None:
            pyzxc_cstream_free(self._handle)
            self._handle = None

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc, tb):
        self.close()
        return False

    def __del__(self):
        try:
            self.close()
        except Exception:
            return


class DStream:
    """Push-based, single-threaded decompression stream.

    The Python counterpart of the C ``zxc_dstream``. Feed compressed bytes
    via :meth:`decompress`; each call returns the decompressed bytes
    produced so far. Concatenated archives decode as one stream; after all
    input has been fed, :attr:`finished` is ``True`` if it ended on a validated
    footer. Checksums the archive carries are verified unless ``checksum=False``.

    Example::

        ds = zxc.DStream()
        out = b"".join(ds.decompress(chunk) for chunk in compressed_chunks)
        if not ds.finished:
            raise ValueError("truncated stream")
        ds.close()
    """

    __slots__ = ("_handle",)

    def __init__(self, checksum: bool = True):
        self._handle = pyzxc_dstream_create(checksum is not False)

    def decompress(self, data) -> bytes:
        """Push *data* and return the decompressed bytes produced.

        May return ``b""`` if the parser is still waiting for more input
        (e.g. mid-header). An error that follows a frame validated in the same
        call is raised by the next call, that frame's output first.
        """
        if self._handle is None:
            raise ValueError("DStream is closed")
        return pyzxc_dstream_decompress(self._handle, data)

    @property
    def finished(self) -> bool:
        """``True`` when the input so far ends on a validated footer, until more
        input starts the next frame. Useful to detect truncated input."""
        if self._handle is None:
            return False
        return pyzxc_dstream_finished(self._handle)

    @property
    def in_size(self) -> int:
        """Suggested input chunk size for the decompressor."""
        if self._handle is None:
            return 0
        return pyzxc_dstream_in_size(self._handle)

    @property
    def out_size(self) -> int:
        """Suggested output chunk size for the decompressor."""
        if self._handle is None:
            return 0
        return pyzxc_dstream_out_size(self._handle)

    def close(self) -> None:
        """Release native resources. Idempotent."""
        if self._handle is not None:
            pyzxc_dstream_free(self._handle)
            self._handle = None

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc, tb):
        self.close()
        return False

    def __del__(self):
        try:
            self.close()
        except Exception:
            return


# ============================================================================
# io.RawIOBase adapters over the push streaming API
# ============================================================================
#
# Mirror of the wrappers shipped by the Go and Rust bindings: turn a
# CStream / DStream pair into Python's standard binary file-like protocol so
# ZXC can be plugged into pipelines that expect it — tarfile, requests,
# oras-py / OCI registry clients, etc.
#
# Wrap with ``io.BufferedReader`` / ``io.BufferedWriter`` for buffering when
# performance matters.


class ZxcReader(_io.RawIOBase):
    """Decompresses ZXC frames (concatenated archives too) read from a binary
    file-like object.

    Implements the standard :class:`io.RawIOBase` interface so it can be
    plugged into any code that expects a readable binary stream.

    Reads the source until it ends, so concatenated archives decode as one stream.
    With ``multistream=False`` it stops after the first frame instead, as on a
    source that stays open after it; bytes read ahead past that frame are then
    lost to the source. Checksums the frames carry are verified unless
    ``checksum=False``.

    Raises :class:`OSError` with ``errno=None`` if the underlying source is
    drained before the ZXC footer is reached (truncated frame).

    Example::

        with open("data.zxc", "rb") as f, zxc.ZxcReader(f) as r:
            payload = r.read()

    The wrapped reader is **not** closed by :meth:`close`.
    """

    def __init__(
        self,
        fileobj,
        *,
        checksum: bool = True,
        buffer_size: int = 0,
        multistream: bool = True,
    ):
        super().__init__()
        if not hasattr(fileobj, "read"):
            raise TypeError("fileobj must have a .read() method")
        self._src = fileobj
        self._ds = DStream(checksum=checksum)
        if buffer_size <= 0:
            buffer_size = self._ds.in_size
        self._bufsize = buffer_size
        self._pending = b""  # decompressed bytes not yet returned
        self._eof_src = False  # True once src.read() returned empty bytes
        self._multistream = multistream

    def readable(self) -> bool:
        return True

    def readinto(self, b) -> int | None:
        if self.closed:
            raise ValueError("I/O operation on closed reader")
        n_out = len(b)
        if n_out == 0:
            return 0

        # A finished frame may be followed by another: stop only once the source
        # ends, or after the first frame without multistream.
        while not self._pending:
            if not self._multistream and self._ds.finished:
                return 0
            inbuf = b""
            if not self._eof_src:
                chunk = self._src.read(self._bufsize)
                if chunk is None:
                    # Non-blocking source with no data available right now
                    # (RawIOBase semantics) — not EOF; propagate the "would
                    # block" condition to the caller.
                    return None
                if not chunk:
                    self._eof_src = True
                else:
                    inbuf = chunk

            produced = pyzxc_dstream_decompress(
                self._ds._handle, inbuf, one_frame=not self._multistream
            )
            if produced:
                self._pending = produced
                break
            if self._eof_src:
                if self._ds.finished:
                    return 0
                raise OSError("zxc: input drained before footer (truncated stream)")

        take = min(n_out, len(self._pending))
        b[:take] = self._pending[:take]
        self._pending = self._pending[take:]
        return take

    def close(self) -> None:
        if self.closed:
            return
        try:
            self._ds.close()
        finally:
            super().close()


class ZxcWriter(_io.RawIOBase):
    """Compresses bytes written to it and forwards the ZXC frame to a binary
    file-like object.

    Implements the standard :class:`io.RawIOBase` interface.

    The frame is finalised (residual block, EOF marker, footer) when
    :meth:`close` is called. **You must close the writer to obtain a valid
    archive** — closing the wrapped file before the writer leaves a truncated
    frame on disk. Use the context-manager form to make this automatic::

        with open("out.zxc", "wb") as f, zxc.ZxcWriter(f) as w:
            w.write(payload)

    The wrapped writer is **not** closed by :meth:`close`.
    """

    def __init__(
        self,
        fileobj,
        *,
        level: int = LEVEL_DEFAULT,
        checksum: bool = False,
        favor_decode_speed: int = 0,
        favor_encode_speed: bool = False,
    ):
        super().__init__()
        if not hasattr(fileobj, "write"):
            raise TypeError("fileobj must have a .write() method")
        self._dst = fileobj
        self._cs = CStream(
            level=level,
            checksum=checksum,
            favor_decode_speed=favor_decode_speed,
            favor_encode_speed=favor_encode_speed,
        )
        self._finalized = False
        self._pending = b""  # compressed bytes the sink has not taken yet

    def writable(self) -> bool:
        return True

    def write(self, b) -> int:
        """Returns the size of *b*, all of it taken. If it raises, none of it
        was, so the same call can be retried."""
        if self.closed:
            raise ValueError("I/O operation on closed writer")
        if self._finalized:
            raise ValueError("ZxcWriter already finalised")
        self._drain()
        mv = memoryview(b)
        if mv.nbytes == 0:
            return 0
        # The C layer accepts any C-contiguous buffer directly and copies it
        # into its block accumulator, so no intermediate bytes() copy is
        # needed here.
        if not mv.c_contiguous:
            mv = memoryview(bytes(mv))
        self._pending = self._cs.compress(mv)
        try:
            self._drain()
        except Exception:
            # The input is taken: raising would invite a retry that duplicates
            # it. The next write, flush or close retries the sink and raises.
            pass
        return mv.nbytes

    def flush(self) -> None:
        super().flush()
        self._drain()

    def _drain(self) -> None:
        while self._pending:
            try:
                n = self._dst.write(self._pending)
            except BlockingIOError as e:
                n = getattr(e, "characters_written", 0)
                self._pending = memoryview(self._pending)[n:]
                raise
            if n is None and isinstance(self._dst, _io.RawIOBase):
                raise BlockingIOError(_errno.EAGAIN, "zxc: raw sink would block")
            if not isinstance(n, int):
                self._pending = b""  # a sink that reports no count took everything
                return
            if n <= 0:
                raise OSError("zxc: sink accepted no bytes")
            self._pending = memoryview(self._pending)[n:]

    def close(self) -> None:
        """Finalises the frame. BlockingIOError leaves the writer open, so close()
        can be called again; any other failure closes it."""
        if self.closed:
            return
        blocked = False
        try:
            self._drain()
            if not self._finalized:
                self._pending = self._cs.end()
                self._finalized = True
            self._drain()
        except BlockingIOError:
            blocked = True
            raise
        finally:
            if not blocked:
                self._pending = b""  # super().close() flushes
                self._cs.close()
                super().close()


# Magic word identifying a ZXC file frame: little-endian 0x9CB02EF5.
_ZXC_MAGIC_LE = b"\xf5\x2e\xb0\x9c"


def detect_zxc(data) -> bool:
    """Return ``True`` if *data* starts with the ZXC file magic word.

    Useful for content-type sniffing in containers / object stores that need
    to dispatch on media type (e.g. OCI). Cheap and side-effect free; does
    not validate the rest of the header or the footer.
    """
    if data is None:
        return False
    mv = memoryview(data)
    return len(mv) >= 4 and bytes(mv[:4]) == _ZXC_MAGIC_LE
