# SPDX-License-Identifier: BSD-3-Clause
"""
ZXC - High-performance lossless compression

Copyright (c) Bertrand Lebonnois and contributors.
"""

import io
import tempfile

import pytest
import zxc


@pytest.mark.parametrize(
    "data",
    [
        None,
        "string",
        123,
        12.5,
        object(),
    ],
)
def test_compress_invalid_type(data):
    with pytest.raises(TypeError):
        zxc.compress(data)


def _footer_len(arc):
    """Footer bytes of a checksummed archive: digest, the two sizes, lengths."""
    lens = arc[-1]
    return 8 + (lens & 7) + (lens >> 4) + 3


def _flip(arc, at):
    return arc[:at] + bytes([arc[at] ^ 1]) + arc[at + 1 :]


@pytest.mark.parametrize(
    "data,corrupt_func,exc",
    [
        # Flip the last byte of the block's checksum, before the 8-byte EOF
        # block and the footer.
        (
            b"hello world" * 10,
            lambda x: _flip(x, len(x) - _footer_len(x) - 9),
            RuntimeError,
        ),
        (b"a" * 10, lambda x: b"", RuntimeError),
    ],
    ids=["corrupted_data", "invalid_header"],
)
def test_compress_corruption(data, corrupt_func, exc):
    compressed = zxc.compress(data, checksum=True)
    corrupted = corrupt_func(compressed)

    with pytest.raises(exc):
        zxc.decompress(corrupted, len(data), checksum=True)


@pytest.mark.parametrize(
    "data",
    [
        b"hello world" * 10,  # default
        b"a",  # single byte
        b"",
        b"a" * 10_000_000,  # large data
    ],
    ids=[
        "normal_data",
        "single_byte",
        "empty",
        "large_10mb",
    ],
)
def test_compress_roundtrip(data):
    # test all compression levels (1..LEVEL_ULTRA)
    for level in range(zxc.LEVEL_FASTEST, zxc.LEVEL_ULTRA + 1):
        compressed = zxc.compress(data, level)

        out_size = zxc.get_decompressed_size(compressed)
        decompressed = zxc.decompress(compressed, out_size)
        assert len(data) == len(decompressed)
        assert data == decompressed


@pytest.mark.parametrize("checksum", [False, True])
def test_get_frame_info(checksum):
    data = b"frame info " * 500
    comp = zxc.compress(data, checksum=checksum)
    info = zxc.get_frame_info(comp)
    assert info.decompressed_size == len(data)
    assert info.compressed_size == len(comp)
    assert info.has_checksum is checksum
    assert (info.digest != 0) is checksum
    assert info.has_seek_table is False
    assert info.dict_id == 0
    assert info.block_size >= 4096
    assert info.format_version > 0


def test_get_frame_info_invalid():
    comp = zxc.compress(b"x" * 100)
    with pytest.raises(RuntimeError):
        zxc.get_frame_info(comp + b"\0")  # the frame no longer spans the buffer
    with pytest.raises(RuntimeError):
        zxc.get_frame_info(b"not a zxc frame at all, long enough")


def test_out_of_range_level_is_refused():
    # No entry point clamps the level: the native setter refuses it. 0 is the default.
    data = b"level bounds " * 50
    with pytest.raises(RuntimeError, match="ZXC_ERROR_BAD_LEVEL"):
        zxc.compress(data, level=zxc.LEVEL_ULTRA + 1)
    with pytest.raises(RuntimeError, match="ZXC_ERROR_BAD_LEVEL"):
        zxc.compress(data, level=-1)
    with pytest.raises(RuntimeError, match="ZXC_ERROR_BAD_LEVEL"):
        zxc.Cctx(level=zxc.LEVEL_ULTRA + 1)
    with pytest.raises(RuntimeError, match="ZXC_ERROR_BAD_LEVEL"):
        zxc.CStream(level=zxc.LEVEL_ULTRA + 1)
    assert zxc.compress(data, level=0) == zxc.compress(data, level=zxc.LEVEL_DEFAULT)


def test_concatenated_archives():
    # Two archives back to back decode as one (FORMAT.md, Concatenated Frames);
    # the size query sums them.
    a, b = b"first frame " * 50, b"second frame " * 70
    joined = zxc.compress(a) + zxc.compress(b, checksum=True)
    assert zxc.get_decompressed_size(joined) == len(a) + len(b)
    assert zxc.decompress(joined, len(a) + len(b)) == a + b


def test_estimate_cctx_memory():
    assert zxc.estimate_cctx_memory(0, zxc.LEVEL_DEFAULT, 0) == 0
    assert zxc.estimate_cctx_memory(-1, zxc.LEVEL_DEFAULT, 0) == 0
    assert zxc.estimate_cctx_memory(4096, zxc.LEVEL_DEFAULT, -1) == 0
    assert zxc.estimate_cctx_memory(4096, zxc.LEVEL_DEFAULT, 1 << 16) == 0
    assert zxc.estimate_cctx_memory(4096, 8, 0) == 0
    assert zxc.estimate_cctx_memory(1 << 100) == 0
    assert zxc.estimate_cctx_memory(-(1 << 100)) == 0
    assert zxc.estimate_cctx_memory(4096, 1 << 100) == 0
    assert zxc.estimate_cctx_memory(4096, -(1 << 100)) == 0
    assert zxc.estimate_cctx_memory(4096, dict_size=1 << 100) == 0
    assert zxc.estimate_cctx_memory(4096, dict_size=-(1 << 100)) == 0

    with pytest.raises(TypeError):
        zxc.estimate_cctx_memory("4096")
    with pytest.raises(TypeError):
        zxc.estimate_cctx_memory(4096, 3.5)
    with pytest.raises(TypeError):
        zxc.estimate_cctx_memory(4096, dict_size="0")
    with pytest.raises(TypeError):
        zxc.estimate_cctx_memory(1 << 100, "bad")

    # Non-zero src_size below 512 KiB is raised to the default block size.
    small = zxc.estimate_cctx_memory(4096, zxc.LEVEL_DEFAULT, 0)
    floor = zxc.estimate_cctx_memory(512 * 1024, zxc.LEVEL_DEFAULT, 0)
    assert small > 0
    assert small == floor

    with_dict = zxc.estimate_cctx_memory(4096, zxc.LEVEL_DEFAULT, 16384)
    assert with_dict > small + 16384


def test_favor_speed_options():
    data = b"repetitive payload for speed bias testing 1234567890 " * 320

    c1 = zxc.compress(
        data,
        level=zxc.LEVEL_DEFAULT,
        favor_decode_speed=zxc.FAVOR_DECODE_SPEED_DEFAULT,
    )
    assert zxc.decompress(c1) == data

    c2 = zxc.compress(data, level=zxc.LEVEL_DEFAULT, favor_encode_speed=True)
    assert zxc.decompress(c2) == data

    with pytest.raises(RuntimeError, match="ZXC_ERROR_BAD_PARAM"):
        zxc.compress(data, favor_decode_speed=25, favor_encode_speed=True)

    with pytest.raises(RuntimeError, match="ZXC_ERROR_BAD_PARAM"):
        zxc.compress(data, favor_decode_speed=zxc.FAVOR_DECODE_SPEED_MAX + 1)

    with zxc.Cctx(level=zxc.LEVEL_DEFAULT, favor_decode_speed=25) as cctx:
        assert zxc.decompress(cctx.compress(data)) == data

    with pytest.raises(RuntimeError, match="ZXC_ERROR_BAD_PARAM"):
        zxc.Cctx(
            level=zxc.LEVEL_DEFAULT, favor_decode_speed=25, favor_encode_speed=True
        )

    with zxc.CStream(level=zxc.LEVEL_DEFAULT, favor_encode_speed=True) as cs:
        out = cs.compress(data) + cs.end()
        assert zxc.decompress(out) == data

    with pytest.raises(RuntimeError, match="ZXC_ERROR_BAD_PARAM"):
        zxc.CStream(
            level=zxc.LEVEL_DEFAULT, favor_decode_speed=25, favor_encode_speed=True
        )

    with pytest.raises(RuntimeError, match="ZXC_ERROR_BAD_PARAM"):
        zxc.ZxcWriter(
            io.BytesIO(),
            level=zxc.LEVEL_DEFAULT,
            favor_decode_speed=25,
            favor_encode_speed=True,
        )

    with tempfile.TemporaryFile() as src, tempfile.TemporaryFile() as dst:
        src.write(data)
        src.seek(0)
        with pytest.raises(RuntimeError, match="ZXC_ERROR_BAD_PARAM"):
            zxc.stream_compress(
                src,
                dst,
                level=zxc.LEVEL_DEFAULT,
                favor_decode_speed=25,
                favor_encode_speed=True,
            )
