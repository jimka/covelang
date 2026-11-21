# std::text

[The standard library](README.md)

`std::text` is what interprets the bytes of a `Str` ([std::string](string.md)) as characters. `std::text::utf8`
checks, decodes, encodes and counts UTF-8, and `std::text::ascii` has ASCII classes and case that ignore the locale.
Neither re-exports `Str`: import `std::string` for `view` and for `Str`'s methods. `std::text` has no module of its
own, only these two submodules (spec 2.6).

```cove
// letters.cove
import std::io;
import std::string { Str };
import std::text::utf8;
import std::text::ascii;

int main() {
    utf8::Utf8 text, bool ok = utf8::validate("Grüße, World");

    if (!ok) {
        return 1;
    }

    size_t letters = 0;

    for (Str rest = text.bytes; rest.len > 0;) {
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

`import std::text::utf8;` passes on `uint32_t`, the type of a code point, unqualified and as `utf8::uint32_t`.

| Name | What it is |
| --- | --- |
| `utf8::Utf8` | bytes `validate` found valid: `struct Utf8 { compose Str bytes; }`, so `len`, `data` and every `Str` method are promoted |
| `utf8::REPLACEMENT` | `0xFFFD`, U+FFFD REPLACEMENT CHARACTER |

| Function | Does | Cost |
| --- | --- | --- |
| `decode(s)` | the first code point of `s` and its length in bytes: `uint32_t c, size_t n = utf8::decode(s);` | inline; reads at most 4 bytes |
| `validate(s)` | the longest valid prefix of `s` as a `Utf8`, and whether it is all of `s` | one pass over `s`, no allocation |
| `count(text)` | the code points of `text` | one pass, one compare per byte |
| `encode(c, out)` | writes `c` to `out` as 1 to 4 bytes and returns how many | inline; at most 4 stores |

- Only `validate` makes a `Utf8`; Cove cannot stop other code from writing `(Utf8){ … }`, so do not. On failure,
  the `Utf8`'s `len` is the offset of the first invalid byte, as Rust's `valid_up_to`.
- A literal never becomes a `Utf8` by itself; `utf8::validate("…")` checks it
  ([spec 7.7](../spec.md#77-string-literals-as-str)).
- A promoted `Str` method on a `Utf8` needs `import std::string;` in the calling file (spec 5.2, 3.5). `slice` gives a
  `Str`, since a slice at an arbitrary byte may not be valid UTF-8.
- Valid means Unicode's well-formed byte sequences (Unicode 15.0, Table 3-7): no overlong forms, no surrogates,
  nothing above U+10FFFF. `decode` gives `(utf8::REPLACEMENT, 1)` for an invalid or truncated sequence, so a caller
  that skips one byte at a time sees each bad byte once, and `(utf8::REPLACEMENT, 0)` for an empty `s`, as Go's
  `utf8.DecodeRune`. A real U+FFFD in the input decodes as `(0xFFFD, 3)`.
- `count` counts the bytes that do not continue a sequence, which is the number of code points only for valid UTF-8,
  so it takes a `Utf8`.
- `encode` needs room for 4 bytes at `out`, and writes U+FFFD for a surrogate or a value above U+10FFFF.

## std::text::ascii

| Function | Does | Cost |
| --- | --- | --- |
| `is_digit(c)`, `is_upper(c)`, `is_lower(c)`, `is_alpha(c)`, `is_alnum(c)`, `is_hex_digit(c)` | the ASCII class of `c` | inline; one to four compares |
| `is_space(c)` | space and `\t \n \v \f \r`, as `isspace` in the `"C"` locale | inline; two compares |
| `to_upper(c)`, `to_lower(c)` | `c` with an ASCII letter's case changed, else `c` | inline; one or two compares |
| `equals_ignore_case(a, b)` | same length and same bytes ignoring ASCII case | one pass, no allocation |
| `trim(s)` | `s` without leading and trailing ASCII whitespace | one scan from each end |

- The functions take `char` and accept any byte, a negative `char` or a UTF-8 byte included, which is not
  undefined behaviour here. Unlike `ctype.h`, the result never depends on the locale, and a byte above 0x7F is in no
  class and keeps its case.
