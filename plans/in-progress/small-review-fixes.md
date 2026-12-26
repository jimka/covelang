# Small Review Fixes — Implementation Plan

## Overview

The second compiler review ([research/compiler-review.md](research/compiler-review.md)) found bugs that stand alone. This plan fixes bugs 6, 8, 9 (its parentheses), 11 and 13 and the review's minor points, and corrects the known-gap entries that no longer hold. Budget: at most 180 added lines in `src/`, comments and blank lines included.

---

## Architecture Decisions

### One test on the name the generated C prints (bug 6)

`Resolver::reject_hidden_by_local` judges the C name a path prints, for a C declaration reached through `m::` and for a Cove symbol alike. A mangled name holds `__`, which no local may, so only an `[[export]]` name can be hidden. A struct, union or enum is compared with the block's tags, anything else with its ordinary names. A local with linkage, `extern int limit;`, is the same object and stays allowed. The same place notes the printed name for a pending `defer`.

### A deferred statement uses the names its macros expand to (bug 11, gaps deferred-statements 15 and 16)

libclang says what a macro's expansion references outside the call, in the answer that each use already has in the checker (`MacroAnswer::references` and `stand_ins`, or `CName::references`). Resolution, which knows the blocks, records the macro uses of each `defer` and the declarations after it (`MacroDefer`), and `Checker::check_captures` reports each declaration that a macro uses, the capture error of spec 7.12. A copy then reads what the statement reads, so an array length in a deferred statement needs no rule of its own: `Type::in_defer` goes, and libclang judges such a length as any other, which reports bug 11.

### Nesting is counted in the parser, and the stack holds what it allows (bug 8)

The parser counts how deep the tree gets where it recurses and where a loop deepens a left-leaning chain, and reports more than 10,000 levels. `generate_c` raises the stack's soft limit, within the hard one, so that every stage can walk that depth, and gives the old limit back, so that no child inherits it.[^stack]

### A parenthesised method name is the method (bug 9)

`(s.area)()` calls what `s.area()` calls, as `(Tr::m)(p)` and `(f)(x)` do. A field in parentheses keeps them, since they stop a function-like macro of its name.

### A trial parse leaves no marks

`Parser::mark` and `mark_item` do nothing in a trial, as the parse that is kept sets them again.

## Ordered Implementation Steps

1. Bug 6: `src/sema/resolve.cpp`, spec 2.5 and 3.6, `re-exports.md`.
2. Macro names in a `defer`: `src/sema/resolve.cpp`, `check_defer.cpp`, `c_headers.cpp`, `check_constant.cpp`, the parser's `in_defer`, spec 7.1, 7.12 and 7.14, `deferred-statements.md`.
3. Bug 8: `src/parse/`, `src/main.cpp` (one line), a stack helper in `src/support/`.
4. Bug 9: `src/sema/check_expr.cpp`, `check_impl.cpp`, spec 3.4.
5. Destructured names declared after the call: `src/parse/`.
6. Trial marks: `src/parse/parser.cpp`.
7. Bug 13: `editors/vscode/signature.js`, `completion.js`.
8. Outdated gap entries and stale names.

## Expected Behaviour

| Program | Result |
|---|---|
| a local `limit`, then `lib::limit` with `[[export("limit")]]` | error at `lib::limit` |
| `extern int limit;` in the block, then `lib::limit` | accepted |
| a local `c_total` over `[[export("c_total")]] int total`, then `total` | error |
| `defer { char b[KDO]; }`, then `constexpr int kd = 3;`, `KDO` expanding to `kd` | error at `kd` |
| the same with a file-scope Cove enumerator `kd` | error from `cove check` |
| a sum of 9,000 terms, 9,000 `else if`s | accepted, in both builds |
| 20,000 nested parentheses, blocks, types | one error, no crash |
| `(s.area)()`, `((s.area))()`, `(b.get)()` on an instance | calls the method |
| `int T, int U = f((T)1);` with a typedef `T` | parses |

## Files to Create / Modify / Delete

The files of the steps above, with tests under `tests/run`, `tests/diagnostics`, `tests/errors`, `tests/format` and `tests/project`.

## Non-Goals

- Attributes after a function or array declarator (parsing.md): the user decided on 2026-12-22 that function-type attributes are carried in Cove's types, which is a plan of its own.
- Two diagnostics for `b.get(1)`: the argument count and the unused result are two faults, and mending one leaves the other.
- An exported method called through `.` with a local of its C name: only the checker knows the method, and only the resolver the locals.

## Notes

[^stack]: Measured before the change: a sanitized build uses up to 8 KB of stack a level, so 10,000 levels fit in 128 MB, which Linux keeps free below the main thread's stack. Clang takes sums of 20,000 terms and, with its 8 MB stack, `else if` chains of a few thousand, but no more than 256 nested brackets. Walking chains without recursion was not chosen, as every stage would need it, nor a thread with a large stack, whose heap glibc keeps apart.

## Implementation Notes

Deviations from the steps, and choices pending review:

- **Size.** 547 added and 165 removed lines in `src/` against 180 added: the linkage of C declarations, which bug 6 turned out to need, the stack's limit, and the names a macro uses in a `defer`, which the audits asked for, make the difference.
- **What a macro uses in a `defer`** was first read from its definition's tokens, and each of three audits found a false error in that. It is now libclang's answer about the use. A question also declares the locals that a call's arguments kept as written name, as those of a log macro that joins its format to a literal. An object-like macro that is a whole deferred statement and has no value is asked about as a statement, the one new question, since only that reads `do … while (0)`. Where libclang has an error of its own for the call, nothing is reported (`deferred-statements.md`).
- **A tag written in a `defer`** no longer collides with a later variable of its name, nor does a later `extern` declaration of the object that the statement uses.
- **Bug 6 needed the linkage of a C declaration.** A header macro that declares `extern int limit;` in the block names the exported object itself, so `CName::linked` records what libclang says of each declaration.
- **The macro array length** that names a Cove enumerator is reported with the rule it breaks, `a macro reads C names, not Cove's (spec 2.4)`, also outside a `defer`.
- **Nesting.** One limit for every kind, 10,000, with each link of a chain a level; no helper in `src/support/`, as only `generate_c` needs the stack. Structs nested thousands deep and long prefix operator chains are slow (`supported-c.md`), as they were.
- **Destructured names (step 5) are not changed.** Spec 6.3 puts a name in scope for the later elements' types but not for the call, so the names would have to be declared, taken back for the call and declared again, for a program that names a variable like a type it casts to in the same statement. The gap stays recorded.
- **Method type arguments in parentheses,** `(x.m<int>)(3)`, stay a syntax error (spec 3.4).
- **`p?.m` in parentheses,** `(p?.m)()`, stays an error: the null-safe chain ends at the `)` (spec 4.4), so its value, a method, is not called there.
- **`__complex__` and `__typeof_unqual__`** joined the rejected words instead of having their gap reworded.
- **macro-calls' `for` entry** still holds for an expansion that declares variables, as glibc's `FD_ZERO`, so it was narrowed, not removed.
