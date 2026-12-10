---
depends-on: [std-ordered-map, std-heap-with, std-internal-names, shared-sub-header-visibility, guarded-declaration-visibility]
---

# Three-way `compare` on an `ops::Ord` bound — Implementation Plan

## Overview

A generic body whose `T` is bounded by `ops::Ord` may call the trait's function, `int compare(const Self *other) const`, as it calls any bound's method: `a.compare(&b)` with `T a, b`, `p.compare(q)` with `const T *p, *q`. Today that call is an error, "'compare' of trait 'Ord' is reached through its operator" ([src/sema/check_impl.cpp:490](../src/sema/check_impl.cpp#L490)), because a built-in type satisfies `ops::Ord` through C's operators and has no `compare` function. In each copy the call becomes:

- for a struct, the direct call of its impl's `compare`, as `<` and any bound's method already lower (spec 8.7, 8.8);
- for a built-in type, an enum or an object pointer, `t0 < t1 ? -1 : t0 > t1`, after reading the receiver into `t0` and the argument into `t1`. These two temporaries are declared before the statement, as a vector `==` declares its own.

Then std uses it where a three-way result saves a comparison. `OrderedMap` and `OrderedSet`'s node search, `Head::search` in [lib/std/ordered.cove:80](../lib/std/ordered.cove#L80), stops at an equal key with one `compare`. Today it compares with `<` and tests the key it stops at with a second `<`, so every node a `Str` lookup visits calls `memcmp` once more than it needs to. `heap::Reverse<T>`'s `compare` makes one call of `T`'s where it makes two. Effect on the common cases: integer keys compile to the same search loop as today, with the equality test after the loop folded into the loop's last compare. A `Str` key makes one `memcmp` per key visited in a node, and no extra one for the key the search stops at.[^effect] In a prototype that took about 4% off a `Str` hit, 95 ns where it took 99 to 101: the gap to Rust's `BTreeMap` (86 to 90 ns) narrows by about a third and does not close.[^measured]

**Budget (hard):** in `src/`, at most **30** added code lines and **55** added lines in all, by the formulas in `## Verification`. A prototype of this design came to 25 code lines and 41 lines in all, before the comment updates of step 3. In `lib/std/`, the diff adds at most **1** code line more than it removes, and changes at most **6** lines. The prototype: `ordered.cove` gains one line (the `order` local), `heap.cove` changes one line in place. Tests and documents are outside the budget.

---

## Decisions Made by the User

- 2026-12-08, option (a), "go with (a), write the plan": a generic body with `T: ops::Ord` may call the trait's three-way `compare` for every `T`. No new operator (no `<=>`) and no new trait.
- Standing: accurate developer information; the simplest design within a hard budget, stopping to ask on a big overrun; std's zero-cost rule; a feature change updates the spec, the rationale, the tour and `docs/from-c.md` where they cover it, `docs/std/` and `.agents/ssot/` in the same change; one review round under the review stopping rule; each plan adds or re-measures only its own rows of `docs/performance.md`.

---

## Architecture Decisions

### `compare` is a bound's method; the other operator traits' functions stay behind their operators

The call goes through the existing bound-method path, `Checker::bound_method_call_type` ([src/sema/check_impl.cpp:482](../src/sema/check_impl.cpp#L482)), which already types, records (`Expr::bound_trait`, `Expr::receiver_type`, `Expr::receiver`) and checks constness for any trait's method on a `T`. The precedent is that path itself: `x.show()` on `T: show::Show` lowers to the impl's function in each copy (spec 8.7). Today it stops an operator trait's method with an error before recording anything; after this plan it stops only the methods of `Eq`, `Add`, `Sub`, `Mul` and `Div`.

One predicate in `src/sema/impls.cpp` decides this, `callable_on_bound(trait)`: true for every trait but an operator trait, and true for `ops::Ord`. The checker's error and the editor's completion both ask it.[^why-only-ord]

| In a body with `T a, b` | Bound | Result |
|---|---|---|
| `a.compare(&b)` | `T: ops::Ord` | allowed, type `int` |
| `a.equals(&b)` | `T: ops::Eq` | error: `'equals' of trait 'Eq' is reached through its operator, as in 'a == b' (spec 8.8)` |
| `a.add(&b)` | `T: ops::Add` | error: `'add' of trait 'Add' is reached through its operator, as in 'a + b' (spec 8.8)` |
| `a.compare(&b)` | `T: show::Show` only | error, as today: `'T' has no method 'compare': no bound of type parameter 'T' declares it (spec 8.7)` |

### Ordinary code keeps what it has

Outside a generic, nothing changes. A struct with `impl ops::Ord` already has `p.compare(&q)`, a trait impl's method (spec 3.4). A built-in type has no `compare`: spec 3.8 forbids `std::ops` impls on built-in types, since C defines their operators, and ordinary code that knows the type writes `a < b ? -1 : a > b` itself. `int x; x.compare(&y)` keeps today's error for a method that does not exist.[^ordinary]

### A built-in copy reads each operand once, into temporaries

In a copy whose type satisfies `ops::Ord` as C does, `a.compare(&b)` prints as

```c
((t0 = *(<receiver>)), (t1 = *(<argument>)), t0 < t1 ? -1 : t0 > t1)
```

where `<receiver>` is the receiver as a bound call passes it (`&a`, `p`, or `(int[1]){ f() }` for a value that is not an lvalue, from `receiver_text`), `<argument>` is the argument as written (`&b`), and `t0`, `t1` are the temporaries `cove_n<line>_<col>_0__` and `cove_n<line>_<col>_1__` at the call's `(`. Each operand is evaluated once, as in the struct copy's call, so the lowering has the C23 meaning of a call (spec 7.4): `items[i++].compare(&items[j++])` advances `i` and `j` once each, and a `volatile` operand is read once.[^temporaries] The result is `int`: `-1`, `0` or `1`.

The ternary form, not `(t0 > t1) - (t0 < t1)`, is what clang 20 folds back into a single compare for floating types: in a search loop testing `compare(…) > 0` it gives the same loop as `<`, where the subtraction form keeps two compares and a subtract per step for `double`.[^ternary]

The precedent is a vector `==` (spec 7.11): `Checker::hold_temporary` ([src/sema/check_expr.cpp:994](../src/sema/check_expr.cpp#L994)) records each value it reads more than once in `Expr::temporary_types`, `temporary_declarations` declares them before the statement, and `vector_equality_text` ([src/backend/c_printer.cpp:460](../src/backend/c_printer.cpp#L460)) assigns and reads them inside one comma expression. This plan reuses levels `VALUE_TEMPORARY` (0) and `ADDRESS_TEMPORARY` (1) of the same field for the two operands.

### Every copy declares the two temporaries; only built-in copies use them

The body is checked once, for every `T` (spec 8.4), so the checker cannot know which copies are built-in. It holds the two temporaries on every `compare` call of a bound `T`, each of type `T` without qualifiers (`Expr::receiver_type`). A struct copy declares them `[[maybe_unused]]` and never assigns them; the C compiler drops them. A temporary of a struct type with a `const` member is declared without an initializer and never assigned, which C allows.

### Outside a function body, a bound `compare` is an error

A bound `compare` can be written where no statement exists to declare its temporaries before: in a parameter's array length or a generic struct member's, under `sizeof`. There it is an error, as a vector `==` is outside a function body (spec 7.11), with a message of its own, checked in `bound_method_call_type` before it holds the temporaries:

| Source | Result |
|---|---|
| `int sized<T: ops::Ord>(T a, T b, char (*x)[sizeof(a.compare(&b))])` | `error: 'compare' on 'T' reads both values into temporaries, so it is allowed only in a function body (spec 8.8)` at `compare` |
| `struct S<T: ops::Ord> { char c[sizeof(((const T *)nullptr).compare((const T *)nullptr))]; }` | the same error, `'T'` without its `const` |
| `int c = a.compare(&b);` in the body | allowed |

Without this check, `hold_temporary` would report "this vector operation stores a value in a temporary", which names the wrong construct; the prototype reached it in both cases above.[^outside-body]

### Completion lists what the checker accepts

`cove check --index`'s `bound_methods` ([src/sema/index.cpp:491](../src/sema/index.cpp#L491)) lists, after `.` on a `T`, every method of every bound, so today completion offers `equals`, `add` and `compare`, all three errors. It asks `callable_on_bound` too, so it offers `compare` on `T: ops::Ord` and nothing on `T: ops::Eq` or `ops::Add`.

### std: the node search and `Reverse`, nothing else

`Head::search<S, K>` keeps its linear scan and stops on the first key that is not less, now told by one `compare`:

```cove
int order = 1;    // `*key` against slot i's key by K's ops::Ord, positive past the last slot

// The key is first in a slot.
while (i < self.len && (order = key.compare((const K *)(const void *)&s[i])) > 0) {
    i++;
}

return i, order == 0;
```

`order` starts at 1, so an empty node and a scan past the last slot both give `false` without testing `i < self.len` again. `Reverse<T>`'s `compare` becomes `return other.value.compare(&self.value);`, one call of `T`'s `compare` where it made two through `<`, and the same `-1`, `0` or `1`.

Nothing else switches.[^not-switched]

| std code | Today | After |
|---|---|---|
| `Head::search`, `Str` key, stops at slot 4 equal | 5 `compare` calls through `<`, then 1 more | 5 `compare` calls |
| `Head::search`, `uint64_t` key | loop `cmp; jae`, then `setbe` after a reload | same loop, then `sete` from the loop's flags |
| `Reverse<Str>::compare` | 2 `Str::compare` calls | 1 |
| `sort::less`, `sort::search`, heap steps | unchanged | unchanged |

### Interaction with the run's other plans

This plan comes after plans std-heap-with and std-internal-names and after the compiler plans shared-sub-header-visibility and guarded-declaration-visibility, at the end of the stack.

- std-heap-with makes heap's steps take a three-way comparator and pass `sort::less<T>` from the plain steps. It does not touch `Reverse<T>`, so step 6 changes the same line it finds today. `sort::less` stays `-(int)(*a < *b)`: the steps read only its sign, and one `<` is already one call of a struct's `compare`.
- std-internal-names may rename `Head` to `_Head` (or leave it, since its tables list no `std::ordered` names). Members of an internal type keep their names, so the method is still `search`. Find it by its signature, `inline (size_t, bool) search<S, K: ops::Ord>(const K *key)`, not by its type's name.
- The two compiler plans change `src/sema/c_headers.cpp`, `c_headers.h`, `names.cpp` and `unused_imports.cpp` only. This plan changes none of those.

---

## Public API

Language (spec 8.7, 8.8): in a generic body, with `T: ops::Ord`, `T a, b` and `const T *p, *q`:

```cove
int c = a.compare(&b);    // negative, 0 or positive; -1, 0 or 1 for a built-in type
int d = p.compare(q);
```

Compiler, `src/sema/impls.h`:

```cpp
/**
 * True if a generic body may call the methods of trait `trait` on a type parameter it bounds: any trait's but an
 * operator trait's, whose operators say what its function does, apart from Ord's three-way compare (spec 8.7, 8.8).
 */
bool callable_on_bound(const Symbol &trait);
```

std: no signature changes.

---

## Implementation

`src/sema/check_impl.cpp`, in `bound_method_call_type`: the error's condition becomes `!callable_on_bound(trait)` (the message keeps `row->op`, non-null there). After the static-function check, before `const std::vector<TypeParam> &own = …`:

```cpp
    // Ord's compare holds both values in temporaries in a built-in type's copy, declared before its statement.
    if (row != nullptr && _statement == nullptr) {
        error(member->member.loc, "'compare' on '" + describe_type(_types.without_quals(found.bound_type)) +
                                      "' reads both values into temporaries, so it is allowed only in a function " +
                                      "body (spec 8.8)");

        return _types.unknown();
    }
```

And after the `note_copy_use(…)` line:

```cpp
    // Ord's compare: a copy for a type that satisfies ops::Ord as C does reads both values once (spec 8.8).
    if (row != nullptr) {
        hold_temporary(call, VALUE_TEMPORARY, call->receiver_type);
        hold_temporary(call, ADDRESS_TEMPORARY, call->receiver_type);
    }
```

`src/sema/impls.cpp`, before `satisfies_intrinsically`:

```cpp
bool callable_on_bound(const Symbol &trait) {
    const OperatorTrait *row = find_operator_trait(trait);

    return row == nullptr || row->trait == "Ord";
}
```

`src/backend/c_printer.cpp`: a function before `call_text`, and in `call_text`, right after `callee` is computed:

```cpp
/**
 * `a.compare(&b)` of ops::Ord in a copy for a type that satisfies it as C does (spec 8.8): each value read once into its
 * temporary, then -1, 0 or 1 by C's `<` and `>`.
 */
std::string three_way_text(const Expr *call) {
    std::string a = temporary_name(call, VALUE_TEMPORARY);
    std::string b = temporary_name(call, ADDRESS_TEMPORARY);

    return "((" + a + " = *(" + receiver_text(call) + ")), (" + b + " = *(" + expr_text(call->args.front()) + ")), " +
           a + " < " + b + " ? -1 : " + a + " > " + b + ")";
}
```

```cpp
    // A bound's method with no impl function is Ord's compare on a type that satisfies it as C does (spec 8.8).
    if (expr->bound_trait != nullptr && callee.empty()) {
        return three_way_text(expr);
    }
```

`Instances::bound_callee` returns an empty name only for a type with no impl of the trait. A copy's type satisfies a non-operator bound only through an impl, and after this plan the only operator trait whose method reaches `call_text` is `Ord`. So an empty callee on a bound call means exactly this case.

---

## Ordered Implementation Steps

1. **Check the base.** The worktree is on the stack's tip with the four plans of `depends-on` in. Check: `grep -n "is reached through its operator" src/sema/check_impl.cpp` finds one line; `grep -n 'inline (size_t, bool) search<S, K: ops::Ord>' lib/std/ordered.cove` finds one line; `grep -n 'impl<T: ops::Ord> ops::Ord for Reverse<T>' lib/std/heap.cove` finds one line. Build with `make` (one heavy job at a time: take the shared lock, as the user's guarded-test-runs rule says).

2. **Checker** (`src/sema/impls.h`, `src/sema/impls.cpp`, `src/sema/check_impl.cpp`): add `callable_on_bound` with the doc comment of `## Public API`, and change `bound_method_call_type` as `## Implementation` shows: the changed condition, the statement check, the two `hold_temporary` calls. Check: `make`; `build/debug_checked/cove emit tests/diagnostics/generic_bounds/main.cove` now lacks its `main.cove:34:13` line and nothing else changes.

3. **Comments of the temporaries** (`src/parse/ast.h`, `src/sema/check_expr.cpp`): `VectorTemporary`'s doc becomes "The levels of Expr::temporary_types (spec 7.11, 8.8)"; `VALUE_TEMPORARY`'s trailing comment adds "Ord's compare's receiver on a `T`", `ADDRESS_TEMPORARY`'s adds "its argument's value"; the doc of `Expr::temporary_types` says "a vector operation or a bound's `compare`" (spec 7.11, 8.8); `hold_temporary`'s doc says "a vector operation or a bound's `compare`". Its error message stays as it is (see Architecture Decisions). Check: `grep -n 'compare' src/parse/ast.h` finds the new comments.

4. **Printer** (`src/backend/c_printer.cpp`): add `three_way_text` and its call in `call_text` as `## Implementation` shows. Check: `make`, then `build/debug_checked/cove emit` on a file with `int order<T: ops::Ord>(T a, T b) { return a.compare(&b); }` and `int main(void) { return order<int>(1, 2) + 1; }` prints, in the copy `…__order__int`, `((cove_n…_0__ = *(&a)), (cove_n…_1__ = *(&b)), cove_n…_0__ < cove_n…_1__ ? -1 : cove_n…_0__ > cove_n…_1__)` and the two `[[maybe_unused]] int cove_n…__;` declarations before the `return`.

5. **Index** (`src/sema/index.cpp`): in `bound_methods`, take `trait` as null unless `bound.sym != nullptr && callable_on_bound(*bound.sym)`, so the loop lists nothing for such a bound. Check: `make`.

6. **std** (`lib/std/ordered.cove`, `lib/std/heap.cove`): replace the body of `Head::search` with the snippet in Architecture Decisions; replace `Reverse<T>`'s `compare` body with `return other.value.compare(&self.value);` and its doc comment with "Negative, 0 or positive as this value orders after, with or before `other` by T's `compare`." Update `search`'s doc comment: "The first slot whose key is not less than `*key`, and whether its key equals `*key`: a linear search by K's `compare` that stops there, so a node's keys are compared once each until the first not less. Internal to ordered maps and sets." Check: in `tests/std`, `../../build/debug_checked/cove test --filter ordered_test` and `--filter heap_test` pass, and the same in `--release`.

7. **Tests** (see `## Expected Behaviour`):
    - `tests/run/generic_bounds/box.cove`: append `order<T: ops::Ord>(T a, T b)`, returning `a.compare(&b)`; `order_max<T: ops::Ord>(T a, T b)`, returning `max<T>(a, b).compare(&a)` (a receiver that is not an lvalue); and `order_once<T: ops::Ord>(const T *items, size_t *i, size_t *j)`, returning `items[(*i)++].compare(&items[(*j)++])`, each with a one-line doc comment.
    - `tests/run/generic_bounds/main.cove`: before `return 0;`, print the cases of Expected Behaviour, one `io::printf` per row group; append the printed lines to `expected.txt`.
    - `tests/diagnostics/generic_bounds/main.cove`: line 34, `(void)a.compare(&b);`, stays and now passes; delete its line from `expected.txt`. Append to the file a blank line, then `bool equal_by_method<T: ops::Eq>(T a, T b) { return a.equals(&b); }` (line 88) and `int sized<T: ops::Ord>(T a, T b, char (*x)[sizeof(a.compare(&b))]) { return (int)sizeof(*x); }` (line 89), and append their two lines of `## Expected Behaviour` to the end of `expected.txt`.
    - `tests/project/test_index.sh`, at its end: a project of its own, `ord/`, as the other blocks make one, with `source/order.cove` holding `import std::ops;`, a blank line, `int order<T: ops::Ord + ops::Eq>(T a, T b) {`, `    return a.compare(&b);`, `}`, and `source/main.cove` importing it and calling `order::order<int>(1, 2)` (a module no file imports is not checked, so it has no `dot` lines). From `(cd ord && "$COVE" check --index | tr '\t' '|')`, the member lines of the `dot` at `source/order.cove|4|13` are exactly one, whose first field is `compare`. Before this plan they are `compare` and `equals`.
    Check: `tests/run.sh` filtered to these tests passes (or `make test` in step 9).

8. **Documents** (see `## Documentation Impact`), then `ARCHITECTURE.md`: in stage 4, after "called through `bound_method_call_type` (B4, B6)", add that an operator trait's method other than `Ord`'s `compare` is an error there (`callable_on_bound`) and that a `compare` holds two temporaries (`hold_temporary`); in stage 5, where `Instances::bound_callee` gives "nothing for a built-in type, which keeps C's operator", add "and a bound `compare` prints `three_way_text`, its operands in the call's two temporaries"; in stage 7's `--index` text, if it describes `bound_methods`, that it skips what `callable_on_bound` refuses. Check: `grep -n 'callable_on_bound\|three_way_text' ARCHITECTURE.md` finds both.

9. **Run `make test`** through the guard script. It runs the new tests, std's tests in every build (UBSan, the wider instruction sets, QEMU), the documents' whole-file examples and `mkdocs build --strict`.

10. **Re-measure the ordered rows** with `make PROFILE=release` first: run `bench/compare/run.py` behind the guard with both `cove test` calls filtered to `ordered_test`, as plan std-ordered-map did (filter not committed), and replace the `OrderedMap` rows of both tables in `docs/performance.md` with the new ones. Then set the figures that `docs/performance.md`'s Limits, `docs/std/ordered.md` and `.agents/ssot/ordered-maps.md` quote from them. The prototype predicts about 4% off std's `get Str` time, a ratio against `BTreeMap` near 0.95 rather than 0.88 to 0.94: narrower, likely still short of parity.[^measured] Report the new ratio in Implementation Notes either way; if it is below 1, the Known gaps line stays with the new figures. If any `OrderedMap … 1M` ratio drops by more than its spread, or the `get Str` ratio falls, stop and report the figures.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/impls.h` |
| Modify | `src/sema/impls.cpp` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/sema/check_expr.cpp` (comment) |
| Modify | `src/parse/ast.h` (comments) |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `lib/std/ordered.cove` |
| Modify | `lib/std/heap.cove` |
| Modify | `tests/run/generic_bounds/box.cove`, `main.cove`, `expected.txt` |
| Modify | `tests/diagnostics/generic_bounds/main.cove`, `expected.txt` |
| Modify | `tests/project/test_index.sh` |
| Modify | `docs/spec.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/std/ops.md` |
| Modify | `docs/std/ordered.md` |
| Modify | `docs/std/heap.md` |
| Modify | `docs/performance.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/bounds-and-operator-traits.md` |
| Modify | `.agents/ssot/ordered-maps.md` |

---

## Expected Behaviour

All unit-testable through `make test` (`tests/run`, `tests/diagnostics`, `tests/project`, `tests/std`).

Run test, `tests/run/generic_bounds` (`p` is `{1, 9}` and `q` is `{3, 4}` there; `geo::Point` orders by `x`, then `y`):

| Call | Prints |
|---|---|
| `box::order<int>(3, 5)`, `box::order<int>(5, 3)`, `box::order<int>(4, 4)` | `-1 1 0` |
| `box::order<uint64_t>(UINT64_MAX, 1)`, `box::order<const int>(2, 2)` | `1 0` |
| `box::order<double>(2.5, 2.5)`, `box::order<double>(1.0, 2.0)`, `box::order<double>(__builtin_nan(""), 1.0)` | `0 -1 0` (a NaN is neither less nor greater) |
| `box::order<const char *>(&word[0], &word[1])` with `const char word[] = "ab";` | `-1` |
| `box::order<enum Color>(…)` on two enumerators of an enum the test declares, lower first | `-1` |
| `box::order<geo::Point>(p, q)`, `box::order<geo::Point>(q, p)`, `box::order<geo::Point>(p, p)` | `-1 1 0` |
| `box::order_max<int>(3, 5)`, `box::order_max<geo::Point>(p, q)` | `1 1` |
| `box::order_once<int>(ints, &i, &j)` with `i = 0`, `j = 1`, `ints` = `{1, 2, 3, 4}`, then `i j` | `-1 1 2` |
| `box::order_once<geo::Point>(pts, &i, &j)` with `pts = { q, p }`, `i = 0`, `j = 1`, then `i j` | `1 1 2` |

The generated C of the copies compiles under the strict flags of `tests/run.sh` with no warning, the unused temporaries of the `geo::Point` copies included.

Diagnostics, `tests/diagnostics/generic_bounds`:

| Source | Result |
|---|---|
| line 34, `(void)a.compare(&b);` with `T: ops::Ord + Show + Print` | no diagnostic (was an error) |
| line 88, `return a.equals(&b);` with `T: ops::Eq` | `main.cove:88:55: error: 'equals' of trait 'Eq' is reached through its operator, as in 'a == b' (spec 8.8)` |
| line 89, `a.compare(&b)` in a parameter's array length | `main.cove:89:53: error: 'compare' on 'T' reads both values into temporaries, so it is allowed only in a function body (spec 8.8)` |

Both new lines come last in the output, after `main.cove:85:23`, as the prototype printed them.

Index, `tests/project/test_index.sh`: the members after `a.` in `order<T: ops::Ord + ops::Eq>` are `compare` alone, `int (const T *, const T *)`; `equals` is not offered (the prototype's index listed both before the change and `compare` alone after).

Ordinary code: `int x; (void)x.compare(&y);` keeps `error: 'int' has no method named 'compare' (spec 3.8)`; no test changes for it.

std, `tests/std`: every `ordered_test` and `heap_test` test passes unchanged, in every build `make test` runs; they cover found and not-found keys at every slot position, empty nodes, `Reverse<int>` order and heaps of `Reverse<T>`.

Generated code, checked by hand once at step 6 (manual): in `tests/std`'s release build, the copy of `Head::search` for `uint64_t` keys has one compare and one conditional branch per slot, as before.

---

## Verification

1. `make` (debug_checked, through clang-tidy) and `make PROFILE=release` build.
2. **Size, `src/`:** `git diff <base> -- src | grep '^+' | grep -v '^+++' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` prints at most 30, and `git diff <base> -- src | grep '^+' | grep -v '^+++' | wc -l` at most 55, `<base>` being the commit step 1 started from.
3. **Size, `lib/std`:** the code lines (`grep -v '^\s*$' | grep -v '^\s*//' | grep -v '^\s*/\?\*'` applied to the file) of `lib/std/ordered.cove` grow by at most 1 and those of `lib/std/heap.cove` not at all; `git diff <base> --stat -- lib/std` lists only those two files.
4. `make test` through the guard passes with the tests of step 7.
5. **Generated code:** step 4's `cove emit` output, and step 6's look at the `uint64_t` search copy (`cove test --release --keep` or `cove emit` of a one-line use, then `clang-20 -O2 -S`), as `## Expected Behaviour` says.
6. **Figures:** step 10's rows in `docs/performance.md`; the `OrderedMap get Str, hit` ratio against `BTreeMap` is reported in the plan's Implementation Notes, whether or not it reaches parity.

---

## Documentation Impact

- **`docs/spec.md`**:
    - 8.7, Calling a bound's methods ([line 1490](../docs/spec.md#L1490)): "an operator trait's methods are reached only through their operators (8.8)" becomes "an operator trait's methods are reached only through their operators, except `ops::Ord`'s `compare` (8.8)".
    - 8.8: a paragraph **Three-way compare.** after **Operands.**: with `T: ops::Ord`, `a.compare(&b)` and `p.compare(q)` call `compare` as a bound's method (8.7), type `int`; in a struct's copy, the impl's function; in a copy for a type that satisfies `Ord` as C does, `-1`, `0` or `1`, each operand evaluated once into a temporary declared before the statement, then `t0 < t1 ? -1 : t0 > t1`, so a NaN gives 0 and pointers compare as `<` does; `equals`, `add`, `sub`, `mul` and `div` stay reachable only through their operators. Add rows to the Lowering table: `return a.compare(&b);` → for `int` `return ((t0 = *(&a)), (t1 = *(&b)), t0 < t1 ? -1 : t0 > t1);`, `t0` and `t1` standing for `cove_n<line>_<col>_0__` and `_1__`; for `Point` `return geo__Point__std__ops__Ord__compare(&a, &b);`.
- **`docs/rationale.md`**, Generics ([line 996](../docs/rationale.md#L996)): one sentence after the bound paragraph's "which ordinary code does too": a bounded body may also call `Ord`'s `compare`, a three-way result no operator gives, so a search can stop at an equal key with one call; a built-in copy compares the two values with `<` and `>`. Under **Cost**, one clause: a built-in copy's `compare` is two temporaries the C compiler removes. Under **Not chosen**, two bullets: a `<=>` operator or a separate trait (the user chose the trait's own function, 2026-12-08); calling `equals` and `add` on a `T` (their operators say the same).
- **`docs/tour.md`**, Bounds and operators ([line 675](../docs/tour.md#L675)): after "so `max<int>` keeps C's `<`", one sentence and fragment: with `T: ops::Ord` the body may also call `a.compare(&b)`, negative, zero or positive, which a search uses to stop at an equal key with one comparison.
- **`docs/from-c.md`**: no change; its `qsort` row already maps to `T: ops::Ord`.
- **`docs/std/ops.md`** ([line 56](../docs/std/ops.md#L56)): the bullet becomes "A generic body reaches `Eq`, `Add`, `Sub`, `Mul` and `Div` only through their operators. With `T: ops::Ord` it may also call `a.compare(&b)`: the impl's function for a struct, and `-1`, `0` or `1` from `<` and `>` for a built-in type, each operand read once."
- **`docs/std/ordered.md`**: line 9's "each key type's `<` is inlined into its copy of the search" becomes "each key type's `compare` …"; the cost definition of a *node search* ([line 83](../docs/std/ordered.md#L83)) drops "then once more for equality" and says the search compares with `compare` and stops at the first key not less, equal or greater; How it works ([line 240](../docs/std/ordered.md#L240)) says the same; the last paragraph's identifier figures come from step 10.
- **`docs/std/heap.md`** ([line 110](../docs/std/heap.md#L110)): `Reverse<T>` is ordered "by `T`'s `compare`, reversed", in place of "by `T`'s `<`".
- **`docs/performance.md`**: the `OrderedMap` rows of both tables (step 10), and the Limits bullet on identifier gets ([line 769](../docs/performance.md#L769)) rewritten with the new ratios: the "likely cause" sentence goes, replaced by what remains of the gap, or the bullet goes if parity is met.
- **`.agents/ssot/bounds-and-operator-traits.md`**: in Decisions, "a bounded `T` uses an operator trait only through its operators" becomes "… only through its operators, except `Ord`'s `compare`, callable on a bounded `T` (user decision 2026-12-08: no `<=>`, no new trait), which a built-in copy lowers to `t0 < t1 ? -1 : t0 > t1` over two temporaries"; a Details bullet dated 2026-12-08 with the plan's choices (completion follows `callable_on_bound`; temporaries declared in every copy).
- **`.agents/ssot/ordered-maps.md`**: the plan choice on the node search says it stops at the first key not less by one `compare` (plan generic-ord-compare, 2026-12-08); the Known gaps line on identifier hits gets the new figures, or goes if parity is met.
- `README.md`'s feature list, `docs/std/sort.md` and `.agents/ssot/sorting.md`: no change.

---

## Potential Challenges

- **Temporary names:** both live at the call's `(`, so a `?.` member's temporaries, at its `.`, never share a name with them; two calls on one line differ in column.
- **`receiver_text` for a `Pointer` receiver** prints `p` or `*…p`; `three_way_text` wraps it in `*( … )`, so every receiver kind reads the value once. Step 7's `order_max` covers a `Temporary` receiver.
- **clang-tidy** may want the `bound_methods` condition split over lines; keep it one expression.
- **`warn_unused_result`** already treats a bound call as must-use, so a bare `a.compare(&b);` warns as before for any bound method; `(void)` discards it.
- **std-internal-names' renames** move nothing this plan names but `Head`; step 1 finds the method by its signature.

---

## Critical Files

- [src/sema/check_impl.cpp:482](../src/sema/check_impl.cpp#L482) — `bound_method_call_type`, the precedent path.
- [src/sema/check_expr.cpp:994](../src/sema/check_expr.cpp#L994) — `hold_temporary`, and [src/backend/c_printer.cpp:460](../src/backend/c_printer.cpp#L460) `vector_equality_text`, the temporaries precedent; `temporary_declarations` in the same file.
- [src/backend/c_printer.cpp:280](../src/backend/c_printer.cpp#L280) — `receiver_text`; `call_text` below it.
- [src/backend/instances.cpp:329](../src/backend/instances.cpp#L329) — `Instances::bound_callee`, empty for a type with no impl.
- [src/sema/impls.cpp:218](../src/sema/impls.cpp#L218) — `find_operator_trait`, `satisfies_intrinsically`.
- [src/sema/index.cpp:491](../src/sema/index.cpp#L491) — `bound_methods`.
- [lib/std/ordered.cove:80](../lib/std/ordered.cove#L80), [lib/std/heap.cove:110](../lib/std/heap.cove#L110).
- `docs/spec.md` 8.4, 8.7, 8.8; `.agents/ssot/bounds-and-operator-traits.md`, `impls-on-built-in-and-pointer-types.md`, `ordered-maps.md`.

---

## Non-Goals

- **`compare` on a built-in type in ordinary code.** Spec 3.8 gives built-in types no `std::ops` impls; ordinary code knows its type and writes C's comparisons.
- **`equals`, `add`, `sub`, `mul`, `div` on a `T`.** Their operators already say what they do.
- **`sort::search`, `sort::less`, the heap steps, `Map`.** No gain, or one not shown; see the footnote on what is not switched.
- **Specialising the node search for integer keys** (a SIMD count): needs specialisation, spec 8, as `.agents/ssot/ordered-maps.md` records.
- **New benchmark works.** Step 10 re-measures existing rows only.

---

## Notes

[^effect]: Measured in C with clang 20 at `-O3` (2026-12-08): for `uint64_t`, `int32_t` and `double`, the loop `while (i < len && (c = (k < s[i] ? -1 : k > s[i])) > 0) i++;` compiles to the same instructions as today's `while (i < len && s[i] < k) i++;`, one compare and one branch per slot, and `return c == 0` reads the flags of the loop's last compare, where today's `!(k < s[i])` compares once more. For `Str`, each `compare` is a `memcmp` call: a node search that stops at slot *m* makes *m* + 1 calls where it made *m* + 2, and perf put 46% of the identifier row's cycles in `memcmp` (`plans/implemented/std-ordered-map.md`).

[^outside-body]: A bound `compare` in an unevaluated `sizeof` would need no temporaries in a struct's copy, and none at run time in any copy, but a built-in copy still prints assignments to them, which need declarations. Allowing it there would mean a second lowering for unevaluated operands; the case has no use, so it gets the error that a vector `==` gets in the same place.

[^measured]: Prototype, 2026-12-08, Ryzen 9 7900 under WSL2, a scratch project with `cove test --bench` in the release profile, each compiler three times in turn: `OrderedMap<Str, uint32_t>::get` over 10,000 identifiers made as `bench/compare`'s harness makes them took 98.5 to 101.3 ns with today's search and 94.9 to 96.4 ns with this plan's; `OrderedMap<uint64_t, uint64_t>::get` over 1,000,000 keys took 149 to 163 ns and 152 to 164 ns, within each other's noise. `docs/performance.md` has Rust's `BTreeMap` at 86.2 to 89.9 ns on the same identifiers. So one `memcmp` fewer per node closes about a third of the gap; the rest is not explained by this change.

[^why-only-ord]: `equals` is `==`, and `add`, `sub`, `mul` and `div` are `+`, `-`, `*` and `/`: a body that calls them gains nothing its operator lacks, and a built-in copy would have to convert `+`'s promoted result back to `T`. `compare`'s three-way result is the one thing no operator gives. So one rule, "an operator trait's function is reached through its operator where the operator says the same", leaves `compare` alone callable. The user's decision names only `Ord`.

[^ordinary]: Allowing it would need a `compare` method on every arithmetic, enum and object-pointer type outside generics, which spec 3.8 rules out for `std::ops` and which ordinary code does not need. Inside a copy, `T` is a bound type parameter, and its methods come from its bounds (spec 8.7), as `<` does.

[^temporaries]: `(*(&a) > *(&b)) - (*(&a) < *(&b))` printed directly would evaluate a receiver such as `next()` or `items[i++]` twice, and read a `volatile` operand twice, where the struct copy's call evaluates each once. No C23 expression gives a three-way result of two values without naming each twice, and statement expressions are GNU C. A helper function per type was considered: it needs a mangled name and a copy per type, `_BitInt(N)` and every pointer type included, more machinery than two temporaries.

[^ternary]: In the same C prototype, for `double`, `(k > s) - (k < s)` kept `ucomisd; seta; ucomisd; seta; sub; test` per slot, and `k < s ? -1 : k > s` gave `ucomisd; jbe`, today's loop. For integers both forms gave today's loop. Outside a loop, the ternary form for `uint64_t` is `cmp; seta; sbb`, a compare and two flag reads.

[^not-switched]: `sort::less<T>` returns `-(int)(*a < *b)` and the sort's steps read only its sign; one `<` is already one `compare` call for a struct, so a three-way `less` gains nothing, and plan std-sort-with measured that one gave strings two `memcmp` calls. Heap's steps ask "less?" only. `sort::search` makes log2 *n* compares in its loop, then two at the end; a three-way end saves the second only when the answer is the element the loop stopped at, and needs a second compare and a branch otherwise, which this plan does not measure. `Map` and `Set` compare keys with `ops::Eq`.

---

## Implementation Notes

- **Base.** The branch starts at 14b201b3 with plan std-internal-names in, so `Head::search` is `_Head::search`; step 1 found it by its signature, as the plan says.
- **Run test values.** Expected Behaviour says `p` is `{1, 9}` and `q` is `{3, 4}` in `tests/run/generic_bounds/main.cove`, but the file has `p = { 3, 4 }` and `q = { 1, 9 }`. The calls swap their arguments so that each row prints what the table says: `order<geo::Point>(q, p)`, `(p, q)`, `(p, p)` print `-1 1 0`, `order_max<geo::Point>(q, p)` prints `1`, and `order_once<geo::Point>` runs over `{ p, q }`, printing `1 1 2`. The enum is the test's own `enum Color { RED, BLUE }`, at file scope, since a copy is printed at file scope.
- **Budget.** `src/` adds 29 code lines and 55 in all, at the limits. To get there, `bound_methods`' doc comment changed in place rather than growing to three lines, the two `VectorTemporary` trailing comments stay one line each, `hold_temporary`'s doc keeps its three lines, and the statement check in `bound_method_call_type` has no comment of its own, since its error message says why. `lib/std`: `ordered.cove` gains one code line (`order`), `heap.cove` changes one in place, and only those two files change.
- **Tour.** The sentence and its fragment go after the paragraph on calling a bound's methods (`show_twice`), not after "so `max<int>` keeps C's `<`": that sentence leads into the struct impl example, and calling `compare` is calling a bound's method, which the later paragraph introduces.
- **Generated code (manual check).** In a release-style build (`-O2 -DNDEBUG`) of a function calling `OrderedMap<uint64_t, uint64_t>::get`, the node loop is `cmp (%rdi),%rsi; jbe`, one compare and one conditional branch per slot, and the equality test after it is a `je` on the loop's last compare's flags, as the plan predicted.
- **Figures (step 10).** `make PROFILE=release bench-compare` with both `cove test` calls of `run.py` filtered to `ordered_test` (not committed), on 2026-12-09, Ryzen 9 7900 under WSL2. To compare like with like, the same run was made with `lib/std/ordered.cove` and `heap.cove` as they were at the base: `OrderedMap get Str, hit` took 87.3 to 95.2 ns for std, ratio against `BTreeMap` 0.878 to 0.956. With this plan's search: 81.7 to 88.0 ns in a first run and 82.4 to 85.4 ns in a second, ratio 0.967 to 1.01 in the second, whose rows `docs/performance.md` now holds. So the identifier hit got about 8% faster, more than the prototype's 4%, and the ratio sits within its spread of 1: level, though not clearly at parity, so the Known gaps line stays with the new figures. No `OrderedMap … 1M` ratio fell by more than its spread against the same-day base run. The first run's default-table walk rows read low (std's time ±11%, ratio 1.87 against `btree_map`, where the base run gave 2.34) on a row this change cannot reach, since a walk compares no keys; the second run, made for that reason, gave 2.27, and is the one recorded.
- **Audit round 1 fix: the argument's conversion.** The plan's lowering printed `t1 = *(<argument>)`, so an argument the checker accepts because it converts to `const T *`, such as a `const void *` or `nullptr`, made C that does not compile in a built-in copy, where a struct copy's call converts it. The invariant restored: a bound `compare`'s argument reaches the comparison with the conversion a call to `int compare(const Self *other)` gives it, in every copy. The built-in copy now reads `*(const typeof(<T>) *){ <argument> }`, `<T>` the copy's type argument spelled with its qualifiers (`c_type_spelling` of the substituted `T`, not the temporary, which has none): a compound literal, whose initialization converts as an assignment does, so C still reports what it would report at the struct copy's call, where a cast would silence it; `typeof` puts the `const` on the right level for a pointer `T`. Only `three_way_text` reads it; the spec's Lowering row and its sentence on conversions say the same, and in `tests/run/generic_bounds` `order_void` covers a `const void *` argument for `int` and `geo::Point` and `order<volatile int>` a qualified type argument (round 2 found the first fix's `typeof(t1)` dropped `volatile`). Step 4's expected output gains the compound literal around `&b`. To keep `src/` at 29 code lines and 55 in all with the new `type` line, the out-of-body error names the type parameter by `found.bound_type->param->name.name`, the same `T` that `describe_type` of the unqualified type printed, in two lines rather than three.
