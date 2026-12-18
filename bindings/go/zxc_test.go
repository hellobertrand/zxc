// SPDX-License-Identifier: BSD-3-Clause
// ZXC - High-performance lossless compression
//
// Copyright (c) Bertrand Lebonnois and contributors.

package zxc

import (
	"bytes"
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"testing"
	"testing/iotest"
)

// ============================================================================
// Buffer API Tests
// ============================================================================

func TestRoundtrip(t *testing.T) {
	data := []byte("Hello, ZXC! This is a test of the Go wrapper.")

	compressed, err := Compress(data)
	if err != nil {
		t.Fatalf("Compress: %v", err)
	}

	decompressed, err := Decompress(compressed)
	if err != nil {
		t.Fatalf("Decompress: %v", err)
	}

	if !bytes.Equal(data, decompressed) {
		t.Fatal("roundtrip mismatch")
	}
}

func TestAllLevels(t *testing.T) {
	data := []byte("Test data with repetition: CCCCCCCCCCCCCCCCCCCCCCCCCCCCCC")

	for _, level := range AllLevels() {
		compressed, err := Compress(data, WithLevel(level))
		if err != nil {
			t.Fatalf("Compress at level %d: %v", level, err)
		}

		decompressed, err := Decompress(compressed)
		if err != nil {
			t.Fatalf("Decompress at level %d: %v", level, err)
		}

		if !bytes.Equal(data, decompressed) {
			t.Fatalf("roundtrip mismatch at level %d", level)
		}
	}
}

func TestLargeData(t *testing.T) {
	// 1 MB of compressible data
	data := make([]byte, 1024*1024)
	for i := range data {
		data[i] = byte((i % 256) ^ ((i / 256) % 256))
	}

	compressed, err := Compress(data)
	if err != nil {
		t.Fatalf("Compress: %v", err)
	}

	if len(compressed) >= len(data) {
		t.Fatalf("expected compression, got %d >= %d", len(compressed), len(data))
	}

	decompressed, err := Decompress(compressed)
	if err != nil {
		t.Fatalf("Decompress: %v", err)
	}

	if !bytes.Equal(data, decompressed) {
		t.Fatal("large data roundtrip mismatch")
	}
}

func TestDecompressedSize(t *testing.T) {
	data := []byte("Hello, world! Testing DecompressedSize function.")

	compressed, err := Compress(data)
	if err != nil {
		t.Fatalf("Compress: %v", err)
	}

	size, err := DecompressedSize(compressed)
	if err != nil {
		t.Fatalf("DecompressedSize: %v", err)
	}

	if size != uint64(len(data)) {
		t.Fatalf("DecompressedSize = %d, want %d", size, len(data))
	}
}

func TestCompressBound(t *testing.T) {
	bound := CompressBound(1024)
	if bound <= 1024 {
		t.Fatalf("CompressBound(1024) = %d, want > 1024", bound)
	}
}

func TestInvalidData(t *testing.T) {
	_, err := Decompress([]byte("not valid zxc data"))
	if err == nil {
		t.Fatal("expected error on invalid data")
	}
}

func TestEmptyInput(t *testing.T) {
	// Empty input produces a valid minimal frame (header + EOF + footer) that
	// round-trips back to empty.
	for _, in := range [][]byte{nil, {}} {
		compressed, err := Compress(in)
		if err != nil {
			t.Fatalf("Compress(empty) error: %v", err)
		}
		if len(compressed) == 0 {
			t.Fatal("Compress(empty) should produce a non-empty frame")
		}
		out, err := Decompress(compressed)
		if err != nil {
			t.Fatalf("Decompress(empty frame) error: %v", err)
		}
		if len(out) != 0 {
			t.Fatalf("empty must round-trip to empty, got %d bytes", len(out))
		}
	}
}

func TestChecksumRoundtrip(t *testing.T) {
	data := []byte("Test with checksum enabled for data integrity verification")

	compressed, err := Compress(data, WithChecksum(true))
	if err != nil {
		t.Fatalf("Compress with checksum: %v", err)
	}

	decompressed, err := Decompress(compressed, WithChecksum(true))
	if err != nil {
		t.Fatalf("Decompress with checksum: %v", err)
	}

	if !bytes.Equal(data, decompressed) {
		t.Fatal("checksum roundtrip mismatch")
	}
}

func TestCompressTo(t *testing.T) {
	data := []byte("Testing CompressTo with pre-allocated buffer")
	output := make([]byte, CompressBound(len(data)))

	n, err := CompressTo(data, output)
	if err != nil {
		t.Fatalf("CompressTo: %v", err)
	}

	decompressed, err := Decompress(output[:n])
	if err != nil {
		t.Fatalf("Decompress: %v", err)
	}

	if !bytes.Equal(data, decompressed) {
		t.Fatal("CompressTo roundtrip mismatch")
	}
}

func TestCompressToEmpty(t *testing.T) {
	want, err := Compress(nil)
	if err != nil {
		t.Fatalf("Compress: %v", err)
	}
	output := make([]byte, CompressBound(0))
	n, err := CompressTo(nil, output)
	if err != nil {
		t.Fatalf("CompressTo: %v", err)
	}
	if !bytes.Equal(output[:n], want) {
		t.Fatal("CompressTo(empty) differs from Compress(empty)")
	}
	got, err := Decompress(output[:n])
	if err != nil || len(got) != 0 {
		t.Fatalf("Decompress: %v, %d bytes", err, len(got))
	}
}

// Compress and CompressTo used to drop WithSeekable.
func TestBufferSeekable(t *testing.T) {
	data := bytes.Repeat([]byte("seekable buffer payload "), 50000)
	for _, seekable := range []bool{false, true} {
		out, err := Compress(data, WithSeekable(seekable))
		if err != nil {
			t.Fatalf("Compress: %v", err)
		}
		buf := make([]byte, CompressBound(len(data)))
		n, err := CompressTo(data, buf, WithSeekable(seekable))
		if err != nil {
			t.Fatalf("CompressTo: %v", err)
		}
		for name, frame := range map[string][]byte{"Compress": out, "CompressTo": buf[:n]} {
			fi, err := GetFrameInfo(frame)
			if err != nil {
				t.Fatalf("%s: GetFrameInfo: %v", name, err)
			}
			if fi.HasSeekTable != seekable {
				t.Fatalf("%s: HasSeekTable = %v, want %v", name, fi.HasSeekTable, seekable)
			}
		}
		if !seekable {
			continue
		}
		for name, frame := range map[string][]byte{"Compress": out, "CompressTo": buf[:n]} {
			s, err := OpenBytes(frame)
			if err != nil {
				t.Fatalf("%s: OpenBytes: %v", name, err)
			}
			got := make([]byte, 100)
			_, err = s.DecompressRange(got, 12345, len(got))
			s.Close()
			if err != nil {
				t.Fatalf("%s: DecompressRange: %v", name, err)
			}
			if !bytes.Equal(got, data[12345:12345+100]) {
				t.Fatalf("%s: DecompressRange mismatch", name)
			}
		}
	}
}

func TestBufferSeekableEmpty(t *testing.T) {
	output := make([]byte, CompressBound(0))
	n, err := CompressTo(nil, output, WithSeekable(true))
	if err != nil {
		t.Fatalf("CompressTo: %v", err)
	}
	fi, err := GetFrameInfo(output[:n])
	if err != nil {
		t.Fatalf("GetFrameInfo: %v", err)
	}
	if !fi.HasSeekTable || fi.DecompressedSize != 0 {
		t.Fatalf("HasSeekTable = %v, DecompressedSize = %d", fi.HasSeekTable, fi.DecompressedSize)
	}
	got, err := Decompress(output[:n])
	if err != nil || len(got) != 0 {
		t.Fatalf("Decompress: %v, %d bytes", err, len(got))
	}
}

func TestVersion(t *testing.T) {
	major, minor, patch := Version()
	s := VersionString()

	if s == "" {
		t.Fatal("VersionString returned empty")
	}

	expected := fmt.Sprintf("%d.%d.%d", major, minor, patch)
	if s != expected {
		t.Fatalf("VersionString() = %q, want %q", s, expected)
	}

	if LibraryCodename() == "" {
		t.Fatal("LibraryCodename returned empty")
	}

	t.Logf("ZXC version: %s %q", s, LibraryCodename())
}

func TestErrorMessages(t *testing.T) {
	errors := []*Error{
		ErrMemory,
		ErrDstTooSmall,
		ErrCorruptData,
		ErrBadChecksum,
	}

	for _, e := range errors {
		msg := e.Error()
		if msg == "" {
			t.Fatalf("expected non-empty error message for code %d", e.Code)
		}
	}
}

// ============================================================================
// Streaming API Tests
// ============================================================================

func tempPath(t *testing.T, name string) string {
	t.Helper()
	dir := filepath.Join(os.TempDir(), "zxc_go_test")
	if err := os.MkdirAll(dir, 0o755); err != nil {
		t.Fatalf("MkdirAll: %v", err)
	}
	return filepath.Join(dir, name)
}

func TestFileRoundtrip(t *testing.T) {
	inputPath := tempPath(t, "roundtrip_input.bin")
	compressedPath := tempPath(t, "roundtrip_compressed.zxc")
	outputPath := tempPath(t, "roundtrip_output.bin")
	defer os.Remove(inputPath)
	defer os.Remove(compressedPath)
	defer os.Remove(outputPath)

	// 64 KB of compressible data
	data := make([]byte, 64*1024)
	for i := range data {
		data[i] = byte((i % 256) ^ ((i / 256) % 256))
	}

	if err := os.WriteFile(inputPath, data, 0o644); err != nil {
		t.Fatalf("WriteFile: %v", err)
	}

	csize, err := CompressFile(inputPath, compressedPath)
	if err != nil {
		t.Fatalf("CompressFile: %v", err)
	}
	if csize <= 0 {
		t.Fatalf("CompressFile returned %d bytes", csize)
	}

	dsize, err := DecompressFile(compressedPath, outputPath)
	if err != nil {
		t.Fatalf("DecompressFile: %v", err)
	}
	if dsize != int64(len(data)) {
		t.Fatalf("DecompressFile: got %d bytes, want %d", dsize, len(data))
	}

	result, err := os.ReadFile(outputPath)
	if err != nil {
		t.Fatalf("ReadFile: %v", err)
	}
	if !bytes.Equal(data, result) {
		t.Fatal("file roundtrip mismatch")
	}
}

func TestFileAllLevels(t *testing.T) {
	inputPath := tempPath(t, "levels_input.bin")
	defer os.Remove(inputPath)

	data := make([]byte, 32*1024)
	for i := range data {
		data[i] = byte((i % 256) ^ ((i / 256) % 256))
	}
	if err := os.WriteFile(inputPath, data, 0o644); err != nil {
		t.Fatalf("WriteFile: %v", err)
	}

	for _, level := range AllLevels() {
		compressedPath := tempPath(t, "levels_compressed.zxc")
		outputPath := tempPath(t, "levels_output.bin")

		_, err := CompressFile(inputPath, compressedPath, WithLevel(level))
		if err != nil {
			t.Fatalf("CompressFile at level %d: %v", level, err)
		}

		_, err = DecompressFile(compressedPath, outputPath)
		if err != nil {
			t.Fatalf("DecompressFile at level %d: %v", level, err)
		}

		result, err := os.ReadFile(outputPath)
		if err != nil {
			t.Fatalf("ReadFile: %v", err)
		}
		if !bytes.Equal(data, result) {
			t.Fatalf("file roundtrip mismatch at level %d", level)
		}

		os.Remove(compressedPath)
		os.Remove(outputPath)
	}
}

func TestFileMultithreaded(t *testing.T) {
	inputPath := tempPath(t, "mt_input.bin")
	compressedPath := tempPath(t, "mt_compressed.zxc")
	outputPath := tempPath(t, "mt_output.bin")
	defer os.Remove(inputPath)
	defer os.Remove(compressedPath)
	defer os.Remove(outputPath)

	// 1 MB of data
	data := make([]byte, 1024*1024)
	for i := range data {
		data[i] = byte((i % 256) ^ ((i / 256) % 256))
	}
	if err := os.WriteFile(inputPath, data, 0o644); err != nil {
		t.Fatalf("WriteFile: %v", err)
	}

	for _, threads := range []int{1, 2, 4} {
		_, err := CompressFile(inputPath, compressedPath, WithThreads(threads))
		if err != nil {
			t.Fatalf("CompressFile with %d threads: %v", threads, err)
		}

		dsize, err := DecompressFile(compressedPath, outputPath, WithThreads(threads))
		if err != nil {
			t.Fatalf("DecompressFile with %d threads: %v", threads, err)
		}
		if dsize != int64(len(data)) {
			t.Fatalf("got %d bytes with %d threads, want %d", dsize, threads, len(data))
		}

		result, err := os.ReadFile(outputPath)
		if err != nil {
			t.Fatalf("ReadFile: %v", err)
		}
		if !bytes.Equal(data, result) {
			t.Fatalf("mismatch with %d threads", threads)
		}
	}
}

// ============================================================================
// Push Streaming API Tests
// ============================================================================

// pstreamRoundtrip drives a CStream / DStream pair end-to-end and returns
// the decoded bytes.
func pstreamRoundtrip(t *testing.T, data []byte, copts, dopts []Option) []byte {
	t.Helper()

	cs, err := NewCStream(copts...)
	if err != nil {
		t.Fatalf("NewCStream: %v", err)
	}
	defer cs.Close()

	outCap := cs.OutSize()
	if outCap < 64 {
		outCap = 64
	}
	out := make([]byte, outCap)
	var compressed bytes.Buffer

	cursor := 0
	for cursor < len(data) {
		consumed, produced, _, err := cs.Compress(out, data[cursor:])
		if err != nil {
			t.Fatalf("CStream.Compress: %v", err)
		}
		cursor += consumed
		compressed.Write(out[:produced])
	}
	for {
		produced, pending, err := cs.End(out)
		if err != nil {
			t.Fatalf("CStream.End: %v", err)
		}
		compressed.Write(out[:produced])
		if pending == 0 {
			break
		}
	}

	ds, err := NewDStream(dopts...)
	if err != nil {
		t.Fatalf("NewDStream: %v", err)
	}
	defer ds.Close()

	dout := make([]byte, 64*1024)
	var decompressed bytes.Buffer
	src := compressed.Bytes()
	cursor = 0
	for cursor < len(src) {
		consumed, produced, err := ds.Decompress(dout, src[cursor:])
		if err != nil {
			t.Fatalf("DStream.Decompress: %v", err)
		}
		cursor += consumed
		decompressed.Write(dout[:produced])
		if consumed == 0 && produced == 0 {
			break
		}
	}
	for {
		_, produced, err := ds.Decompress(dout, nil)
		if err != nil {
			t.Fatalf("DStream.Decompress (drain): %v", err)
		}
		decompressed.Write(dout[:produced])
		if produced == 0 {
			break
		}
	}
	if !ds.Finished() {
		t.Fatalf("DStream did not finalise (truncated stream?)")
	}
	return decompressed.Bytes()
}

func TestPStreamSmallRoundtrip(t *testing.T) {
	data := []byte("Hello pstream! Round-trip through the Go push API.")
	got := pstreamRoundtrip(t, data, nil, nil)
	if !bytes.Equal(got, data) {
		t.Fatalf("mismatch: got %d bytes, want %d", len(got), len(data))
	}
}

func TestPStreamWithChecksum(t *testing.T) {
	data := make([]byte, 32*1024)
	for i := range data {
		data[i] = byte(i % 251)
	}
	copts := []Option{WithChecksum(true)}
	dopts := []Option{WithChecksum(true)}
	got := pstreamRoundtrip(t, data, copts, dopts)
	if !bytes.Equal(got, data) {
		t.Fatalf("checksum roundtrip mismatch (%d vs %d bytes)", len(got), len(data))
	}
}

func TestPStreamMultiBlock(t *testing.T) {
	data := make([]byte, 512*1024)
	for i := range data {
		data[i] = byte((i * 7) % 256)
	}
	got := pstreamRoundtrip(t, data, nil, nil)
	if !bytes.Equal(got, data) {
		t.Fatalf("multi-block roundtrip mismatch (%d vs %d bytes)", len(got), len(data))
	}
}

func TestPStreamSizeHints(t *testing.T) {
	cs, err := NewCStream()
	if err != nil {
		t.Fatalf("NewCStream: %v", err)
	}
	defer cs.Close()
	if cs.InSize() == 0 || cs.OutSize() == 0 {
		t.Fatalf("cstream size hints should be non-zero")
	}

	ds, err := NewDStream()
	if err != nil {
		t.Fatalf("NewDStream: %v", err)
	}
	defer ds.Close()
	if ds.InSize() == 0 || ds.OutSize() == 0 {
		t.Fatalf("dstream size hints should be non-zero")
	}
	if ds.Finished() {
		t.Fatalf("dstream should not be finished before input")
	}
}

// ============================================================================
// io.Reader / io.Writer adapter tests
// ============================================================================

func ioRoundtrip(t *testing.T, data []byte, copts, dopts []Option) []byte {
	t.Helper()

	var buf bytes.Buffer
	w, err := NewWriter(&buf, copts...)
	if err != nil {
		t.Fatalf("NewWriter: %v", err)
	}
	n, err := w.Write(data)
	if err != nil {
		t.Fatalf("Writer.Write: %v", err)
	}
	if n != len(data) {
		t.Fatalf("Writer.Write short: %d/%d", n, len(data))
	}
	if err := w.Close(); err != nil {
		t.Fatalf("Writer.Close: %v", err)
	}

	r, err := NewReader(&buf, dopts...)
	if err != nil {
		t.Fatalf("NewReader: %v", err)
	}
	defer r.Close()

	got, err := io.ReadAll(r)
	if err != nil {
		t.Fatalf("ReadAll: %v", err)
	}
	return got
}

func TestWriterReaderSmallRoundtrip(t *testing.T) {
	data := []byte("Hello io.Writer / io.Reader bridge over ZXC.")
	got := ioRoundtrip(t, data, nil, nil)
	if !bytes.Equal(got, data) {
		t.Fatalf("mismatch: got %q want %q", got, data)
	}
}

func TestWriterReaderLargeRoundtrip(t *testing.T) {
	data := make([]byte, 2*1024*1024)
	for i := range data {
		data[i] = byte((i * 13) % 251)
	}
	got := ioRoundtrip(t, data, nil, nil)
	if !bytes.Equal(got, data) {
		t.Fatalf("large roundtrip mismatch (%d vs %d)", len(got), len(data))
	}
}

func TestWriterReaderManySmallWrites(t *testing.T) {
	var buf bytes.Buffer
	w, err := NewWriter(&buf)
	if err != nil {
		t.Fatalf("NewWriter: %v", err)
	}
	want := make([]byte, 0, 64*1024)
	for i := 0; i < 4096; i++ {
		chunk := []byte{byte(i), byte(i >> 8), byte(i ^ 0x5A)}
		want = append(want, chunk...)
		if _, err := w.Write(chunk); err != nil {
			t.Fatalf("Write(%d): %v", i, err)
		}
	}
	if err := w.Close(); err != nil {
		t.Fatalf("Writer.Close: %v", err)
	}

	r, err := NewReader(&buf)
	if err != nil {
		t.Fatalf("NewReader: %v", err)
	}
	defer r.Close()
	got, err := io.ReadAll(r)
	if err != nil {
		t.Fatalf("ReadAll: %v", err)
	}
	if !bytes.Equal(got, want) {
		t.Fatalf("many-writes mismatch (%d vs %d)", len(got), len(want))
	}
}

func TestWriterReaderWithChecksum(t *testing.T) {
	data := make([]byte, 32*1024)
	for i := range data {
		data[i] = byte(i)
	}
	got := ioRoundtrip(t, data, []Option{WithChecksum(true)}, []Option{WithChecksum(true)})
	if !bytes.Equal(got, data) {
		t.Fatalf("checksum roundtrip mismatch")
	}
}

func TestWriterCloseIsIdempotent(t *testing.T) {
	var buf bytes.Buffer
	w, err := NewWriter(&buf)
	if err != nil {
		t.Fatalf("NewWriter: %v", err)
	}
	if _, err := w.Write([]byte("hello")); err != nil {
		t.Fatalf("Write: %v", err)
	}
	if err := w.Close(); err != nil {
		t.Fatalf("Close 1: %v", err)
	}
	if err := w.Close(); err != nil {
		t.Fatalf("Close 2: %v", err)
	}
}

// Concatenated archives stream as one, whatever the read boundaries; anything
// else after a footer is an error.
func TestStreamConcatenated(t *testing.T) {
	a := bytes.Repeat([]byte("first frame "), 5000)
	b := bytes.Repeat([]byte("second frame "), 7000)
	fa, err := Compress(a)
	if err != nil {
		t.Fatal(err)
	}
	fb, err := Compress(b, WithChecksum(true))
	if err != nil {
		t.Fatal(err)
	}
	joined := append(append([]byte{}, fa...), fb...)
	want := append(append([]byte{}, a...), b...)

	r, err := NewReader(iotest.OneByteReader(bytes.NewReader(joined)))
	if err != nil {
		t.Fatal(err)
	}
	got, err := io.ReadAll(r)
	r.Close()
	if err != nil || !bytes.Equal(got, want) {
		t.Fatalf("Reader: %d bytes, err %v (want %d)", len(got), err, len(want))
	}

	// Without multistream, the reader stops after the first frame.
	one, err := NewReader(iotest.OneByteReader(bytes.NewReader(joined)))
	if err != nil {
		t.Fatal(err)
	}
	one.Multistream(false)
	first, err := io.ReadAll(one)
	one.Close()
	if err != nil || !bytes.Equal(first, a) {
		t.Fatalf("Multistream(false): %d bytes, err %v (want %d)", len(first), err, len(a))
	}

	ds, err := NewDStream()
	if err != nil {
		t.Fatal(err)
	}
	defer ds.Close()
	out := make([]byte, len(want)+1024)
	n := 0
	for in := joined; len(in) > 0; {
		chunk := in
		if len(chunk) > 7 {
			chunk = chunk[:7]
		}
		consumed, produced, err := ds.Decompress(out[n:], chunk)
		if err != nil {
			t.Fatal(err)
		}
		n += produced
		in = in[consumed:]
	}
	if !ds.Finished() || !bytes.Equal(out[:n], want) {
		t.Fatalf("DStream: %d bytes, finished %v", n, ds.Finished())
	}

	// Junk after a frame: the frame comes out first, the error on the next call.
	junk, _ := NewDStream()
	defer junk.Close()
	in := append(append([]byte{}, fa...), "junk"...)
	consumed, produced, err := junk.Decompress(out, in)
	if err != nil || produced != len(a) || consumed != len(fa) {
		t.Fatalf("frame before junk: consumed %d, produced %d, err %v", consumed, produced, err)
	}
	if _, _, err := junk.Decompress(out, in[consumed:]); err == nil {
		t.Fatal("junk after the footer was accepted")
	}
}

func TestReaderCloseIsIdempotent(t *testing.T) {
	var buf bytes.Buffer
	w, _ := NewWriter(&buf)
	w.Write([]byte("xxx"))
	w.Close()
	r, err := NewReader(&buf)
	if err != nil {
		t.Fatalf("NewReader: %v", err)
	}
	if err := r.Close(); err != nil {
		t.Fatalf("Close 1: %v", err)
	}
	if err := r.Close(); err != nil {
		t.Fatalf("Close 2: %v", err)
	}
}

func TestReaderTruncatedFrame(t *testing.T) {
	var buf bytes.Buffer
	w, _ := NewWriter(&buf)
	payload := bytes.Repeat([]byte("ABCDEFGH"), 4096)
	if _, err := w.Write(payload); err != nil {
		t.Fatalf("Write: %v", err)
	}
	if err := w.Close(); err != nil {
		t.Fatalf("Close: %v", err)
	}

	// Truncate before the footer to force a premature EOF.
	full := buf.Bytes()
	truncated := full[:len(full)/2]

	r, err := NewReader(bytes.NewReader(truncated))
	if err != nil {
		t.Fatalf("NewReader: %v", err)
	}
	defer r.Close()
	_, err = io.ReadAll(r)
	if err == nil {
		t.Fatal("expected error reading truncated frame, got nil")
	}
}

// ============================================================================
// DetectZxc
// ============================================================================

func TestDetectZxc(t *testing.T) {
	// Real ZXC frame must be detected.
	compressed, err := Compress([]byte("magic-detection-input"))
	if err != nil {
		t.Fatalf("Compress: %v", err)
	}
	if !DetectZxc(compressed) {
		t.Fatal("DetectZxc returned false for a valid ZXC frame")
	}

	// Same goes for an io.Writer-produced frame.
	var buf bytes.Buffer
	w, _ := NewWriter(&buf)
	w.Write([]byte("hi"))
	w.Close()
	if !DetectZxc(buf.Bytes()) {
		t.Fatal("DetectZxc returned false for an io.Writer-produced frame")
	}

	// Negative cases.
	cases := [][]byte{
		nil,
		{},
		{0xF5, 0x2E, 0xB0}, // too short
		{0x00, 0x00, 0x00, 0x00},
		[]byte("not a zxc frame at all"),
	}
	for _, c := range cases {
		if DetectZxc(c) {
			t.Fatalf("DetectZxc returned true for non-ZXC input %x", c)
		}
	}
}

// ============================================================================
// Benchmarks
// ============================================================================

func BenchmarkCompress(b *testing.B) {
	data := make([]byte, 1024*1024)
	for i := range data {
		data[i] = byte((i % 256) ^ ((i / 256) % 256))
	}

	b.SetBytes(int64(len(data)))
	b.ResetTimer()

	for i := 0; i < b.N; i++ {
		_, err := Compress(data)
		if err != nil {
			b.Fatal(err)
		}
	}
}

func BenchmarkDecompress(b *testing.B) {
	data := make([]byte, 1024*1024)
	for i := range data {
		data[i] = byte((i % 256) ^ ((i / 256) % 256))
	}

	compressed, err := Compress(data)
	if err != nil {
		b.Fatal(err)
	}

	b.SetBytes(int64(len(data)))
	b.ResetTimer()

	for i := 0; i < b.N; i++ {
		_, err := Decompress(compressed)
		if err != nil {
			b.Fatal(err)
		}
	}
}

func TestGetFrameInfo(t *testing.T) {
	data := bytes.Repeat([]byte("frame info "), 500)
	for _, checksum := range []bool{false, true} {
		comp, err := Compress(data, WithChecksum(checksum))
		if err != nil {
			t.Fatal(err)
		}
		fi, err := GetFrameInfo(comp)
		if err != nil {
			t.Fatalf("checksum %v: %v", checksum, err)
		}
		if fi.DecompressedSize != uint64(len(data)) || fi.CompressedSize != uint64(len(comp)) ||
			fi.HasChecksum != checksum || (fi.Digest != 0) != checksum || fi.HasSeekTable ||
			fi.DictID != 0 || fi.BlockSize < 4096 || fi.FormatVersion == 0 {
			t.Fatalf("checksum %v: %+v", checksum, fi)
		}
	}
	comp, _ := Compress(data)
	if _, err := GetFrameInfo(append(comp, 0)); err == nil {
		t.Fatal("a trailing byte must be refused")
	}
	if _, err := GetFrameInfo(nil); err == nil {
		t.Fatal("empty input must be refused")
	}
}

func TestEstimateCctxMemory(t *testing.T) {
	if got := EstimateCctxMemory(0, 3, 0); got != 0 {
		t.Fatalf("EstimateCctxMemory(0, 3, 0) = %d, want 0", got)
	}
	if got := EstimateCctxMemory(4096, 3, -1); got != 0 {
		t.Fatalf("negative dictSize: got %d, want 0", got)
	}
	if got := EstimateCctxMemory(4096, 3, 1<<16); got != 0 {
		t.Fatalf("dictSize above the limit: got %d, want 0", got)
	}
	if got := EstimateCctxMemory(4096, 8, 0); got != 0 {
		t.Fatalf("level 8: got %d, want 0", got)
	}
	if a, b := EstimateCctxMemory(4096, 3, 0), EstimateCctxMemory(512<<10, 3, 0); a != b {
		t.Fatalf("4 KiB blocks: %d, want the 512 KiB figure %d", a, b)
	}
	base := EstimateCctxMemory(4096, 3, 0)
	if base == 0 || base != EstimateCctxSize(4096, 3) {
		t.Fatalf("no dictionary: EstimateCctxMemory = %d, EstimateCctxSize = %d", base,
			EstimateCctxSize(4096, 3))
	}
	withDict := EstimateCctxMemory(4096, 3, 16384)
	if withDict <= base+16384 {
		t.Fatalf("16 KiB dictionary: %d, want more than %d", withDict, base+16384)
	}
}

func TestCompressBlockDestSize(t *testing.T) {
	data := bytes.Repeat([]byte("The quick brown fox jumps over the lazy dog. 0123456789 "), 1200)
	cctx, err := NewCctx(WithLevel(LevelDefault), WithChecksum(true))
	if err != nil {
		t.Fatalf("NewCctx: %v", err)
	}
	defer cctx.Close()

	dctx, err := NewDctx(WithChecksum(true))
	if err != nil {
		t.Fatalf("NewDctx: %v", err)
	}
	defer dctx.Close()

	dst := make([]byte, 4096)
	written, consumed, err := cctx.CompressBlockDestSize(data, dst)
	if err != nil {
		t.Fatalf("CompressBlockDestSize: %v", err)
	}
	if written <= 0 || written > len(dst) {
		t.Fatalf("written = %d, want 1..%d", written, len(dst))
	}
	if consumed <= 0 || consumed > len(data) {
		t.Fatalf("consumed = %d, want 1..%d", consumed, len(data))
	}

	out := make([]byte, consumed)
	n, err := dctx.DecompressBlockSafe(dst[:written], out)
	if err != nil {
		t.Fatalf("DecompressBlockSafe: %v", err)
	}
	if n != consumed || !bytes.Equal(out[:n], data[:consumed]) {
		t.Fatalf("round-trip mismatch: decoded %d, consumed %d", n, consumed)
	}

	tiny := make([]byte, 4)
	if _, _, err := cctx.CompressBlockDestSize(data, tiny); !errors.Is(err, ErrDstTooSmall) {
		t.Fatalf("tiny dst: got %v, want ErrDstTooSmall", err)
	}
}

func TestFavorSpeedOptions(t *testing.T) {
	data := bytes.Repeat([]byte("repetitive payload for speed bias testing 1234567890 "), 320)

	c1, err := Compress(data, WithLevel(LevelDefault), WithFavorDecodeSpeed(FavorDecodeSpeedDefault))
	if err != nil {
		t.Fatalf("Compress WithFavorDecodeSpeed: %v", err)
	}
	if out, err := Decompress(c1); err != nil || !bytes.Equal(out, data) {
		t.Fatalf("Decompress(favorDecodeSpeed): err=%v", err)
	}

	c2, err := Compress(data, WithLevel(LevelDefault), WithFavorEncodeSpeed(true))
	if err != nil {
		t.Fatalf("Compress WithFavorEncodeSpeed: %v", err)
	}
	if out, err := Decompress(c2); err != nil || !bytes.Equal(out, data) {
		t.Fatalf("Decompress(favorEncodeSpeed): err=%v", err)
	}

	// Mutually exclusive: setting both returns ErrBadParam.
	if _, err := Compress(data, WithFavorDecodeSpeed(25), WithFavorEncodeSpeed(true)); !errors.Is(err, ErrBadParam) {
		t.Fatalf("both speed flags: got %v, want ErrBadParam", err)
	}

	// Out-of-range budget returns ErrBadParam.
	if _, err := Compress(data, WithFavorDecodeSpeed(FavorDecodeSpeedMax+1)); !errors.Is(err, ErrBadParam) {
		t.Fatalf("budget > max: got %v, want ErrBadParam", err)
	}

	// Switching modes on a reused Cctx succeeds.
	cctx, err := NewCctx()
	if err != nil {
		t.Fatalf("NewCctx: %v", err)
	}
	defer cctx.Close()
	buf := make([]byte, CompressBlockBound(len(data)))
	if _, err := cctx.CompressBlock(data, buf, WithFavorDecodeSpeed(FavorDecodeSpeedDefault)); err != nil {
		t.Fatalf("Cctx favorDecodeSpeed: %v", err)
	}
	if _, err := cctx.CompressBlock(data, buf, WithFavorDecodeSpeed(0), WithFavorEncodeSpeed(true)); err != nil {
		t.Fatalf("Cctx switch to favorEncodeSpeed: %v", err)
	}
	if _, err := cctx.CompressBlock(data, buf, WithFavorEncodeSpeed(false), WithFavorDecodeSpeed(FavorDecodeSpeedDefault)); err != nil {
		t.Fatalf("Cctx switch back to favorDecodeSpeed: %v", err)
	}

	// Per-call speed option overrides an inherited opposite speed option.
	cctxFDS, err := NewCctx(WithFavorDecodeSpeed(FavorDecodeSpeedDefault))
	if err != nil {
		t.Fatalf("NewCctx(favorDecodeSpeed): %v", err)
	}
	defer cctxFDS.Close()
	if _, err := cctxFDS.CompressBlock(data, buf, WithFavorEncodeSpeed(true)); err != nil {
		t.Fatalf("Cctx override inherited favorDecodeSpeed with favorEncodeSpeed: %v", err)
	}
	if _, err := cctxFDS.CompressBlock(data, buf, WithFavorDecodeSpeed(25), WithFavorEncodeSpeed(true)); !errors.Is(err, ErrBadParam) {
		t.Fatalf("Cctx both speed flags in one call: got %v, want ErrBadParam", err)
	}

	cctxFES, err := NewCctx(WithFavorEncodeSpeed(true))
	if err != nil {
		t.Fatalf("NewCctx(favorEncodeSpeed): %v", err)
	}
	defer cctxFES.Close()
	if _, err := cctxFES.CompressBlock(data, buf, WithFavorDecodeSpeed(FavorDecodeSpeedDefault)); err != nil {
		t.Fatalf("Cctx override inherited favorEncodeSpeed with favorDecodeSpeed: %v", err)
	}
}
