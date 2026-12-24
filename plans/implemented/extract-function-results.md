# Extract Function: Returned Variables — Implementation Plan

## Overview

The VS Code action **Extract function** refuses a selection that declares a variable which later code uses. After this plan the new function returns such variables: one as a plain return value, several through a return type list and a destructuring declaration (spec [6.2](../docs/spec/6-return-values.md), 6.3).

```cove
int main() {                                   // before; the three declarations are selected
    int base = 3;
    int w = base * 2;
    const int h = w + 1;
    int pad = h - w;
    return w * h + pad;
}
```

```cove
int main() {                                   // after
    int base = 3;
    int w, const int h, int pad = helper(base);
    return w * h + pad;
}

static (int, int, int) helper(int base) {
    int w = base * 2;
    const int h = w + 1;
    int pad = h - w;
    return w, h, pad;
}
```

The query `cove check --extract function:…` ([src/sema/extract.cpp:674](../src/sema/extract.cpp#L674)) gains two kinds of line, `result` and `passed`. The extension ([editors/vscode/extract.js:88](../editors/vscode/extract.js#L88)) builds the text from them.

**Size budget (hard), net lines.** `src/`: at most **130 code lines** (no comments or blank lines; lines of only a closing brace count), **180 in all**. `editors/vscode/`: at most **15 code lines**, **20 in all**. Tests and documents are not counted.[^budget]

---

## Decisions Made by the User (2026-12-24)

1. Extract function returns variables declared in the selection and used after it, with multiple return values where there are several.
2. A method call in the selection on a returned variable, such as `xs.push(1)`, which passes the variable's address as `self`, is allowed. The user is shown a message naming the variable, because a method that stored that address would leave it dangling.

The earlier decisions in [.agents/ssot/editor-refactoring.md](../.agents/ssot/editor-refactoring.md) still hold. Every choice below is this plan's and may be changed.

---

## Architecture Decisions

### The query gives the text, the extension puts it together

This follows the feature's own precedent: `param` lines already carry a declaration as `parameter_text` rebuilds it from the source's tokens, and `refuse` lines carry a message. A `result` line does the same for a returned variable.

### One rule for what is a result

A result is a name the selection declares and code after the selection, in the same function, names. This is the existing used-after test in `collect_locals`. It now collects the variable instead of refusing. Results are in the order of their declarations. With no result, everything stays as it is today: `static void`, no new line in the answer, no new refusal.

### What cannot be returned is refused with the reason

The first name that breaks a row decides. In a row whose message starts with `…`, the message is `'x' is declared in the selection and used after it, but <reason>; declare it before the selection.`[^remedy]

| The name used after the selection | Message |
|---|---|
| a variable declared with `auto` and no type | `'x' is declared with auto; write its type first.` |
| an enum constant, a typedef or a block-scope function | `… is no variable …` |
| `static`, `extern`, `thread_local` or `constexpr` | `… is static, extern, thread_local or constexpr …` |
| an array, also through a typedef | `… is an array, which no function returns …` |
| declared without `=`, as `int x;`, and no destructuring element | `… has no initializer, so the new function might return it without a value …` |
| a declaration that defines its type, `struct { int x; } s = { 1 };` | `… defines its type …` |
| a declaration with an attribute (`[[inline]]` included) or `alignas` | `… has an attribute or alignment, which its declaration at the call could not keep …` |

A variable without an initializer is refused even where every path assigns it, because the query does not follow assignments.[^uninitialized]

### Addresses: stored is refused, passed to a call is a message

A returned variable is a copy, so an address taken in the new function points to an object that ends when it returns. The query looks at every place in the selected statements that takes the address of an object the selection itself creates: an automatic variable it declares, at any depth, or a compound literal.

An address **matters** when the object is a result, or when some result's type can hold an address. Every type can, except numbers, enums, vectors and matrices.[^other-objects]

- An address that matters and is an argument, a receiver or an operand of a call is allowed. The object is named in a `passed` line, which becomes the message.
- An address that matters and is used in any other way is refused: `The selection keeps the address of 'x', which would end when the new function returns; declare it before the selection.` For a compound literal, `a compound literal` stands in place of `'x'`.
- Any other address changes nothing.

These take an object's address:

| Form | Example |
|---|---|
| `&` on the object, a member or an element | `&x`, `&o.p`, `&v[0]` |
| a receiver or an operator's operand passed by address (`receiver` or `rhs_receiver` is `ReceiverKind::Address`) | `xs.push(1)`, `o.xs.push(1)`, `s == "a"` |
| an array, or an array member, that decays or becomes a slice | `char *n = p.name;`, `strlen(p.name)`, `Slice<int> s = a;`, `a[0:1]` |
| an argument of a C macro whose address the expansion takes, or for which libclang cannot tell | `MacroAnswer::accesses` gives `a`, `?` or no answer |

These do not: `sizeof p.name`, `p.name[1]`, `x = x`, and `assert(ok)`, whose expansion only reads `ok`.

| Selection | Used after | Outcome |
|---|---|---|
| `int x = 1; int *p = &x;` | `x` | refused, `'x'` |
| `int x = 1; int *p = &x;` | `p` | refused, `'x'`: the returned `p` would dangle |
| `int x = 1; int *p = &x; int y = *p;` | `y` | allowed, no message: an `int` holds no address |
| `int x = 1; keep(&x);` | `x` | allowed, message naming `'x'` |
| `List<int> xs = {}; (void)xs.push(1);` | `xs` | allowed, message naming `'xs'` |
| `char b[4] = "ab"; const char *n = find(b);` | `n` | allowed, message naming `'b'` |
| `int a[3] = {}; Slice<int> s = a;` | `s` | refused, `'a'` |
| `const P *n = &(P){ 1 };` | `n` | refused, a compound literal |

### Types are the source's own tokens

A result's declaration at the call is its own text up to `=`, `;` or `,`, without storage-class words, exactly as `parameter_text` writes a parameter by value. Its type is that text without the name and without the variable's own qualifiers, given as the part before the name and the part after it.[^qualifiers]

| Declaration | At the call | Type before, after | Alone | In a list |
|---|---|---|---|---|
| `const int h = 1;` | `const int h` | `int `, empty | `static int helper()` | `int` |
| `const char *const s = "x";` | `const char *const s` | `const char *`, empty | `static const char *helper()` | `const char *` |
| `int (*const cmp)(int, int) = add;` | `int (*const cmp)(int, int)` | `int (*`, `)(int, int)` | `static int (*helper())(int, int)` | `int (*)(int, int)` |
| `Map<int, int> m = {};` | `Map<int, int> m` | `Map<int, int> `, empty | `static Map<int, int> helper()` | `Map<int, int>` |

`parameter_text` today stops at the `,` in `Map<int, int>` or `float<3,3>`, so a parameter of such a type is already cut to `Map<int`. This plan fixes that, for parameters and results alike.

### The message comes after the edit, as a notification

`extractFunction` calls `vscode.window.showInformationMessage` after `await apply(…)`, and does not await it. A notification shows in the corner and takes no focus, so it leaves the rename box alone. The precedent is the message in [editors/vscode/refactor.js:145](../editors/vscode/refactor.js#L145). A refused extraction shows no such message.

---

## Public API

The answer's order is `function`, `param` lines, `result` lines, `passed` lines, `use` lines. The two new kinds, tab-separated:

| Line | Fields |
|---|---|
| `result` | the name of a variable the statements declare and later code uses; its declaration without its initializer; its type before the name; its type after the name |
| `passed` | an object of the statements whose address a call in them gets, as a message names it: `'xs'` or `a compound literal`; each once |

The overview's example, with `|` for each tab and made-up offsets:

```text
function|0|140|38|105
param|base|value|int base
result|w|int w|int |
result|h|const int h|int |
result|pad|int pad|int |
```

The extension's notification, names joined by `, `:

```text
The new function returns copies. If a call in it keeps the address of 'xs', that address is invalid once the function returns.
```

---

## Internal Structure

All in the anonymous namespace of `src/sema/extract.cpp`:

```cpp
struct Moved {                                 // two new members
    std::vector<Local> results;                // sorted by `at`, `pointer` false
    std::vector<std::string> passed;
};

std::string parameter_text(const SourceFile &file, const Local &local, bool returned = false);
std::string result_refusal(const SourceFile &file, const Moved &moved, const LocalRef &ref);
std::string collect_locals(const Module &module, uint32_t begin, uint32_t end, Moved &moved);
const Expr *whole_object(const Expr *e);
template <typename F> void for_addresses(const Expr *e, bool passed, bool in_place, F &&f);
std::string address_refusal(uint32_t begin, uint32_t end, Moved &moved);
```

**`whole_object(e)`** goes to `e->lhs` through `Paren`, a `.` `Member` with `auto_derefs == 0`, and an `Index` whose `lhs->sem` is not a `Pointer`, and returns where it stops.

**`for_addresses`** calls `f(object, passed)`. `passed` says whether `e` is in a call's argument; `in_place` says that the expression around `e` uses it as an object, so an array there does not decay.

```cpp
// converted_from: an array that becomes a slice; a slice that becomes another slice has it too, and is no address.
const SemType *type = e->converted_from != nullptr ? e->converted_from : e->sem;
bool array = type != nullptr && type->kind == SemKind::Array;
bool call = e->kind == ExprKind::Call;
const Expr *receiver = call && e->receiver != ReceiverKind::None ? e->lhs->lhs : e->lhs;
// What uses its left operand as an object; a sub-slice `x[a:b]` (op ":") takes its address instead.
bool part = e->kind == ExprKind::Member || e->kind == ExprKind::Assign || e->kind == ExprKind::Unary ||
            (e->kind == ExprKind::Index && e->op != ":");
```

1. `array && !in_place && e->kind != Paren`: `f(whole_object(e), passed)`. A `Paren` is left to its operand.
2. `Unary` `&`: `f(whole_object(e->lhs), passed)`.
3. `e->receiver == Address`: `f(whole_object(receiver), true)`. An operator has its receiver in `e->lhs`.
4. `e->rhs_receiver == Address`: `f(whole_object(e->rhs), true)`.
5. For a call whose arguments have `Edge::Macro` in `operands(e)`: for each argument whose character in `macro_answer->accesses` is `a`, `?` or missing, `f(whole_object(arg), true)`.
6. For each `(operand, edge)` of `operands(e)` but `Edge::Unevaluated`, recurse. `passed` is `(passed && e is no Assign) || (call && operand != e->lhs)`. `in_place` is, for `e->lhs` only, the outer `in_place` under a `Paren` and else `part`; it is false for every other operand.

**`address_refusal`** walks `moved.statements` with `walk` and `for_roots`, calling `for_addresses(root, false, false, check)`. `check` skips an object that is neither a `CompoundLiteral` nor a `Name` whose `name.local.decl` is declared in `[begin, end)` without `STORAGE_STATIC`, `STORAGE_EXTERN` or `STORAGE_THREAD_LOCAL`, then applies the rule above. It returns empty when there are no results.

**`parameter_text` with `returned`** changes four things while it walks the tokens:

- the name is written as a tab, which splits the type into the line's last two fields;
- `const`, `volatile` and `restrict` before any other word are left out, unless the declaration's `type->kind` is `TypeKind::Pointer`, where they belong to the pointee;
- those directly before the name are removed: remember the text's length after each token that is no such qualifier, and cut to it at the name;
- the tab follows a `*` directly and anything else after one space.

---

## Ordered Implementation Steps

1. **Commas in type arguments.** In `parameter_text` ([src/sema/extract.cpp:630](../src/sema/extract.cpp#L630)), count the angle brackets open while `depth` is 0 (`<` adds one, `>` takes one, `>>` takes two), and stop at a `,` only when that count is 0. Check: the `Map<int, int>` row of the query tests.
2. **Results in the query.** Add the two members to `Moved` (line 370). Move `parameter_text` above `collect_locals` and add `returned`. Add `result_refusal`, its rows in the order of the refusal table; the attribute test is `[[` found in `parameter_text(…)`, or the group's `align_type` or `align_expr`; "declared without `=`" is `!decl->has_init` when some `moved.statements` item has `decl == group`, which a destructuring's element never has. In `collect_locals` (line 474), replace `used_after` by collecting each result once and keeping the first `result_refusal`, and pass `Moved &` in place of `function` and `locals`. Check: `grep -n used_after src/sema/extract.cpp` prints nothing.
3. **Addresses.** Add `whole_object`, `for_addresses` and `address_refusal`, and call `address_refusal` last in `function_refusal` (line 548), after `collect_locals` gave no message.
4. **Output.** In `write_function` (line 674), print the `result` and `passed` lines between the `param` and `use` lines. Update the doc comments of `Moved`, `collect_locals`, `parameter_text` and `write_function`.
5. **Compiler tests.** `tests/project/test_extract.sh`, as [Expected Behaviour](#expected-behaviour) says.
6. **The extension.** In `extractFunction`:
    - no result: `static void`, as now; one: `static <before>helper(<params>)<after>`; several: `static (<types>) helper(<params>)`, each type being before and after joined and trimmed;
    - the call becomes `<declarations joined by ', '> = helper(<args>);`;
    - after the re-indented body comes a line `return <names joined by ', '>;`, one step in;
    - the place given to `apply` for the rename box is `start` plus the length of the text before `helper`;
    - after `apply`, the notification when there is a `passed` line.

    Check: `node --check editors/vscode/extract.js`.
7. **Extension tests.** `tests/project/test_vscode.sh`, after the `fill` case.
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

**The query** (`test_extract.sh`). Two existing rows change:

- `lift 'Point p = { 2, 3 };'` now answers a `function` line and `result|p|Point p|Point |`.
- `alone 'enum { LIMIT = 5 };'` answers `refuse|'LIMIT' is declared in the selection and used after it, but is no variable; declare it before the selection.`

One new file, `results.cove`, checked alone, holds one function per group:

| Group | Rows |
|---|---|
| types | one selection with `const int`, `const char *const`, `int (*const cmp)(int, int)`, a typedef with `const`, a struct, `float<4>`, `List<int>`, `Map<int, int>` and a destructuring's two elements: a `result` line each. A `Map<int, int>` parameter by pointer: `Map<int, int> *m` |
| messages | one selection with a method call, `keep(&n)`, `s == "a"`, an array member as an argument, `assert(ok)` and `sizeof` of an array member: `passed` names the first four objects, not `ok` |
| refused names | one loop over the refusal table's rows, `LIMIT` aside |
| refused addresses | the four refused rows of the address table, and the allowed `int y = *p;` row |

**The extension** (`test_vscode.sh`, stub of VS Code and the real `cove`). One program holding the overview's three declarations, a function pointer variable and a `List<int>` with a `push`, all used by the return value. Three extractions run on it one after the other:

- the three declarations: the overview's result, no notification, the rename box at `helper` in the destructuring;
- `int (*cmp)(int, int) = add;`: `int (*cmp)(int, int) = helper2();` and `static int (*helper2())(int, int) {`;
- the list and its `push`: `List<int> xs = helper3();` and one notification naming `'xs'`.

The final text then builds with the strict flags the `fill` case uses and exits with the same status as the original.

**Manual** (VS Code with `make vscode`'s package): the rename box opens on the name after `=`, and the notification does not close it.

---

## Verification

- `make PROFILE=release`, then `make test ONLY='project/test_extract project/test_vscode'` while working.
- `make lint`, for `src/sema/extract.cpp`.
- `make docs`, for the links.
- One full `make test` at the end. `make test-checked` runs once on the stack's tip, as `CLAUDE.md` says.
- Budget: added minus removed lines of `git diff main -- src/`, without blank lines and lines starting with `//`, `/*` or `*`, is at most 130; the same for `editors/vscode/*.js` at most 15. Past it by more than a few lines, stop and report.

---

## Documentation Impact

- `docs/build/editor-index.md`, The extract query: the order of the lines, the two new rows, and the overview's example beside the loop's.
- `docs/editors/refactoring.md`, Extracting a function: the overview's example; one result, several results; the notification and why it appears; "The new function is `static void`" becomes true only without results. The refusal bullet on a variable that later code uses is replaced by the refusal table's cases and the stored address.
- `docs/editors/limits.md`: the bullet on extracting a function says that a dangling address is still unnoticed where the statements store it in a variable declared before them (`q = &tmp;` with `tmp` not returned) or in an integer.
- `ARCHITECTURE.md` item 7: `write_function`'s results, `result_refusal`, `for_addresses` and `address_refusal`. Item 9: `extractFunction`'s return type, destructuring and notification.
- `.agents/ssot/editor-refactoring.md`: the two user decisions, dated 2026-12-24; this plan's choices under a heading "Plan choices of extract-function-results"; the known gap on dangling addresses reworded as in `limits.md`. The older plan-choices paragraph says such a variable is refused: point it to the new heading. `.agents/ssot/README.md`: its line on extract function gains the return values.
- No spec, tour, rationale or `docs/std/` change: the language does not change.

---

## Potential Challenges

- **`operands(e)` order for macro calls**: `lhs` comes first, then the arguments, so the edge of the last operand tells whether the call is a macro's, when there are arguments.
- **`decl->sem` can be null** for a type Cove cannot tell: count it as able to hold an address, and not as an array.
- **Name clashes** need no code. The existing check of the edited text refuses a parameter and a returned variable of the same name, and a variable named `_` among several results.

---

## Critical Files

- [src/sema/extract.cpp](../src/sema/extract.cpp): `operands`, `walk`, `for_roots`, `Local`, `collect_locals`, `parameter_text`.
- [src/sema/index.cpp](../src/sema/index.cpp), `macro_arguments`: the precedent for reading `MacroAnswer::accesses`.
- [src/sema/c_headers.h:364](../src/sema/c_headers.h#L364): what each character of `accesses` means.
- [src/parse/ast.h](../src/parse/ast.h): `Expr` (`receiver`, `rhs_receiver`, `converted_from`), `Decl`, `DeclGroup`.
- [plans/implemented/editor-extract-function.md](implemented/editor-extract-function.md): the feature as built, with its audit notes.

---

## Non-Goals

- **Following assignments** to tell whether a variable without an initializer has a value: refused with its reason instead.
- **Following an address through a call**: Cove cannot tell what a function keeps, so the user gets the message.
- **The known gap of an address stored in an outer variable**, when the object is not returned. The user kept it on 2026-11-30, and this plan does not widen it.
- **Types declared in the function**: the known gap stays. The check of the edited text refuses an unknown type name in the return type, as it does in a parameter.
- **Impls and generic functions**: still refused.

---

## Notes

[^budget]: A throwaway prototype of this design, outside the repository, measured 122 code lines and 169 in all in `extract.cpp`, and 12 and 14 in `extract.js`. It compiled, passed clang-tidy, gave the outcomes in the tables above, and its three extractions built with the strict flags and ran with the original's result. Shares in code lines: results and their refusals about 40, addresses about 65, `parameter_text` about 13, output about 6. The budget adds room for splitting the "no variable" and storage rows, which the prototype had as one. Extract function's first plan budgeted 150 and needed 262, because it did not count closing braces; this budget counts them.

[^remedy]: Declaring the variable before the selection works for every row with that ending: a variable declared before the selection becomes a parameter, by pointer when the selection changes it. For `auto` it would not work, since such a variable cannot become a parameter either, so that message names the other remedy. It is the message the query already gives for an `auto` variable the selection reads.

[^uninitialized]: `int x; if (a) { x = 1; }` followed by code that reads `x` only when `a` holds is valid. Returning `x` would read it on every path, and reading a scalar without a value is undefined behaviour; clang marks return values as always defined, so it may use that. Two other answers were considered. Writing ` = {}` into the moved declaration would be safe, but changes the user's code and silences clang's warning on a real mistake. Checking that every path assigns the variable would need a flow analysis.

[^other-objects]: Before this plan, a selection whose pointer variable was used later was always refused, so `int x = 1; int *p = &x;` with only `p` used later could not go wrong. Returning `p` would make it dangle with no message, so objects that are not returned count too when a result can carry their address. A struct counts as able to hold an address without looking at its fields, which can give a message that turns out not to matter; the message says "if".

[^qualifiers]: A return type list accepts `const int`, but a single `static const int helper()` gives clang's `-Wignored-qualifiers` under `-Wextra`, which is an error in a project with `-Werror`. Leaving the variable's own qualifiers out of both forms avoids a second rule. A qualifier in the middle, as in `unsigned const long x`, stays, which is valid and at worst warned about. `atomic` stays for the same reason.

---

## Implementation Notes

Made while implementing, and open to the user's review:

- **Objects of inner blocks do not count.** The plan looked at every automatic variable the selection declares, "at any depth". Only the variables that the selected items themselves declare count now, and compound literals outside an inner block. An object of an inner block ends there whether or not the statements are extracted, so the plan's rule refused `for (…) { int tmp = i; int *p = &tmp; … }` beside a returned `List` for a problem the extraction does not cause.
- **A slice's subscript gives no message.** The checker turns `s[i]` and `s[a:b]` into calls that receive the address of `s`. The plan's rule would have named `s` in the notification for a plain `s[0]`. std::slice keeps no `self`, so `for_addresses` leaves these out.
- **An array that becomes a slice counts wherever it stands.** In `a[0:n]` with `n` no constant, the array is the object of a made `.`, where the plan's `in_place` would have hidden it. Its address is now found there, and through parentheses.
- **The `auto` refusal is one check** for parameters and results, which the plan had in two places.
- **Known gaps added**: an address that is only compared, read through, thrown away or kept in a variable of an inner block is refused as kept, and an address a call stores goes unnoticed when no result can hold one.
- **An array's first element by `*a` and `a->x` counts** as part of the array, which the audit found the plan's `whole_object` missed: `int *p = &a->x;` returned a dangling pointer without a word.
