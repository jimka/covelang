# String types and a precision under `%s` — Implementation Plan

## Overview

Where a call's `printf` format is known when compiling, `%s` takes a `std::string` `Str` today. This plan adds two things, the first for every type that converts to a `Str` parameter ([spec 7.7](../../docs/spec/7-7-string-literals-as-str.md)), such as `String` and `Utf8`:

```cove
io::printf("%s is %d\n", name, age);    // String name: prints its text
io::printf("%.3s\n", month);            // Str or String month: prints at most three bytes
```

Both are errors today. The generated C stays a `%.*s` with one temporary `Str`. For a `String`, the temporary gets the value of `name.as_str()`. For a precision, the length is cut to that number instead of to `INT_MAX`.

The work is in [src/sema/check_formats.cpp](../src/sema/check_formats.cpp), which records what goes under a `%s`, and [src/backend/c_printer.cpp](../src/backend/c_printer.cpp), which prints it. It extends [plans/implemented/str-under-percent-s.md](implemented/str-under-percent-s.md).

**Budget:** `src/` grows by at most **85 lines of code net**, 130 with comments and blank lines, raised by the user on 2026-12-31 from 50 and 75 for the wider rule, and then to **100** and 150 to close two gaps (Implementation Notes).[^size] If the code goes past the budget, stop and report; do not add machinery.

---

## Architecture Decisions

### What the user decided (2026-12-31)

- `%s` takes every type that converts to a `Str` parameter, as its text: a `Utf8` passed to a function that takes a `Str` needs no written call, so it should be the same here. This replaced the first version of this plan, which took only `String`, during the implementation.
- `%.3s` with a `Str` prints at most three bytes: the smaller of the precision and the text's length.

Everything below is a choice of this plan and open to change.

### Where it belongs

- **Precedent:** `pass_as_text` in `src/sema/check_formats.cpp` records an argument that goes as a length and data, and `passes_text` in `src/backend/c_printer.cpp` decides in each copy of a generic function whether it does. Both features widen this record. Neither adds a path beside it.
- **Precedent for the view:** `make_view` in `src/sema/check_expr.cpp` makes the call `x.as_str()` where a string type is passed for a `Str` parameter. The parts that both need, the made `Member` and the scope check, become functions that both call.
- **Precedent for copies:** a bound's method is a call of `Callee::Kind::Bound`, for which `find_copies` finds the impl's function in each copy. A text whose type a type parameter decides is such a call.
- **Rule that changes:** "an argument under `%s` that is rewritten is a `Str`".

| Today | Becomes |
|---|---|
| `Expr::under_s`, a flag | `ExprDetails::text_types` and `text_limit`: the types it is a text in, and the most bytes to print |
| `passes_text(arg)`, a `bool` | `passed_text(arg)`, the expression whose `Str` is passed, or null |
| the constant `__INT_MAX__` in the printed length | `text_limit`, spelled `__INT_MAX__` when there is no precision |

### A precision is the limit of the length

Every `%s` that takes a text has a limit: the precision, or `INT_MAX` without one. The length is always `(int)(t.len < LIMIT ? t.len : LIMIT)`. The precision's text is replaced by `.*`.

| In the format | In the C | Limit |
|---|---|---|
| `%s` | `%.*s` | `__INT_MAX__` |
| `%.3s` | `%.*s` | `3` |
| `%-8.3s`, `%*.3s` | `%-8.*s`, `%*.*s` | `3` |
| `%.s`, `%.0s` | `%.*s` | `0`, as C reads a lone `.` |
| `%.99999999999s` | `%.*s` | `__INT_MAX__`, as the number does not fit an `int` |

A precision counts bytes, as C's does, so it may cut a UTF-8 character in two.

### Two branches must cut a text alike

A format may be a `?:`, whose branches share one list of arguments. One length is passed, so both branches must have the same limit. `c ? "%.2s\n" : "%.3s\n"` with a text is therefore an error, and so is `c ? "%.2s\n" : "%s\n"`. The author writes one call for each branch.[^branches]

### `%.*s` and argument numbers stay errors

`%.*s` with a `Str` or a `String` stays an error, as do `%1$s` and `%1$.3s`.[^star] A caller that has a length in a variable writes `%.*s` with the smaller of the two lengths and the text's `data`, as in C.

### A string type goes as its view

- The temporary is a `Str`, and it gets the value of a made call of the `as_str` of the type's impl of `AsStr`. This costs what `s.as_str()` written by hand costs. The 32-byte `String` itself is copied only where it has no address, as when a call returns it.
- **A `const String`** works, also through a pointer, `*p` or `p.name`, since `as_str` is const.
- **A `String` that a call returns:** nobody frees it. `io::printf("%s\n", make())` prints the text and leaks its block, exactly as `io::printf("%s\n", make().as_str())` and `io::write_line(make())` do today. Keep the value in a variable and `defer` its `free()`. The documents say so.
- **The view is taken before the other arguments are evaluated.** An argument that appends to the same `String`, or frees it, leaves the view invalid, as with every view.
- **The impl must be in scope,** as for a `Str` parameter, with the same message. `std::io` exports std::string's `Str`, so a module that imports it has `String`'s impl in scope.
- **A `String *`** stays an error, as a `Str *` is.

### Numbers and pointers

A number or a pointer keeps its C meaning, also where its type implements `AsStr`: `%s` prints a `const char *` as a C string, and is an error for a `long`.

### Generic copies

`io::printf("[%.2s]\n", x)` with `x` a `T` is one expression for all copies. The printer asks in each copy what `T` is:

| Copy | Prints |
|---|---|
| `show<Str>` | `(t = x, …("[%.*s]\n", <t.len cut to 2>, t.data))` |
| `show<String>` | `(t = <as_str>(&(x)), …("[%.*s]\n", <t.len cut to 2>, t.data))` |
| `show<const char *>` | `…("[%.2s]\n", x)` |

The call of `as_str` is one expression for all copies, which finds its function in each, a copy of its own for a generic impl. The impl's scope is not asked there, as for a bound's method (spec 8.7).

---

## Internal Structure

### What is recorded

In `ExprDetails` (`src/parse/ast.h`), in place of `Expr::under_s`:

- `text_types` and `text_limit`, on an argument under a `%s`;
- `text_view`, on an argument that may be of another string type than `Str`: the made call of `as_str`;
- `text_conversions`, on the format's literal: the place of the precision, or else the `s`, of each such `%s`.

### Making the view

The uses of a body are listed before its copies are judged. So `note_format` makes the `text_view` when it records the call, and it calls nothing yet. It also keeps where the call stands (`FormatCall::place`): the function, the `[[inline]]` statement and the `defer`s around it. `format_finding` finds which arguments are under a `%s`, and `call_text_view` then sets what the view calls, the impl's function (`Callee::Kind::Method`), or where a type parameter decides the type, the trait's (`Callee::Kind::Bound`), and notes the call at that place (`note_call`). `UseWalk` lists each `text_view` as a site, and `CopyFinder::called` finds nothing for one whose argument has a type that is not among its `text_types`, or is a `Str`.

Whether an `[[inline]]` statement inlines anything is therefore asked once the formats are judged and the copies listed (`check_inline_calls`), and of a generic only once a copy is judged.

### Printing

`passed_text(arg)` looks up the argument's type in the copy being printed among its `text_types`, and gives `arg` itself for a `Str` and its `text_view` for another type.

### Messages

Each ends in `(spec 7.6)`.

| Case | Message |
|---|---|
| `%.*s`, `%1$s` | `'%.*s' takes 'char *', but this argument has type 'struct Str'; write '%s' to print its text, or '%.3s', with the number in the format, for at most 3 bytes` |
| two branches with different limits | `'%.3s' prints another length of this argument than another branch of the format does; write a call for each` |
| `%s` not in one literal piece, or with an escape in it | as today, also for another string type, with the advice to write `%.*s` |
| a string type under a format that is not known | as today's for a `Str`, with the same advice |

---

## Ordered Implementation Steps

1. **Tests first.** Change the tests as `## Expected Behaviour` says. `make test ONLY='run/str_formats diagnostics/format_* project/test_query'` must fail.

2. **Split `make_view`** in `src/sema/check_expr.cpp`: `made_member` and `check_view_scope`, declared in `src/sema/check_internal.h`. No behaviour changes.

3. **Make and list the view:** `note_format`, `call_text_view` in `src/sema/check_impl.cpp`, and `UseWalk::call` and `CopyFinder::called` in `src/sema/copies.cpp`.

4. **Nothing in `Instances::called_name`:** the impl is in scope, so its header is included, and a copy's callee notes its module already.

5. **Replace `under_s`** in `src/parse/ast.h` by the fields of _What is recorded_, and extend the comment of `temporary_types`, which names `under_s`.

6. **Record both features** in `src/sema/check_formats.cpp`:
   - A function in the unnamed namespace reads the limit from the text between the start of the precision and the `s`, by `std::from_chars`. Empty text is `INT_MAX`, a lone `.` is 0, and a number out of range is `INT_MAX`. Anything left unread, as `*` or `3h`, gives none.
   - In `format_finding`, `text_wanted` also accepts a type whose impl of `AsStr` applies (`satisfies`, bounds included, which records the impls for `warn_unused_imports`). A conversion with a `$` has no limit.
   - With a limit, and no earlier `text_limit` or an equal one on the argument: call `call_text_view` if the type is no `Str`, call `pass_as_text`, return null. With a different earlier one: the error for two branches. This also holds when several copies judge the same call, since each finds the same limits in the same order.
   - `pass_as_text` stores the type and the limit. The place it records is that of the `.`, or of the `s` without one: `piece.start + range.col - 2 + precision`, where `precision` is the index in `conversion`, whose first character is a quote.
   - The advice for a format that is not known also covers the other string types.

7. **Print them** in `src/backend/c_printer.cpp`:
   - `passed_text` replaces `passes_text`.
   - `format_text` replaces the text from the recorded place up to the next `s` with `.*`. Only a `.` and digits can stand between them.
   - `call_body_text` prints `passed_text(arg)` in place of `arg` into the temporary, and the limit in place of `__INT_MAX__`. `INT_MAX` itself still prints as `__INT_MAX__`.
   - `temporary_declarations` gives the temporary at a level the type of `passed_text(expr->args[level])` where that is not null. So it is a `Str` in the copy where the argument is of another string type. The level may be past the end of `args`, as another operation also uses `temporary_types`.
   - Check: `grep -rn 'under_s\b\|passes_text' src architecture` — expect zero matches.

8. **Documents and examples,** as `## Documentation Impact` lists them.

9. **Commits** follow the repository's layout. No commit message has a co-author trailer: a hook rejects it.

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/check_formats.cpp`, `src/sema/check_expr.cpp`, `src/sema/check_impl.cpp`, `src/sema/check_internal.h`, `src/sema/copies.cpp`, `src/parse/ast.h`, `src/backend/c_printer.cpp` |
| Modify | `src/lex/words.h` (hover text of `gnu::format`) |
| Modify | `tests/run/str_formats/{main.cove,shown.cove,expected.txt}` |
| Create | `tests/run/str_formats/owned.cove` (returns a `String`), `tests/run/str_formats/unimported.cove` (prints it without importing `std::string`), `tests/run/str_formats/names.cove` (string types of a user's own), `tests/diagnostics/format_arguments/{names,makes}.cove` (an impl out of scope) |
| Modify | `tests/diagnostics/format_arguments/{main.cove,expected.txt}`, `tests/diagnostics/format_copies/{main.cove,expected.txt}`, `tests/project/test_query.sh` |
| Modify | `docs/spec/7-6-named-variadic-parameters.md`, `docs/spec/7-7-string-literals-as-str.md`, `docs/spec/7-4-lowering.md`, `docs/rationale/named-variadic-parameters.md`, `docs/from-c/text-memory-and-containers.md`, `docs/tour/working-with-c.md`, `docs/conventions/types-and-declarations.md`, `docs/releases.md`, `README.md`, `ROADMAP.md` |
| Modify | `docs/std/{fmt,path,io}.md`, `docs/book/{memory,text-that-grows,cleaning-up,a-to-do-list}.md` |
| Modify | `architecture/4-type-checker.md`, `architecture/5-backend.md`, `.agents/ssot/{format-strings,README}.md` |

---

## Expected Behaviour

`t` is the `Str` `"abcdef"`, `s` a `String` with the same text, `c` a `const String`, `p` a `const String *` to it, `w` a pointer to a struct with a `String name`.

**Output** (`tests/run/str_formats`, compared with what the program prints):

| Arguments of `io::printf` | Prints |
|---|---|
| `("%s\|%s\|%s\|%s\n", s, c, *p, w.name)` | the text four times |
| `("%.3s\|%.3s\n", s, t)` | `abc\|abc` |
| `("%-8.3s\|%*.0s\|%.s\|\n", t, 4, t, t)` | `abc     \|    \|\|` |
| `("%.99s\|%.99999999999s\n", t, t)` | the whole text twice |
| `("%.2s %.2s\n", "xyz", t)` | `xy ab`; the C string keeps its `%.2s` |
| `("%s\n", (String){})` | an empty line |
| `(n > 0 ? "<%.2s>\n" : "%.2s\n", t)`, both ways | `<ab>`, `ab` |
| `(n > 0 ? "%.2s\n" : "none\n", t)`, both ways | `ab`, `none` |
| `("%s %d\n", make(&n), 1)`, where `make` returns a `String` and counts its calls | the text, and `n` is 1 afterwards |
| `("%s\n", n > 0 ? s : c)` | the text |

Use a short text for `make`, which a `String` keeps inside itself, so the test leaks nothing.

**Every way to reach a format**, one row per callee, each with a `String` under `%s` and a text under `%.2s`: `stdout.printf`, `Builder::printf`, a trait's method, C's `printf` and `snprintf`, `hardened` (a macro), a call in a `while` condition, in a `defer` and in an `assert`, `make("%.1s", s) ?? q`, a call nested as another call's argument, an exported `inline` function called from another module, also under `[[inline]]`, and `unimported.cove`.

**String types:** a `Utf8`, a user's type with a plain impl, one with a generic impl that has a bound, and a `float<4>` with an impl, each under `%s` and `%.1s`, as a call returns it, and in the copies below.

**Generic copies:** `show<T>(T x)` with `io::printf("[%s] [%.2s]\n", x, x)` for `"text"`, `Str`, `String`, `const String` and the string types above, and one with a `Label<T>` made in the body beside a `Label<int>`; `show_two<T, U>` for `(Str, String)` and `(String, Str)`, which share one body.

**Errors** (`tests/diagnostics/format_arguments`):

| Call | Today | Expected |
|---|---|---|
| `("%s", owned)`, `("%.3s", s)` | error | none; move to `correct` |
| `("%.*s", 1, t)`, `("%1$s", t)`, the same with a `String`, and `("%1$.2s", s)` | error | error, the new advice |
| `(i ? "%.2s" : "%.3s", t)`, `(i ? "%.2s" : "%s", s)` | error | the error for two branches |
| `("%.3" "s", s)`, `("%\0563s", s)` | error | error, the advice to write `%.*s` |
| `("%s", &s)`, `("%d", s)`, `("%ls", s)` | error | the same error |
| `(f, s)`, `f` a variable | error | error, now with advice |
| `("%s", u)` with a `Utf8` | error | none; move to `correct` |
| `("%s", x)` of a type whose impl is out of scope | error | the error of a `Str` parameter, once for a `?:` format |
| `("%s", x)` of a generic type whose impl has a bound that `x` does not meet | error | the same error |
| `("%s", n)` of a `long` with an impl of `AsStr` | error | the same error |
| `("%.3hs", t)`, `("%.-3s", t)` | error | an error at the format's text |
| `scan("%s", s)` | error | error, no advice |

`format_copies`: `io::printf(i ? "%s" : "%.2s", x)` in a `T`'s body is an error in the copies for `Str` and for `String`, and none in that for `const char *`.

**`cove query callers`** (`tests/project/test_query.sh`, `made_rows`): a `String` under `%s` is listed for `String::AsStr::as_str`, "where no name is written". An argument that no copy has under a `%s` as such a type is not listed.

---

## Verification

- `make PROFILE=release`, then `make test ONLY='run/str_formats run/named_varargs run/null_safe diagnostics/format_* gaps/* project/test_named_varargs project/test_query std/*'`.
- `cove emit` on `io::printf("%.3s\n", s)` with a `String s`: one `Str` temporary, one call of `as_str`, and `< 3 ?` in the length.
- `cove emit` of every `tests/run` program before and after step 4: only the order of `#include` lines differs.
- `run/str_formats` with `--cflag -O2 --cflag -D_FORTIFY_SOURCE=2` prints the same.
- `make lint`; `python3 tools/docs/prose_check.py` on the changed documents; `make docs`.
- Size: `git diff --numstat main -- src`, and the count without comments and blank lines, against the budget.
- One full `make test` at the end; `make test-checked` once on the tip, as `src/` changes.

## Documentation Impact

**Rules:**

- **Spec 7.6:** the section _A `Str` under `%s`_ covers the string types and the precision: the table's row for `%.3s`, the limit in the lowering, the two branches, the view of a string type, the scope of its impl, and that a returned `String` is not freed. Keep the heading, whose anchor other pages link to. Replace the bullet _Only `Str`_ by one on the other string types.
- **Spec 7.7:** "only a `Str` itself goes under a `%s`" becomes a rule for every string type. **Spec 7.4:** "a call that passes a `Str` under `%s`" also names a `String`.
- **Rationale:** a `String` and the precision, with their C and cost. In "Not chosen", remove the line on the shorter of a precision and the length. Add `%.*s` with a text.
- **From C:** a row for `printf("%.3s", p)`. **Tour, README, `words.h`:** `%s` takes a `Str` or a `String`.
- **Conventions:** print a `Str` or a `String` with `%s`, never `s.data()` or `s.as_str()`. Use `%.3s` for a fixed cut, and `%.*s` for a pointer and a length or a length in a variable.
- **`docs/std/fmt.md`** and **`docs/std/io.md`:** `%s` takes a `String` too, and Cove turns `%.3s` with a text into `%.*s`.
- **`docs/book/memory.md:99`:** `%s` prints a `String` as it is. Keep `data()` for C functions that want a `const char *`.
- **`docs/releases.md`, Unreleased:** extend the line on checked formats.
- **`architecture/4-type-checker.md`** (Formats of `printf` calls) and **`5-backend.md`** (the paragraph on a `Str` under `%s`): the new fields, the view, `passed_text`.
- **`.agents/ssot/format-strings.md`:** move the two decisions out of "Decided but not built", replace the plan choices they change, and add this plan's. In the known gaps, "a `Str` under its `%s` is passed as a struct" holds for a `String` too. **`ROADMAP.md:316`:** only the message about forwarding `...args` stays open.

**Examples that pass `s.data()` of a `String` to `%s`** now pass `s`: `docs/book/memory.md:34`, `docs/book/text-that-grows.md:39`, `docs/book/cleaning-up.md:44`, `docs/book/a-to-do-list.md:95`, `docs/std/fmt.md:30`, `docs/std/path.md:60`. A `Builder`, as in `docs/std/string.md:44` and `docs/std/encoding.md:20`, is no string type and keeps its `data()`. Read the text around each: a sentence that explains `data()` there changes with it.

---

## Potential Challenges

- **`arg->rare` is copied on the first `edit()`.** An earlier `text_limit` must be read before a reference to the edited part is held.
- **A `volatile String`** gives clang's warning about a lost qualifier, as `s.as_str()` on one does today. Leave it.

## Critical Files

- [plans/implemented/str-under-percent-s.md](implemented/str-under-percent-s.md), its Implementation Notes included.
- [src/sema/check_formats.cpp](../src/sema/check_formats.cpp), all of it.
- [src/sema/check_expr.cpp:2463](../src/sema/check_expr.cpp#L2463): `view_as_str`, `view_as_key` and `make_view`.
- [src/backend/c_printer.cpp:665](../src/backend/c_printer.cpp#L665): `passes_text`, `format_text`, `call_body_text`; and `temporary_declarations` at line 1448.
- [src/backend/instances.cpp:136](../src/backend/instances.cpp#L136): `called_name` and `callee_name`.

## Non-Goals

- **`%.*s` and argument numbers with a text.** They stay errors that say what to write.
- **A message for functions that forward `...args` without `gnu::format`.** A plan of its own.
- **Freeing a returned `String`,** or a warning that nobody does. That is a question about every conversion to a view, not about formats.

## Implementation Notes

- **The plan was widened while it was implemented,** on the user's decision, from `String` alone to every type that converts to a `Str` parameter. The sections above describe the wider rule, and the budget raised for it. The code is 100 lines net, 149 with comments and blank lines, of the 100 and 150 of the last raise.
- **A number whose type implements `AsStr` stays an error under `%s`,** although it converts to a `Str` parameter. Clang's finding about a number has the same form for a `printf` as for a `scanf` format, unlike the one about a struct, so Cove could not tell them apart. A `const char *` with such an impl prints as the C string it is.
- **`text_types` in place of a flag:** the printer first asked the impls again whether a type is a text. That is a second answer to a question the checker had answered, and a wrong one for a `const char *` with an impl of `AsStr`. The checker now records the types it found.
- **A view counts as a call once its text is found,** at the place kept with the format. The first version noted the call late without that place, so `[[inline]] (void)printf("%s\n", n)` was an error or did not inline `as_str`, and a local that hides the exported name of an `as_str` in a `defer` was reported by clang alone. The second noted it with its statement, before it was known to be made, so an `[[inline]]` statement in a generic that inlines nothing was not reported, and a `%d` in a `defer` got a second, untrue error. The user had both closed on 2026-12-31. The question whether an `[[inline]]` statement inlines anything moved for this to the end of the check, so its error now comes after those of the bodies. In a generic it is reported only in a program without other errors, since after one some copy may not have been judged.
- **`Builder` is no string type,** so the two std pages that print one keep `data()`.

## Notes

[^size]: The first version, for `String` only: a prototype of the whole design was built on 2026-12-31 and thrown away. It took 41 lines of code net, 60 with comments and blank lines, before its messages were final. It ran the calls of `## Expected Behaviour` it was tried on correctly, with C's fortified `printf` included, and the targeted tests passed except for `diagnostics/format_arguments`, whose expected messages change. The generated C of the `tests/run` programs differed only in the order of `#include` lines.

[^branches]: The length would have to depend on the condition: `c ? 2 : 3`. The condition is part of the format and may have side effects, so it would need a temporary of its own, and nested `?:` one each. That is much code for a rare call.

[^star]: `%.*s` takes an `int` and then the text, so its `int` would become the smaller of the two. But in `c ? "%.*s\n" : "%d\n"` with `1, t`, the second branch prints that same `int`, and it would print a wrong number without a word: clang does not report the unused `t` there, as the first branch uses it. Handling this needs to know what every branch does with every argument, which only a reader of formats in Cove could tell. A negative precision, which means none, would be one more case.
