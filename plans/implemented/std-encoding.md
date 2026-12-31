# std::encoding — Implementation Plan

## Overview

A new standard library module, `std::encoding` in `lib/std/encoding.cove`, turns bytes into text and back: hexadecimal, URL (percent) encoding and base64. It is written in Cove and needs nothing outside std. It belongs to phase 1 of tier 3 ([ROADMAP.md:126](../ROADMAP.md#L126)).

Its base64 functions have the names, the parameter order and the results of `std::text::simdutf`'s ([lib/std/text/simdutf.cove:384](../lib/std/text/simdutf.cove#L384)). The two modules share one `Base64` enum, which moves to `std::encoding`. `std::error` gets two codes. Nothing under `src/` changes.

**Size budget:** `lib/` grows by at most 430 lines of code net, counted by the formula in `## Verification`. `lib/std/encoding.cove` takes at most 420 of them, of which 36 are two lookup tables, and at most 1,150 lines with the license header and doc comments. A prototype with every function took 401.[^prototype] Tests, benchmarks and documents are outside the budget.

---

## Architecture Decisions

The user decided the module's contents: hex, URL encoding and base64 without simdutf, in pure Cove, as fast as the common implementations. They also decided (2026-12-31):

- Base64 stays scalar for now, and heavy users are pointed to simdutf. SIMD may come later in a plan of its own, without a change to the API.
- `from_base64` is as lenient as simdutf's: optional padding, whitespace skipped, unused bits ignored.

Everything else below is a choice of this plan and open to change.

### One module, not three submodules

All functions live in `std::encoding`, so a call reads `encoding::to_hex(…)` or `encoding::to_base64(…)`.[^one-module]

The precedent for the functions is `std::text::simdutf`: `to_` and `from_` functions that write into the caller's buffer, and a `_length` function where the size needs working out. The precedent for the builder's methods is `std::fmt`'s impl on `Builder` ([lib/std/fmt.cove:1376](../lib/std/fmt.cove#L1376)).

### Two forms: into a buffer, and onto a `Builder`

- Each encoder and decoder writes into a `Slice<char>` and allocates nothing.
- Each encoder also has a method that appends to a `string::Builder`. A builder over a fixed array with `mem::failing` never allocates, so this form also serves a program without a heap.
- Decoders have no builder form. Decoded bytes are never longer than the text, so the caller always knows a buffer that is large enough.

No function writes a null byte after its text, as in `std::text::simdutf`.

### The room `out` needs

| Function | Least `out.len` | Bytes written |
|---|---|---|
| `to_hex` | `2 * data.len` | exactly that |
| `from_hex` | `text.len / 2` | exactly that |
| `to_base64` | `to_base64_length(data.len, alphabet)` | exactly that |
| `from_base64` | `from_base64_length(text)` | that or fewer |
| `to_url` | `to_url_length(text, part)` | exactly that |
| `from_url` | `text.len` | that or fewer |

A shorter `out` is a mistake in the program, not a failure of the input. Every build prints the line of the call and aborts, through `slice::_short_failed`: `main.cove:9: the buffer has length 3 and needs at least 4`. This is the rule for every std function that writes into a caller's buffer ([docs/conventions/functions-and-errors.md](../docs/conventions/functions-and-errors.md)).

The check comes first, before the text is judged. So a short buffer aborts for a text that does not decode, too.

No function ever writes outside its least room, even when `out` is longer. A test holds this.

`to_url` tests for `3 * text.len` bytes first, the longest result. Only a smaller `out` costs it the pass of `to_url_length`.

### `out` is a `Slice<char>`

`std::text::simdutf` takes `char *out` and checks nothing. This module departs from it, because here the needed room is known before the work starts and so can be checked. A `char` array passes to both, so switching modules changes only the import line. A caller with a `Slice` writes `out.data` for simdutf.

### Overlap

- **Decoders work in place.** `out` may start at the text's first byte. The text is then overwritten, also when decoding fails.
- **Any other overlap is a mistake.** Encoders grow the text, so they never work in place. A debug build asserts it. A release build writes wrong bytes, but only inside `out`.

| Call | Allowed |
|---|---|
| `from_url((Str){ buf, n }, (Slice<char>){ buf, n }, part)` | yes, in place |
| `from_hex` with `out` starting one byte into the text | no: an assert in a debug build |
| `to_hex` with `out` starting at the data | no: an assert in a debug build |

### Hex

- `to_hex` writes lowercase by default, as Go, Rust and Zig do. `.upper = true` gives uppercase.
- `from_hex` takes both cases, mixed too.
- Nothing is skipped: no whitespace, no `0x`, no separator. An odd number of digits fails.

| Text | `from_hex` gives |
|---|---|
| `c0FE` | the bytes C0 FE |
| (empty) | 0 bytes, success |
| `abc` | `INVALID_HEX` |
| `0x12` | `INVALID_HEX` |
| `12 34` | `INVALID_HEX` |

### Which characters URL encoding keeps

A URL gives some characters a meaning of their own, such as `/`, `?` and `&`. Text put into a URL must have them written as `%` and two hex digits, or the text would end its part of the URL early.

`UrlPart` says where the text goes. Every part keeps the characters that RFC 3986 calls unreserved: ASCII letters, digits, `-`, `.`, `_` and `~`. Every other byte becomes `%XX`, in uppercase as RFC 3986 asks. The parts differ in two characters only:

| `UrlPart` | Use | Space | `/` |
|---|---|---|---|
| `URL_COMPONENT` | one path segment, a query name or value, a fragment | `%20` | `%2F` |
| `URL_PATH` | a whole path, whose slashes separate segments | `%20` | `/` |
| `URL_FORM` | a name or value of a submitted form (`application/x-www-form-urlencoded`) | `+` | `%2F` |

| Text | `URL_COMPONENT` | `URL_PATH` | `URL_FORM` |
|---|---|---|---|
| `a b/c` | `a%20b%2Fc` | `a%20b/c` | `a+b%2Fc` |
| `1+1=2` | `1%2B1%3D2` | `1%2B1%3D2` | `1%2B1%3D2` |
| `~é*` | `~%C3%A9%2A` | `~%C3%A9%2A` | `~%C3%A9%2A` |

A path segment and a query value share one rule. RFC 3986 lets a segment keep a few more characters, such as `:` and `@`, but escaping them is always allowed, and one short list is easier to trust.[^url-others]

The functions encode one part at a time. They do not take a whole URL: they would escape its `:` and `?`.

### Reading URL text back

| Text | `URL_COMPONENT`, `URL_PATH` | `URL_FORM` |
|---|---|---|
| `a%20b` | `a b` | `a b` |
| `a+b` | `a+b` | `a b` |
| `%2b` | `+` | `+` |
| `é b` (unescaped bytes) | unchanged | unchanged |
| `%00` | one null byte | one null byte |
| `100%`, `%4`, `%zz` | `INVALID_ESCAPE` | `INVALID_ESCAPE` |

- A `%` without two hex digits after it is an error, as in Go. Rust's `percent-encoding`, Zig and browsers pass it through, which hides a damaged text.[^bad-percent]
- A byte that should have been escaped is copied as it is.
- The result is bytes. It may hold a null byte or invalid UTF-8, and the doc comment says so.
- Decode after splitting, never before: `a%2Fb` is one segment, and decoding it first makes two.

### Base64 follows the simdutf binding

Encoding has the four forms of `Base64`:

| Alphabet | Last two digits | Padded with `=` | Bytes FB FF |
|---|---|---|---|
| `BASE64` | `+` `/` | yes | `+/8=` |
| `BASE64_URL` | `-` `_` | no | `-_8` |
| `BASE64_NO_PADDING` | `+` `/` | no | `+/8` |
| `BASE64_URL_PADDED` | `-` `_` | yes | `-_8=` |

`from_base64` gives the same answer as simdutf's for every input. It follows the web's forgiving rule (WHATWG's forgiving-base64):

- Padding may be left out with every alphabet. If any `=` is there, the count must be right.
- Tab, line feed, form feed, carriage return and space are skipped anywhere. A vertical tab is not, so do not use `ascii::is_space` here: it accepts one.
- The unused bits of the last digit are ignored.
- The alphabets are not mixed: `-` fails with `BASE64`, and `+` with `BASE64_URL`.

| Text, with `BASE64` | Result | Why |
|---|---|---|
| `YQ==`, `YQ` | `a` | padding is optional |
| `YQ= =`, `Y W\r\nJj` | `a`, `abc` | whitespace is skipped |
| `YR==` | `a` | the last digit's four unused bits are not zero, and are ignored |
| `YQ=` | `INVALID_BASE64` | one `=` where two belong |
| `YWJj====`, `=` | `INVALID_BASE64` | padding where none belongs |
| `YQ==YQ==` | `INVALID_BASE64` | text after the padding |
| `Y` | `INVALID_BASE64` | one digit holds no whole byte |
| `-_8=` | `INVALID_BASE64` | the other alphabet |

So several texts may decode to the same bytes. The doc comment says it, and tells a program that compares or signs base64 to compare the decoded bytes.[^lenient]

### One `Base64` enum for both modules

`std::text::simdutf` stops declaring `Base64`. It imports the enum and its four values from `std::encoding` and exports them, as it already does with `utf8`'s names. `static_assert`s hold the four values equal to simdutf's options.

`simdutf::BASE64` and `simdutf::Base64` keep working. A variable of the type now fits both modules.

### Failures

A decoder that fails returns 0 and an `Error` in domain `STD`. What it wrote to `out` before the fault is unspecified. The position of the fault is not returned, as in the simdutf binding.

| Code | Text | From |
|---|---|---|
| `INVALID_BASE64` (5, exists) | `invalid base64` | `from_base64` |
| `INVALID_HEX` (14, new) | `invalid hexadecimal` | `from_hex` |
| `INVALID_ESCAPE` (15, new) | `invalid escape` | `from_url` |

`INVALID_ESCAPE` has a general name, so that a parser of another format can use it.[^codes] If another plan has taken 14 or 15 by then, use the next free numbers: the codes must have no gaps.

A builder method returns nothing. A growth that fails is kept by the builder, as for `append`.

### Speed: portable vectors for hex and URL, scalar base64

There are no target files. The code uses clang's 16-byte vector types, which become SSE2 on x86-64 and Neon on AArch64, as in `ascii::equals_ignore_case` ([lib/std/text/ascii.cove](../lib/std/text/ascii.cove)).

- **Hex:** 16 bytes a step, by arithmetic instead of a table.
- **URL:** 16 bytes a step while nothing needs changing, else byte by byte for those 16.
- **Base64:** six bytes or eight digits a step through a 64-bit word, as the roadmap's "scalar" says.

Times for 4 KiB of input data, with the prototype on a Ryzen 9 7900:

| Work | `std::encoding` | Rust crate | Faster by |
|---|---|---|---|
| `to_hex` | 0.22 µs | `hex`: 2.1 µs | 9.5 |
| `from_hex` | 0.51 µs | `hex`: 5.0 µs | 9.7 |
| `to_url`, English text | 2.4 µs | `percent-encoding`: 5.1 µs | 2.2 |
| `from_url` of that | 2.5 µs | `percent-encoding`: 4.7 µs | 1.9 |
| `to_base64` | 1.12 µs | `base64`: 1.23 µs | 1.1 |
| `from_base64` | 1.63 µs | `base64`: 1.53 µs | 0.94 |

simdutf takes 0.05 µs and 0.09 µs for the two base64 rows. A program that handles much base64 should use it, and the documents say so.[^simd]

---

## Public API

In `lib/std/encoding.cove`. The module exports `Error`, `Str` and `size_t`.

```cove
enum Base64 {
    BASE64,               // RFC 4648 section 4: `+` and `/`, padded with `=`
    BASE64_URL,           // RFC 4648 section 5: `-` and `_`, not padded
    BASE64_NO_PADDING,    // `+` and `/`, not padded
    BASE64_URL_PADDED,    // `-` and `_`, padded with `=`
}

enum UrlPart {
    URL_COMPONENT,    // one path segment, query name or value, or a fragment: a space is `%20`, a `/` `%2F`
    URL_PATH,         // a whole path: as URL_COMPONENT, but `/` stays
    URL_FORM,         // a form's name or value: as URL_COMPONENT, but a space is `+`
}

inline size_t to_hex(Str data, Slice<char> out, bool upper = false);
inline (size_t, Error) from_hex(Str text, Slice<char> out);

inline size_t to_base64_length(size_t n, Base64 alphabet);
inline size_t to_base64(Str data, Slice<char> out, Base64 alphabet);
inline size_t from_base64_length(Str text);
inline (size_t, Error) from_base64(Str text, Slice<char> out, Base64 alphabet);

size_t to_url_length(Str text, UrlPart part);
inline size_t to_url(Str text, Slice<char> out, UrlPart part);
inline (size_t, Error) from_url(Str text, Slice<char> out, UrlPart part);

impl Builder {
    void append_hex(Str data, bool upper = false);
    void append_base64(Str data, Base64 alphabet);
    void append_url(Str text, UrlPart part);
}
```

In `lib/std/error.cove`: `INVALID_HEX = 14` and `INVALID_ESCAPE = 15`.

`alphabet` has no default, since simdutf's functions have none and a call must compile with both.

---

## Internal Structure

### Twins that know the caller's line

Each of the six functions that take `out` is `inline` and has a twin, which does the work. The twin's name starts with `_`, and it takes the same parameters, then `const char *file, int line`. Defining `_to_hex` beside `to_hex` is all that makes Cove pass the call's place. Follow `encode` and `_encode` in `lib/std/text/utf8.cove`.

```cove
inline size_t to_hex(Str data, Slice<char> out, bool upper = false) {
    return _to_hex(data, out, upper, "", 0);
}
```

### Comparing lanes

In Cove, `==` between vectors gives one `bool`: whether all lanes are equal. A mask per lane comes from `<=` and `>=`. Writing `v == '%'` where a mask is meant compiles and gives wrong results.

```cove
static inline Vec16u8 equal_lanes(Vec16u8 v, char c) {
    return (Vec16u8)((v >= (uint8_t)c) & (v <= (uint8_t)c));
}

/* 0xFF in each lane whose byte URL encoding keeps; slash is '/' for URL_PATH, else '-', which is kept anyway. */
static inline Vec16u8 kept_lanes(Vec16u8 v, char slash) {
    Vec16u8 letter = (v | 0x20) - 'a';    // 0 to 25 for a letter of either case
    Vec16u8 digit = v - '0';

    return (Vec16u8)((letter <= 25) | (digit <= 9)) | equal_lanes(v, '-') | equal_lanes(v, '.') |
           equal_lanes(v, '_') | equal_lanes(v, '~') | equal_lanes(v, slash);
}
```

"All lanes set" is then `kept_lanes(v, slash) == 0xFF`, and "no lane set" is `mask == 0`.

### Hex

`to_hex` splits each byte into two values from 0 to 15, `v >> 4` and `v & 15`. It adds `'0'` to each, and for values above 9 also the distance from `'9' + 1` to `'a'` or `'A'`. Two `__builtin_shufflevector` calls interleave high and low digits into 32 characters.

`from_hex` works on 32 characters a step. This helper gives the values and the mask of valid lanes; `!= 0xFF` on the mask is a failure:

```cove
static inline (Vec16u8, Vec16u8) hex_values(Vec16u8 v) {
    Vec16u8 digit = v - '0';
    Vec16u8 letter = (v | 0x20) - 'a';
    Vec16u8 is_digit = (Vec16u8)(digit <= 9);
    Vec16u8 is_letter = (Vec16u8)(letter <= 5);

    return (digit & is_digit) | ((letter + 10) & is_letter), is_digit | is_letter;
}
```

Shuffles then pick the even lanes (high digits) and the odd ones (low digits), and `high << 4 | low` is the result.

The bytes left over go one at a time through `write_pair` and `read_pair`, which `to_url` and `from_url` use too. `read_pair` gives a negative number when either digit is invalid.

### Base64

Two tables of 256 bytes, `VALUES` and `URL_VALUES`, map a character to its value 0 to 63, to `SKIPPED` (0x40) for the five whitespace characters, or to 0x80. `=` is 0x80 in both.

- `write_digits(out, digits, bits, count)` writes `count` characters, taking 6 bits each from the top of a 64-bit word. `to_base64` loads 8 bytes, swaps them with `__builtin_bswap64`, writes 8 characters and advances 6 bytes. The last 1 to 7 bytes go three at a time.
- In `to_base64`, advance a local `char *to`. Indexing `out.data + n` was 15 % slower.
- `read_eight(in, values)` reads 8 characters into the top of a word and says whether all were digits.
- `read_group(text, i, values)` reads up to four digits from `i`, skipping whitespace. It returns the bits, the count, and the index where it stopped.
- `is_base64_end(rest, count)` says whether a text may end so. `rest` starts where the last group stopped, after `count` digits. It may hold only `=` and whitespace. Without `=`, `count` must not be 1. With `=`, `count` must be at least 2, and `count` plus the number of `=` must be 4.

```cove
    while (count == 4) {    // starts at 4; a shorter group is the last
        for (; text.len - i >= 8 && out.len - n >= 8; i += 8, n += 6) {
            uint64_t bits, bool valid = read_eight(in + i, values);

            if (!valid) {
                break;
            }

            bits = __builtin_bswap64(bits);
            memcpy(out.data + n, &bits, sizeof(bits));    // 6 bytes count; the next step overwrites the other 2
        }

        uint32_t bits = 0;
        bits, count, i = read_group(text, i, values);

        for (int k = 0; k + 1 < count; k++) {
            out.data[n++] = (char)(bits >> (16 - 8 * k));
        }
    }
```

Before the loop, right after the length check, set `out.len = room;`, where `room` is `from_base64_length(text)`. Otherwise the 8-byte store could write past the least room of a longer `out`.

`from_base64_length(text)` is `text.len / 4 * 3 + text.len % 4 * 3 / 4`. When `text.len` is a multiple of 4 and above 0, subtract one for each `=` among the last two characters, counted from the end.

### Builder methods

Each works out the length, asks `spare` for that room, writes and calls `commit`. A length of 0 returns at once, since `spare` asserts a count above 0. `append_url` asks for `3 * text.len` when the builder's present room holds it, and else for `to_url_length`. So a fixed buffer fills to its last byte.

---

## Ordered Implementation Steps

Steps 1 to 3 are the first commit, and each step after them is a commit of its own.

1. **Error codes.** In `lib/std/error.cove`, add the two enumerators, their entries in `_message`'s table and their texts in the doc comment of `Error::message`. Change the comments of `INVALID_BASE64` to name `std::encoding` too. In `tests/std/source/error_test.cove`, add both to the import list and to `messages_of_std_codes`. Check: `make test ONLY='std debug'`.
2. **Tests first.** Create `tests/std/source/encoding_test.cove` with the cases of `## Expected Behaviour` marked *std*. Check: `make test ONLY='std debug'` fails, since the module is missing.
3. **The module.** Create `lib/std/encoding.cove` in the order of [docs/conventions/names-and-files.md](../docs/conventions/names-and-files.md): license header, module doc comment, imports, export line, a `static_assert` that the target is little-endian, constants and tables, the enums, helpers, hex, base64, URL, `impl Builder`.
    - Every declaration has a doc comment, statics included, and every public one but the enumerators an `Example:`. Move `Base64`'s doc comment here from `simdutf.cove` and change its example to `std::encoding`.
    - Mark `apart`, the helper of the overlap asserts, `[[maybe_unused]]`: a release build drops its only calls. An empty input is apart from everything.
    - Give each number its reason: 16, the lanes of a `Vec16u8`; 8 and 6, the bytes of a word and those that fill eight digits; 0x20, the bit between the cases of an ASCII letter.
    - Checks: `build/release/cove fmt --check lib/std/encoding.cove`; `python3 tools/docs/gen_api.py --doc-format build/release/cove std::encoding`; `make test ONLY='std* api/examples'`, which also runs the tests on AArch64 and RISC-V 64 under QEMU.
4. **Share the enum.** In `lib/std/text/simdutf.cove`, delete `enum Base64` with its doc comment. Add `import std::encoding { Base64, BASE64, BASE64_URL, BASE64_NO_PADDING, BASE64_URL_PADDED };`, an export line of the same names with a comment, and `static_assert`s that the four values equal simdutf's. In `tests/simdutf/source/simdutf_test.cove`, add the cases marked *simdutf*. Check: `make test ONLY='simdutf'` prints no `SKIP` line. If it does, run `make simdutf SIMDUTF_REPO=~/cpp/external_repos/simdutf` first.
5. **Benchmark.** Create `bench/compare/source/encoding_test.cove` after `text_test.cove`: one `[[bench]]` per work and one `[[test]]` that every contender gives std's bytes.
    - Works and contenders:

        | Work, on 4 KiB | Input | Contenders |
        |---|---|---|
        | `to_hex` | `inputs.bytes` | Rust `hex::encode_to_slice`, C++ `absl::BytesToHexString` |
        | `from_hex` | its result | Rust `hex::decode_to_slice`, Zig `fmt.hexToBytes` |
        | `to_base64` | `inputs.bytes` | simdutf, Rust `base64`'s `STANDARD.encode_slice`, Zig `base64.standard.Encoder`, C++ `absl::Base64Escape` |
        | `from_base64` | its result | simdutf, Rust `STANDARD.decode_slice`, Zig `base64.standard.Decoder`, C++ `absl::Base64Unescape` |
        | `to_url` | the first 4 KiB of `harness::words` | Rust `percent_encoding::percent_encode`, keeping the same characters |
        | `from_url` | its result | Rust `percent_decode`, Zig `Uri.percentDecodeBackwards` |

    - Add a field `char *encoded;` to `Inputs`, room for three times 4 KiB, where each loop writes. It goes after `random_count` in `foreign.h`, `rust/src/lib.rs` and `zig/compare.zig`, which repeat the struct, and `harness::prepare` sets it.
    - Pin `base64 = "=0.22.1"`, `hex = "=0.4.3"` and `percent-encoding = "=2.3.2"` in `bench/compare/rust/Cargo.toml`. All three are in cargo's cache. Update `Cargo.lock` with `cargo update --offline --workspace`.
    - Check: `make PROFILE=release bench-compare ZIG=/opt/zig/build/stage3/bin/zig`, alone on a quiet machine. It takes about an hour. Put the new rows into `docs/performance/results.md` and say in its header which run they come from.
    - If `from_base64` takes more than 1.1 times the Rust crate's time with both flag sets, count the steps of the eight-digit loop before it starts, instead of testing both lengths each time. That form measured about 5 % faster.
6. **Documents,** as listed in `## Documentation Impact`, then `make PROFILE=release api-docs`. Checks: `make docs`, and `make test ONLY='docs/* api*'`.
7. **ssot and roadmap,** as listed there.
8. **Full run:** `make test`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `lib/std/encoding.cove` |
| Create | `tests/std/source/encoding_test.cove` |
| Create | `bench/compare/source/encoding_test.cove` |
| Create | `docs/std/encoding.md` |
| Create | `.agents/ssot/std-encoding.md` |
| Create, generated | `docs/api/std/encoding.md` |
| Modify | `lib/std/error.cove` |
| Modify | `lib/std/text/simdutf.cove` |
| Modify | `tests/std/source/error_test.cove` |
| Modify | `tests/simdutf/source/simdutf_test.cove` |
| Modify | `bench/compare/source/foreign.h`, `bench/compare/source/harness.cove` |
| Modify | `bench/compare/cxx/compare.cpp`, `bench/compare/zig/compare.zig` |
| Modify | `bench/compare/rust/src/lib.rs`, `bench/compare/rust/Cargo.toml`, `bench/compare/rust/Cargo.lock` |
| Modify | `docs/performance.md`, `docs/performance/results.md`, `docs/performance/contenders.md` |
| Modify | `docs/std/README.md`, `docs/std/text.md`, `mkdocs.yml` |
| Modify | `docs/rationale/the-standard-library.md`, `docs/rationale/the-simdutf-binding.md` |
| Modify | `docs/tour/input-output-and-text.md`, `docs/tour/tests-and-benchmarks.md` |
| Modify | `docs/from-c/text-memory-and-containers.md` |
| Modify | `docs/releases.md`, `README.md`, `ROADMAP.md` |
| Modify | `.agents/ssot/README.md`, `.agents/ssot/errors.md`, `.agents/ssot/std-simdutf.md` |
| Modify, generated | `docs/api/README.md`, `docs/api/std/error.md`, `docs/api/std/text/simdutf.md` |

---

## Expected Behaviour

The tables of `## Architecture Decisions` are test rows too: each row of the hex, URL and base64 tables goes into a table-driven test. "std" cases go into `tests/std`, "simdutf" cases into `tests/simdutf`.

| Case | Expected | Where |
|---|---|---|
| RFC 4648 section 10, base64: ``, `f`, `fo`, `foo`, `foob`, `fooba`, `foobar` | ``, `Zg==`, `Zm8=`, `Zm9v`, `Zm9vYg==`, `Zm9vYmE=`, `Zm9vYmFy`, and back | std |
| the same with `BASE64_NO_PADDING` | the same without `=`, and back | std |
| RFC 4648 section 10, base16, `.upper = true` | ``, `66`, `666F`, `666F6F`, `666F6F62`, `666F6F6261`, `666F6F626172`, and back | std |
| `to_hex` without `upper` | `666f6f` for `foo` | std |
| round trip of random bytes, every length from 0 to 100, in both hex cases, all four alphabets and all three URL parts | the bytes come back; the length written is what the `_length` function gives | std |
| hex: each of the 256 bytes at each of 34 positions of an otherwise valid text of 34 digits | fails exactly when `ascii::is_hex_digit` is false | std |
| URL: each of the 256 bytes alone, and at each position of 33 letters | the same escape for that byte in both, for each part | std |
| base64: a bad character at each position of a valid text of 24 digits | `INVALID_BASE64` | std |
| base64 with a line break after every 76 digits, 300 bytes of data | decodes to the data | std |
| `from_url` with `%` as the last, and the last but one, character of texts of 16 and 17 characters | `INVALID_ESCAPE`, nothing read past the text | std |
| each decoder in place | the same result as into another buffer | std |
| every function with `out` 32 bytes longer than its least room and filled with 0x5A; decoders with valid and invalid texts | the 32 bytes after the least room are unchanged | std |
| empty views with null `data`, and an empty `out` with null `data` | 0 bytes, success, no UBSan report | std |
| `out` one byte too short, for each of the six functions | aborts; `test::expect_abort` with the file, line, both lengths | std |
| overlapping `out` for an encoder, and shifted by one for a decoder | aborts in a debug build | std |
| builder methods after other text; with empty input | the text is appended; nothing changes | std |
| builder over a buffer of 5 bytes with `mem::failing`: `append_url("a b", URL_COMPONENT)` | fits exactly, `a%20b` | std |
| the same with 4 bytes | keeps `OUT_OF_MEMORY`, text unchanged | std |
| 200,000 random texts of up to 60 characters from digits, both alphabets' marks, `=`, whitespace, `\v` and `!`, from a fixed seed, with all four alphabets | count, code and bytes equal simdutf's | simdutf |
| random bytes of every length from 0 to 100, all four alphabets | `to_base64` and `to_base64_length` equal simdutf's | simdutf |
| `encoding::Base64 a = simdutf::BASE64_URL;` | compiles, and works with both modules | simdutf |

A test that calls `test::expect_abort` ends there, so each abort case is a test of its own. An overlap test starts with `if (!test::debug_checks())`, then `test::skip("built without asserts"); return;`, as `mem_test.cove`'s assert tests do.

---

## Verification

- Size: `grep -cvE '^\s*(//.*|/\*\*.*|\*|\* .*|\*/)?$' lib/std/encoding.cove` prints at most 420, and `wc -l` at most 1,150.
- `git diff --stat main -- src` prints nothing.
- `grep -rn 'enum Base64' lib/std` prints one line, in `encoding.cove`.
- `make test ONLY='std* simdutf api*'` while working, then `make test` once at the end. `make test-checked` is not needed, since nothing under `src/` changes.
- `make docs` passes.
- `python3 tools/docs/prose_check.py docs/std/encoding.md` lists no paragraph over 150 words and no sentence over 40.

---

## Documentation Impact

Write by [WRITING.md](../WRITING.md): short sentences, one idea in each.

- **`docs/std/encoding.md`,** new. It leads with this example, which prints `https://example.org/search?q=fish%20%26%20chips`, then `2 bytes, wP4=`:

    ```cove
    // link.cove
    import std::encoding;
    import std::error { Error };
    import std::io;
    import std::string { Builder, Str };

    int main() {
        Builder link = {};
        defer link.free();
        link.append("https://example.org/search?q=");
        link.append_url("fish & chips", encoding::URL_COMPONENT);
        io::printf("%s\n", link.data());

        char bytes[8];
        size_t n, Error e = encoding::from_hex("c0fe", bytes);

        if (e.failed()) {
            io::printf("%s\n", e.message());

            return 1;
        }

        char text[8];
        size_t len = encoding::to_base64((Str){ bytes, n }, text, encoding::BASE64);
        io::printf("%zu bytes, %.*s\n", n, (int)len, text);

        return 0;
    }
    ```

    Its sections: the room `out` needs, with decoding in place; hex; URL text, with both tables and the advice to split first; base64, with the table of what it accepts, and when to use simdutf instead. It says that a segment `.` or `..` stays as it is, and that browsers treat both as directories, so a program that builds paths from foreign text rejects them.
- **`docs/std/README.md`:** a line after `std::text`'s. **`mkdocs.yml`:** `std/encoding.md` after `std/text.md`.
- **`docs/std/text.md`:** in the simdutf section, `Base64` is `std::encoding`'s type, and that module does the same work without the library.
- **`docs/rationale/the-standard-library.md`:** a line in the list, and under "Not chosen" a decoder that passes a damaged `%` through, and SIMD base64 beside simdutf. **`docs/rationale/the-simdutf-binding.md`:** one sentence on the shared enum.
- **`docs/tour/input-output-and-text.md`:** one item for the module. **`docs/tour/tests-and-benchmarks.md:44`:** its name in the list.
- **`docs/from-c/text-memory-and-containers.md`:** a row: a loop of `sprintf(out + 2 * i, "%02x", p[i])` becomes `encoding::to_hex(data, out)`.
- **`docs/releases.md`:** under Unreleased, replace `Nothing yet.` with a line on the module and its two error codes.
- **`README.md:101`:** `std::encoding` in the list of modules.
- **`ROADMAP.md`:** line 5 names the module. Line 126 says Done and names this plan. In line 330, `std::encoding` is done.
- **`.agents/ssot/std-encoding.md`,** new, with an index line in `.agents/ssot/README.md` after "Formatting and parsing numbers": the user's decisions of `## Architecture Decisions`, this plan's choices, and what is left out. **`errors.md`:** the two codes. **`std-simdutf.md`:** the shared enum.

---

## Potential Challenges

- **Other work in the same files.** The `std::json` plan may add error codes too, and the main tree holds uncommitted changes to `.agents/ssot/README.md`. Take the next free codes, and keep both sides' lines in a conflict.
- **A plain `char` is unsigned on AArch64.** Cast to `unsigned char` before shifting or indexing a table. The QEMU runs catch a mistake.
- **`uint8_t` arithmetic in vectors wraps.** The range tests rely on it: `v - '0' <= 9` is false for bytes below `'0'` because they wrap to large values.
- **An `inline` function cannot use a `static` one of its module** (spec 7.5). The twins and the builder methods are therefore not `inline`.
- **Null plus zero.** `text.data + 0` with a null `data` is undefined in C23. Reach pointers only inside loops that run for a non-empty input.

---

## Critical Files

- [lib/std/text/simdutf.cove](../lib/std/text/simdutf.cove): the names and the base64 contract to match.
- [lib/std/text/utf8.cove](../lib/std/text/utf8.cove): `encode` and `_encode`, a function with a twin.
- [lib/std/fmt.cove:1376](../lib/std/fmt.cove#L1376): an impl on `Builder` in another module.
- [lib/std/text/ascii.cove](../lib/std/text/ascii.cove): portable vectors, and the shape of a small module.
- [bench/compare/source/text_test.cove](../bench/compare/source/text_test.cove): the form of a comparison.
- [docs/conventions/doc-comments.md](../docs/conventions/doc-comments.md), [docs/conventions/examples-and-markdown.md](../docs/conventions/examples-and-markdown.md) and [docs/conventions/functions-and-errors.md](../docs/conventions/functions-and-errors.md).
- [.agents/ssot/std-simdutf.md](../.agents/ssot/std-simdutf.md), [.agents/ssot/errors.md](../.agents/ssot/errors.md) and [.agents/ssot/simd-in-std.md](../.agents/ssot/simd-in-std.md).

---

## Non-Goals

- **Splitting or building a whole URL, and reading a query string into pairs.** That is a parser's work, and `Str::cut` splits a query.
- **Strict base64,** which would refuse whitespace, missing padding and non-zero unused bits. The simdutf binding has none either.
- **Writing base64 with line breaks,** and base32. Nobody has asked for them.
- **Encoding or decoding in pieces, and `Writer` methods.** A program can encode in chunks of 3 bytes for base64, and of any size for the others.
- **The position of a fault.** The simdutf binding leaves it out too.
- **SIMD base64 and target files.** Decided by the user for now; a later plan may add them.
- **HTML, JSON or C string escapes.** They belong to the modules of those formats.

---

## Notes

[^prototype]: The prototype was written in Cove against `main` at 8dd572acc and is not kept. It passed under UBSan in debug and in release. Its base64 decoder gave simdutf 9.5.1's count, code and bytes for 3 million random texts with each of the four alphabets, half of them decoded in place.

[^one-module]: Submodules `hex`, `url` and `base64` were considered. The base64 names are simdutf's, so a submodule would give `base64::to_base64`, and the shared names are worth more than shorter ones: a program switches to simdutf by its import line. Three modules would also mean three module doc comments and three API pages for nine functions. An unused function costs a release build nothing, since link-time optimization drops it.

[^url-others]: What others keep unescaped besides letters and digits. Go's `url.PathEscape`: `-_.~$&+=:@`. Go's `url.QueryEscape`: `-_.~`, a space becoming `+`. JavaScript's `encodeURIComponent`: `-_.!~*'()`. Browsers' form encoding: `*-._`, so it escapes `~`. Zig's `std.Uri`: the unreserved characters and `!$&'()*+,;=:@/` in a path, and `?` too in a query. Rust's `percent-encoding` takes a set from the caller. Zig's query rule leaves `&`, `=` and `+` alone, so a value that holds one changes the query's meaning. Every decoder reads this module's output alike, `~` in form data included. A set chosen by the caller was rejected: each program would have to know the RFC, and a wrong set is a security fault.

[^bad-percent]: Passing a damaged escape through cannot fail, which suits a browser. A program that receives `100%` or a text cut inside an escape should learn that it is damaged. One that wants the browser's behaviour can fall back to the text as it stands when the call fails.

[^lenient]: Go accepts non-zero unused bits unless `Strict()` is asked for, skips only line breaks, and has separate encodings with and without padding. Rust's `base64` crate and Zig refuse non-zero unused bits and whitespace by default. Matching simdutf means that a program gets the same answers after changing its import line, which `.agents/ssot/errors.md` planned for: "an accelerator and its portable partner report the same errors".

[^codes]: `INVALID_ENCODING` (4) could have served hex and URL text without a new code. But its text, `invalid encoding`, tells a program's user less, and its comment ties it to UTF-16 and UTF-32. A code costs one enumerator and one table entry.

[^simd]: The figures are medians from `cove test --bench` in the release profile and from a small Rust program with fat LTO, taken on 2026-12-31. The Cove base64 rows were measured at least three times and the rest twice, and the Rust ones once, so differences below about 10 % mean nothing. simdutf is 19 to 22 times faster at base64. Reaching that needs a byte shuffle by indexes known only at run time, which vector types cannot express, so it takes target files with SSSE3 or AVX2 and Neon kernels, chosen at run time. That is the work simdutf already does, for more processors.

---

## Implementation Notes

- **The full runs are left to the coordinator.** This plan was implemented beside `std-json`. The full `make test` and `make bench-compare` of steps 5 and 8 run once, on the two branches joined. `docs/performance/results.md` is unchanged for that reason. The benchmark was built here with every contender, and its tests that the answers are the same pass with both flag sets. cglm is not installed on this machine, so they ran in a copy of the project without the matrix works.
- **`lib/std/encoding.cove` has 1,322 lines, over the 1,150 of the plan.** The 413 lines of code are within the 420, and `lib/` grows by 417 of the 430. The rest is doc comments: the layout with parameters, returns, cost and an example for each public name takes more lines than the plan estimated.
- **`from_url` steps by 16 or 64 characters after an escape.** The plan tried a vector again after every 16. On text dense with escapes that took 1.27 to 1.3 times as long as Rust's crate and Zig. Now 64 characters go one at a time while vectors with an escape follow each other, and `from_url` is faster than both. The same change gave `to_url` no clear gain, so it keeps the plan's form.
- **`from_base64` tests both lengths in each step, as sketched.** It takes 1.07 to 1.10 times as long as the Rust crate, and the plan asked for the other form only above 1.1 with both flag sets.
- **Writing one escape is a function of its own, `escape`,** since `_to_url` was too long with it.
- **The `static_assert`s in `simdutf.cove` cast `Base64` to simdutf's enum.** Without the cast, clang warns of a comparison between two enums.
- **Overlap is checked in every build (audit, round 1).** The plan had an assert, and promised that a release build writes only inside `out`. That was false: `to_url` and `from_base64` measure the room from the text, then read text they have overwritten, and wrote 15 bytes into 11 and 6 into 4. One helper, `check_overlap`, now holds the rule for all six functions and aborts with the caller's line. It runs before the first write, right after the check of the length, so what was measured is what is read. The builder methods pass it, since their room starts after the builder's text. The tests `…_refuses_…` in `encoding_test.cove` run without asserts too, and failed in a release build before the fix.
- **More pages than the plan listed.** `docs/api/std/string.md` changed when it was generated, since its `Builder` links to the new methods. `docs/std/string.md`, `docs/performance/how-it-measures.md` and the doc comment of `slice::_short_failed` listed what the module adds to.
