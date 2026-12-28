---
depends-on: [pointer-subscript-notes]
---

# Checks in Every Build for `BitSet`, the Heap Steps and the Stable Sort's Scratch — Implementation Plan

## Overview

Some functions of std read or write outside memory when they are called wrongly in a release build, because only a debug `assert` checks the call. After this plan they check in every build, print the caller's line and abort:

- `BitSet`: `insert`, `remove`, `flip`, `contains`, `union_with`, `intersect_with`, `difference_with` and `is_subset`;
- `heap::push_last`, `pop_to_last`, `push_last_with` and `pop_to_last_with`;
- `sort::sort_stable_scratch` and the `Slice` method of that name.

The library work is in [lib/std/bitset.cove](../lib/std/bitset.cove), [lib/std/heap.cove](../lib/std/heap.cove), [lib/std/sort.cove](../lib/std/sort.cove) and [lib/std/slice.cove](../lib/std/slice.cove). The compiler work is in `placed_twin` ([src/sema/copies.cpp:1013](../src/sema/copies.cpp#L1013)), which finds the function that takes the caller's line. It also repairs mocks of such functions, which are broken today.

**Budget (hard), net growth, lines added minus lines removed:**

| Part | Code lines | With comments and blank lines |
|---|---|---|
| `src/` | **15** (estimate 9) | **30** |
| `lib/` | **80** (estimate 66) | **360** (estimate 320) |

`docs/api/` is generated and not counted. If a part passes its limit, stop and report.

Line numbers are those of `feature/book-data-and-memory` at `e94ad8cc1`. The two plans before this one move some of them, so search by name.

---

## Architecture Decisions

The user decided on 2026-12-27 that these functions check in release builds too. For `sort_stable_scratch` this replaces the user's decision of 2026-12-06, a debug `assert` only. The rest are choices of this plan.

### A twin takes the caller's line, for any function of std

The precedent is `List::at` and its twin `_at` ([lib/std/list.cove:529](../lib/std/list.cove#L529)). A *twin* is the function that Cove calls in place of the one written, with the call's file and line added as the last two arguments. `placed_twin` finds it.

Today `placed_twin` serves only methods of the types with std's subscripts, in the module of the type. That leaves out `BitSet`, every free function, and `Slice`'s sort methods, whose impl is in std::sort. The new rule reads the declaration instead of a list of types:

> A function `f` of a module `std::…` has the twin `_f` when `_f` stands in the same impl, or for a free function in the same module, and takes `f`'s parameters followed by two named `file` and `line`.

| Function | `_` name beside it | Twin? |
|---|---|---|
| `List::at(i)` | `_at(i, file, line)` | yes, as before |
| `heap::push_last(items)` | `_push_last(items, file, line)` | yes |
| `Condition::wait(mutex)` | `_wait(mutex, deadline)` | no: other parameters |
| a user's `f(x)` | `_f(x, file, line)` | no: not in `std::` |

Every reader of the twin already goes through `placed_twin` or `called_function`, seven places in all, so none of them changes its question.[^readers] The table `std_subscripts` of plan `container-indexing` keeps its other readers and no longer decides about twins.

### A mocked function is called without its twin

Today `test::mock(List<int>::at, fake)` has no effect on `list.at(0)` or `list[0]`: the call goes to `_at`, and only `at` tests for a mock.[^mock] `mock(BitSet::insert, fake)` works today, and would stop working once `insert` has a twin. Spec 7.9 promises that every call is replaced.

So `placed_twin` returns null for a function that a test mocks. `placed_twin` must see that without the program, so the mark moves from the set `Mocks::functions` to a field of the definition, `Decl::is_mocked`, beside `forced_copy`. The set is removed.

One effect stays, and is recorded as a known gap: in a test build that mocks `f`, a real failure of `f` itself prints an empty place, `:0: …`. A call through a pointer does so already.

### One failure function per kind of message

| Kind | Function | Message |
|---|---|---|
| an integer outside a `BitSet` | `bitset::_integer_failed` | `main.cove:9: 100 is not below the size of the BitSet, 100` |
| two sets of different sizes | `bitset::_sizes_failed` | `main.cove:9: the BitSets have different sizes, 100 and 20` |
| too few elements | `slice::_short_failed` | `main.cove:9: the heap's slice has length 0 and needs at least 1` |
| the same | the same | `main.cove:9: the scratch has length 10 and needs at least 50` |

std::slice's `_index_failed` does not fit a `BitSet`. Its text would be `index 100 is past the end of a BitSet of length 100`, but a `BitSet` has no length, and its count of elements is another number.

### The checks

- `insert`, `remove`, `flip`, `contains`: `i >= self._size`. One compare a call.
- The four operations on two sets: `other._size != self._size`. One compare a call, before the loop.
- The heap steps: `items.len == 0`. One compare a call.
- `sort_stable_scratch`: `scratch_n` below the larger of `n - n / 2` and 48. As today, there is no check for fewer than 8 elements, as those are sorted without the scratch.

### What the checks cost

| Work | Unchecked | Checked |
|---|---|---|
| `insert` in order, 4,096 bits, each | 0.46 ns | 0.46 ns |
| `insert` at random, 4,096 bits / 1M bits, each | 0.36 / 0.41 ns | 0.33 / 0.41 ns |
| `remove` at random, 4,096 bits, each | 0.35 ns | 0.41 ns |
| `flip` at random, 4,096 bits, each | 0.35 ns | 0.34 ns |
| `contains` at random, 4,096 bits / 1M bits, each | 0.28 / 0.37 ns | 0.31 / 0.38 ns |
| Sieve of Eratosthenes up to 1M | 1.21 ms | 1.27 ms |
| `union_with`, 64 / 1,000 / 1M bits, a call | 1.4 / 2.7 / 2,100 ns | 1.4 / 2.9 / 2,120 ns |
| `is_subset`, 64 / 1,000 / 1M bits, a call | 1.7 / 2.5 / 1,780 ns | 1.8 / 2.7 / 1,770 ns |
| `push_last` and `pop_to_last` of 16 / 1,000 elements, each | 7.7 / 14.9 ns | 8.2 / 15.2 ns |
| `sort_stable_scratch` of 8 / 20 elements, a call | 19.7 / 52 ns | 19.9 / 52 ns |

At most 0.06 ns an integer, about 0.2 ns an operation on two sets and 0.5 ns a pair of heap steps.[^measured]

### No caller in std changes

Nothing in `lib/` calls these functions from another module. `Heap`'s methods use `_sift_up` and `_sift_down` directly, and `sort_stable` uses `_driftsort`, so they stay as fast as they are.

---

## Public API

No signature that a program calls changes. New, in `bitset.cove`, in `impl BitSet`:

```cove
inline void _insert(size_t i, const char *file, int line);
inline void _remove(size_t i, const char *file, int line);
inline void _flip(size_t i, const char *file, int line);
inline bool _contains(size_t i, const char *file, int line) const;
void _union_with(const BitSet *other, const char *file, int line);
void _intersect_with(const BitSet *other, const char *file, int line);
void _difference_with(const BitSet *other, const char *file, int line);
bool _is_subset(const BitSet *other, const char *file, int line) const;
```

At file scope there:

```cove
[[noreturn, gnu::cold]] void _integer_failed(size_t i, size_t size, const char *file, int line);
[[noreturn, gnu::cold]] void _sizes_failed(size_t size, size_t other, const char *file, int line);
```

In `slice.cove`:

```cove
[[noreturn, gnu::cold]] void _short_failed(size_t len, size_t least, const char *of, const char *file, int line);
```

In `heap.cove`:

```cove
void _push_last_with<T>(Slice<T> items, inline int (*compare)(const T *, const T *), const char *file, int line);
void _push_last<T: ops::Ord>(Slice<T> items, const char *file, int line);
void _pop_to_last_with<T>(Slice<T> items, inline int (*compare)(const T *, const T *), const char *file, int line);
void _pop_to_last<T: ops::Ord>(Slice<T> items, const char *file, int line);
```

In `sort.cove`, the function and the method of `impl<T> Slice<T>`:

```cove
void _sort_stable_scratch<T>(T *data, size_t n, T *scratch, size_t scratch_n,
                             inline int (*compare)(const T *, const T *), const char *file, int line);
inline void _sort_stable_scratch(Slice<T> scratch, inline int (*compare)(const T *, const T *), const char *file,
                                 int line) const;
```

---

## Implementation

`placed_twin`, in `copies.cpp`:

```cpp
const Symbol *placed_twin(const Callee &callee) {
    const Symbol *written = callee.function();

    if (written == nullptr || written->definition == nullptr || written->definition->is_mocked ||
        !written->module->name.starts_with("std::")) {
        return nullptr;
    }

    // `twin`: `_` + the name, from written->impl->defined, or for a free function from written->module->scope.find_own

    const auto &params = twin->definition->type->params.get();
    size_t count = written->definition->type->params.get().size();
    bool placed = params.size() == count + 2 && params[count].name.name == "file" && params[count + 1].name.name == "line";

    return placed ? twin : nullptr;
}
```

Test `twin` for null, for a symbol that is no function and for one without a definition before reading its parameters. `self` is among the parameters of both.

`Instances::called_name` ([src/backend/instances.cpp:136](../src/backend/instances.cpp#L136)) returns an empty name when a free function prints as written. That is wrong when a twin stands in, so the condition gets `&& function == written.sym`. All free twins of this plan are generic and do not reach this line, but the rule above allows others.

A function and its twin, in `heap.cove`. The body moves into the `_with` twin:

```cove
void push_last<T: ops::Ord>(Slice<T> items) {
    _push_last<T>(items, "", 0);
}

void _push_last<T: ops::Ord>(Slice<T> items, const char *file, int line) {
    _push_last_with<T>(items, sort::less<T>, file, line);
}
```

In `_sort_stable_scratch`, after the branch for fewer than 8 elements:

```cove
size_t least = n - n / 2 > STABLE_SCRATCH ? n - n / 2 : STABLE_SCRATCH;

if (scratch_n < least) {
    slice::_short_failed(scratch_n, least, "the scratch", file, line);
}
```

`import std::slice { Slice };` already makes `slice::` usable in `heap.cove` and `sort.cove`. All three modules lose `import std::libc::assert;`. `bitset.cove` gains `import std::libc::io { fprintf, stderr };` and `import std::libc::stdlib { abort };`.

---

## Ordered Implementation Steps

Run only the targeted checks named here. The full runs come once, at the end of the chain. Each group is one commit.

**A. Mocks of a function with a twin**

1. In [tests/project/test_mocks.sh](../tests/project/test_mocks.sh), add the row for `List<int>::at` of "Mocks" below. Check: `make PROFILE=release`, then `make test ONLY='project/test_mocks'` fails, with `got: 1` for `expected: 9`.
2. Add `Decl::is_mocked` beside `forced_copy` ([src/parse/ast.h:680](../src/parse/ast.h#L680)). Set it in `check_mock` ([src/sema/tests.cpp:394](../src/sema/tests.cpp#L394)), read it in `hook_prologue` and in `copy_of` ([src/sema/copies.cpp:731](../src/sema/copies.cpp#L731)), and remove `Mocks::functions`. In `placed_twin`, return null for a mocked function. Check: `grep -rn 'mocks\.functions' src` finds nothing, and step 1's test passes.

**B. The checks**

3. Write the failing tests of "Checks" below. In `bitset_test.cove`, `contains_checks_its_range` and in `heap_test.cove` the four `…_checks_its_slice` lose their `debug_checks()`. Run them with `--release` too, and watch them fail in both.
4. Change `placed_twin` and `called_name` as `## Implementation` shows, with their comments.
5. Add `_short_failed` to `slice.cove`, then the twins of `heap.cove`. Run `make PROFILE=release` and the heap tests now: the twin of a free function is the one part that could not be tried without building cove.[^untried] If the caller's line does not arrive, stop and report.
6. Add the twins of `sort.cove` and `bitset.cove`. Give each twin a doc comment laid out as `_at`'s. In the comment of each public function, "only debug builds check it", "which debug builds assert" and "checked only in debug builds" become what happens: "an integer at or above it prints the line of the call and aborts". `debug builds add a compare` goes from the `Cost:` of the heap steps; `Cost:` names the compare instead.
7. `make PROFILE=release` and `make PROFILE=release api-docs`. Then run `## Verification`, item 1.

**C. The published benchmarks**, on a quiet machine with nothing else running

8. Of the works in `bench/compare`, only `BitSet insert 1M random`, `BitSet contains 1M random` and `BitSet union 1M bits` pass through a new check. The heap rows time `Heap<T>`, and no row times `sort_stable_scratch`. Measure these 9 rows of each table of [docs/performance/results.md](../docs/performance/results.md) again, in the way plan `container-indexing` measures its rows, and extend its header line about later runs.

**D. Documents**, as `## Documentation Impact` lists them. **E. Bookkeeping:** `.agents/ssot/` and `tests/gaps/tests.txt`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/copies.cpp`, `src/sema/copies.h` (a comment), `src/sema/tests.cpp`, `src/parse/ast.h`, `src/program.h`, `src/backend/instances.cpp`, `src/backend/mocks.cpp` |
| Modify | `lib/std/bitset.cove`, `lib/std/heap.cove`, `lib/std/sort.cove`, `lib/std/slice.cove` |
| Modify | `tests/std/source/bitset_test.cove`, `heap_test.cove`, `sort_test.cove` |
| Modify | `tests/project/test_mocks.sh`, `tests/gaps/tests.txt` |
| Regenerate | `docs/api/` |
| Modify | `docs/performance/results.md` and the documents of `## Documentation Impact` |

---

## Expected Behaviour

All rows are automatic tests.

**The bug** (in a release build):

| Program | Today | After |
|---|---|---|
| `s.insert(100000)` on a `BitSet` of size 100 | writes outside the block | aborts at the call: `100000 is not below the size of the BitSet, 100` |
| `heap::pop_to_last<int>((Slice<int>){})` | reads and writes before the array | aborts: `the heap's slice has length 0 and needs at least 1` |

**Checks**, in debug, in release and under UBSan. Each message starts with the test file and the line of the call:

| Call | Result |
|---|---|
| `insert`, `remove`, `flip`, `contains` of 99, size 100 | works |
| the same of 100 | aborts: `100 is not below the size of the BitSet, 100` |
| `insert(0)` on `{}` | aborts: `0 is not below the size of the BitSet, 0` |
| `insert(100)`, size 100, whose words hold 128 bits | aborts: the size counts, not the words |
| each of the four operations on sets of 100 and 20, and of 100 and 101 | aborts: `the BitSets have different sizes, 100 and 20`, or `100 and 101` |
| the same on two sets `{}`, and `s.union_with(&s)` | works |
| `push_last` and `pop_to_last`, and their `_with` forms, on 1 element | works |
| the same on an empty slice | aborts: `the heap's slice has length 0 and needs at least 1` |
| `sort_stable_scratch` of 8 elements with a scratch of 48 / 47 | works / aborts: `the scratch has length 47 and needs at least 48` |
| the same of 101 elements with 51 / 50 | works / aborts: `the scratch has length 50 and needs at least 51` |
| the same of 7 elements with an empty scratch | works |

**The line of the call** (in the same test files):

| Written | The message names |
|---|---|
| `s.insert(100)`; `heap::push_last<int>(none)`; `sort::sort_stable_scratch<int>(…)`; `items.sort_stable_scratch(…)` | that line |
| a call over several lines, and one with named arguments | the line where the call is named, as for `at` |
| a call in a generic function | the line in that function |
| `[[inline]] heap::push_last<int>(none);` | that line |
| a call through a pointer to `heap::push_last<int>` | no place, `:0: …`, as for `at` today |

**Mocks** (`test_mocks.sh`):

| Mocked | Call | Result |
|---|---|---|
| `List<int>::at` | `*list.at(0)`, and `fixed[0]` on a `const` list | the fake's; today the element |
| `List<int>::at_mut` | `list[0]` on a list that is not `const` | the fake's; today the element |
| `BitSet::insert` | `s.insert(3)` | the fake's, as today |
| `heap::push_last<int>` | `heap::push_last<int>(items)` | the fake's, as today |
| any of them after `unmock` | the same | the real function |

---

## Verification

1. After step 7: `make test ONLY='std* api* fmt/std gaps/* run/*subscripts run/*slice* diagnostics/*slice* diagnostics/*subscripts project/test_mocks project/test_std* project/test_index* project/test_vscode'`.
2. After the documents: `make test ONLY='docs/* site'`.
3. `grep -n 'assert(' lib/std/bitset.cove lib/std/heap.cove lib/std/sort.cove | grep -v ' \* '` finds nothing.
4. **Speed.** Repeat the table under _What the checks cost_ in a project outside the repository, in the release profile, pinned to a core, against the start point. If a row is more than 20% and 0.2 ns slower than before, stop and report.
5. Count the budget: `git diff --patience --numstat <start> -- src lib`.
6. At the end of the chain, once: `make test`, and `make test-checked` on the tip.

---

## Documentation Impact

Before finishing, search all documents for "debug builds", "debug `assert`" and the names of the functions.

| File | Change |
|---|---|
| [docs/conventions/functions-and-errors.md:42](../docs/conventions/functions-and-errors.md#L42) | The rule, stated once, in place of "An `assert` states a precondition that debug builds check": "Where a wrong argument would make the function read or write outside memory, check it in every build, and name the caller's line. An `assert` is for any other wrong argument, one that gives a wrong result, and for what the module itself promises. A function that leaves a check of memory to debug builds says so in its doc comment, with the reason." |
| [docs/conventions/doc-comments.md:95](../docs/conventions/doc-comments.md#L95) | The row "A precondition on one parameter" gives both forms: "below `len()`; one past it aborts", and "debug builds assert it". |
| [docs/spec/7-4-lowering.md:57](../docs/spec/7-4-lowering.md#L57) | A new item after the one on `assert`: a call of a function of std that has a twin calls the twin, with the call's file and line. The rule is stated here once. |
| [docs/spec/7-14-arrays-as-slices.md:74](../docs/spec/7-14-arrays-as-slices.md#L74) | Links there for the calls of twins. |
| [docs/std/bitset.md:71](../docs/std/bitset.md#L71) | The two items on integers and on sizes: checked in every build, and what is printed. The cost in the opening paragraph gains a compare. |
| [docs/std/heap.md:203](../docs/std/heap.md#L203), [docs/std/sort.md:169](../docs/std/sort.md#L169) | The same, for the empty slice and the scratch |
| [docs/rationale/bit-sets.md:3](../docs/rationale/bit-sets.md#L3) | Cost: a compare more, and the measured rows; why the check is in every build |
| [docs/rationale/heaps-and-deques.md:13](../docs/rationale/heaps-and-deques.md#L13), [docs/rationale/sorting.md:41](../docs/rationale/sorting.md#L41) | One sentence each on the check and its cost |
| [docs/build/projects.md:92](../docs/build/projects.md#L92) | The list of checks in every build names these too |
| [architecture/5-backend.md:81](../architecture/5-backend.md#L81), [architecture/4-type-checker.md:126](../architecture/4-type-checker.md#L126) | The rule of `placed_twin`, for any function of std; it no longer asks `std_subscripts` |
| [architecture/8-tests.md:41](../architecture/8-tests.md#L41) | `Decl::is_mocked`, and that a mocked function is called without its twin |
| [.agents/ssot/asserts.md](../.agents/ssot/asserts.md) | The user's decision of 2026-12-27, the rule, and the list of what is still unchecked in release: `Pool`, `Arena`, `Builder::commit` and `String::set_len` |
| [.agents/ssot/sorting.md:9](../.agents/ssot/sorting.md#L9) | The decision of 2026-12-06 on the scratch is replaced |
| [.agents/ssot/bit-sets.md](../.agents/ssot/bit-sets.md), [.agents/ssot/heaps.md:22](../.agents/ssot/heaps.md#L22), [.agents/ssot/README.md:55](../.agents/ssot/README.md#L55) | Checked in every build |
| [.agents/ssot/array-slices.md:58](../.agents/ssot/array-slices.md#L58) | How a twin is found now |
| [.agents/ssot/tests.md:78](../.agents/ssot/tests.md#L78) | The gap of a mocked function's own message, `:0: …`, with its case in `tests/gaps/tests.txt` |

The tour, `docs/from-c.md` and the Book of Cove say nothing about these checks.

---

## Potential Challenges

- **Release code with a wrong call now aborts.** That is the purpose. If a test of std aborts, its caller has a bug: fix it with a test of its own.
- **A mock seen too late.** `check_mock` runs while bodies are checked, and `placed_twin` is asked while copies are found and C is printed, which come after. `check_method_names` asks earlier, but only for the C name that a local could hide.
- **A new private `_f(…, file, line)` in std** becomes a twin by its parameters. That is the rule, and the comment of `placed_twin` states it.

---

## Critical Files

- [src/sema/copies.cpp:1007](../src/sema/copies.cpp#L1007): `called_function` and `placed_twin`, and their callers at 196, 628 and 672.
- [src/backend/c_printer.cpp:666](../src/backend/c_printer.cpp#L666): `call_body_text`, which adds the file and line.
- [src/backend/mocks.cpp:67](../src/backend/mocks.cpp#L67): `hook_prologue`.
- [lib/std/list.cove:498](../lib/std/list.cove#L498): `at` and `_at`, the ones to mirror; [lib/std/slice.cove:66](../lib/std/slice.cove#L66): the failure functions.
- [plans/container-indexing.md](container-indexing.md): the twins of `insert` and `remove`, and its addendum.
- [docs/conventions/doc-comments.md](../docs/conventions/doc-comments.md) and [WRITING.md](../WRITING.md).

---

## Non-Goals

- **Speed of the collections.** The user wants that in another session.
- **`Builder::commit`, `String::set_len`, `Pool` and `Arena`.** Not decided; listed in `.agents/ssot/asserts.md`.
- **A twin for functions outside std.** That would be a language feature.
- **Overlap of the scratch and the elements.** It gives a wrong order, as documented, and no access outside either.

---

## Notes

[^readers]: `called_function` is asked in `copies.cpp` (three times), `instances.cpp`, `check_c_names.cpp` and
    `check_inline.cpp`, and `placed_twin` itself in `c_printer.cpp`. Read on 2026-12-27: each takes the function's
    parameters, type arguments and `inline` arguments from what it gets back, and a twin has those of the function
    written. Two other ways to give a free function the line were considered. Default arguments cannot, as a default is
    a constant and prints without the line of the call (spec 7.15). A message without a line would need no compiler
    change, but `push_last` is called in loops of heap code, where the line is what the reader needs.

[^mock]: Seen on 2026-12-27 with the compiler of `feature/book-data-and-memory`: a test that mocks `List<int>::at`
    with a fake that gives 9 got the element 1, and a mock of `BitSet::insert` worked. Plan `container-indexing` gives
    `insert`, `remove` and `swap_remove` of `List` and `SmallList` twins, so mocks of those stop working with it until
    this plan. Testing the mock in the twin instead was considered: the twin would need the C name of the other
    function's copy, which may not exist.

[^measured]: Measured on 2026-12-27 (Ryzen 9 7900, clang 20.1.2, a project's release profile) with a copy of `lib/` that
    has the changes of this plan. The programs called the public functions, whose bodies call the twins. Each figure is
    the best of 300 to 3,000 rounds, and the lowest of five runs per version, run in turn and pinned to a core. Other
    work ran on the machine (load 6). Runs of one version differed by up to 6% for most rows, and by up to 20% for
    `insert` at random and the short sorts, so differences below 10% mean little. `insert` and `flip` came out faster
    with the check, which is noise. `intersect_with` and `difference_with` measured as `union_with`.

[^untried]: The library's side was tried: with the twins called by hand, all four messages came out as in the table
    above. That Cove picks the twin of a free function was read in the code, not run.

## Implementation Notes

- **`[[inline]]` on a call of a twin that is not generic.** The plan did not foresee this. `[[inline]] text.slice(1, 3)`
  on a `Str` failed in the C compiler before this plan, as the always-inline copy was made of `slice` and the call went
  to `_slice`. With a twin for `BitSet::insert`, `[[inline]] set.insert(i)` would have failed too. `check_inline_calls`
  now asks `called_function` for each call once every body is checked. It is a commit of its own, with its test in
  `tests/run/str_subscripts`, which failed first. `an_inline_call_names_its_line` in `bitset_test.cove` covers the set.
- **`Decl::is_mocked`** is read through `Symbol::decl`, which is the definition where there is one, so no reader tests
  for a function without a body.
- **Mocks.** The tests also cover `insert`, `remove` and `swap_remove` of a `List`, which plan `container-indexing` gave
  twins, a call in a generic copy and one in an `[[inline]]` statement. All but those of `BitSet::insert` and
  `heap::push_last<int>` failed first. Those two worked before and would have stopped working.
- **A mock below a twin.** A mock of `heap::push_last_with<int>` no longer reaches `heap::push_last<int>`, nor one of
  `sort::sort_stable_scratch<int>` the method of `Slice`, as their twins call each other. Before this plan they did. A
  mock of `slice` did not reach `slice_from` before either. It is a known gap, `gap:mock-below-a-twin`.
- **Step 8 is not done**, on the coordinator's word: published rows need a quiet machine. Stale in
  `docs/performance/results.md`: `BitSet insert 1M random`, `BitSet contains 1M random` and `BitSet union 1M bits`, in
  every table. `docs/performance/` is unchanged.
- **`docs/rationale/asserts.md`** is changed too: its example was an `assert` that `List::at` no longer has. It now shows
  `Arena::alloc`'s. `docs/spec/7-9-mocks-and-statics-in-tests.md` says that a mock replaces a call that would go to a
  twin.
- **Budget.** `src/` grew by 13 code lines and 16 in all, `lib/` by 80 and 330.
- **Speed**, measured again on the finished branch against the library of the start point (Ryzen 9 7900, clang 20.1.2,
  release profile, pinned, the best of four runs in turn, load 6), in ns, before and after. Integers are random:

    | Work | Before | After |
    |---|---|---|
    | `insert`, 4,096 / 1M bits | 0.35 / 0.41 | 0.34 / 0.40 |
    | `contains`, 4,096 / 1M bits | 0.27 / 0.34 | 0.34 / 0.44 |
    | `remove`, 4,096 / 1M bits | 0.35 / 0.41 | 0.43 / 0.45 |
    | `flip`, 4,096 / 1M bits | 0.35 / 0.41 | 0.34 / 0.41 |
    | `union_with`, 64 / 1,000 / 1M bits | 0.8 / 2.4 / 1,987 | 0.9 / 2.6 / 1,998 |
    | `is_subset`, 64 / 1,000 / 1M bits | 1.0 / 1.8 / 1,649 | 0.9 / 1.8 / 1,658 |
    | a pair of heap steps, 16 / 1,000 elements | 6.4 / 17.5 | 6.5 / 17.8 |
    | `sort_stable_scratch`, 8 / 20 elements | 18.7 / 51.8 | 19.0 / 51.5 |

    No row passes the plan's limit of 20% and 0.2 ns.
