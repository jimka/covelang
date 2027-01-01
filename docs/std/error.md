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

/**
 * The TCP port in a text.
 *
 * Parameters:
 * - `text`: the text.
 *
 * Returns:
 * - `int`: the port, or 0 on failure.
 * - `Error`: success, or a failure unless `text` is a whole number from 1 to 65535, the largest port.
 */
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

    for (size_t i = 0; i < 3; i++) {
        int port, Error e = parse_port(inputs[i]);

        if (e.failed()) {
            io::printf("%s: %s\n", inputs[i], e.message());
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
  with its module even through an export list (spec 2.2, 3.5). The codes are not passed on; a caller who names
  one imports `std::error`.

| Situation | Result |
| --- | --- |
| `parse("42")` succeeds | `42, (Error){}` |
| `parse("x")` fails with `EINVAL` | `0, (Error){ EINVAL, error::ERRNO }` |
| `close(f)` succeeds | `(Error){}` |

## Names

[The `std::error` reference](../api/std/error.md) gives each name.

[The reference](../api/std/error.md#from_errno) gives each function and method with what it does and costs. The methods
of `Error` are const (spec 3.1), so they work on a `const Error`.

## Domains

std reserves domains 0 to 255: 0 is used only by the success value, 1 is `ERRNO`, 2 is `STD`, 3 is `RESOLVE`,
`getaddrinfo`'s `EAI_` codes, which [std::net](net.md) gives and `message` turns into `gai_strerror`'s text, and 4 to
255 are unassigned. A library picks any other 32-bit value, at random, for instance from `od -An -tu4 -N4 /dev/urandom`. Two
libraries may pick the same value, which makes their messages and `is` ambiguous; nothing is registered and nothing runs
at startup. A library writes its own message function for its codes and hands any other domain to std's. It is a
function and not a method, since `Error` already has a method `message`:

```cove
enum : uint32_t {
    DOMAIN = 0x5f3a91c2,    // picked at random, above std's 0 to 255
};

enum : int32_t {
    DEGENERATE = 1,
};

/**
 * The text of an error: this library's own codes, and std's text for any other domain.
 *
 * Parameters:
 * - `e`: the error.
 *
 * Returns:
 * - `const char *`: the text.
 */
const char *message(Error e) {
    if (e.domain != DOMAIN || e.code != DEGENERATE) {
        return e.message();
    }

    return "degenerate triangle";
}
```

- Call `from_errno()` right after the failing C call, before any other call can change `errno`. When that call left
  `errno` at 0, it gives `UNKNOWN` in `STD`, never success.
- Call `from_code(result)` for a C call that returns its error number rather than set `errno`, as `posix_spawn` and the
  `pthread_` functions do. It gives `{}` for 0.
- Call `from_std(code)` for a failure that std has a code for: `error::from_std(error::OUT_OF_RANGE)`. It gives `{}`
  for 0, too.
- `e.is_not_found()` tests for a missing file: `ENOENT` in `ERRNO`, and no other code. `ENOTDIR`, for a path that goes
  through a file as if it were a directory, is not one.
- `message` uses `strerror`, which C23 does not promise to be free of data races; glibc 2.32 and later and musl are,
  for the codes they know. The generic text lives in a 39-byte thread-local buffer, valid until the next generic text
  on the same thread, so two generic texts in one `printf` print the same text twice.
- std's parsers share the codes `INVALID_SYNTAX`, `INVALID_ESCAPE`, `UNEXPECTED_END`, `TOO_DEEP`, `DUPLICATE_KEY` and
  `WRONG_TYPE`. A reader of rows adds `NO_ROOM`, for more than the program's array or buffer holds, `WRONG_COUNT` and
  `MISSING_KEY` ([std::csv](csv.md#errors-and-places)), and `std::xml` adds `MISMATCHED_TAG` and `TOO_MANY`
  ([std::xml](xml.md#errors-and-places)). `std::protobuf` gives `MISMATCHED_TAG` too, for a group that ends with another
  number than it started with ([std::protobuf](protobuf.md#errors-and-places)), and its generated messages give
  `MISSING_KEY` for a required field that is not there. The `Error` does not say where in the
  text the error is. The parser gives that place as a byte index, and `text.line_and_column(offset)` its line and column
  ([std::json](json.md#errors-and-places), [std::toml](toml.md#errors-and-places),
  [std::ini](ini.md#errors-and-places)). `csv::Reader` has a
  `line_and_column()` of its own, since the text may have left its buffer. `std::toml` also gives `INVALID_TIME` for a
  wrong date.
- `_` in a destructuring drops an error with no warning.
- `Error` is 8 bytes, so a pointer or `size_t` with an `Error` returns in two registers on x86-64.
- `std::error` has no `import c` line: its headers come through `std::libc::<topic>` modules, as for
  [std::io](io.md).
