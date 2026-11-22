# std::string

[The standard library](README.md)

`std::string` is byte strings, conventionally UTF-8, as in Go. `Str` is a view of bytes it does not own, and `String`
owns its bytes, is always null-terminated, and keeps up to `INLINE_CAPACITY` bytes inside the struct, so a short
`String` allocates nothing. `import std::string;` gives these names as `string::name`, and passes on `size_t`
unqualified and as `string::size_t`, with `export import std::libc::stddef { size_t };` (spec 2.2). `std::text`
([text.md](text.md)) works on `Str`.

```cove
// words.cove
import std::io;
import std::string { Str, String };

int main() {
    Str rest = "alpha,beta,gamma";
    String line = {};

    while (rest.len > 0) {
        Str word, Str after, _ = rest.cut(",");

        if (line.append(word).failed() || line.append_byte(' ').failed()) {
            line.free();

            return 1;
        }

        rest = after;
    }

    io::printf("%s(%zu bytes)\n", line.data(), line.len());
    line.free();

    return 0;
}
```

| Name | What it is |
| --- | --- |
| `Str` | a view: `data` points to `len` bytes, never assumed null-terminated; both fields are public |
| `String` | an owning byte string, null-terminated, 32 bytes on 64-bit targets; a zero-initialized `String` is empty |
| `INLINE_CAPACITY` | the bytes a `String` keeps inline: `4 * sizeof(size_t) - 2`, 30 on 64-bit targets |
| `NOT_FOUND` | what a search returns when it finds nothing: `SIZE_MAX` |
| `size_t` | `stddef.h`'s own, passed on |

| Function | Does | Cost |
| --- | --- | --- |
| `view(text)` | the view of the C string `text`, `(Str){ text, strlen(text) }`, for C strings; a literal converts by itself | inline; `strlen`, folded to a constant for a literal at `-O1` and above |

Methods of `Str`:

| Method | Does | Cost |
| --- | --- | --- |
| `as_str()` | the view itself | inline; a copy of two words |
| `equals(t)` | same length and same bytes | inline; a length compare, then `memcmp` |
| `compare(t)` | negative, 0 or positive, in byte order, a prefix first | inline; `memcmp` of the shorter length |
| `slice(start, end)` | bytes `start` to `end`; needs `start <= end <= len`, unchecked | inline; an add and a subtract |
| `starts_with(p)`, `ends_with(p)` | prefix or suffix test | inline; a compare, then `memcmp` |
| `find_byte(c)` | index of the first `c`, or `NOT_FOUND` | inline; `memchr` |
| `find(needle)` | index of the first match, or `NOT_FOUND`; an empty needle is found at 0 | `memchr` for the first byte, `memcmp` at each candidate; worst case `len * needle.len` |
| `contains(needle)` | `find(needle) != NOT_FOUND` | inline; `find` |
| `cut(sep)` | before, after, found: `Str key, Str value, bool found = line.cut("=");` | inline; `find` |

Methods of `String`:

| Method | Does | Cost | Result |
| --- | --- | --- | --- |
| `len()`, `capacity()` | bytes in use; bytes held before it must grow | inline; one branch on the tag | must use |
| `data()` | the bytes, null-terminated | inline; one branch on the tag | must use |
| `as_str()` | a view of the bytes in use | inline; one branch on the tag | must use |
| `reserve(n)` | capacity at least `n`; `false` and unchanged on failure | nothing if it fits; else exactly one `malloc` (leaving inline) or `realloc` of `n + 1` bytes | must use |
| `set_len(n)` | sets the length to `n <= capacity()`, unchecked, and writes the terminator | inline; two stores | |
| `append(t)` | appends `t`; `false` and unchanged on failure | inline; `memcpy` and two stores; when full, `reserve` of the larger of the needed length and twice the capacity | must use |
| `append_byte(c)` | `append` of one byte | as `append` | must use |
| `clear()` | `set_len(0)`, keeping the capacity | inline; two stores | |
| `free()` | frees the heap buffer, leaves the `String` empty | inline; `free` when on the heap, then a 32-byte store | |

- A failed allocation returns `false` and leaves the `String` as it was. The result is must-use (spec 6.1), so
  ignoring it warns, and `-Werror` makes that an error. Nothing aborts. `reserve` also returns `false` for a capacity
  above `PTRDIFF_MAX`.
- `data` is never null, even for a view of length 0, because the methods pass it to `memcmp` and `memchr`. The empty
  view is `view("")`; a zero-initialized `Str` (`{}`) is not valid input to the methods.
- Every method of `Str`, and `len()`, `capacity()` and `as_str()` of `String`, is const (spec 3.1), so it works on a
  `const Str` or a `const String`. `data()` is not, since it returns a `char *` through which the bytes can change, nor
  are the methods that change the `String`.
- The layout, with `_tag` the last byte of the struct. The `_` fields are private by convention: do not touch them.

  | Contents | `_tag` | Bytes before `_tag` |
  | --- | --- | --- |
  | empty (`String s = {};`) | 0 | all zero, so byte 0 is the terminator |
  | `"hi"` | 2 | `h`, `i`, `\0`, then whatever was there |
  | 30 bytes | 30 | the 30 bytes, then `\0` at index 30 |
  | 31 bytes or more, or after `reserve` beyond 30 | 31 | `_ptr`, `_len`, `_cap`, padding |

- A `String` has one owner. Copying the struct copies the heap pointer, so only one copy may be changed or freed.
  `free()` leaves the `String` empty, so it can be reused, and a second `free()` does nothing.
- `as_str()` and `data()` point into the `String`, into the struct itself while the bytes are inline. `append`,
  `append_byte`, `reserve`, `free` and copying the struct elsewhere invalidate them. That includes appending a view
  of the string to itself: write `s.reserve(2 * s.len())` first, after which `s.append(s.as_str())` cannot grow.
- `std::string` and `std::libc::string` both bind `string`, so a file that needs both writes
  `import std::libc::string as cstring;`.
- The methods' names are taken on `Str` and `String` in every program that contains `std::string` (spec 3.2).
- A literal converts to `Str` where one is wanted ([spec 7.7](../spec.md#77-string-literals-as-str)), with every
  byte, `\0` included, and no `strlen`. `view` is for C strings. `Str s = { "abc" };` is a brace list of `Str`'s
  fields, with length 0; write `Str s = "abc";`.
- `std::string` has no `import c` line: its headers come through `std::libc::<topic>` modules, as for
  [std::io](io.md).
