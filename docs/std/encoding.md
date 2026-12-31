# std::encoding

[The standard library](README.md)

`std::encoding` writes bytes as text and reads them back: hexadecimal, URL (percent) encoding and base64. It is written
in Cove and needs no library.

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

It prints `https://example.org/search?q=fish%20%26%20chips`, then `2 bytes, wP4=`.

[The `std::encoding` reference](../api/std/encoding.md) lists each function with what it does and costs.

## Two forms

- `to_hex`, `to_base64` and `to_url` write into a buffer of yours, and `from_hex`, `from_base64` and `from_url` read
  text back into one. They allocate nothing and return the number of bytes written. None adds a null byte.
- `append_hex`, `append_base64` and `append_url` append to a `string::Builder`, which grows as needed and keeps its
  first failure ([std::string](string.md)). A builder over a fixed array with `mem::failing` never allocates.

There is no builder form for reading. The bytes are never longer than their text, so a buffer as long as the text is
always enough.

A reading function that fails returns 0 and an `Error` in domain `STD`. The position of the fault is not returned.

| Function | Error |
| --- | --- |
| `from_hex` | `INVALID_HEX` |
| `from_base64` | `INVALID_BASE64` |
| `from_url` | `INVALID_ESCAPE` |

## The room `out` needs

| Function | Least `out.len` | Bytes written |
| --- | --- | --- |
| `to_hex` | `2 * data.len` | exactly that |
| `from_hex` | `text.len / 2` | exactly that |
| `to_base64` | `to_base64_length(data.len, alphabet)` | exactly that |
| `from_base64` | `from_base64_length(text)` | that or fewer |
| `to_url` | `to_url_length(text, part)`, at most `3 * text.len` | exactly that |
| `from_url` | `text.len` | that or fewer |

- A shorter `out` is a mistake in the program, so every build prints the line of the call and aborts:
  `main.cove:9: the buffer has length 3 and needs at least 4`. This check comes before anything is written.
- No function writes past its least room, however long `out` is.
- `from_hex`, `from_base64` and `from_url` work in place: `out` may start at the text's first byte. The text is then
  overwritten, also when the call fails.
- Any other overlap of the input and `out` is a mistake, and every build prints the line of the call and aborts:
  `main.cove:9: the buffer overlaps the input`.

## Hexadecimal

`to_hex` writes the digits `a` to `f`, or `A` to `F` with `.upper = true`. `from_hex` takes both cases, mixed too, and
skips nothing:

| Text | `from_hex` gives |
| --- | --- |
| `c0FE` | the bytes C0 FE |
| (empty) | 0 bytes, success |
| `abc` | `INVALID_HEX` |
| `0x12` | `INVALID_HEX` |
| `12 34` | `INVALID_HEX` |

## URL text

Some characters have a meaning in a URL, such as `/`, `?` and `&`. A text that holds one would end its part of the URL
early, so `to_url` writes such a character as `%` and two hexadecimal digits. Every part keeps ASCII letters, digits,
`-`, `.`, `_` and `~`, and every other byte is escaped. `UrlPart` says where the text goes, which decides the space and
the `/`:

| `UrlPart` | Use | Space | `/` |
| --- | --- | --- | --- |
| `URL_COMPONENT` | one path segment, a query name or value, a fragment | `%20` | `%2F` |
| `URL_PATH` | a whole path, whose slashes separate segments | `%20` | `/` |
| `URL_FORM` | a name or value of a submitted form (`application/x-www-form-urlencoded`) | `+` | `%2F` |

| Text | `URL_COMPONENT` | `URL_PATH` | `URL_FORM` |
| --- | --- | --- | --- |
| `a b/c` | `a%20b%2Fc` | `a%20b/c` | `a+b%2Fc` |
| `1+1=2` | `1%2B1%3D2` | `1%2B1%3D2` | `1%2B1%3D2` |
| `~é*` | `~%C3%A9%2A` | `~%C3%A9%2A` | `~%C3%A9%2A` |

`to_url` takes one part, not a whole URL, whose `:` and `?` it would escape.

`from_url` reads a part back:

| Text | `URL_COMPONENT`, `URL_PATH` | `URL_FORM` |
| --- | --- | --- |
| `a%20b` | `a b` | `a b` |
| `a+b` | `a+b` | `a b` |
| `%2b` | `+` | `+` |
| `é b`, not escaped | unchanged | unchanged |
| `%00` | one null byte | one null byte |
| `100%`, `%4`, `%zz` | `INVALID_ESCAPE` | `INVALID_ESCAPE` |

- Split a URL first, and decode each part after. `a%2Fb` is one segment, and decoding it first makes two.
- The result is bytes. It may hold a null byte or invalid UTF-8, which `utf8::validate` finds ([std::text](text.md)).
- A segment `.` or `..` stays as it is, and browsers treat both as directories. A program that builds a path from text
  it does not trust must reject them.

## Base64

`Base64` names the alphabet and the padding:

| Alphabet | Last two digits | Padded with `=` | Bytes FB FF |
| --- | --- | --- | --- |
| `BASE64` | `+` `/` | yes | `+/8=` |
| `BASE64_URL` | `-` `_` | no | `-_8` |
| `BASE64_NO_PADDING` | `+` `/` | no | `+/8` |
| `BASE64_URL_PADDED` | `-` `_` | yes | `-_8=` |

`from_base64` follows the web's forgiving rule, WHATWG's forgiving-base64:

- Padding may be left out with every alphabet. If any `=` is there, the count must be right.
- Tabs, line feeds, form feeds, carriage returns and spaces are skipped anywhere.
- Bits of the last digit that no byte uses are ignored.
- The digits of the other alphabet are refused.

| Text, with `BASE64` | Result | Why |
| --- | --- | --- |
| `YQ==`, `YQ` | `a` | padding is optional |
| `YQ= =`, `Y W Jj` | `a`, `abc` | whitespace is skipped |
| `YR==` | `a` | the unused bits of `R` are ignored |
| `YQ=` | `INVALID_BASE64` | one `=` where two belong |
| `YWJj====`, `=` | `INVALID_BASE64` | padding where none belongs |
| `YQ==YQ==` | `INVALID_BASE64` | text after the padding |
| `Y` | `INVALID_BASE64` | one digit holds no whole byte |
| `-_8=` | `INVALID_BASE64` | the other alphabet |

So several texts give the same bytes. A program that compares or signs base64 must compare the decoded bytes.

### When to use simdutf

`std::text::simdutf` has the same base64 functions with SIMD code for each processor. For 4 KiB on a Ryzen 9 7900 they
write about 18 times and read about 13 times as fast. They need the simdutf library
([std::text](text.md#stdtextsimdutf)). Use them in a program that handles much base64.

The two modules share the type `Base64` and give the same answers, so a program switches by its import line. Three
things differ in simdutf's functions:

- `out` is a `char *`, and its length is not checked. An array passes to both, and a `Slice` as `out.data`.
- Decoding in place is not promised.
- There are no `Builder` methods.
