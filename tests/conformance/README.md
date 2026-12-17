# ZXC Decoder Conformance Suite

Reference test vectors for validating any ZXC decoder implementation.

## Contents

```
v9/                 Corpus for format version 9 (FORMAT_VERSION declares it)
  valid/            18 *.zxc archives, *.expected outputs, *.zxd dictionaries
  invalid/          40 *.zxc archives that must be rejected
  vectors.sha256    Byte-stability manifest
valid_cases.h       Recipe for each valid vector; gen_valid.c rebuilds them
invalid_cases.h     Recipe for the 34 generated invalid ones; gen_invalid.c likewise
```

Vectors are frozen **per format version** and never regenerated once that version ships.
A decoder for version N must pass every corpus from `v9/` to `vN/` ([FORMAT.md, Compatibility Rules](../../docs/FORMAT.md#compatibility-rules)).

## Validating a decoder

For each `valid/*.zxc`: decompress it and compare byte-for-byte against the
matching `.expected`. Any mismatch is a decoder bug. The four `dict_*` vectors
need their dictionary supplied — the `.zxd` in the same directory whose
`dict_id` matches the archive header.

For each `invalid/*.zxc`: your decoder **must** reject it. Accepting a malformed
file is a decoder bug. Two need more than a sequential decode and can be skipped
if you do not implement the feature:

- `sek_forged_entry` — the seek table is advisory metadata a sequential decode
  never reads, so only a seekable reader rejects this one.
- `dict_id_mismatch` — offer `valid/dict_http.zxd` to reach the binding check;
  with no dictionary a decoder stops earlier, which is `dict_required`'s case.

```sh
cd tests/conformance/v9      # from the repository root, or wherever you
                             # unpacked the corpus; pick the version you decode
[ -d valid ] || { echo "no corpus here"; exit 1; }

out=$(mktemp); trap 'rm -f "$out"' EXIT
pass=0; fail=0
for f in valid/*.zxc; do
    # dict_* need their .zxd passed; drop this line once yours can.
    case "$f" in *dict_*) continue;; esac
    : > "$out"   # a stale output from the previous file would compare equal
    if your-decoder "$f" "$out" && cmp -s "$out" "${f%.zxc}.expected"
    then pass=$((pass + 1))
    else echo "FAIL: $f"; fail=$((fail + 1)); fi
done
for f in invalid/*.zxc; do
    case "$f" in *sek_forged_entry*|*dict_id_mismatch*) continue;; esac
    if your-decoder "$f" /dev/null 2>/dev/null; then
        echo "FAIL (should reject): $f"; fail=$((fail + 1))
    else pass=$((pass + 1)); fi
done
echo "Passed: $pass  Failed: $fail"
```

## Coverage

18 valid vectors, one per decoder-visible trait — a decoder never sees the
compression level, only the block type and the encodings it selects:

| Vector               | What it alone covers                                    |
|----------------------|---------------------------------------------------------|
| `empty`              | No data block: EOF only, `src_size = 0`                 |
| `all_256_values`     | RAW block; all 256 byte values                          |
| `all_zeros_4k`       | Offset-1 overlap run (long match at minimum distance)   |
| `max_offset_128k`    | Maximum back-reference distance; SPL `enc_off=0`        |
| `text_64k_level1`    | The PAK block type                                      |
| `spl_rle_4k`         | RLE literals, `enc_lit=1`                               |
| `spl_pivco_wide_l7`  | PivCo literals, `enc_lit=2`                             |
| `spl_tok_huffman_l7` | Huffman-coded token section, `enc_tok=2`                |
| `random_4k_checksum` | Checksums on their own, clear of the dictionary path    |
| `multiblock_checksum`| Checksums past block 0, where the seed is the block index |
| `multiblock_mixed`   | 16 data blocks; the 4 KB minimum chunk size             |
| `text_64k_bs2m`      | The 2 MB maximum chunk size                             |
| `seekable_4blocks`   | Seek table with several entries                         |
| `seekable_2groups`   | 66 blocks: the only table with a second group           |
| `dict_http`          | Dictionary **without** a shared Huffman table           |
| `dict_no_checksum`   | Same input and dictionary, checksums off                |
| `dict_seekable_l7`   | Dictionary **with** one (`enc_lit=3`), plus seek + checksum |
| `dict_id_zero`       | Dictionary whose ID is 0: only the header flag requires it |

All four literal encodings (`enc_lit` 0 to 3) and both token encodings
(`enc_tok` 0 and 2) are exercised.

40 invalid vectors, covering every row of the error table in [FORMAT.md, Error Classes](../../docs/FORMAT.md#error-classes),
each a well-formed archive with exactly one defect (except the six
malformed-preamble cases, which never reach version-dependent parsing).

`valid_cases.h` is the source of truth for what each vector is and why; keep it
in step when adding one.

## Byte stability

`v<N>/vectors.sha256` freezes a corpus: the archives, the `.expected` outputs
and the `.zxd` dictionaries — an `.expected` moved silently would move the
reference every external decoder is measured against. The
[`Test Vector Stability`](../.github/workflows/vector-stability.yml)
CI job fails on any changed byte, and checks the file set matches the manifest.

Refresh it whenever the corpus changes on purpose:

```sh
sha256sum tests/conformance/v9/valid/*.zxc tests/conformance/v9/valid/*.expected \
          tests/conformance/v9/valid/*.zxd tests/conformance/v9/invalid/*.zxc \
  | sort -k2 > tests/conformance/v9/vectors.sha256
```

## Regenerating

`test_conformance` replays the recipes on each run.

- **Valid vectors**: the recipe's output must decode to the `.expected` and carry
  the committed file header (block size, checksum, dictionary, seek table). Its
  bytes may differ: an encoder improvement shows as a `NOTE` and passes, since
  the vectors stay frozen. The level leaves no mark in the header, so it is not
  checked.
- **Invalid vectors**: compared byte for byte. The six malformed-preamble cases
  are static files with no recipe; only the manifest guards them.

The generators below are for a new corpus, before its version ships.

```sh
cmake --build build --target zxc_valid_gen zxc_invalid_gen
./build/zxc_valid_gen   tests/conformance/v9/valid
./build/zxc_invalid_gen tests/conformance/v9/invalid
```

The `.expected` plaintexts and the `.zxd` dictionaries are inputs, never
rewritten. After a format bump a new corpus goes in `tests/conformance/v<N>/`, beside
the older ones, which stay (from `v9/` on). Create it and copy in the previous corpus's
inputs: the `.expected` and `.zxd` files of `valid/`, and the `invalid/` vectors that
`INVALID_EXPECT` does not mark `generated`. Then generate into it and write its
`FORMAT_VERSION` and manifest.
