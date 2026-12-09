# AGENTS.md

ZXC: lossless compressor for write-once, read-many data: a slow, thorough
encoder for a fast decoder. C17.

Follow `.github/CONTRIBUTING.md`: it applies to every change. This file adds
what an agent cannot infer from the code, mostly what a build or CI will punish.

## Commands
- `make test`         build (Release) and run ctest
- `make format-check` clang-format 22, as CI (`CLANG_FORMAT=clang-format-22`);
                      another version formats differently. `make format` to fix.
- `make lint`         ASCII-only .c/.h, integer suffixes U/ULL only
- `make man-check`    `src/cli/zxc.1` must match `src/cli/zxc.1.md`
- `make conformance` / `make golden`   decoder vectors / frozen encoder archives

## Rules
- Format v9 is frozen (`docs/FORMAT.md`). An encoder change may change the
  bytes produced, never the format: any v9 decoder must still read them.
- .c/.h are ASCII only (no non-ASCII punctuation, even in comments).
- Integer suffixes: U or ULL only.
- Commits carry `Signed-off-by` (`git commit -s`). Titles are
  `type(scope): summary` (`perf(encoder):`, `fix(cli):`): the changelog is
  grouped by them.
- New files: SPDX header as in CONTRIBUTING.md (License Headers); CI checks it.
- Comments: `//` outside Doxygen; say why, not what.
- `include/` is the public API; `abi-check` compares it to a baseline.
  Bindings (`bindings/go`, `nodejs`, `python`, `rust`, `wasm`) mirror it.

## Tests that fail on purpose
- `test_encoder_output_pinned` fails when encoder output changes. It prints the
  replacement lines; update them only if the change is intended.
- `make vectors` rewrites committed test data. Only after a deliberate format
  or encoder change; read the dump diff.

## Before a PR
- `make test`, then the same suite under ASan+UBSan:

      cmake -S . -B build/asan -DCMAKE_BUILD_TYPE=Debug \
        -DCMAKE_C_FLAGS="-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer" \
        -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"
      cmake --build build/asan -j && ctest --test-dir build/asan -j

- Performance claims: time A and B in the same process, alternating
  A B B A, 1 thread, no checksum; under 2 % is noise. Say which
  architectures were timed.
