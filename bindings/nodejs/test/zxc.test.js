// SPDX-License-Identifier: BSD-3-Clause
/*
 * ZXC - High-performance lossless compression
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 */

"use strict";

const zxc = require("../lib/index");

// =============================================================================
// Roundtrip tests
// =============================================================================

describe("compress/decompress roundtrip", () => {
  const testCases = [
    { name: "normal data", data: Buffer.from("hello world".repeat(10)) },
    { name: "single byte", data: Buffer.from("a") },
    { name: "empty buffer", data: Buffer.alloc(0) },
    { name: "large 10 MB", data: Buffer.alloc(10_000_000, 0x42) },
  ];

  for (const { name, data } of testCases) {
    test(`roundtrip: ${name}`, () => {
      for (let level = zxc.LEVEL_FASTEST; level <= zxc.LEVEL_ULTRA; level++) {
        const compressed = zxc.compress(data, { level });
        const size = zxc.getDecompressedSize(compressed);
        const decompressed = zxc.decompress(compressed, { size });

        expect(decompressed.length).toBe(data.length);
        expect(Buffer.compare(decompressed, data)).toBe(0);
      }
    });
  }

  test("roundtrip with auto-size detection", () => {
    const data = Buffer.from("auto size detection test".repeat(100));
    const compressed = zxc.compress(data);
    const decompressed = zxc.decompress(compressed);

    expect(decompressed.length).toBe(data.length);
    expect(Buffer.compare(decompressed, data)).toBe(0);
  });

  test("oversized size hint returns exactly the real payload", () => {
    // Regression: the full hint-sized buffer used to be returned, with an
    // uninitialized (allocUnsafe) tail past the real decompressed size.
    const data = Buffer.from("oversized hint test".repeat(50));
    const compressed = zxc.compress(data);
    const decompressed = zxc.decompress(compressed, {
      size: data.length + 4096,
    });

    expect(decompressed.length).toBe(data.length);
    expect(Buffer.compare(decompressed, data)).toBe(0);
  });

  test("concatenated archives decode as one", () => {
    // FORMAT.md, Concatenated Frames: frames back to back; the size query sums them.
    const a = Buffer.from("first frame ".repeat(50));
    const b = Buffer.from("second frame ".repeat(70));
    const joined = Buffer.concat([
      zxc.compress(a),
      zxc.compress(b, { checksum: true }),
    ]);
    expect(zxc.getDecompressedSize(joined)).toBe(a.length + b.length);
    const out = zxc.decompress(joined);
    expect(Buffer.compare(out, Buffer.concat([a, b]))).toBe(0);
  });
});

// =============================================================================
// getFrameInfo
// =============================================================================

describe("getFrameInfo", () => {
  for (const checksum of [false, true]) {
    test(`reads the header and footer (checksum ${checksum})`, () => {
      const data = Buffer.from("frame info ".repeat(500));
      const comp = zxc.compress(data, { checksum });
      const info = zxc.getFrameInfo(comp);
      expect(info.decompressedSize).toBe(data.length);
      expect(info.compressedSize).toBe(comp.length);
      expect(info.hasChecksum).toBe(checksum);
      expect(info.digest !== 0n).toBe(checksum);
      expect(info.hasSeekTable).toBe(false);
      expect(info.dictId).toBe(0);
      expect(info.blockSize).toBeGreaterThanOrEqual(4096);
    });
  }

  test("throws on an invalid frame", () => {
    const comp = zxc.compress(Buffer.from("x".repeat(100)));
    expect(() =>
      zxc.getFrameInfo(Buffer.concat([comp, Buffer.from([0])])),
    ).toThrow();
    expect(() => zxc.getFrameInfo("not a buffer")).toThrow(TypeError);
  });
});

// =============================================================================
// compressBound
// =============================================================================

describe("compressBound", () => {
  test("returns a value >= input size", () => {
    const bound = zxc.compressBound(1024);
    expect(bound).toBeGreaterThanOrEqual(1024);
  });

  test("returns 0-based bound for size 0", () => {
    const bound = zxc.compressBound(0);
    expect(bound).toBeGreaterThanOrEqual(0);
  });
});

// =============================================================================
// Corruption detection
// =============================================================================

describe("corruption detection", () => {
  test("detects corrupted data with checksum", () => {
    const data = Buffer.from("hello world".repeat(10));
    const compressed = zxc.compress(data, { checksum: true });

    // Flip the last byte of the block's checksum, before the 8-byte EOF block
    // and the footer (digest, then the sizes whose lengths the last byte gives).
    const corrupted = Buffer.from(compressed);
    const lens = compressed[compressed.length - 1];
    const footer = 8 + (lens & 7) + (lens >> 4) + 3;
    corrupted[corrupted.length - footer - 8 - 1] ^= 0x01;

    expect(() => {
      zxc.decompress(corrupted, { size: data.length, checksum: true });
    }).toThrow();
  });

  test("throws on truncated compressed input", () => {
    expect(() => {
      zxc.decompress(Buffer.from([0x01, 0x02, 0x03]), { size: 100 });
    }).toThrow();
  });
});

// =============================================================================
// Invalid input types
// =============================================================================

describe("invalid input handling", () => {
  test("compress rejects non-Buffer", () => {
    expect(() => zxc.compress("string")).toThrow(TypeError);
    expect(() => zxc.compress(123)).toThrow(TypeError);
    expect(() => zxc.compress(null)).toThrow(TypeError);
  });

  test("decompress rejects non-Buffer", () => {
    expect(() => zxc.decompress("string")).toThrow(TypeError);
    expect(() => zxc.decompress(123)).toThrow(TypeError);
  });

  test("getDecompressedSize rejects non-Buffer", () => {
    expect(() => zxc.getDecompressedSize("string")).toThrow(TypeError);
  });

  test("compressBound rejects non-number", () => {
    expect(() => zxc.compressBound("abc")).toThrow(TypeError);
  });
});

// =============================================================================
// Constants
// =============================================================================

describe("constants", () => {
  test("compression levels are defined", () => {
    expect(zxc.LEVEL_FASTEST).toBe(1);
    expect(zxc.LEVEL_FAST).toBe(2);
    expect(zxc.LEVEL_DEFAULT).toBe(3);
    expect(zxc.LEVEL_BALANCED).toBe(4);
    expect(zxc.LEVEL_COMPACT).toBe(5);
    expect(zxc.LEVEL_DENSITY).toBe(6);
    expect(zxc.LEVEL_ULTRA).toBe(7);
  });
});

// =============================================================================
// Error Handling
// =============================================================================

describe("error handling", () => {
  test("error constants are defined", () => {
    expect(zxc.ERROR_MEMORY).toBe(-1);
    expect(zxc.ERROR_DST_TOO_SMALL).toBe(-2);
    expect(zxc.ERROR_SRC_TOO_SMALL).toBe(-3);
    expect(zxc.ERROR_BAD_MAGIC).toBe(-4);
    expect(zxc.ERROR_BAD_VERSION).toBe(-5);
    expect(zxc.ERROR_BAD_HEADER).toBe(-6);
    expect(zxc.ERROR_BAD_CHECKSUM).toBe(-7);
    expect(zxc.ERROR_CORRUPT_DATA).toBe(-8);
    expect(zxc.ERROR_BAD_OFFSET).toBe(-9);
    expect(zxc.ERROR_OVERFLOW).toBe(-10);
    expect(zxc.ERROR_IO).toBe(-11);
    expect(zxc.ERROR_NULL_INPUT).toBe(-12);
    expect(zxc.ERROR_BAD_BLOCK_TYPE).toBe(-13);
    expect(zxc.ERROR_BAD_BLOCK_SIZE).toBe(-14);
    expect(zxc.ERROR_BAD_LEVEL).toBe(-18);
    expect(zxc.ERROR_DICT_UNSUPPORTED).toBe(-19);
    expect(zxc.ERROR_BAD_PARAM).toBe(-20);
    expect(zxc.errorName(zxc.ERROR_BAD_PARAM)).toBe("ZXC_ERROR_BAD_PARAM");
  });

  test("errorName works", () => {
    expect(zxc.errorName(zxc.ERROR_DST_TOO_SMALL)).toBe(
      "ZXC_ERROR_DST_TOO_SMALL",
    );
    expect(zxc.errorName(-999)).toBe("ZXC_UNKNOWN_ERROR");
  });

  test("thrown errors have code property", () => {
    try {
      zxc.decompress(Buffer.from([0x01, 0x02, 0x03]), { size: 100 });
      throw new Error("Should have thrown");
    } catch (err) {
      expect(err.code).toBe(zxc.ERROR_SRC_TOO_SMALL);
      expect(err.message).toBe("ZXC_ERROR_SRC_TOO_SMALL");
    }
  });

  test("detects bad magic with correct code", () => {
    try {
      // Provide enough bytes (16 for header) but fake magic
      const fakeHeader = Buffer.alloc(32);
      fakeHeader.write("FAKE", 0, "utf8");
      zxc.decompress(fakeHeader, { size: 100 });
      throw new Error("Should have thrown");
    } catch (err) {
      expect(err.code).toBe(zxc.ERROR_BAD_MAGIC);
    }
  });
});

// =============================================================================
// Push Streaming API (zxc.CStream / zxc.DStream)
// =============================================================================

function pstreamRoundtrip(data, { level, checksum } = {}) {
  const cs = new zxc.CStream({ level, checksum });
  const compressedChunks = [];
  // Feed in 17-byte slices to exercise the buffering/state machine.
  const step = Math.max(1, Math.min(17, data.length));
  for (let i = 0; i < data.length; i += step) {
    compressedChunks.push(cs.compress(data.subarray(i, i + step)));
  }
  compressedChunks.push(cs.end());
  cs.close();
  const compressed = Buffer.concat(compressedChunks);

  const ds = new zxc.DStream({ checksum });
  const outChunks = [];
  const dstep = Math.max(1, Math.min(31, compressed.length));
  for (let i = 0; i < compressed.length; i += dstep) {
    outChunks.push(ds.decompress(compressed.subarray(i, i + dstep)));
  }
  expect(ds.finished()).toBe(true);
  ds.close();
  return Buffer.concat(outChunks);
}

describe("pstream roundtrip", () => {
  test("small payload", () => {
    const data = Buffer.from(
      "Hello pstream! Round-trip through the Node.js push API.",
    );
    expect(pstreamRoundtrip(data).equals(data)).toBe(true);
  });

  test("with checksum", () => {
    const data = Buffer.alloc(32 * 1024);
    for (let i = 0; i < data.length; i++) data[i] = i % 251;
    expect(pstreamRoundtrip(data, { checksum: true }).equals(data)).toBe(true);
  });

  test("multi-block (>512 KB)", () => {
    const data = Buffer.alloc(1536 * 1024);
    for (let i = 0; i < data.length; i++) data[i] = (i * 7) % 256;
    expect(pstreamRoundtrip(data).equals(data)).toBe(true);
  });
});

describe("pstream options", () => {
  test("honour blockSize", () => {
    const data = Buffer.alloc(40 * 1024);
    for (let i = 0; i < data.length; i++) data[i] = (i * 13) % 256;
    const cs = new zxc.CStream({ blockSize: 4096 });
    expect(cs.inSize()).toBe(4096);
    const compressed = Buffer.concat([cs.compress(data), cs.end()]);
    cs.close();
    expect(zxc.getFrameInfo(compressed).blockSize).toBe(4096);
    expect(zxc.decompress(compressed).equals(data)).toBe(true);
  });

  test("refuse an invalid blockSize or level with the zxc code", () => {
    let err;
    try {
      new zxc.CStream({ blockSize: 5000 });
    } catch (e) {
      err = e;
    }
    expect(err).toBeDefined();
    expect(err.code).toBe(zxc.ERROR_BAD_BLOCK_SIZE);

    err = undefined;
    try {
      new zxc.CStream({ level: 99 });
    } catch (e) {
      err = e;
    }
    expect(err).toBeDefined();
    expect(err.code).toBe(zxc.ERROR_BAD_LEVEL);
  });
});

describe("pstream lifecycle", () => {
  test("size hints non-zero", () => {
    const cs = new zxc.CStream();
    expect(cs.inSize()).toBeGreaterThan(0);
    expect(cs.outSize()).toBeGreaterThan(0);
    cs.close();

    const ds = new zxc.DStream();
    expect(ds.inSize()).toBeGreaterThan(0);
    expect(ds.outSize()).toBeGreaterThan(0);
    expect(ds.finished()).toBe(false);
    ds.close();
  });

  test("use after close throws", () => {
    const cs = new zxc.CStream();
    cs.close();
    expect(() => cs.compress(Buffer.from("x"))).toThrow(/closed/);

    const ds = new zxc.DStream();
    ds.close();
    expect(() => ds.decompress(Buffer.from("x"))).toThrow(/closed/);
  });

  test("truncated stream not finished", () => {
    const cs = new zxc.CStream();
    const compressed = Buffer.concat([
      cs.compress(Buffer.from("hello ".repeat(1000))),
      cs.end(),
    ]);
    cs.close();

    const ds = new zxc.DStream();
    ds.decompress(compressed.subarray(0, compressed.length - 5));
    expect(ds.finished()).toBe(false);
    ds.close();
  });
});

describe("Package metadata", () => {
  const { execSync } = require("node:child_process");
  const { readFileSync } = require("node:fs");
  const { join } = require("node:path");
  const root = join(__dirname, "..");
  const manifest = (dir) =>
    JSON.parse(readFileSync(join(root, dir, "package.json"), "utf8"));

  test("the tarball carries a root LICENSE and the third-party notices", () => {
    const out = execSync("npm pack --dry-run --json --ignore-scripts=false", {
      cwd: root,
      encoding: "utf8",
      stdio: ["ignore", "pipe", "ignore"],
    });
    const json = JSON.parse(out.slice(out.indexOf("[")));
    const paths = json[0].files.map((f) => f.path);
    expect(paths).toContain("LICENSE");
    expect(paths).toContain("THIRD_PARTY_NOTICES");
  }, 60000);

  test("engines does not promise less than the build tool needs", () => {
    const semver = require("semver");
    const ours = manifest(".").engines.node;
    for (const dep of ["cmake-js", "node-addon-api"]) {
      const theirs = manifest(`node_modules/${dep}`).engines.node;
      expect(semver.subset(ours, theirs), `${dep}: ${theirs}`).toBe(true);
    }
  });
});
