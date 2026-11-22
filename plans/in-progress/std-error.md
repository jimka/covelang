---
depends-on: [const-self]
---

# std::error — Implementation Plan

## Overview

The standard library gets `std::error` ([lib/std/error.cove](lib/std/error.cove), new): the `Error` type and the one error convention every std module will use. A function that can fail returns its values and then an `Error`, through Cove's multiple return values (spec 6.2–6.4), and the caller takes them apart: `int n, Error e = parse(s);`. An `Error` is a code and a domain. A zero code means success, and the domain says which list of codes a nonzero code belongs to: `errno`'s values, std's own codes, or a library's.

The module holds `Error`, the domain constants `ERRNO` and `STD`, std's three codes `END_OF_FILE`, `OUT_OF_MEMORY` and `UNKNOWN`, `from_errno()`, `message(e)`, and the methods `failed()` and `is(code, domain)`. It is what the later `std-io-errors` plan needs to move `std::io` to this convention: an `Error` made from the current `errno`, and a code for end of file. The work also adds one run test, the page `docs/std/error.md` with its index line, and short additions to the tour, the rationale, From C to Cove, the README, CLAUDE.md, NOTES.md and ROADMAP.md. Neither the compiler nor the spec changes. The design was checked with a prototype of the module, built against the compiler from `main` (5cd69ca), without the `const` on the methods.[^prototype]

**Budget: 0 lines of `src/`.** `lib/std/error.cove`: at most 45 lines of code (lines that are neither blank nor comments, braces included) and 100 lines in all. The prototype has 37 code lines and 54 in all; the `errno` guard and `UNKNOWN` bring it to 41 code lines (checked), and doc comments on every declaration bring it to about 90. The test is about 60 lines, the docs about 150.

---

## Decisions Made by the User

These were made on 2026-11-22 and are not open.

1. `struct Error { int32_t code; uint32_t domain; }`, 8 bytes, so a result of a pointer or `size_t` and an `Error` returns in two registers on x86-64 (System V). It stays 8 bytes.
2. A zero code means success. There is no truthiness (`if (e)`); a method tells failure.
3. std reserves domains 0 to 255: 0 is no error, 1 is POSIX `errno` values, 2 is std's own codes. A library picks any other 32-bit value, and the docs suggest a random one. Collisions are possible and accepted. Nothing runs at startup.
4. std's message function handles std's domains (`errno` values through the C library, std's codes through a static table) and gives a generic text such as "error <code> in domain <n>" for any other domain. A library provides its own `lib::message(e)`. No registry, no allocation.
5. Allocation failure gets its own std code. `std::mem` and `std::string` report it in later plans.
6. `std::io` moves to this convention in a later plan, `std-io-errors`, which this plan must not do. This plan provides what it needs: a cheap `Error` from the current `errno`, read only on the failure path, and std's code for end of file.
7. `message` keeps its 39-byte thread-local buffer for the generic text of other domains.
8. The method `is(code, domain)` stays.
9. `from_errno()` has a guard: when `errno` is 0 after a failure (a C library that did not set it), it returns a std code instead of success, so a failure never reads as success. The code is `UNKNOWN`, with a message in the static table.
10. Every std module whose API returns an `Error` passes it on with `export import std::error { Error };`, as `std::io` will (`plans/std-io-errors.md`), so `m::Error` names it and `e.failed()` works with only that module imported. This plan states the rule in the convention; the modules apply it in their own plans.

---

## Architecture Decisions

### Follow `std::string`'s shape

`lib/std/error.cove` is built as [lib/std/string.cove](lib/std/string.cove) is: a header comment, a listed `export import` of the C names its API uses ([lib/std/string.cove:4](lib/std/string.cove#L4)), a struct, anonymous enums with a fixed underlying type for its constants ([lib/std/string.cove:15](lib/std/string.cove#L15)), a `static_assert` on the layout ([lib/std/string.cove:37](lib/std/string.cove#L37)), `inline` one-expression functions and an `impl` block of methods ([lib/std/string.cove:45](lib/std/string.cove#L45)). The C headers come through `std::libc::<topic>` modules, never `import c`. The static table in `message` copies `open_file`'s table at [lib/std/io.cove:34](lib/std/io.cove#L34). The docs page copies the layout of [docs/std/string.md](docs/std/string.md).

### The convention: values first, the `Error` last

The convention, stated on the docs page and followed by every later std module:

- A function that can fail and gives values returns them first and an `Error` last: `(size_t, Error) read(…)`. A function that gives nothing else returns an `Error` alone: `Error close(…)`.
- On success the `Error` is the zero value, `(Error){}`. On failure the other values are zero or null, unless the function's documentation says otherwise.
- The caller tests `e.failed()`. A destructuring never warns (spec 6.4), so `int n, _ = parse(s);` drops the error without a word; write `_` only where the error cannot happen or does not matter.
- A function whose failure the caller may ignore is `[[discardable]]`, as `std::io`'s writes are today. That keeps its `Error` result, which a plain call then throws away without a warning.
- A std module whose functions return an `Error` passes it on with `export import std::error { Error };` (user decision 10), so its importers write `m::Error` and call `e.failed()` with no other import: an impl passes on with its module even through a listed re-export (spec 2.2, 3.5). The codes and `message` are not passed on; a caller who names them imports `std::error`.

| Situation | Result |
| --- | --- |
| `parse("42")` succeeds | `42, (Error){}` |
| `parse("x")` fails with `EINVAL` | `0, (Error){ EINVAL, error::ERRNO }` |
| `close(f)` succeeds | `(Error){}` |

### Success is the zero-initialized `Error`

There is no success constant and no `ok()` function: `(Error){}` is success, as a zero-initialized `String` is the empty string in `std::string` ([docs/std/string.md:41](docs/std/string.md#L41)).[^no-ok]

### Domains and codes are anonymous enums, in C's uppercase

```cove
enum : uint32_t { ERRNO = 1, STD = 2, };
enum : int32_t { END_OF_FILE = 1, OUT_OF_MEMORY = 2, UNKNOWN = 3, };
```

Uppercase follows `std::string`'s `NOT_FOUND` and `std::io`'s `READ`. Constants and enumerators are uppercase by the user's decision of 2026-11-22 (`docs/std/README.md`). The errno domain is `ERRNO`, not `POSIX`, because its codes are `errno` values, C's own `EDOM`, `ERANGE` and `EILSEQ` among them, and the name pairs with `from_errno`.[^errno-name]

std's codes are numbered from 1 with no gaps, so `message` reads them from a table. A later plan adds a code by appending the next number and its table entry. Domain 0 is used only by the success value; a failed `Error` never has domain 0. Domains 3 to 255 are reserved for std and unassigned.

### `failed()` and `is(code, domain)` are `const` methods

```cove
inline bool failed() const { return self.code != 0; }
inline bool is(int32_t code, uint32_t domain) const { return self.code == code && self.domain == domain; }
```

Both read only, so they take a `const Self *self` through the trailing `const` of the `const-self` plan, which must land first (the frontmatter's `depends-on`). Without it, `c.failed()` on a `const Error c` gets the C compiler's discarded-qualifier warning, which the strict test flags turn into an error.

`is` takes the code before the domain, the order of `Error`'s fields, so `e.is(ENOENT, error::ERRNO)` and `(Error){ ENOENT, error::ERRNO }` read alike. Fields stay public: `e.code` and `e.domain` are read directly, and `(Error){ code, domain }` makes an error.

### `from_errno()` reads `errno` once, on the failure path, and never gives success

```cove
inline Error from_errno() {
    int code = errno;

    return code != 0 ? (Error){ code, ERRNO } : (Error){ UNKNOWN, STD };
}
```

A caller writes it right after the failing C call and before any other call, which may change `errno`: `return 0, error::from_errno();`. It costs one read of the thread-local `errno` and one compare, and nothing on the success path, since only the failure branch calls it. `errno` is read once into `code`, so the test and the result see the same value.

| `errno` when called | Result |
| --- | --- |
| `ENOENT` | `(Error){ ENOENT, ERRNO }` |
| 0 (the failing call did not set it) | `(Error){ UNKNOWN, STD }`, which `failed()` reports |

The code keeps the working name `UNKNOWN`: it says only that the reason is not known, which also fits a later std module that fails without a cause to report.[^unknown-name]

### `message(e)` returns `const char *`

`const char *message(Error e)`, an ordinary (not `inline`) function in the module's C file:

| `e` | Result |
| --- | --- |
| any domain, code 0 | `"no error"` |
| `{ ENOENT, ERRNO }` | `strerror(ENOENT)`, "No such file or directory" with glibc |
| `{ END_OF_FILE, STD }` | `"end of file"` |
| `{ OUT_OF_MEMORY, STD }` | `"out of memory"` |
| `{ UNKNOWN, STD }` | `"unknown error"` |
| `{ 99, STD }` (no such std code) | `"error 99 in domain 2"` |
| `{ 1, 0x5f3a91c2 }` (a library's) | `"error 1 in domain 1597673922"` |

The generic text is formatted by `snprintf` into a `static thread_local` buffer sized by its longest possible text, `"error -2147483648 in domain 4294967295"`. The text stays valid until the next generic text on the same thread, as glibc's `strerror` keeps its "Unknown error" text.[^message-type]

`strerror` is used, not `strerror_r`.[^strerror] C23 does not promise that `strerror` is free of data races, so the docs page says so; glibc (2.32 and later) and musl return fixed strings for known codes and keep the rest per thread.

### `std::error` passes on `int32_t` and `uint32_t`

`export import std::libc::stdint { int32_t, uint32_t };`, the types of `Error`'s fields and of `is`'s parameters, as `std::string` passes on `size_t`. A library declaring `enum : uint32_t { DOMAIN = … };` then needs no other import. The macros `INT32_MAX` and the like are not passed on.

---

## Public API

### `std::error` (`lib/std/error.cove`)

```cove
export import std::libc::stdint { int32_t, uint32_t };

struct Error {
    int32_t code;       // 0 on success; otherwise a code of the domain
    uint32_t domain;    // whose code it is: ERRNO, STD, or a library's own value above 255
}

enum : uint32_t {
    ERRNO = 1,    // code is an errno value (ENOENT, ERANGE, …)
    STD = 2,      // code is one of std's codes below
};

enum : int32_t {
    END_OF_FILE = 1,      // a read found no more input
    OUT_OF_MEMORY = 2,    // an allocation failed
    UNKNOWN = 3,          // a failure whose reason is not known, such as one that left errno at 0
};

inline Error from_errno();
const char *message(Error e);

impl Error {
    inline bool failed() const;
    inline bool is(int32_t code, uint32_t domain) const;
}
```

### What each function does and costs

| Function | Does | Cost |
| --- | --- | --- |
| `from_errno()` | `(Error){ errno, ERRNO }`, or `(Error){ UNKNOWN, STD }` when `errno` is 0 | inline; one read of `errno` and one compare |
| `message(e)` | the text of `e`, per the table above | a call; then `strerror`, a table read, or `snprintf` into a thread-local buffer |
| `e.failed()` | `e.code != 0` | inline; one compare |
| `e.is(code, domain)` | both fields equal | inline; two compares, which the C compiler may merge into one |

A program that contains `std::error` holds its C file, with `message`, the table and 39 bytes of thread-local storage per thread for the generic text.

---

## Internal Structure

### `lib/std/error.cove`, in order

1. Header comment, in the wording the other `lib/std` files use: `// std::error: Error, a code and a domain, and the error convention of every std module; see the standard library` and `// reference, docs/std/error.md in the Cove repository. Its one-expression functions are `inline` (spec 7.5).`
2. Imports: `export import std::libc::stdint { int32_t, uint32_t };` (`std::libc::stdint` also imports `inttypes.h`, whose `PRId32` and `PRIu32` `message` uses; the prototype compiled them this way), `import std::libc::errno;`, `import std::libc::io;` (for `snprintf`), `import std::libc::string;` (for `strerror`).
3. `struct Error`, then `static_assert(sizeof(Error) == 8);` with a comment: two 4-byte fields, so that a result of a pointer or `size_t` and an `Error` fits two registers on x86-64; user decision 1.
4. The two anonymous enums, each ending in `};` (spec 7.2), with a comment above the codes' enum that they are numbered from 1 without gaps and each has an entry in `message`'s table.
5. `from_errno`, `message`, then `impl Error`. Every declaration gets a `/** */` comment.

### `message`

```cove
const char *message(Error e) {
    static const char *const std_messages[] = {
        [END_OF_FILE] = "end of file",
        [OUT_OF_MEMORY] = "out of memory",
        [UNKNOWN] = "unknown error",
    };
    // The longest text the format below can give, so that snprintf never truncates.
    static thread_local char generic[sizeof("error -2147483648 in domain 4294967295")];

    if (e.code == 0) {
        return "no error";
    }

    if (e.domain == ERRNO) {
        return strerror(e.code);
    }

    if (e.domain == STD && e.code > 0 && e.code < (int32_t)(sizeof(std_messages) / sizeof(std_messages[0]))) {
        return std_messages[e.code];
    }

    snprintf(generic, sizeof(generic), "error %" PRId32 " in domain %" PRIu32, e.code, e.domain);

    return generic;
}
```

The cast to `int32_t` keeps `-Wsign-compare` quiet. `PRId32` and `PRIu32` keep `-Wformat=2` quiet on any target.

---

## Ordered Implementation Steps

1. **Check that `const-self` has landed.** `grep -n 'Const self' docs/spec.md` must no longer show the open question of spec 9 (line 1041 today), and a scratch file with `struct P { int x; } impl P { int get() const { return self.x; } } int main() { const P p = { 1 }; return p.get() - 1; }` must build with `-Werror`. If it fails, stop: this plan depends on it.
2. **Create `lib/std/error.cove`** per Public API and Internal Structure. Check: `build/debug_checked/cove run` of a scratch file that imports `std::error { Error }`, makes `(Error){}` and prints `e.failed()` prints `0` with the strict flags of `tests/run.sh` and `-Werror`.
3. **Create `tests/run/std_error/main.cove` and `expected.txt`** covering Expected Behaviour, printing with `io::printf`. Check: `make test` passes `run/std_error`.
4. **Create `docs/std/error.md`** and add its index line to [docs/std/README.md](docs/std/README.md) (Documentation Impact). Check: `make test` compiles `port.cove` from the page.
5. **Update the tour, rationale, From C to Cove, README, CLAUDE.md, NOTES.md and ROADMAP.md** (Documentation Impact). Check: `make test` passes; `grep -ln 'std::error' README.md docs/tour.md docs/rationale.md docs/from-c.md CLAUDE.md NOTES.md ROADMAP.md docs/std/README.md` lists all eight files.
6. **Count the budget.** `grep -cvE '^\s*$|^\s*//|^\s*/?\*' lib/std/error.cove` is at most 45 and `wc -l < lib/std/error.cove` at most 100. `git diff --stat main -- src docs/spec.md` is empty.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/error.cove` |
| Create | `tests/run/std_error/main.cove` |
| Create | `tests/run/std_error/expected.txt` |
| Create | `docs/std/error.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/from-c.md` |
| Modify | `README.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |
| Modify | `ROADMAP.md` |

---

## Expected Behaviour

All cases are unit-testable in `tests/run/std_error/`, whose generated C compiles with `-pedantic-errors -Werror` and the other strict flags. The test imports `std::io`, `std::libc::errno`, `std::libc::stdint`, `std::libc::stdlib`, `std::libc::string` and `std::error { Error, ERRNO, STD, END_OF_FILE, OUT_OF_MEMORY, UNKNOWN }`. It declares a library domain, `enum : uint32_t { NUMBERS = 0x5f3a91c2 };`, with one code, `enum : int32_t { EMPTY = 1 };`, and this function:

```cove
/** The decimal number in text: EMPTY in NUMBERS for "", errno's ERANGE when too large, EINVAL for other text. */
(int32_t, Error) parse(const char *text);
```

It returns `0, (Error){ EMPTY, NUMBERS }` for `""`; calls `strtol` with `errno = 0` first and returns `0, error::from_errno()` when `errno` is set; returns `0, (Error){ EINVAL, ERRNO }` when text is left over or the value is outside `int32_t`; and otherwise returns the value and `(Error){}`. Text from `strerror` differs between C libraries, so the test compares it with `strcmp` instead of printing it.

| Code | Prints |
| --- | --- |
| `int32_t n, Error e = parse("42");` then `n`, `e.failed()`, `error::message(e)` | `42 0 no error` |
| `n, e = parse("99999999999999999999");` then `n`, `e.failed()`, `e.is(ERANGE, ERRNO)`, `strcmp(error::message(e), strerror(ERANGE)) == 0` | `0 1 1 1` |
| `_, e = parse("4x");` then `e.is(EINVAL, ERRNO)`, `e.is(EINVAL, STD)` | `1 0` |
| `_, e = parse("");` then `e.is(EMPTY, NUMBERS)`, `error::message(e)` | `1 error 1 in domain 1597673922` |
| `errno = ENOENT; Error opened = error::from_errno();` then `opened.is(ENOENT, ERRNO)`, `strcmp(error::message(opened), strerror(ENOENT)) == 0` | `1 1` |
| `error::message((Error){ END_OF_FILE, STD })` | `end of file` |
| `error::message((Error){ OUT_OF_MEMORY, STD })` | `out of memory` |
| `errno = 0; Error unset = error::from_errno();` then `unset.failed()`, `unset.is(UNKNOWN, STD)`, `error::message(unset)` | `1 1 unknown error` |
| `error::message((Error){ 99, STD })` | `error 99 in domain 2` |
| `error::message((Error){ INT32_MIN, UINT32_MAX })`, the longest generic text | `error -2147483648 in domain 4294967295` |
| `const Error done = {};` then `done.failed()`, `done.is(0, 0)` | `0 1` |
| `sizeof(Error)` | `8` |

The `const Error` row needs `const-self`; it compiles without a warning only with the trailing `const` on both methods.

---

## Verification

- `make` then `make test`: all tests pass, including `run/std_error` and the whole-file block of `docs/std/error.md`.
- Run `tests/run/std_error/main.cove` with `--cc clang-18 --cflag -fsanitize=address,undefined --cflag -fno-sanitize-recover=all`: same output, no report.
- Registers: `cove emit` a file with `(size_t, Error) count(const char *s)` and a caller that tests `e.failed()`, compile its `main.c` with `gcc -std=c2x -O2 -S`, and check that `main__count` returns in `%rax` and `%rdx` with no store to memory. The prototype passed this.
- Budget: step 6.

---

## Documentation Impact

CLAUDE.md requires, for a new std module: its own `docs/std/` page and an index line, the README feature list, and the tour, rationale and From C to Cove where they cover it. The spec does not change: `std::error` is library code, and spec 6.2's example keeps its own `struct Error`.

- **`docs/std/error.md` (new)**, laid out as [docs/std/string.md](docs/std/string.md): the back link `[The standard library](README.md)`; an intro paragraph (an `Error` is a code and a domain, zero code is success; the convention `T value, Error e = f();`; `import std::error;` gives the names as `error::name` and passes on `int32_t` and `uint32_t`); this whole-file example, which prints `8080: port 8080`, then `http: Invalid argument` and `99999999999999999999: Numerical result out of range` with glibc's texts:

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

  Then a `## The convention` section with the five bullets and the table of the decision "The convention: values first, the `Error` last". Then tables: names (`Error`, `ERRNO`, `STD`, `END_OF_FILE`, `OUT_OF_MEMORY`, `UNKNOWN`, `int32_t` and `uint32_t` passed on), functions and methods with the Cost column of Public API and a Result column (all must use). Then a `## Domains` section: std reserves 0 to 255 (0 only for success, 1 `ERRNO`, 2 `STD`, 3 to 255 unassigned); a library picks a random value above 255, for instance from `od -An -tu4 -N4 /dev/urandom`, and two libraries may collide, which only makes their messages ambiguous; a library writes its own message function and hands other domains to std's, shown as this fragment:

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

  Closing bullets: call `from_errno()` right after the failing C call, before any other call can change `errno`, and when that call left `errno` at 0 it gives `UNKNOWN` in `STD`, never success; `message` uses `strerror`, which C23 does not promise to be free of data races (glibc 2.32 and later and musl are, for known codes), and the generic text lives in a thread-local buffer until the next one on that thread; `_` in a destructuring drops an error with no warning; `Error` is 8 bytes, so a pointer or `size_t` with an `Error` returns in two registers on x86-64; `std::error` has no `import c` line.
- **[docs/std/README.md](docs/std/README.md)**: after line 15, add `- [`std::error`](error.md), the `Error` type, a code and a domain, and the error convention of every std module.`
- **[docs/tour.md](docs/tour.md)**: in section 6, after the paragraph that ends the "Returning several values" subsection (line 382), add: "The standard library returns errors this way, with its own `Error`, a code and a domain: `int port, Error e = parse_port(text);`, then `e.failed()`. [std::error](std/error.md) has the details." In section 10, line 702, list `std::error` too.
- **[docs/rationale.md](docs/rationale.md), "The standard library" (line 529)**: the first paragraph (line 531) also lists `std::error`, the error type. Add to **Why** (line 553): "`std::error` gives every module one way to fail: the values, then an `Error` of a code and a domain, 8 bytes, so a result and its error return in registers; `errno` codes keep their numbers in a domain of their own." Add to **Not chosen** (after line 562): an error trait or object with a vtable (dynamic dispatch is a non-goal); a registry of domains filled at startup (code that runs before `main`; random domains accept rare collisions instead); `errno` alone (one global, overwritten by the next call); a caller's buffer for `message` (every library's `message` would need one).
- **[docs/from-c.md](docs/from-c.md), C-patterns table**: after line 141, add the row `| `-1` and `errno`, or a result through a pointer and an error code | `int n, Error e = f(…);` and `e.failed()`, `import std::error;` | [The standard library](rationale.md#the-standard-library) |`.
- **[README.md](README.md), line 70**: `std::libc`, `std::io`, `std::string`, `std::text` and `std::error`.
- **[CLAUDE.md](CLAUDE.md), "Decisions already made"**: after the Strings bullet (line 46), add: "Errors (user decisions, 2026-11-22): `std::error` (`lib/std/error.cove`) holds `struct Error { int32_t code; uint32_t domain; }`, 8 bytes so a result and its error return in two registers; code 0 is success, tested by `e.failed()`, with no truthiness; std reserves domains 0 to 255 (`ERRNO` = 1, `STD` = 2) and a library picks a random other value, collisions accepted, nothing at startup; `error::message(e)` covers std's domains (`strerror`, a table) and gives `error <code> in domain <n>` otherwise, and a library writes its own `message`; every std module returns its values, then an `Error`, and one whose functions return an `Error` passes it on with `export import std::error { Error };`, so `m::Error` and `e.failed()` need no other import; `from_errno()` makes one from `errno` on the failure path, `UNKNOWN` in `STD` when `errno` is 0, so a failure never reads as success; `message` keeps a 39-byte thread-local buffer for other domains' text; allocation failure is `OUT_OF_MEMORY` in `STD`."
- **[NOTES.md](NOTES.md)**: in the status paragraph (line 7), after the `std::text` sentence, add "`std::error` has `Error`, a code and a domain, the error convention of every std module." Add a row to the plan table for this plan when it is merged.
- **[ROADMAP.md](ROADMAP.md)**: line 5 lists `std::libc`, `std::io`, `std::ops`, `std::string`, `std::text` and `std::error`. The `std::error` row (line 31) ends its Contents cell with "Planned in `plans/std-error.md`." The open question "Strings and `std::error`" (line 164) becomes: "`String`'s growing methods return a `bool` the caller must check. `std::error` has settled the convention, with `OUT_OF_MEMORY` for a failed allocation; moving `String` to it is a later plan."

No existing page refers to a renamed or removed name.

---

## Potential Challenges

- **An anonymous `enum` needs its `;`**, or the next declaration is read as its declarator (spec 7.2). Both enums end in `};`.
- **`errno` is overwritten by later calls.** `from_errno()` must come before anything else, `io::printf` included; the test sets `errno` just before calling it, and `parse` returns it straight from the failure branch.
- **`strerror`'s texts depend on the C library.** The test compares with `strerror` itself; only the docs example shows glibc's texts, and says so.
- **`thread_local` at block scope needs `static`.** C23 allows `thread_local` there only with `static` or `extern`; write `static thread_local`.
- **`const-self` may change its syntax before it lands.** Step 1 checks it; write the methods the way `const-self` defines a `const` method.

---

## Critical Files

- [lib/std/string.cove](lib/std/string.cove): the precedent for the module's shape, its listed re-export, anonymous enums and `static_assert`.
- [lib/std/io.cove](lib/std/io.cove): the static table inside a function (`open_file`).
- [docs/std/string.md](docs/std/string.md) and [docs/std/README.md](docs/std/README.md): the page layout and the index.
- [docs/spec.md](docs/spec.md) sections 6.1–6.4 (must-use, multiple return values, destructuring with `_`) and 7.2 (unnamed types).
- `plans/const-self.md` (being drafted): the trailing `const` on a method.
- [tests/run/std_string/main.cove](tests/run/std_string/main.cove): the test style to copy.
- [tests/run.sh](tests/run.sh): the strict C flags and how doc blocks are compiled.

---

## Non-Goals

- **Moving `std::io` to `Error`:** the later `std-io-errors` plan (user decision 6).
- **Moving `String` and the future `std::mem` to `Error`:** later plans; this plan only gives them `OUT_OF_MEMORY`.
- **More std codes** (invalid input, out of range for number parsing): each later module adds the codes it needs, appended to the enum and the table.
- **Context on errors** (a path, a wrapped cause, a chain): an `Error` stays 8 bytes.
- **An `ops::Eq` impl for `Error`:** `is` and the public fields cover comparison.
- **A function that prints an error to a stream:** `io::printf("%s\n", error::message(e))` does it.
- **Windows error codes:** Cove is POSIX only for now.

---

## Notes

[^prototype]: The prototype was `lib/std/error.cove` as described here, without `const` on the methods, in a copy of `lib/` used through `COVE_HOME`. The test program of Expected Behaviour (without its `const Error` row) and the `port.cove` example both built and ran with gcc and with clang-18 under every strict flag of `tests/run.sh` and `-Werror`, printing the outputs given. The register check of Verification showed `main__count` returning in `%rax` and `%rdx` at `-O2`, and the caller's `e.failed()` folded away.

[^no-ok]: A function `error::ok()` would read well in `return n, error::ok();`, but it is one more name that only spells `(Error){}`, and at `-O0` it is a call. A file-scope constant `Error` would give std::error an exported object and a definition in its C file for a value C already writes as `{}`.

[^errno-name]: The user's decision calls domain 1 "POSIX `errno` values". The values the domain carries are whatever `errno` holds, including C's own three and Linux codes beyond POSIX, so `ERRNO` names them more exactly, and `e.is(ENOENT, error::ERRNO)` reads as what it tests. Renaming it to `POSIX` changes nothing else in the plan.

[^message-type]: `Str` was considered as the result type. Every text is null-terminated anyway (`strerror`, the table, `snprintf`), a `Str` would cost a `strlen` for `strerror`'s text, and a library's own `message` most naturally returns string literals as `const char *`, so std and libraries keep one signature. A caller's buffer (`message(e, buf, size)`) avoids the thread-local storage but makes every call, and every library's `message`, carry a buffer. A fixed text with no numbers ("unknown error") would need no buffer at all, but the user asked for the code and the domain in the generic text.

[^unknown-name]: `NO_ERRNO` would name the one case `from_errno` uses it for, but would read wrongly when another std module, with no `errno` involved, fails without a cause to report. `UNKNOWN` covers both, and its message, "unknown error", matches the "Unknown error N" that glibc's `strerror` gives for a code it does not know.

[^strerror]: The generated C is compiled with `-std=c2x`, which defines `__STRICT_ANSI__`, so glibc declares neither POSIX's `strerror_r` nor GNU's without a feature macro, and a std module cannot define one before its headers (ROADMAP.md, compiler work, gap 3). `strerror` is in C23.

---

## Implementation Notes

- **Audit round 1, docs that read as if std already used `Error`.** Documentation Impact's wording ("the one way a std module reports failure", "The standard library returns errors this way", "gives every module one way to fail") contradicted `docs/std/io.md` and `docs/std/string.md`, which still describe C's errors and `String`'s `bool`. Invariant restored: the documents describe what std does today, and `std::error` is the convention new modules follow and `std::io` and `String` move to in later plans. Readers: `docs/std/error.md`'s intro, the tour's section 6 sentence and the rationale's Why paragraph, the three places that state it; the index line, CLAUDE.md and NOTES.md call it the convention of every std module, a rule rather than a claim about today's modules, and stay.
- **Audit round 1, `message`'s table bounds untested.** Invariant: a `STD` code outside 1 to the table's last index gets the generic text and never reads `std_messages` out of bounds. The test now prints `{ 4, STD }` and `{ -1, STD }` as well as `{ 99, STD }`; changing `<` to `<=`, or dropping `e.code > 0`, makes it fail (checked by mutating the module). The code is unchanged.
- **Audit advisories, fixed in one batch at convergence (user decision for this run).** The header comment says "thin functions", as `lib/std/string.cove`'s does, instead of Internal Structure's "one-expression functions", since `from_errno` is a declaration and a return. The codes' enum gets a `/** */` comment like the domains' (Internal Structure step 5). The test's `parse` comment says when it gives `ERANGE` (strtol overflow) and when `EINVAL` (other text, or a `long` outside `int32_t`), and the test also prints `message` of `{ 0, ERRNO }`, "no error" for code 0 in a nonzero domain. In the documents: the rationale's Why sentence states the convention first and says "later" instead of "in later plans", its Cost paragraph gives `std::error`'s costs (an out-of-line `message`, the C file, 39 bytes of thread-local storage per thread), and its Not-chosen bullet says "allocated error objects", so it no longer reads against `Error`; `docs/std/error.md` says "later" and that two generic texts in one `printf` print the same text twice; the std index line and NOTES.md say "the error convention std modules follow", and the index's rules for every module gain one bullet for the convention, which notes that `std::io` and `String` have not moved yet. Left as it is: ROADMAP.md's `std::error` row says "Planned in `plans/std-error.md`", as Documentation Impact asks and as the `std::string` rows beside it cite their plans; refreshing every row's plan path is roadmap upkeep outside this plan.
- **Audit final round.** Two BLOCKING findings: the test never checked `is` with a matching domain and a different code (`self.domain == domain` alone passed), so the `"4x"` row also prints `e.is(ERANGE, ERRNO)`, expecting 0, which that mutant now fails (checked); and the advisory batch's "print the second twice" was wrong, since C leaves the order of argument evaluation unspecified (gcc printed the first text twice, clang the second), so the page says "print the same text twice". Invariant: the docs claim only what C guarantees, and each of `is`'s two compares has a case that fails without it. Advisories fixed with them: the module's header comment says "the error convention std modules follow", as the index and NOTES.md do, and the page says a domain collision makes messages and `is` ambiguous, not only messages. Left as they are: the rationale keeps `std::error` inside "The standard library" with that section's one Cove-beside-C example, as Documentation Impact asks, rather than gaining a second pair; ROADMAP.md's plan path, as above.
- **Verification run.** `tests/run/std_error/main.cove` under clang-18 with `-fsanitize=address,undefined -fno-sanitize-recover=all` prints `expected.txt` with no report. The register check passes: with `(size_t, Error) count(const char *s)`, gcc 13 at `-O2` returns `main__count`'s result in `%rax` and `%rdx` with no store to memory.
