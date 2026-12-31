# Check of printf Formats — Implementation Plan

## Overview

`cove check`, and so the editor and every build, checks the arguments of a call against its `printf`-style format. Each mismatch is an error at its place in the Cove source, with Cove's type names:

```cove
io::printf("%s has %d\n", name, count);    // Str name, size_t count
```
```text
main.cove:8:31: error: '%s' takes 'char *', but this argument has type 'Str'; write '%.*s' and pass its length as an 'int', then its data (spec 7.6)
main.cove:8:37: error: '%d' takes 'int', but this argument has type 'unsigned long' (spec 7.6)
```

Today `cove check` says nothing. Only clang warns, at build time and in lowered names, and the build succeeds.

Clang judges the format. The checker gathers the format calls of a module and asks libclang about all of them in one question, through the existing `CReader::ask` ([src/sema/c_questions.cpp:836](../src/sema/c_questions.cpp#L836)). It then reports clang's findings as Cove's errors. The new code lives in one file, `src/sema/check_formats.cpp`, called from `Checker::check_call_arguments` and `check_types`.

This is phase 1 of [research/compile-time-format.md](../research/compile-time-format.md).

**Budget:** `src/` grows by at most **230 lines of code net**, 340 with comments and blank lines. The estimate is 170 lines in `check_formats.cpp`, 25 for reading clang's ranges, 15 of declarations, 10 for generic copies and 5 for the calls. If the code goes past the budget, stop and report; do not add machinery.

---

## Architecture Decisions

### What the user decided (2026-12-31)

- `printf`'s syntax stays. There are no `{}` placeholders.
- A mismatch is an error, not a warning.
- An argument that no conversion uses, as in `printf("%d\n", 1, 2)`, is an error too, although C allows and ignores it.
- A format in a variable stays allowed, and its other arguments are not judged. A struct, union, vector or matrix passed under one is an error already in this phase, since no conversion takes one.
- In a later phase `%s` takes a `Str`, also in `io::printf`, which there stops at a zero byte as `%.*s` does. Until then a `Str` under `%s` is an error whose message says what to write today.

Everything below is a choice of this plan and open to change.

### Clang judges the format; Cove words the finding

The checker writes each call as C, with a stand-in value of the right type for each argument, and reads clang's `-Wformat` findings.[^why-clang] Cove holds no table of conversions and never reads a format itself. Flags, widths, `%1$d`, `%m`, `scanf` and length modifiers therefore follow clang with no code for them.

The precedent is `Checker::as_c_reads` ([src/sema/check_operands.cpp:451](../src/sema/check_operands.cpp#L451)). It writes a question with stand-ins, asks for clang's warnings that are errors in Cove, and maps an error's line and column back to the source.

### Where it belongs, and what goes away

- **Where:** `check_call_arguments` is the one place every call form passes through with its callee's function type and declaration. It records the call. The question goes through `CReader::ask`, so it is cached as other answers are.
- **What changes there first:** `MacroAnswer::Error` gains the source ranges clang attaches to a finding. Clang's finding about an argument names its conversion only by a range.
- **What goes away:** clang's warning at build time for these calls, since the build now stops before the C compiler runs.
- **Rule that changes:** `MacroAnswer::errors` held errors and `CWarnings::Stricter` warnings only. It now holds format findings too, in `CWarnings::Some` questions. The other askers with `Some` are `CReader::returns` ([src/sema/c_questions.cpp:1034](../src/sema/c_questions.cpp#L1034)) and two places in [check_constant.cpp](../src/sema/check_constant.cpp) (lines 66 and 994). None of the three holds a call with a format, so their answers do not change.

### One question per module

The calls of a module are asked about together, after every body is checked, in `Checker::check_formats`. One question per call costs 1.5 to 2.2 ms; one question with 100 calls costs 5 to 6 ms.[^cost] `_inline_calls` is the precedent for calls gathered first and checked later.

The errors of a module's formats therefore come after its other errors, as those of `[[inline]]` calls do.

### Which calls are checked

| Callee | Checked when | The format argument | The question calls |
|---|---|---|---|
| Cove function or method | its declaration has `gnu::format(kind, f, a)`, however spelled | parameter `f`, counting a hidden `self` as 1 | a declaration `__cove_format__` with `[[gnu::format(kind, 1, 2)]]` |
| C function | it is variadic and its last named parameter points to `char` | that last named parameter | the C function itself, `(fprintf)(0, …)` |
| anything else: a function pointer, a macro, a call of unknown type | never | | |

A C function is called by its own name because clang knows its attribute, also the implicit one of `printf` and `fprintf`, which libclang does not expose. A C function without the attribute, such as `execl`, gives no finding. The parentheses keep a macro of the same name from replacing it. Each named argument other than the format is written `0`.

`kind` is copied from the attribute, so `scanf` formats are checked at no cost in code.[^scanf]

A call that forwards, `say("%d\n", ...args)`, and a function with `a` 0 use `[[gnu::format(kind, 1, 0)]]` and pass no arguments. Clang then checks the format's own text only.

### Which formats are read

- **A string literal**, with its macro pieces: `"%" PRId64 "\n"`. Clang expands the macro, so nothing is guessed.
- **A `?:` whose branches are such formats**, at any depth and in parentheses. Clang checks both branches. `lib/std/cli/parser.cove:1239` has one.
- **Any other format** is not known when compiling. Then only arguments that no conversion of any format takes are errors: a struct, a union, a vector or a matrix. The question writes the format `"%p%p…"`, one `%p` per such argument, and passes only those. This makes `io::printf(f, s)` with a `Str` `s`, silent today, an error.

### Arguments are written by type, without Cove's tags

What clang says depends only on an argument's type, so each is written `(*(__typeof__(T) *)0)`. `Checker::format_type` gives `T`:

| Argument's type, arrays and functions decayed | `T` |
|---|---|
| `int`, `char *`, `size_t`, any type that holds no tag | as `c_declaration(type, "")` spells it |
| an enum | its underlying type |
| a struct, union, vector or matrix | `struct __cove_record__` |
| a pointer to a struct or enum | the above and ` *` |
| `void`, or a type Cove cannot tell | none: the call is not asked about |

No Cove tag reaches the question, so two block tags of one name cannot clash in a module's question. A module that uses only Cove functions, with plain literals, needs no headers either.

### When Cove cannot tell a type

A call with an argument whose type Cove cannot tell is left out of the question. `Checker::note_unknown` warns at that argument that only the C compiler checks the format. It stays silent after an error, and where the type was reported before, as elsewhere.

A bit-field of a type wider than `int` is such an argument too: C may promote it to `int`, by its width, which `Expr` does not have. Test it with `is_bit_field(arg)` and `_types.promoted(arg->sem)` being neither `int` nor `unsigned`. Its reason is `"C may promote a bit-field to 'int', by its width"`, made with `_types.untold`.

### An argument whose type depends on a type parameter

`io::printf("%d\n", x)` with `x` a `T` is right for `T` `int` and wrong for `Str`. The call becomes a `CopyNeed`, which `list_copies` judges for each copy with that copy's types. This is how a conversion that depends on `T` is judged already. All arguments of such a call are judged per copy, so a generic function that nothing calls reports nothing.

---

## Internal Structure

### Types

```cpp
// check_internal.h
/** A call checked against its format once every body has been (Checker::check_formats, spec 7.6). */
struct FormatCall {
    const Expr *call = nullptr;
    std::string kind{};  // `printf`, as a Cove function's gnu::format says; empty for a C function, whose clang knows
    size_t format = 0;   // the written argument that is the format
    size_t first = 0;    // the first that the format describes; the number of arguments for none
};

struct CopyNeed { …; FormatCall format{}; };   // its `call` null in every other need

// Checker
void note_format(const Expr *call, const SemType &function, size_t skipped, const Decl *declaration);
void check_formats(const Module &module);
std::string format_type(const SemType *type);
std::vector<std::pair<Loc, std::string>> format_findings(const std::vector<FormatCall> &calls);
std::unordered_map<const Module *, std::vector<FormatCall>> _format_calls;

// c_headers.h, in MacroAnswer::Error
std::vector<TextRange> ranges{};  // clang's, of a format's finding: the argument's, the conversion's last
```

### The question

Every piece of a format and every argument stands on a line of its own, from column 1 for a piece. So a line tells which expression a finding is about, and a column is an offset in the piece. For `io::printf("%s has %d\n", name, count)` and `fprintf(stderr, "%" PRId64 "\n", n)`:

```c
struct __cove_record__ { char __cove_none__; };
void __cove_formats__(void) {
{ [[gnu::format(printf, 1, 2)]] void __cove_format__(const char *, ...); __cove_format__(
"%s has %d\n"
, (*(__typeof__(struct __cove_record__) *)0)
, (*(__typeof__(unsigned long) *)0)
); }
{ (fprintf)(0,
"%"
PRId64
"\n"
, (*(__typeof__(long) *)0)
); }
}
```

A `?:` is written `(*(bool *)0) ? (` pieces `) : (` pieces `)`, its punctuation on lines of its own. Beside the text, `format_findings` fills a vector with one entry per line: the `Expr` on it, or null, and whether it is a piece of a format.

The question is `{.kind = CQuestion::Kind::Check, .text = …, .macros = …, .warnings = CWarnings::Some}`. `macros` and the asking module are as in `as_c_reads` (lines 522 and 523), so a copy asks in the module it goes into.

### Reading a finding

A finding has clang's line, column, text and ranges. Measured with clang 20, `[A]` being an argument's range and `[C]` a conversion's:

| Clang's text | Place | Ranges |
|---|---|---|
| `format specifies type 'int' but the argument has type …` | the argument | `[A][C]`, or `[C][A][C]` for a struct |
| `field width should have type 'int', but argument has type …`, also `field precision` | the `*` in the format | `[A][C]` |
| `more '%' conversions than data arguments` | the conversion | `[C]` |
| `data argument not used by format string` | the argument | the format, twice |
| any other, as `flag '0' results in undefined behavior with 's' conversion specifier` | in the format | `[C]` |

- The **argument** of a finding is the expression of the first range whose line holds an argument, else of the finding's own line if that holds one.
- The **conversion** is the text of the last range: a part of the piece on that line. It is unknown when the range spans two lines or the piece is a macro's name; then the message says `a conversion` in place of `'%d'`.
- The **expected type** is the first text in single quotes.

| Finding | Reported at | Message |
|---|---|---|
| a type | the argument | `'%d' takes 'int', but this argument has type 'unsigned long' (spec 7.6)` |
| a width or precision | the argument | `the width of '%*d' takes 'int', but this argument has type 'unsigned long' (spec 7.6)`; `the precision of '%.*s' …` |
| a `Str` where `char *` is expected | the argument | as above, then `; write '%.*s' and pass its length as an 'int', then its data` before `(spec 7.6)` |
| any finding under a format that is not known | the argument | `no conversion of a format takes a value of type 'Str'`, with the same advice for a `Str` |
| more conversions | the conversion in the piece | `'%d' has no argument (spec 7.6)` |
| not used | the argument | `no conversion of the format uses this argument (spec 7.6)` |
| any other | the place in the piece | `the C compiler does not take this format: <clang's text> (spec 7.6)` |

The argument's type is always `describe_type(in_copy(arg->sem))`, never clang's text. A place in a piece is `loc_at(*piece->loc.file, piece->loc.offset + column - 1)`; for a macro's name it is the name. An error of the question that is no format finding, such as a call clang rejects, is ignored.

---

## Ordered Implementation Steps

1. **Tests first.** Add `tests/diagnostics/format_arguments/` (`main.cove`, `expected.txt`) and `tests/diagnostics/format_copies/` from `## Expected Behaviour`. `make test ONLY='diagnostics/format_*'` must fail.

2. **Let a `Some` question see format findings** ([src/sema/c_questions.cpp](../src/sema/c_questions.cpp)).
   - Add `"-Wformat"` to `WARNING_FLAGS` (line 47), whose array gets 4 entries. It turns its subgroups on as well.
   - Add beside `STRICTER` a constant `FORMAT_FLAGS`: `-Wformat`, `-Wformat-extra-args`, `-Wformat-insufficient-args`, `-Wformat-invalid-specifier`. Do not list `-Wformat-security`, `-Wformat-zero-length` or `-Wformat-nonliteral`: they are not mismatches.
   - In `UnitReader::read_errors` (line 619), a flag in `FORMAT_FLAGS` makes `wanted` true. No other question turns these warnings on.
   - For such a finding, fill `Error::ranges` from `clang_getDiagnosticNumRanges` and `clang_getDiagnosticRange`, each end by `clang_getPresumedLocation`. Take the end as libclang gives it: it is the column after the last byte.
   - Add both functions to `COVE_LIBCLANG_FUNCTIONS` in [src/sema/libclang.h](../src/sema/libclang.h).

3. **Keep the ranges in the cache.** Add `ranges` to `MacroAnswer::Error` ([src/sema/c_headers.h:554](../src/sema/c_headers.h#L554)) and to the list of errors in `answer_fields` ([src/sema/c_cache.cpp:335](../src/sema/c_cache.cpp#L335)). Update the comments of `Error::warning`, `CWarnings` and `WARNING_FLAGS`. The cache key holds cove's build ID, so old files are not read.

4. **Write `src/sema/check_formats.cpp`** with the license header, `format_type`, `note_format`, `format_findings` and `check_formats`. The Makefile finds it by itself. Move `holds_tag` ([src/sema/check_macros.cpp:227](../src/sema/check_macros.cpp#L227)) out of its unnamed namespace and declare it in `check_internal.h`.
   - `note_format` finds the attribute in `declaration->attrs`, then in `declaration->group->attrs`, by `prefix == "gnu"` and `name == "format"`. It reads `f` and `a` with `std::from_chars`, and returns if either is no plain number: clang then remains the only check.
   - It finds the written argument of a parameter by `Expr::argument_position`, as `check_call_arguments` does. If the format has no written argument, because a default is used, it returns.
   - If an argument from `first` on has a type for which `holds_param` is true, it calls `add_copy_need({.loc = call->loc, .format = …})`. Otherwise it appends to `_format_calls[_at.module]`.

5. **Call it.** `check_call_arguments` ends with `note_format(call, *pointer->base, skipped, declaration)`. A call with a wrong number of arguments must not reach it, so return before it when `miscounted`. In `check_types` ([src/sema/check.cpp:717](../src/sema/check.cpp#L717)), call `check_formats` for each module in order, after `close_written_names(program)` and before `list_copies()`: every enum's underlying type is decided there.

6. **Judge copies.** In `broken_need` ([src/sema/check_copies.cpp:99](../src/sema/check_copies.cpp#L99)), before the other cases, a need with `format.call` returns `"has a call that does not fit its format: "` and the first finding's message, or an empty string. In `list_copies`, `does` for it is `"formats its arguments"`. `note_unknown` is not called while `_at.copy_args` is set. Update the comment of `CopyNeed`.

7. **Run the checks** of `## Verification`, and fix what newly fails in existing code by correcting the call, never by weakening the check.

8. **Documents**, as `## Documentation Impact` lists them.

9. **Commits** follow the repository's layout. No commit message has a co-author trailer: a hook rejects it.

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `src/sema/check_formats.cpp` |
| Modify | `src/sema/check_internal.h`, `src/sema/check_expr.cpp`, `src/sema/check.cpp`, `src/sema/check_copies.cpp`, `src/sema/check_macros.cpp` |
| Modify | `src/sema/c_questions.cpp`, `src/sema/c_headers.h`, `src/sema/c_cache.cpp`, `src/sema/libclang.h` |
| Modify | `src/lex/words.h` (hover text of `gnu::format`) |
| Create | `tests/diagnostics/format_arguments/{main.cove,expected.txt}`, `tests/diagnostics/format_copies/{main.cove,expected.txt}`, `tests/gaps/format-strings.txt`, `.agents/ssot/format-strings.md` |
| Modify | `.agents/ssot/README.md`, `.agents/ssot/std-io.md`, `ROADMAP.md`, `architecture/4-type-checker.md`, `architecture/4-type-checker-generics-and-vectors.md`, `architecture/6-c-headers.md` |
| Modify | `docs/spec/7-6-named-variadic-parameters.md`, `docs/rationale/named-variadic-parameters.md`, `docs/tour/working-with-c.md`, `docs/std/io.md`, `docs/std/fmt.md`, `docs/book/variables-and-numbers.md`, `docs/book/text.md`, `docs/releases.md`, `README.md` |

---

## Expected Behaviour

All of these are tested by `tests/diagnostics`. `n` is a `size_t`, `i` an `int`, `s` a `Str`, `v` a `char *`, `f` a `const char *` variable.

**Mismatches**, through `io::printf` unless shown:

| Call | Today | Expected error |
|---|---|---|
| `("%d", n)` | silent | at `n`: `'%d' takes 'int', but this argument has type 'unsigned long'` |
| `("%s", s)` | silent | at `s`: `'%s' takes 'char *', but this argument has type 'Str'; write '%.*s' and pass its length as an 'int', then its data` |
| `("%.*s", n, v)` | silent | at `n`: `the precision of '%.*s' takes 'int', …` |
| `("%*d", s, i)` | silent | at `s`: `the width of '%*d' takes 'int', … type 'Str'`, without the advice |
| `("%s %d", v)` | silent | at the `%d` in the literal: `'%d' has no argument` |
| `("%d", i, i)` | silent | at the second `i`: `no conversion of the format uses this argument` |
| `("%q", i)` | silent | in the literal: `the C compiler does not take this format: …` |
| `("%2$d %1$s", v, n)` | silent | at `n`: `'%2$d' takes 'int', …` |
| `("%" PRId64, i)` | silent | at `i`: `a conversion takes 'long', but this argument has type 'int'` |
| `(i ? "%d" : "%s", i)` | silent | at `i`: `'%s' takes 'char *', …` |
| `(f, s)` | silent, also in the build | at `s`: `no conversion of a format takes a value of type 'Str'; …` |
| a user's `[[gnu::format(scanf, 1, 2)]] int scan(…)`: `scan("%d", i)` | silent | at `i`: `'%d' takes 'int *', …` |

**No error:** `("%d %c %hhd", i, i, i)`, `("%zu %lu", n, n)`, `("%x", i)`, `("%p", v)`, `("%.*s", (int)s.len, s.data)`, `("%%")`, `("")`, `(f, i)`, `("%d", ONE)` for an enumerator, `("%s", array)` for a `char[4]`, and `execl("/bin/ls", "%d", nullptr)`.

**Cannot tell:** `("%lu", b.wide)` with `unsigned long wide : 20;` gives one warning, `Cove cannot tell the type of this operand, so only the C compiler checks the format: …`, and no error.

**Every way to reach a format**, each with one mismatch, one correct call and one unused argument. Make this grid one test file, `format_arguments`:

| Reached by | Wrong type | Correct | Unused argument |
|---|---|---|---|
| Cove function, `io::printf` | error | none | error |
| method with a hidden `self`, `stderr.printf`, `Builder::printf` | error | none | error |
| `Type::method(&x, …)` naming `self` | error | none | error |
| C function, `printf`, `fprintf`, `snprintf`, `syslog` | error | none | error |
| spelled `gnu::__format__(printf, 1, 2)` | error | none | error |
| forwarding, `say("%q", ...args)` | error for the format's text | none | not possible |
| a named argument for a parameter before the format | error | none | error |
| a line the preprocessor skips | none | none | none |

**Generic copies** (`format_copies`): with `void show<T>(T x) { io::printf("%d\n", x); }`, `show(1)` gives no error. `show(s)` gives `'show<Str>' cannot be copied: it has a call that does not fit its format: '%d' takes 'int', but this argument has type 'Str' (spec 7.6)`, and a note at the call. Without any call of `show` there is no error.

**Known gaps** (`tests/gaps/format-strings.txt`, listed in the new ssot file). The C compiler still warns about each at build time:

- `format-in-a-constant`: a format in a `const char` array, which clang reads and Cove treats as unknown;
- `format-through-a-macro`: a function-like macro of a header that calls `printf`.

---

## Verification

- `make PROFILE=release`, then `make test ONLY='diagnostics/format_* gaps/* run/named_varargs run/attribute_spellings project/test_named_varargs'`.
- By hand: `build/release/cove check` on the program in `## Overview`; then `cove build` prints the same errors and does not reach the C compiler.
- **Newly failing code.** A search over 2,290 calls with a literal format in `lib/`, `docs/`, `tests/`, `bench/` and `src/lex/words.h` found no call whose conversions and arguments differ in number, so **no missing or unused argument is expected**. Wrong types are expected in none of the programs that are built, since clang would warn there today and no expected output holds such a warning. Only programs that are checked and never built may have one; the 17 lines with a `printf` in `tests/diagnostics` show none by reading. New "cannot tell" warnings are possible in `tests/diagnostics/macro_of_two_readings`.[^search]
- **Time.** Compare a cold `cove check` of `tests/std`, with an empty `XDG_CACHE_HOME`, before and after. Expect about 5 ms more per module that has format calls, 20 ms where the question needs C headers and is the module's first. A second check adds nothing measurable. If a cold check grows by more than 5 %, report it.
- `make lint`; `python3 tools/docs/prose_check.py` on the changed documents; `make docs`.
- Size: `git diff --numstat main -- src`, and the count without comments and blank lines, against the budget.
- One full `make test` at the end; `make test-checked` once on the tip, as `src/` changes.

## Documentation Impact

- **Spec 7.6:** a section on formats: which calls are checked, that each mismatch and each unused argument is an error, what happens for a format that is not known, for a type parameter and for a type Cove cannot tell. State that C allows an unused argument and Cove does not.
- **Rationale, `named-variadic-parameters.md`:** why it is an error, that it costs nothing at run time, and "Not chosen": `{}` placeholders, and a table of conversions in Cove.
- **Book:** `variables-and-numbers.md:68` says that Cove warns when it builds and may name `std__io__printf`. `text.md:77` says that Cove warns about a `Str` under `%s`. Both become errors in the editor, with Cove's names.
- **Tour, `working-with-c.md`** (variadic functions): one sentence. **`docs/std/io.md`** and **`docs/std/fmt.md`** (line 172): the format is checked by Cove.
- **`README.md:83`:** the feature line on named variadic parameters mentions checked formats.
- **`src/lex/words.h`**, `gnu::format`: it "has Cove check" the arguments, and `"%s"` with 12 "is an error".
- **`docs/releases.md`, Unreleased:** a section for the language, as this can break code: what is an error now, and that `Str` takes `%.*s`.
- **`architecture/4-type-checker.md`:** a heading "Formats of `printf` calls". `4-type-checker-generics-and-vectors.md`: the new kind of `CopyNeed`. `6-c-headers.md`: `check_formats` as an asker of `Check` in the table, `Error::ranges`, `-Wformat` in `WARNING_FLAGS`.
- **`.agents/ssot/format-strings.md`**, a new area with a line in the README: the five user decisions with their date, this plan's choices, the two gaps and the wide bit-field. `std-io.md`, which says that formatting moves to compile time, links to it.
- **`ROADMAP.md:314`** and the table at line 30: the item becomes "Partly done"; the check is done, and a `Str` under `%s` and the lowering are open.

---

## Potential Challenges

- **An enum's underlying type may be unknown** for a header's enum. `format_type` then returns nothing and the call is left out with a warning; test one header enum under `%d`, which must give neither.
- **Unfinished text while typing**, as `io::printf("%d", )`: errors inside a marked range are already dropped (`mark_unfinished`), as these errors have ordinary places.
- **The user's flags must not decide.** `HeaderReader` drops a `-w` of theirs ([src/sema/c_headers.cpp:142](../src/sema/c_headers.cpp#L142)), and `WARNING_FLAGS` come after a `-Wno-format`. Test one check with each.

## Critical Files

- [src/sema/check_operands.cpp:436](../src/sema/check_operands.cpp#L436), `as_c_reads`: the precedent.
- [src/sema/c_questions.cpp](../src/sema/c_questions.cpp): `WARNING_FLAGS`, `question_unit`, `read_errors`, `ask`, and `CReader::returns`, the smallest question with `CWarnings::Some`.
- [src/sema/check_expr.cpp:900](../src/sema/check_expr.cpp#L900), `check_call_arguments`, and `Expr::argument_position` in [src/parse/ast.h:1208](../src/parse/ast.h#L1208).
- [src/sema/check_copies.cpp](../src/sema/check_copies.cpp): `list_copies`, `broken_need`.
- [src/backend/c_printer.cpp:907](../src/backend/c_printer.cpp#L907), `va_variant_attributes`: the only reader of `gnu::format` today.
- `architecture/4-type-checker.md` (The arguments of a call) and `architecture/6-c-headers.md` (Questions to libclang).

## Non-Goals

- **A `Str` under `%s`, and the lowering of formats to appends.** Later phases. This plan helps the first: every checked call is recorded in one place with its format and arguments. That phase changes what `format_type` writes for a `Str` under `%s`.
- **Suggesting the right conversion**, as clang's fix `%zu`. The message names both types; an editor fix can come later from the same finding.
- **Warnings that are off by default in clang**, such as `%d` for an `unsigned`. A build that asks for them still gets them from the C compiler.
- **A C function whose format is not its last named parameter.** None of libc's is so. Clang still warns.
- **`vprintf("…", args)`** and other C functions that take a `va_list`: clang checks only the format's text there, at build time.

## Notes

[^why-clang]: The alternative was for Cove to read the literal and compare its own types by clang's rules. That needs a reader of flags, widths, lengths and conversions, clang's table of which types each takes (it accepts an `int` for `%hhd` and an `unsigned` for `%d`, but not a `long` for `%lld`), a second table for `scanf`, macro pieces expanded by a question anyway, and the format attribute of C functions, which libclang does not give for `printf` and `fprintf`. It is about as much code and has to be kept equal to clang by hand. Its one advantage is speed, a few milliseconds for a module on a cold check. Asking about the real call, rather than stand-ins, was also dropped: it would need Cove's tags in the question, and one question per call.

[^cost]: Measured with libclang 20 on 2026-12-31, from a precompiled preamble in memory, other builds running. First parse 4.7 ms without headers, 21.6 ms with six libc headers. Then, per question: 1.54 ms and 2.22 ms for one call; 5.1 ms and 6.2 ms for 100 calls; 80 ms and 87 ms for 1,000 calls. Every call in these runs had a finding, which is the slow case. An answer is cached by the question's text, so a module is asked about again only when a format or an argument's type changes.

[^scanf]: Leaving `scanf` out would take a line of code and would leave a class of undefined behaviour silent. Clang's findings for it have the same texts and ranges.

[^search]: The search counted conversions with a regular expression and was read by hand where the numbers differed. Those lines were functions of the tests' own that are named like a format function, two fragments in `docs/std/fmt.md` that show a format alone, and calls whose arguments hold a `<A, B>` that the script split. It does not see types, and it skipped formats with `PRI…` macros or `$`.

## Implementation Notes

- **Size.** `src/` grows by 255 lines of code net, 378 with comments and blank lines, against the budget of 230 and 340. The first working version had 282 and 407 and was simplified. The lines the plan did not foresee are the ones below.
- **`__FILE__`, `__LINE__`, `__func__` and `__DATE__`.** Cove has no type for a name that only the C compiler knows, so by the plan every `printf("%s:%d", __FILE__, __LINE__)` would have got a "cannot tell" warning. Such a name is written into the question as `__typeof__(name)`, so clang judges it, and the message takes clang's name of its type, the `aka` one where clang gives it.
- **`nullptr`.** `c_declaration` spelled the type of `nullptr` as `int`, which made `%p` with `nullptr` a false error. It is `__typeof__(nullptr)` now, for every question.
- **`FormatCall`** holds the C of the callee up to the format (`callee`) in place of the attribute's `kind`: `note_format` knows how the call is written, so nothing later asks what kind of callee it was. The callee is a function pointer with the attribute, since clang merges the attributes of two block-scope declarations of one name.
- **`-Wformat`** is turned on by a pragma after the headers, not in `WARNING_FLAGS`, so that no pragma of a header turns it off.
- **Spec and tests.** `Type::method(&x, ...)` of the plan's grid is `Trait::method(&x, ...)`, the only such form Cove has. A named argument can name the format only when nothing follows it, so its row has a missing argument in place of a wrong type and an unused one. A call that leaves a default for one of the format's arguments, which only a function without `...` can have, is left to the C compiler.
- **Messages** name a struct as `describe_type` does everywhere, `'struct Str'`, where the plan writes `'Str'`.
