# std::error

[The standard library](README.md)

`std::error` is the error convention of std: std modules report failure through it, [std::io](io.md) and
[String](string.md) among them. An `Error` is a code and a domain: a zero code means success, and the domain says
which list of codes a nonzero code belongs to, `errno`'s values, std's own codes or a library's. A function that can
fail returns its values and then an `Error`, through multiple return values (spec 6.2),
and the caller takes them apart: `int port, Error e = parse_port(text);`, then `e.failed()`. `import std::error;` gives
these names as `error::name`, and passes on `int32_t` and `uint32_t` unqualified and as `error::int32_t`, with
`import std::libc::stdint { int32_t, uint32_t };` and `export { int32_t, uint32_t };` (spec 2.2).

```cove
// port.cove
import std::io;
import std::error { Error };
import std::libc::errno;
import std::libc::stdlib;

/** The TCP port in text: an error unless text is a whole number from 1 to 65535, the largest port. */
(int, Error) parse_port(const char *text) {
    char *end;
    errno = 0;
    long port = strtol(text, &end, 10);

    if (errno != 0) {
        return 0, error::from_errno();
    }

    if (end == text || *end != '\0' || port < 1 || port > 65535) {
        return 0, (Error){ EINVAL, error::ERRNO };
    }

    return (int)port, (Error){};
}

int main() {
    const char *inputs[] = { "8080", "http", "99999999999999999999" };

    for (int i = 0; i < 3; i++) {
        int port, Error e = parse_port(inputs[i]);

        if (e.failed()) {
            io::printf("%s: %s\n", inputs[i], error::message(e));
            continue;
        }

        io::printf("%s: port %d\n", inputs[i], port);
    }

    return 0;
}
```

It prints, with glibc's texts for `errno` values:

```console
8080: port 8080
http: Invalid argument
99999999999999999999: Numerical result out of range
```

## The convention

- A function that can fail and gives values returns them first and an `Error` last: `(size_t, Error) read(…)`. A
  function that gives nothing else returns an `Error` alone: `Error close(…)`.
- On success the `Error` is the zero value, `(Error){}`. On failure the other values are zero or null, unless the
  function's documentation says otherwise.
- The caller tests `e.failed()`. A destructuring never warns (spec 6.4), so `int n, _ = parse(s);` drops the error
  without a word; write `_` only where the error cannot happen or does not matter.
- A function whose failure the caller may ignore is `[[discardable]]`, as `std::io`'s writes are. That keeps its
  `Error` result, which a plain call then throws away without a warning.
- A sink that keeps its first failure, a [`string::Builder`](string.md#builder) or a writer
  ([`string::Writer`](string.md#writer), [`io::FileWriter`](io.md#buffered-writes-filewriter)), lets its writes
  return nothing or a discardable `Error`: once one has failed, the later ones do nothing, and the sink's owner reads
  the failure once, from `b.error()`, `b.finish()` or `fw.flush()`, which writes a file writer's waiting bytes first.
- A std module whose functions return an `Error` passes it on with `import std::error { Error };` and
  `export { Error };`, so its importers write `m::Error` and call `e.failed()` with no other import: an impl passes on
  with its module even through an export list (spec 2.2, 3.5). The codes and `message` are not passed on; a caller
  who names them imports `std::error`.

| Situation | Result |
| --- | --- |
| `parse("42")` succeeds | `42, (Error){}` |
| `parse("x")` fails with `EINVAL` | `0, (Error){ EINVAL, error::ERRNO }` |
| `close(f)` succeeds | `(Error){}` |

## Names

| Name | What it is |
| --- | --- |
| `Error` | `struct Error { int32_t code; uint32_t domain; }`, 8 bytes; both fields are public, and `(Error){}` is success |
| `ERRNO` | domain 1: `code` is an `errno` value (`ENOENT`, `ERANGE`, …) |
| `STD` | domain 2: `code` is one of std's codes below |
| `END_OF_FILE` | std's code 1: a read found no more input |
| `OUT_OF_MEMORY` | std's code 2: an allocation failed |
| `UNKNOWN` | std's code 3: a failure whose reason is not known, such as one that left `errno` at 0 |
| `INVALID_ENCODING` | std's code 4: UTF-16 or UTF-32 input that is not well formed ([std::text::simdutf](text.md#stdtextsimdutf)) |
| `INVALID_BASE64` | std's code 5: base64 input that does not decode ([std::text::simdutf](text.md#stdtextsimdutf)) |
| `INVALID_NUMBER` | std's code 6: a text that is not a number ([std::fmt](fmt.md#parsing-numbers)) |
| `OUT_OF_RANGE` | std's code 7: a number the type cannot hold ([std::fmt](fmt.md#parsing-numbers)) |
| `INVALID_RADIX` | std's code 8: a number base (radix) outside the ones the function reads ([std::fmt](fmt.md#parsing-numbers)) |
| `INVALID_PATH` | std's code 9: a path that holds a null byte ([std::io](io.md#paths)) |
| `int32_t`, `uint32_t` | `stdint.h`'s own, passed on |

| Function | Does | Cost | Result |
| --- | --- | --- | --- |
| `from_errno()` | `(Error){ errno, ERRNO }`, or `(Error){ UNKNOWN, STD }` when `errno` is 0 | inline; one read of `errno` and one compare | must use |
| `message(e)` | the text of `e`: `"no error"` for code 0, `strerror`'s for `ERRNO`, std's own for `STD` (`"end of file"`, `"out of memory"`, `"unknown error"`, `"invalid encoding"`, `"invalid base64"`), else `"error <code> in domain <domain>"` | a call; then `strerror`, a table read, or `snprintf` into a thread-local buffer | must use |

Methods of `Error`, both const (spec 3.1), so they work on a `const Error`:

| Method | Does | Cost | Result |
| --- | --- | --- | --- |
| `failed()` | `code != 0` | inline; one compare | must use |
| `is(code, domain)` | both fields equal: `e.is(ENOENT, error::ERRNO)` | inline; two compares, which the C compiler may merge into one | must use |

## Domains

std reserves domains 0 to 255: 0 is used only by the success value, 1 is `ERRNO`, 2 is `STD`, and 3 to 255 are
unassigned. A library picks any other 32-bit value, at random, for instance from `od -An -tu4 -N4 /dev/urandom`. Two
libraries may pick the same value, which makes their messages and `is` ambiguous; nothing is registered and nothing runs
at startup. A library writes its own message function for its codes and hands any other domain to std's:

```cove
enum : uint32_t { DOMAIN = 0x5f3a91c2 };    // picked at random, above std's 0 to 255
enum : int32_t { DEGENERATE = 1 };

/** The text of e: this library's own codes, and std's text for any other domain. */
const char *message(Error e) {
    if (e.domain != DOMAIN || e.code != DEGENERATE) {
        return error::message(e);
    }

    return "degenerate triangle";
}
```

- Call `from_errno()` right after the failing C call, before any other call can change `errno`. When that call left
  `errno` at 0, it gives `UNKNOWN` in `STD`, never success.
- `message` uses `strerror`, which C23 does not promise to be free of data races; glibc 2.32 and later and musl are,
  for the codes they know. The generic text lives in a 39-byte thread-local buffer, valid until the next generic text
  on the same thread, so two generic texts in one `printf` print the same text twice.
- `_` in a destructuring drops an error with no warning.
- `Error` is 8 bytes, so a pointer or `size_t` with an `Error` returns in two registers on x86-64.
- `std::error` has no `import c` line: its headers come through `std::libc::<topic>` modules, as for
  [std::io](io.md).
