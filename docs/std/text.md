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
        rest = rest[n:];
    }

    io::printf("%zu bytes, %zu code points, %zu ASCII letters\n", text.len, utf8::count(text), letters);

    return 0;
}
```

It prints `14 bytes, 12 code points, 8 ASCII letters`.

## std::text::utf8

`import std::text::utf8;` passes on `uint32_t`, the type of a code point, and `size_t`, unqualified and as
`utf8::uint32_t` and `utf8::size_t`, and `Str` as `utf8::Str`, with its methods.

[The `std::text::utf8` reference](../api/std/text/utf8.md) gives each name and function with what it does and costs.

- Only functions that check their input or produce valid UTF-8 make a `Utf8`: today `validate`, and
  `std::text::simdutf`'s `from_utf16` and `from_utf32`, whose output is valid by construction. Cove cannot stop other
  code from writing `(Utf8){ … }`, so do not. When `validate` fails, the `Utf8`'s `len` is the offset of the first
  invalid byte, as Rust's `valid_up_to`.
- `is_valid` only answers yes or no. It is faster for short texts that are all ASCII, which it tests in place, 8 bytes at
  a time, before it calls `validate`.
- A literal never becomes a `Utf8` by itself; `utf8::validate("…")` checks it
  ([spec 7.7](../spec/7-7-string-literals-as-str.md)).
- `==`, `<` and the other comparisons compare a `Utf8`'s bytes with another `Utf8`, a `Str`, a `String` or a literal,
  through its `as_str()` ([spec 8.8](../spec/8-generics.md#88-operator-traits)); for valid UTF-8, byte order is code
  point order.
- A `Utf8` passes as its bytes where a function declares a `Str` parameter, `ascii::trim(u)`
  ([spec 7.7](../spec/7-7-string-literals-as-str.md)).
- `slice` and `slice_from` give a `Str`, since a slice at an arbitrary byte may not be valid UTF-8. A `Utf8` has no `[]`:
  `u.bytes[i]` is one byte of it, checked.
- Valid means Unicode's well-formed byte sequences (Unicode 15.0, Table 3-7): no overlong forms, no surrogates,
  nothing above U+10FFFF. `decode` gives `(utf8::REPLACEMENT, 1)` for an invalid or truncated sequence, so a caller
  that skips one byte at a time sees each bad byte once, and `(utf8::REPLACEMENT, 0)` for an empty `s`, as Go's
  `utf8.DecodeRune`. A real U+FFFD in the input decodes as `(0xFFFD, 3)`.
- `count` counts the bytes that do not continue a sequence, which is the number of code points only for valid UTF-8,
  so it takes a `Utf8`.
- `encode` writes into a `Slice<char>` of at least `utf8::ENCODE_BUFFER_SIZE` bytes, 4, also for a code point that takes
  fewer. A shorter one prints the line of the call and aborts, in every build. So a loop that encodes straight into a
  text of exact size needs 3 bytes to spare at its end, or a `char` array of 4 bytes between.
- `encode` writes U+FFFD for a surrogate or a value above U+10FFFF.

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
| `import std::text::utf8;` | `import std::text::simdutf as utf8;` | `utf8::validate` and `utf8::count` run simdutf; `utf8::decode`, `utf8::encode`, `utf8::ENCODE_BUFFER_SIZE`, `utf8::REPLACEMENT` and `utf8::Utf8` are the same declarations as before |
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

[The `std::text::simdutf` reference](../api/std/text/simdutf.md) gives each name and function with what it costs.

- The room `out` needs: `to_utf16_length(text)` code units for `to_utf16`, `count(text)` code points for `to_utf32`,
  `from_utf16_length(units)` bytes for `from_utf16`, `4 * units.len` bytes for `from_utf32` (simdutf does not promise its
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
- `Base64` and its values are [`std::encoding`](encoding.md)'s, which this module passes on. `std::encoding` has the
  same base64 functions, with the same answers, without the library, and [says when to use
  which](encoding.md#when-to-use-simdutf).
- `import std::text::simdutf::raw;` reaches simdutf's C names (`raw::simdutf_validate_utf8`, …). It also holds the
  link flags: the package, then the C++ runtime (`-lstdc++`) after it, which a static `libsimdutf.a`, written in C++,
  needs.

## std::text::ascii

`import std::text::ascii;` passes on `Str` as `ascii::Str`, the type `trim` returns, with its methods.

[The `std::text::ascii` reference](../api/std/text/ascii.md) gives each function with what it does and costs.

- The functions take `char` and accept any byte, a negative `char` or a UTF-8 byte included, which is not
  undefined behaviour here. Unlike `ctype.h`, the result never depends on the locale, and a byte above 0x7F is in no
  class and keeps its case.
