# std::text

[The standard library](README.md)

`std::text` is what interprets the bytes of a `Str` ([std::string](string.md)) as characters. `std::text::utf8`
checks, decodes, encodes and counts UTF-8, `std::text::ascii` has ASCII classes and case that ignore the locale, and
`std::text::simdutf` binds the simdutf library for faster UTF-8 checks and counts, UTF-16, UTF-32 and base64; only
it needs a library beyond the C library, simdutf. `std::text::utf8` and `std::text::ascii` pass on `Str`, with its
methods, and `std::text::simdutf` passes on whatever `utf8` passes on; import `std::string` for `view` and `String`.
`std::text` has no module of its own, only these three submodules (spec 2.6).

```cove
// letters.cove
import std::io;
import std::text::utf8;
import std::text::ascii;

int main() {
    utf8::Utf8 text, bool ok = utf8::validate("Grüße, World");

    if (!ok) {
        return 1;
    }

    size_t letters = 0;

    for (utf8::Str rest = text.bytes; rest.len > 0;) {
        uint32_t c, size_t n = utf8::decode(rest);
        letters += c < 0x80 && ascii::is_alpha((char)c);
        rest = rest.slice(n, rest.len);
    }

    io::printf("%zu bytes, %zu code points, %zu ASCII letters\n", text.len, utf8::count(text), letters);

    return 0;
}
```

It prints `14 bytes, 12 code points, 8 ASCII letters`.

## std::text::utf8

`import std::text::utf8;` passes on `uint32_t`, the type of a code point, and `size_t`, unqualified and as
`utf8::uint32_t` and `utf8::size_t`, and `Str` as `utf8::Str`, with its methods.

| Name | What it is |
| --- | --- |
| `utf8::Utf8` | bytes known to be valid UTF-8, from `validate` or a conversion to UTF-8 of `std::text::simdutf`: `struct Utf8 { compose Str bytes; }`, so `len`, `data` and every `Str` method are promoted |
| `utf8::REPLACEMENT` | `0xFFFD`, U+FFFD REPLACEMENT CHARACTER |

| Function | Does | Cost |
| --- | --- | --- |
| `decode(s)` | the first code point of `s` and its length in bytes: `uint32_t c, size_t n = utf8::decode(s);` | inline; reads at most 4 bytes |
| `validate(s)` | the longest valid prefix of `s` as a `Utf8`, and whether it is all of `s` | one pass over `s`, no allocation: 64-byte blocks, on x86-64 SSE2 for ASCII and Keiser–Lemire with SSSE3 or AVX2, the widest the processor runs, a test of its features, which the runtime library reads once at startup, per call of the kernel, unless the flags enable AVX2 or the build defines `COVE_STD_NO_RUNTIME_SIMD`, which make it the widest the flags enable; on AArch64 Neon; elsewhere 8-byte words, 32 bytes a step, for ASCII; and the decoder for the rest |
| `count(text)` | the code points of `text` | one pass: on x86-64 from 32 bytes, 128 bytes a step in AVX2 where the flags enable it, or, unless the build defines `COVE_STD_NO_RUNTIME_SIMD`, where the processor has it, at a test of its features, which the runtime library reads once at startup, per call ([Instruction sets](../build/compiling.md#instruction-sets)); otherwise 16 bytes a step in portable vectors, then 8-byte words |
| `encode(c, out)` | writes `c` to `out` as 1 to 4 bytes and returns how many | inline; at most 4 stores |

- Only functions that check their input or produce valid UTF-8 make a `Utf8`: today `validate`, and
  `std::text::simdutf`'s `from_utf16` and `from_utf32`, whose output is valid by construction. Cove cannot stop other
  code from writing `(Utf8){ … }`, so do not. When `validate` fails, the `Utf8`'s `len` is the offset of the first
  invalid byte, as Rust's `valid_up_to`.
- A literal never becomes a `Utf8` by itself; `utf8::validate("…")` checks it
  ([spec 7.7](../spec/7-7-string-literals-as-str.md)).
- `slice` gives a `Str`, since a slice at an arbitrary byte may not be valid UTF-8.
- Valid means Unicode's well-formed byte sequences (Unicode 15.0, Table 3-7): no overlong forms, no surrogates,
  nothing above U+10FFFF. `decode` gives `(utf8::REPLACEMENT, 1)` for an invalid or truncated sequence, so a caller
  that skips one byte at a time sees each bad byte once, and `(utf8::REPLACEMENT, 0)` for an empty `s`, as Go's
  `utf8.DecodeRune`. A real U+FFFD in the input decodes as `(0xFFFD, 3)`.
- `count` counts the bytes that do not continue a sequence, which is the number of code points only for valid UTF-8,
  so it takes a `Utf8`.
- `encode` needs room for 4 bytes at `out`, and writes U+FFFD for a surrogate or a value above U+10FFFF.

`validate` asks the leaf `std::text::utf8::scan` how much of the text is known valid, then decodes the rest. On x86-64
the leaf tests whole 64-byte blocks for ASCII with SSE2, and from the first block that is not all ASCII runs John
Keiser's and Daniel Lemire's validator, simdutf's lookup algorithm, with AVX2 or SSSE3, the widest the processor runs:
each call asks the processor, unless the flags enable AVX2 (`-march=x86-64-v3` and later) or the build defines
`COVE_STD_NO_RUNTIME_SIMD`, which make the kernel a constant, the one the flags enable
([Instruction sets](../build/compiling.md#instruction-sets)). On AArch64 it runs the same validator with Neon over every whole
block. Either way, the decoder sees only the bytes past the last whole block, or those from the block of the first
error to the error, except on x86-64 without a kernel, on a processor without SSSE3 or in a build that defines
`COVE_STD_NO_RUNTIME_SIMD` with flags below SSSE3, where it decodes every block that is not all ASCII. Elsewhere the
leaf tests ASCII in 8-byte words, 32 bytes a step, and the last 8 bytes overlapping the words before, so an ASCII text
of 8 bytes or more is known valid whole. `count` is the leaf's too: on x86-64, from 32 bytes, an AVX2 loop where the
validator's kernel is AVX2, chosen in the same way; elsewhere, and below 32 bytes, portable vectors, then 8-byte
words, the last overlapping the words before. `std::text::utf8::scan::portable` is the portable code on any target.

## std::text::simdutf

`std::text::simdutf` is a facade over [simdutf](https://github.com/simdutf/simdutf)'s C API, which chooses SIMD code for
the processor it runs on. Its import line requires `simdutf >= 9.5` of pkg-config, so an older simdutf is an error that
names the requirement, and no version with the C API is in Ubuntu 24.04's packages: [Packages](../build/projects.md#packages)
says how to build it. A program that never imports the module never needs the library, and nothing else in std imports
it.

Its `validate` and `count` have `std::text::utf8`'s signatures and results, and it passes on utf8's other names, the
same declarations, so a program switches with one import:

| Before | After | What changes |
| --- | --- | --- |
| `import std::text::utf8;` | `import std::text::simdutf as utf8;` | `utf8::validate` and `utf8::count` run simdutf; `utf8::decode`, `utf8::encode`, `utf8::REPLACEMENT` and `utf8::Utf8` are the same declarations as before |
| `import std::text::utf8 { validate, Utf8 };` | `import std::text::simdutf { validate, Utf8 };` | `validate` runs simdutf; `Utf8` is the same type |

`Utf8` is the same type, so a `Utf8` made by either module passes to the other.

```cove
import std::text::simdutf;

simdutf::Utf8 text, bool ok = simdutf::validate(bytes);
uint16_t units[64];

if (ok && simdutf::to_utf16_length(text) <= 64) {
    size_t n = simdutf::to_utf16(text, units);
}
```

| Name | What it is |
| --- | --- |
| `simdutf::Base64` | a base64 alphabet and padding: `BASE64` (RFC 4648 section 4, `+` and `/`, padded), `BASE64_URL` (section 5, `-` and `_`, not padded), `BASE64_NO_PADDING`, `BASE64_URL_PADDED` |
| `simdutf::Utf8`, `simdutf::REPLACEMENT`, `simdutf::decode`, `simdutf::encode`, `simdutf::Str`, `simdutf::size_t` | `std::text::utf8`'s, passed on |
| `simdutf::Error` | `std::error`'s `Error`, passed on, with `uint16_t` and `uint32_t` |

| Function | Does | Cost |
| --- | --- | --- |
| `validate(s)` | the longest valid prefix of `s` as a `Utf8`, and whether it is all of `s`, as `utf8::validate` | inline; one call of `simdutf_validate_utf8_with_errors`, one pass over `s` |
| `count(text)` | the code points of `text`, as `utf8::count` | inline; one call of `simdutf_count_utf8`, one pass over `text` |
| `to_utf16_length(text)` | the code units `to_utf16` writes | inline; one call of `simdutf_utf16_length_from_utf8`, one pass |
| `to_utf16(text, out)` | writes `text` as UTF-16 code units, returns how many | inline; one call of `simdutf_convert_valid_utf8_to_utf16le`, one pass |
| `to_utf32(text, out)` | writes `text` as code points, returns how many | inline; one call of `simdutf_convert_valid_utf8_to_utf32`, one pass |
| `from_utf16_length(units, n)` | room enough for `from_utf16`, exact for well-formed input | inline; one call of `simdutf_utf8_length_from_utf16`, one pass |
| `from_utf16(units, n, out)` | writes `n` UTF-16 code units as UTF-8: `(Utf8, Error)` | inline; one call of `simdutf_convert_utf16_to_utf8_with_errors`, one pass |
| `from_utf32(units, n, out)` | writes `n` code points as UTF-8: `(Utf8, Error)` | inline; one call of `simdutf_convert_utf32_to_utf8_with_errors`, one pass |
| `from_utf16_length_slice(units)`, `from_utf16_slice(units, out)`, `from_utf32_slice(units, out)` | as `from_utf16_length`, `from_utf16` and `from_utf32`, on the elements of a `Slice<const uint16_t>` or `Slice<const uint32_t>`, to which an array converts | as those |
| `to_base64_length(n, alphabet)` | the bytes `to_base64` writes for `n` bytes | inline; constant time |
| `to_base64(data, out, alphabet)` | writes `data` as base64, returns how many bytes, with no null | inline; one call of `simdutf_binary_to_base64`, one pass |
| `from_base64_length(text)` | room enough for `from_base64` | inline; constant time |
| `from_base64(text, out, alphabet)` | writes the bytes `text` stands for: `(size_t, Error)` | inline; one call of `simdutf_base64_to_binary`, one pass |

- The room `out` needs: `to_utf16_length(text)` code units for `to_utf16`, `count(text)` code points for `to_utf32`,
  `from_utf16_length(units, n)` bytes for `from_utf16`, `4 * n` bytes for `from_utf32` (simdutf does not promise its
  length of UTF-32 as UTF-8 as a bound for invalid input, and no code point takes more than 4 bytes),
  `to_base64_length(data.len, alphabet)` for `to_base64` and `from_base64_length(text)` for `from_base64`.
- A function given an empty `Str` or `Utf8` returns its empty result, `0` or a `Utf8` of length 0 that is valid,
  without calling simdutf, since simdutf's C API does not say that it takes a null pointer.
- Failures: UTF-16 or UTF-32 input that is not well formed, such as an unpaired surrogate or a value above U+10FFFF,
  gives an empty `Utf8` at `out` and `INVALID_ENCODING`; base64 that does not decode gives 0 and `INVALID_BASE64`
  ([std::error](error.md)). The offset of the bad unit is not returned; `std::text::simdutf::raw` has the calls that
  return it.
- UTF-16 is in the target's byte order, which is little-endian on every target Cove supports; the module checks that
  with a `static_assert`, so a big-endian target fails to compile rather than get swapped code units.
- `from_base64` takes padding or none and skips ASCII whitespace, WHATWG's forgiving-base64 (simdutf's loose last
  chunk); a character outside the alphabet, such as `-` or `_` with `BASE64`, a misplaced `=`, or one character left
  over fails.
- `import std::text::simdutf::raw;` reaches simdutf's C names (`raw::simdutf_validate_utf8`, …). It also holds the
  link flags: the package, then the C++ runtime (`-lstdc++`) after it, which a static `libsimdutf.a`, written in C++,
  needs.

## std::text::ascii

`import std::text::ascii;` passes on `Str` as `ascii::Str`, the type `trim` returns, with its methods.

| Function | Does | Cost |
| --- | --- | --- |
| `is_digit(c)`, `is_upper(c)`, `is_lower(c)`, `is_alpha(c)`, `is_alnum(c)`, `is_hex_digit(c)` | the ASCII class of `c` | inline; one to four compares |
| `is_space(c)` | space and `\t \n \v \f \r`, as `isspace` in the `"C"` locale | inline; two compares |
| `to_upper(c)`, `to_lower(c)` | `c` with an ASCII letter's case changed, else `c` | inline; one or two compares |
| `equals_ignore_case(a, b)` | same length and same bytes ignoring ASCII case | one pass, 16 bytes a step in portable vectors, no allocation |
| `trim(s)` | `s` without leading and trailing ASCII whitespace | one scan from each end |

- The functions take `char` and accept any byte, a negative `char` or a UTF-8 byte included, which is not
  undefined behaviour here. Unlike `ctype.h`, the result never depends on the locale, and a byte above 0x7F is in no
  class and keeps its case.
