# std::text::simdutf, the simdutf binding — Implementation Plan

## Overview

Add `std::text::simdutf`, the tier 1 accelerator of [ROADMAP.md:35](ROADMAP.md#L35): a facade over simdutf's C API (`simdutf_c.h`, simdutf 8.0 or later) with faster UTF-8 validation and counting under the same names and signatures as [std::text::utf8](lib/std/text/utf8.cove#L71), UTF-8 to and from UTF-16 and UTF-32, and base64. It is the first binding in std, so it also sets the facade style for bindings (ROADMAP Principle 3), after [std::io](lib/std/io.cove#L10). Nothing else in std imports it.

The work touches: two new std modules (`lib/std/text/simdutf.cove`, the facade, and `lib/std/text/simdutf/raw.cove`, which only imports the header); two new codes in [std::error](lib/std/error.cove#L30); a `make simdutf` target that builds a pinned simdutf into `build/simdutf/`; a test project `tests/simdutf/` that `tests/run.sh` runs when pkg-config finds simdutf and reports as skipped otherwise; the doc-comment check of [test_vscode.sh:1463](tests/project/test_vscode.sh#L1463); the Dockerfile; and the documents.

**Budget (hard):** 120 lines of code (non-blank lines that are not only a comment, brace-only lines included) in `lib/std`, the Makefile, the Dockerfile, `tests/run.sh` and `tests/project/test_vscode.sh`; 300 lines in all with doc comments and blank lines. Tests under `tests/simdutf/` and `tests/std/` and the documents are outside the budget. The estimate: facade 57, raw module 3, `std::error` 4, Makefile 20, `tests/run.sh` 21, `test_vscode.sh` 3, Dockerfile 3, 111 in all.

**For the user's decision** (planner's proposals, also listed in the report): where the module lives (Decision 1), how the library is built and found (Decision 4), what `make test` does without it (Decision 5), and what the container image holds (Decision 6).

---

## Architecture Decisions

### 1. The module is `std::text::simdutf`, in std (proposal)

The facade is `lib/std/text/simdutf.cove`, module `std::text::simdutf`, beside `std::text::utf8`, which it accelerates. No core type or core module imports it: `Str`, `String`, `Utf8` and `std::text::utf8` stay portable, and a program that never imports `std::text::simdutf` never needs simdutf.[^location]

### 2. The facade follows std::io, and passes on utf8's other names

The precedent is [lib/std/io.cove:10-13](lib/std/io.cove#L10): a list import of what the API needs, an export list of what importers get, `Error` passed on, every thin function `inline` (spec 7.5), and a doc comment per declaration that states the C call and the cost.

The facade also passes on, unchanged, the names of `std::text::utf8` it does not accelerate: `Utf8`, `REPLACEMENT`, `decode`, `encode` and `uint32_t`. So the ROADMAP's "a program picks it by changing one import" holds literally:

| Before | After | What changes |
| --- | --- | --- |
| `import std::text::utf8;` | `import std::text::simdutf as utf8;` | `utf8::validate` and `utf8::count` run simdutf; `utf8::decode`, `utf8::encode`, `utf8::REPLACEMENT` and `utf8::Utf8` are the same declarations as before |
| `import std::text::utf8 { validate, Utf8 };` | `import std::text::simdutf { validate, Utf8 };` | `validate` runs simdutf; `Utf8` is the same type |

`Utf8` is the same type, not a copy, so a `Utf8` made by either module passes to the other.

### 3. Raw C names through `std::text::simdutf::raw`

`lib/std/text/simdutf/raw.cove` holds only the two `import c` lines and `export c "simdutf_c.h";`, as Principle 3 asks ("the raw C names stay reachable through a module that only imports the header"). The facade imports it, so the package and the link flags come from one place.[^raw-module]

The two `import c` lines are:

```cove
import c "simdutf_c.h" pkg "simdutf";
import c "simdutf_c.h" link "stdc++";
```

The second line puts `-lstdc++` after the package's `-lsimdutf`. A static `libsimdutf.a` is C++ and needs the C++ runtime after it on the link line; a shared one already depends on it, so the extra `-lstdc++` costs nothing there.[^stdcxx-order]

### 4. `make simdutf` builds a pinned simdutf into `build/simdutf/` (proposal)

A Makefile target, after the `make docs` precedent ([Makefile:28-33](Makefile#L28) and [Makefile:119-131](Makefile#L119): a stamp file under `build/`, and `make test` using the result only when the stamp exists, [Makefile:102](Makefile#L102)):

- `make simdutf` clones simdutf at tag `v9.5.1`, checks that the tag is commit `9392cd2a86fbf5639facf778f0da6888b19cb90b`, and builds and installs a static library with position-independent code into `SIMDUTF_PREFIX`, default `build/simdutf`.[^static-build]
- `SIMDUTF_REPO` names the repository, default `https://github.com/simdutf/simdutf.git`. A local clone serves without the network: `make simdutf SIMDUTF_REPO=/home/jika/cpp/external_repos/simdutf`.
- `make test` puts `build/simdutf/lib/pkgconfig` first on `PKG_CONFIG_PATH` when the stamp exists, as it sets `MKDOCS` when `make docs` has run.
- A user outside the repo installs any simdutf 8.0 or later that pkg-config finds, static or shared; `docs/build.md` says so and gives the cmake lines.

### 5. The binding's tests are a project of their own, run or reported as skipped (proposal)

The tests live in `tests/simdutf/` (a `cove.project` and `source/simdutf_test.cove`), not in `tests/std/source/`.[^separate-project] `tests/run.sh` runs them with `cove test` in debug and in `--release` when `pkg-config --atleast-version=8.0 simdutf` succeeds. When it fails, `run.sh` prints one line and counts it:

```text
SKIP simdutf: pkg-config finds no simdutf 8.0 or later, so std::text::simdutf is not tested; 'make simdutf' builds it (docs/build.md)
```

and the last line becomes `<n> passed, <m> failed, <k> skipped`. A skip never fails the run.[^skip-line]

The same absence must not break the doc-comment check, which imports every std module ([test_vscode.sh:1460-1475](tests/project/test_vscode.sh#L1460)): it leaves out `std::text::simdutf` and `std::text::simdutf::raw` when `pkg-config --atleast-version=8.0 simdutf` fails, the probe `run.sh` uses. The `SKIP` line above already tells the developer that the binding went unchecked in that run.

The documents' examples of the binding are fragments (no `// <path>.cove` first line), so `make test`'s compile of whole-file blocks does not need the library.[^fragments]

### 6. The container image holds simdutf (proposal)

The Dockerfile's `build` stage runs `make simdutf SIMDUTF_PREFIX=/usr/local DESTDIR=/out`, so the static library, its headers and `simdutf.pc` reach `/usr/local` of the published `cove` image, and the `test` stage runs the binding's tests. `cmake`, `git` and `ca-certificates` join the build stage's packages; the runtime image gains no package, since `clang-20` already depends on `libstdc++-13-dev`.[^docker-image]

### 7. Two new std error codes, shared with a future portable base64

The facade's failures are two new codes in `STD` ([error.cove:30-34](lib/std/error.cove#L30)): `INVALID_ENCODING = 4` (`"invalid encoding"`), for UTF-16 or UTF-32 input that is not well formed, and `INVALID_BASE64 = 5` (`"invalid base64"`), for base64 input that does not decode. `error::message` gives their text from its table. simdutf's finer error kinds (`SURROGATE`, `TOO_LARGE`, `INVALID_BASE64_CHARACTER`, …) are not passed on.[^std-codes]

### 8. Conversions from UTF-16 and UTF-32 return a `Utf8`

`from_utf16` and `from_utf32` return `(Utf8, Error)`: their output is well-formed UTF-8, so the caller gets the checked type without a second pass. On failure the `Utf8` is empty and points at `out` (its `data` is never null, as `Str` requires), and the `Error` is `INVALID_ENCODING`; the offset of the bad unit is not returned, as the error convention's "other values are zero" asks.[^utf8-result]

### 9. UTF-16 is in the target's byte order, checked at compile time

`to_utf16` calls `simdutf_convert_valid_utf8_to_utf16le`, since the C API has no native-order version of the conversion of valid input. The facade asserts `__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__` with `static_assert`, so the `uint16_t` values are code units on every target that builds, and a big-endian target fails to compile with the assert's text instead of writing swapped units.[^le-only]

### 10. Output sizes come from simdutf's length functions, except UTF-32 to UTF-8

Every function that writes to `out` has a length function that gives the room it needs, and each such length is a safe bound even for invalid input (simdutf documents this for `utf8_length_from_utf16`, `utf16_length_from_utf8` and `maximal_binary_length_from_base64`). `from_utf32` has none: simdutf's `utf8_length_from_utf32` is not a bound for invalid input, so `from_utf32` needs room for `4 * n` bytes, which no UTF-32 input can exceed.[^utf32-room]

---

## Public API

```cove
// lib/std/text/simdutf/raw.cove: simdutf's C names, for code that needs the raw API.
import c "simdutf_c.h" pkg "simdutf";
import c "simdutf_c.h" link "stdc++";
export c "simdutf_c.h";
```

```cove
// lib/std/text/simdutf.cove
import std::libc::stdint { uint16_t, uint32_t };
import std::string { Str };
import std::error { Error };
import std::text::utf8 { Utf8, REPLACEMENT, decode, encode };
import std::text::simdutf::raw;
export { Utf8, REPLACEMENT, decode, encode, uint16_t, uint32_t, Error };

static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "std::text::simdutf's to_utf16 writes UTF-16LE");

/** A base64 alphabet and padding, as simdutf's options. */
enum Base64 {
    BASE64 = SIMDUTF_BASE64_DEFAULT,                         // RFC 4648 section 4: `+` and `/`, padded with `=`
    BASE64_URL = SIMDUTF_BASE64_URL,                         // RFC 4648 section 5: `-` and `_`, not padded
    BASE64_NO_PADDING = SIMDUTF_BASE64_DEFAULT_NO_PADDING,   // `+` and `/`, not padded
    BASE64_URL_PADDED = SIMDUTF_BASE64_URL_WITH_PADDING,     // `-` and `_`, padded with `=`
}

// The same signatures as std::text::utf8's.
inline (Utf8, bool) validate(Str s);       // simdutf_validate_utf8_with_errors
inline size_t count(Utf8 text);            // simdutf_count_utf8

// UTF-8 to UTF-16 and UTF-32.
inline size_t to_utf16_length(Utf8 text);                  // simdutf_utf16_length_from_utf8
inline size_t to_utf16(Utf8 text, uint16_t *out);          // simdutf_convert_valid_utf8_to_utf16le
inline size_t to_utf32(Utf8 text, uint32_t *out);          // simdutf_convert_valid_utf8_to_utf32; room: count(text)

// UTF-16 and UTF-32 to UTF-8.
inline size_t from_utf16_length(const uint16_t *units, size_t n);                  // simdutf_utf8_length_from_utf16
inline (Utf8, Error) from_utf16(const uint16_t *units, size_t n, char *out);       // simdutf_convert_utf16_to_utf8_with_errors
inline (Utf8, Error) from_utf32(const uint32_t *units, size_t n, char *out);       // simdutf_convert_utf32_to_utf8_with_errors; room: 4 * n

// Base64.
inline size_t to_base64_length(size_t n, Base64 alphabet);              // simdutf_base64_length_from_binary
inline size_t to_base64(Str data, char *out, Base64 alphabet);          // simdutf_binary_to_base64
inline size_t from_base64_length(Str text);                             // simdutf_maximal_binary_length_from_base64
inline (size_t, Error) from_base64(Str text, char *out, Base64 alphabet);   // simdutf_base64_to_binary, loose
```

`std::error` gains, in its `STD` codes:

```cove
    INVALID_ENCODING = 4,    // UTF-16 or UTF-32 input that is not well formed
    INVALID_BASE64 = 5,      // base64 input that does not decode
```

---

## Implementation

The three shapes of body; every other function is one `return` of its C call.

```cove
inline (Utf8, bool) validate(Str s) {
    simdutf_result r = simdutf_validate_utf8_with_errors(s.data, s.len);

    // On failure r.count is the offset of the first invalid byte, as utf8::validate's prefix length.
    return (Utf8){ .bytes = { s.data, r.count } }, r.error == SIMDUTF_ERROR_SUCCESS;
}

inline (Utf8, Error) from_utf16(const uint16_t *units, size_t n, char *out) {
    simdutf_result r = simdutf_convert_utf16_to_utf8_with_errors(units, n, out);

    if (r.error != SIMDUTF_ERROR_SUCCESS) {
        return (Utf8){ .bytes = { out, 0 } }, (Error){ error::INVALID_ENCODING, error::STD };
    }

    return (Utf8){ .bytes = { out, r.count } }, (Error){};
}

inline (size_t, Error) from_base64(Str text, char *out, Base64 alphabet) {
    simdutf_result r = simdutf_base64_to_binary(text.data, text.len, out, (simdutf_base64_options)alphabet,
                                                SIMDUTF_LAST_CHUNK_LOOSE);

    if (r.error != SIMDUTF_ERROR_SUCCESS) {
        return 0, (Error){ error::INVALID_BASE64, error::STD };
    }

    return r.count, (Error){};
}
```

- `from_utf32` has `from_utf16`'s shape with `simdutf_convert_utf32_to_utf8_with_errors`.
- A `Base64` argument goes to simdutf with an explicit cast to `simdutf_base64_options`, in `to_base64_length`, `to_base64` and `from_base64`, since C warns about an implicit conversion between two enum types and std's tests build with `-Werror`.
- `uint16_t *` and `uint32_t *` pass to the header's `char16_t *` and `char32_t *` unchanged: glibc's `uchar.h` defines those as `uint_least16_t` and `uint_least32_t`, the same types.
- `error::INVALID_ENCODING` and `error::STD` need no import beyond `import std::error { Error };`: a list import binds the module name too, as `std::io` uses `error::from_errno()`.

---

## Ordered Implementation Steps

1. **`lib/std/error.cove`**: add `INVALID_ENCODING = 4` and `INVALID_BASE64 = 5`, each with its end-of-line comment, after `UNKNOWN = 3` ([error.cove:33](lib/std/error.cove#L33)), and their texts `"invalid encoding"` and `"invalid base64"` to `std_messages` after `[UNKNOWN]` ([error.cove:54](lib/std/error.cove#L54)).
   In **`tests/std/source/error_test.cove`**: add both texts to `messages_of_std_codes` ([line 81](tests/std/source/error_test.cove#L81)), and change the code-4 row of `codes_outside_the_table_get_the_generic_text` ([line 90](tests/std/source/error_test.cove#L90)) to code 6, `"error 6 in domain 2"`.
   Check: `cd tests/std && ../../build/debug_checked/cove test --filter error_test` passes.

2. **`Makefile`**: after the `MKDOCS` block ([Makefile:28-33](Makefile#L28)), add the variables, each with a comment saying what it is and why:

   ```make
   SIMDUTF_VERSION := v9.5.1
   SIMDUTF_COMMIT  := 9392cd2a86fbf5639facf778f0da6888b19cb90b
   SIMDUTF_REPO    ?= https://github.com/simdutf/simdutf.git
   SIMDUTF_PREFIX  ?= $(abspath $(ROOT_BUILDDIR)/simdutf)
   SIMDUTF_WORK    := $(ROOT_BUILDDIR)/simdutf-build
   SIMDUTF_STAMP   := $(SIMDUTF_WORK)/installed
   ```

   Add the target after `docs-serve` ([Makefile:130-131](Makefile#L130)), with a comment like the docs targets':

   ```make
   $(SIMDUTF_STAMP):
   	rm -rf $(SIMDUTF_WORK)
   	git -c advice.detachedHead=false clone --quiet --depth 1 --branch $(SIMDUTF_VERSION) $(SIMDUTF_REPO) $(SIMDUTF_WORK)/src
   	test "$$(git -C $(SIMDUTF_WORK)/src rev-parse HEAD)" = $(SIMDUTF_COMMIT)
   	cmake -S $(SIMDUTF_WORK)/src -B $(SIMDUTF_WORK)/obj -DCMAKE_BUILD_TYPE=Release \
   		-DCMAKE_INSTALL_PREFIX=$(SIMDUTF_PREFIX) -DCMAKE_INSTALL_LIBDIR=lib -DBUILD_SHARED_LIBS=OFF \
   		-DCMAKE_POSITION_INDEPENDENT_CODE=ON -DSIMDUTF_TESTS=OFF -DSIMDUTF_TOOLS=OFF \
   		-DSIMDUTF_BENCHMARKS=OFF -DSIMDUTF_ICONV=OFF
   	cmake --build $(SIMDUTF_WORK)/obj -j"$$(nproc)"
   	DESTDIR=$(DESTDIR) cmake --install $(SIMDUTF_WORK)/obj
   	touch $@

   simdutf: $(SIMDUTF_STAMP)
   ```

   Change the `test` recipe ([Makefile:102](Makefile#L102)) to also set `PKG_CONFIG_PATH=$(if $(wildcard $(SIMDUTF_STAMP)),$(SIMDUTF_PREFIX)/lib/pkgconfig$${PKG_CONFIG_PATH:+:$$PKG_CONFIG_PATH},$$PKG_CONFIG_PATH)` before `./tests/run.sh`. Add `simdutf` to `.PHONY` ([Makefile:143](Makefile#L143)).
   Check: `make simdutf SIMDUTF_REPO=/home/jika/cpp/external_repos/simdutf`, then `PKG_CONFIG_PATH=$PWD/build/simdutf/lib/pkgconfig pkg-config --modversion simdutf` prints `9.5.1`, and `build/simdutf/lib/libsimdutf.a` exists. A clone of a local path warns that `--depth` is ignored; that is expected.

3. **`lib/std/text/simdutf/raw.cove`** (new): the license header, a `//` module comment (what it is: simdutf's C names and link flags; why the second line), then the three lines of Public API.

4. **`lib/std/text/simdutf.cove`** (new): the license header; a `//` module comment after [utf8.cove:5-7](lib/std/text/utf8.cove#L5) (what the module is, the reference page `docs/std/text.md`, that it needs simdutf 8.0 or later through pkg-config, that its functions are `inline`); the imports, export list and `static_assert` of Public API; `enum Base64`; then the functions in Public API's order, bodies as in Implementation. Every declaration gets a `/** … */` doc comment (enumerators an end-of-line `//`), written as [docs/std/README.md](docs/std/README.md) asks: what it does, the C call, the room `out` needs, the failure values, the cost.
   Check: with `PKG_CONFIG_PATH=$PWD/build/simdutf/lib/pkgconfig`, a one-file program that imports the module and calls `simdutf::count` builds with `cove build -Werror`.

5. **`tests/simdutf/cove.project`** (new): a comment line like [tests/std/cove.project](tests/std/cove.project) (`# std::text::simdutf's tests, which make test runs with cove test when pkg-config finds simdutf (CLAUDE.md).`), then `[project]` and `name = "simdutf-tests"`.
   **`tests/simdutf/source/simdutf_test.cove`** (new): license header, then the tests of Expected Behaviour, importing `std::text::simdutf`, `std::text::utf8` (for the comparisons), `std::string { Str }`, `std::error` and `std::test`. Write the tables in the style of [utf8_test.cove:37-52](tests/std/source/text/utf8_test.cove#L37).
   Check: `cd tests/simdutf && PKG_CONFIG_PATH=$PWD/../../build/simdutf/lib/pkgconfig ../../build/debug_checked/cove test -Werror` passes, and again with `--release`.

6. **`tests/run.sh`**:
   - Header comment ([lines 6-20](tests/run.sh#L6)): add `tests/simdutf/  std::text::simdutf's tests; cove test in debug and release, when pkg-config finds simdutf 8.0 or later, else a SKIP line`.
   - Add `skip=0` after `fail=0` ([line 37](tests/run.sh#L37)) and, after `report_failure` ([lines 50-54](tests/run.sh#L50)), `report_skip`, which counts and prints `SKIP <name>: <reason>`.
   - After the `tests/std` loop, which ends at [line 163](tests/run.sh#L163), add a block with a comment saying why the tests are a project of their own: if `pkg-config --atleast-version=8.0 simdutf 2>/dev/null`, copy `tests/simdutf` to `$TMP/simdutf` and run `"$COVE" test $options -Werror "${STRICT_C[@]}"` there for `options` in `""` and `"--release"`, passing when the last line matches `^[1-9][0-9]* passed, 0 failed, 0 skipped$`, named `simdutf debug` and `simdutf --release`; else `report_skip simdutf` with the reason of Decision 5.
   - Last line ([line 284](tests/run.sh#L284)): `echo "$pass passed, $fail failed, $skip skipped"`.
   Check: `env -u PKG_CONFIG_PATH bash tests/run.sh build/debug_checked/cove 2>&1 | grep -E '^SKIP|skipped$'` prints the SKIP line and `… 1 skipped`.

7. **`tests/project/test_vscode.sh`**: before `stdModules` ([line 1463](tests/project/test_vscode.sh#L1463)), compute `const simdutf = childProcess.spawnSync('pkg-config', ['--atleast-version=8.0', 'simdutf']).status === 0;` and add `.filter(m => simdutf || !m.startsWith('std::text::simdutf'))` to the chain, with a `//` comment: a program that imports them needs the library, and `run.sh` reports its absence.
   Check: `grep -n "std::text::simdutf" tests/project/test_vscode.sh` shows the filter.

8. **`Dockerfile`**: add `cmake git ca-certificates` to the build stage's packages ([line 18](Dockerfile#L18)); extend the `RUN make …` line ([line 26](Dockerfile#L26)) with `&& make simdutf SIMDUTF_PREFIX=/usr/local DESTDIR=/out`; update the comment above the runtime stage to say the image holds simdutf's static library for `std::text::simdutf`.
   Check: `docker build --target test .` (where Docker is available) ends without a `SKIP simdutf` line; else read the diff.

9. **Documents**, as Documentation Impact lists, and **`.agents/ssot/std-simdutf.md`** (new) with its line in `.agents/ssot/README.md` after the `std::io` line ([README.md:34](.agents/ssot/README.md#L34)), and a sentence in `.agents/ssot/errors.md`.
   Check: `make docs` (if the venv exists) passes `--strict`; `grep -rn 'std::text::simdutf' README.md docs ROADMAP.md CLAUDE.md` lists each document of Documentation Impact.

10. **Verification** as below.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/text/simdutf.cove` |
| Create | `lib/std/text/simdutf/raw.cove` |
| Create | `tests/simdutf/cove.project` |
| Create | `tests/simdutf/source/simdutf_test.cove` |
| Create | `.agents/ssot/std-simdutf.md` |
| Modify | `lib/std/error.cove` |
| Modify | `tests/std/source/error_test.cove` |
| Modify | `Makefile` |
| Modify | `tests/run.sh` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `Dockerfile` |
| Modify | `docs/std/text.md` |
| Modify | `docs/std/error.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/build.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/from-c.md` |
| Modify | `README.md` |
| Modify | `ROADMAP.md` |
| Modify | `CLAUDE.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/errors.md` |

---

## Expected Behaviour

All in `tests/simdutf/source/simdutf_test.cove` (unit-testable with `cove test`) unless marked otherwise. `simdutf::` is the facade, `utf8::` the portable module.

**Validation and counting match `std::text::utf8`** (test `validate_matches_portable`). For each row, `simdutf::validate` and `utf8::validate` give the same `bool` and the same `len`; when valid, `simdutf::count` equals `utf8::count`.

| Input | ok | len | count |
| --- | --- | --- | --- |
| `"h\xC3\xA9llo \xE2\x82\xAC"` | true | 10 | 7 |
| `"ab\xC0\xAF"` (overlong) | false | 2 | — |
| `"ok\xE2\x82"` (truncated at the end) | false | 2 | — |
| `"x\xED\xA0\x80"` (surrogate) | false | 1 | — |
| `"\xF4\x90\x80\x80"` (above U+10FFFF) | false | 0 | — |
| `"ab\x80"` (stray continuation byte) | false | 2 | — |
| `"\xE2\x82\x41z"` (bad third byte) | false | 0 | — |
| `""` | true | 0 | 0 |
| 100 × `a` | true | 100 | 100 |
| 70 × `a`, then `"\xC0\xAF"`, then 30 × `a` | false | 70 | — |
| 63 × `a`, then `"\xE2\x82"` | false | 63 | — |

The rows of [utf8_test.cove:13-27](tests/std/source/text/utf8_test.cove#L13) join this table, compared the same way. The long rows reach simdutf's vector paths, which short ones do not. If any row differs between the modules, stop and report it: the overlap's contract is broken, and the test must not be bent to fit.

**The passed-on names are utf8's** (test `passes_on_utf8_names`): `simdutf::decode("\xC3\xA9")` is `(0xE9, 2)`; `simdutf::encode(0x20AC, buf)` returns 3; `simdutf::REPLACEMENT == 0xFFFD`; `utf8::Utf8 t = text;` compiles for a `simdutf::Utf8 text`.

**UTF-16** (tests `utf16_round_trip`, `utf16_unpaired_surrogate`):

| Call | Result |
| --- | --- |
| `to_utf16_length(t)`, `t` = `"h\xC3\xA9llo \xF0\x9F\x98\x80"` validated | 8 |
| `to_utf16(t, units)` | 8; `units` = `{ 'h', 0xE9, 'l', 'l', 'o', ' ', 0xD83D, 0xDE00 }` |
| `from_utf16_length(units, 8)` | at least 11 |
| `from_utf16(units, 8, out)` | a `Utf8` equal to `t`'s 11 bytes, `(Error){}` |
| `from_utf16({ 0x61, 0xD800 }, 2, out)` | a `Utf8` of `len` 0 whose `data` is `out`, `e.is(error::INVALID_ENCODING, error::STD)` |
| `from_utf16({ 0xDC00 }, 1, out)` | the same |
| `from_utf16(units, 0, out)` | a `Utf8` of `len` 0, `(Error){}` |

**UTF-32** (tests `utf32_round_trip`, `utf32_invalid`):

| Call | Result |
| --- | --- |
| `to_utf32(t, points)` | 7, the code points a `utf8::decode` loop over `t` gives |
| `from_utf32(points, 7, out)` (room 28) | a `Utf8` equal to `t`, `(Error){}` |
| `from_utf32({ 0x41, 0x110000 }, 2, out)` | `len` 0 at `out`, `INVALID_ENCODING` |
| `from_utf32({ 0xD800 }, 1, out)` | the same |

**Base64** (tests `base64_encodes`, `base64_decodes`). Encoding, and `to_base64_length` equal to what `to_base64` writes:

| Data | Alphabet | Text |
| --- | --- | --- |
| `"hi!"` | `BASE64` | `aGkh` |
| `"\xFB\xFF"` | `BASE64` | `+/8=` |
| `"\xFB\xFF"` | `BASE64_URL` | `-_8` |
| `"\xFB\xFF"` | `BASE64_NO_PADDING` | `+/8` |
| `"\xFB\xFF"` | `BASE64_URL_PADDED` | `-_8=` |
| `""` | `BASE64` | empty, length 0 |

Decoding takes the alphabet from the option and accepts padding or none (simdutf's loose last chunk, WHATWG forgiving-base64), skipping ASCII whitespace:

| Text | Alphabet | Result |
| --- | --- | --- |
| each text above | its alphabet | its data, `(Error){}` |
| `"aGk"` and `"aGk="` | `BASE64` | `"hi"`, `(Error){}` |
| `" aG k h "` | `BASE64` | `"hi!"`, `(Error){}`; `from_base64_length` at least 3 |
| `"aG!h"` | `BASE64` | `0`, `INVALID_BASE64` |
| `"-_8"` | `BASE64` | `0`, `INVALID_BASE64` (wrong alphabet) |
| `"aGkhY"` | `BASE64` | `0`, `INVALID_BASE64` (one character left over) |

**std::error** (`tests/std/source/error_test.cove`): `error::message((Error){ INVALID_ENCODING, STD })` is `"invalid encoding"`, `INVALID_BASE64`'s is `"invalid base64"`, and code 6 in `STD` gets `"error 6 in domain 2"`.

**Without the library** (manual, by `env -u PKG_CONFIG_PATH`): `tests/run.sh` prints the SKIP line of Decision 5 and ends `… 1 skipped` with no failure; a program that imports `std::text::simdutf` fails with cove's existing message `cannot get the flags of package 'simdutf' from pkg-config; install its development files, or give its flags in a [pkg.simdutf] table in cove.project`.

**Inlining** (manual): a release build of a program calling `simdutf::count(text)` calls `simdutf_count_utf8` directly; no function of `std::text::simdutf` remains in the executable (`nm build/release/<name> | grep -c std__text__simdutf` prints 0).

**Big-endian** (not testable here): the `static_assert` fails the C compile with its text; a probe with the comparison flipped showed clang reporting it at the `.cove` line.

---

## Verification

- `make` builds; `make simdutf SIMDUTF_REPO=/home/jika/cpp/external_repos/simdutf` builds the library.
- `make test`, run only through the guarded wrapper of the user's memory notes (`guarded-test.sh`), one heavy run at a time: everything passes, `simdutf debug` and `simdutf --release` among the passes, `0 skipped`.
- The same suite with the library hidden: `env -u PKG_CONFIG_PATH bash tests/run.sh build/debug_checked/cove` (through the guard) passes with `1 skipped` and the SKIP line.
- `tests/project/test_vscode.sh` passes with the library found (its doc check then covers both new modules) and without it.
- The inlining check of Expected Behaviour, on a scratch project.
- `make docs` builds with `--strict` when the venv exists.
- License headers: `head -3 lib/std/text/simdutf.cove lib/std/text/simdutf/raw.cove tests/simdutf/source/simdutf_test.cove` shows the three lines of [lib/std/io.cove:1-3](lib/std/io.cove#L1).
- Size, against the budget (run after committing, or after `git add -N` of the new files):

  ```sh
  paths='lib/std Makefile Dockerfile tests/run.sh tests/project/test_vscode.sh'
  git diff --numstat main -- $paths | awk '{ s += $1 } END { print s " lines added (budget 300)" }'
  git diff main -- $paths | grep '^+[^+]' | sed 's/^+//' | grep -cvE '^\s*($|//|/\*|\*|#)'   # budget 120
  ```

---

## Documentation Impact

- **`docs/std/text.md`**: the intro ([lines 7-8](docs/std/text.md#L7)) names three submodules, and that `std::text::simdutf` needs simdutf. A new `## std::text::simdutf` section after `std::text::utf8`: what it is and that it needs simdutf 8.0 or later found by pkg-config (with the link to `docs/build.md`, Packages); the one-import switch of Decision 2 as its table; a names table (`Base64` and its four enumerators, the passed-on names); a function table with `Does` and `Cost` columns as utf8's (each "inline; one call of `simdutf_…`, one pass over the input" or "inline; constant time" for `to_base64_length` and `from_base64_length`); bullets for the room each `out` needs, the failure values, the little-endian assert, the loose base64 decoding, and `std::text::simdutf::raw` for the C names. Examples are fragments.
- **`docs/std/error.md`**: two rows in the Names table after `UNKNOWN` ([line 93](docs/std/error.md#L93)), and the two texts in `message`'s row.
- **`docs/std/README.md`**: the `std::text` line ([line 17](docs/std/README.md#L17)) adds `std::text::simdutf`, the simdutf binding. No new page and no `mkdocs.yml` change: the section is in `text.md`, already in `nav` ([mkdocs.yml:70](mkdocs.yml#L70)).
- **`docs/build.md`**: in Packages ([line 114](docs/build.md#L114)), a paragraph: `std::text::simdutf` needs simdutf 8.0 or later; Ubuntu 24.04 has none with the C API; build it with cmake (the flags of step 2, with `sudo cmake --install`) or, in the repository, `make simdutf` and `PKG_CONFIG_PATH=$PWD/build/simdutf/lib/pkgconfig`; static or shared both work, as the module links the C++ runtime. In Container images ([line 816](docs/build.md#L816)), the image row adds simdutf 9.5.1's static library, and the sentence "The image holds only the C standard library's development files" ([line 852](docs/build.md#L852)) adds "and simdutf's".
- **`docs/rationale.md`**, The standard library ([line 1384](docs/rationale.md#L1384) and the Why paragraph): `std::text::simdutf` as the first binding: a facade that keeps utf8's names, so one import switches; its cost is the C call; why the library is linked with the C++ runtime.
- **`docs/from-c.md`**, the C-patterns table ([line 188](docs/from-c.md#L188) region): a row `simdutf_validate_utf8(p, n)` → `simdutf::validate(s)`, `import std::text::simdutf;`.
- **`README.md`**: the std feature line ([line 84](README.md#L84)) names `std::text` with its simdutf binding; the Install block ([lines 107-113](README.md#L107)) adds `make simdutf   # builds simdutf into build/simdutf for std::text::simdutf's tests; the first run downloads it`.
- **`ROADMAP.md`**: "Today std holds" ([line 5](ROADMAP.md#L5)) adds `std::text::simdutf` (the simdutf binding); the tier 1 row ([line 35](ROADMAP.md#L35)) says done in `std::text::simdutf` and that base64's names there are the ones `std::encoding` keeps; the Strings bullet on simdutf ([line 61](ROADMAP.md#L61)) says the module links `-lstdc++` after the package; the open question "simdutf's version" ([line 204](ROADMAP.md#L204)) records 8.0 or later, none in Ubuntu 24.04, built from tag v9.5.1 by `make simdutf` and in the image; "Where bindings live" ([line 195](ROADMAP.md#L195)) adds that the tier 1 accelerator is `std::text::simdutf`, as this plan proposes, and stays open for tier 4.
- **`CLAUDE.md`**: Building and testing gains `make simdutf`, and the `make test` paragraph the `tests/simdutf` runs and the SKIP line; the license-header list adds `tests/simdutf/source/`.
- **`.agents/ssot/std-simdutf.md`**: title, one-line summary, `## Plan choices` (from this plan, 2026-12-04, not the user's: location, raw module, `make simdutf` and its pin, the separate test project and the SKIP line, the image, the two codes, `(Utf8, Error)` without an offset, the little-endian assert, `4 * n` for UTF-32, loose base64 only), and `## Known gaps` (no UTF-16BE/LE choice, no strict base64, no streaming). Its line in `.agents/ssot/README.md`; `errors.md` gets "`INVALID_ENCODING` (4) and `INVALID_BASE64` (5) in `STD`, from the simdutf plan, a plan choice".

---

## Potential Challenges

- **A simdutf error offset differs from utf8's on some row**: report it rather than adjusting the row; the overlap's same-signature promise depends on it.
- **The local clone has no tag `v9.5.1`**: fetch it (`git -C /home/jika/cpp/external_repos/simdutf fetch --tags`); the commit check still guards the pin.
- **`cove test` in `tests/simdutf` warns that a name is not visible**: std modules read headers with C's meaning, but a test file is in the project's source root; import what it names (`std::libc::stdint { uint16_t, uint32_t }`) rather than adding `c_visibility`.
- **The release run of `tests/simdutf` reports skipped tests**: there must be none, since the tests use no `assert`; a skip there is a bug in the test.
- **pkg-config is missing entirely**: `run.sh`'s probe fails and prints the SKIP line, which is right.

---

## Critical Files

- [lib/std/io.cove](lib/std/io.cove), the facade precedent: imports, export list, `inline` wrappers, doc comments with C call and cost.
- [lib/std/text/utf8.cove](lib/std/text/utf8.cove), the signatures to match and the names to pass on.
- [lib/std/error.cove](lib/std/error.cove) and [docs/std/error.md](docs/std/error.md), the convention.
- [docs/std/README.md](docs/std/README.md), Rules for every module, for the doc comments.
- [tests/run.sh](tests/run.sh), the `tests/std` loop to follow; [Makefile](Makefile), the `docs` stamp pattern.
- [tests/std/source/text/utf8_test.cove](tests/std/source/text/utf8_test.cove), the rows and table style.
- `/home/jika/cpp/external_repos/simdutf/include/simdutf_c.h`, the C API; `include/simdutf/implementation.h` for each function's contract.

---

## Non-Goals

- **UTF-16BE, UTF-16 with a byte-order mark, Latin-1, encoding detection, `to_well_formed`, replacement-character conversions**: not asked; each is one more wrapper later.
- **Error offsets from conversions and base64**: the convention's zero values; a caller who needs the position calls `std::text::simdutf::raw`'s functions.
- **Strict and streaming base64** (`SIMDUTF_LAST_CHUNK_STRICT`, `STOP_BEFORE_PARTIAL`, `ACCEPT_GARBAGE`, base64 with line breaks): later options of `from_base64`.
- **A portable base64**: `std::encoding`'s, tier 3; it takes these names, the `Base64` enum and `INVALID_BASE64`.
- **Big-endian targets**: refused at compile time by the assert (Decision 9).
- **Making python3's and MkDocs' silent skips in `run.sh` print SKIP lines**: outside this plan; `report_skip` makes it a one-line change each.
- **Benchmarks against `std::text::utf8`**: `[[bench]]` functions can come with the SIMD pass over tier 1.

---

## Implementation Notes

- **`error_test.cove`'s import list.** Step 1 adds the two texts to `messages_of_std_codes`, but the test file binds std's codes by a list import, so the list gains `INVALID_ENCODING` and `INVALID_BASE64` too.
- **Files the table leaves out.** `.gitignore` ignores `/tests/simdutf/build/`, as it ignores `/tests/std/build/`, for a `cove test` run in the tree. `NOTES.md` gets the module in its status paragraph, a row in its table of plans and the new count of cases, as each earlier tier 1 plan's did.
- **The tests' shape.** The validation table gives every row its expected `ok`, `len` and `count`, the rows of `utf8_test.cove`'s decode test included, besides comparing the two modules, so a row that both got wrong would fail too. Base64 is three tests: `base64_encodes` and `base64_decodes` share one table of encodings, which `base64_decodes` reads back before its own rows, and `base64_rejects` holds the three failing texts. Every row of `## Expected Behaviour` agreed between the modules: no offset differed.
- **Test-first.** `error_test` failed on the two undeclared codes, then passed with them. `simdutf_test` failed on the missing module, then passed with the facade as written, in debug and `--release`, with `-Werror` and `tests/run.sh`'s strict C flags.
- **`from_utf32`'s note on its room.** A `//` comment between a doc comment and its declaration becomes the doc (`doc_comment` in `src/support/source.cpp` takes the run of `//` lines directly above), so the note on why the room is `4 * n` sits inside the body, as `docs/std/README.md` asks; `test_vscode.sh`'s check, which tests only that a doc exists, had passed with it above.
- **The rationale's Not chosen.** Two entries, not in `## Documentation Impact`: simdutf as `std::text::utf8`'s target files (the user's decision of 2026-12-04 that it stays opt-in) and simdutf's own error kinds in the results (Decision 7's reason).
- **`make simdutf` here.** The recipe builds with `-j"$(nproc)"`, 24 here; under this run's memory rule it ran as `taskset -c 0-7 make simdutf SIMDUTF_REPO=/home/jika/cpp/external_repos/simdutf`, so `nproc` gave 8. `pkg-config --modversion simdutf` printed `9.5.1`, and `libsimdutf.a` is one object of about 1 MB.
- **Manual checks.** Inlining: a release build of a scratch program calling `simdutf::validate` and `simdutf::count` holds no `std__text__simdutf` symbol, and its `main` calls `simdutf_validate_utf8_with_errors` and `simdutf_count_utf8` directly; it carries about 660 KB of code and depends on the shared `libstdc++.so.6`, which the rationale's cost states. Without the library, the same program fails with cove's `cannot get the flags of package 'simdutf' from pkg-config; …` message. `test_vscode.sh` passed with the library (its doc check imported both new modules) and without it (neither imported).
- **Verification run.** `make` (debug_checked, clang-tidy gate) passed. `make test` through the guarded wrapper, one heavy run at a time: before the audit, with `build/simdutf-build/installed` moved aside, so `make test` passed no `PKG_CONFIG_PATH`, 525 passed, 0 failed, 1 skipped, with the `SKIP simdutf:` line of Decision 5, and with the library 527 passed, 0 failed, 0 skipped; at the tree after audit round 2's fixes, with the library, 527 passed, 0 failed, 0 skipped, `simdutf debug` and `simdutf --release` among them. NOTES.md's count of cases is now 527. The worktree has no docs venv, so `make test`'s site check did not run there; `mkdocs build --strict` with the main tree's pinned MkDocs passed separately.
- **Audit round 1, the minimum version.** The plan required simdutf 8.0 or later, the first with the C API, but the room each function documents rests on guarantees simdutf gives only later: `utf8_length_from_utf16` and the UTF-8 lengths are documented as safe output sizes for invalid input from v9.5.0 (commits 4b47fbde and 98b21095), and the AArch64 base64 decoder wrote past an exactly sized buffer until v9.4.0 (318f31d7; the other SIMD decoders until v9.2.1, e3d2f1c2), so `from_base64("aGkhY", out, BASE64)` with `from_base64_length`'s 3 bytes wrote `out[3]` there. Invariant restored: the version every probe accepts and every document names is the oldest whose documented guarantees hold every contract the facade states, 9.5. Readers: `tests/run.sh`'s probe and SKIP text, `test_vscode.sh`'s probe, the module comment, `docs/build.md`, `docs/std/text.md`, CLAUDE.md, ROADMAP.md and the ssot file; all say 9.5, `tests/run.sh`'s header comment since round 2. A program outside `make test` still builds against any simdutf pkg-config finds, since `import c … pkg` states no version and `simdutf_c.h` has no C version macro; that is a known gap in the ssot file and a question for the user (pending the user's review).
- **Audit round 1, the room under test.** No test checked a byte past the room a function documents, so the overflow above passed on any version. Invariant restored: every function that writes to `out` is tested with `out` filled with a canary and the bytes from its documented room on checked unchanged, for valid and failing input. `conversions_stay_in_their_room` covers `to_utf16`, `to_utf32`, `from_utf16` (well formed, unpaired high, lone low) and `from_utf32` (valid, above U+10FFFF, surrogate); `base64_stays_in_its_room` covers `to_base64` of 96 bytes and `from_base64` of that 128-character text, the same with spaces, with a bad last character, the short texts and the failing `"aGkhY"`. A mutated copy that took one byte or unit less room failed the `to_utf16`, `from_utf16` and five `from_base64` rows, `"aGkhY"` among them. No test can show the old AArch64 overflow on this x86-64 machine with 9.5.1; the version floor carries that.
- **Audit round 1, the stamp.** `make simdutf`'s stamp had a fixed name, so a new pin would neither rebuild nor stop `make test` from testing the old build. Invariant restored: the stamp names the pinned commit (`installed-$(SIMDUTF_COMMIT)`), so a changed pin is a missing stamp; `make simdutf` builds again (its recipe removes the work directory and the old stamp), and `make test`, which keys `PKG_CONFIG_PATH` on the stamp, reports the binding skipped until it has. Here the existing stamp was renamed to the new name rather than rebuilt, the commit being the same.
- **Audit round 1, who makes a `Utf8` (pending the user's review).** `.agents/ssot/strings.md` records `Utf8` as made only by `validate` (user decisions, 2026-11-21/22), and `utf8.cove`'s doc comment said so, while `from_utf16` and `from_utf32` make one from their output, as the plan's Decision 8 chose without noting the conflict. Chosen, as recommended, to keep Decision 8, since its output is valid by construction and the alternative is the second pass the zero-cost rule forbids: `Utf8`'s doc comment, `docs/std/text.md` and strings.md now name the conversions beside `validate`, and the ssot file records the choice as pending the user's review.
- **Audit round 1, advisory fixes made (pending the user's review).** Each small: simdutf's length of UTF-32 as UTF-8 is described as "not promised as a bound for invalid input" rather than "no bound"; `from_base64`'s doc comment and the page name a misplaced `=` among the failures, and `base64_rejects` tests `"aG=h"`; `to_utf32` is wrapped to 120 columns; `tests/run.sh` checks that the release run passes as many tests as the debug run, as the `tests/std` loop does. Left as is: `make test` keys `PKG_CONFIG_PATH` on the stamp but builds the path from the current `SIMDUTF_PREFIX`, so a build into another prefix is reported as skipped (the `SKIP` line still says what is missing); `make simdutf` builds with `-j"$(nproc)"`, as cmake builds of one amalgamated source need little parallelism and the recipe matches the Dockerfile's `make -j"$(nproc)"`; the conversion tests' short inputs (the validation and base64 room tests reach the vector paths).
- **Size after round 1.** 115 code lines (budget 120) and 235 in all (300) in the budgeted paths.
- **Audit round 2.** The canary tests discarded the `Error` as `Error _`, which declares a local named `_` (spec 6.3's discard is a bare `_`), and `make test`'s strict C flags reject it as unused; the tests had been run with `-Werror` but not with `STRICT_C`. Invariant restored: every run of a test file here uses `tests/run.sh`'s flags, and an unwanted result is the spec's discard. The three destructurings write `, _ =`, and the project passes `cove test -Werror` with `STRICT_C` in debug and `--release`, 11 tests each. Also: `tests/run.sh`'s header comment says 9.5 (a wrapped `8.0 or` the version change missed); advisory, done: `from_base64`'s doc comment is rewrapped to 120 columns, the page's sentence on who makes a `Utf8` reads plainly, and the ssot file's wording and list are tidied.
- **Audit round 3 (final).** No BLOCKING finding; round 2's closed. Advisory, done: the ssot file's known gaps name the one link order that breaks the static library, a user module that itself names `link "stdc++"` before importing the binding, since each library is linked once with importers first. Checked and left: the page's fragment with a bare `uint16_t` after `import std::text::simdutf;` compiles as written (the export list passes on the C name unqualified, as `std::text::utf8`'s page says of `uint32_t`). Left as is: failing conversion rows of vector length in the room tests (the version floor carries simdutf's vector paths), tests of the passed-on `uint16_t`, `uint32_t` and `Error` through `simdutf::` and of the list-import form of the switch, and the stamp keyed on the commit only (above). The cap of three rounds was reached, so this last change had no review round.
- **The container image.** Docker was available, so step 8's check ran, alone, from a scratch copy of the Dockerfile whose cove build used `make -j8` for this machine's memory rule (fed on stdin, the context the worktree). The build stage cloned simdutf from GitHub, passed the commit check and installed `libsimdutf.a` and `simdutf.pc` under `/out/usr/local`; the test stage ran `tests/run.sh` with no `SKIP simdutf` line, `simdutf debug` and `simdutf --release` passing. Two failures came from the base, not this branch, so the scratch copy needed a `touch tools/cove_mcp.py` before `make install`: the Dockerfile and `.dockerignore` (on `main` too) carry no `tools/cove_mcp.py`, which `make install` has installed since the agent-queries plan, so the build stage's install fails, and in the test stage `project/test_query` fails at its cove-mcp part (526 passed, 1 failed, 0 skipped). That fix is outside this plan and left for the user (pending the user's review).

## Notes

[^location]: The ROADMAP places the accelerator in tier 1 and in std ("simdutf accelerator … Bind simdutf"); the open question "Where bindings live" is formally about tier 4. Putting it in std costs nothing to programs that do not import it, since a module's packages are linked only into programs that contain it ([module_graph.cpp:679](src/modules/module_graph.cpp#L679), `Program::link_items`). The cost is to std's own tests and the editor's doc check, which need the library, and Decision 5 handles that. Other places considered: `ext::simdutf` (the namespace of tier 5, for large external stacks, not a text accelerator), and a package on `COVE_PATH` (versioned on its own, but then `utf8`'s drop-in partner lives outside std). The proposed rule of the open question, "core types never depend on an external library", holds: `Utf8` stays in `std::text::utf8`, and the facade imports it, never the reverse.

[^raw-module]: `std::libc::io` is the precedent for raw names behind a facade, but it is named by its header under `std::libc`, which is the C standard library. A binding's raw module sits under its facade instead, as `std::text::simdutf::raw`; a module named `c` was avoided next to the `import c` syntax. Putting both `import c` lines in `raw` and having the facade import it keeps the package and the link order in one file; a prototype in the scratchpad checked that the facade sees the header through `raw`'s `export c` and that a test file importing `raw` calls `raw::simdutf_validate_utf8`.

[^stdcxx-order]: Within one `import c` line, libraries come before packages (spec 2.4, `Program::link_items` at [module_graph.cpp:679-697](src/modules/module_graph.cpp#L679)), so `link "stdc++" pkg "simdutf"` gives `-lstdc++ -lsimdutf`. That order linked here only because Ubuntu's clang passes `--as-needed` just around `-lgcc_s`, not around user libraries; with a static `libstdc++.a` or a linker that drops unneeded libraries it would fail. A second line naming the same header (Cove includes a header once, at its first line, spec 2.4) gives `-lsimdutf -lstdc++`, correct by construction; the prototype linked with it in debug and in `--release` (LTO). Without any `-lstdc++`, the static library fails to link with undefined `__cxa_guard_acquire`, `__gxx_personality_v0` and the typeinfo vtables. simdutf's own `.pc` file lists no private libraries, so pkg-config cannot supply it.

[^static-build]: A static library makes the programs that tests and users build carry simdutf, so they run without `LD_LIBRARY_PATH`, an rpath or `ldconfig`. Position-independent code is needed because clang links PIE executables by default. Tests, tools, benchmarks and iconv are off to keep the build to the library (about 10 seconds here with g++ 13). `CMAKE_INSTALL_LIBDIR=lib` keeps the path fixed whatever `GNUInstallDirs` would pick for the prefix. simdutf's `simdutf-nostdlibcxx` target, which needs no C++ runtime, was not chosen: it is marked experimental, CMake does not install it, and its `.pc` file does not exist. The commit check guards against a moved tag at the cost of one line.

[^separate-project]: Every build of a program pays for its packages before it parses a module: when pkg-config cannot find a package, `cove` stops with an error ([main.cpp:471-494](src/main.cpp#L471), `add_package_flags`). `cove test` builds all of a project's test files into one program, so one test file importing the binding in `tests/std/source/` would make all of std's tests fail on a machine without simdutf. A separate project keeps std's tests independent of the library. It runs in debug and `--release` only: the `--release --cflag -UNDEBUG` run of `tests/std` exists to test asserts, and the binding has none, so `run.sh`'s rule that plain `--release` must skip some tests does not apply.

[^skip-line]: `run.sh` prints only failures and a total, and its existing skips (no python3, no MkDocs) are silent. The project's accurate-information rule asks that an absent check be said, so the skip gets its own line and a count in the total. Making `make test` fail without the library was rejected: the library is not in Ubuntu 24.04 and needs a network or a local clone, so the suite would fail on every fresh machine.

[^fragments]: `make test` compiles every whole-file `cove` block of `docs/std/*.md` with no extra environment ([run.sh:178-219](tests/run.sh#L178)), so a whole-file example that imports the binding would fail where the library is absent. The facade's behaviour is pinned by `tests/simdutf` instead, which runs wherever the library is.

[^docker-image]: The published image, not only the `test` stage, gets the library because Ubuntu 24.04 offers no simdutf with the C API, so a user of the image could not install one with `apt-get`, and a static library adds about 1 MB. Building it in the `build` stage keeps cmake and git out of the runtime image; `COPY --from=build /out/usr/local/ /usr/local/` already carries it over, and `/usr/local/lib/pkgconfig` is on pkg-config's default path. The alternative, the `test` stage only, would test the binding in CI but leave the image's users without it.

[^std-codes]: An accelerator and its portable partner must report the same errors for the one-import switch to hold, and `std::encoding`'s future base64 will need `INVALID_BASE64` too. Codes in a domain of the simdutf module would tie that portable module to the binding's domain, and `error::message` could not give their text without `std::error` importing the binding. Codes in `STD` are plain numbers with a text, so `std::error` stays free of the library. simdutf's finer kinds would need a code each in `STD` for a distinction few callers act on; `raw` gives them to those who do.

[^utf8-result]: A `(size_t, Error)` result with the error's offset on failure, simdutf's own shape, was considered: it keeps the position but leaves the caller with bytes it must validate again to get a `Utf8`, a second pass that the zero-cost rule forbids. A third value for the offset would make every call site longer for a rare need. Rust's `String::from_utf16` reports failure without a position too. `simdutf_convert_utf16_to_utf8_safe_with_details`, which reports the valid prefix written and the units read, would allow a "longest valid prefix" result like `validate`'s, but has no UTF-32 counterpart; it is the natural base for a streaming variant later.

[^le-only]: The C API offers `convert_valid_utf8_to_utf16le` and `…be` but no native-order version for valid input; the native `simdutf_convert_utf8_to_utf16` validates again, work a `Utf8` already paid for. Every target Cove supports, x86-64 and AArch64 Linux, is little-endian (64-bit only, decided 2026-11-26). A prototype with the comparison flipped showed clang failing the compile with the assert's text at the `.cove` line, so the assumption is checked, not trusted. The conversions to UTF-8 use the native-order functions, which need no assert.

[^utf32-room]: simdutf documents `utf8_length_from_utf32` as implementation-defined for invalid input, without the "safe buffer size" promise it gives for UTF-16, so sizing `from_utf32`'s output with it could overflow `out` on invalid input. Four bytes is the longest UTF-8 form of any code point, and the conversion stops at the first invalid unit, so `4 * n` always suffices. Validating first to get an exact length would be a second pass.
