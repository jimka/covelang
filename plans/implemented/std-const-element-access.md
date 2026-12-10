---
depends-on: [std-slices, std-list-operations]
---

# Const element access in std's containers — Implementation Plan

## Overview

std's containers get one rule for handing out their elements. A container's accessor keeps its name and becomes a const method that returns a read-only pointer (`const T *`, or `Slice<const T>`). Next to it comes a writable twin with the same name plus `_mut`. The twin is not const and returns `T *` (or `Slice<T>`). Today `List::at`, `List::data` and `Pool::at` are const but return `T *`, so a `const List<int> *` can change its elements. `Map::get` does the same. `SmallList::data`, `SmallList::at` and `String::data` are not const at all. This is the "Const methods" item of ROADMAP.md, Completing tier 1 ([ROADMAP.md:61](ROADMAP.md#L61)). It applies after plans `std-slices` and `std-list-operations`, and it changes their `as_slice()` and `last()` the same way.

The change touches `lib/std/list.cove`, `lib/std/pool.cove`, `lib/std/map.cove`, `lib/std/string.cove` and `lib/std/mem/arena.cove`. It also touches std's tests, the documents that show these accessors, the tests and documents that quote the line of `List::at`'s assert, and the decision files. There is no compiler change, and the generated code is the same instructions as before.

**Budget: at most 85 inserted lines in `lib/std/`, at most 45 of them code** (neither blank nor comment, closing braces included), and about 25 lines changed in place. A prototype of the rule on today's `main` (without the two plans it depends on) came to 61 inserted lines, 34 of them code, and 18 changed. It passed std's 197 tests, and the five doc examples that use these accessors built with `tests/run.sh`'s strict C flags once two of them were changed as below. Adding the `as_slice_mut` and `last_mut` twins brings the estimate to about 77 inserted lines, 40 of them code.

---

## Decisions Made by the User (2026-12-06)

The user answered this plan's questions on 2026-12-06 ("go with the recommendations"); where a section below still asks, this section decides.

- Keep the plain-name/`_mut` naming, not a language feature ("keep the read-only plan").
- The compiler plan `const-type-arguments` is written (plans/const-type-arguments.md) and lands soon after this one; this plan does not wait for it.
- **Benchmark figures:** each plan adds only its own rows to `docs/performance.md` and checks the figures it quotes against them; one full refresh of `docs/performance.md` runs at the end of the implementation stack, so no plan pastes a whole run.
- **Zig rows:** plan bench-compare-zig lands first; a plan that adds a `bench/compare` work also adds the Zig row where Zig's standard library has a counterpart, the fastest one by that plan's rule.

## Decisions Made by the User

Made on 2026-12-06; not open.

1. Const methods are settled in tier 1, before the compiler port depends on the accessors (ROADMAP.md, Completing tier 1).
2. Earlier std choices are not fixed: "Don't treat those as 'fixed'. As long as we have good and performant results for the operations, it's fine."
3. Accurate information first (CLAUDE.md): the API should make the compiler catch writes through a const container.

Everything else below is a plan choice, open to change.

---

## Architecture Decisions

### One rule: an owner's accessor is read-only, its `_mut` twin writes; a view's follows its element type

A container owns its elements, so its constness decides theirs:

- An accessor that gives the address of the container's elements, or of one element, is a const method returning `const T *` (or `Slice<const T>`), under the plain name.
- Its writable twin is not const, returns `T *` (or `Slice<T>`), and has the same name with `_mut` added.
- A view (`Str`, `Slice<T>`) does not own its elements. Its accessors are const and give the pointer its element type gives: `Slice<int>::at` gives `int *`, `Slice<const int>::at` gives `const int *`. This keeps plan std-slices' decision for `Slice::at`.

| Type | Read-only, `const` | Writable, not `const` |
| --- | --- | --- |
| `List<T>`, `SmallList<T, C>` | `const T *data()`, `const T *at(i)`, `Slice<const T> as_slice()`, `const T *last()` | `T *data_mut()`, `T *at_mut(i)`, `Slice<T> as_slice_mut()`, `T *last_mut()` |
| `Pool<T>` | `const T *at(h)` | `T *at_mut(h)` |
| `Map<K, V>` | `const V *get(k)` | `V *get_mut(k)` |
| `String` | `const char *data()`, `Str as_str()` (unchanged) | `char *data_mut()` |
| `arena::Builder<T>` | `const T *data()`, `Slice<const T> as_slice()` | `T *data_mut()`, `Slice<T> as_slice_mut()` |
| `Slice<T>`, `Str` (views) | `at`, `slice`, `as_const`, and `Str`'s methods, unchanged | none |

`Map::insert` keeps returning a `V *`. It changes the map, so it is not const and already follows the rule. This follows Rust's pairs (`get`/`get_mut`, `as_slice`/`as_mut_slice`, `last`/`last_mut`) for owners, and C++'s `std::span<T>` for views.[^other-languages] std already splits `String` this way: `as_str()` is const and read-only, `data()` is writable and not const ([lib/std/string.cove:239](lib/std/string.cove#L239)). `Set::next` already returns `const K *` ([lib/std/set.cove:78](lib/std/set.cove#L78)). The rule extends that precedent to every accessor and names the writable side.

### The read-only accessor keeps the plain name, since reads are the common case

The existing names stay, and they become the read-only ones. So code that reads keeps compiling, and only code that writes changes. In std's tests, 146 calls reach the accessors this plan changes. 9 of them write, and 3 more store the result in an `int *`, so 12 lines change. Two doc examples change too:

| Accessor | Calls in `tests/std` | Calls that write |
| --- | --- | --- |
| `Pool::at` | 36 | 7 |
| `String::data` | 40 | 1 (`snprintf` into it) |
| `Map::get` | 33 | 0 (3 store the result in an `int *`, which becomes `const int *`) |
| `List::data`, `List::at` | 17 | 1 |
| `SmallList::data`, `SmallList::at` | 17 | 0 |
| `Builder::data` | 3 | 0 |

The twin is named with a suffix, never a prefix, in every case, `as_slice_mut` included.[^suffix]

### Writes through a read-only accessor are reported by the C compiler at the Cove line

Cove leaves assignment and pointer-qualifier checks to the C compiler, and `#line` maps its messages to the Cove line. The prototype showed these messages, each at the user's line:

| Cove, with `const List<int> *c` or after the change | Reported |
| --- | --- |
| `*c.at(0) = 5;`, or `*q.at(h) = 1;` on a `Pool<int>` | error: `read-only variable is not assignable` |
| `points.at(0).y = 5;` on a `List<Point>` | error: `cannot assign to return value because function 'std__list__List__at__main__Point' returns a const value` |
| `int *v = m.get(k);` | warning: `initializing 'int *' with an expression of type 'const int *' discards qualifiers`, an error under `-Werror` |
| `sort::sort<Str>(words.data(), n)` | warning: `passing 'const struct std__string__Str *' to parameter of type 'struct std__string__Str *' discards qualifiers` |

So the rule needs no compiler change. The C spelling in these messages (a copy's C name, the generated C's column) is a property of every error the C compiler reports, recorded as a gap in `element-access.md`.[^c-reports]

### The generated code is the same instructions

The read-only accessor's C copy differs from today's only in its return type. The writable twin's body is today's body. A generic method's copy is printed only in the modules that call it, so an unused twin adds nothing. `String::data_mut` is `inline`, so it costs nothing when unused either. The prototype compiled five functions with today's std and with the new one: a sum through `at` on a `const List<int> *`, a doubling through `at_mut`, a `Map::get`, a `Pool::at` and `String::data`. At clang 20 `-O2` the 135 lines of assembly were identical.[^cost]

### `as_slice()` follows `data()`, so it gives `Slice<const T>`

Plan std-slices decided that `as_slice()` has `data()`'s constness and `data()`'s pointer type. Under this rule, `as_slice()` is const and returns `Slice<const T>`, and `as_slice_mut()` returns `Slice<T>`. A function that only reads takes a `Slice<const T>` and gets `v.as_slice()`, with no `.as_const()`. A sort takes `v.as_slice_mut().sort()`. `Slice::as_const()` stays for slices made from arrays.

### Inside std, every method that is not const uses the writable twins

In each method of `SmallList`, `Pool`, `String` and `Builder` that is not const, every call of `self.data()` becomes `self.data_mut()`, and in `Pool` every `self._slots.data()` and `self._slots.at(` becomes `data_mut()` and `at_mut(`. That one rule covers today's `SmallList::reserve`, `push` and `pop`, `Pool::add` and `remove`, and `String::reserve` and `set_len`. It also covers the methods plan std-list-operations adds to `SmallList` (`push`, `extend`, `insert`, `remove`, `swap_remove`, `resize`). Const methods keep `data()`.

### `Map::next`, `Set::next` and `Arena::mark` are left alone

`Map::next` is const and returns a writable `Entry<K, V> *`. It breaks the rule, but iteration belongs to the sibling plan std-iteration-convention, which applies this rule to whatever it keeps or adds. `element-access.md` records the gap until then.[^next] `Arena::mark()` is const and returns `char *`. That pointer is a position to pass to `reset`, not access to elements, so it stays.

### The quoted line of `List::at`'s assert follows the code

Spec 7.4, `docs/build.md`, `docs/std/libc.md`, `tests/project/test_asserts.sh` and `tests/project/test_std_list.sh` quote `.../std/list.cove:84: at: assertion failed: i < self._len`, and `test_std_list.sh` also quotes `SmallList::at`'s line 179. The two plans this one depends on, and this plan, add lines above both. After all edits, each quote is set to the line `grep -n 'assert(i < self._len)' lib/std/list.cove` gives for that `at`. The accessors are kept in the order `data`, `data_mut`, `as_slice`, `as_slice_mut`, `at`, `at_mut`, so each pair sits together.

---

## Public API

```cove
// lib/std/list.cove
impl<T> List<T> {
    const T *data() const;
    T *data_mut();
    Slice<const T> as_slice() const;
    Slice<T> as_slice_mut();
    const T *at(size_t i) const;          // debug assert(i < self._len)
    T *at_mut(size_t i);                  // debug assert(i < self._len)
    const T *last() const;                // null when empty (plan std-list-operations)
    T *last_mut();
}

impl<T, C> SmallList<T, C> {              // the same eight, now with the const ones const
    const T *data() const;
    T *data_mut();
    Slice<const T> as_slice() const;
    Slice<T> as_slice_mut();
    const T *at(size_t i) const;
    T *at_mut(size_t i);
    const T *last() const;
    T *last_mut();
}

// lib/std/pool.cove
impl<T> Pool<T> {
    const T *at(Handle<T> h) const;
    T *at_mut(Handle<T> h);
}

// lib/std/map.cove
impl<K: hash::Hash + ops::Eq, V> Map<K, V> {
    inline const V *get(K key) const;
    inline V *get_mut(K key);
}

// lib/std/string.cove
impl String {
    inline const char *data() const;
    inline char *data_mut();
}

// lib/std/mem/arena.cove
impl<T> Builder<T> {
    const T *data() const;
    T *data_mut();
    Slice<const T> as_slice() const;
    Slice<T> as_slice_mut();
}
```

---

## Implementation

The prototype's code, with the twins of the two earlier plans added. Doc comments follow docs/std/README.md, Rules for every module.

`List<T>`, replacing `data()`, `as_slice()` and `at` (`data` at [lib/std/list.cove:79](lib/std/list.cove#L79) on main today; `as_slice` from plan std-slices):

```cove
    /** The elements, read-only, null before the first growth; valid until the list grows or is freed. */
    const T *data() const { return self._data; }

    /** The elements, writable; valid as `data()` is. */
    T *data_mut() { return self._data; }

    /** The elements in use as a read-only `Slice`, valid as `data()` is. */
    Slice<const T> as_slice() const { return (Slice<const T>){ self._data, self._len }; }

    /** The elements in use as a writable `Slice`, valid as `data()` is. */
    Slice<T> as_slice_mut() { return (Slice<T>){ self._data, self._len }; }

    /** The address of element `i`, read-only; only debug builds check that `i < len()`. */
    const T *at(size_t i) const {
        assert(i < self._len);    // debug builds only

        return &self._data[i];
    }

    /** The address of element `i`, writable; only debug builds check that `i < len()`. */
    T *at_mut(size_t i) {
        assert(i < self._len);    // debug builds only

        return &self._data[i];
    }
```

`List::last` from plan std-list-operations becomes two methods:

```cove
    /** The address of the last element, read-only, or null when empty; valid as `data()` is. */
    const T *last() const { return self._len != 0 ? &self._data[self._len - 1] : nullptr; }

    /** The address of the last element, writable, or null when empty; valid as `data()` is. */
    T *last_mut() { return self._len != 0 ? &self._data[self._len - 1] : nullptr; }
```

`SmallList<T, C>`: the same blocks, with `self._cap != 0 ? self._heap : self._small` as the body of both `data()` and `data_mut()`. The const methods (`as_slice`, `at`, `last`) read through `self.data()`, and the writable ones through `self.data_mut()`. In a const `data()`, `self._small` is a `const T` array, so the `?:` has type `const T *`, which is why `data()` could not be const while it returned `T *`.

`Pool<T>`, replacing `at` ([lib/std/pool.cove:63](lib/std/pool.cove#L63)), with `add` and `remove` changed by the internal rule:

```cove
    /**
     * The address of h's item, read-only, valid until an add grows the slots or the pool is freed. Only debug builds
     * check that h names a slot; a stale handle gives whatever lives there now.
     */
    const T *at(Handle<T> h) const { return &self._slots.at((size_t)h._id - 1)._item; }

    /** The address of h's item, writable; valid and checked as for `at`. */
    T *at_mut(Handle<T> h) { return &self._slots.at_mut((size_t)h._id - 1)._item; }
```

`Map<K, V>::get` ([lib/std/map.cove:250](lib/std/map.cove#L250)) returns `const V *` and reads the slot through `(const Entry<K, V> *)(const void *)self._table.slots`. After it, `get_mut` has the same body with today's casts, `(Entry<K, V> *)(void *)`, and the doc comment `/** The address of `key`'s value, writable, or null when it is not there; valid as for `get`. */`. The two bodies stay separate: a cast from `get`'s result to `V *` would draw `-Wcast-qual`, which `tests/run.sh`'s strict flags turn into an error in every user's copy.

`String` ([lib/std/string.cove:238](lib/std/string.cove#L238)): `data()` becomes `inline const char *data() const`, with the same body and doc comment. After it comes `/** The bytes, writable, null-terminated; valid as `data()` is. */` and `inline char *data_mut()` with the same body. `reserve` (line 263) and `set_len` (line 281) call `data_mut()`. In `reserve`, the longer call passes 120 columns, so `held,` moves to the next line.

`Builder<T>` ([lib/std/mem/arena.cove:195](lib/std/mem/arena.cove#L195)): `data()`, `data_mut()`, `as_slice()`, `as_slice_mut()` as for `List`, over `self._data` and `self._len`.

---

## Ordered Implementation Steps

1. **Check the dependencies.** `grep -n 'as_slice\|last()' lib/std/list.cove` must show `as_slice` in both containers and `last` in both (plans std-slices and std-list-operations are in). Stop otherwise.
2. **`lib/std/list.cove`, `List<T>`:** replace `data`, `as_slice`, `at` and `last` with the blocks of Implementation, in the order `data`, `data_mut`, `as_slice`, `as_slice_mut`, `at`, `at_mut`. Put `last_mut` right after `last`.
3. **`lib/std/list.cove`, `SmallList<T, C>`:** the same, then apply the internal rule: in every method that is not const, `self.data()` becomes `self.data_mut()`. Check: `grep -n 'self\.data()' lib/std/list.cove` shows only lines inside `as_slice`, `at` and `last`.
4. **`lib/std/pool.cove`:** the `at`/`at_mut` pair. In `add`, `self._slots.data()` becomes `self._slots.data_mut()`, and in `remove`, `self._slots.at(` becomes `self._slots.at_mut(`.
5. **`lib/std/map.cove`:** `get` and `get_mut` as described in Implementation.
6. **`lib/std/string.cove`:** `data` and `data_mut`; `reserve` and `set_len` call `data_mut()`. Check: `awk 'length > 120' lib/std/string.cove` prints only line 26, as before.
7. **`lib/std/mem/arena.cove`:** `Builder`'s four accessors.
8. **Size check:** `git diff --numstat <base> -- lib/std`, where `<base>` is the commit this branch started from, shows at most 85 inserted lines, and at most 45 of those are neither blank nor comment.
9. **std's tests (`tests/std/source/`), existing lines:**
    - `list_test.cove:188` `points.at(0).y = 5;` becomes `points.at_mut(0).y = 5;`.
    - `map_test.cove:221`, `276` and `435`: `int *v = m.get(…)` becomes `const int *v = m.get(…)`.
    - `pool_test.cove`: `at` becomes `at_mut` at line 130 (`TreeNode *n = t.at(*link);`, whose `n.left` the caller writes through `link`); on the left of `=` at lines 171, 182, 185 and 353; and in `*q.at(a) =` at line 250 and `*q.at(first) =` at line 392.
    - `string_test.cove:375`: `snprintf(s.data(), …)` becomes `snprintf(s.data_mut(), …)`.
    - The tests plans std-slices and std-list-operations added: every `as_slice()` whose slice is sorted or written becomes `as_slice_mut()`, and a write through `last()` becomes `last_mut()`. Find the sorts with `grep -rn 'as_slice()' tests/std/source`. A `.sort()` on a `Slice<const T>` is reported only inside `lib/std/sort.cove`, not at the test's line (Potential Challenges).
    - Every remaining `.as_slice().as_const()` becomes `.as_slice()`, with the same type: `grep -rn 'as_slice()\.as_const()' tests lib docs README.md` prints nothing afterwards.
10. **New tests**, one `[[test]]` per group of Expected Behaviour rows: in `list_test.cove`, `a_const_list_reads_and_a_list_writes`, `a_const_small_list_reads_inline_and_on_the_heap` and `at_mut_checks_its_index` (shaped as `at_checks_its_index`, [tests/std/source/list_test.cove:172](tests/std/source/list_test.cove#L172)); in `pool_test.cove`, `at_mut_writes_and_at_reads_a_const_pool`; in `map_test.cove`, `get_mut_writes_and_finds_nothing_absent` (and `a_const_map_reads` gets `const int *` from `get`); in `string_test.cove`, `a_const_string_gives_its_bytes`; in `mem/arena_test.cove`, `a_builder_gives_its_elements_both_ways`.
11. **Run std's tests** in a copy of `tests/std`, each wrapped in `flock` on the heavy lock: `cove test`, `cove test --release` and `cove test --release --cflag -UNDEBUG`. All pass, and `--release` skips only what it skipped before.
12. **The assert line quotes.** `grep -n 'assert(i < self._len)' lib/std/list.cove` gives the lines of `List::at`, `List::at_mut`, `SmallList::at` and `SmallList::at_mut`, in that order. Set the `List::at` line in `docs/spec.md` (7.4, today line 861), `docs/build.md` (line 94), `docs/std/libc.md` (line 16) and `tests/project/test_asserts.sh` (lines 36, 43, 53). In `tests/project/test_std_list.sh` (line 32), set both lines of the `for case in` list. Check: `grep -rnE 'list\.cove:[0-9]+' docs tests/project` shows only the new numbers.
13. **Documents**, as Documentation Impact lists them.
14. **Decision files**, as Documentation Impact lists them.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/list.cove` |
| Modify | `lib/std/pool.cove` |
| Modify | `lib/std/map.cove` |
| Modify | `lib/std/string.cove` |
| Modify | `lib/std/mem/arena.cove` |
| Modify | `tests/std/source/list_test.cove` |
| Modify | `tests/std/source/map_test.cove` |
| Modify | `tests/std/source/pool_test.cove` |
| Modify | `tests/std/source/string_test.cove` |
| Modify | `tests/std/source/mem/arena_test.cove` |
| Modify | `tests/std/source/sort_test.cove` and `tests/std/source/slice_test.cove`, where step 9's grep finds a sorted or written `as_slice()` |
| Modify | `tests/project/test_asserts.sh` |
| Modify | `tests/project/test_std_list.sh` |
| Modify | `docs/spec.md` |
| Modify | `docs/build.md` |
| Modify | `docs/std/libc.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/std/list.md` |
| Modify | `docs/std/pool.md` |
| Modify | `docs/std/map.md` |
| Modify | `docs/std/string.md` |
| Modify | `docs/std/mem.md` |
| Modify | `docs/std/slice.md` |
| Modify | `docs/std/sort.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/rationale.md` |
| Modify | `ROADMAP.md` |
| Create | `.agents/ssot/element-access.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/containers.md` |
| Modify | `.agents/ssot/pools.md` |
| Modify | `.agents/ssot/maps.md` |
| Modify | `.agents/ssot/strings.md` |
| Modify | `.agents/ssot/memory.md` |
| Modify | `.agents/ssot/slices.md` |

---

## Expected Behaviour

The rows marked `cove test` can be checked by `cove test` in `tests/std`. With `List<int> v` holding 3, 1, 2 and `const List<int> *c = &v;`:

| Case | Result | Checked by |
| --- | --- | --- |
| `*c.at(1)`, `c.data()[2]`, `*c.last()` | 1, 2, 2 | `cove test` |
| `c.as_slice()` | a `Slice<const int>` with `data == v.data()`, `len` 3 | `cove test` |
| `*v.at_mut(1) = 7;` | `*c.at(1)` is 7 | `cove test` |
| `v.data_mut()[0] = 9; *v.last_mut() = 4;` | elements 9, 7, 4 | `cove test` |
| `v.as_slice_mut().sort();` | elements 4, 7, 9 | `cove test` |
| `c.at_mut(0)` | Cove's error: `method 'at_mut' is not const, so it cannot be called on a const receiver` (spec 3.1, existing behaviour) | by hand |
| `*c.at(0) = 5;` | the C compiler's error `read-only variable is not assignable`, at that line | by hand |
| `int *p = c.at(0);` | the C compiler's warning `discards qualifiers`, at that line | by hand |
| `List<int> e = {}`: `e.data()`, `e.data_mut()`, `e.as_slice()` | null, null, `len` 0 | `cove test` |
| `v.at(3)` or `v.at_mut(3)` in a debug build | aborts; the message ends `at: assertion failed: i < self._len`, or `at_mut: …` for `at_mut` | `cove test`: the existing `at_checks_its_index`, plus the same test for `at_mut` |
| `const SmallList<int, Cap4> *s` with 3 elements, inline: `*s.at(2)`, `s.data()` | the third element; the inline storage's address | `cove test` |
| the same after 5 pushes, on the heap | `s.data()` outside the struct, `*s.at(4)` the fifth | `cove test` |
| `Pool<int> p`, `h` added with 5: `*p.at_mut(h) = 6;` then through `const Pool<int> *` `*cp.at(h)` | 6 | `cove test` |
| `Map<int, int> m` with 1 → 10: `*m.get_mut(1) = 11;` then `*m.get(1)` | 11 | `cove test` |
| `m.get_mut(2)` | null, nothing added (`m.len()` stays 1) | `cove test` |
| `const String *t` holding `"abc"`: `t.data()` | `"abc"`, null-terminated, the same address as `t.as_str().data` | `cove test` |
| `Builder<int> b` after pushes 1, 2: `b.data_mut()[0] = 5;` then `*b.as_slice().at(0)`, `b.as_slice_mut().len` | 5, 2 | `cove test` |

---

## Verification

1. **Size:** step 8.
2. **Tests:** step 11. Then `make test` through the guard, as the user's guarded-test-runs rule says. It compiles every whole-file example (map.md's `words.cove` and pool.md's `tree.cove` need step 13's changes), runs `test_asserts.sh` and `test_std_list.sh` with the new line numbers, checks every new method's doc comment (`test_vscode.sh`), runs std's tests under UBSan, and builds the website.
3. **Same instructions, by hand:** in a scratch directory outside the repository, write a file with five `[[export]]` functions: `long sum_at(const List<int> *v)` summing `*v.at(i)`; `void double_all(List<int> *v)` doing `*v.at_mut(i) *= 2`; `int lookup(const Map<int, int> *m, int k)`; `int item(const Pool<int> *p, Handle<int> h)`; `char first(const String *s)`. Run `cove emit` on it, with `COVE_HOME` pointing at a copy of `main`'s `lib/` and then at the branch's `lib/`. For `main`, the file uses `at` in `double_all` and takes a `String *` in `first`. Compile each `cove-out/<file>.c` with `/usr/lib/llvm-20/bin/clang -std=c23 -O2 -DNDEBUG -S -masm=intel -I cove-out`. The five functions' assembly must be identical.
4. **Write checks, by hand:** a scratch file holding the three "by hand" rows of Expected Behaviour gives the Cove error and the C compiler's error and warning, each at its own line.
5. **Grep checks:** `grep -rnE '\b(T|V|char) \*(data|at|get|last)\(.*\) const' lib/std` prints nothing. `grep -rn 'as_slice()\.as_const()' lib tests docs README.md` prints nothing.

---

## Documentation Impact

- **`docs/std/README.md`**, Rules for every module: after the const bullet (line 60), add: "A container's accessor that gives the address of its elements is const and returns a read-only pointer under the plain name: `at`, `data`, `get`, `as_slice`, `last` give `const T *` or `Slice<const T>`. Its writable twin is not const and adds `_mut`: `at_mut`, `data_mut`, `get_mut`, `as_slice_mut`, `last_mut` give `T *` or `Slice<T>`. So a function that takes a `const List<T> *` cannot change the elements without the C compiler reporting it. A view, `Str` or `Slice<T>`, does not own its elements: its accessors are const and give the pointer its element type gives, so `Slice<const T>` is the read-only slice."
- **`docs/std/list.md`:** in the methods table, change the `data()`, `as_slice()` and `at(i)` rows to say "read-only (`const T *`)" and add after each a `_mut` row: `v.data_mut()` (the elements, writable; as `data()`), `v.as_slice_mut()` (the elements in use as a writable `Slice<T>`; as `as_slice()`), `v.at_mut(i)` (the address of element `i`, writable; the same debug `assert`; as `at(i)`). Do the same for `last()` and `last_mut()`. Replace the const bullet (line 158) with: "`len()`, `capacity()`, `data()`, `as_slice()`, `at(i)` and `last()` are const in both containers, so they work on a `const` container, and give read-only pointers; `data_mut()`, `as_slice_mut()`, `at_mut(i)` and `last_mut()` give writable ones and need a container that is not `const`." Add the `_mut` methods to the validity bullet (line 144) and the assert bullet (line 140). Any example that sorts or writes through `as_slice()` uses `as_slice_mut()`.
- **`docs/std/pool.md`:** example line 37 becomes `TreeNode *node = tree.at_mut(*link);`. Change the `p.at(h)` row to say "read-only (`const T *`)" and add a `p.at_mut(h)` row (writable; same check and cost). In the stale-handle table, "a write through `h`" stays. The assert bullet (line 134) says the message names `List`'s `at`, or `at_mut` for `at_mut` and `remove`. The const bullet (line 151) becomes "`len()`, `at(h)`, `is_null()` and `index()` may be called on a `const` value; `at` returns a `const T *`, and `at_mut(h)`, on a pool that is not `const`, a `T *`."
- **`docs/std/map.md`:** example line 59 becomes `sort::sort<Str>(words.data_mut(), words.len());`. Change the `m.get(k)` row to say "read-only (`const V *`)" and add a `m.get_mut(k)` row ("the address of `k`'s value, writable, or null; adds nothing" | "as `get`" | must use). The const bullet (line 167) becomes: "`len()`, `capacity()`, `get` and `next` may be called on a `const` map. `get` returns a `const V *`; `get_mut`, on a map that is not `const`, a `V *`. `next` still returns a writable `Entry<K, V> *`: changing its key breaks the map." `std::set` has no value accessor, so `set.md` does not change.
- **`docs/std/string.md`:** the `data()` row becomes "the bytes, null-terminated, read-only (`const char *`)", and a `data_mut()` row follows it ("the bytes, writable, for C functions that fill them, then `set_len`" | as `data()` | must use). The bullet at line 106 becomes: "Every method of `Str`, and `len()`, `capacity()`, `data()` and `as_str()` of `String`, is const (spec 3.1), so it works on a `const Str` or a `const String`. `data_mut()` is not, since it returns a `char *` through which the bytes can change, nor are the methods that change the `String`." Line 138's list of methods that test bit 0 adds `data_mut()`.
- **`docs/std/mem.md`:** the Builder row `b.data()`, `b.len()` (line 103) becomes `b.data()`, `b.data_mut()`, `b.len()`: "the elements, read-only and writable; how many were pushed". Do the same for `as_slice()` and `as_slice_mut()` in the row plan std-slices added.
- **`docs/std/slice.md`** (from plan std-slices): in `totals.cove`, `Slice<int> mine = scores.as_slice();` becomes `scores.as_slice_mut()`. The bullet on how containers give slices says `as_slice()` gives a `Slice<const T>` and `as_slice_mut()` a `Slice<T>`, so a read-only function takes `v.as_slice()` with no `as_const()`, which stays for slices of arrays.
- **`docs/std/sort.md`:** the fragment at line 58, and plan std-slices' `people.as_slice().sort()`, use `people.data_mut()` and `people.as_slice_mut().sort()`.
- **`docs/tour.md`:** Containers bullet (line 476): after "`v.data()[i]` an element", add "and `*v.at_mut(i) = x` changes one: the plain accessors are read-only, their `_mut` twins writable". Pools bullet (line 478): "`p.at(h)` reads its item and `p.at_mut(h)` changes it". Maps bullet (line 481): `int *v = m.get("x");` becomes `const int *v = m.get("x");`, and add "`m.get_mut("x")` for a value to change". Plan std-slices' Sorting text uses `v.as_slice_mut().sort()`.
- **`docs/from-c.md`**, C-patterns table, after the `List<int>` row (line 191): a row "`void show(const struct vec *v)`, which can still write `v->items[i]`" | "`void show(const List<int> *v)` with `*v.at(i)`: read-only; `*v.at_mut(i) = x` needs a `List<int> *`" | [The standard library](rationale.md#the-standard-library). Plan std-slices' rows lose `.as_const()` after `as_slice()` and sort with `as_slice_mut()`.
- **`docs/rationale.md`**, The standard library:
    - Why (line 1408): add that a container's accessors give read-only pointers from const methods under their plain names and writable ones from `_mut` twins, as Rust's `get` and `get_mut` do, since Cove has no overloading for C++'s const overloads (spec 3.2). So a `const List<T> *` parameter keeps the callee from changing the elements, and the C compiler reports a write through one at its line. A view's accessors give its element type's pointer, as C++'s `std::span<T>` does.
    - Cost (line 1410): add that the read-only accessors compile to the same instructions as before (the prototype's comparison, clang 20 `-O2`, 2026-12-06), and that a `_mut` twin's copy exists only in modules that call it.
    - Not chosen (after line 1433): const methods that return `T *`, std's first version (a `const` container did not protect its elements); a qualifier on the result that follows the receiver's, as D's `inout` or C++23's explicit object parameter allow (a language feature for a handful of one-line pairs, and C's `const` does not reach through a struct's pointer field); the writable accessor under the plain name with a `const_` or `c` name for reads (reads are most calls, so they would get the longer name); Zig's shallow constness (a `const` container whose elements stay writable is std's first version).
- **`ROADMAP.md`:** end the Const methods item (line 61) with "Done (`plans/implemented/std-const-element-access.md`): the plain accessors are const and read-only, their `_mut` twins writable, across `List`, `SmallList`, `Pool`, `Map`, `String` and `arena::Builder`."
- **`docs/spec.md`, `docs/build.md`, `docs/std/libc.md`:** the assert line quotes only (step 12).
- **`.agents/ssot/element-access.md`** (new, shaped as `pools.md`): a summary line; Decisions: the three user decisions of 2026-12-06 above; Plan choices, "not the user's and open to change": the rule and its table, the `_mut` suffix everywhere, the read-only side keeping the plain names, writes left to the C compiler, separate bodies rather than casts, `Map::next` left to std-iteration-convention, `Arena::mark` kept; Known gaps: "A write through a read-only accessor's result is reported by the C compiler at the Cove line, in its words and spelling: `cannot assign to return value because function 'std__pool__Pool__at__main__Node' returns a const value` names the copy's C name, its column is the generated C's, and storing the result in a `T *` is only a warning (`discards qualifiers`) without `-Werror`." And: "`Map::next` is const and returns a writable `Entry<K, V> *`, so a `const` map's keys and values can be changed through it, until std-iteration-convention applies the rule to iteration."
- **`.agents/ssot/README.md`:** after the Pools line (line 40): "- [Element access](element-access.md): a container's plain accessors (`at`, `data`, `get`, `as_slice`, `last`) are const and read-only, their `_mut` twins writable; a view's follow its element type; writes reported by the C compiler; `Map::next` waits for the iteration plan."
- **`containers.md`, `pools.md`, `maps.md`, `strings.md`, `memory.md`, `slices.md`:** one sentence each under Plan choices, pointing to `element-access.md`: `containers.md` says `SmallList`'s `data()` is now const too, replacing the 2026-11-22 exception; `strings.md` says `String::data()` is const and `data_mut()` writes; `slices.md` says `as_slice()` gives `Slice<const T>` and `as_slice_mut()` `Slice<T>`.

---

## Potential Challenges

- **A `.sort()` on `as_slice()` fails only inside `lib/std/sort.cove`.** `as_slice()` now gives a `Slice<const T>`, and a generic that writes a const type argument is reported by the C compiler inside the copy, with nothing at the caller's line. This is the gap plan std-slices recorded in `generics.md`. While converting tests and documents, find these calls with step 9's grep, not from the errors (Questions for the User, 1).
- **The C compiler's messages name copies by their C names.** `std__list__List__at__main__Point` reads close enough to `List::at`, and the line is right. Record it in `element-access.md`'s gaps; do not work around it.
- **Line numbers in this plan are of `main` today,** and the two plans it depends on move them. Find each place by the method named beside it.
- **`-Wcast-qual` in the strict doc builds:** a cast from `const T *` to `T *` in std or in a document's example fails them. Use the `_mut` accessor instead.
- **Plans written before this one** (std-string-builder, std-arena-additions, std-sort-with) that land after it follow the rule. The string builder's `const char *data()`, which writes the terminator and so is not const, already fits it: it returns a read-only pointer.

---

## Questions for the User

1. **`v.as_slice().sort()` is now an easy mistake that the C compiler reports only inside `std::sort`.** Since `as_slice()` gives a `Slice<const T>`, the natural spelling of a sort draws a dozen `read-only variable is not assignable` errors at `lib/std/sort.cove` lines and none at the call. The correct spelling is `v.as_slice_mut().sort()`. The gap exists already (plan std-slices, question 1), but this plan makes it common. **Recommendation:** plan and land the compiler plan `const-type-arguments` that plan std-slices proposes, before or right after this plan. It would report a const type argument given to a generic that writes its `T`, at the use, naming the generic. This plan does not wait for it and does not change the gap's record.
2. **The names: plain for reading, `_mut` for writing.** Reads keep compiling as they are: of the 146 accessor calls in std's tests, 12 lines change, and so do 2 of the doc examples. **Recommendation:** keep this naming. The alternative is a language feature, a result qualifier that follows the receiver's (D's `inout`), so that one `at` serves both. It is spec work for a handful of one-line pairs, and C's shallow `const` gives it nothing to build on.

---

## Critical Files

- [lib/std/list.cove:79](lib/std/list.cove#L79) and [:174](lib/std/list.cove#L174): `List`'s and `SmallList`'s `data` and `at`, as plans std-slices and std-list-operations leave them.
- [lib/std/string.cove:239](lib/std/string.cove#L239): `String::data()` and `as_str()`, the precedent for a writable accessor beside a read-only, const one.
- [lib/std/set.cove:78](lib/std/set.cove#L78): `Set::next`, a const method that already returns `const K *`.
- [lib/std/pool.cove:63](lib/std/pool.cove#L63), [lib/std/map.cove:250](lib/std/map.cove#L250), [lib/std/mem/arena.cove:195](lib/std/mem/arena.cove#L195): the other accessors.
- [plans/std-slices.md](plans/std-slices.md) and [plans/std-list-operations.md](plans/std-list-operations.md) (in the main tree's `plans/`): `as_slice`, `as_const`, `last`, and the const-type-argument gap.
- [docs/spec.md, 3.1](docs/spec.md#31-methods-and-static-functions) and [3.2](docs/spec.md#32-inherent-impls): const methods, and one definition per method name.
- [docs/std/README.md](docs/std/README.md), Rules for every module: the const rule this plan extends, and doc comments.
- [tests/project/test_std_list.sh](tests/project/test_std_list.sh) and [tests/project/test_asserts.sh](tests/project/test_asserts.sh): the quoted assert lines.

---

## Non-Goals

- **Iteration** (`Map::next`, `Set::next`, a convention for `List`, `Pool`): plan std-iteration-convention, which applies this rule.[^next]
- **A compiler check of writes through `const`:** the C compiler reports them at the Cove line (Architecture Decisions). The const-type-argument check is question 1.
- **`Slice::at` and `Str`:** views, unchanged (plan std-slices).
- **`Arena::mark()`:** a position, not element access.
- **Internal names** (`map::Table`'s public fields, `list::grow`): plan std-internal-names.
- **Debugger printers:** no field changes, so `editors/vscode/debugger/` stays as it is.

---

## Addendum: How other languages give const and writable access

- **C++** overloads on the receiver's constness: `std::vector<T>::at`, `operator[]`, `data()`, `front()` and `back()` each have a `const` overload returning `const T&` or `const T*`, and `std::map::find` returns a `const_iterator` on a const map. C++23's explicit object parameter (`template<class Self> auto&& at(this Self&& self, size_t i)`) lets one member serve both. `std::span<T>::data()` is const and returns `T*`: a view's constness is its element type's, so `std::span<const T>` is the read-only one.
- **Rust** uses two names with the borrow as the receiver: `Vec::get(&self)` returns `Option<&T>` and `get_mut(&mut self)` `Option<&mut T>`, with `as_slice`/`as_mut_slice`, `as_ptr`/`as_mut_ptr`, `last`/`last_mut`, `iter`/`iter_mut`, and `HashMap::get`/`get_mut`. `String` has `as_str`/`as_mut_str`. A slice's mutability is in its type, `&[T]` or `&mut [T]`.
- **Zig** keeps constness shallow. Through a `*const ArrayList(T)`, the `items` field is still a `[]T` whose elements can be written, and `HashMap.getPtr` takes the map by value and returns `?*V`. That is std's state before this plan.
- **D** has `inout`: `inout(T)* at(size_t i) inout` returns a mutable, const or immutable pointer as the receiver is. Its `const` is transitive through pointers, which C's is not.
- **C23** made `strchr`, `strrchr`, `strpbrk`, `strstr`, `memchr` and `bsearch` keep their argument's qualifier, through generic selection in the library's headers. It is the committee fixing the same hole in C's own library, with a mechanism Cove's modules do not have, since a Cove file has no macros.
- **Cove** has no overloading (spec 3.2: a method name is defined once per type), so C++'s answer is out. Rust's pair of names is the one that needs nothing new, and C++'s view rule is what plan std-slices chose for `Slice`.

---

## Notes

[^other-languages]: Addendum: How other languages give const and writable access compares C++, Rust, Zig, D and C23. In short: C++ overloads, which Cove cannot (spec 3.2). Rust uses two names. Zig does not protect elements. D and C23 have mechanisms Cove lacks. Rust's pairs are the shape that fits Cove unchanged.

[^suffix]: Rust puts `mut` inside conversion names (`as_mut_slice`, `as_mut_ptr`) and at the end elsewhere (`get_mut`, `last_mut`, `iter_mut`). One rule, the read-only name plus `_mut`, is easier to remember and to check. It also keeps each pair next to each other in the editor's sorted completion list. `at_mut` has a single underscore, which mangling allows (`std__list__List__at_mut__int`).

[^c-reports]: Cove's checker leaves assignment to a const lvalue and the dropping of pointer qualifiers to the C compiler, as it leaves conversions through pointers (`generics.md`, Known gaps; `exact-parameters.md`: "qualifiers below the top level are left to the C compiler"). Each message the prototype produced carried the Cove file and line through `#line`. A check of writes in Cove itself would be a compiler plan of its own, and would duplicate what clang already reports at the right line. Accurate information is kept: the user is told, at the place, why.

[^cost]: Measured 2026-12-06 with `build/release/cove emit` and `/usr/lib/llvm-20/bin/clang -std=c23 -O2 -DNDEBUG`, today's `lib/` against the prototype's. The generated C differed only in the copies' return types (`static const int *std__list__List__at__int(const struct std__list__List__int *self, size_t i)`) and in the added `at_mut` copy. The C compiler drops qualifiers when it lowers, so the assembly of all five functions was identical.

[^next]: `Map::next` returns `Entry<K, V> *` from a const method, and `docs/std/map.md`'s `print_sorted` example uses it on a `const Map<Str, int> *`. Under this rule it would become `const Entry<K, V> *next() const` plus `next_mut`. Freeing a map's owning values "through `next`", as the docs advise, needs the writable form. Whether `next` stays as std's iteration is what std-iteration-convention decides, so changing it here would be redone there. The brief leaves iteration to that plan.

---

## Implementation Notes

- **Size.** Against bb2092d0, `lib/std` gains 58 lines, 25 of them code, and 43 lines change in place (28 code, 15 doc comment), within the budget of 85 and 45. The in-place count is above the plan's "about 25" because plan std-list-operations gave `SmallList` more methods that write through `self.data()` (`reserve`, `push`, `extend`, `insert`, `pop`, `remove`, `swap_remove`, `resize`), each changed by the internal rule.
- **The internal rule reaches `String::from`.** The plan named `reserve` and `set_len`; the static `String::from` also `memcpy`s into `s.data()`, so it calls `data_mut()` too, and the comment in `append_byte` that names a store through `data()` names `data_mut()`. Splitting `reserve`'s call moved `held,` to the next line, as the plan said. `awk 'length > 120' lib/std/string.cove` prints line 28, the one long line before this plan (the plan's "line 26" predates the plans that landed before it).
- **`SmallList::data()`'s doc comment** takes three lines, since "read-only" makes it pass 120 columns.
- **Assert lines.** `List::at`'s assert is at line 95 and `SmallList::at`'s at 335 (`List::at_mut` 102, `SmallList::at_mut` 342); the quotes in `docs/spec.md`, `docs/build.md`, `docs/std/libc.md`, `tests/project/test_asserts.sh` and `tests/project/test_std_list.sh` say so.
- **Tests.** `list_test.cove`'s helper `holds` takes a `Slice<const int>`, which `as_slice()` now gives; `slice_test.cove`'s `containers_give_their_elements` takes the three slices as `Slice<const int>`; `arena_test.cove` imports `arena::Slice`. The Expected Behaviour row `v.as_slice_mut().sort()` is checked in `sort_test.cove`'s `a_slice_sorts_and_searches`, which now sorts `v.as_slice_mut()`, rather than in `list_test.cove`, which does not import `std::sort`; the list tests write through `as_slice_mut()`'s `at` instead.
- **Same instructions.** Verification 3 ran on 2026-12-07 with `build/release/cove emit` and clang 20 `-O2 -DNDEBUG`, bb2092d0's `lib/` against the branch's: the five functions' 188 lines of assembly were identical. Verification 4 gave the Cove error for `c.at_mut(0)`, `read-only variable is not assignable` for `*c.at(0) = 5;` and the `discards qualifiers` warning for `int *p = c.at(0);`, each at its line.
- **Audit round 1: the read-only contract gets a test.** Invariant restored: each plain accessor (`List`'s and `SmallList`'s `at`, `data` and `last`, `Pool::at`, `Map::get`, `String::data`, `Builder::data`) returns a pointer to const, so a write through it is the C compiler's error at its Cove line. The `[[test]]`s only read, which compiles with either return type, so the plan's "by hand" rows are now `tests/project/test_std_element_access.sh`, a file the plan's Files table does not list: it builds one program with a write through each accessor and a `const int *` returned as an `int *` under `-Werror`, and expects `read-only variable is not assignable` at each write's line and `discards qualifiers` at the return. It reads nothing else, and it fails against bb2092d0's std. The Cove error for a `_mut` twin on a `const` receiver is Cove's rule for every method, which the diagnostics test `tests/diagnostics/const_methods` checks for plain, built-in and trait impls but not for a generic impl's method; for the twins it was seen by hand (Verification 4).
- **`-Wcast-qual` in std's tests.** `make test` builds `tests/std` with the strict C flags, so `arena_test.cove`'s two `(char *)` casts of `Builder::data()` became `(const char *)`.
- **Size by `git diff --numstat`.** Step 8's command counts the 43 lines changed in place as inserted: 101 inserted, 53 of them code, against 85 and 45. The figures above read "inserted" as the Overview does, apart from the lines changed in place.
- **`test_std_string.sh` counts `data_mut`.** Its check that each heap test on `String`'s fast path carries `__builtin_expect` counts six methods now, `data_mut` among them, and its list of `static inline` copies names `data_mut`.
