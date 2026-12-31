# Format strings at compile time

Date: 2026-12-31. Scope: what Cove could do with a `printf` format that is a literal, following the roadmap's item of 2026-12-06 (ROADMAP.md, Alongside the library). A first look, not a plan: nothing here is decided.

The test programs were in the session's scratchpad, `/tmp/claude-1000/s/195420012763/scratchpad/fmt/`, which a reboot clears. Their figures are quoted here.

## Summary

The item is three features that can land one at a time:

1. **Check** the arguments of every call with a literal format, in `cove check`. Today only the C compiler does this, at build time.
2. **Accept a `Str` under `%s`**, in place of `%.*s` with `(int)s.len, s.data`.
3. **Lower** `Builder::printf` with a literal format to appends, so nothing scans the format at run time.

Recommendation: keep `printf`'s syntax and build them in that order. The check gives the most, and the other two need what it reads. The lowering made a diagnostic line about 2.6 times faster, but took about eight times the machine code of a `printf` call.

## Today

- **`cove check` reports nothing about formats.** It passed a program with seven mistakes, such as a `size_t` under `%d`, a `Str` under `%s` and a missing argument. The editor uses the same check.
- **The C compiler warns at build time**, in the generated C's names: "the argument has type 'struct std__string__Str'". The build still succeeds.
- **A format that is not a literal is not checked at all.** `io::printf(f, s)`, with `f` a variable and `s` a `Str`, built without a warning.
- **A `Str` takes two arguments and a cast.** `%.*s` is on 119 lines of `lib`, `docs`, `tests` and `bench`. The cast has a trap: a length above `INT_MAX` can become a negative precision, which C ignores, so `printf` reads on to a zero byte that a `Str` need not have.
- **Most formats are literals.** Of the calls a text search found in those directories, about 1,800 start their format with a `"`, and about 100 do not or could not be told.

## Measurements

AMD Ryzen 9 7900 under WSL 2, `cove test --bench`, release profile. Other builds were running, so small differences mean nothing. The line is `path:line:column: error: unknown name 'key'`, with a C string, two numbers and a `Str`.

| How the line is built | Time, three runs |
| --- | --- |
| `Builder::printf` today | 29.3 to 30.0 ns |
| C's `snprintf` | 62.7 to 63.4 ns |
| eight appends, in a function of its own that is not inlined | 11.5 to 11.7 ns |
| one reservation for the whole line, then plain writes | 10.8 to 16.3 ns |
| C's `fprintf` to `/dev/null` | 71.3 to 71.9 ns |
| appends over a stack array, then one `fwrite` to `/dev/null` | 24.3 to 24.8 ns |

A later set of runs, noisier, timed the appends through helper functions that are not inlined: 26.3 to 32.9 ns, beside 30.7 to 42.4 for `Builder::printf`. That gives up nearly all of the gain.

Code size came from programs of 400 functions with one such line each, the path a `Str` too, less the same program with none:

| Form | Bytes per call, `-O2` | Bytes per call, `-O0` |
| --- | --- | --- |
| `Builder::printf` | 132 | 180 |
| appends through helpers that are not inlined | 209 | 279 |
| one reservation, then plain writes | 480 | 501 |
| eight appends | 1,032 | 279 |

One reservation is the form to study further: about as fast at its best, at half the size. Its times varied too much here to choose it yet.

## 1. The check

It applies to every function marked `gnu::format(printf, f, a)`: Cove's own, and C's. The parser keeps the attribute of a Cove function. For C functions clang has it, also for `printf` and `fprintf`, where it is implicit. Whether libclang's interface exposes it is still to be tested; it has a cursor kind for must-use, which Cove reads, and may have none for this.

The rules should be clang's `-Wformat`, so that Cove and the C compiler never disagree, with Cove's type names in the message. Where Cove cannot tell a type, or a piece of the format is a macro such as `PRId64` whose text it does not have, it says nothing and clang's check remains.

## 2. `Str` under `%s`

In `Builder::printf`, a lowered call appends the `Str` whole, with no cast and no limit on its length.

A call that ends in C's `vfprintf`, as `io::printf` does, can only become `%.*s`. Cove would write the length cut to `INT_MAX`, which removes the trap. But C stops at a zero byte inside the text, so `io::printf` and `Builder::printf` would differ for such a `Str`. Today's `%.*s` stops there too, in both.

With a format that is not a literal, a `Str` argument has to be an error, since nothing can rewrite it.

## 3. The lowering

Cove would write one `static` function per format and argument types, and the call would call it:

```c
static void main__format_1(struct std__string__Builder *b, const char *a1, int a2, struct std__string__Str a3);
```

A function evaluates each argument once and before any output, as a call does today, so `b.printf("%zu", b.len())` keeps its meaning. It also works wherever an expression does.

- **Conversions std does not write**, such as `%6.2f`: `vsnprintf` for that one conversion, then on with the lowered rest. Today the whole rest of the format goes to `vsnprintf`.
- **Failures**: a piece is appended whole or not at all, as today. One reservation for the whole line needs a second path for a fixed buffer that is nearly full.
- **`io::printf` and `File::printf`** could gain more, 72 to 25 ns in the table. But `std::io` would then import `std::fmt`, which plan `std-io-str` rejected for 0.11 s of a cold build. It also needs an answer for lines longer than the stack array. That is a later step.

## Alternatives

- **`{}` placeholders**, as Zig, Rust and {fmt} have. The type decides the conversion, so no letter can be wrong. But widths, precisions and `%f` would need a syntax and an engine of std's own, C's functions would keep `%`, and Cove would have two format languages. [Builders and writers](../docs/rationale/builders-and-writers.md) already sets it aside for the engine's sake.
- **Compile-time evaluation**, as Zig's `comptime`, so that std writes the lowering itself. It would serve more than formats, but is a far larger language feature than this needs.
- **The check alone.** Code that needs the speed can call the appends today.

## Questions

1. **Syntax**: `printf`'s, or `{}`? Recommended: `printf`'s.
2. **A mismatch**: an error or a warning? Recommended: an error, since most mismatches are undefined behaviour in C.
3. **`Str` under `%s` for functions that end in C's `printf`**: allow it, stopping at a zero byte as `%.*s` does? Recommended: yes, with the difference documented.
4. **The lowering's code size**: accept about 1 KB for a line like this one, or first study one reservation? Recommended: study it when the lowering is planned.

## Not yet looked at

- Whether libclang gives the format attribute of C functions.
- How much code the check and the lowering take in `src/`.
- Whether named variadic functions that forward `...args`, such as a user's `log`, should accept a `Str`.
- A user type under `%s`, by its impl of `AsStr` or a trait for formatting.
