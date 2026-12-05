# The simdutf binding

`std::text::simdutf`: simdutf's C API behind a facade with `std::text::utf8`'s names for `validate` and `count`, utf8's other names passed on, UTF-16, UTF-32 and base64; raw C names in `std::text::simdutf::raw`; opt-in, needing simdutf 9.5 or later through pkg-config.

## Decisions

User decisions (2026-12-04), accepting the plan's four proposals: the module is `std::text::simdutf`, in std, with the raw C names in `std::text::simdutf::raw`, and no core type or core module imports it; `make simdutf` builds the pinned v9.5.1 into `build/simdutf/`, and `SIMDUTF_REPO` names a local clone to build without the network; its tests live in their own project, `tests/simdutf/`, which `make test` reports with a `SKIP` line when pkg-config finds no simdutf; the Dockerfile builds simdutf into the image, so CI runs those tests. Also decided that day: simdutf stays an opt-in module, never the target files of `std::text::utf8`; the SIMD pass over tier 1 gives `std::text::utf8` Cove-native validation instead.

## Plan choices

Plan choices, not the user's and open to change (plan `std-simdutf`, 2026-12-04): `raw` holds both `import c` lines, the package and then `link "stdc++"` on a second line naming the same header, so `-lstdc++` follows `-lsimdutf`, which a static library needs, and the facade imports it, so the flags live in one file; the build is static with position-independent code, the library alone (no tests, tools, benchmarks or iconv), at tag v9.5.1 checked against commit `9392cd2a86fbf5639facf778f0da6888b19cb90b`; `tests/run.sh` probes `pkg-config --atleast-version=9.5 simdutf`, runs the project in debug and `--release` (it has no asserts, so no `-UNDEBUG` run, and neither run may skip a test), and otherwise prints `SKIP simdutf: <why>` and counts it in its last line, and `test_vscode.sh`'s doc-comment check leaves the binding's modules out on the same probe; the image builds simdutf in the `build` stage into `/usr/local`; failures are two new `STD` codes ([errors](errors.md)), not simdutf's error kinds; `from_utf16` and `from_utf32` return `(Utf8, Error)`, an empty `Utf8` at `out` on failure and no offset, so they make a `Utf8` from output valid by construction, beside `validate`, which [strings](strings.md) records as its only maker by user decision (this choice pending the user's review); `to_utf16` writes UTF-16LE through `convert_valid_utf8_to_utf16le`, with a `static_assert` that the target is little-endian; `from_utf32` needs `4 * n` bytes, as simdutf does not promise its length of UTF-32 as UTF-8 as a bound for invalid input; `from_base64` decodes loosely only (padding optional, ASCII whitespace skipped); the documents' examples of the binding are fragments, so their compile in `make test` needs no library.

## Known gaps

- A program that imports `std::text::simdutf` builds against whatever simdutf pkg-config finds: `import c … pkg` cannot state a version and `simdutf_c.h` has no C version macro, so an older simdutf than 9.5, whose output sizes and AArch64 base64 decoding the module's contracts do not hold for, goes unreported outside `make test`'s probe.
- A program whose own module names `link "stdc++"` before importing `std::text::simdutf` puts `-lstdc++` before `-lsimdutf`, since each library is linked once with importers first ([module search](module-search.md)), so a static `libsimdutf.a` fails to link with undefined C++ runtime symbols, which the linker names.
- No choice of UTF-16 byte order (UTF-16BE, a byte-order mark): `to_utf16` and `from_utf16` use the target's.
- No strict base64 (`SIMDUTF_LAST_CHUNK_STRICT`), no base64 with line breaks, and no streaming decoding; `raw` has them.
- No error offsets from conversions and base64; `raw`'s functions return them.
