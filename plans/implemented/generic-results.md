# Return Type Lists on Generics — Implementation Plan

## Overview

Generic functions, and the functions of generic impls (methods, static functions, and impl functions with type parameters of their own), may get a return type list (spec 6.2). Today the parser rejects this with error P3, "a generic function cannot return several values yet (spec 8.1)", in `Parser::check_generic_declaration` ([src/parse/parse_decl.cpp:406](src/parse/parse_decl.cpp#L406)). The motivating case is a vector whose growth path takes and returns values, `(T *, size_t) grow<T>(T *data, size_t cap)`, and std containers' `(T, bool) pop()`.

The type checker already handles the feature: with P3 removed, every form type-checks, including bound calls and hiding functions.[^probe] The C output is what breaks. Each copy prints `struct <generic C name>__ret`, which is never defined. The fix names each copy's struct after the copy, `struct <copy name>__ret`, and defines it beside the copy's prototype, inside the copy's existing `#ifndef <copy name>__copy__` guard. Three small checker additions apply spec 8.4's conversion rule to `return a, b;` and to destructuring, which the checker skips today. The work touches [src/parse/parse_decl.cpp](src/parse/parse_decl.cpp), [src/backend/instances.h](src/backend/instances.h), [src/backend/instances.cpp](src/backend/instances.cpp), [src/backend/c_printer.cpp](src/backend/c_printer.cpp), [src/backend/emit_c.cpp](src/backend/emit_c.cpp) and [src/sema/check_results.cpp](src/sema/check_results.cpp), plus the spec, rationale, tour, From C to Cove and CLAUDE.md.

**Size budget (hard).** About 30 lines of code in `src/`, about 50 with doc comments and blank lines. Limits for `git diff --shortstat main -- src/`: **at most 65 insertions and at most 15 deletions**. Code lines (neither blank nor comment) added under `src/` stay at or below 35. If the implementation passes a limit, stop and report instead of trimming by special cases.[^budget] Tests are about 190 lines and docs about 30.

Line numbers are those of `main` at 8e643f7. `plans/release-lto.md` may land first and edits `docs/rationale.md` and `CLAUDE.md`; if it or another plan has moved a line, find each symbol and passage by its name or words.

---

## Decisions Made by the User

Made on 2026-11-22; not open.

1. Return type lists are allowed on generic functions and on the functions of generic impls, methods and static functions, including impl functions with type parameters of their own.
2. The named-variadic restriction (spec 7.6) stays: a generic function still cannot have `...args`.

---

## Architecture Decisions

### Each copy returns `struct <copy name>__ret`

A copy of a generic function with a return type list returns a struct of its own, named after the copy's C name, as a non-generic function's struct is named after its symbol (spec 7.4).[^per-copy] In module `box`:

| Cove | Copy | Its results struct |
| --- | --- | --- |
| `(T, bool) first<T>(…)`, used as `first<int>` | `box__first__int` | `struct box__first__int__ret { int _0; bool _1; }` |
| `(T, bool) pop()` in `impl<T> Vec<T>`, called on a `Vec<int>` | `box__Vec__pop__int` | `struct box__Vec__pop__int__ret { int _0; bool _1; }` |
| `(U, T) paired<U>(U u)` in `impl<T> Vec<T>`, `v.paired<double>(…)` on a `Vec<int>` | `box__Vec__paired__int__double` | `struct box__Vec__paired__int__double__ret { double _0; int _1; }` |

The precedent is the non-generic emission. `emit_declarations` ([src/backend/emit_c.cpp:575](src/backend/emit_c.cpp#L575)) writes `results_struct_definition(*decl)` on the line before the prototype. `function_base_text` ([src/backend/c_printer.cpp:597](src/backend/c_printer.cpp#L597)) and `results_return_text` ([src/backend/c_statements.cpp:64](src/backend/c_statements.cpp#L64)) both get the struct's name from `results_struct_type` ([src/backend/c_printer.cpp:517](src/backend/c_printer.cpp#L517)). The copy follows the same path. Only the name `results_struct_type` returns changes, and `emit_generic_copies` gains the definition line.

### The struct goes inside the copy's prototype guard

`emit_generic_copies` ([src/backend/emit_c.cpp:677](src/backend/emit_c.cpp#L677)) already wraps each copy's prototype, after its `#line` directive (`prototypes.sync`), in `#ifndef <copy name>__copy__ … #endif`, and its definition in the same `#ifndef` plus a `#define`. The struct definition goes on the line before the prototype, inside the prototype's guard:

```c
#ifndef box__first__int__copy__
#line 12 "box.cove"
struct box__first__int__ret { int _0; bool _1; };
[[maybe_unused]] static struct box__first__int__ret box__first__int(const int *items, size_t n);
#endif
```

A translation unit therefore defines the struct exactly once, even when a header it includes holds the same copy.[^guard] The element types print through the active `Instances::Scope`, so `T` prints as the copy's argument, as in the copy's body. Nothing goes into `cove_types.h`.

### The copy's name reaches the printer through `Instances::Scope`

`results_struct_type(const Decl &)` has only the generic's `Decl`. The copy's C name is known in `emit_generic_copies` as `copy.c_name`. `Instances::Scope` already binds the copy's type arguments while the copy prints, and it now takes the copy's C name too, as an optional third argument. `Instances::printed_copy()` returns that name. `results_struct_type` uses it when the function is generic (`function.sym->is_generic()`), and `decl_name(function)` otherwise.[^scope-name]

A function is generic exactly when its body is printed only as copies. So whenever `results_struct_type` runs for a generic function, it is printing that function's own copy: its head (`generic_copy_head`), its struct definition, or a `return` in its body. Inline copies (spec 7.5) and va_list variants are not generic, so they keep the original's `<C name>__ret`.

### Spec 8.4's conversion rule covers the new places

Spec 8.4 says that initializing, assigning or returning between a `T` and another type is an error. `check_results_return`, `check_destructuring_declaration` and `check_destructuring_assignment` in [src/sema/check_results.cpp](src/sema/check_results.cpp) never call `Checker::check_type_parameter_conversion` ([src/sema/check_expr.cpp:161](src/sema/check_expr.cpp#L161)). As a result, `return 0, 1;` in a `(T, int)` function passes the checker and compiles for `int`. Each of the three adds the call, once per value, element or target, as `check_initializer` does for a declaration ([src/sema/check.cpp:187](src/sema/check.cpp#L187)) and `assign_type` does for `=`. `return g<T>(…)` needs nothing new: `results_match` already compares the lists, and `T` is one interned type.

### Bound calls and hiding functions are included

A trait function with a return type list called through a bound (`int v, bool more = s.next();` with `T: Source`), and a function of an impl on one instance hiding a generic impl's function with a return type list (`impl Vec<char> { (char, bool) pop() }`), already check and print correctly once the two changes above are in.[^probe] The hiding function is not generic, so it gets its own `<C name>__ret` from `emit_declarations`. Generic hiders and generic trait impl functions are copies, and they take the new path. The plan only adds tests for these cases.

---

## Public API

Internal backend API only:

```cpp
// src/backend/instances.h, class Instances
/** The C name of the function copy being printed; empty outside one. */
const std::string &printed_copy() const;

class Scope {
public:
    /** Binds `substitution` and, for a function copy, its C name `copy` (printed_copy) until the scope ends. */
    Scope(Instances &instances, Substitution substitution, std::string copy = {});
    // … unchanged
private:
    Instances &_instances;
    Substitution _saved;
    std::string _saved_copy;
};

private:
    /** The C name of the function copy being printed; empty for module code and instances. */
    std::string _printed_copy;
```

---

## Ordered Implementation Steps

1. **Remove P3.** In `Parser::check_generic_declaration` ([src/parse/parse_decl.cpp:405-407](src/parse/parse_decl.cpp#L405)) delete the `if (decl.group->base->kind == TypeKind::Results)` block and its `fatal`. Delete `tests/errors/generic_return_list/` (both files). Check: `grep -rn "several values yet" src tests` prints nothing.

2. **Carry the copy's name in `Instances::Scope`.** In [src/backend/instances.h](src/backend/instances.h):
   - Add the public `printed_copy()` declaration just before `substituted(const SemType *)` ([instances.h:57](src/backend/instances.h#L57)).
   - Change the `Scope` constructor ([instances.h:102](src/backend/instances.h#L102)) to take `std::string copy = {}`, with the doc comment shown in Public API.
   - Add `std::string _saved_copy;` after `Substitution _saved;`.
   - Add `std::string _printed_copy;` with its comment after `Substitution _substitution;` ([instances.h:122](src/backend/instances.h#L122)).

   In [src/backend/instances.cpp:46-53](src/backend/instances.cpp#L46), make the constructor also move `instances._printed_copy` into `_saved_copy` in its initializer list, after `_saved`, and set `_instances._printed_copy = std::move(copy);`. Make the destructor restore `_instances._printed_copy = std::move(_saved_copy);`. Define `printed_copy()` returning `_printed_copy`, placed before `Instances::substituted(const SemType *)` ([instances.cpp:215](src/backend/instances.cpp#L215)). Check: `make` builds.

3. **Name a copy's struct after the copy.** Replace the body of `results_struct_type` ([src/backend/c_printer.cpp:517-519](src/backend/c_printer.cpp#L517)) with:

   ```cpp
   // A copy of a generic function returns a struct of its own, named after the copy (spec 8.5).
   bool copy = function.sym != nullptr && function.sym->is_generic();

   return "struct " + (copy ? active_instances().printed_copy() : decl_name(function)) + "__ret";
   ```

   In [src/backend/c_printer.h:57-58](src/backend/c_printer.h#L57), extend the doc comment: `` `struct <C name>__ret`, or `struct <copy name>__ret` while a copy of a generic function prints (spec 7.4, 8.5) ``. `c_printer.cpp` already includes `backend/instances.h`.

4. **Define the struct in the copy's guard.** In `emit_generic_copies` ([src/backend/emit_c.cpp:685-691](src/backend/emit_c.cpp#L685)):
   - Pass `copy.c_name` as the `Scope`'s third argument.
   - Add `std::string results = results_struct_definition(generic);` after `guard`.
   - Leave `prototypes.write("#ifndef " + guard + "\n");` and `prototypes.sync(generic.group->loc);` as they are, and change the third write to `prototypes.write((results.empty() ? "" : results + "\n") + head + ";\n#endif\n");`. The struct thus sits after the `#line` directive and before the prototype, inside the guard. This is the same `results.empty()` idiom `emit_declarations` uses at [emit_c.cpp:575](src/backend/emit_c.cpp#L575).

   Extend the function's doc comment: "…each prototype, after its results struct (spec 7.4), and definition guarded…". Check: `make test` passes apart from the new tests of step 6.

5. **Apply spec 8.4's conversion rule** in [src/sema/check_results.cpp](src/sema/check_results.cpp):
   - `check_results_return` ([line 137-142](src/sema/check_results.cpp#L137)): keep `check_expr(values[i])`'s result as `const SemType *value`. Inside the existing `if (i < results->results.size())`, after `convert_literal_to_str`, call `check_type_parameter_conversion(results->results[i], value, values[i]->loc);`.
   - `check_destructuring_declaration` ([line 169](src/sema/check_results.cpp#L169)): after `check_destructured_count`, loop `i` while `i < stmt->elements.size() && i < type->results.size()`. For each non-null element, take `const Decl *element = stmt->elements[i]->decls.front();` and call `check_type_parameter_conversion(decl_type(element), type->results[i], element->name.loc);`. `decl_type` is memoized, so the later `check_group` of the element reuses the type.
   - `check_destructuring_assignment` ([line 193-197](src/sema/check_results.cpp#L193)): take `const std::vector<const SemType *> &results = assign->rhs->sem->results;` and turn the range loop into an index loop. For each target that is not `_`, keep `check_expr`'s result as `target` and, when `i < results.size()`, call `check_type_parameter_conversion(target, results[i], targets[i]->loc);`.
   - Add "and spec 8.4's conversion rule" to the three functions' doc comments.

   Check: the diagnostics test of step 6 prints its expected lines.

6. **Tests** (contents in [Addendum: Test Files](#addendum-test-files); each was run against a prototype of steps 1-5):
   - `tests/run/generic_results/` with `vec.cove`, `user.cove`, `main.cove` and `expected.txt`.
   - `tests/diagnostics/generic_results/` with `main.cove` and `expected.txt`.

   Check: `make test` passes.

7. **Docs** (exact wording in [Documentation Impact](#documentation-impact)): spec 6.2, 7.4, 8.1, 8.4 and 8.5; the rationale's Multiple return values; the tour's `stack.cove` and the fragment after it; a From C to Cove pattern row; CLAUDE.md items 4 and 5, the known gap on `__ret` collisions, and the Decisions on multiple return values and generics. Check: `make test` (whole-file blocks compile, the tour's `stack.cove` included); `grep -n "cannot have a return type list" docs/spec.md` prints nothing.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/backend/instances.h` |
| Modify | `src/backend/instances.cpp` |
| Modify | `src/backend/c_printer.h` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `src/sema/check_results.cpp` |
| Delete | `tests/errors/generic_return_list/main.cove`, `tests/errors/generic_return_list/expect` |
| Create | `tests/run/generic_results/vec.cove`, `user.cove`, `main.cove`, `expected.txt` |
| Create | `tests/diagnostics/generic_results/main.cove`, `expected.txt` |
| Modify | `docs/spec.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

All automated, through `make test`.

**Runs** (`tests/run/generic_results`, under the strict C flags):

| Case | Result |
| --- | --- |
| `(T *, size_t) grow<T>`, reached through the static `Vec<T>::grown` (`return grow<T>(…)`) and a destructuring assignment `self.data, self.cap = Self::grown(…)` in `push` | five pushes give capacity 8 |
| `(T, bool) pop()` on a `Vec<int>` and on a `Vec<Vec2>` (struct `T`), with `_` | `50 1`; `1 2`, then `0` from an empty vector |
| `(U, T) paired<U>(U u)`, which destructures `first<T>` inside a generic body | `2.5 10` |
| `first_of<T>` forwarding `return first<T>(…)` | `10 1` |
| exported `inline` `head_or` calling `first<int>`, so `vec.cove.h` holds the guarded copy and struct, while `main.c` and `vec.c` also use `first<int>` | compiles; each translation unit defines `vec__first__int__ret` once |
| `user.cove`, a second module with its own static copies of `first<int>` and `Vec<int>::pop` | links; `50` |
| `impl Vec<char> { (char, bool) pop() }` hiding the generic `pop` | `! 1` |
| `drain<T: Source>` calling the trait's `(int, bool) next()` through the bound, by declaration and by assignment | `6` |

**Errors** (`tests/diagnostics/generic_results`): each of these is an error at the value, element or target named:

| Source in a generic body | Diagnostic |
| --- | --- |
| `return 0, 1;` in `(T, int) zero_first<T>` | `cannot convert 'int' to 'T': a type parameter converts only to and from itself (spec 8.4)` |
| `return x, 1;` in `(int, int) count_of<T>(T x)` | `cannot convert 'T' to 'int': …` |
| `int a, int b = pair<T>(x);` | `cannot convert 'T' to 'int': …` at `a` |
| `c, d = pair<T>(x);` with `long c` | `cannot convert 'T' to 'long': …` at `c` |
| `return count_of<T>(x);` in a `(T, int)` function | `'forward' returns '(T, int)', but 'count_of()' returns '(int, int)' (spec 6.2)` (an existing rule) |
| `T e, int f = pair<T>(x);` and `e, f = pair<T>(x);` | no diagnostic |

---

## Verification

- `make` (clang-tidy gate, ASan/UBSan) and `make test` pass.
- `git diff --shortstat main -- src/` is within the budget.
- `cove emit tests/run/generic_results/main.cove -d /tmp/x`, then `grep -c "first__int__ret {" /tmp/x/*` shows one definition in each of `vec.cove.h`, `vec.c`, `main.c` and `user.c`. The C preprocessor drops the ones in `vec.c` and `main.c`, because those files include `vec.cove.h`, whose definition block defines the guard first. The strict-flag compile in `make test` is the real check.
- `grep -rn "several values yet" src tests docs` prints nothing.

---

## Documentation Impact

- **docs/spec.md**
  - 6.2, first bullet ([line 517](docs/spec.md#L517)): after "method or static" add ", generic or not (8.1, 8.6)".
  - 6.2, last bullet ([line 523](docs/spec.md#L523)): append "Each copy of a generic function returns a struct of its own too (8.5)."
  - 7.4, the results bullet ([line 629](docs/spec.md#L629)): after "…in its `.c` file for a `static` function." insert "A copy of a generic function returns a struct named after the copy, `struct box__first__int__ret` for `first<int>` of module `box` (8.5)."
  - 8.1 ([line 815](docs/spec.md#L815)): replace the bullet with "- It may have a return type list (6.2), as may a function of a generic impl. It cannot have a named variadic parameter (7.6) yet, nor can a function of a generic impl."
  - 8.4 ([line 861](docs/spec.md#L861)): after "…is an error" insert ", also for a value of `return a, b;` and an element or target of a destructuring (6.2, 6.3): with `(T, int) pair<T>(T x)`, `T e, int n = pair<T>(x);` is allowed and `int a, int n = pair<T>(x);` is an error". The next sentence ("Conversions through pointers…") stays.
  - 8.5: a new bullet after **A generic function** ([line 867](docs/spec.md#L867)): "- **Several results:** a copy of a function with a return type list (6.2) returns a struct of its own, named after the copy: in module `box`, the copy of `(T, bool) first<T>(…)` for `int` returns `struct box__first__int__ret { int _0; bool _1; }`, and `pop` of `impl<T> Vec<T>` on a `Vec<int>` returns `struct box__Vec__pop__int__ret`. The struct is defined just before the copy's prototype, and both are skipped where `<copy name>__copy__` is already defined (see **Copies in headers**), so a translation unit defines the struct once."
- **docs/rationale.md**, Multiple return values ([line 263](docs/rationale.md#L263)): append to the **Why.** paragraph: "Generic functions and the functions of generic impls may return several values too, each copy through a struct of its own, so a container's growth path can take and return its buffer and capacity as values, `(T *, size_t) grow<T>(T *data, size_t cap)`, which the C compiler keeps in registers, where a function that takes the container's address makes it keep them in memory."
- **docs/tour.md**, section 8, Methods on generic structs:
  - In the whole-file `// stack.cove` block, after `T pop() { … }` ([line 525](docs/tour.md#L525)), add a blank line and this method (it compiles under `make test`'s `-Werror` and the strict flags):

    ```cove
        /** The top item and true, or a zeroed item and false when the stack is empty. */
        (T, bool) try_pop() {
            if (self.count == 0) {
                T none = {};

                return none, false;
            }

            return self.pop(), true;
        }
    ```

  - In the fragment after it ([line 548](docs/tour.md#L548)), after `Stack<char> c = …;`, add `int top, bool ok = s.try_pop();                            // 9, true`, with the comment aligned as the others are.
  - After that fragment, add the sentence: "A generic function may return several values like any other (section 6), as `try_pop` does."
- **docs/from-c.md**, C-patterns table, after the `qsort` row ([line 159](docs/from-c.md#L159)): `` | A `void *` helper that grows a buffer through the container's address, `vec_grow(&v, sizeof(int))` | `(T *, size_t) grow<T>(T *data, size_t cap)`, called as `v.data, v.cap = grow<int>(v.data, v.cap);` | [Multiple return values](rationale.md#multiple-return-values) | ``
- **README.md**: no change. Its feature list never stated the restriction.
- **CLAUDE.md**
  - Item 4: after "…and `Stmt::destructures` on `a, b = f();`." add "Each value of `return a, b;` and each destructured element and target meets spec 8.4's conversion rule (`check_type_parameter_conversion`)."
  - Item 5: after the sentence starting "`emit_generic_copies` prints the copies found" add "A copy of a function with a return type list returns `struct <copy name>__ret`, defined before its prototype in the same guard: `emit_generic_copies` passes the copy's name to `Instances::Scope`, and `results_struct_type` reads it from `Instances::printed_copy` for a generic function."
  - Known gaps: change "The results struct tag `<C name>__ret` is not part of" to "The results struct tag `<C name>__ret`, or `<copy name>__ret` of a generic's copy, is not part of".
  - Decisions, Multiple return values: after "Return type lists only on functions at file scope and in impls and traits" add ", generic ones included (user decision, 2026-11-22)".
  - Decisions, Generics: before "Type inference, integer parameters…" add "A generic function and the functions of a generic impl may have a return type list, each copy returning `struct <copy name>__ret`, but no named variadic parameter (user decisions, 2026-11-22)."

---

## Potential Challenges

- **A qualified or pointer `T`** prints as `const int _0;` or `typeof(const char *) _0;` in the struct. C accepts both, and the copy's `return (struct …__ret){ v0, v1 }` initializes them. No special case is needed.

---

## Critical Files

- [src/backend/emit_c.cpp](src/backend/emit_c.cpp): `emit_declarations` (the non-generic precedent, line 535) and `emit_generic_copies` (line 633).
- [src/backend/c_printer.cpp](src/backend/c_printer.cpp): `results_struct_type`, `results_struct_definition`, `function_base_text`, `generic_copy_head`.
- [src/backend/c_statements.cpp](src/backend/c_statements.cpp): `results_return_text`, a user of `results_struct_type` inside copy bodies.
- [src/backend/instances.h](src/backend/instances.h) and [src/backend/instances.cpp](src/backend/instances.cpp): `Instances::Scope`.
- [src/sema/check_results.cpp](src/sema/check_results.cpp) and `check_type_parameter_conversion` in [src/sema/check_expr.cpp](src/sema/check_expr.cpp).
- `docs/spec.md` sections 6.2-6.4, 7.4, 8.1, 8.4-8.6.

---

## Non-Goals

- **Named variadic parameters on generics** (spec 7.6): they stay rejected, by the user's decision.
- **A shared struct per copy across modules, or in `cove_types.h`:** each module has its own `static` copies (spec 8.5), so each translation unit defines the struct it uses.
- **Calling a bound's static functions**, with or without return type lists: still "not yet" in spec 8.7.
- **Adding `<copy name>__ret` to the whole-program collision check:** the existing known gap for `<C name>__ret` is extended to cover it.

---

## Addendum: Test Files

### `tests/run/generic_results/vec.cove`

```cove
// vec: a growable vector whose growth path takes and returns values (spec 8.1, 8.6).
import c "stddef.h";
import c "stdlib.h";

struct Vec<T> { T *data; size_t len; size_t cap; }

/** A larger buffer holding `data`'s items and its capacity; the old buffer is freed by realloc. */
(T *, size_t) grow<T>(T *data, size_t cap) {
    size_t next = cap == 0 ? 4 : cap * 2;
    T *more = realloc(data, next * sizeof(T));

    return more, next;
}

/** The first of `n` items and true, or a zeroed value and false when there is none. */
(T, bool) first<T>(const T *items, size_t n) {
    if (n == 0) {
        T none = {};

        return none, false;
    }

    return items[0], true;
}

/** first<T>, forwarded: `return g<T>(…)` in a generic body. */
(T, bool) first_of<T>(const Vec<T> *v) {
    return first<T>(v->data, v->len);
}

impl<T> Vec<T> {
    static (T *, size_t) grown(T *data, size_t cap) {
        return grow<T>(data, cap);
    }

    void push(T x) {
        if (self.len == self.cap) {
            self.data, self.cap = Self::grown(self.data, self.cap);
        }

        self.data[self.len++] = x;
    }

    (T, bool) pop() {
        if (self.len == 0) {
            T none = {};

            return none, false;
        }

        return self.data[--self.len], true;
    }

    /** `u` and the first item: a function's own type parameter beside the impl's. */
    (U, T) paired<U>(U u) {
        T head, _ = first<T>(self.data, self.len);

        return u, head;
    }

    void release() { free(self.data); }
}

/** An exported inline function whose header copy calls first<int>, so the header holds that copy too (spec 8.5). */
inline int head_or(const Vec<int> *v, int fallback) {
    int head, bool found = first<int>(v->data, v->len);

    return found ? head : fallback;
}
```

### `tests/run/generic_results/user.cove`

```cove
// user: a second module with its own copies of first<int> and Vec<int>::pop.
import vec { Vec };

int last_plus_first(Vec<int> *v) {
    int head, bool found = vec::first<int>(v.data, v.len);
    int last, bool popped = v.pop();

    return found && popped ? head + last : -1;
}
```

### `tests/run/generic_results/main.cove`

```cove
// Return type lists on generic functions and on functions of generic impls (spec 8.1, 8.5, 8.6, 8.7).
import vec { Vec };
import user;
import c "stdio.h";
import c "stdlib.h";

struct Vec2 { float x; float y; }

/** Hides the generic impl's pop for Vec<char>, with its signature (spec 8.6). */
impl Vec<char> {
    (char, bool) pop() { return '!', true; }
}

trait Source {
    (int, bool) next();
}

struct Countdown { int at; }

impl Source for Countdown {
    (int, bool) next() {
        self.at--;

        return self.at, self.at > 0;
    }
}

/** Sums a source through a bound's method that returns two values (spec 8.7). */
int drain<T: Source>(T *s) {
    int total = 0;
    int value, bool more = s.next();
    total += value;

    while (more) {
        value, more = s.next();
        total += value;
    }

    return total;
}

int main() {
    Vec<int> v = {};

    for (int i = 1; i <= 5; i++) {
        v.push(i * 10);
    }

    int top, bool ok = v.pop();
    printf("%d %d %d\n", top, ok, (int)v.cap);

    double d, int head = v.paired<double>(2.5);
    printf("%.1f %d\n", d, head);

    int f, bool found = vec::first_of<int>(&v);
    printf("%d %d %d\n", f, found, vec::head_or(&v, -1));
    printf("%d\n", user::last_plus_first(&v));

    Vec<Vec2> points = {};
    points.push((Vec2){ 1, 2 });
    Vec2 p, _ = points.pop();
    Vec2 q, bool any = points.pop();
    printf("%.0f %.0f %d %.0f\n", p.x, p.y, any, q.x);

    int *raw, size_t cap = Vec<int>::grown(nullptr, 0);
    printf("%d\n", (int)cap);
    free(raw);

    Vec<char> c = {};
    char ch, bool got = c.pop();
    printf("%c %d\n", ch, got);

    Countdown down = { 4 };
    printf("%d\n", drain<Countdown>(&down));

    v.release();
    points.release();

    return 0;
}
```

### `tests/run/generic_results/expected.txt`

```text
50 1 8
2.5 10
10 1 10
50
1 2 0 0
4
! 1
6
```

### `tests/diagnostics/generic_results/main.cove`

```cove
// Spec 8.4's conversion rule for the values of `return a, b;` and for destructuring, in a generic body (spec 6.2, 6.3).
(T, int) pair<T>(T x) {
    return x, 1;
}

(T, int) zero_first<T>(T x) {
    return 0, 1;
}

(int, int) count_of<T>(T x) {
    return x, 1;
}

void destructure<T>(T x) {
    int a, int b = pair<T>(x);
    long c = 0;
    int d = 0;
    c, d = pair<T>(x);
    T e, int f = pair<T>(x);
    e, f = pair<T>(x);
    (void)a;
    (void)b;
}

(T, int) forward<T>(T x) {
    return count_of<T>(x);
}

int main() {
    return 0;
}
```

### `tests/diagnostics/generic_results/expected.txt`

```text
main.cove:7:12: error: cannot convert 'int' to 'T': a type parameter converts only to and from itself (spec 8.4)
main.cove:11:12: error: cannot convert 'T' to 'int': a type parameter converts only to and from itself (spec 8.4)
main.cove:15:9: error: cannot convert 'T' to 'int': a type parameter converts only to and from itself (spec 8.4)
main.cove:18:5: error: cannot convert 'T' to 'long': a type parameter converts only to and from itself (spec 8.4)
main.cove:26:12: error: 'forward' returns '(T, int)', but 'count_of()' returns '(int, int)' (spec 6.2)
```

---

## Notes

[^probe]: A scratch copy of `main` with only P3 removed was built and run on 2026-11-22, before and again after the generics-cleanup merge (8e643f7). Generic functions, generic impl methods and static functions, impl functions with their own type parameters, a trait function `(U, U) split<U>(U a)` implemented by a generic trait impl and by a plain impl, `Split::parts(&b)`, bound calls with destructuring declarations and assignments, and a hiding `impl Vec<char> { (char, bool) pop() }` all passed the checker with no change. `TypeTable::substitute` already substitutes return type lists ([src/sema/types.cpp:373](src/sema/types.cpp#L373)), and `same_signature` and trait conformance compare them through `results_match`. The only failures were C compiler errors about the undefined `struct <generic>__ret`. With steps 1-5 applied on 8e643f7, the full suite (311 tests, the two new ones and the tour edit included) passed.

[^per-copy]: The other option was naming the struct after the generic and spelling its element types per copy. That fails because two copies of one generic in the same translation unit would define one tag twice with different members. Naming after the copy follows spec 6.2's "each such function returns a struct of its own", since each copy is its own C function.

[^guard]: The prototype block is skipped exactly when the copy's guard macro is already defined. The guard is defined only by a definition block, and a file always prints a copy's prototype block before its definition block. So a skipped struct was printed by an earlier header in the same translation unit, and a printed struct is the first one there. Copies are `static` in every module, so a struct defined in two translation units never meets the linker.

[^scope-name]: Recomputing the copy name from the substitution, by mapping each of the generic's type parameters through `Instances::type_argument` and calling `copy_c_name`, would also work. But it takes about as many lines, and it repeats the naming that `Instances::copy_name` already did when it registered the copy. Passing `copy.c_name` through `Scope` uses the exact name the copy was registered under, `[[export]]` prefixes included (spec 3.6), and it is saved and restored with the substitution it belongs to.

[^budget]: The prototype of steps 1-5 on 8e643f7 measured 42 insertions and 14 deletions under `src/`, with fewer doc-comment updates than step 5 asks for. The limits leave room for those.

---

## Implementation Notes

- **Budget, measured against the start point 0eab558** (the release LTO plan's tip, which the branch starts from, rather than `main`): `git diff --shortstat 0eab558 -- src/` gives 58 insertions and 20 deletions, and 32 added code lines. Insertions and code lines are within the limits. Deletions pass the limit of 15 by 5, all of them doc-comment lines that steps 3, 4 and 5 ask to reword (`results_struct_type` in `c_printer.h`, two lines of `emit_generic_copies`'s comment, and the three `check_results.cpp` comments). The prototype measured in [^budget] had 14 deletions without those rewordings, so the code itself stays as the prototype had it.
- **Audit round 1 fix:** `printed_copy()`'s declaration had gone in between `substituted`'s doc comment and `substituted`, because step 2 placed it before the function's line rather than its comment. It now sits above that comment. The rule it restores: each declaration in `instances.h` sits directly under its own doc comment. Nothing reads the order, and the move changes no line count.
- **Audit advisories, fixed at convergence (user decision, 2026-11-22), adding no source:** the run test now also covers a trait function with a type parameter of its own and a return type list, implemented for every `Vec<T>` and called both as a method and as `Split::split<double>(&v, …)`, and a pointer `T` (`first<const char *>`, whose struct member prints as `typeof(const char *) _0`). `tests/project/test_generic_results.sh` pins the emitted `<copy name>__ret` names and the struct's place inside the copy's prototype guard, following `test_generic_impls.sh`'s greps. The rationale's **Not chosen** list gains the struct named after the generic. These only add tests and one docs line: no rule changes, and nothing reads them.
- **Advisory left as it is:** an assertion in `results_struct_type` that `printed_copy()` is not empty for a generic function. No path calls it outside a copy's `Scope` (the struct-instance scopes never print function result types), so the guard would be machinery for a case that cannot happen, against the plan's budget.
- **Final-round advisories, fixed without new source machinery:** spec 8.5's **Copies in headers** now says the prototype is guarded too, which the **Several results** bullet refers to; the rationale's register claim says "on common ABIs"; the project test checks that the header's struct sits inside the copy's prototype guard; the diagnostics test adds an element converted from `int` to `T` and an assignment target after `_` (which pins the index alignment of `check_destructuring_assignment`); and a blank line follows `targets.back() = assign->lhs;` per the conventions, making the source 59 insertions. The `results_struct_type` assertion stays out for the reason above.
