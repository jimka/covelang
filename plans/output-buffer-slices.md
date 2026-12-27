---
depends-on: [read-buffer-slices]
---

# Checked Slices for Output Buffers of a Fixed Least Size — Implementation Plan

## Overview

Seven functions of std write text into a buffer that must have a documented least size. They take only a pointer, so a buffer that is too small is overrun in every build without a word. After this plan they take a `Slice<char>`, check its length in every build, print the caller's line and abort.

| Place | Before | After | Least length |
|---|---|---|---|
| [fmt.cove:173](../lib/std/fmt.cove#L173) | `format_uint(char *out, uint64_t value)` | `format_uint(Slice<char> out, uint64_t value)` | `fmt::BUFFER_SIZE`, 32 |
| [fmt.cove:207](../lib/std/fmt.cove#L207) | `format_int(char *out, int64_t value)` | `format_int(Slice<char> out, int64_t value)` | the same |
| [fmt.cove:827](../lib/std/fmt.cove#L827) | `format_double(char *out, double value)` | `format_double(Slice<char> out, double value)` | the same |
| [fmt.cove:863](../lib/std/fmt.cove#L863) | `format_float(char *out, float value)` | `format_float(Slice<char> out, float value)` | the same |
| [net.cove:408](../lib/std/net.cove#L408) | `Address::format(char *out)` | `Address::format(Slice<char> out)` | `net::ADDRESS_BUFFER_SIZE`, 65 |
| [time.cove:734](../lib/std/time.cove#L734) | `DateTime::format(char *out)` | `DateTime::format(Slice<char> out)` | `time::BUFFER_SIZE`, 40 |
| [utf8.cove:305](../lib/std/text/utf8.cove#L305) | `encode(uint32_t c, char *out)` | `encode(uint32_t c, Slice<char> out)` | `utf8::ENCODE_BUFFER_SIZE`, 4, new |

The usual call does not change: `fmt::format_int(text, value)` with `char text[fmt::BUFFER_SIZE]` compiles as before, since the array converts, and costs the same.

The change is in `lib/`, its tests, `bench/` and the documents. It rests on group 4 of [research/std-slice-parameters.md](../research/std-slice-parameters.md).

**Budget (hard), net growth, lines added minus lines removed.** `lib/`: at most **+70** code lines (the trial: +62) and at most **+270** lines with comments and blank lines (the trial: +248). `src/`: **0**. `docs/api/` is generated and not counted. If a limit is missed, stop and report.[^trial]

Most of the growth is doc comments: 11 new functions, each of which needs one.

Line numbers are those of `feature/bytes-as-str` at `0b4fa0a87`. Plan `read-buffer-slices`, on which this plan builds, moves some of them. Search by name.

---

## Architecture Decisions

The user approved the slices, and the check in every build, on 2026-12-27. The rest are choices of this plan.

### A twin takes the caller's line

The precedent is `heap::push_last` and `_push_last` ([heap.cove](../lib/std/heap.cove)) for free functions, and `BitSet::insert` and `_insert` ([bitset.cove:401](../lib/std/bitset.cove#L401)) for methods. A *twin* is a function named `_` plus the name, in the same module or impl, that takes the same parameters and then `file` and `line`. Cove calls it in place of the one written, with the place of the call (spec 7.4). So no compiler change is needed. `simdutf::encode`, which is `utf8::encode` passed on, works the same way.

### The message

The function that reports too few elements exists: `slice::_short_failed` ([slice.cove:125](../lib/std/slice.cove#L125)). All seven use it, with `"the buffer"`:

```text
main.cove:9: the buffer has length 16 and needs at least 32
```

### The length asked for is fixed

The check compares with the least size of the table, whatever the value. A buffer of 4 bytes is refused for `format_int(out, 7)`, though its text has one digit.

- The contract says so today, and the float functions write in fixed blocks past the end of the text.
- A wrong buffer then fails at the first call, not at the first large number.
- For an array the check disappears, as both numbers are constants.

`encode` follows the same rule. It needs 4 bytes, also for a code point that takes one. A loop that encodes straight into a text of exact size therefore needs 3 bytes to spare at its end, or an array of 4 between.[^encode]

### The result stays a length

All seven return a `size_t` today, and keep it. The caller has the buffer already and writes `(Str){ text, len }` where it wants a `Str`. A `Str` as the result would change all calls, and `used += fmt::format_int(buffer[used:], n)` would become longer.

### Formatting into a part of a buffer

`buffer[used:]` is the part after `used` bytes, itself checked:

```cove
char line[2 * fmt::BUFFER_SIZE];
size_t used = fmt::format_int(line, x);
line[used] = ' ';
used++;
used += fmt::format_int(line[used:], y);
```

| Buffer | Result |
|---|---|
| `line[used:]` with 32 bytes or more left | writes there |
| `line[used:]` with fewer left | `the buffer has length 20 and needs at least 32` |
| `line[used:]` with `used` past the end | the error of `[a:b]`: `range 69:64 is not within a slice of length 64` |

A [`Builder`](../docs/std/string.md#builder) stays the better tool for a line of several parts, as it fills a fixed buffer to its last byte.

### The four number functions check in an `inline` function

`format_int` and its twin `_format_int` are `inline`. The twin checks and then calls `_write_int(char *out, int64_t value)`, which is today's function under a new name. Because the check is inlined at the call, clang removes it for an array. The other three number functions have the same shape.

`Address::format` and `DateTime::format` take 78 and 11 ns, so their twins check in the body and there is no third function. `encode` is `inline` as a whole already.

### std's own callers

| Caller | Calls | Why |
|---|---|---|
| `append_int` and its likes on a `String`, `Writer::write_int` and its likes, the end-of-room branch of `Builder::append_int` and its likes, `net::write_number` | the public function, unchanged | they pass an array of `BUFFER_SIZE`, so the check costs nothing |
| the four `Builder::append_` methods where they write into the room `spare` gave | `_write_int(out, value)` and its likes | they hold a pointer, and have tested the room |
| `_write_int` calling `_write_uint` for the digits | the unchecked function | `out + 1` has 31 bytes |

In both kinds the machine code is the one of today.[^inlining]

### What it costs

| Work | Before | After |
|---|---|---|
| `format_int` into an array | 4.42 ns | 4.40 ns, same instructions |
| `format_int` into a slice of unknown length | 3.94 | 3.91, 6 instructions more |
| `format_double` into an array | 15.98 | 16.07, same instructions |
| `format_double` into a slice of unknown length | 16.35 | 15.54, 7 instructions more |
| `Builder::append_int` | 4.50 | 4.49, same instructions |
| `Builder::append_double` | 16.84 | 16.54, same instructions |
| a line by eight appends | 11.03 | 11.01, same instructions |
| `append_int` on a `String` | 8.39 | 8.39, same instructions |
| `Writer::write_int` | 8.64 | 8.62, same instructions |
| `Address::format`, length unknown | 78.05 | 78.07 |
| `DateTime::format`, length unknown | 10.53 | 10.63 |
| `utf8::encode` into an array of 4 | 1.62 | 1.46, same instructions |
| `utf8::encode` into `bytes[at:]`, for each of 1,024 | 0.66 | 0.73 |

Only the last row pays something, 0.07 ns, for two checks: that of `[at:]` and that of the length.[^measured]

### What old code reports

| Call | What happens |
|---|---|
| `fmt::format_int(text, v)`, an array of at least the size | works as before |
| `fmt::format_int(p, v)`, `fmt::format_int(text + n, v)` | an error: a pointer has no length; write `(Slice<char>){ p, n }` |
| `fmt::format_int(raw, v)`, a `uint8_t` array | an error: an array converts only to a slice of its own element type |
| `fmt::format_int(small, v)`, `char small[16]` | compiles, and now aborts at the call |

The last row changes what a program does. Such code broke the documented contract, and worked only as long as the number was short. That is the purpose of the check.

---

## Public API

```cove
// std::fmt; the same three for uint (uint64_t), double and float
inline size_t format_int(Slice<char> out, int64_t value);
inline size_t _format_int(Slice<char> out, int64_t value, const char *file, int line);
size_t _write_int(char *out, int64_t value);

// std::net, impl Address
size_t format(Slice<char> out) const;
size_t _format(Slice<char> out, const char *file, int line) const;

// std::time, impl DateTime
size_t format(Slice<char> out) const;
size_t _format(Slice<char> buffer, const char *file, int line) const;

// std::text::utf8
enum : size_t {
    ENCODE_BUFFER_SIZE = 4,    // the bytes `encode` may write: the most a code point takes
};

inline size_t encode(uint32_t c, Slice<char> out);
inline size_t _encode(uint32_t c, Slice<char> buffer, const char *file, int line);
```

`ENCODE_BUFFER_SIZE` follows `net::ADDRESS_BUFFER_SIZE`. A bare `BUFFER_SIZE` would mislead in `std::text::simdutf`, which passes `encode` and the constant on and has other functions that write to a buffer.

---

## Implementation

The three functions for `int64_t`. Those for the other types differ only in names and types:

```cove
inline size_t format_int(Slice<char> out, int64_t value) {
    return _format_int(out, value, "", 0);
}

inline size_t _format_int(Slice<char> out, int64_t value, const char *file, int line) {
    if (out.len < BUFFER_SIZE) {
        slice::_short_failed(out.len, BUFFER_SIZE, "the buffer", file, line);
    }

    return _write_int(out.data, value);
}

size_t _write_int(char *out, int64_t value) {
    // the body of today's format_int, with _write_uint for format_uint
}
```

The start of the other three twins. The rest of each body stays:

```cove
// Address::_format, after its assert; the last line returns at - out.data
if (out.len < ADDRESS_BUFFER_SIZE) {
    slice::_short_failed(out.len, ADDRESS_BUFFER_SIZE, "the buffer", file, line);
}

char *at = out.data;

// DateTime::_format, after its assert; _encode the same with ENCODE_BUFFER_SIZE, at its start
if (buffer.len < BUFFER_SIZE) {
    slice::_short_failed(buffer.len, BUFFER_SIZE, "the buffer", file, line);
}

char *out = buffer.data;
```

In the last two twins the parameter is named `buffer`, so that the body can go on using `out` for the pointer.

---

## Ordered Implementation Steps

Run only the targeted checks named here. Start with `make PROFILE=release`.

1. **The tests first.** Add the aborting tests of `## Expected Behaviour` at the end of `fmt_test.cove`, `net_test.cove`, `time_test.cove` and `text/utf8_test.cove`, in the form of the tests of `bitset_test.cove`: `test::expect_abort("fmt_test.cove:<line>: …")`, then the call on that line. An array argument compiles today too, so the tests with an array of too few bytes can be watched failing: they end without the abort they expect. `utf8_test.cove` gains `import std::slice;` and `fmt_test.cove` `import std::slice { Slice };`, each on a line of its own, so number the lines last.
2. **`lib/std/fmt.cove`.** Import `std::slice { Slice }`, which also makes `slice::` usable. Make the four triples. In the four `Builder` methods, `self._len += format_int(out, value);` becomes `self._len += _write_int(out, value);`, and so for the others. Leave the calls with `text`. Doc comments:
    - `out`: "where the text goes, at least `BUFFER_SIZE` bytes; fewer print the line of the call and abort"; for the two float functions also "those after the null may change";
    - `Cost:` of `format_uint`, which says "no allocation, locale or check": a compare, which clang removes for an array;
    - each twin as `_push_last`'s, each `_write_` function short: "`format_int` without the check, for a caller that has tested the room."
3. **`lib/std/net.cove`, `lib/std/time.cove`, `lib/std/text/utf8.cove`.** Add the twins. `time.cove` and `utf8.cove` import `std::slice { Slice }`. Add `ENCODE_BUFFER_SIZE` after `REPLACEMENT` in `utf8.cove`, and use it in `encode`'s example.
4. **`lib/std/slice.cove`.** `_short_failed`'s doc comment names the new users and `"the buffer"`.
5. **`lib/std/text/simdutf.cove`.** Add `ENCODE_BUFFER_SIZE` to its import from `utf8` and to its export list, so that it can still stand in for `utf8`.
6. **Callers.** In `fmt_test.cove`, three calls `format_…(expected + n, …)` become `format_…(expected[n:], …)`. In `bench/compare/source/harness.cove`, `fill_code_points` encodes into `char bytes[utf8::ENCODE_BUFFER_SIZE]` and copies the bytes to `out + i` with `memcpy`, since the last code point ends exactly at the text's end.
7. `make PROFILE=release`, `make PROFILE=release api-docs`, and `## Verification`, items 1 to 3. Steps 1 to 7 are one commit.
8. **Documents**, as `## Documentation Impact` lists them. Second commit.
9. **`.agents/ssot/`**, as listed there. Third commit.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `lib/std/fmt.cove`, `lib/std/net.cove`, `lib/std/time.cove`, `lib/std/text/utf8.cove`, `lib/std/text/simdutf.cove` |
| Modify (a comment) | `lib/std/slice.cove` |
| Modify | `tests/std/source/`: `fmt_test.cove`, `net_test.cove`, `time_test.cove`, `text/utf8_test.cove` |
| Modify | `bench/compare/source/harness.cove` |
| Regenerate | `docs/api/` |
| Modify | the documents and `.agents/ssot/` files of `## Documentation Impact` |

About 75 calls and mentions of the seven functions exist: 27 in `lib/`, 33 in `tests/`, 7 in `bench/` and 8 in `docs/`. Only 10 calls change: 6 inside `fmt.cove`, 3 in `fmt_test.cove` and 1 in the harness. The rest pass an array of the right size.

---

## Expected Behaviour

All rows are unit tests, in debug, in release and under UBSan, unless marked. Each message starts with the test file and the line of the call.

| Call | Today | After |
|---|---|---|
| `format_int` into `char out[31]` | writes; no check | aborts: `the buffer has length 31 and needs at least 32` |
| `format_uint` into `out[40:]` of 64 bytes | an error, no such conversion | aborts: `the buffer has length 24 and needs at least 32` |
| `format_double((Slice<char>){}, 1)` | the same | aborts: `the buffer has length 0 and needs at least 32` |
| `format_float` into `char out[16]` | writes; no check | aborts: `the buffer has length 16 and needs at least 32` |
| `a.format(text)`, `char text[64]` | writes; no check | aborts: `the buffer has length 64 and needs at least 65` |
| `day.format(text)`, `char text[39]` | writes; no check | aborts: `the buffer has length 39 and needs at least 40` |
| `utf8::encode('a', out[5:])` of 8 bytes | an error, no such conversion | aborts: `the buffer has length 3 and needs at least 4` |
| `utf8::encode('a', out[4:])` of 8 bytes | the same | 1 |
| every function into an array of exactly the least size | works | works, the same text and length |
| four numbers written one after another with `expected[n:]` | with `expected + n` | the same text as `Builder`'s appends give |
| by hand: `[[inline]] (void)fmt::format_int(small, 1);`, and a call over several lines | no check | aborts, naming the line where the call is named |
| by hand: the errors of the table under _What old code reports_ | | as shown there |

---

## Verification

1. After step 7: `make test ONLY='std* simdutf api* fmt/std gaps/std-fmt project/test_std* project/test_mocks project/test_vscode'`. The lines `api*` must be `ok`, not `SKIP`; if they are `SKIP`, run `make simdutf` first. The same holds for `simdutf`.
2. **Speed.** Build a program in the release profile that calls `format_int` into an array, `Builder::append_int` and eight appends in a row, each in a function kept out of line, against `lib/` before and after. `objdump -d` must show the same instructions in those functions, apart from addresses and the name `_write_int`. If it does not, stop and report.
3. The size of `lib/` against the budget: `git diff --numstat <base> -- lib` for all lines. For code lines, count the added and removed lines that are neither blank nor part of a comment.
4. After step 8: `make test ONLY='docs/* site tools'`.
5. `make bench-compare` need not run, since the timed calls pass arrays and keep their code. In a copy of `bench/compare` without `math_test.cove` and `text_test.cove`, `cove check --tests` reports no error.

---

## Documentation Impact

| File | Change |
|---|---|
| [docs/std/fmt.md:54](../docs/std/fmt.md#L54) | "nothing checks that it does", and "there is no capacity parameter: it would be a compare in every call" no longer hold. The new text: `out` is a `Slice<char>` of at least `BUFFER_SIZE` bytes; a shorter one prints the line of the call and aborts, in every build; for an array the check costs nothing. Add `buffer[used:]` with the example above |
| [docs/std/net.md:121, 143](../docs/std/net.md#L121), [docs/std/time.md:103](../docs/std/time.md#L103) | the buffer is a `Slice<char>`, checked in every build |
| [docs/std/text.md:67](../docs/std/text.md#L67), [96](../docs/std/text.md#L96) | `encode` needs `utf8::ENCODE_BUFFER_SIZE` bytes, checked; the constant joins the list of names simdutf passes on |
| [docs/std/README.md:115](../docs/std/README.md#L115) | under "Typed arrays": a function that writes into a buffer of a fixed least size takes a `Slice<char>`, names the size as a constant, and checks it in every build |
| [docs/rationale/arrays-as-slices.md:57](../docs/rationale/arrays-as-slices.md#L57) | one sentence: such functions check the slice's length in every build |
| [docs/rationale/numbers-as-text.md:5](../docs/rationale/numbers-as-text.md#L5) | "so they allocate nothing and check nothing" → they allocate nothing and check only that the buffer has that size |
| [docs/rationale/numbers-as-text.md:24](../docs/rationale/numbers-as-text.md#L24) | the "not chosen" entry on a capacity goes. In its place under Cost: the slice's check, free for an array and 6 instructions otherwise |
| [docs/build/projects.md:92](../docs/build/projects.md#L92) | these seven join the list of what every build checks |
| [docs/from-c/text-memory-and-containers.md:21](../docs/from-c/text-memory-and-containers.md#L21) | add: a shorter buffer aborts at the call |

The spec, the README, the tour, the book, `docs/conventions/` and `docs/performance/` need no change. The tour's sentence on `fmt::format_double(buf, x)` stays true.

**`.agents/ssot/`:**

- [array-slices.md](../.agents/ssot/array-slices.md), Decisions: "Output buffers of a fixed least size are a `Slice<char>`, whose length every build checks (user decision, 2026-12-27, approving group 4 of `research/std-slice-parameters.md`, "checking the buffer size in group 4 in every build"): the four `format_` functions of std::fmt, `Address::format`, `DateTime::format` and `utf8::encode`." Update its summary line and the index line in `README.md`.
- The same file, Plan choices, "From plan `output-buffer-slices`, not the user's and open to change": the length asked for is fixed, also for `encode`; the result stays a length; `ENCODE_BUFFER_SIZE`; the message through `_short_failed`.
- [asserts.md](../.agents/ssot/asserts.md): the decision, in one line that links there; under Plan choices, that std::fmt's appends into a builder's room call the unchecked `_write_` functions, safe by their own test of the room.
- [std-fmt.md:11](../.agents/ssot/std-fmt.md#L11): "which must hold `BUFFER_SIZE` (32) bytes, unchecked" is replaced since this plan.
- [std-net.md:20](../.agents/ssot/std-net.md#L20) and [time.md](../.agents/ssot/time.md): `format` takes a `Slice<char>`, checked.

---

## Potential Challenges

- **Release code with a short buffer now aborts.** If a test of std aborts, its buffer is too small: fix the buffer.
- **`fmt.cove` declares `write_digits` and others that are `static`.** The new `_write_` functions cannot be, since the `inline` functions that call them are copied into other modules.
- **The methods `Writer::write_int` and the free function `_write_int`** stand in one module. The free one is no twin of the method, as a method's twin is looked for in its impl.
- **A mock** of `fmt::format_int` no longer sees the numbers a `Builder` writes into its room. No test in the repository mocks it.

---

## Critical Files

- [lib/std/heap.cove](../lib/std/heap.cove), `push_last` and `_push_last`: the twin of a free function, with its doc comment.
- [lib/std/slice.cove:125](../lib/std/slice.cove#L125), `_short_failed`.
- [docs/spec/7-4-lowering.md](../docs/spec/7-4-lowering.md): the rule of twins.
- [docs/conventions/functions-and-errors.md:42](../docs/conventions/functions-and-errors.md#L42): where std checks in every build.
- [plans/implemented/string-length-checks.md](implemented/string-length-checks.md): the same kind of check, and why the appends skip it.
- [docs/conventions/doc-comments.md](../docs/conventions/doc-comments.md) and [WRITING.md](../WRITING.md).

---

## Non-Goals

- **The `out` of simdutf's `to_utf16`, `to_utf32`, `to_base64`, `from_base64`, `from_utf16` and `from_utf32`.** The room they need depends on the text, and nobody has measured such a check.
- **An error at compile time for an array that is too short.** It would need a change of the compiler.
- **A public unchecked form.** Nobody asked for one, and an array costs nothing.
- **`Show::show_value(char *out, size_t size)`** of `std::test`, whose size is no fixed one.

---

## Notes

[^trial]: Steps 1 to 6, but for step 4 and the changed `Cost:` of `format_uint`, were made in a copy of `0b4fa0a87` on top
    of plan `read-buffer-slices` and discarded. `lib/`: 274 lines added, 26 removed; of code, 79 added and 17 removed. The
    lines above allow for the rest. With the new tests, all 867 of std's tests passed in debug and under UBSan, and 849 with
    18 skipped in release; so did the 13 tests of simdutf, the doc examples of the whole library, and the check of
    `bench/compare` without the two files that need `cglm` and `simdutf`. All seven messages came out as shown, with the
    line of the call, also from an `[[inline]]` statement and a call over three lines. AArch64 and RISC-V 64 were not run.
    The documents were not written.

[^encode]: Asking only for the bytes that this code point takes was considered. It would allow a loop to fill a text of
    exact size. But a buffer that is too small would then fail only when the first `€` or emoji arrives, which is the kind
    of mistake that tests with English text miss. In the repository, one caller encodes up to the exact end of a text, the
    benchmarks' harness.

[^inlining]: Compared in `objdump` output, addresses removed, for the three forms: today's, all sixteen appends and
    writes of `fmt.cove` through the public functions (the four with a pointer as `(Slice<char>){ out, BUFFER_SIZE }`), and the form
    of this plan. All gave the same instructions in the appending functions. So no unchecked call is needed for speed. The
    four with a pointer call `_write_int` because it exists for the split, takes the pointer they hold, and saves a debug
    build the compare. This differs from `Builder::commit`, whose check clang could not remove, as the room is not a
    constant.

[^measured]: One program against each `lib/`, release profile (`-O2`, link-time optimization), clang 20, Ryzen 9 7900 under
    WSL2, pinned to core 9. Each figure is the lowest of five runs, taken in turn, each the best of 300 to 4,000 rounds of
    1,023 calls. The load average was about 6 on 24 threads. The highest of the five was within 6% of the lowest, except
    for `append_int` before the change, at 22%. Rows with the same instructions differ by up to 10%, so smaller
    differences mean nothing. "Length unknown" means that the length was read from a `volatile` variable.
