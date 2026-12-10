---
depends-on: [bench-compare-refresh]
---

# Typed Discards in Destructuring Declarations — Implementation Plan

## Overview

In a destructuring declaration, an element `T _`, such as `bool _` in `Job job, bool _ = queue.pop();`, today declares a C variable named `_` that nothing uses. Clang reports it as `unused variable '_' [-Werror,-Wunused-variable]`, so the program fails to build under `-Werror`, as `tests/run.sh` and many projects build. A second `T _` in the same block fails earlier, in Cove: `'_' is already declared in this block`. The untyped form `Job job, _ = queue.pop();` works.

This plan makes `T _` a **typed discard**: it discards its value as `_` does and declares no name, while its value is still converted to `T` as a named element's would be, so a wrong type is reported. It touches name resolution (`src/sema/resolve.cpp`), the backend (`src/backend/c_statements.cpp`), one helper in the AST (`src/parse/ast.h`, `ast.cpp`), the spec's sections 6.3 and 7.4, the multiple-return-values area file and ARCHITECTURE.md. The parser and type checker are unchanged.

The plan is written against `5f60820b`, the tip of the unmerged stack (branch `feature/bench-compare-refresh`), whose code differs from `main`'s; every line number below is at that commit. The reading of `T _` as a typed discard is the user's decision (2026-12-09, "Typed discard"), asked because the spec did not decide it.[^spec-undecided] **Budget: 15 lines of source code, 30 with comments and blank lines; tests and documents separate.**

---

## Architecture Decisions

### `T _` is a typed discard

An element whose name is `_` declares nothing, at any position of the destructuring, also where a variable named `_` is in scope. Its type is kept and checked: the value initializes a `T` exactly as `T name` would, so a value that cannot convert to `T` is the C compiler's error at the element's line, as for a named element.[^why-discard]

| Cove | What it does |
|---|---|
| `Job job, bool _ = queue.pop();` | declares `job`; the `bool` is converted and dropped |
| `bool _, int n = f();` then `int m, bool _ = g();` in one block | no clash: neither declares `_` |
| `int _ = 100;` then `int kept, bool _ = halve(9);` | `_` keeps 100 |
| `int n, Job _ = halve(4);` where the second value is `bool` | the C compiler's error: a `bool` cannot initialize a `Job` |
| `int _ = 1;`, a parameter `int _`, `bool _ = f();` alone | unchanged: `_` is an ordinary identifier outside a destructuring (spec 6.3) |

### Lowering: a `[[maybe_unused]]` variable of a generated name

A typed discard lowers to the declaration a named element gets, under the generated name `cove_r<line>_<col>_<i>__` and marked `[[maybe_unused]]`, where `<line>_<col>` is the statement's, as in its temporary `cove_r<line>_<col>__`, and `<i>` the value's index. The C compiler checks the conversion, and the optimizer removes the variable.[^lowering]

```text
int n, Error _ = parse(s);   auto cove_r14_5__ = num__parse(s); int n = cove_r14_5__._0; [[maybe_unused]] struct num__Error cove_r14_5_1__ = cove_r14_5__._1;
```

The precedent is the null-safe temporaries of spec 7.4: `temporary_name` and `temporary_declaration` in [src/backend/c_printer.cpp:121-140](src/backend/c_printer.cpp#L121), which name a generated `[[maybe_unused]]` local `cove_n<line>_<col>_<level>__` after the place and a number. The new name follows that shape with the destructuring's own prefix, `cove_r`.

### Recognised by name where the decision is made

One AST helper, `is_typed_discard(const DeclGroup &element)`, tells a destructuring element whose declarator's name is `_`. Name resolution asks it to declare no local, and the backend asks it to print the generated name. It sits beside `is_discard(const Expr *)`, the same test for a destructuring assignment's target ([src/parse/ast.h:908-909](src/parse/ast.h#L908), [src/parse/ast.cpp:159-161](src/parse/ast.cpp#L159)).[^no-ast-change]

---

## Public API

Internal to the compiler, in `src/parse/ast.h`:

```cpp
/** True for an element `T _` of a destructuring declaration, a typed discard, which declares no name (spec 6.3). */
bool is_typed_discard(const DeclGroup &element);
```

`element` is a non-null entry of `Stmt::elements`, which `Parser::check_destructuring_element` ([src/parse/parse_stmt.cpp:170-190](src/parse/parse_stmt.cpp#L170)) guarantees has exactly one declarator.

---

## Ordered Implementation Steps

1. **AST helper.** In `src/parse/ast.h`, after `is_discard` (line 909), declare `is_typed_discard` with the doc comment of `## Public API`. In `src/parse/ast.cpp`, after `is_discard` (line 161), define it:

    ```cpp
    bool is_typed_discard(const DeclGroup &element) {
        return element.decls.front()->name.name == "_";
    }
    ```

    Check: `grep -n is_typed_discard src/parse/ast.h src/parse/ast.cpp` gives two lines.

2. **Name resolution declares no local for a typed discard.** In `src/sema/resolve.cpp`, in the loop at lines 1767-1772 (`// A destructuring declaration's call runs before its names exist …`), change `resolve_group(element, true);` to `resolve_group(element, !is_typed_discard(*element));`, and extend the comment above the loop: `A typed discard, `T _`, declares no name (spec 6.3).` With `declares_locals` false, `resolve_group` still resolves the element's type and skips only `reject_capture` and `declare_local` ([src/sema/resolve.cpp:97-131](src/sema/resolve.cpp#L97)), so the element clashes with nothing and a `_` in scope keeps its binding. Check: `cove emit` on a file with `bool _, int a = f();` and `int b, bool _ = f();` in one block no longer reports `'_' is already declared in this block`.

3. **Backend prints the generated name.** In `src/backend/c_statements.cpp`:

    - After `destructuring_temporary` (lines 61-64), add `discard_variable(const Stmt *stmt, size_t i)`, returning `"cove_r" + line + "_" + col + "_" + i + "__"` from `stmt->loc`, with a doc comment saying it names typed discard `i`, which the C compiler checks and drops (spec 7.4), and that it ends in two underscores after a digit, as every generated name does.
    - In `destructuring_declaration_text` (lines 106-121), for an element where `is_typed_discard(*stmt->elements[i])`, print `[[maybe_unused]] ` before the declaration and `discard_variable(stmt, i)` in place of `decl_name(*decl)`; a named element prints as before. Update its doc comment: `auto t = f(); int n = t._0; …`, a typed discard as a `[[maybe_unused]]` variable of a generated name.

    Check: `cove emit` on `int n, bool _ = f();` at line 6, column 5 writes `[[maybe_unused]] bool cove_r6_5_1__ = cove_r6_5__._1;`.

4. **Run test.** Create `tests/run/multiple_returns_typed_discard/main.cove` and `expected.txt` as in `## Expected Behaviour`. Check: `build/debug_checked/cove run` with the flags of `STRICT_C` in `tests/run.sh` (line 80) on it prints `expected.txt` exactly.

5. **Spec 6.3** ([docs/spec.md:627-643](docs/spec.md#L627)):

    - In the example block, after `int count, _ = parse("4");`, add `int digits, Error _ = parse("5");   // a discard may name its type`.
    - First bullet: `Each element is a type and a name, or `_`.` becomes `Each element is a type and a name, `_`, or a type and `_`, a typed discard.`
    - Replace the bullet `In both forms `_` always discards, …` with: `In both forms `_` always discards, even where a variable named `_` is in scope, and declares or assigns nothing. A typed discard `T _` converts its value to `T` as the element `T name` would, so a value that cannot initialize a `T` is an error, and then discards it; two in one block do not clash. Elsewhere `_` is an ordinary identifier: `int _ = 1;` and a parameter `int _` declare a variable named `_`.`

6. **Spec 7.4** ([docs/spec.md:828-834](docs/spec.md#L828)): in the `text` block, after the `n, _ = parse(s);` line, add the line of `## Architecture Decisions` (`int n, Error _ = parse(s);   auto cove_r14_5__ = …`), aligned with the lines above. In the paragraph after the block, after `A destructuring's temporary carries its line and column, so two in one block differ.`, add: `A typed discard is a `[[maybe_unused]]` variable named after the temporary and its value's index, which the C compiler checks and drops.`

7. **Area file** `.agents/ssot/multiple-return-values.md`:

    - Summary line (line 3) and the index line in `.agents/ssot/README.md` (line 18): `destructuring elements are a type and name or `_`` becomes `destructuring elements are a type and name, `_`, or a typed discard `T _``.
    - Decisions paragraph (line 7): `A destructuring element is a type and a name, or `_`, nothing more;` becomes `A destructuring element is a type and a name, `_`, or a typed discard `T _`, nothing more;`, and add the sentence `Typed discards build under `-Werror` (user decision, 2026-12-09: fix now).`
    - Add a `## Plan choices` section before `## Known gaps`: `Plan choices, not the user's and open to change (plan `typed-discard-destructuring`): `T _` is a typed discard, converted as `T name` would be and declaring nothing, rather than a variable named `_`; it lowers to a `[[maybe_unused]]` variable `cove_r<line>_<col>_<i>__`.` The user settled the reading (2026-12-09, "Typed discard"), so its first clause goes into the Decisions paragraph instead, with that date, and only the lowering stays a plan choice.

8. **ARCHITECTURE.md:**

    - Parser paragraph (line 6): `(`Stmt::elements`, null for `_`; `Stmt::expr` is the call; spec 6.3)` becomes `(`Stmt::elements`, null for `_`, a typed discard `T _` an element `is_typed_discard` tells; `Stmt::expr` is the call; spec 6.3)`.
    - Resolution paragraph (line 7), after the sentence that starts `` `declare_local` reports a second declaration ``: `A destructuring declaration's typed discard is resolved without `declare_local`, so it declares nothing (spec 6.3).`
    - Backend paragraph (line 9), after the sentence that ends `` which decide the braces for `??` and `?.` too, spec 7.4). ``: `A typed discard is a `[[maybe_unused]]` variable named after the temporary and its index (`discard_variable`).`

    Check: `grep -c is_typed_discard ARCHITECTURE.md` gives 1, `grep -c discard_variable ARCHITECTURE.md` gives 1.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/ast.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/backend/c_statements.cpp` |
| Create | `tests/run/multiple_returns_typed_discard/main.cove` |
| Create | `tests/run/multiple_returns_typed_discard/expected.txt` |
| Modify | `docs/spec.md` |
| Modify | `.agents/ssot/multiple-return-values.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `ARCHITECTURE.md` |

---

## Expected Behaviour

`tests/run/multiple_returns_typed_discard/main.cove`, built by `tests/run.sh` with the strict C flags, which include `-Werror -Wall -Wextra`:

```cove
// Spec 6.3: an element `T _` discards its value as `_` does and declares no name. Its value converts to `T` as a
// named element's would, the generated C has no unused variable under the strict flags, two typed discards in one
// block do not clash, and a variable named `_` keeps its value.
import std::io;

struct Job { int id; }
struct Queue { Job items[4]; int len; }

impl Queue {
    (Job, bool) pop() {
        if (self.len == 0) {
            return (Job){ 0 }, false;
        }

        self.len--;

        return self.items[self.len], true;
    }
}

(int, bool) halve(int v) { return v / 2, v % 2 == 0; }

(Job, int, long) place(int v) { return (Job){ v }, v * 3, 7; }

int main() {
    Queue queue = { { { 1 }, { 2 } }, 2 };
    Job job, bool _ = queue.pop();              // a method's values; the discard is the last element
    int _, bool even = halve(10);               // the first element, and a second typed discard in the block
    io::printf("%d %d\n", job.id, even);

    Job _, int tripled, double _ = place(4);    // two in one statement; `double _` converts the long
    io::printf("%d\n", tripled);

    _, bool _ = halve(3);                       // every value discarded

    int _ = 100;
    int kept, bool _ = halve(9);                // the variable `_` keeps its value
    io::printf("%d %d\n", kept, _);

    return 0;
}
```

`expected.txt`:

```text
2 1
12
4 100
```

Other cases:

- `tests/diagnostics/std_sse_headers` and `std_sse_headers_c_names`, whose `utf8::Utf8 _, bool valid = utf8::validate(text);` (line 8) becomes a typed discard, still print no diagnostic (unit-tested by `make test`).
- `tests/run/multiple_returns_scope`, with `int _ = 100;` and the untyped `int kept, _ = split(31);`, prints its `expected.txt` unchanged.
- A mismatched typed discard, `int n, Job _ = halve(4);`, fails `cove build` with clang's initialization error at that Cove line (manual: `tests/errors` runs `cove emit`, which does not call the C compiler).

---

## Verification

- Build: `make`, wrapped in the machine's heavy-build lock where it has one; clang-tidy runs as part of it.
- Targeted: `build/debug_checked/cove run` with `tests/run.sh`'s `STRICT_C` flags on `tests/run/multiple_returns_typed_discard/main.cove`, diffed against its `expected.txt`; the same for `tests/run/multiple_returns_scope`, and `cove emit` on `tests/diagnostics/std_sse_headers/main.cove` printing nothing.
- Manual: the mismatched case of `## Expected Behaviour` fails with clang's error at the Cove line.
- Full: `make test`, through the guard script as the machine requires.
- Size: `git diff 5f60820b -- src | grep '^+' | grep -v '^+++' | grep -vE '^\+\s*(//|/?\*|$)' | wc -l` is at most 15 (lines holding only a closing brace count).

---

## Critical Files

- [src/parse/parse_stmt.cpp:93-190](src/parse/parse_stmt.cpp#L93): how elements are parsed and checked; unchanged, but it fixes what an element can be.
- [src/sema/resolve.cpp:97-131](src/sema/resolve.cpp#L97) and [1767-1772](src/sema/resolve.cpp#L1767): `resolve_group` and the destructuring loop.
- [src/backend/c_statements.cpp:61-121](src/backend/c_statements.cpp#L61): the destructuring's temporary and lowering.
- [src/backend/c_printer.cpp:121-140](src/backend/c_printer.cpp#L121): the precedent for a generated `[[maybe_unused]]` local.
- [src/sema/check_results.cpp:163-188](src/sema/check_results.cpp#L163) and [src/sema/check.cpp:384-388](src/sema/check.cpp#L384): the checker, which checks every typed element, typed discards included, with no change.
- [docs/spec.md:627-643](docs/spec.md#L627), [.agents/ssot/multiple-return-values.md](.agents/ssot/multiple-return-values.md).

---

## Non-Goals

- An unused parameter named `_`: outside a destructuring `_` is an ordinary identifier (spec 6.3), so `void f(int _)` warns under `-Wextra` as any unused parameter does.
- The parser's own record of declared names, which it keeps to tell types from values, still takes in `_` for the rest of the block; only a typedef named `_` could notice, as with the known gap the area file records for destructured names.
- A destructuring assignment's targets are expressions, never typed, so they are unchanged.

---

## Notes

[^spec-undecided]: Spec 6.3 does not decide what `T _` is. Its element rule, "Each element is a type and a name, or `_`", reads `bool _` as a type and a name, a variable named `_`. Its next rule, "In both forms `_` always discards, even where a variable named `_` is in scope", reads it as a discard. The two tests that write `T _` today, `tests/diagnostics/std_sse_headers` and `std_sse_headers_c_names`, use it as a discard; they pass only because `cove emit` does not run the C compiler.

[^why-discard]: Reading `T _` as a variable would keep the unused-variable warning unless the backend marked it `[[maybe_unused]]`, and two `T _` in one block would still be `'_' is already declared in this block`, so the common case, a second `pop()` in the same block, would still fail. A variable `_` would also contradict "`_` always discards, even where a variable named `_` is in scope" in the declaration form. C# reads `(int x, bool _) = …` as a typed discard; Go's `var _ T = x` and Rust's `let _: T = x` discard after checking the type too.

[^lowering]: Emitting nothing for a typed discard would leave its written type unchecked, so `int n, Job _ = halve(4);` would build although `Job` is wrong: silent wrong information. Requiring the exact type of the value instead, as `return g();` matches types, would make `T _` follow a different rule from `T name`; one conversion rule for every typed element is simpler. A cast, `(void)(T)t._1;`, converts by a cast's rules, which allow more than initialization (an integer to a pointer), so it would not match a named element either. `[[maybe_unused]]` is C23 and is accepted on a local under `-pedantic-errors`, as the null-safe temporaries show.

[^no-ast-change]: Marking typed discards in the parser, with a null-like entry that keeps its type, would change `Stmt::elements` and every reader of it (resolver, checker, backend) to gain one fact that the element's name already states. The checker needs no change at all: it checks each element's type and spec 8.4's conversion rule whatever its name.

## Implementation Notes

- `docs/tour.md`: the plan's file table leaves the tour out, but its section 6 shows `_` in a destructuring, and CLAUDE.md has a feature change update the tour where it covers the feature, so one sentence after its example says that a `_` may keep its type, is still converted, and declares nothing.
- `.agents/ssot/multiple-return-values.md`: as step 7 says, the reading of `T _` went into the Decisions paragraph with the user's date, and only the lowering stayed under `## Plan choices`.
- Audit round 1, BLOCKING 1 and 2: the editor index (`Indexer::declarations`, `src/sema/index.cpp`) wrote a `decl … variable` record for every `Decl`, typed discards included, so completion offered a `_` that does not exist, or the wrong one. The plan's `no-ast-change` note counted the resolver, checker and backend as the only readers of the elements and missed the index, which reads every `Decl` through `ast.all<Decl>()`. Invariant restored: a `decl` record names something a name can be bound to, and a typed discard declares nothing (spec 6.3). `declarations()` now collects the typed discards' `Decl`s from `ast.all<Stmt>()`, as `Indexer::labels` collects labels, and skips them. Readers of `decl` records: completion's `scopeNames`, hover, outline, highlights and rename, which group by target; with no record a typed discard gets none of them, and a later `_` keeps its `use` record pointing to the variable in scope, which `tests/project/test_index.sh` now checks. ARCHITECTURE.md's index sentence on labels says it too. The fix adds 11 code lines, taking the source from 13 to 24 code lines, 9 over the plan's 15, and to 45 lines in all, against its 30; a smaller fix would need an AST field the plan ruled out.
- Audit final round, BLOCKING 1: the plan left the mismatched case, `int n, Job _ = halve(4);`, to a manual step, on the grounds that `tests/errors` runs `cove emit`; but a `tests/project` script can run `cove build` and expect the C compiler's error, as `test_std_pool.sh` does. Invariant pinned: a typed discard's value initializes a `T`, so the C compiler checks the conversion as for a named element (spec 6.3, 7.4). `tests/project/test_build.sh` now builds that case and expects clang's `incompatible type` error at the element's Cove line, which a lowering that dropped the discard would not give. Test only; no source changes.
