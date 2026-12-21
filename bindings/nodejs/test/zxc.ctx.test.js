// SPDX-License-Identifier: BSD-3-Clause
/*
 * ZXC - High-performance lossless compression
 *
 * Copyright (c) Bertrand Lebonnois and contributors.
 *
 * Tests for the reusable Cctx / Dctx contexts.
 */

"use strict";

const zxc = require("../lib/index");

function samples(count = 64) {
  return Array.from({ length: count }, (_, i) =>
    Buffer.from(
      JSON.stringify({
        id: 1000 + i,
        user: `alice_${i}`,
        mail: `alice${i}@example.com`,
        role: "member",
      }),
    ),
  );
}

describe("Cctx / Dctx", () => {
  test("produce the same archive as the one-shot API", () => {
    const payload = Buffer.concat(samples());
    const cctx = new zxc.Cctx({ level: zxc.LEVEL_DEFAULT });
    const dctx = new zxc.Dctx();
    const archive = cctx.compress(payload);
    expect(archive.equals(zxc.compress(payload))).toBe(true);
    expect(dctx.decompress(archive).equals(payload)).toBe(true);
    cctx.close();
    dctx.close();
  });

  test("are reusable across payloads", () => {
    const payloads = samples(16);
    const cctx = new zxc.Cctx();
    const dctx = new zxc.Dctx();
    const archives = payloads.map((p) => cctx.compress(p));
    payloads.forEach((p, i) => {
      expect(dctx.decompress(archives[i]).equals(p)).toBe(true);
    });
    cctx.close();
    dctx.close();
  });

  test("honour the checksum option", () => {
    const payload = Buffer.concat(samples());
    const cctx = new zxc.Cctx({ checksum: true });
    const archive = cctx.compress(payload);
    expect(archive.equals(zxc.compress(payload, { checksum: true }))).toBe(
      true,
    );
    const dctx = new zxc.Dctx({ checksum: true });
    expect(dctx.decompress(archive).equals(payload)).toBe(true);
    cctx.close();
    dctx.close();
  });

  test("apply the dictionary to every call", () => {
    const set = samples();
    const dict = zxc.trainDict(set);
    const dictHuf = zxc.trainDictHuf(set, dict);
    const payload = set[7];

    const cctx = new zxc.Cctx({ dict, dictHuf });
    const first = cctx.compress(payload);
    const second = cctx.compress(payload);
    expect(first.equals(second)).toBe(true);
    expect(zxc.getDictId(first)).not.toBe(0);

    const dctx = new zxc.Dctx({ dict, dictHuf });
    expect(dctx.decompress(first).equals(payload)).toBe(true);

    // The archive binds the dictionary: decoding without it must fail.
    const plain = new zxc.Dctx();
    expect(() => plain.decompress(first)).toThrow();
    cctx.close();
    dctx.close();
    plain.close();
  });

  test("accept a Dictionary instance like the one-shot API", () => {
    const set = samples();
    const d = zxc.Dictionary.train(set);
    const payload = set[7];
    const cctx = new zxc.Cctx({ dict: d });
    const archive = cctx.compress(payload);
    expect(archive.equals(zxc.compress(payload, { dict: d }))).toBe(true);
    expect(zxc.getDictId(archive)).toBe(d.id);
    const dctx = new zxc.Dctx({ dict: d });
    expect(dctx.decompress(archive).equals(payload)).toBe(true);
    cctx.close();
    dctx.close();
  });

  test("compress an empty payload like the one-shot API", () => {
    const cctx = new zxc.Cctx();
    const dctx = new zxc.Dctx();
    const archive = cctx.compress(Buffer.alloc(0));
    expect(archive.equals(zxc.compress(Buffer.alloc(0)))).toBe(true);
    expect(dctx.decompress(archive).length).toBe(0);
    cctx.close();
    dctx.close();
  });

  test("check the table length even without a dictionary", () => {
    expect(() => new zxc.Cctx({ dictHuf: Buffer.alloc(3) })).toThrow();
    expect(() => new zxc.Dctx({ dictHuf: Buffer.alloc(3) })).toThrow();
  });

  test("reject a table that is not 128 bytes", () => {
    const dict = zxc.trainDict(samples());
    expect(() => new zxc.Cctx({ dict, dictHuf: Buffer.alloc(3) })).toThrow();
    expect(() => new zxc.Dctx({ dict, dictHuf: Buffer.alloc(3) })).toThrow();
  });

  test("refuse an out-of-range level at construction", () => {
    // Contexts set the level on the native context: no clamping, the setter
    // refuses and the constructor throws with the zxc error code.
    let err;
    try {
      new zxc.Cctx({ level: zxc.LEVEL_ULTRA + 1 });
    } catch (e) {
      err = e;
    }
    expect(err).toBeDefined();
    expect(err.code).toBe(zxc.ERROR_BAD_LEVEL);
    expect(err.message).toBe("ZXC_ERROR_BAD_LEVEL");
    // The one-shot API refuses too: no entry point clamps the level.
    const payload = Buffer.concat(samples());
    let oneShot;
    try {
      zxc.compress(payload, { level: zxc.LEVEL_ULTRA + 1 });
    } catch (e) {
      oneShot = e;
    }
    expect(oneShot).toBeDefined();
    expect(oneShot.code).toBe(zxc.ERROR_BAD_LEVEL);
    expect(() => zxc.compress(payload, { level: -1 })).toThrow();
    // 0 still selects the default level.
    expect(
      zxc
        .compress(payload, { level: 0 })
        .equals(zxc.compress(payload, { level: zxc.LEVEL_DEFAULT })),
    ).toBe(true);
  });

  test("refuse a non-integer level instead of coercing it", () => {
    const payload = Buffer.from("level coercion");
    const code = (fn) => {
      try {
        fn();
      } catch (e) {
        return e.code;
      }
      return undefined;
    };
    for (const level of [2 ** 32 + 5, 7.9, 0.5, NaN, Infinity, "3"]) {
      expect(code(() => zxc.compress(payload, { level }))).toBe(
        zxc.ERROR_BAD_LEVEL,
      );
      expect(code(() => new zxc.Cctx({ level }))).toBe(zxc.ERROR_BAD_LEVEL);
      expect(code(() => new zxc.CStream({ level }))).toBe(zxc.ERROR_BAD_LEVEL);
    }
    // null, like undefined, selects the default.
    expect(
      new zxc.Cctx({ level: null }).compress(payload).length,
    ).toBeGreaterThan(0);
  });

  test("refuse calls after close", () => {
    const payload = Buffer.concat(samples());
    const cctx = new zxc.Cctx();
    const archive = cctx.compress(payload);
    cctx.close();
    cctx.close(); // idempotent
    expect(() => cctx.compress(payload)).toThrow();

    const dctx = new zxc.Dctx();
    expect(dctx.decompress(archive).equals(payload)).toBe(true);
    dctx.close();
    expect(() => dctx.decompress(archive)).toThrow();
  });

  test("favorDecodeSpeed and favorEncodeSpeed options", () => {
    const payload = Buffer.from(
      "repetitive payload for speed bias testing 1234567890 ".repeat(320),
    );

    const c1 = zxc.compress(payload, {
      level: zxc.LEVEL_DEFAULT,
      favorDecodeSpeed: zxc.FAVOR_DECODE_SPEED_DEFAULT,
    });
    expect(zxc.decompress(c1).equals(payload)).toBe(true);

    const c2 = zxc.compress(payload, {
      level: zxc.LEVEL_DEFAULT,
      favorEncodeSpeed: true,
    });
    expect(zxc.decompress(c2).equals(payload)).toBe(true);

    // Mutually exclusive and out-of-range values fail with ERROR_BAD_PARAM.
    const code = (fn) => {
      try {
        fn();
      } catch (e) {
        return e.code;
      }
      return undefined;
    };
    expect(
      code(() =>
        zxc.compress(payload, { favorDecodeSpeed: 25, favorEncodeSpeed: true }),
      ),
    ).toBe(zxc.ERROR_BAD_PARAM);
    expect(
      code(() =>
        zxc.compress(payload, {
          favorDecodeSpeed: zxc.FAVOR_DECODE_SPEED_MAX + 1,
        }),
      ),
    ).toBe(zxc.ERROR_BAD_PARAM);

    const cctx = new zxc.Cctx({
      level: zxc.LEVEL_DEFAULT,
      favorDecodeSpeed: 25,
    });
    expect(zxc.decompress(cctx.compress(payload)).equals(payload)).toBe(true);
    cctx.close();

    expect(
      code(
        () =>
          new zxc.Cctx({
            level: zxc.LEVEL_DEFAULT,
            favorDecodeSpeed: 25,
            favorEncodeSpeed: true,
          }),
      ),
    ).toBe(zxc.ERROR_BAD_PARAM);

    const cs = new zxc.CStream({
      level: zxc.LEVEL_DEFAULT,
      favorEncodeSpeed: true,
    });
    const streamed = Buffer.concat([cs.compress(payload), cs.end()]);
    cs.close();
    expect(zxc.decompress(streamed).equals(payload)).toBe(true);

    expect(
      code(
        () =>
          new zxc.CStream({
            level: zxc.LEVEL_DEFAULT,
            favorDecodeSpeed: 25,
            favorEncodeSpeed: true,
          }),
      ),
    ).toBe(zxc.ERROR_BAD_PARAM);

    // createCompressStream forwards both speed options and validates them natively.
    expect(
      code(() =>
        zxc.createCompressStream({
          level: zxc.LEVEL_DEFAULT,
          favorDecodeSpeed: 25,
          favorEncodeSpeed: true,
        }),
      ),
    ).toBe(zxc.ERROR_BAD_PARAM);
    expect(
      code(() =>
        zxc.createCompressStream({
          level: zxc.LEVEL_DEFAULT,
          favorDecodeSpeed: zxc.FAVOR_DECODE_SPEED_MAX + 1,
        }),
      ),
    ).toBe(zxc.ERROR_BAD_PARAM);

    for (const opts of [
      { level: zxc.LEVEL_DEFAULT, favorDecodeSpeed: 25 },
      { level: zxc.LEVEL_DEFAULT, favorEncodeSpeed: true },
      {
        level: zxc.LEVEL_DEFAULT,
        favorDecodeSpeed: 0,
        favorEncodeSpeed: false,
      },
    ]) {
      const ts = zxc.createCompressStream(opts);
      const chunks = [];
      ts.on("data", (c) => chunks.push(c));
      ts.end(payload);
      const out = Buffer.concat(chunks);
      expect(zxc.decompress(out).equals(payload)).toBe(true);
    }
  });

  test("estimateCctxMemory", () => {
    expect(zxc.estimateCctxMemory(0, zxc.LEVEL_DEFAULT, 0)).toBe(0);
    expect(zxc.estimateCctxMemory(-1, zxc.LEVEL_DEFAULT, 0)).toBe(0);
    expect(zxc.estimateCctxMemory(4096, zxc.LEVEL_DEFAULT, -1)).toBe(0);
    expect(zxc.estimateCctxMemory(4096, zxc.LEVEL_DEFAULT, 1 << 16)).toBe(0);
    expect(zxc.estimateCctxMemory(4096, 8, 0)).toBe(0);
    expect(zxc.estimateCctxMemory(4096, 2 ** 32 + 3, 0)).toBe(0);
    expect(zxc.estimateCctxMemory(4096, -(2 ** 32) + 3, 0)).toBe(0);
    expect(zxc.estimateCctxMemory(0.5, zxc.LEVEL_DEFAULT, 0)).toBe(0);
    expect(zxc.estimateCctxMemory(4096, zxc.LEVEL_DEFAULT, -0.5)).toBe(0);
    expect(zxc.estimateCctxMemory(4096, zxc.LEVEL_DEFAULT, 0.5)).toBe(0);
    expect(zxc.estimateCctxMemory(2 ** 32 + 4096, zxc.LEVEL_DEFAULT, 0)).toBe(
      0,
    );
    expect(
      zxc.estimateCctxMemory(4096, zxc.LEVEL_DEFAULT, 2 ** 32 + 1024),
    ).toBe(0);

    const small = zxc.estimateCctxMemory(4096, zxc.LEVEL_DEFAULT, 0);
    const floor = zxc.estimateCctxMemory(512 * 1024, zxc.LEVEL_DEFAULT, 0);
    expect(small).toBeGreaterThan(0);
    expect(small).toBe(floor);
    expect(zxc.estimateCctxMemory(4096)).toBe(small);

    const withDict = zxc.estimateCctxMemory(4096, zxc.LEVEL_DEFAULT, 16384);
    expect(withDict).toBeGreaterThan(small + 16384);
  });
});
