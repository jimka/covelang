# Std Sort With — Implementation Plan

## Overview

`sort::sort_with<T>(data, n, compare)` sorts by a caller's comparator, a pointer to a function `int compare(const T *a, const T *b)` that is negative, 0 or positive as `a` orders before, with or after `b`. `sort::search_with<T, K>(data, n, key, compare)` searches by a comparator between an element and a key of any type, so it also searches by a part of the element, as the compiler port's search of tokens by offset needs ([src/sema/resolve.cpp:1499](../src/sema/resolve.cpp#L1499)). Both live in [lib/std/sort.cove](../lib/std/sort.cove), which today orders by `ops::Ord` only ([.agents/ssot/sorting.md](../.agents/ssot/sorting.md)).

A comparator reached through a pointer is inlined only while it is the only function the copy of the sort in that module is given: a second order of the same type in the same module made every comparison an indirect call, 1.25 to 3.9 times as slow as `sort` (Addendum). The plan closes that with one small language addition: a parameter of a generic function whose type is a pointer to a function may be written `inline`, and each function a call passes there gets its own copy of the generic. The C compiler then sees one comparator per copy and inlines it, as C++ does for a lambda and Rust for a closure. With it, `sort` becomes `sort_with` over a comparator built from `ops::Ord`, so the module keeps one set of steps.

**Budget:** at most **120** added lines of code in `src/` and `lib/std/sort.cove` at most **250** lines, both by the formulas in `## Verification` (the prototype of `sort.cove` has 238, from 220 now). With comments and blank lines about 170 in `src/` and 390 in `sort.cove`. Tests, the comparison harness and documents are outside it.

---

## Decisions Made by the User (2026-12-06)

The user answered this plan's questions on 2026-12-06 ("go with the recommendations"); where a section below still asks, this section decides.

- The `inline` keyword on a generic function's function-pointer parameter is approved, spelled as the keyword, without waiting for the `fn R(P)` pointer syntax.
- **Benchmark figures:** each plan adds only its own rows to `docs/performance.md` and checks the figures it quotes against them; one full refresh of `docs/performance.md` runs at the end of the implementation stack, so no plan pastes a whole run.
- **Zig rows:** plan bench-compare-zig lands first; a plan that adds a `bench/compare` work also adds the Zig row where Zig's standard library has a counterpart, the fastest one by that plan's rule.

## Architecture Decisions

### A copy for each function an `inline` parameter receives

A parameter of a generic function whose type is a pointer to a function may carry the keyword `inline`. A call whose argument there names a function calls a copy of its own for that function. The copy's body is the generic's, unchanged: it still calls through the parameter. Every call of that copy passes the same function, so clang's interprocedural constant propagation replaces the parameter with the function and inlines it.[^why-copies]

This extends the way copies are already made (spec 8.5): `Instances::copy_name` ([src/backend/instances.cpp:199](../src/backend/instances.cpp#L199)) keys a copy by its generic and its type arguments, and the key gains the functions. The parameter mark follows `[[exact]]`, the one existing mark on a parameter, which is stored on `Param`, read at each call by parameter index and checked for placement in `Checker::check_derived_exprs` ([src/sema/check.cpp:205](../src/sema/check.cpp#L205)).[^precedent]

`inline` is a hint here as on a function (spec 7.5): Cove makes the copies and the C compiler inlines.[^keyword]

### What names a function, and the copy it calls

An argument names a function when, after parentheses and one unary `&` are stripped, it is a name of a Cove function, a copy of a generic function (`less<T>`), or a C function; or, inside a copy, an `inline` parameter whose argument named one. The copy's C name is the usual one (spec 8.5) followed, for each `inline` parameter in order, by `__fn__` and the C name of the function, or by `__fn__` alone where the argument names none. A copy whose `inline` parameters all name none keeps its usual name: any other argument, such as a variable, calls the shared copy, which is still correct, only not specialised.[^fallback]

The call-to-copy table, in module `main`, with `sort_with<T>(T *data, size_t n, inline int (*compare)(const T *, const T *))` in `std::sort`:

| Call | Copy called |
|---|---|
| `sort::sort_with<int>(a, n, by_age)` | `std__sort__sort_with__int__fn__main__by_age` |
| `sort::sort_with<int>(a, n, &by_name)` | `std__sort__sort_with__int__fn__main__by_name` |
| `sort::sort_with<int>(a, n, pick)`, `pick` a variable | `std__sort__sort_with__int` |
| `quicksort<T>(data, n, nullptr, limit, compare)` in the copy for `by_age` | `std__sort__quicksort__int__fn__main__by_age` |
| `sort_with<T>(data, n, less<T>)` in the copy of `sort<int>` | `std__sort__sort_with__int__fn__std__sort__less__int` |

### Where `inline` may stand

`inline` goes among a parameter's specifiers, of a parameter whose type is a pointer to a function, of a generic function defined at file scope or in an impl (generic or not, the function having type parameters of its own or of its impl). Anywhere else it is an error: a parameter of another type, of a function that is not generic, of a trait's function or of a trait impl's function, of a function pointer, a typedef or a block-scope declaration.[^trait] `[[inline]]` before a parameter's type, today ignored, becomes an error that names `inline`.

| Source | Result |
|---|---|
| `void sort_with<T>(T *d, size_t n, inline int (*compare)(const T *, const T *))` | accepted |
| `int apply<T>(T x, inline int f)` | error: not a pointer to a function |
| `int apply(int x, inline int (*f)(int))` | error: `apply` is not generic, so it has no copies |
| `void each<T>(T *d, size_t n, int (*f)(inline int (*g)(int)))` | error: a parameter of a function pointer |
| `int apply<T>(T x, [[inline]] int (*f)(T))` | error: write `inline` |

### The comparator is three-way: `int (*)(const T *, const T *)`

`compare(a, b)` is negative, 0 or positive, as `ops::Ord`'s `compare`, `qsort`'s comparator and Rust's `sort_unstable_by` are. The sort reads only whether it is negative; `search_with` also reads 0. Elements are passed by `const` pointer, so a large record is not copied.[^three-way]

### One set of steps: `sort` is `sort_with` over `less<T>`

The steps of the sort lose their `ops::Ord` bound and take `inline int (*compare)(const T *, const T *)` as their last parameter, and every `x < y` in them becomes `compare(&x, &y) < 0`. `sort<T: ops::Ord>(data, n)` calls `sort_with<T>(data, n, less<T>)`, where `less<T: ops::Ord>` returns `-(int)(*a < *b)`: -1 when `*a < *b`, else 0. Every step reads a comparator only by whether it is negative, which is all `less` promises. Measured, the copies of `sort` built this way are the same machine code as today's for `int`, `Str` and a 32-byte record.[^less]

### `search` keeps its body; `search_with` searches by a key of any type

`search<T: ops::Ord>` stays as it is. `search_with<T, K>(const T *data, size_t n, K key, inline int (*compare)(const T *, const K *))` is `search`'s branchless loop with `compare(&data[i], &key) < 0` in place of `<`, and `found` is `compare(&data[base], &key) == 0`. With `K` the element type it is a search by any order; with `K` a field's type, it searches by that field, which covers a projected key.[^search]

### `heapsort` and `small_sort` take the comparator

`heapsort<T>(data, n, compare)` and `small_sort<T>(data, n, compare)` stay exported and documented, with the comparator as their last parameter. A caller with an `ops::Ord` type passes `sort::less<T>`. Only `tests/std` calls them.

### C's declarator syntax now, `fn R(P)` later

`sort_with` spells its parameter as C does, `inline int (*compare)(const T *, const T *)`, which Cove accepts today (spec 7.1). The chosen `fn R(P)` form has no plan; when it lands, `inline fn int(const T *, const T *) compare` is the same type, so the API, the C names and callers do not change. `sort_with` does not wait for it.[^fn-syntax]

---

## Public API

Language (spec 8.1, 8.5):

```cove
// A parameter of a generic function, of a pointer-to-function type, marked inline:
void sort_with<T>(T *data, size_t n, inline int (*compare)(const T *, const T *));
```

`std::sort`, new:

```cove
void sort_with<T>(T *data, size_t n, inline int (*compare)(const T *, const T *));
(size_t, bool) search_with<T, K>(const T *data, size_t n, K key, inline int (*compare)(const T *, const K *));
inline int less<T: ops::Ord>(const T *a, const T *b);    // a step: -1 when *a < *b, else 0
```

Changed (unchanged meaning, now through `sort_with`):

```cove
void sort<T: ops::Ord>(T *data, size_t n);              // sort_with<T>(data, n, less<T>)
void heapsort<T>(T *data, size_t n, inline int (*compare)(const T *, const T *));
void small_sort<T>(T *data, size_t n, inline int (*compare)(const T *, const T *));
```

Unchanged: `search<T: ops::Ord>`, `swap<T>`, `SMALL_SORT`, `SMALL_SORT_STACK`, `PSEUDO_MEDIAN`. The other steps (`quicksort`, `pseudo_median`, `median3`, `partition`, `insertion_sort`, `presort`, `network13`, `network9`, `swap_if_less`, `merge_halves`) drop `: ops::Ord` and take `inline int (*compare)(const T *, const T *)` last.

---

## Internal Structure

**Backend data.** `FunctionCopy` ([src/backend/instances.h:32](../src/backend/instances.h#L32)) gains two fields:

```cpp
/** Per parameter of the copied function: the C name of the function its argument names, for an `inline` one. */
std::vector<std::string> functions;
/** The copy's name without `__fn__` parts or the always-inline suffix: the name a mock's hook goes by (spec 7.9). */
std::string ordinary;
```

`_function_keys` becomes `std::set<std::tuple<const Symbol *, std::vector<const SemType *>, std::vector<std::string>, bool>>`.

**Finding the functions of a call.** A new public `Instances::called_functions(const Decl &callee, const std::vector<Expr *> &args, size_t skipped)` returns one string per parameter of `callee`: empty unless the parameter is `inline` and its argument names a function. Argument `i` matches parameter `i + skipped`, as `exact_parameter(declaration, i + skipped)` matches them in [src/sema/check_expr.cpp:297](../src/sema/check_expr.cpp#L297). A private `function_named(const Expr *arg)` strips parentheses and one unary `&`, then answers from the name:

```cpp
// name.local.param set: the function bound to that parameter in the copy being printed, if any (_bound)
// name.sym a Function: name_text(name, false) when it has type arguments, else sym->c_name
// name.c_decl a C function: its name
// anything else: ""
```

**Naming and binding.** `copy_name(generic, args, inline_call, functions)` builds `copy_c_name(generic, args)`, then, if any entry for an `inline` parameter of `generic`'s definition is non-empty, appends `"__fn__" + entry` for each `inline` parameter in order, then the always-inline suffix. A new `Scope(Instances &, Substitution, const FunctionCopy &copy)` constructor sets the printed copy's name, `ordinary`, and `_bound`, a `std::vector<std::pair<const Param *, std::string>>` pairing each parameter of `copy.generic->definition` with its entry of `copy.functions`; the destructor restores all three. The body prints as it does today; nothing replaces the parameter.

---

## Ordered Implementation Steps

1. **Parse `inline` on a parameter.** In [src/parse/ast.h:263](../src/parse/ast.h#L263), give `Param` a field `bool is_inline = false;` with a doc comment ("`inline` among its specifiers: a copy for each function its argument names (spec 8.1)"). In [src/parse/parse_decl.cpp:882](../src/parse/parse_decl.cpp#L882), let `DeclContext::Param` keep `spec.is_inline` (storage classes stay rejected; `Member` and `TypeName` still reject both). In `parse_parameter_list`, after `param.attrs = spec.attrs;` ([line 1380](../src/parse/parse_decl.cpp#L1380)), set `param.is_inline = spec.is_inline;`. In [src/parse/parser.cpp:991](../src/parse/parser.cpp#L991), beside `[[exact]]`'s placement check, report `[[inline]]` at `AttributePlace::Parameter` with `error` (not `fatal`): `'[[inline]]' forces the calls of a statement; write 'inline' among a parameter's specifiers to give each function it receives a copy of the generic (spec 8.1)`. Check: `grep -n 'is_inline' src/parse/ast.h` shows the new field.

2. **Check where `inline` stands.** In [src/sema/check.cpp:211](../src/sema/check.cpp#L211), where each `Param` of a function layer is visited for `[[exact]]`, report `param.is_inline` with `error` unless `own` is true, the declaration's symbol is generic (`decl->sym->is_generic()`), its function is not in a trait or a trait impl, and the parameter's type, through typedefs, is a pointer to a function. `check_derived_exprs` does not see the declaration, so pass what it needs from the call at [line 135](../src/sema/check.cpp#L135) (one `bool`, "the declaration may have `inline` parameters", computed there). Two messages:
    - wrong type: `'inline' marks a parameter whose type is a pointer to a function, so that each function passed gets its own copy (spec 8.1)`;
    - wrong place: `'inline' marks a parameter of a generic function defined at file scope or in an impl, whose copies it splits; a function that is not generic, a trait's or a trait impl's function, a function pointer, a typedef or a block-scope declaration takes none (spec 8.1)`.

    Trait declarations go through the same group check; follow how `[[exact]]` tells them apart. Check: the diagnostics test of step 7 prints both messages.

3. **Key and name copies by function.** In [src/backend/instances.h](../src/backend/instances.h) and [instances.cpp](../src/backend/instances.cpp): add `FunctionCopy::functions` and `ordinary` (Internal Structure); widen `_function_keys`; add `called_functions`, `function_named`, `_bound` and the `Scope` constructor; give `name_text` and `method_copy_name` a trailing `const std::vector<std::string> &functions = {}` that they pass to `copy_name`; build the `__fn__` suffix in `copy_name`, between `copy_c_name` and `ALWAYS_INLINE_SUFFIX`, and store `ordinary` (the name before both). In the hider branch of `copy_name`, pass `functions` on to the generic hider; the suffix is built from the copied function's own `inline` parameters, so a hider that marks none simply gets no suffix. When every entry of `functions` is empty, the name and key are exactly today's. Extend the mock line `if (always && mocks.functions.contains(&generic))` to `(always || suffixed)`, so a mocked generic's suffixed copy has its ordinary copy, and so its hook, declared. Check: `grep -n '__fn__' src/backend/instances.cpp` shows one place that builds the suffix.

4. **Pass the functions at calls and bind them in copies.** In `call_text` ([src/backend/c_printer.cpp:397](../src/backend/c_printer.cpp#L397)): for a callee that is a generic function or a generic method whose definition has an `inline` parameter, compute `called_functions` from `expr->args` and route the callee through `name_text(strip_parens(expr->lhs)->name, false, inline_call, functions)`, or `method_copy_name(…, inline_call, functions)`, instead of `expr_text(expr->lhs)`. In [src/backend/emit_c.cpp:836](../src/backend/emit_c.cpp#L836) and [line 1055](../src/backend/emit_c.cpp#L1055), construct the `Scope` from the `FunctionCopy`. In [src/backend/mocks.cpp:23](../src/backend/mocks.cpp#L23), `ordinary_copy_name` returns the printed copy's `ordinary` for a generic, replacing its suffix stripping. Check: `cove emit` of step 7's program shows copies named as the call-to-copy table names them.

5. **Rebuild `std::sort` on the comparator.** In [lib/std/sort.cove](../lib/std/sort.cove):
    - Give every step from `heapsort` ([line 88](../lib/std/sort.cove#L88)) to `merge_halves` ([line 311](../lib/std/sort.cove#L311)), except `swap`, the bound-free signature with `inline int (*compare)(const T *, const T *)` last; each call of a step passes `compare`; replace each comparison by the comparator (`data[1] < data[0]` becomes `compare(&data[1], &data[0]) < 0`, `!(p < *right)` becomes `!(compare(&p, right) < 0)`, and so on for all 18 comparisons).
    - Move today's body of `sort` ([line 24](../lib/std/sort.cove#L24)) into `sort_with<T>`, with its comparisons rewritten the same way, and make `sort<T: ops::Ord>` one line, `sort_with<T>(data, n, less<T>);`.
    - Add `search_with<T, K>` after `search` (body in Implementation) and `less<T: ops::Ord>` at the head of the steps, after the comment at [line 135](../lib/std/sort.cove#L135), which gains a sentence: the steps read a comparator only by whether it is negative.
    - Update the module comment at the top: by `ops::Ord` or by a comparator, each copy getting one comparator.
    - Wrap lines to 120 columns.

    Check: the size formula prints at most 250, and `grep -c 'ops::Ord' lib/std/sort.cove` counts only `import`, `sort`, `search` and `less` lines.

6. **std's tests.** In [tests/std/source/sort_test.cove](../tests/std/source/sort_test.cove): pass `sort::less<int>` (or `<Chaos>`, `<uint8_t>`) to every direct call of a step (`small_sort`, `network9`, `network13`, `quicksort`, `heapsort`); add the tests of `## Expected Behaviour` marked for `tests/std`; add `[[bench]] void sorts_100000_ints_with()`, `sort::sort_with<int>` by a descending comparator against `qsort` by the same order, beside `sorts_100000_ints`. Check: `cove test --filter sort_test` in `tests/std` passes.

7. **Compiler tests.**
    - `tests/run/inline_parameters/main.cove` and `expected.txt`: a generic `apply<T>(T x, inline int (*f)(T))` that calls a second generic `twice_apply<T>` passing `f` on, used with two functions, with `&f`, with a variable pointer and with a copy of a generic function (`negate<int>`); it prints each result.
    - `tests/diagnostics/inline_parameters/main.cove` and `expected.txt`: each error row of the placement table in Architecture Decisions, a trait function with an `inline` parameter, and a block-scope declaration with one.
    - In [tests/project/test_generics.sh](../tests/project/test_generics.sh): a module `util` with `apply` and `twice_apply`, a `main` calling `apply<int>` with `twice` and with `thrice`: `build/debug/c/main.c` defines `util__apply__int__fn__main__twice`, `util__apply__int__fn__main__thrice`, `util__twice_apply__int__fn__main__twice` once each, and `util__apply__int` only when a variable is passed.
    - In [tests/project/test_mocks.sh](../tests/project/test_mocks.sh): `test::mock(util::apply<int>, fake)` replaces a call that passes a function, so a mock still covers every copy of the generic.

    Check: `bash -e tests/project/test_generics.sh` and `test_mocks.sh` in fresh copies of the fixture with `$COVE` set; `cove run tests/run/inline_parameters/main.cove` prints `expected.txt`; `cove emit` of the diagnostics test prints its `expected.txt` lines.

8. **Comparison harness.** In [bench/compare/source/sort_test.cove](../bench/compare/source/sort_test.cove), `cxx/compare.cpp` and `rust/src/lib.rs`: a work `sort::sort_with 100000 ints` by a descending comparator against `qsort` with a descending comparator, `std::sort` with the lambda `[](int a, int b) { return a > b; }`, and `sort_unstable_by(|a, b| b.cmp(a))`, with a test that all four give the same order. Regenerate [docs/performance.md](../docs/performance.md) with `make bench-compare`, behind the shared lock. Check: the page has the four new rows.

9. **Documents and decisions** (`## Documentation Impact`), in the same change. Check: every `cove` fence in the changed documents compiles under `make test`'s document check.

---

## Implementation

`sort_with` (today's `sort` body, comparisons rewritten) and `search_with`:

```cove
/**
 * Sorts the `n` elements at `data` ascending by `compare`, which is negative when its first element orders before its
 * second; `sort`'s rules otherwise. Each function `compare` names gets its own copy, so the C compiler can inline it.
 */
void sort_with<T>(T *data, size_t n, inline int (*compare)(const T *, const T *)) {
    if (n < 2) {
        return;
    }

    bool descending = compare(&data[1], &data[0]) < 0;
    // … the run check, the reversal and the depth limit as today, then:
    quicksort<T>(data, n, nullptr, limit, compare);
}

(size_t, bool) search_with<T, K>(const T *data, size_t n, K key, inline int (*compare)(const T *, const K *)) {
    if (n == 0) {
        return 0, false;
    }

    size_t base = 0;

    for (size_t len = n; len > 1; len -= len / 2) {
        size_t half = len / 2;
        base = __builtin_unpredictable(compare(&data[base + half], &key) < 0) ? base + half : base;
    }

    base += compare(&data[base], &key) < 0;

    return base, base < n && compare(&data[base], &key) == 0;
}

/** -1 when `*a < *b`, else 0: the comparator `sort` passes to `sort_with`; not one for `search_with`. */
inline int less<T: ops::Ord>(const T *a, const T *b) {
    return -(int)(*a < *b);
}
```

The whole prototype module, with `inline` on the parameters, is `/tmp/claude-1000/s/900594461387/scratchpad/plan-std-sort-with-work/intended_sort.cove`; a scratch directory can be cleared, so the bodies above are the ones that matter.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/backend/instances.h` |
| Modify | `src/backend/instances.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `src/backend/mocks.cpp` |
| Modify | `lib/std/sort.cove` |
| Modify | `tests/std/source/sort_test.cove` |
| Create | `tests/run/inline_parameters/main.cove`, `tests/run/inline_parameters/expected.txt` |
| Create | `tests/diagnostics/inline_parameters/main.cove`, `tests/diagnostics/inline_parameters/expected.txt` |
| Modify | `tests/project/test_generics.sh` |
| Modify | `tests/project/test_mocks.sh` |
| Modify | `bench/compare/source/sort_test.cove`, `bench/compare/cxx/compare.cpp`, `bench/compare/rust/src/lib.rs` |
| Modify | `docs/performance.md` (regenerated) |
| Modify | `docs/spec.md`, `docs/tour.md`, `docs/rationale.md`, `docs/from-c.md`, `docs/std/sort.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/sorting.md`, `.agents/ssot/generics.md`, `.agents/ssot/inlining.md` |
| Modify | `ROADMAP.md` |

---

## Expected Behaviour

`tests/std` (unit-testable, `cove test` in debug and release):

- `sort_with` by a descending comparator gives `qsort`'s order by the same comparator for every `Pattern`, at every length up to `SHORT_MAX` and at `LARGE`.
- One test module sorts `Pair`s by key with one comparator and by value with another: both orders come out right. This is the case that shared a copy before (Addendum).
- `sort_with<int>(nullptr, 0, f)` and a one-element array do nothing and call `f` never (a comparator that fails the test when called).
- `sort` keeps every result its tests check today, through `sort_with`.
- An order that is not total, a function comparator returning `next() % 3 - 1`, through `sort_with` only rearranges (`check_chaos`'s check).
- `search_with<Pair, int>` over `Pair`s sorted by key, comparing an element's key with an `int`:

    | Keys | Key | Result |
    |---|---|---|
    | 1, 3, 3, 5 | 3 | `(1, true)`: the first of the equal keys |
    | 1, 3, 3, 5 | 4 | `(3, false)` |
    | 1, 3, 3, 5 | 9 | `(4, false)`: `n`, nothing read past the end |
    | none | 3 | `(0, false)` |

- `heapsort` and `small_sort` with `sort::less<int>` give `qsort`'s order, as their tests check today.

Compiler (`tests/run`, `tests/diagnostics`, `tests/project`):

- The calls of the call-to-copy table call the copies it names; a copy's inner calls that pass its `inline` parameter call the inner generic's copy for the same function.
- A variable passed to an `inline` parameter calls the copy without a suffix, and the program's results do not change.
- Each error row of the placement table prints its message at the `inline` (or `[[inline]]`) token; the build fails, never by a signal.
- `test::mock` of a generic replaces the calls that reach its suffixed copies.
- Manual: in a release build of `tests/std`, `objdump -d` of the test executable shows no indirect call (`call *`) in any `std__sort__…__fn__…` copy for `int`.

---

## Verification

- `make test` through the guard, never directly.
- **Size, `src/`:** `git diff main -- src | grep '^+' | grep -v '^+++' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` prints at most 120.
- **Size, `sort.cove`:** `grep -v '^\s*$' lib/std/sort.cove | grep -v '^\s*//' | grep -v '^\s*/\?\*' | wc -l` prints at most 250 (220 before).
- `tests/project/test_vscode.sh` passes: `sort_with`, `search_with` and `less` have doc comments.
- `cove test --bench --filter sort_test` in `tests/std`, alone behind `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock`: `sorts_100000_ints` within 3% of its time before the change (870 to 900 µs on the Ryzen 9 7900), and `sorts_100000_ints_with` within 3% of it.
- The manual `objdump` check of `## Expected Behaviour`.
- `make bench-compare` writes the four `sort::sort_with` rows, std within 3% of Rust's `sort_unstable_by` and ahead of `std::sort` and `qsort`.

---

## Documentation Impact

- **`docs/spec.md`.** 8.1: a bullet giving the rule of `inline` parameters with the placement table's cases. 8.5: a bullet **Inline parameters** with the naming rule and the call-to-copy table of Architecture Decisions; the copy's body is the generic's, and an argument that names no function calls the shared copy. 7.5: one sentence linking 8.1 for `inline` on a parameter, and that `[[inline]]` before a parameter is an error. The 8.5 sentence "The address of a copy … can therefore differ between modules" also covers copies for different functions.
- **`docs/rationale.md`.** In Generics: a paragraph on `inline` parameters (what, Cove beside its generated C, why, cost, not chosen), with this plan's figures for a shared copy. In The standard library: `sort_with` and `search_with` beside the `std::sort` sentence, quoting the regenerated performance page's rows.
- **`docs/tour.md`.** Section 8: `box.cove`'s `max` takes `inline bool (*less)(T, T)`, with one sentence after the example; the Sorting bullet (line 480) names `sort_with` and `search_with`.
- **`docs/from-c.md`.** The `qsort` row (line 194) adds `sort::sort_with<int>(a, n, by_age)`; the callback row (line 220) mentions `inline` parameters.
- **`docs/std/sort.md`.** The intro names `sort_with` and `search_with`; a fragment sorts `Person`s by age with `sort_with` and searches them by age with `search_with<Person, int>`; the cost table gains both rows and the comparator parameter of `heapsort` and `small_sort`; bullets: the comparator's contract (negative, 0, positive; write `(a > b) - (a < b)`, not `a - b`, which overflows), each function passed getting its own copy and a variable getting the shared one, and that the comparator inlines where its body is visible (its module, an exported `inline` function, or LTO). The `ByName` composition fragment goes, since `sort_with` replaces it. `less` joins the list of steps.
- **`README.md`.** No change: its feature list names generic functions, not their parameters.
- **`ARCHITECTURE.md`.** Item 4: the placement check of `inline` parameters. Item 5: copies keyed by type arguments and by the functions their `inline` parameters receive, `called_functions`, the `__fn__` suffix and `_bound`.
- **`.agents/ssot/sorting.md`.** Plan choices: `sort_with`, `search_with`, the three-way comparator, `less`, `sort` through `sort_with`, `heapsort` and `small_sort` taking the comparator, each figure naming this plan's measurements (2026-12-06, Ryzen 9 7900), as every std figure names its source. The first known gap (a custom order needs `impl ops::Ord`) goes.
- **`.agents/ssot/generics.md`.** The `inline` parameter: a decision if the user approves it, else a plan choice (report question 1); known gaps: a hiding function's own `inline` marks decide its suffix, and the names file gives every copy of a generic the same Cove name.
- **`.agents/ssot/inlining.md`.** One line: `inline` on a parameter splits copies (generics.md); `[[inline]]` before a parameter is now an error, and the known gap's list of places where `[[inline]]` is ignored loses "a parameter" where it stands first.
- **`ROADMAP.md`.** Completing tier 1: `sort_with` done with this plan's path.

---

## Potential Challenges

- **IPSCCP depends on every call passing the same function.** A copy whose address is taken (`&sort_with<int>`) is the unsuffixed one, so suffixed copies are only ever called; keep it that way.
- **`name_text` registers copies.** `function_named` calls it for a generic function argument; that registration is wanted, since the call passes the copy's address and the copy must be printed.
- **Long C names.** Suffixes repeat a type's form (`…merge_halves__std__string__Str__fn__std__sort__less__std__string__Str`); clang and the linker take them, and `PrintedNames::claim` still reports a clash.
- **Benchmark noise on `Str`.** In the prototype harness `Str` timings moved 5% between runs of identical machine code; judge `sort` by the `int` benchmarks and by comparing machine code, as the Addendum does.

---

## Critical Files

- [src/backend/instances.cpp](../src/backend/instances.cpp) and [instances.h](../src/backend/instances.h): `copy_name`, `Scope`, the copy key; the precedent this plan extends.
- [src/sema/check.cpp:205](../src/sema/check.cpp#L205) and [src/sema/check_expr.cpp:297](../src/sema/check_expr.cpp#L297): `[[exact]]`'s placement check and its parameter indexing.
- [src/backend/c_printer.cpp:397](../src/backend/c_printer.cpp#L397): `call_text`, where the callee's copy is named.
- [src/backend/mocks.cpp:23](../src/backend/mocks.cpp#L23): `ordinary_copy_name`.
- [lib/std/sort.cove](../lib/std/sort.cove), [tests/std/source/sort_test.cove](../tests/std/source/sort_test.cove), [docs/std/sort.md](../docs/std/sort.md).
- [docs/spec.md](../docs/spec.md) sections 7.5, 8.1, 8.5.
- [plans/implemented/std-sort-speed.md](implemented/std-sort-speed.md): the sort's last measured state and its harness.

---

## Non-Goals

- **A stable sort.** Plan `std-stable-sort` adds it and reuses this comparator form: `inline int (*compare)(const T *, const T *)` and a `_with` name.
- **Sorting a slice.** Plan `std-slices` may propose that `sort` take a `Slice<T>`; this plan keeps pointer and length.
- **Hiding `sort`'s steps from the public namespace.** A separate item of Completing tier 1 (ROADMAP.md).
- **`fn R(P)` syntax.** Its own plan; `sort_with` needs no change for it.
- **`inline` parameters on trait functions.** A trait's call through a bound would need the binding in `bound_callee` and a conformance rule; nothing asks for it yet, so it is an error.
- **Distinct names in the names file for suffixed copies.** Profiles show every copy of `quicksort<T>` as `std::sort::quicksort<T>`, which is true of each; a known gap in generics.md.

---

## Addendum: Measurements

**How.** Ryzen 9 7900 (Zen 4), WSL2, 2026-12-06. Cove from main (3ed15251), its release build; the bench project's release test profile: `-O2`, LTO, clang 20. Rust 1.97.1, `opt-level = 3`, `codegen-units = 1`, `panic = "abort"`; C++ `clang++-20 -O2` with libstdc++ 13; both as static libraries in the same executable. `std::bench`'s `compare`, each line the median of 21 samples of at least 10 ms, the contender interleaved with `sort::sort`, every run behind the shared lock. Each iteration copies the next chunk of a pool of at least 65,536 elements and sorts it. Ints are random over the whole range, records 32 bytes ordered by a `uint64_t` key, strings 4 to 16 random lowercase bytes ordered by bytes. "one" is `sort_with` in a module that passes one comparator for the type; "shared" a module that passes two, as today's compiler shares their copy; "split" two comparators each with its own copy, made by a dummy type parameter, which is what `inline` parameters print. The harness is `/tmp/claude-1000/s/900594461387/scratchpad/plan-std-sort-with-work/bench/`, with `rust/` and `cpp/` beside it.

**Time divided by `sort::sort`'s** (above 1 is slower than `sort`):

| Input | one | shared | split | qsort | C++ `std::sort`, lambda | Rust `sort_unstable_by` |
|---|---|---|---|---|---|---|
| 30 ints | 1.01 | 3.86 | 0.982 | 9.2 | 4.6 | 1.01 |
| 1,000 ints | 0.999 | 2.85 | 0.993 | 7.33 | 3.72 | 0.973 |
| 100,000 ints | 1.01 | 2.74 | 1.00 | 7.59 | 3.84 | 0.967 |
| 30 records | 0.995 | 1.31 | 1.01 | 2.89 | 1.35 | 1.17 |
| 1,000 records | 0.994 | 1.41 | 1.02 | 4.05 | 1.84 | 1.08 |
| 100,000 records | 1.02 | 1.43 | 0.998 | 4.97 | 2.09 | 1.07 |
| 1,000 strings | 0.961 | 1.27 | 0.983 | 2.84 | 2.05 | 0.972 |
| 100,000 strings | 0.956 | 1.25 | 0.984 | 3.21 | 2.27 | 0.957 |

`sort::sort` itself took 64.4 ns on 30 ints, 5.5 µs on 1,000 and 880 to 905 µs on 100,000.

**`sort` rebuilt as `sort_with` over `less<T>`**, each copy its own (the plan's design), divided by today's `sort`: ints 0.997, 1.00 and 1.00 at 30, 1,000 and 100,000; records 1.00, 1.00 and 0.982; strings 1.06 and 1.07. `objdump` of the two builds, addresses masked, gave the same instructions for `quicksort`, `network13`, `network9`, `pseudo_median` and `presort` on all three types; `merge_halves` differed by a few lines for strings and records. A second run of the string cases moved "one" from 0.96 to 1.02 and "split" from 0.98 to 1.03, so the 6% on strings is this harness's noise on identical code.

**`search_with`** against `sort::search`, 1,024 random lookups in 1,000 sorted ints, time divided by `search`'s: `search_with` 0.997 and 0.983 (two runs), `bsearch` 1.35, C++ `std::lower_bound` with a lambda 1.58, Rust `binary_search_by` 1.26. A three-way `less` for the search (`(*a > *b) - (*a < *b)`) took 1.10 and changed the string sort's code, which is why `search` keeps its own body.

**What the compiler does today.** `objdump` of a release build: a module passing one comparator to `sort_with<Rec>` has no indirect call in any of its copies; a module passing two comparators to `sort_with<int>` has 45 indirect calls in `network13`, 25 in `network9` and 11 in `quicksort`. LLVM 20's function specialization did not split the copy at `-O2` or `-O3`, with LTO. Without LTO, one comparator per copy was still inlined.

---

## Notes

[^why-copies]: Three ways to keep the comparator inlined were tried or examined. A plain pointer parameter inlines only while the module's copy gets one function: clang's interprocedural constant propagation needs every call of the `static` copy to pass the same constant, and LLVM 20's function specialization, which could clone the copy per constant, did not at `-O2` or `-O3`, with LTO (Addendum). `[[inline]]` at the call forces an always-inline copy of `sort_with` only; the recursive `quicksort` it calls stays shared. A comparator as a type argument, a struct with a static `compare`, needs a trait that names the element type, `trait Compare<T>`, and traits do not take type parameters (spec 3.3); a bound's static functions cannot be called either (spec 8.7). The one form that works today, a struct composing the element with its own `impl ops::Ord` and an array cast to it, needs a struct and an impl per order and a cast between element types, which is what `sort_with` exists to replace. A copy per function needs only the information the call already has, which function is passed, carried into the copy's key.

[^precedent]: Searched for an existing mark on a parameter and for the code that splits copies. `[[exact]]` (spec 7.13) is the only parameter mark: `find_attribute(param.attrs, "exact")`, read per call by index in `check_expr.cpp` and placement-checked in `check_derived_exprs`. Copies are split only by type arguments and by `always_inline` (the `[[inline]]` copy, whose key is the same tuple plus a `bool`); this plan adds the functions to the same tuple, as `always_inline` was added.

[^keyword]: The keyword `inline` rather than an attribute, because it means what `inline` means on a function: a copy, and a hint the C compiler acts on (spec 7.5, user decision of 2026-11-18 that `inline` is a hint). `[[inline]]` forces, and an `inline` parameter cannot force the C compiler's inliner, so `[[inline]]` on a parameter is made an error that points to `inline`. C allows neither on a parameter, so no C code changes meaning.

[^fallback]: An argument that names no function could be an error instead. A variable comparator chosen at run time, as from a command-line option, is legitimate and is correct through the shared copy; an error would force an `if` per choice on the caller. The cost is speed only, never a result, and `docs/std/sort.md` states it.

[^trait]: A trait's function is called through a bound (`bound_callee`), which names the impl's function rather than a copy keyed at the call, and an impl would need a rule for matching the trait's marks, as `[[exact]]` has. A non-generic function has no copies to split. A function pointer, typedef or block-scope declaration has no body.

[^three-way]: A `bool less(const T *, const T *)` as C++ takes would serve the sort, but not `search_with`'s `found`, which needs equality between an element and a key of another type, where swapping the arguments is impossible. Three-way also matches `ops::Ord` and `qsort`, so C comparators port by changing `const void *` to `const T *`. clang folds `compare(a, b) < 0` of `(a > b) - (a < b)` into one compare: the "one" column of the Addendum, whose comparators are written that way, matched `sort`.

[^less]: A three-way `less<T>`, `(*a > *b) - (*a < *b)`, compiles to two calls of the element type's `compare` for a struct; for `Str` that is two `memcmp`s, which clang did not merge, and the string sort's code differed. `-(int)(*a < *b)` gives `sort` the same code as today. Sharing the steps needs the `inline` parameter: without it, a module calling `sort<int>` and `sort_with<int>` would pass two functions to one copy of `quicksort<int>`, and both sorts would make indirect calls. The alternative, a second copy of all steps for `sort_with`, would add about 200 lines and still share a copy between two orders of one type.

[^search]: Rust offers `binary_search_by` and `binary_search_by_key`, Go `slices.BinarySearchFunc(x, target, cmp func(E, T) int)`. A comparator between an element and a key covers both of Rust's, so one function suffices. `search` keeps its body because building it on `search_with` with `less` would break `found`, and with a three-way comparator took 1.10 times as long (Addendum).

[^fn-syntax]: The user chose `fn R(P)` on 2026-11-28 (`research/function-pointer-syntax.md`), a parser-only form that builds the same `Pointer → Function` tree as `int (*)(int)`. Spec 7.1 accepts C's function pointer declarators, and `max<T>(T a, T b, bool (*less)(T, T))` is spec 8's own example, so nothing in this plan depends on the new form.

---

## Implementation Notes

- **Size:** `src/` adds 142 lines by the plan's formula against the start point `4f0ecae9` (the formula's `main` is not this branch's base), 22 over the budget of 120. 127 came before the final audit round: every signature that gains `functions` counts twice, wrapped over two lines, and `called_functions` holds the callee test that would otherwise sit in `call_text`. The final round's fixes add 15: `check_type_args`, its three calls and its declaration, and the `inline` token's place, `inline_loc` on `DeclGroup` and `Param` with the parser's two lines. `lib/std/sort.cove` is 245 lines by its formula, within 250 (225 at the start point, `std-slices`' `Slice` impl included).
- **The copy being printed is one `FunctionCopy`:** the plan called for a second `Scope` constructor, a `_bound` vector of parameter and function pairs and a stored `ordinary` beside `_printed_copy`. Instead `Scope` takes a `FunctionCopy` (empty for instances and module code), `_printed_copy` is that `FunctionCopy` and `printed_copy()` returns it: `results_struct_type` reads its `c_name`, `ordinary_copy_name` its `ordinary`, and `function_named` the entry of `functions` at the parameter's index in the generic's definition. One source of truth for what is being printed, and fewer lines; mocks' `adapter` passes a `FunctionCopy` whose ordinary name is its own. Invariant: `functions` is empty or has one entry per parameter of `generic->definition`, as `called_functions` sizes it, and a `Name` with `local.param` in a copy's body names a parameter of that definition, Cove having no nested functions.
- **`called_functions(const Symbol *callee, …)`** in place of `(const Decl &callee, …)`: it returns none unless the callee is a generic function with an `inline` parameter, so `call_text` passes whatever symbol the call names (its method, or the callee name's symbol) and routes through `name_text`/`method_copy_name` when the result is not empty. `skipped` is 1 when the call prints a receiver (`receiver_text`), as `self` is the first parameter of a method's definition.
- **Where the placement errors point:** at the `inline` token, which the parser records beside the plan's `bool is_inline` (`DeclGroup::inline_loc`, copied to `Param::inline_loc`), so `int inline (*f)(T)` points at `inline` (final audit round, below).
- **The placement check** sits in `check_derived_exprs`'s parameter loop beside `[[exact]]`'s, with `splits_copies` computed in `check_group` (generic symbol, not in a trait impl; a trait's functions have no symbol), rather than in a helper of its own.
- **Tests beyond the plan's list:** `tests/run/inline_parameters` also calls a method with an `inline` parameter after `self` (`Counter::plus<T>`), with a function and with a variable; it checks results only, which are the same whichever copy a call reaches, so the copies' names are pinned in `test_generics.sh` (audit round 1, below).
- **Test-first for `std::sort`:** `sort.cove` was rebuilt from the plan's prototype module before `sort_test.cove`'s new tests were written; they cannot compile without `sort_with`, and were written from Expected Behaviour, not from output. The compiler's tests (run, diagnostics, `test_generics.sh`, `test_mocks.sh`) failed before the compiler change, the first on `inline` being rejected among a parameter's specifiers.
- **Measurements (2026-12-06, Ryzen 9 7900, other workers running):** `cove test --bench --filter sort_test::sorts_` in `tests/std`, behind the shared lock: `sorts_100000_ints` 949,820 ns before the change and 946,536 after (the machine was slower than the plan's 870 to 900 µs, before and after alike), and `sorts_100000_ints_with` 956,571 ns, 1.1% over `sort`. `sorts_30_ints` read 64.9 and 69.4 ns, ±2.9% and ±7.2%; the machine code decides that one: with addresses masked, `objdump` of the two release test executables gave identical instructions for `quicksort`, `network13`, `network9`, `merge_halves` and `pseudo_median` for `int` (today's copies against the `__fn__std__sort__less__int` ones). All 46 `__fn__` copies in the release test executable have no indirect call or jump (the manual check of Expected Behaviour, run over every type, not only `int`).
- **`make bench-compare`:** only the eight `sort::sort_with` rows went into `docs/performance.md`, with a sentence saying they are from a later run, as this run's rule asks; the page's other figures wait for the stack's refresh. std is ahead of `qsort` (7.58 times) and of C++'s `std::sort` with a lambda (3.76) and of Zig's `mem.sortUnstable` with `sort.desc` (3.83) at default flags; Rust's `sort_unstable_by` takes 0.965 times std's time at default flags and 0.978 with x86-64-v3, so the plan's "within 3%" holds with x86-64-v3 and misses by half a point at default flags, where the same run gives `sort::sort` against `sort_unstable` 0.961: the gap is the sort's own, which the comparator does not widen.
- **Audit round 1, the copies' names untested:** only one argument shape had its copy's name checked, so a wrong `skipped` for a method, or a lost `&`, C-function, copy, multi-parameter or forced-call form, would have fallen back to the shared copy with every test passing. `test_generics.sh` now checks the name of each: `&twice`, `util::id<int>`, `abs`, `c.plus<int>(1, twice)`, both orders of a two-parameter generic given one function and one variable (`__fn____fn__main__twice`, `__fn__main__twice__fn__`), and `[[inline]]`'s `…__fn__main__twice__always_inline__`, and that no shared copy is printed. Invariant: every form `function_named` accepts and the order `copy_name` builds are pinned by name, not only by result.
- **Audit round 1, `docs/std/sort.md` on exported `inline` comparators:** the page, after the plan's Documentation Impact, said the comparator inlines when it is an exported `inline` function, but a function passed by name prints as its external symbol, not its module header's `static inline` copy, so a caller in another module makes a direct call unless link-time optimization is on. The bullet now names only the calling module's functions and link-time optimization, on by default in release builds. Invariant: the page states what the C compiler can see; making a function's address name its header copy would change how every function value prints, outside this plan.
- **Final audit round, `inline` in a call's type argument:** the parser now keeps `inline` in every parameter list and leaves the error to the checker, but the checker reached only the type arguments written inside a type, not those a name spells in an expression, so `id<int (*)(inline int (*g)(int))>(nullptr)` compiled silently where the start point rejected it; `[[exact]]` there was already silent at the start point. `check_type_args` checks each written type argument, of a type (`check_base_exprs`, as before) and of a name in an expression (`generic_function_type` for a function and the generic impl before it, `own_type_arguments` for a method's own), so both marks are errors there, pinned in `tests/diagnostics/inline_parameters` (a function's and a method's type argument) and `tests/diagnostics/exact_parameters`. Invariant: every `Type` the source spells reaches `check_type_exprs`; the type arguments are lowered once (`lower_type_args`), and checking them again where a name is typed twice reports nothing twice, as an error with the same place and message is reported once.
- **Final audit round, documents on when a comparator inlines:** `docs/std/sort.md`'s opening, `docs/std/README.md`'s index line, the tour's sorting bullet, `docs/from-c.md`'s two rows and the rationale's `sort_with` sentence said the comparator is inlined without the condition the page's bullet gives; each now says where the C compiler sees its body (the calling module, or link-time optimization), and the opening says `sort_with` and `search_with` take any type, not only one with `ops::Ord`. Invariant: every document that says a comparator inlines names that condition.
