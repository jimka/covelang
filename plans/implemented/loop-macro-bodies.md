---
depends-on: [typed-macro-declarations]
---

# Loop Macro Bodies — Implementation Plan

## Overview

C code often hides a loop's head in a macro, as `#define FORI(i, n) for (int i = 0; i < (n); i++)`. After this plan a statement may follow such a call as the loop's body: `FORI(i, 3) { … }`. Today that is the error `expected ';' after expression, found '{'`.

libclang says whether a call is a loop's head. The parser then builds an ordinary `for` statement whose head is the call, so `defer`, `break`, `continue`, labels, extraction and the index work as for any loop. The work is in [src/sema/c_headers.cpp](../../src/sema/c_headers.cpp), [src/parse/parse_stmt.cpp](../../src/parse/parse_stmt.cpp), [src/sema/resolve.cpp](../../src/sema/resolve.cpp) and [src/backend/c_statements.cpp](../../src/backend/c_statements.cpp). Line numbers are those of badeb87d, the tip of `typed-macro-declarations`.

**Size budget (hard), `src/`:** at most **130** added lines, and at most **115** more added than removed, all lines counted, against `feature/typed-macro-declarations`. The size is measured after each step; at a limit, look for the simpler form before writing more.[^size]

---

## Architecture Decisions

### A loop macro with a body is a `StmtKind::For`

The precedent is `parse_for` ([parse_stmt.cpp:341](../../src/parse/parse_stmt.cpp#L341)). `init` holds the call statement, `expr` and `inc` are null, and `body` is the statement after the call. A new flag, `Stmt::heads_loop`, says that the head is a macro call. Code that asks "is this a loop" needs no change.[^for]

### libclang says what a call is the head of

The names question of `typed-macro-declarations` writes the call twice, each time in a block of its own, and ends it with a `;` after the `)`, on a later line than the call's name. clang places every token of an expansion at the call's name, so the empty statement on a later line is the question's own `;`, also where the types of the stand-ins make the head's expressions invalid. The statements around it tell what the call heads:

| Expansion | Statements around the `;` | `MacroAnswer::heads` |
|---|---|---|
| `for (…)`, `while (…)`, nested `for`s | a loop | `Loop` |
| `for (…) if (e)` | an `if` in a loop | `Loop` |
| `int e = n; for (…)` | a loop | `Loop` |
| `if (e)`, `if (e) ; else`, `switch (e)` | only an `if` or `switch` | `Condition` |
| `for (…) f(i)`, `for (…) { }`, `do { } while (0)`, `int n = 3` | none | `None` |

No text of the macro is read. A call of a macro with `heads` `None` that `{` follows is an error of its own, as no statement follows a macro call that has no place for one.

### What follows the call decides the form

| Source | Reading |
|---|---|
| `FORI(i, 3);` | a statement, as today: a loop with an empty body |
| `FORI(i, 3) { … }`, `FORI(i, 3) s += i;` | a loop with a body |
| `IFX(e) { … }` | error |
| `ADD(a, b) { … }`, `ALL(i, n) { … }`, whose loop has its body | error |
| `IFX(e);` | a statement, as today |

A call that is a loop's head cannot be part of an expression, so nothing after its `)` continues one. The error for a condition macro is:

`'IFX' expands to an 'if' or 'switch' without its statement; only a loop macro takes a body, so write the 'if' or 'switch' in Cove (spec 2.4)`[^if]

and for a macro that has no place for a statement:

`'ADD' does not expand to a loop without its body, so no '{' may follow its call: end the call with ';' (spec 2.4)`

### Scopes

`typed-macro-declarations` tells of each name whether it is `Declared::inner`. This plan makes that a scope of three values, `Block`, `Inner` and the new `Body`, for a name declared in a loop's head on the way to the `;`.

| Name | Example | Visible |
|---|---|---|
| `Body` | `i` of `FORI(i, 3)` | in the body only |
| `Block` | `i_e` of `#define FORB(i, n) int i##_e = (n); for (int i = 0; …)` | in the body and after the loop |
| `Inner` | a name of an inner block that is not around the `;` | not at all |

A call without a body treats `Body` as `Inner`. The body of an `if`, `else`, `while`, `do`, `for` or `switch` is a block of its own (C23 6.8.5, 6.8.6), so a `Block` name of a loop macro that is such a body ends with it.

### The generated C always puts the loop in braces

`emit_statement` writes `{ … }` around a loop macro that is no item of a block, as it does around a statement with declarations of its own (`declares_first`). Two C faults are thereby impossible:

| Cove | Without braces, C would |
|---|---|
| `if (a) EACH_IF(i, n) { … } else { … }` | bind the `else` to the macro's own `if` |
| `if (a) FORB(i, n) { … }` | make only `int i_e = …` the body of the `if` |

A loop macro that is an item of a block prints without braces.

### `break` and `continue` mean what they mean in C

They leave or continue the innermost loop of the expansion. For `#define GRID(x, y) for (int x = 0; x < 3; x++) for (int y = 0; y < 3; y++)`, `break` ends the `y` loop only. The specification says so. A `defer` in the body runs at the end of each round and before a `break` or `continue`, as in any loop.

---

## Internal Structure

```cpp
// src/sema/c_headers.h, MacroAnswer
enum class Scope : uint8_t { Block, Body, Inner };  // of a Declared, in place of its `inner`
enum class Heads : uint8_t { None, Loop, Condition };
Heads heads = Heads::None;

// src/parse/ast.h, Stmt
/** Parsing: a For whose head is the macro call in `init`; `expr` and `inc` are null (spec 2.4). */
bool heads_loop = false;
```

---

## Ordered Implementation Steps

1. **Reader.** `read_block` keeps the scopes around each declaration, and those around the `NullStmt` that stands on a later line than its block. `read_declares` sets `heads` from the latter, and the scope of a name declared in one of them to `Body`. Both blocks of the question tell the same. `encoded` and `decoded` keep `heads` and the scope. About 25 lines.
   Check: the first table above, through a debug print that is removed again.

2. **Parser.** `parse_expression_statement`, which has the answer already, parses a call with `heads` other than `None` alone, up to its `)`. If the next token is not `;`, or is `{` for `None`:
    - `Condition` and `None`: report the error above at the call.
    - `Loop`: make the `For` with the call's `Expr` statement as `init`. Push a scope, declare the `Body` names with `declare_call_names`, parse the body with `parse_body(BodyStart::Other)`, set `end_loc`, pop the scope.

    About 30 lines. `parse_body` marks the body, so `cove fmt` adds its braces.
    Check: `cove emit` of `FORI(i, 3) { }` no longer reports an error.

3. **Resolver.** In `resolve_stmt`, for a `heads_loop` statement, resolve `init` before pushing the loop's scope, so that `bind_block_names` puts `Block` names outside it. Then bind the `Body` names in the loop's scope with the same function. Resolve the body of a selection or iteration statement in a scope of its own. About 10 lines.

4. **Checker.** `check_for_init` accepts a call that declares names already. With `heads_loop` it also takes one that declares none, `while (…)`, as a statement of its own. About 5 lines.

5. **Backend.** `emit_loop` prints the call's text and then the body for `heads_loop`. `declares_first` counts such a loop, so `emit_statement` adds the braces. `statement_temporaries` prints the temporaries of `init` before the loop already. About 10 lines.

6. **Extraction.** The arguments of a loop macro's call run again each round, as `n` in `i < (n)`. Extraction refuses any argument of a C macro already (`Edge::Macro`). Inlining a variable (`follow_use` in `extract.cpp`, :1212) counts the `init` of a `heads_loop` statement as repeated. Selections inside the body need nothing. About 5 lines.
   Check: `test_extract.sh` case below.

7. **Tests and documents.**

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.h`, `src/sema/c_headers.cpp` |
| Modify | `src/parse/ast.h`, `src/parse/parse_stmt.cpp` |
| Modify | `src/sema/resolve.cpp`, `src/sema/check_results.cpp`, `src/sema/extract.cpp` |
| Modify | `src/backend/c_statements.cpp` |
| Create | `tests/run/loop_macro_bodies/`, `tests/errors/condition_macro_body/`, `tests/errors/macro_without_body/` |
| Modify | `tests/project/test_fmt.sh`, `tests/project/test_extract.sh`, `tests/project/test_query.sh` |
| Modify | `docs/spec/2-modules.md`, `docs/spec/7-1-supported-c.md`, `docs/spec/7-12-deferred-statements.md`, `docs/from-c.md`, `docs/tour.md`, `docs/rationale/macro-calls.md`, the pages of `architecture/` for stages 2, 3, 5 and 6 |
| Modify | `docs/spec/9-open-questions.md`, only if it lists the question |
| Modify | `.agents/ssot/macro-calls.md` |

---

## Expected Behaviour

One program, `tests/run/loop_macro_bodies`, prints one line per cell. All cases are automatic tests.

| Macro | `{ … }` body | One-statement body | `break` / `continue` | `defer` in the body |
|---|---|---|---|---|
| `FORI`, a `for` | runs n times | the same | of this loop | runs each round |
| `WHILEP`, a `while` | the same | the same | of this loop | runs each round |
| `FORB`, a declaration and a `for` | `i_e` visible after | the same | of this loop | runs each round |
| `EACH_IF`, a `for` and an `if` | odd rounds | the same | of this loop | runs in odd rounds |
| `GRID`, two `for`s | runs 9 times | the same | of the inner loop | runs each round |
| `LIST_FOREACH` of `<sys/queue.h>` | each item | the same | of this loop | runs each round |

| Other case | Result |
|---|---|
| `i.nm()` in the body | the type of `i` as the macro declares it |
| `i` after `FORI(i, 3) { }` | the outer `i`, or `'i' is not declared` |
| `if (a) EACH_IF(i, n) { … } else { … }` with `a` false | the `else` runs |
| `if (a) FORB(i, 3) { … }` with `a` false | nothing runs |
| `again: FORI(i, 3) { … goto again; }` | compiles; `defer`s of the body run before the jump |
| `return` in the body with a `defer` | runs the `defer` |
| nested: `FORI(i, 3) FORI(j, 3) s++;` | runs 9 times |
| `FORI(i, 3);` | as today |
| `IFX(1) { }` and `IFX(1) f();` | the error above |
| `cove fmt` of `FORI(i, 3) s += i;` | `FORI(i, 3) { s += i; }`, as for a `for` |
| extracting `count()` of `FORI(i, count())` into a variable | refused, as for a loop's condition |
| extracting a statement of the body into a function | `i` becomes a parameter with its type |
| `cove query` for `i` in the body | its type and its place in the call |

---

## Verification

- `make test ONLY='run/loop_macro* run/macro* run/defer* errors/condition_macro_body project/test_fmt project/test_extract project/test_query docs*'`
- Save the generated C of `tests/run` before step 1 and compare after step 5: no difference, since every new form was an error.
- `git diff --stat feature/typed-macro-declarations -- src` against the budget.

---

## Documentation Impact

- `docs/spec/2-modules.md` 2.4: the statement form, the scopes, `break` and `continue`, and the error for a condition macro.
- `docs/spec/7-1-supported-c.md` (:48): the form in the list of statements. `7-12`: a loop macro's body is a scope of its own for `defer`.
- `docs/spec/9-open-questions.md`: the base does not list this question. Remove it if a later branch added it.
- `docs/from-c.md`: a row, `LIST_FOREACH(p, &list, link) { … }` stays the same.
- `docs/tour.md` (:541): one example. `docs/rationale/macro-calls.md`: Cove beside its generated C, the cost (none), and "not chosen": a body after an `if`-like macro.
- The pages of `architecture/` for stages 2, 3, 5 and 6.
- `.agents/ssot/macro-calls.md`: the user's decision of 2026-12-26, the plan's choices, and a new gap. The gap: a macro ending in `if`, used as a whole statement in `if (a) NOTEIF(e); else …`, takes the `else` in C, with only clang's `-Wdangling-else` warning.

---

## Potential Challenges

- **A loop's `;` can be consumed by the expansion**, as in `do ; while (e)`. No empty statement is then found on that line, and the call is no head.
- **A macro with a parenthesized or empty replacement is never asked about.** It can head no loop.
- **The body must not join the call's expression.** `FORI(i, 3) (void)i;` and `FORI(i, 3) *p = i;` look like a call or a product that goes on. Step 2 stops at the call's `)`.

---

## Critical Files

- `src/parse/parse_stmt.cpp` — `parse_for`, `parse_body`.
- `src/sema/check_defer.cpp` — how a loop's scope runs `defer`s; it needs no change.
- `src/backend/c_statements.cpp` — `emit_loop`, `emit_statement_body`.
- `plans/implemented/typed-macro-declarations.md` — the names question.

---

## Non-Goals

- A body after an `if`-like or `switch`-like macro.
- Macros that end a block, such as `BEGIN(x) … END(x)`. Their braces do not balance in one call.
- Fixing `if (a) NOTEIF(e); else …`. It is older than this plan and changes the C of existing programs. It is recorded as a gap.

---

## Notes

[^size]: Estimated per step: 25, 30, 10, 5, 10 and 5 lines, and room for comments. The sketch in `plans/macro-declared-names.md` said 40, but left out the condition error, the braces and the names declared before the loop.

[^for]: No analysis in the compiler takes a `for` without a condition as endless, so an empty `expr` has no effect on other checks. A statement kind of its own would need a case in each of the more than a dozen places that read `StmtKind::For`.

[^if]: Accepting it would not come for free. Cove's own `else` after the body would have to be matched with an `if` that only the expansion holds, and a macro that already ends in `else` takes none. The body itself would be easy, but a condition macro without `else` is half a feature. The loop form was the user's decision, the error is this plan's choice.

---

## Implementation Notes

Deviations from the steps, and choices pending review:

- **Errors for a call that takes no body.** A call that heads nothing says `libclang reads no loop without its body in this call of 'ADD', so no '{' may follow it`, not that the macro is no loop: an incomplete call of a loop macro, `FORI(i, ) {`, heads nothing either. A `{` after a call with the wrong number of arguments is the count's error, from the parser (`parse_macro_arguments`), as a body would else be reported first.
- **Extraction.** Statements that name a variable a macro declares are refused, `The selection names 'i', declared by a macro.`, instead of getting `i` as a parameter: the parameter's type would have to be written from a type Cove only has as libclang's. Before, the name was left out in silence, also for a declaring statement macro.
- **Inlining.** `follow_use` needs no change: a variable that a C macro's call takes as an argument is never inlined.
- **Two ways to write the call.** The names question's two blocks do not always tell the same: with `?.` in an argument only the rewritten one is C. `heads` is the most either tells.
- **After the worker's report,** two gaps it had recorded were closed: the body of a branch or loop is a scope of its own, as in C23 6.8.5, so a name the macro declares before its loop ends with an `if`'s body and not after its `else`; and a type argument in Cove's own syntax, `List<int>`, is written to libclang as a type of no known form in both halves of the names question. With these `src/` has about 17 more lines than the budget.
- **Rename.** Renaming the loop's variable is refused by the check of the proposed text, `'k' is not declared`, as its name stands in the macro's call, which the index gives as its declaration.
