---
depends-on: [extract-function-results, diagnostic-fixes]
---

# Extract Function: Declarations That Stay — Implementation Plan

## Overview

The VS Code action **Extract function** refuses a selection when it cannot return a variable the selection declares, or when the selection keeps such a variable's address. The message tells the user to declare the variable before the selection. After this plan the action does that itself when the variable is among the declarations the selection starts with: those declarations stay where they are, and only the statements after them move.

```cove
int main() {                                   // before; from `char buf` to the loop's end is selected
    char buf[4] = "abc";
    List<int> xs = {};
    for (char *c = buf; *c != 0; c++) {
        (void)xs.push(*c);
    }
    return (int)xs.len();
}
```

```cove
int main() {                                   // after
    char buf[4] = "abc";
    List<int> xs = helper(&buf);
    return (int)xs.len();
}

static List<int> helper(char (*buf)[4]) {
    List<int> xs = {};
    for (char *c = (*buf); *c != 0; c++) {
        (void)xs.push(*c);
    }
    return xs;
}
```

The change is in the query `cove check --extract function:…` ([src/sema/extract.cpp:760](../src/sema/extract.cpp#L760)), whose answer gains one optional line, `kept`. The extension ([editors/vscode/extract.js:89](../editors/vscode/extract.js#L89)) reads it. The branch starts from the chain that holds `extract-function-results` and `diagnostic-fixes`; line numbers here are of commit 096c01f5.

**Size budget (hard), net lines.** `src/`: at most **60 code lines** (no comments or blank lines; lines of only a closing brace count), **85 in all**. `editors/vscode/`: at most **3 code lines**, **5 in all**. Tests and documents are not counted.[^budget]

---

## Decision Made by the User (2026-12-24)

Asked whether to keep refusing a stored address that is only read, as in `char buf[16] = …; for (char *c = buf; …)` beside a returned `List`, the user answered: "bug could be sent as an argument in this case". This plan reads "bug" as `buf`: the array stays in the calling function and is passed to the new one.

Every other choice below is this plan's and may be changed.

---

## Architecture Decisions

### The selection shrinks; nothing moves up

When a refusal is caused by a declaration in the selection, every selected statement up to and including that declaration stays, and the question is asked again about the rest. This is the same as if the user had selected only the rest, which the query already answers. A kept variable is then an ordinary variable declared before the selection, and becomes a parameter by the existing rules.[^shrink]

The program does the same as before by construction. The kept statements are not edited, stay in the same block, and run in the same order before the call. Their initializers may therefore call functions or have other effects, and no name in them can change its meaning.

The precedent is the message's own advice, and the parameters of [`collect_locals`](../src/sema/extract.cpp#L568). No new way of passing a variable is added.

### Only the declarations the selection starts with

The statements that stay must all be declarations of variables. Each is a declaration or a destructuring declaration that:

- declares no typedef and no function, and
- does not define a type.

At least one statement must be left to move. If any of this fails, the refusal stays with its present message.[^leading]

| Selection, with later code using `buf`, `n` or `xs` | Outcome |
|---|---|
| `char buf[4] = "a"; int n = buf[0];` | `buf` stays: `int n = helper(&buf);` |
| `int a = f(); char buf[4] = "a"; int n = a + buf[0];` | `a` and `buf` stay |
| `List<int> xs = {}; char buf[4] = "a"; for (char *c = buf; …) { … }` | both stay: `helper(&xs, &buf);`, which returns nothing |
| `f(); char buf[4] = "a"; int n = buf[0];` | refused: `f();` is no declaration |
| `typedef int T; char buf[4] = "a"; int n = buf[0];` | refused: `T` may be named in what moves |
| `char buf[4] = "a";` alone | refused: nothing is left to move |

A type must not stay behind, because the new function could then name another type of the same name silently.[^types]

One more case keeps the refusal: the first statement to move has an attribute and is no declaration, as `[[inline]] x = f(1);`. The parser records such a statement's place after its attribute, so the attribute would stay behind and mark the call.

### Which refusals this replaces

"Goes" means: when the variable is among the leading declarations and something is left to move.

| Refusal | After this plan |
|---|---|
| later code uses an array | goes |
| … a `static`, `extern`, `thread_local` or `constexpr` variable | goes |
| … a variable without an initializer | goes |
| … a variable with an attribute or `alignas` | goes; one whose only attribute is `[[inline]]` is now returned, wherever it is declared |
| … a variable declared with `auto` | goes when the rest does not name it; else it stays, as `auto` gives a parameter no type |
| the selection keeps the address of a variable, returned or not | goes |
| the selection keeps the address of a compound literal | goes when a leading declaration holds the literal |
| later code uses an enum constant, a typedef or a block-scope function | stays |
| … a variable whose declaration defines its type | stays |
| `goto`, `return`, jumps, `defer`, preprocessor lines, project macros, impls, generic functions | stay |

An address that a call gets (`xs.push(1)`) causes no refusal, so it alone keeps nothing: the variable is returned and the notification names it, as the user decided. Once a variable stays for another reason, the notification does not name it, since the object lives on in the caller.

When the second question is refused too, that refusal is shown. It names what still stands in the way. For `char s[] = "hi";` with its address kept, that is `'s' is an array sized by its initializer; write its size first.`

### A parameter leaves out `alignas` and `[[inline]]`

A kept variable's declaration is rewritten as a parameter by `parameter_text`. It copies `alignas(16)` and `[[inline]]`, which Cove rejects on a parameter, so today even declaring such a variable before the selection fails.[^checked] `parameter_text` now drops both. The kept declaration itself is not edited, so the object keeps its alignment and its initializer's calls stay inlined.

Since `result_refusal` finds an attribute by looking for `[[` in that text, a variable marked only `[[inline]]` is no longer refused as a result. This is right: its whole statement moves, attribute included.

### Comments stay with the caller

The text that moves starts at the first moved statement's first token. Everything before it stays as it is: the kept declarations, comments and blank lines. A comment between the last kept declaration and the first moved statement therefore ends up above the call.

---

## Public API

The query's answer has an optional line directly after `function`:

| Line | Fields |
|---|---|
| `kept` | the byte offset of the first statement that moves; only when declarations at the selection's start stay before the call |

The `function` line keeps its meaning: its third field is still the first statement **selected**. The `param`, `result`, `passed` and `use` lines describe the statements that move. The overview's example, `|` for each tab, with made-up offsets:

```text
function|29|190|46|163
kept|71
param|buf|pointer|char (*buf)[4]
result|xs|List<int> xs|List<int> |
passed|'xs'
use|108|buf
```

---

## Internal Structure

All in the anonymous namespace of `src/sema/extract.cpp`.

```cpp
struct Moved {                       // two new members
    uint32_t selected = NONE;        // the offset of the first statement selected, which may stay before the call
    const Stmt *blamed = nullptr;    // the statement whose declaration or compound literal causes the refusal
};

const Stmt *declaring(const std::vector<const Stmt *> &statements, const DeclGroup *group);
bool keep_declarations(Moved &moved);
```

**`declaring`** returns the statement whose `decl` is `group` or whose `elements` hold it, and null when `group` is null or no statement does. It replaces the same search in `address_refusal` and the shorter one in `result_refusal`. There, "declared without `=`" stays `s->decl == group && !decl->has_init`, since a destructuring's element has no initializer of its own.

**`keep_declarations`** checks the conditions of _Only the declarations the selection starts with_ for the statements up to `moved.blamed`. When they hold it erases those statements from `moved.statements`, clears `locals`, `results`, `passed` and `blamed`, and returns true. Otherwise it changes nothing and returns false.

**`function_refusal`** ends with:

```cpp
    if (!refusal.empty()) {
        return refusal;
    }

    // Each round leaves fewer statements to move, so this ends.
    do {
        refusal = collect_locals(module, moved.statements.front()->loc.offset, end, moved);
        refusal = refusal.empty() ? address_refusal(moved) : refusal;
    } while (!refusal.empty() && keep_declarations(moved));

    return refusal;
```

---

## Ordered Implementation Steps

1. **Parameter text.** In `parameter_text` ([src/sema/extract.cpp:486](../src/sema/extract.cpp#L486)), drop `alignas`, the `(…)` after it, and a `[[inline]]`. Use the existing `dropping` mechanism: a token also `opens` when it is the `(` right after `alignas`, or, at depth 0, a `[` where the file's text starts with `[[inline]]`. Update the doc comment.
2. **Blame.** Add `declaring` and the two members of `Moved`. Set `moved.selected` at the end of `select_statements`, when there are statements. Set `moved.blamed` in three places:
    - in `collect_locals`, before the `auto` refusal returns: `declaring(moved.statements, decl->group)`, which is null for a variable declared elsewhere;
    - in `collect_locals`, when `result_message` gets its text: `declaring` of the result's group, null for an enum constant;
    - in `address_refusal`, when `refusal` gets its text: the statement declaring the object, or for a compound literal the statement being walked.
3. **Keep.** Add `keep_declarations` before `function_refusal`, and the loop above in it.
4. **Output.** In `write_function`, print the `kept` line after the `function` line when `moved.statements.front()->loc.offset != moved.selected`. The `function` line prints `moved.selected`. Pass the first moved statement's offset, not `begin`, to `mark_pointers`. Check: neither `collect_locals` nor `mark_pointers` is called with the request's `begin`.
5. **Compiler tests**, in `tests/project/test_extract.sh`.
6. **The extension.** In `extractFunction`, after the check that uses `BLANK`:

    ```js
    const kept = lines.find(line => line[0] === 'kept');
    const from = kept ? charOf(text, Number(kept[1])) : start;
    ```

    Use `from` in place of `start` in everything after it: the `use` offsets, the body's slice, `prefix`, the first edit and the rename box's place. The `BLANK` check keeps `start` and `first`. Update the function's doc comment. Check: `node --check editors/vscode/extract.js`.
7. **Extension test**, in `tests/project/test_vscode.sh`, after the `returning` case.
8. **Documents**, as [Documentation Impact](#documentation-impact) lists them.
9. **Verify**, as [Verification](#verification) says.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/extract.cpp` |
| Modify | `editors/vscode/extract.js` |
| Modify | `tests/project/test_extract.sh` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `docs/build/editor-index.md` |
| Modify | `docs/editors/refactoring.md` |
| Modify | `docs/editors/limits.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/editor-refactoring.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

**The query** (`test_extract.sh`, `results.cove`). The helper `results` replaces a `kept` line's offset, writing the bare word `kept`.

Existing rows that change:

- The `kept` rows for `x`, `x2`, `a`, `a2`, `o`, `many`, `a4` and `many2` were refusals. Each now gives `kept`, the variable as a `pointer` parameter, and the pointer or slice as the result. For `int x = 1; int *p = &x;`: `kept`, `param|x|pointer|int *x`, `result|p|int *p|int *|`. The row for `a2` also has `param|to|value|size_t to` first.
- `refused inlined` becomes `result|inlined|int inlined|int |`.

The compound literal's row stays refused, as nothing is left to move. So do the other `refused` rows, each of which selects one declaration.

New rows:

| Selection | Answer |
|---|---|
| the overview's example, whole answer with exact offsets | as in [Public API](#public-api) |
| `int low; static int hits = 0; alignas(16) int wide[2] = { 1, 2 }; [[inline]] int got = add(1, 2); auto guess = 1; int sum = got + wide[0]; low = sum + ++hits;`, with `low`, `hits`, `wide`, `guess` and `sum` used later | `kept`; `low` as `int *low`, `hits` as `int *hits`, `wide` as `int (*wide)[2]`, `got` by value as `int got`; result `sum` |
| `n++; int late = 1; int *to = &late;`, with `to` used later | refused: keeps the address of `'late'` |
| `typedef int Word; int arr[2] = {}; int n = arr[0];`, with `arr` used later | refused: `'arr'` is an array |
| `int arr[2] = {}; [[inline]] n = add(1, 2);`, with `arr` used later | refused: `'arr'` is an array |
| `char s[] = "hi"; const char *c = s;`, with `c` used later | refused: `'s' is an array sized by its initializer; write its size first.` |

**The extension** (`test_vscode.sh`, stub of VS Code and the real `cove`). One program: the overview's `main`, with a trailing comment on `buf`'s line and a comment line above `List<int> xs`. Extracting from `char buf` to the loop's `}` gives:

- both comments and `buf`'s declaration unchanged, then `List<int> xs = helper(&buf);`;
- the new function as in the overview;
- the rename box at `helper` in the call.

The text builds with the strict flags the other cases use and exits with the original's status.

---

## Verification

- `make PROFILE=release`, then `make test ONLY='project/test_extract project/test_vscode'` while working.
- `make lint`, for `src/sema/extract.cpp`; `make docs`, for the links.
- The full `make test` runs once at the end of the chain, and `make test-checked` once on the stack's tip.
- Budget: added minus removed lines of `git diff feature/diagnostic-fixes -- src/` (or the branch this one was started from), without blank lines and lines starting with `//`, `/*` or `*`, is at most 60; the same for `editors/vscode/*.js` at most 3. Past it by more than a few lines, stop and report.

---

## Documentation Impact

- `docs/editors/refactoring.md`, Variables that later code uses: the overview's example and the rule, in two or three sentences, with the comment's place. The list of names that cannot be returned drops `[[inline]]`. The sentence "For all but the first, declare the variable before the statements you select" now covers variables not among the leading declarations. For an enum constant, a typedef or a declaration that defines its type, say that the new function may not name it. The example of a refused stored address becomes one behind a statement: `n++; int x = 1; int *p = &x;`.
- `docs/build/editor-index.md`, The extract query: the order of the lines, the `kept` row, and the example.
- `docs/editors/limits.md`: an address only compared, read through or kept in an inner block's variable is refused only when the object is not among the leading declarations.
- `ARCHITECTURE.md` item 7: `declaring`, `keep_declarations` and the loop in `function_refusal`. Item 9: the `kept` line in `extractFunction`.
- `.agents/ssot/editor-refactoring.md`: the user's decision, dated 2026-12-24, with the reading of "bug" as `buf`; this plan's choices under a heading "Plan choices of extract-function-kept-declarations"; the paragraph of extract-function-results no longer lists `[[inline]]`; the known gap reworded as in `limits.md`. `.agents/ssot/README.md`: its line on extract function names the declarations that stay.
- No spec, tour, rationale or `docs/std/` change: the language does not change.

---

## Potential Challenges

- **`declaring` with a null group**: a statement that is no declaration has a null `decl`, and a destructuring's `_` a null element, so a null `group` must return null first.
- **A refusal without blame after one was recorded**: `collect_locals` can return a parameter's refusal after a result set `blamed`. The loop then asks once more, which is harmless: the second answer is right for the smaller selection.
- **A `constexpr` variable becomes a plain parameter.** Where the moved code needs a constant (`case N:`), the check of the edited text refuses with cove's error, as it does today for one declared before the selection.

---

## Critical Files

- [src/sema/extract.cpp](../src/sema/extract.cpp): `Moved`, `select_statements`, `parameter_text`, `result_refusal`, `collect_locals`, `address_refusal`, `function_refusal`, `mark_pointers`, `write_function`.
- [src/parse/parse_stmt.cpp](../src/parse/parse_stmt.cpp): where a statement's place and attributes are recorded.
- [editors/vscode/extract.js](../editors/vscode/extract.js): `extractFunction`.
- [plans/implemented/extract-function-results.md](implemented/extract-function-results.md): the feature as built, with its implementation notes.

---

## Non-Goals

- **Moving a declaration up** past other statements, or leaving other statements than declarations before the call.
- **Telling a read address from a stored one.** The loop over `buf` works because `buf` stays, not because the query knows that `c` is only read.
- **Keeping a declaration to avoid the notification** for an address a call gets: the user decided on the notification.
- **Naming types that the new function cannot see**: the known gap on types declared in the function stays, and this plan does not leave a selected type behind.
- **A project macro in a kept declaration**, as `char buf[SIZE];`: the query still refuses the selection for the macro.

---

## Notes

[^budget]: Estimate in code lines: `keep_declarations` about 24, `declaring` 8 less the 4 it replaces, the members 2, blame about 8, the loop about 5, output about 4, `parameter_text` about 6. That is 53, with a few lines of room. No code was compiled for this plan.

[^shrink]: The brief proposed keeping only the variables that cannot be returned, passed by pointer, where leaving them outside changes nothing in what runs and when. That needs a rule for constant initializers without effects, one for names in initializers, a second set of parameters, and several gaps in the moved text. Shrinking the selection needs none of them. Its cost is that a declaration before the blamed one stays too, although it could have moved.

[^leading]: Any leading statements could stay without changing behaviour. The limit to declarations is about what the user asked for: leaving calls and loops of the selection behind would extract something else than was selected. A declaration in the middle would have to move up instead, which is safe only for some initializers; the message keeps telling the user to do it.

[^types]: Checked with the compiler of 096c01f5: with `typedef int Word;` at file scope and `typedef long Word;` in the function, extracting `Word w = b[0];` alone answers a `result` line `Word w`, which in the new function means the file's `int`. This is the known gap the user kept on 2026-11-30. Refusing to leave a selected type behind keeps the gap from growing. A variable that defines its type could not be passed either: Cove rejects a struct defined in a parameter list.

[^checked]: Checked with the same compiler: `'alignas' cannot apply to a parameter (C23 6.7.6)`, and for `[[inline]]` an error that points to spec 8.1. `[[maybe_unused]]` is accepted on a parameter and stays. Other attributes stay too, since one like `gnu::vector_size` changes the type. The query's answers for the shrunk selections were read from the present compiler by asking about the smaller range. A program holding the overview's extraction by hand, with an uninitialized `int` passed the same way, built with `-Werror -Wall -Wextra -Wcast-qual -pedantic-errors` and gave the original's result.

---

## Implementation Notes

- **`const` for `constexpr` in a parameter** (pending the user's review). The plan left a `constexpr` variable's parameter without a qualifier. For `constexpr int tab[2]` that gave `int (*tab)[2]`, while `&tab` is a `const int (*)[2]`: `cove check` accepts the call, and the C compiler then warns that the argument discards a qualifier. Such a declaration can now stay, so the extraction would have produced it. `parameter_text` writes `const` for `constexpr` instead of dropping it, also for one declared before the selection.
- **One function call fewer in `address_refusal`.** The statement that declares the object is looked up once, and serves both as the test for an object of the selection and as the one blamed.
- **`static_assert` among the leading declarations** keeps the refusal, as it declares no variable.
- **Offsets in the test.** The rows of `results.cove` print `kept` alone, as planned; `kept.cove`, a file of its own, holds the overview's program for the whole answer.
- **The reading of "bug" as `buf`** is recorded as pending the user's confirmation in `.agents/ssot/editor-refactoring.md`.
- **A constant named by a kept array's size**, found by the audit: in `constexpr int N = 4; char buf[N] = "abc"; int n = buf[0];` the parameter `char (*buf)[N]` names `N`, which the new function does not see. The check refuses the edit, or, when the file declares another `N`, the parameter silently gets that size. Declaring both before the selection does the same today, so it is recorded with the known gap on types, pending the user's review.
- **Manual check in VS Code**, not run: the rename box opens on the call's name below the declarations that stay. The stub in `test_vscode.sh` checks the cursor's place.
- **Size:** `src/` 51 code lines, 68 in all; `editors/vscode/` 2 and 3.
