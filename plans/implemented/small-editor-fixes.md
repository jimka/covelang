# Small Editor Fixes — Implementation Plan

## Overview

Two independent fixes, one code commit each. The user approved both goals on 2026-12-25; every design choice below is a plan choice.

1. **Extract function, array sizes.** With `constexpr int N = 4; char buf[N];` before a selection that uses `buf`, the new function's parameter is written `char (*buf)[N]`, where `N` means nothing. The check of the edited text then refuses the extraction. The parameter becomes `char (*buf)[4]`. A type that cannot be written outside the function, such as `typeof(x)`, gets a refusal that names the cause. The change is in [src/sema/extract.cpp:492](../src/sema/extract.cpp#L492) and beside it; the extension does not change.
2. **A missing `;` after an unknown name.** `tota`, then `total = 3;` on the next line, reports only that `total` is already declared. It will report the missing `;` and that `tota` is not declared, with the suggestion `total`. The change is in `Parser::at_declaration_start`, [src/parse/parser.cpp:831](../src/parse/parser.cpp#L831).

**Size budget (hard), added lines in `src/`:**

| Fix | Code lines | With comments and blank lines |
|---|---|---|
| 1 | **80** | **115** |
| 2 | **12** | **18** |

A changed line counts as one added. A prototype of both took 72 / 104 and about 8 / 14.[^prototype]

---

## Architecture Decisions

### Fix 1: a length that names the function's own constant is written as its number

Where an array length in a parameter's or result's declaration names anything the enclosing function declares, and Cove has computed that length, the declaration gets the number. Every other length stays as written, so a file-scope `LIMIT` keeps its name.[^number]

The number comes from the checker: `Decl::sem` and `Param::sem` hold the type's meaning, and `SemType::length` is the length of each array in it. The written type and its meaning are walked side by side.

| Declared in the function | Parameter |
|---|---|
| `constexpr int N = 4; char buf[N];` | `char (*buf)[4]` |
| `char expr[ N * 2 + 1 ];` | `char (*expr)[9]` |
| `enum { M = 2 }; char two[M][LIMIT][N];`, `LIMIT` at file scope | `char (*two)[2][LIMIT][4]` |
| `int (*ptr)[M];` | `int (*ptr)[2]` |
| `int (*cb)(int (*)[N]);` | `int (*cb)(int (*)[4])` |
| `char same[LIMIT];` | `char (*same)[LIMIT]`, as before |

The number is also written when `N` is itself passed, as in a loop `for (int i = 0; i < N; i++) { buf[i] = 'a'; }`. The answer there is `const int N, char (*buf)[4]`: as a parameter `N` is no constant, so `[N]` would be a variable-length array, which Cove rejects.

### Fix 1: any other name of the function's own is refused with its name

The same walk finds every other name in the declaration that the function declares: in `typeof(x)`, a local typedef, a local struct, or a length Cove does not compute, such as `sizeof buf`. The query then answers:

```text
refuse|The type of 'y' names 'x', a name of this function that the new one's declaration cannot use.
```

This closes the `typeof(x)` gap for parameters and results, including the silent case where a file-scope type has the local type's name.[^silent]

One exception keeps what works today: a name is usable when it is a parameter of the new function, before this one, and passed by value.

| Selection, after `int x = 1; typeof(x) y = 2;` | Answer |
|---|---|
| `(void)y;` | refused: `x` is not passed |
| `(void)(x + y);` | `int x, typeof(x) y`, as before |
| `x++; (void)y;` | refused: `x` is passed as `int *x`, so `typeof(x)` would be a pointer |
| `typeof(x) w = 5;`, `w` used later | refused: a return type stands before the parameters |

How a local is passed is known only after `mark_pointers`, so the walk runs after it, in `write_function`.

### Fix 2: a name on a later line starts a statement unless it can only be guessed

`at_declaration_start` reads `name name` as a declaration whatever the lines. The rule becomes the one that `at_pointer_declarator` ([src/parse/parser.cpp:876](../src/parse/parser.cpp#L876)) already follows for `*`: a token on a later line may start a new statement.

For `T`, a name that is no type, followed by `name` on a later line, the item stays a declaration only if one of these holds:

- Nothing declares `name`, and `=`, `;`, `,` or `[` follows it, as it would follow a declarator's name.
- `= {` follows `name`, whether or not something declares it: C assigns no brace list, so only a declaration has one.

Otherwise `T` is an expression statement without its `;`. The existing code then reports the rest: `expect_semicolon` the missing `;`, name resolution the unknown `T` with its suggestion and quick fix. That is what `tota` before `int z = 3;` or `if (…)` reports today.[^both]

| First line | Second line; `total`, `used`, `Point` are declared | Errors |
|---|---|---|
| `tota` | `total = 3;`, `total;`, `total++;`, `total += 3;` | `expected ';' after expression, found 'total'`; `'tota' is not declared`, did you mean `total`? |
| `tota` | `used(3);`, `buf[0] = 3;`, `Point p = { 1 };`, `io::printf("a");` | the same two, `found` naming the line's first word |
| `tota` | `totl += 3;` or `FILE *f = nullptr;`, second name unknown | the same two, and the second name's own error |
| `count`, a variable | `total = 3;` | only the missing `;` |
| `Ndoe` | `node = 3;`, `node;`, `node[4];`, `node` unknown | `'Ndoe' is not a declared type`, as before |
| `Pont` | `total = { 1 };` in an inner block, `total` declared outside | `'Pont' is not a declared type`, did you mean `Point`? |
| `Point` | `other = { 1 };`, `total = { 1 };` in an inner block | none: valid, as before |
| `tota total = 3;` on one line | | `'total' is already declared`, as before |

Valid code is never read differently. The new test is reached only after `path_names_type` and `at_macro_type` have said that `T` names no type, and only in function bodies, whose parse knows every declaration (`_types_known`). So it also costs a program without errors nothing measurable.

---

## Internal Structure

Fix 1, in `src/sema/extract.cpp`:

```cpp
struct Local {
    …
    std::map<uint32_t, uint64_t> lengths{};  // the lengths written as numbers, by the offsets of their `[`
};

/** Looks for names in a declaration that mean nothing, or something else, in the new function's parameter list. */
struct OwnNames {
    std::span<const Local> passed;  // the parameters before it
    std::map<uint32_t, uint64_t> &lengths;

    std::string_view in(const NamePath &path) const;                   // empty when `passed` holds it by value
    std::string_view in(const Expr *e) const;                          // its name, its type (`sizeof(T)`), its operands
    std::string_view in(const Type *type, const SemType *sem) const;   // fills `lengths`
};

std::string own_name_refusal(Moved &moved);
```

The key of `lengths` works because an array's `Type::loc` is its `[` (`Parser::parse_array_suffix`).

Fix 2, in `src/parse/parser.cpp`:

```cpp
bool Parser::starts_statement(size_t ahead) const {
    constexpr auto DECLARATOR_NEXT = std::to_array<std::string_view>({"=", ";", ",", "["});

    size_t next = ahead + path_length(ahead);
    bool declared = (is_undeclared(ahead) && contains(DECLARATOR_NEXT, peek(next).text)) ||
                    (at("=", next) && at("{", next + 1));

    return _types_known && peek(ahead).loc.line > peek(ahead - 1).loc.line && !declared;
}
```

---

## Ordered Implementation Steps

Fix 1, first code commit:

1. `tests/project/test_extract.sh`: add a file `own.cove` in its own directory with the rows of _Expected Behaviour_, and see them fail.
2. `tests/project/test_vscode.sh`, beside the `staying` case (line 3763): extract the loop over `buf[N]` with `outline`, compare the text, then run the program before and after as `stayStatuses` does.
3. `src/sema/extract.cpp`: add `Local::lengths`, and the includes `<map>` and `<span>`.
4. `parameter_text`: name the existing test for an adjusted parameter's first `[` `adjusted`. Look up `local.lengths` at the token's offset unless `adjusted` or `dropping >= 0`. A `[` found there counts as `opens`, so the present code drops the tokens up to its `]`; write `"[" + number + "]"` in their place. Say so in the doc comment.
5. Add `OwnNames` and `own_name_refusal` before `write_function`:
    - A type's own name is `type->tag->name` for `TypeKind::Tag`, else `type->name`. It is the function's own when its `local` is not `LocalRef{}`.
    - A type holds one expression: `array_size`, `bitint_width` or `typeof_expr`.
    - For an array with a known `sem->length`, search the length with an empty `passed`. On a hit, fill `lengths` and report no name. Otherwise search the held expression with `passed`.
    - Go on with the type arguments, `params` with their `sem`, `typeof_type`, and `base` with `sem->base`. `sem` may be null or unknown, so guard it.
    - `own_name_refusal` checks each of `moved.locals` with the ones before it as `passed`, then each of `moved.results` with none.
6. `write_function`: after `function_refusal` succeeds, call `mark_pointers`, then `own_name_refusal`, and refuse if it gives a message, before any output.
7. Update fix 1's documents (_Documentation Impact_).

Fix 2, second code commit:

8. `tests/diagnostics/unfinished_names/`: a program with one function per row of the fix 2 table, and `expected.txt`. The rows whose error stops the parse (`already declared` on one line) stay in the tests that have them. Add to `tests/project/test_index.sh`, beside the rows at line 3278, one row for `tota` before `total = 3;` with the fix that writes `total`. See both fail.
9. `src/parse/parser.cpp` and `src/parse/parser_internal.h`: add `starts_statement`, and in `at_declaration_start` replace the first `at_identifier(after)` of `force_type_name` with `(at_identifier(after) && !starts_statement(after))`. The keyword branch, `const Ndoe` then `node`, stays as it is.
10. Update the doc comment of `at_declaration_start` and fix 2's documents.

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/extract.cpp` |
| Modify | `src/parse/parser.cpp`, `src/parse/parser_internal.h` |
| Create | `tests/diagnostics/unfinished_names/main.cove`, `tests/diagnostics/unfinished_names/expected.txt` |
| Modify | `tests/project/test_extract.sh`, `tests/project/test_vscode.sh`, `tests/project/test_index.sh` |
| Modify | `docs/editors/refactoring.md`, `docs/build/editor-index.md`, `docs/spec/2-modules.md`, `ARCHITECTURE.md` |
| Modify | `.agents/ssot/editor-refactoring.md`, `.agents/ssot/diagnostics.md` |

## Expected Behaviour

Fix 1, the query's answer (`test_extract.sh`), besides the tables above:

| Declaration; the selection names the variable | Answer |
|---|---|
| `char *names[N];` | `char *(*names)[4]` |
| `const char cbuf[N];` | `const char (*cbuf)[4]` |
| `int (*res)[N] = nullptr;` in the selection, used later | the result's texts have `[4]` |
| `typeof(LIMIT) z;` | `typeof(LIMIT) z`, as before |
| `char like[sizeof buf];`, `char big[sizeof(struct In)];` | refused, naming `buf`, `In` |
| a local `typedef long Shadow;` over a file-scope `Shadow`; `Shadow s;` | refused, naming `Shadow` |
| `struct In in;` with a local `struct In` | refused, naming `In` |
| parameters `int n, int flat[sizeof n]`, only `flat` selected | refused, naming `n` |
| the same, `n` and `flat` selected | `int n, int flat[sizeof n]`, as before |

In the editor (`test_vscode.sh`), the extracted program compiles and gives the same result as before the extraction.

Fix 2: the table in _Architecture Decisions_, with these besides:

- `tota`, a comment and an empty line, then `total = 3;`: the same two errors.
- An unknown name later in the function is still reported, since the parse goes on.
- `cove check --index` gives the fix `Change to 'total'` at `tota`.

## Verification

- `make test ONLY='errors/* diagnostics/* run/* format/* project/test_extract project/test_index project/test_vscode project/test_check docs/* site'`. With the prototype this selection, without `site`, passed.
- `make lint`, for the changed sources.
- Size, per code commit: `git show <commit> -- src | grep '^+' | grep -v '^+++'`, with and without comment and blank lines.

## Documentation Impact

- `docs/editors/refactoring.md`, Extracting a function: a length that names what the function declares becomes its number, with the `buf[N]` example; the list of refusals gains a type that names what the function declares, with `typeof(x)`.
- `docs/build/editor-index.md`, The extract query: the `param` and `result` rows say the same of lengths.
- `docs/spec/2-modules.md`, 2.4, the paragraph on `Ndoe *node` (line 139): a name on a later line than the first starts a statement after a missing `;`, unless nothing declares it and it is followed as a declarator is.
- `ARCHITECTURE.md`: the parser's sentence on `at_pointer_declarator` gains `starts_statement`; the extract query's description gains `OwnNames`.
- `.agents/ssot/editor-refactoring.md`: the plan choices; the gap on `typeof(x)` and on array sizes keeps only what is left (_Non-Goals_), and says that a file-scope type of the same name is no longer taken silently for a parameter or a result.
- `.agents/ssot/diagnostics.md`: the plan choices; the gap on `tota`, then `total = 3;`, is removed.

## Potential Challenges

- **`mark_pointers` before the refusal.** It only marks `moved.locals`, so running it earlier changes no answer.
- **Moved `N` in an array of the selection's own.** `char tmp[N];` in the selection still fails the check of the edited text, whose message says that `N` keeps the length from being a constant. Do not try to solve it here.

## Critical Files

- `src/sema/extract.cpp`: `parameter_text`, `mark_pointers`, `write_function`, and `means_same_outside`, the nearest existing rule for a type outside its function.[^precedent]
- `src/parse/parser.cpp`: `at_declaration_start`, `at_pointer_declarator` (the precedent of fix 2), `is_undeclared`, `expect_semicolon`.
- `plans/implemented/mistyped-pointer-declaration.md`, `plans/implemented/extract-function-kept-declarations.md`.

## Non-Goals

Fix 1:

- Moved statements that use the function's `N` where C needs a constant, `char tmp[N];` or `case N:`. The extraction is refused with an exact error, as today.
- A type declared in the function and named in the moved statements themselves. It stays the known gap that the user decided to keep on 2026-11-30.
- Writing the length for `sizeof buf`, which Cove does not compute. The refusal names `buf`.
- An unnamed struct written in the declaration, `struct { int x; } p;`. The check of the edited text refuses it with an exact message, as today.

Fix 2:

- `Ndoe`, then `make(int x);`, a prototype in a body over two lines. It reads as a call.
- `tota`, then `*out = 1;`, which stays a product: `'tota' is not declared` is reported, the missing `;` is not.

---

## Notes

[^prototype]: The prototype's diff is `/tmp/claude-1000/s/411979911403/scratchpad/sef/prototype.diff`, a temporary file. The plan stands without it.

[^number]: Three other forms were considered. Writing the constant's initializer in place of its name goes wrong where the type matters: `constexpr long N = 4; char b[sizeof N];`. An incomplete array, `char (*buf)[]`, loses `sizeof (*buf)`. Moving the constant to file scope edits code outside the selection. The number is exact, and since the edited text is checked in both builds, a length that differs between them is refused.

[^silent]: The user decided on 2026-11-30 to keep the gap as known. The task allows closing it where the same change does. The walk that finds `N` in a length finds these names too, so only the part about moved statements remains.

[^both]: Both errors are true in each reading of the table. With `total` declared, the second line is a statement, so a `;` is missing; and nothing declares `tota`. Where nothing declares the second name either, a mistyped type and a missing `;` with a second mistake look the same. The declaration needs only one mistake, so it is kept, and its error is true in both.

[^precedent]: `means_same_outside` answers yes or no for a type with names, and refuses every array and `typeof`. It serves `declared_around`, which must fall back to another spelling and needs no name. `OwnNames` needs the name for its message, accepts arrays, and knows which names are passed, so it is a walk of its own.

## Implementation Notes

- **A qualified second name (fix 2).** The plan's `starts_statement` looks past the whole path, so `tota`, then `io::nope = 3;` with an undeclared `nope`, was read as a declaration and gave `expected ';' after declaration, found '::'`. A declarator's name is never qualified, so the code looks at the token after the first name instead, which is `::` there. `tests/diagnostics/unfinished_name_before_path` pins it, in its own directory because that error stops the check before `tota` is reported.
- **`typeof` of a type and `atomic(…)` (fix 1).** The walk passes the declaration's meaning on through `typeof(int[N])`, which becomes `typeof(int[4])` instead of being refused, and through `atomic(…)`, whose meaning has no level of its own. Without the second, `atomic(char (*)[M][N])` would have got the length of the wrong dimension.
- **A declared first name (fix 2).** The plan's exception for a second name that nothing declares also applied to `count`, a variable, then `result = 3;`, and reported that `count` is no type. It now holds only where nothing declares the first name either, as in `at_pointer_declarator`, so the missing `;` and `result` are reported (found by the audit; pending the user's review).
- **The result row (fix 1).** A selected `(*res)[M]` with `M` an enum constant is refused earlier, as the selection names the constant, so the test uses `constexpr int N`. The texts of the result have the number; the moved declaration keeps `[N]`, which the check of the edited text refuses (_Non-Goals_).
- **New known gaps.** In a `for`'s first clause, a mistyped type on a line before a declared name now gives only syntax errors, where it named the type before. For fix 1, an array parameter of a function pointer, `int (*f)(int a[N])`, has no computed length, and a function pointer's own parameter that its type names, `int (*f)(int n, int a[sizeof n])`, counts as a name of the function, so both extractions are refused. Recorded in `.agents/ssot/`.
