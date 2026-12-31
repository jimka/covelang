# `Str` under `%s` — Implementation Plan

## Overview

Where a call's `printf` format is known when compiling, `%s` takes a `std::string` `Str`:

```cove
io::printf("%s: %d\n", name, count);    // Str name
```

Today this call is an error, and the text is written as `%.*s` with `(int)name.len, name.data`. The new call lowers to exactly that C, with the `Str` read once and its length cut to `INT_MAX`.

The format check of phase 1 already asks clang about the call and already gets a finding that names the `Str` argument and its `%s`. This plan stops reporting that finding as an error and records it for the printer instead. The work is in [src/sema/check_formats.cpp](../src/sema/check_formats.cpp) and [src/backend/c_printer.cpp](../src/backend/c_printer.cpp). It is phase 2 of [research/compile-time-format.md](../research/compile-time-format.md).

**Budget:** `src/` grows by at most **75 lines of code net**, 115 with comments and blank lines. The estimate is 30 lines in `check_formats.cpp`, 22 in `c_printer.cpp`, 4 in `ast.h` and 8 in `check_internal.h`. If the code goes past the budget, stop and report; do not add machinery.

---

## Architecture Decisions

### What the user decided (2026-12-31)

- `printf`'s syntax stays. A mismatch and an unused argument are errors.
- `%s` takes a `Str`, also in `io::printf`, which stops at a zero byte inside the text, as `%.*s` does.
- A format in a variable stays allowed. A struct argument under one stays an error, a `Str` included.
- A later phase lowers `Builder::printf` with a literal format to appends.

Everything below is a choice of this plan and open to change.

### Clang's finding tells where a `Str` goes

A `Str` keeps the stand-in that every struct has in the question, `struct __cove_record__`. Clang then says that `%s` takes `char *` and that this argument is a struct, with the ranges of both. For a `Str` this finding is the answer to "which conversion takes this argument", so Cove needs no reader of formats and no further question.[^cost]

`%d` with a `Str` gives a finding that expects `int`. It stays the error of today.

### Where it belongs, and what goes away

- **Where:** `Checker::format_finding` already turns each finding into an error. It now either records the pair of argument and conversion, or returns the error.
- **Precedent for the lowering:** a matrix operation, whose operands are read several times. `matrix_text` ([src/backend/c_printer.cpp:360](../src/backend/c_printer.cpp#L360)) prints `(t0 = a, t1 = b, value)`, with the temporaries in `ExprDetails::temporary_types` and their declarations before the statement through `Stmt::temporaries`.
- **Rule that changes:** a finding was always an error. `format_findings` is the only reader of findings, and its two callers, `check_formats` and `broken_need`, see only the errors it returns. Neither changes.
- **What goes away:** the early return of `add_format_call` that left a whole call unchecked when one argument's type is unknown (see _An argument Cove cannot tell_).

### The lowering

Each `Str` under a `%s` is stored in a temporary before the call. In the format, `.*` goes before the `s`. In the call, the argument becomes two:

```c
[[maybe_unused]] struct std__string__Str cove_n8_15_1__;
(cove_n8_15_1__ = name, std__io__printf("%.*s: %d\n", (int)(cove_n8_15_1__.len < __INT_MAX__ ? cove_n8_15_1__.len : __INT_MAX__), cove_n8_15_1__.data, count));
```

- **Evaluated once,** in any expression position: a loop condition, `&&`, a `return`. The comma puts every assignment before the call.
- **Order:** the `Str` arguments are evaluated first, from left to right, then the others. C leaves the order of arguments open (C23 6.5.3.3), so this is an order it allows.
- **Always a temporary,** also for a plain variable. Another argument may call a function that changes the variable between the reads of `len` and `data`.
- **The length** is cut to `INT_MAX`, never negative. `__INT_MAX__` is clang's own macro, so no header is needed.
- **An empty `Str` with a null `data`** prints nothing: the precision is 0.[^null]
- **Cost:** one compare for the length over `%.*s` written by hand. An optimized build keeps the temporary in registers.

### Which conversions take a `Str`

Exactly `%s` with any flags and width that clang accepts, but no precision and no argument number:

| In the format | Becomes | |
|---|---|---|
| `%s` | `%.*s` | |
| `%-10s` | `%-10.*s` | |
| `%-*s` with `width, name` | `%-*.*s` with `width, <length>, <data>` | |
| `c ? "%s\n" : "[%5s]\n"` | `c ? "%.*s\n" : "[%5.*s]\n"` | both branches take the same two arguments |
| `%.3s`, `%.*s` | — | an error[^precision] |
| `%1$s` | — | an error[^numbered] |
| `%ls`, `%d` | — | the error of today: they take `wchar_t *` and `int` |
| `%s` of a `scanf` format | — | the error of today, without advice |

A `%s` whose text is not in one literal piece, as `"%-10" "s"` or one that a macro gives, stays an error with the advice to write `%.*s`.

### Which calls

Every call the check covers whose `Str` is one of the callee's `...` arguments: Cove functions and methods with `gnu::format(printf, …)`, and C functions such as `printf`, `snprintf` and `syslog`. A function that reads its own format gets a `%.*s` in it, as from any C caller.

Two calls are left out and stay errors: one outside a function body, which has no statement to hold the temporary, and one whose format describes a named parameter of the callee.

`scanf` is told from `printf` by the finding itself. For a struct under a `printf` conversion, clang's first range is the conversion. For `scanf` it is the argument.[^scanf]

### An argument Cove cannot tell

Today one argument of unknown type leaves the whole call out of the question. With a `Str` in the same call, its `%s` would then stay unrewritten and the program would print nonsense.

So the call is always asked about. The unknown argument gets the struct stand-in and no expression on its line of the question, and a finding about a line without an expression is dropped. The warning stays, with new words for its narrower meaning: `only the C compiler checks it against the format`.

As a result, the other arguments of such a call are checked too, which is more exact than today.

### Generic copies

`io::printf("%s\n", x)` with `x` a `T` is one expression for all copies. The record says which argument goes with which `%s`, and the printer applies it only in a copy where the argument's type is `Str`:

| Copy | Prints |
|---|---|
| `show<Str>` | `(t = x, std__io__printf("%.*s\n", <length of t>, t.data))` |
| `show<const char *>` | `std__io__printf("%s\n", x)` |

The temporary has the type of `x` in each copy. The second copy therefore declares one it does not use, which is `[[maybe_unused]]` and costs nothing.

### Only `Str`

`String` and other types with an impl of `AsStr` stay errors under `%s`; write `name.as_str()`. Spec 7.7 converts them only for a parameter declared `Str`, and not after `...`.[^asstr]

---

## Internal Structure

### What is recorded

```cpp
// src/parse/ast.h, Expr, with the other one-bit flags
/** Type checking: an argument under a `%s`, which each copy where it is a `Str` passes as length and data (spec 7.6). */
bool under_s : 1 = false;

// src/parse/ast.h, ExprDetails
/** Type checking: for a format, the place in literal_text of each `s` of a `%s` under which `under_s` passes its value. */
std::map<size_t, const Expr *> text_conversions;

// src/sema/check_internal.h, FormatCall: `call` loses its const
Stmt *statement = nullptr;  // where a Str's temporary goes; null for a call that passes none under `%s`

// src/sema/check_internal.h, FormatQuestion::Line
const FormatCall *call = nullptr;  // the call it is of
Expr *literal = nullptr;           // for a piece, the format's literal
size_t start = 0;                  // for a piece, its place in the literal's literal_text
```

The map is ordered by place and holds each place once, however many copies record it. The call's `temporary_types` holds the temporaries, with the index of the written argument as the level. `temporary_declarations` prints them as it does a vector operation's.

`Ord`'s `compare` on a `T` also uses `temporary_types` of a call, so the printer must decide by `under_s`, never by `temporary_types`.

### Recording, in `format_finding`

`format_finding` returns `std::optional<std::pair<Loc, std::string>>`, null for a finding that is no error. In the branch for `format specifies type '`:

```cpp
// clang's first range is the conversion for a struct under printf's, the argument for one under scanf's.
bool text_wanted = is_std_str(type) && takes == "char *" && question.lines.at(found.ranges.front().line - 1).is_piece;
bool plain = conversion.find_first_of(".$") == std::string::npos;

if (text_wanted && at.call->statement != nullptr && plain && conversion.ends_with("s'")) {
    pass_as_text(*at.call, arg, piece, piece.start + range.end_col - 2);  // end_col is the column after the `s`

    return std::nullopt;
}
```

`pass_as_text` sets `under_s` and the entry of `text_conversions`, and stores `arg->sem` in the call's `temporary_types` at the argument's index. If the call had no temporaries yet, it inserts the call at the **front** of `statement->temporaries`. The front matters: `char *p = make("%s", s) ?? q;` declares the temporary of `??` with `typeof_unqual` of the whole call, which names the `Str`'s temporary.

### Printing

```cpp
/** Whether `arg` goes to its `%s` as a length and data in the copy being printed: a `Str` there (spec 7.6). */
bool passes_text(const Expr *arg) {
    return arg->under_s && is_std_str(active_instances().substituted(arg->sem));
}
```

- **The format:** the `StringLiteral` case of `unconverted_text` takes `literal_text(*expr)` and inserts `.*` at each place of `text_conversions` whose argument `passes_text`, from the last place to the first.
- **The call:** in the argument loop of `call_body_text`, such an argument adds `<temporary> = <text>, ` to a string `held` and prints the length and the data. If `held` is not empty, `out` becomes `line_mark(expr->loc) + "(" + held + out + ")"` before `check_site_text` wraps it.

### Messages

| Case | Message, before `(spec 7.6)` |
|---|---|
| `%.3s`, `%.*s` or `%1$s` with a `Str` | `'%.3s' takes 'char *', but this argument has type 'struct Str'; a 'Str' goes under a '%s' without a precision or an argument number` |
| a `%s` not in one literal piece | as today, with `; write '%.*s' and pass its length as an 'int', then its data` |
| a `Str` under a format that is not known | as today, with the same advice |
| `scanf`, or a call with no `statement` | `'%s' takes 'char *', but this argument has type 'struct Str'`, no advice |

---

## Ordered Implementation Steps

1. **Tests first.** Add `tests/run/str_formats/` and change `tests/diagnostics/format_arguments` and `format_copies` as `## Expected Behaviour` says. `make test ONLY='run/str_formats diagnostics/format_*'` must fail.

2. **Judge calls with an unknown argument.** A commit of its own.
   - In `add_format_call` ([src/sema/check_formats.cpp:177](../src/sema/check_formats.cpp#L177)), where `known && spelled.empty()`, keep the `note_unknown` with its new words. Drop the `return`, pass `RECORD` as the type and `nullptr` as the expression.
   - `format_finding` returns an optional, and null when `arg` is null. `format_findings` skips a null result.
   - Update the wording in `tests/gaps/format-strings.txt` and `tests/diagnostics`.

3. **Add the fields** of `## Internal Structure`, with `#include <map>` in `ast.h`. Extend the comments of `ExprDetails::temporary_types` and `Stmt::temporaries` with this use. The `static_assert` on `sizeof(Expr)` must still hold.

4. **Carry them in the question.** `note_format` takes `Expr *call` and sets `statement` to `_at.statement` only when `function.variadic && first == function.params.size() + 1`, that is, when the format describes exactly the `...` arguments. `FormatQuestion` gets a member for the current call, which `add` copies to each line. `add_format` takes `Expr *` and counts `start` as `literal_text` joins pieces, one space between two.

5. **Record the finding** in `format_finding`, with `pass_as_text` in the unnamed namespace, and the messages of the table.

6. **Print it** in [src/backend/c_printer.cpp](../src/backend/c_printer.cpp): `passes_text`, the `StringLiteral` case (line 1374) and `call_body_text` (line 666).

7. **Convert std** to the new form where the format is a literal and the argument a whole `Str`: the 9 calls in `lib/std/cli/parser.cove` (lines 835, 889, 891, 1150, 1239, 1265, 1280, 1311, 1393) and the example in `lib/std/fmt.cove:1586`. Then `make PROFILE=release api-docs`.

   `lib/std/test.cove:723` stays, since its precision cuts the text. So do the examples in `lib/std/posix/netdb.cove`, which print `char` arrays.

8. **Convert the documents and write the new rules**, as `## Documentation Impact` lists them.

9. **Commits** follow the repository's layout. No commit message has a co-author trailer: a hook rejects it.

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/check_formats.cpp`, `src/sema/check_internal.h`, `src/parse/ast.h`, `src/backend/c_printer.cpp` |
| Modify | `src/lex/words.h` (hover text of `gnu::format`) |
| Create | `tests/run/str_formats/{main.cove,expected.txt}` |
| Modify | `tests/diagnostics/format_arguments/{main.cove,expected.txt}`, `tests/diagnostics/format_copies/{main.cove,expected.txt}`, `tests/gaps/format-strings.txt` |
| Modify | `lib/std/cli/parser.cove`, `lib/std/fmt.cove`, `docs/api/` (generated) |
| Modify | `docs/spec/7-6-named-variadic-parameters.md`, `docs/spec/7-4-lowering.md`, `docs/spec/7-7-string-literals-as-str.md`, `docs/rationale/named-variadic-parameters.md`, `docs/from-c/text-memory-and-containers.md`, `docs/tour/working-with-c.md`, `docs/conventions/types-and-declarations.md`, `docs/releases.md`, `README.md`, `ROADMAP.md` |
| Modify | `docs/std/{cli,fmt,io,json,map,ordered,sort}.md` |
| Modify | `docs/book/{text,composition,ordered-maps,a-small-grep,a-log-analyser,a-key-value-server,finding-the-slow-part,waiting-for-another-thread}.md` |
| Modify | `docs/examples/{dups,mandelbrot,route,timeit,topwords}.md` |
| Modify | `architecture/4-type-checker.md`, `architecture/5-backend.md`, `.agents/ssot/{format-strings,std-io,README}.md` |

---

## Expected Behaviour

`s` is the `Str` `"ab"`, `i` is 7, `f` is a `const char *` variable.

**Output** (`tests/run/str_formats`, which compares what the program prints):

| Call | Prints |
|---|---|
| `io::printf("%s: %d\n", s, i)` | `ab: 7` |
| `("[%5s] [%-5s] [%*s]\n", s, s, 4, s)` | `[   ab] [ab   ] [  ab]` |
| `("[%s]\n", (Str){})` | `[]` |
| `("[%s]\n", s[0:1])`, not followed by a zero byte | `[a]` |
| `("[%s]\n", z)` with `Str z = "a\0b"` | `[a]` |
| `(i > 0 ? "<%s>\n" : "%s\n", s)`, and the same with `i < 0` | `<ab>`, `ab` |
| `("%" PRId64 " %s\n", n, s)`, `("\x41\t%s\n", s)` | the text after the other pieces |
| `("%s %s\n", s, "c")`, a `Str` beside a C string | `ab c` |
| `("%s\n", next(&calls))` | the text, and `calls` is 1 afterwards |
| `while (count < 3 && !io::printf("%s\n", next(&count)).failed()) {}` | one line per round, each text once |
| the same call in a `for`'s condition, a `return`, a `defer`, a `?:` branch, and nested as another call's argument | each text once |
| a user's `[[gnu::format(printf, 1, 2)]] char *make(…)`: `char *p = make("%s", s) ?? q;` | compiles, and `p` holds `ab` |

A user's `[[gnu::format(printf, 1, 2)]] int precision(const char *format, ...args)` that returns `va_arg(args, int)` gives 2 for `s`, 0 for `(Str){}` and `INT_MAX` for a `Str` of length `(size_t)INT_MAX + 1`.

**Every way to reach a format**, one row per callee; the same test file:

| Reached by | `%s` with a `Str` | `%d` with a `Str` |
|---|---|---|
| `io::printf` | prints it | error |
| `stdout.printf`, `Builder::printf` | prints it | error |
| a trait's method, `x.add(…)` and `Adder::add(&x, …)` | prints it | error |
| C's `printf`, `fprintf`, `snprintf` | prints it | error |
| `[[inline]]` on a function that holds the call, and an `inline` function called from another module | prints it | error |
| a generic function, `show(s)` and `show("text")` from one body | prints both | error for `show(s)` |
| `Box<Str>`'s method that prints `self.value` | prints it | error |

**Errors** (`tests/diagnostics/format_arguments`), in the words of the messages table:

| Call | Today | Expected |
|---|---|---|
| `("%s", s)` | error | none; moves to `correct` |
| `("%.3s", s)`, `("%.*s", 1, s)`, `("%1$s", s)` | error, advice `%.*s` | error, the new advice |
| `("%-10" "s", s)` | error | the same error |
| `(f, s)` | error | the same error |
| `scan("%s", s)` and C's `scanf("%s", s)` | error with advice that does not apply | error without advice |
| `("%*d", s, i)`, `("%ls", s)`, `("%s", string)` with a `String` | error | the same error |
| `("%d %lu", s, b.wide)` | only the warning about `b.wide` | that warning, and the error for `s` |
| `("%s %lu", s, b.wide)` | only the warning | only the warning; built, it prints `s` |

`format_copies` changes in one place: `mixed(s, b)` is now an error, since its `%d` meets a `Str`.

---

## Verification

- `make PROFILE=release`, then `make test ONLY='run/str_formats run/named_varargs run/null_safe diagnostics/format_* gaps/* project/test_named_varargs std/*'`.
- `cove emit` on the example of `## Overview`: the C is that of _The lowering_.
- The generated C of `run/str_formats` compiles without a warning; `tests/run.sh` builds `run/` tests with `STRICT_C`, warnings as errors. Clang gave none for this C with `-Wall -Wextra -Wpedantic`.
- `git grep -nE '%[-0-9*]*\.\*s' lib docs` lists only the places that _Documentation Impact_ keeps.
- **Time:** a cold `cove check` of `tests/std`, before and after. The number of questions must not change, so expect no measurable difference.
- `make lint`; `python3 tools/docs/prose_check.py` on the changed documents; `make docs`.
- Size: `git diff --numstat main -- src`, and the count without comments and blank lines, against the budget.
- One full `make test` at the end; `make test-checked` once on the tip, as `src/` changes.

## Documentation Impact

**Rules:**

- **Spec 7.6, Formats:** what `%s` takes, the table of _Which conversions take a `Str`_, the lowering with its C, the cut at `INT_MAX`, the order of evaluation, and that C's functions stop at a zero byte in the text. Say that in a call with an argument of unknown type the other arguments are checked. Say why the lowering is C23-equivalent.
- **Spec 7.4:** the sentence on temporaries of vector operations also names a `Str` under `%s`. **Spec 7.7:** "not after `...`" links to 7.6 for `%s`.
- **Rationale:** the same page's "Checked formats": the Cove call beside its C, the cost, and "Not chosen": taking the shorter of a precision and the length. Its sentence "the generated C is the same" is no longer true for a `Str`.
- **`docs/from-c/text-memory-and-containers.md`:** a row, C's `printf("%.*s", (int)n, p)` beside `io::printf("%s", s)` with a `Str`. **Conventions:** print a `Str` with `%s`, and use `%.*s` only for a pointer and a length. **Tour:** one sentence.
- **`docs/std/io.md`** (lines 205 and 221) and **`docs/std/fmt.md`** (the table of conversions): `%s` takes a `Str`; the zero byte. In `fmt.md`, `%.*s` stays in the table, since it is what `printf` reads at run time.
- **`docs/book/text.md`** (Printing a text): use `%s`; the paragraph on `%.*s` becomes one sentence on C's texts. **`docs/book/a-log-analyser.md:310`** explains `%-10s` in place of `%-10.*s`.
- **`src/lex/words.h`**, `gnu::format`: `%s` also takes a `Str`.
- **`docs/releases.md`, Unreleased:** in the line on checked formats, replace "Write a `Str` as `%.*s` …", which no release has asked for, with "`%s` now takes a `Str`".
- **`README.md:83`**, and **`ROADMAP.md`** lines 30 and 314: only the lowering to appends is open.
- **`architecture/4-type-checker.md`** (Formats of `printf` calls): a finding that is no error, what it records, the unknown argument. **`5-backend.md`** (`Str`, slices and their checks): the lowering.
- **`.agents/ssot/format-strings.md`:** the decision on `%s` is implemented; this plan's choices; `Str` only. Known gaps: a call through a header's macro or a function pointer passes a `Str` as a struct, as before, and for a macro only the C compiler warns; null `data` with precision 0. The gap on wide bit-fields now concerns that argument alone. `std-io.md` and the index line follow.

**Examples to convert:** every `%.*s` in the pages of the files table whose argument is a whole `Str`, about 35 calls. An example whose line then fits is joined to one line.

**What stays `%.*s`:**

- `docs/std/encoding.md:33`, `docs/std/net.md:71` and `netdb`'s examples, which print `char` arrays.
- All of `tests/` and `bench/`. The calls stay right, several test `%.*s` itself or a pointer with a length, and other branches are changing the parsers' tests.

---

## Potential Challenges

- **Clang's ranges are not a documented interface.** A new LLVM version may order them differently. The `scanf` and `printf` rows of `format_arguments` fail then; the installed version is fixed when cove is built.
- **A `#line` inside the call.** An argument on a line of its own carries a line mark. Its text now comes before the callee's, whose own mark follows it. Test a call that spans three lines with a `Str` on the last.
- **An index of an argument as the level.** `hold_temporary` takes a `VectorTemporary` and the statement being checked, neither of which fits here, so `pass_as_text` writes `temporary_types` itself.
- **Other branches** change `docs/std/json.md`, `docs/releases.md` and `.agents/ssot/README.md`. Convert `json.md`'s two calls as they are on `main` when this branch is rebased.

## Critical Files

- [src/sema/check_formats.cpp](../src/sema/check_formats.cpp), all of it, and [plans/implemented/printf-format-check.md](implemented/printf-format-check.md) (Reading a finding).
- [src/backend/c_printer.cpp](../src/backend/c_printer.cpp): `matrix_text` (the precedent), `temporary_name`, `call_body_text`, `temporary_declarations`.
- [src/backend/c_statements.cpp:188](../src/backend/c_statements.cpp#L188): how a statement declares its temporaries.
- [src/sema/check_copies.cpp:112](../src/sema/check_copies.cpp#L112), `broken_need`: how a copy's format is judged.
- `docs/spec/7-4-lowering.md` (temporaries) and `docs/spec/7-6-named-variadic-parameters.md` (Formats).

## Non-Goals

- **Lowering `Builder::printf` to appends.** The next phase. It can start from what this plan records: each `Str`, its place in the format and its temporary.
- **`String` and other string types under `%s`,** a precision with a `Str`, and numbered arguments.
- **Checking calls through a function pointer or a header's macro.** They stay the C compiler's, as in phase 1.

## Notes

[^cost]: The question's text for a call with a `Str` is the same as today, so no question is added and no answer becomes larger. The finding was made in phase 1 too, where it became an error. Only its use changes. Phase 1 measured about 0.08 ms for each call with a finding, on a cold check. Checked with clang 20 on 2026-12-31: for `%s`, `%10s` and `%-*s` the last range covers exactly the conversion's text; for `c ? "%s\n" : "[%5s] %d\n"` clang gives one finding per branch.

[^null]: C asks for a pointer to an array also when the precision is 0, so a null one is undefined on paper. glibc, musl and `std::fmt` write nothing, and `%.*s` written by hand has had the same case until now. Writing `data ? data : ""` would add a test to every call for no known C library.

[^precision]: The shorter of the two would need Cove to read the precision out of the conversion, replace it, and for `%.*s` read one more argument twice. That is a parser of conversions, which this design avoids. To print at most `n` bytes, write `%.*s` with the shorter of `n` and `s.len` as an `int`, then `s.data`. `s[0:n]` is no substitute: it aborts when the text is shorter than `n`, so no document may recommend it for this without saying so.

[^numbered]: C's form with a length is `%1$.*2$s`, and every later number in the format would move up by one.

[^scanf]: Checked with clang 20 on 2026-12-31, for a function with `gnu::format(scanf, 1, 2)` and for C's `scanf`: the ranges are `[argument][conversion]`, against `[conversion][argument][conversion]` for `printf`. libclang exposes no format attribute for C's functions, so the finding is the only source that covers both.

[^asstr]: The conversion to a view is a rewrite of the argument to `x.as_str()`, made while the call is checked. Under a format it would have to happen after all bodies are checked, and per copy for a `T`. It can be added later without breaking code, since it turns an error into a valid call.

## Implementation Notes

- **A macro that implements the function.** The plan left every macro call unchecked. But with `-O2 -D_FORTIFY_SOURCE=2`, glibc's `printf`, `fprintf`, `snprintf` and `syslog` are macros over functions without a format attribute, so `printf("%s %d\n", s, 7)`, right in a debug build, printed `ab 2` in a hardened one, with no message from cove or clang. `call_type` now calls `note_format` for a macro that hides a C function of its name and whose `...` starts where the function's format is. A macro that passes other arguments on, as one that adds a line number, is left alone. It is a commit of its own, tested by `hardened` in `run/str_formats` and `traced` in `diagnostics/format_arguments`.
- **An argument Cove cannot tell is an `int`, not the struct.** clang stops reading a format at a `*` whose argument is no `int`. So in `"%*d %s"` with an untold width, the `%s` gave no finding, and its `Str` went as a struct with no error. With an `int` as the stand-in, clang reads on, and a finding about that argument is dropped as before. Found by the audit; tested by the two `*` calls of `run/str_formats` and by `%*d` in both `diagnostics/format_*` tests, which failed first.
- **More calls outside the check** are recorded as known gaps with a case each: a function that forwards `...args` without `gnu::format`, and C's own functions under `-fno-builtin`. `.agents/ssot/std-io.md` needed no change.
- **An escape in the conversion.** `"%\0563s"` spells a precision that looking for `.` misses, and its C would be `%.3.*s`. A conversion with a backslash in it gets the error with the advice to write `%.*s`.
- **`FormatQuestion::Line::is_piece` is gone:** `literal` says the same, null for a line that is no piece.
- **Documents:** `docs/book/a-log-analyser.md` and `docs/std/ordered.md` passed a pointer whose members were read, so they now print `*self` and `w.word`. A known gap for calls through a function pointer has a case, `gap:format-through-a-pointer`.
