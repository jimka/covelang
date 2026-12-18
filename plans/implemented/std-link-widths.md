---
depends-on: [type-argument-inference]
---

# std's Link Types in Both Widths — Implementation Plan

## Overview

std's three link types get a 32-bit and a 64-bit form, the width a defaulted type parameter. A new trait `Index` in `std::mem` ([lib/std/mem.cove](lib/std/mem.cove)), implemented for `uint32_t` and `uint64_t`, lets a generic body read and write a link's integer. `std::pool` ([lib/std/pool.cove](lib/std/pool.cove)) becomes `Pool<T, I: Index = uint32_t>` and `Handle<T, I: Index = uint32_t>`, so `Pool<T>` and `Handle<T>` keep their meaning and only a large structure writes `Pool<Item, uint64_t>`. `std::mem::arena` ([lib/std/mem/arena.cove](lib/std/mem/arena.cove)) gets `Ref<T, I: Index = uint32_t>`, a link into an `Arena` held as the target's offset from the arena's start, in units of `alignof(T)`, plus one. `Arena` gets three generic methods that follow and make links: `arena.at(r)`, `arena.at_mut(r)` and `arena.ref(p)`.

Nothing under `src/` changes. The plan uses type-parameter defaults from plan `type-parameter-defaults` and type-argument inference from plan `type-argument-inference`, which are implemented first, in that order. Inference lets `arena.at(r)` and `arena.ref(p)` leave out their type arguments. The plan also touches std's tests, the guide pages `docs/std/pool.md` and `docs/std/mem.md`, the tour, `docs/from-c.md`, the rationale page on pools, the decision files, and `docs/api/` through `make api-docs`.

**Budget:** at most 110 added lines of code under `lib/` (280 with doc comments, comments and blank lines), counted by the formulas in `## Verification`; lines changed in place count as added. About 40 of the code lines are `pool.cove`'s lines changed in place. At most 250 added test lines under `tests/`. No line under `src/`.

---

## Decisions made by the user

Recorded in [.agents/ssot/pools.md](.agents/ssot/pools.md) ("Link widths from the start", "No segmented links"), [.agents/ssot/memory.md](.agents/ssot/memory.md) ("Arena links") and [.agents/ssot/generics.md](.agents/ssot/generics.md) ("Type-parameter defaults", "Type-argument inference"), from [research/relative-pointers.md](research/relative-pointers.md) sections 8 to 8.3 and 10:

- 2026-12-16: all three link types in both widths from the start. The width is a defaulted type parameter, so `Pool<T>`, `Handle<T>` and `Ref<T>` mean the 32-bit forms.
- 2026-12-16: `Ref<T>` holds the target's offset from the arena's start in units of `alignof(T)`, plus one, so 0 is null and `Arena` reserves no header. A debug assert checks that the offset fits. The 32-bit form reaches 2^32 units of `alignof(T)` per arena.
- 2026-12-16: links are one-field structs, not raw integers or typedefs.
- 2026-12-16: no segmented, self-relative or region-relative forms. Functions that write an arena to a file and map it back wait for a first user. The based field is deferred.
- 2026-12-17: the arena follows and makes links, `arena.at(r)`, `arena.at_mut(r)` and `arena.ref(p)`, with type-argument inference decided so that these calls need no type arguments. `ref` infers `T` from `p` and takes the default `I`. The 64-bit form is written `arena.ref<Item, uint64_t>(p)`.

Every other choice below is this plan's, open to change.

---

## Architecture Decisions

### `Index` is two methods: read as a `size_t`, and set from one

```cove
trait Index {
    size_t as_size() const;
    void set_size(size_t n);
}
```

A generic body cannot cast an `I`, compare it with a literal, or call a static function through `I` (spec 8.4, 8.7). These two methods are the whole interface. `as_size` decodes, `set_size` encodes, and a round trip tells whether a value fits: after `x.set_size(n)`, `x.as_size() == n` exactly when `n` fits in the type. Every limit check in this plan is that round trip, so `Index` needs no maximum.[^index-shape]

The impls for `uint32_t` and `uint64_t` are `inline`, so the C compiler folds them into the decode. The precedent is `std::hash`: a trait with `inline` impls for built-in types in the trait's own module ([lib/std/hash.cove:66](lib/std/hash.cove#L66), [lib/std/hash.cove:176](lib/std/hash.cove#L176)).

| Call | `I` | Value |
| --- | --- | --- |
| `x.set_size(5); x.as_size()` | `uint32_t` | 5 |
| `x.set_size(0x100000000); x.as_size()` | `uint32_t` | 0: does not fit |
| `x.set_size(0x100000000); x.as_size()` | `uint64_t` | `0x100000000` |

### `Index` lives in `std::mem`

`std::pool` and `std::mem::arena` both import `std::mem` already, for `Allocator`, so the trait adds no module, no import edge and no guide page. Users name it only to write generic code over a width, as `mem::Index`.[^index-home]

### `Pool` and `Handle` keep their encoding, with `I` in place of `uint32_t`

A handle still holds the slot's index plus one, so the zero value is null. Every `uint32_t` field of `Handle`, `_Slot` and `Pool` becomes an `I`, `_len` included, so a 32-bit pool stays 40 bytes and a 64-bit one is 48. Each body reads through `as_size()` and writes through `set_size()`.

- `add` checks the limit by the round trip: it sets the new slot's id to `len + 1` and fails with `OUT_OF_MEMORY` when the id reads back different. For `uint32_t` that is today's limit, `UINT32_MAX` slots.
- `index()` returns an `I`, so `Handle<T>::index()` still returns `uint32_t`, `UINT32_MAX` for the null handle, and every existing caller compiles unchanged.
- `_Slot<T, I = uint32_t>` takes a default too, so the white-box size checks of `pool_test.cove` keep compiling.

The probe of 2026-12-17 compiled these bodies with explicit arguments. Clang 20 at `-O2` gave a walk over `Handle<T, uint32_t>` the same instructions as today's `Handle<T>`. `add`'s limit check is a `shr` and a `jne` where today's is a `cmp` and a `je`.[^probe]

### The arena follows and makes links; the link only tests and compares

`Arena` gets three generic methods whose own type parameters inference fills from the argument (plan `type-argument-inference`). `at` and `at_mut` take `T` and `I` from the link they are given. `ref` takes `T` from the pointer and `I` from its default. `Ref` itself keeps only what needs no arena: `is_null()` and `==`. No method on the link follows or makes it.[^ref-api]

| With `T *` | With `Ref<T>` |
| --- | --- |
| `n.next.key` | `arena.at(n.next).key` |
| `n.next.key = 3;` | `arena.at_mut(n.next).key = 3;` |
| `n.next = m;` | `n.next = arena.ref(m);` |
| `if (n.next != nullptr)` | `if (!n.next.is_null())` |

Each inferred call is the explicit call with the arguments filled in, the same copy under the same C name:

| Call | Same as | Result |
| --- | --- | --- |
| `arena.at(r)`, `r` a `Ref<Item>` | `arena.at<Item, uint32_t>(r)` | `const Item *` |
| `arena.ref(m)`, `m` an `Item *` or a `const Item *` | `arena.ref<Item, uint32_t>(m)` | `Ref<Item>` |
| `arena.ref<Item, uint64_t>(m)` | itself | `Ref<Item, uint64_t>` |
| `arena.at(w)`, `w` a `Ref<Item, uint64_t>` | `arena.at<Item, uint64_t>(w)` | `const Item *` |

The precedent for a generic method of `Arena` that names a type the arena holds is `make<T>()` ([lib/std/mem/arena.cove:201](lib/std/mem/arena.cove#L201)).

### `Arena::at` is const and read-only, `at_mut` writable

The arena is the container in the element-access rule ([.agents/ssot/element-access.md](.agents/ssot/element-access.md)): `at` is a const method returning `const T *`, and `at_mut` is not const and returns `T *`, as `Pool::at` and `at_mut` are. `ref` only reads the arena, so it is const. `at` and `at_mut` have separate one-line bodies, as `Map::get` and `get_mut` do, since a cast from `const T *` to `T *` fails `-Wcast-qual`. Calling `at_mut` on a const arena is Cove's error, whose hint names `at` ([.agents/ssot/const-methods.md](.agents/ssot/const-methods.md)).

### The decode is `base + id * alignof(T) - alignof(T)`

That is the report's form (section 8), which the probe compiled into one load per field: `[base + 4*id - 4]` for 4-aligned nodes, `[base + 8*id - 8]` for 8-aligned ones, in either width. The encode is `(p - base) / alignof(T) + 1`, a subtract, a shift and an add. Addresses are subtracted as `uintptr_t`, so a pointer from outside the arena reaches the assert rather than C's undefined pointer subtraction.[^probe]

### Debug asserts in `ref` and in `at`

| Call | Debug build | Release build |
| --- | --- | --- |
| `arena.ref(p)`, `p` before the arena's start, at or past its end, or not aligned for `T` | `assert` in `ref` | a wrong link |
| `arena.ref(p)`, offset in units, plus one, past what `I` holds | `assert` in `ref` | a wrong link, read back truncated |
| `arena.at(r)` or `arena.at_mut(r)` on the null link, or on a link past the reservation | `assert` in `at` or `at_mut` | an address outside the arena |

The user asked for the reach check. The other two checks give the same exactness for the other ways a link goes wrong, in debug builds only, as `Pool::at` checks its handle through `List::at`.[^ref-asserts]

### One-field structs with private fields, as `Handle<T>` is

`Ref<T, I>` holds one `I _id`. It gets `is_null()` and `ops::Eq`, as `Handle<T>` has. Comparing offsets is exact, since every link of one arena has the same base. `Arena`'s methods read and write `_id`, which is private to the module both are in.

---

## Public API

`std::mem` ([lib/std/mem.cove](lib/std/mem.cove)):

```cove
trait Index {
    size_t as_size() const;
    void set_size(size_t n);
}

impl Index for uint32_t { inline size_t as_size() const; inline void set_size(size_t n); }
impl Index for uint64_t { inline size_t as_size() const; inline void set_size(size_t n); }
```

`std::pool` ([lib/std/pool.cove](lib/std/pool.cove)), with `import std::mem { Allocator, Index };`:

```cove
struct Handle<T, I: Index = uint32_t> { I _id; }

impl<T, I: Index> Handle<T, I> {
    bool is_null() const;
    I index() const;                       // was uint32_t index() const
}

impl<T, I: Index> ops::Eq for Handle<T, I> { bool equals(const Self *other) const; }

struct _Slot<T, I = uint32_t> { union { T _item; I _next; }; }

struct Pool<T, I: Index = uint32_t> {
    List<_Slot<T, I>> _slots;
    I _free;
    I _len;
}

impl<T, I: Index> Pool<T, I> {
    static Self make(const Allocator *alloc = nullptr);
    size_t len() const;
    const T *at(Handle<T, I> h) const;
    T *at_mut(Handle<T, I> h);
    inline (Handle<T, I>, Error) add(T x);
    void remove(Handle<T, I> h);
    void free();
}
```

`std::mem::arena` ([lib/std/mem/arena.cove](lib/std/mem/arena.cove)), with `import std::mem { Allocator, Index };` and `import std::ops;`:

```cove
impl Arena {
    // … the existing functions, then:
    const T *at<T, I: Index>(Ref<T, I> r) const;
    T *at_mut<T, I: Index>(Ref<T, I> r);
    Ref<T, I> ref<T, I: Index = uint32_t>(const T *p) const;
}

struct Ref<T, I: Index = uint32_t> { I _id; }

impl<T, I: Index> Ref<T, I> {
    bool is_null() const;
}

impl<T, I: Index> ops::Eq for Ref<T, I> { bool equals(const Self *other) const; }
```

The export lines of the three modules do not change.

---

## Internal Structure

`Pool::add`, the one body whose shape changes:

```cove
inline (Handle<T, I>, Error) add(T x) {
    I id = self._free;

    // id - 1 in size_t: the null id 0 becomes SIZE_MAX, so one compare skips both an empty free list and an id
    // that a write through a stale handle left out of range.
    if (id.as_size() - 1 < self._slots.len()) {
        _Slot<T, I> *slot = self._slots.data_mut() + (id.as_size() - 1);
        self._free = slot._next;    // before x overwrites the link
        slot._item = x;
    } else {
        size_t n = self._slots.len();
        id.set_size(n + 1);

        if (id.as_size() != n + 1) {    // the new slot's id does not fit in I: UINT32_MAX slots for uint32_t
            return (Handle<T, I>){}, (Error){ error::OUT_OF_MEMORY, error::STD };
        }

        Error e = self._slots.push((_Slot<T, I>){ ._item = x });

        if (e.failed()) {
            return (Handle<T, I>){}, e;
        }
    }

    self._len.set_size(self._len.as_size() + 1);

    return (Handle<T, I>){ id }, (Error){};
}
```

The other `Pool` and `Handle` bodies change only where they touch the integer:

| Today | After |
| --- | --- |
| `return self._id == 0;` | `return self._id.as_size() == 0;` |
| `return self._id - 1;` (`index`) | `I i = self._id;` `i.set_size(i.as_size() - 1);` `return i;` |
| `return self._id == other._id;` | `return self._id.as_size() == other._id.as_size();` |
| `(size_t)h._id - 1` (`at`, `at_mut`, `remove`) | `h._id.as_size() - 1` |
| `return self._len;` | `return self._len.as_size();` |
| `self._len--;` (`remove`) | `self._len.set_size(self._len.as_size() - 1);` |
| `self._free = 0; self._len = 0;` (`free`) | `self._free.set_size(0);` `self._len.set_size(0);` |
| `List<_Slot<T>>::make(alloc)` | `List<_Slot<T, I>>::make(alloc)` |

`Arena`'s new bodies:

```cove
const T *at<T, I: Index>(Ref<T, I> r) const {
    assert(r._id.as_size() - 1 < (size_t)(self._end - self._base) / alignof(T));    // not null, inside

    return (const T *)(self._base + r._id.as_size() * alignof(T) - alignof(T));
}

Ref<T, I> ref<T, I: Index = uint32_t>(const T *p) const {
    size_t offset = (uintptr_t)p - (uintptr_t)self._base;    // wraps for p before the start, which the assert catches
    assert(offset % alignof(T) == 0 && offset < (size_t)(self._end - self._base));    // inside and aligned
    size_t id = offset / alignof(T) + 1;
    Ref<T, I> r = {};
    r._id.set_size(id);
    assert(r._id.as_size() == id);    // within I's reach

    return r;
}
```

`at_mut` is `at` without `const` after the parameter list, returning `T *` through `(T *)`. `Ref`'s `is_null` and `equals` are `Handle`'s, through `as_size()`.

---

## Ordered Implementation Steps

Run every `cove` command with the worktree's own release build: `make PROFILE=release` first, then `$W/build/release/cove`, with `W` the worktree's absolute path. Use `$(llvm-config-20 --bindir)/clang` as `CLANG`. Plans `type-parameter-defaults` and `type-argument-inference` must be on the branch this plan starts from: `$W/build/release/cove` must build `box::max(3, 5)` of plan `type-argument-inference`'s run test.

1. **Baselines, before any change under `lib/`.**
    - Add the two `[[bench]]` functions of step 7 to `tests/std/source/pool_test.cove`, with `import std::bench;`. They use only today's API. Run `cd $W/tests/std && $W/build/release/cove test --bench --filter pool_test::` three times and keep the medians.
    - Build the link probe of `## Verification` with only its `P4` and `P16` parts, and keep the loop bodies of `main__pool4` and `main__pool16`.

2. **`Index`** — [lib/std/mem.cove](lib/std/mem.cove): add `import std::libc::stdint { uint32_t, uint64_t };` after the `stddef` import (line 25). After `AllocatorFunctions` and before `Allocator`, add `trait Index` with its doc comment and its two impls, each function `inline`.
    - The trait's doc comment says what an impl promises: `as_size` returns the value as a `size_t`, and after `set_size(n)`, `as_size()` returns `n` exactly when `n` fits, which links rely on to find their limit. Its `Example:` is an impl for `uint16_t`.
    - Each trait function gets the sectioned layout, with `Cost:` "A conversion, which the impls for `uint32_t` and `uint64_t` do in no instruction of their own once inlined."
    - The impl functions take no doc comment.
    - Update the module doc comment's first sentence to name `Index`, "the integer of a link".
    - Check: `$W/build/release/cove check` in `tests/std` builds.

3. **`std::pool`** — [lib/std/pool.cove](lib/std/pool.cove): change line 31 to `import std::mem { Allocator, Index };`, and apply `## Public API` and the table of `## Internal Structure` to lines 38 to 236. Every `Handle<T>` inside the impls becomes `Handle<T, I>` and every `_Slot<T>` becomes `_Slot<T, I>`: inside `impl<T, I: Index> Pool<T, I>`, `Handle<T>` would mean `Handle<T, uint32_t>`.
    - Doc comments:
        - The module's: "`Handle<T, I>`, a typed handle of 4 bytes, or 8 with `I` `uint64_t`, and `Pool<T, I>` …". Its example stays.
        - `Handle`'s: "a link of `I`'s size, 4 bytes by default".
        - `index()`'s `Returns:` item: "`I`: the index; the largest `I`, `UINT32_MAX` by default, for the null handle."
        - `Pool`'s: "40 bytes on 64-bit targets, 48 with `I` `uint64_t`".
        - `add`'s `Returns:` `Error` item: "… when it cannot grow or the new slot's index plus one does not fit in `I`: at `UINT32_MAX` slots by default." Its `Cost:` replaces "a compare with `UINT32_MAX`" with "a check that the new id fits in `I`, a shift and a branch for `uint32_t`".
        - `_Slot`'s `_next` comment says "the id".
    - Check: `grep -n 'uint32_t' $W/lib/std/pool.cove` shows only the stdint import, the export line, the module and doc comments, and the two defaults.

4. **`Ref` and the arena's methods** — [lib/std/mem/arena.cove](lib/std/mem/arena.cove): change line 31 to `import std::mem { Allocator, Index };` and add `import std::ops;`.
    - In `impl Arena`, after `make_n` (ends line 226) and before `copy_str`, add `at`, `at_mut` and `ref` as in `## Internal Structure`, each with the sectioned doc comment.
    - After `Builder<T>`'s impl, at the end of the file, add `struct Ref`, `impl<T, I: Index> Ref<T, I>` with `is_null`, and `impl<T, I: Index> ops::Eq for Ref<T, I>`, each with its doc comment.
    - `Ref`'s doc comment: a link to a `T` in an `Arena`. It holds the offset in units of `alignof(T)`, plus one, so the zero value is the null link. `arena.ref(p)` makes one and `arena.at(r)` follows it. It records no arena: follow it with the arena that made it, or with an arena holding a copy of that arena's bytes from its start. It copies freely. It reaches (2^32 − 1) × `alignof(T)` bytes from the start with the default `uint32_t`: just under 4 GiB for `Ref<char>`, 16 GiB for 4-aligned targets, 32 GiB for 8-aligned ones.
    - `at`'s and `at_mut`'s `r` item: "a link this arena's `ref` made, or that of an arena whose bytes from its start this arena holds a copy of; not null, which debug builds check." `ref`'s `p` item names the three debug checks. `ref`'s description says that `I` is `uint32_t` unless written, `arena.ref<Item, uint64_t>(p)` for the 64-bit link.
    - Costs: `ref` "A subtract, a shift and an add; debug builds add three compares." `at` and `at_mut` "An add of a scaled index to the arena's start, which the C compiler folds into the load that reads through the result; debug builds add a compare." Each of the three ends "It has a copy per type and width in each module.", as `make_n`'s says.
    - Update the module doc comment's first sentence to name `Ref<T>`, "a 4-byte link into an arena by default".
    - Check: `python3 $W/tools/docs/gen_api.py --doc-format $W/build/release/cove std::mem std::mem::arena std::pool` reports nothing.

5. **The narrow index** — create `tests/std/source/narrow_index.cove`: the license header, a `//` line "A 16-bit `mem::Index`, so that tests reach a link's limit after 65,535 slots or units.", `import std::mem;`, `import std::types;`, and `impl mem::Index for uint16_t` with `inline` `as_size` and `set_size`.

6. **Tests of `Ref`** — [tests/std/source/mem/arena_test.cove](tests/std/source/mem/arena_test.cove): add `Ref` to the `std::mem::arena` import (line 10), and import `std::ops` and `narrow_index`; `memcpy` comes through the existing `cstring` import. Add `struct Item { int key; Ref<Item> next; }` and `struct Wide { int key; Ref<Wide, uint64_t> next; }`, each with a doc comment, then the tests of `## Expected Behaviour` rows R1 to R9. Every call of `at`, `at_mut` and `ref` leaves out its type arguments, except where a row writes them.

7. **Tests of the pools** — [tests/std/source/pool_test.cove](tests/std/source/pool_test.cove): import `narrow_index` and `std::bench`. Add the tests of rows P1 to P5 and extend `sizes()` (line 561) with row P6.
    - The two benchmarks, from step 1, are `adds_100000_items` and `walks_a_list_of_100000_handles`.
    - `adds_100000_items`: `bench::start("Pool<int>::add, 100,000 items")`. Each repetition adds 100,000 `int`s to an empty `Pool<int>`, `bench::keep`s the last handle, and frees the pool.
    - `walks_a_list_of_100000_handles`: builds a list of 100,000 `Node`s with `push_front` (line 104) once. Then `bench::start("a walk of 100,000 handles")`, and each repetition sums `p.at(h).value` from `head` along `next`, `bench::keep(&sum)`. It frees the pool at the end.
    - Add an enum constant `BENCH_ITEMS = 100000` beside `SHOWN_SIZE` (line 18), with a `//` comment.

8. **Project tests**
    - [tests/project/test_std_pool.sh](tests/project/test_std_pool.sh): the copy's name at line 25 becomes `std__pool__Pool__add__int__unsigned_int`, its result `struct std__pool__Pool__add__int__unsigned_int__ret`. The message at line 29 becomes `cannot convert 'struct Handle<long, unsigned int>' to 'struct Handle<int, unsigned int>'`, since messages print every argument (plan `type-parameter-defaults`).
    - [tests/project/test_std_element_access.sh](tests/project/test_std_element_access.sh), row X1: in `writes.cove`, the import of line 6 becomes `import std::mem::arena { Builder, Arena, Ref };`. Before `int main() { return 0; }`, add `void arena(const Arena *a, Ref<int> r) { *a.at(r) = 1; }` and a blank line, and add that function's line number in `writes.cove` to the `for line in` list.
    - Check: `bash -e` of both tests passes, as `## Verification` runs them.

9. **Checks of steps 1 to 8** — run `## Verification`'s probe, bench and test commands. A probe loop that differs from the expected one, or a benchmark median more than 3% above its baseline in all three runs, stops the plan: record it in `## Implementation Notes` and raise it.

10. **Documentation** — as `## Documentation Impact` lists, then `make api-docs`. Check: `make docs`, and the document blocks of `make test`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/mem.cove` |
| Modify | `lib/std/pool.cove` |
| Modify | `lib/std/mem/arena.cove` |
| Create | `tests/std/source/narrow_index.cove` |
| Modify | `tests/std/source/mem/arena_test.cove` |
| Modify | `tests/std/source/pool_test.cove` |
| Modify | `tests/project/test_std_pool.sh` |
| Modify | `tests/project/test_std_element_access.sh` |
| Modify | `docs/std/mem.md` |
| Modify | `docs/std/pool.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/rationale/pools.md` |
| Modify | `docs/api/` (written by `make api-docs`: `std/mem.md`, `std/mem/arena.md`, `std/pool.md` and any page whose source lines move) |
| Modify | `.agents/ssot/pools.md` |
| Modify | `.agents/ssot/memory.md` |
| Modify | `.agents/ssot/element-access.md` |
| Modify | `.agents/ssot/generics.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `ROADMAP.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

Every row is a `[[test]]` of `tests/std` unless marked. `Item` is `{ int key; Ref<Item> next; }`, 8 bytes and 4-aligned. `a` and `b` are fresh arenas of one `GUARD_SIZE`, from the test file's `fresh()`. Rows marked "debug" call `test::skip("built without asserts")` when `!test::debug_checks()`, then `test::expect_abort` with a part of the assert's condition, as `at_checks_the_null_handle` does ([tests/std/source/pool_test.cove:228](tests/std/source/pool_test.cove#L228)).

| # | Source | Result |
| --- | --- | --- |
| R1 | four `Item`s from `a.make<Item>()`, each linked to the one before by `a.ref(n)`, walked from the last by `a.at(r)` | keys 4, 3, 2, 1; `a.at(r)` of the first link is the first `Item`'s address |
| R2 | R1's `used = a.mark() - start` bytes copied by `cstring::memcpy(b.alloc(used), start, used)`, walked by `b.at(r)` | keys 4, 3, 2, 1: links hold in a copy of the arena's bytes |
| R3 | `a.at_mut(head).key = 40` on R1's head | `a.at(head).key` is 40 |
| R4 | `(Ref<Item>){}`; a link from `a.ref(n)` | `is_null()` true; false. Two links to one `Item` are `==`; links to two are `!=`. `Ref<Item, uint32_t> same = head;` and `Ref<Item> listed = a.ref<Item>(n);` compile |
| R5 | `Ref<char> c = a.ref(p + 5);` and `Ref<Item> i = a.ref(&items[3]);`, `p = a.alloc(16)` the first allocation, `items = a.make_n<Item>(4)` the next | `_id` 6 and 11: offsets 5 and 40 in units of 1 and 4 bytes, plus one. `sizeof(Ref<char>)` 4, `sizeof(Ref<char, uint64_t>)` 8 |
| R6 | debug: `a.at((Ref<Item>){})` | aborts: `r._id.as_size() - 1 <` |
| R7 | debug: `a.ref(&local)`, `local` an `Item` on the stack | aborts: `offset % alignof(T) == 0 &&` |
| R8 | debug: `q = a.make_n<char>(65536)`; `a.ref<char, uint16_t>(q + 65534)`, then `a.ref<char, uint16_t>(q + 65535)` | the first fits, id 65535; the second aborts: `r._id.as_size() == id` |
| R9 | four `Wide`s linked by `a.ref<Wide, uint64_t>(n)`, walked from the last by `a.at(r)` | keys 4, 3, 2, 1; `sizeof(Ref<Wide, uint64_t>)` 8: the 64-bit link, `I` inferred from it in `at` |
| P1 | a list of three `Node64 { Handle<Node64, uint64_t> next; long value; }` in a `Pool<Node64, uint64_t>`, walked | values in order; `sizeof(Handle<Node64, uint64_t>)` 8 |
| P2 | `Handle<Node64, uint64_t>` null and first: `index()` | `UINT64_MAX` and 0, compared by `test::equal<uint64_t>` |
| P3 | `Pool<char, uint16_t>`, 65,536 `add`s | the first 65,535 succeed with indices 0 to 65,534; the last returns the null handle and `OUT_OF_MEMORY` in `STD`; `len()` stays 65,535 |
| P4 | after P3, `remove` of one handle, then `add` | succeeds, reusing that slot |
| P5 | `Pool<int> p = {}; Pool<int, uint32_t> *same = &p;` | compiles; `same.len()` is `p.len()` |
| P6 | `sizes()` | `sizeof(Pool<int, uint64_t>)` is `4 * sizeof(void *) + 2 * sizeof(uint64_t)`, 48 |
| X1 | `tests/project/test_std_element_access.sh`: `*a.at(r) = 1;` with `const Arena *a` | the C compiler's `read-only variable is not assignable` at that line of `writes.cove` |
| E1 | every existing test of `tests/std`, `tests/run`, `tests/diagnostics`, `tests/project` and the documents, unedited but for step 8 | passes |
| E2 | manual, `## Verification`: the probe's loops | one load per field, the decode in its address |
| E3 | manual, `## Verification`: the benchmarks | each median within 3% of its baseline |

---

## Verification

- `make PROFILE=release` and `make` build. Nothing under `src/` changed: `git diff <base> --stat -- src/` prints nothing, `<base>` the commit plan `type-argument-inference` ends on.
- Size, from the worktree, against `<base>`:

    ```sh
    git diff <base> --numstat -- lib/ | awk '{a+=$1} END {print a}'                       # at most 280
    git diff <base> -U0 -- lib/ | grep '^+[^+]' | grep -vE '^\+\s*(//|/?\*|$)' | wc -l     # at most 110
    git diff <base> --numstat -- tests/ | awk '{a+=$1} END {print a}'                     # at most 250
    ```

- **Existing users compile unchanged:**
    - No existing line of `tests/` changes but step 6's and step 8's: `git diff <base> -- tests/ | grep '^-[^-]'` shows only the two lines of `tests/project/test_std_pool.sh`, the `std::mem::arena` import line of `arena_test.cove`, and the import line and `for line in` list of `test_std_element_access.sh`.
    - No line inside a `cove` block of `docs/std/pool.md`, `docs/tour.md` or `docs/from-c.md` changes, so the whole-file `// tree.cove` of `docs/std/pool.md` compiles as written under `make test`.
    - The users, found on 2026-12-17: `cove_refs` on `Pool` (`lib/std/pool.cove:99`) and `Handle::index` (`lib/std/pool.cove:69`) with `path` `tests/std` gave `pool_test.cove`'s; grep added `tests/diagnostics/std_pool_must_use`, `tests/project/test_std_pool.sh`, `tests/project/test_std_element_access.sh` and the documents. No module of `lib/` uses `std::pool`.
- **The link probe** (step 1 builds the pool half on today's code). In `$W/build/link-probe/`, write `cove.project` as `[project]` with `name = "probe"`, and `source/main.cove`:

    ```cove
    import std::types;
    import std::mem::arena { Arena, Ref };
    import std::pool { Pool, Handle };

    struct R4 { int key; Ref<R4> next; }
    struct R8 { long key; Ref<R8> next; }
    struct W8 { long key; Ref<W8, uint64_t> next; }
    struct P4 { int key; Handle<P4> next; }
    struct P16 { long key; Handle<P16> next; }
    struct W16 { long key; Handle<W16, uint64_t> next; }
    ```

    Each type gets one walk that sums `key` along `next` while the link is not null:
    - `int ref4(const Arena *a, Ref<R4> r)`, `long ref8(…)` and `long wide_ref8(…)` read each node by `a.at(r)`, with no type arguments;
    - `int pool4(const Pool<P4> *p, Handle<P4> h)`, `long pool16(…)` and `long wide_pool16(…)` read it by `p.at(h)`.

    Add `void bump(Arena *a, Ref<R4> r) { a.at_mut(r).key += 1; }`, `Ref<R4> make_ref(const Arena *a, const R4 *p) { return a.ref(p); }` and `int main() { return 0; }`. The step 1 version has only `P4`, `P16`, `pool4` and `pool16`. Each walk is written as the step 1 version writes it, for example:

    ```cove
    int ref4(const Arena *a, Ref<R4> r) {
        int s = 0;

        while (!r.is_null()) {
            const R4 *n = a.at(r);
            s += n.key;
            r = n.next;
        }

        return s;
    }
    ```

    Then:

    ```sh
    cd $W/build/link-probe && $W/build/release/cove build --release
    $CLANG -std=c2x -D_DEFAULT_SOURCE -Wno-psabi -I build/release/c -I source -I $W/build/lib/cove -DNDEBUG -O2 \
        -S -masm=intel -o main.s build/release/c/main.c
    for f in ref4 ref8 wide_ref8 bump make_ref pool4 pool16 wide_pool16; do awk "/^main__$f:/,/cfi_endproc/" main.s; done
    ```

    Expected, register names aside:
    - `ref4`'s loop reads `dword ptr [rcx + 4*rdx - 4]` and `dword ptr [rcx + 4*rdx]`; `ref8`'s reads `qword ptr [rcx + 8*rdx - 8]` and `dword ptr [rcx + 8*rdx]`; `wide_ref8`'s reads `qword ptr [rcx + 8*rsi - 8]` and `qword ptr [rcx + 8*rsi]`. Each also has a `test` and a `jne`, plus a `mov edx, esi` zero-extension in the 32-bit forms, and no `add`, `lea`, `shl` or `imul` on the link.
    - `bump` is a load of the arena's start, a `mov ecx, esi` and one `inc dword ptr [rax + 4*rcx - 4]`.
    - `make_ref` is `sub`, `shr …, 2` and `lea eax, [rsi + 1]`.
    - `pool4` and `pool16` are the step 1 baseline instruction for instruction. `wide_pool16` is `pool16` without the zero-extension.
    - The same command with `--target=aarch64-linux-gnu` in place of `-masm=intel`, `-o main.a64.s`, shows one `add …, lsl #2` and one `ldp` at `#-4` per step for `ref4`, as for `pool4` at `lsl #3`, `#-8`.[^probe]
- **Benchmarks:** `cd $W/tests/std && $W/build/release/cove test --bench --filter pool_test::`, three times. Each median is at most 3% above the median of its three baseline runs from step 1. `bench/compare`'s arena benchmarks call `alloc`, `make` and `copy_str`, which this plan does not change: `git diff <base> -- lib/std/mem/arena.cove | grep '^-' | grep -v '^---'` shows only the `std::mem` import line and the module doc comment's first lines.
- **Tests:** the new tests alone first, `cd $W/tests/std && $W/build/debug_checked/cove test --filter arena_test::` and `--filter pool_test::`, also with `--release` and `--release --cflag -UNDEBUG`; `bash -e` of `tests/project/test_std_pool.sh` and `test_std_element_access.sh` as `tests/run.sh` runs them; the `std_pool_must_use` diagnostics test. Then the whole `make test` through the memory-guarded wrapper (`guarded-test.sh <worktree> <log>`), which includes the UBSan and QEMU runs of `tests/std` and the `api-docs` check.
- `make docs` builds with `--strict`.
- Manual, in VS Code with the packaged extension, with `docs/std/mem.md`'s example copied into a project: hover on `Ref<Item>` shows `Ref<Item, unsigned int>` and `Ref`'s doc comment; hover on `at` in `arena.at(r)` shows the function's type with `Item` and `unsigned int` put in, as for `arena.at<Item, uint32_t>(r)`; completion after `arena.` offers `at`, `at_mut` and `ref`, and after `head.` offers `is_null`.

---

## Documentation Impact

- **[docs/std/mem.md](docs/std/mem.md):**
    - Opening paragraph (line 5): `std::mem` also holds `Index`, and `std::mem::arena` `Ref<T>`.
    - A section `### Links into an arena` at the end of `## std::mem::arena` (before line 134). It holds the whole-file example below, its output `32 bytes, sum 10, copied 10`, the R-rows' table of the debug checks added to the misuse table at line 119, and a table of reach by alignment for both widths. One sentence says that `arena.ref<Item, uint64_t>(n)` makes the 64-bit link and `arena.at(r)` follows either width; link spec 8.3 for inference. The example compiles under `make test`.

    ```cove
    // links.cove
    import std::io;
    import std::error { Error };
    import std::mem::arena { Arena, Ref };
    import std::libc::string;

    /** A list node in an arena, linked by its offset from the arena's start. */
    struct Item {
        int key;
        Ref<Item> next;
    }

    /**
     * Sums the keys of a list.
     *
     * Parameters:
     * - `arena`: the arena that holds the list.
     * - `r`: the first node; the null link for an empty list.
     *
     * Returns:
     * - `int`: the sum.
     */
    int sum(const Arena *arena, Ref<Item> r) {
        int total = 0;

        for (; !r.is_null(); r = arena.at(r).next) {
            total += arena.at(r).key;
        }

        return total;
    }

    int main() {
        Arena a, Error e = Arena::reserve(1);
        Arena b, Error f = Arena::reserve(1);

        if (e.failed() || f.failed()) {
            return 1;
        }

        char *start = a.mark();
        Ref<Item> head = {};

        for (int k = 1; k <= 4; k++) {
            Item *n = a.make<Item>();
            *n = (Item){ k, head };
            head = a.ref(n);
        }

        size_t used = (size_t)(a.mark() - start);
        memcpy(b.alloc(used), start, used);    // b's first allocation is its start, so the links hold in b
        io::printf("%zu bytes, sum %d, copied %d\n", used, sum(&a, head), sum(&b, head));
        a.release();
        b.release();

        return 0;
    }
    ```

    - Under `## std::mem`, a paragraph on `Index`: the width of `Pool`, `Handle` and `Ref`, impls for `uint32_t` and `uint64_t`, and the round-trip rule an impl of your own keeps.
- **[docs/std/pool.md](docs/std/pool.md):**
    - Line 6: "a 4-byte handle by default".
    - Line 10: unchanged.
    - After the removal fragment (ends line 108), a paragraph and a fragment on the width: `Pool<Item, uint64_t> big;` with `Handle<Item, uint64_t>`, a pool of 48 bytes and 8-byte handles, past `UINT32_MAX` slots; `Pool<Item>` is `Pool<Item, uint32_t>`, which messages print with both arguments.
    - Bullet at line 141: "A pool holds at most `UINT32_MAX` slots" becomes "at most as many slots as `I` counts, less one: `UINT32_MAX` by default".
    - Bullet at line 152: `index()` returns an `I`.
- **[docs/std/README.md](docs/std/README.md):** line 29: "`Arena`, `Builder<T>` and the link `Ref<T>`"; line 36: "typed handles of 32 or 64 bits and `Pool<T>` … with 4-byte links by default".
- **[docs/tour.md](docs/tour.md):**
    - Line 603: "`Ref<Node>` is a 4-byte link into an arena: `n.next = arena.ref(m);` makes one and `arena.at(n.next)` follows it."
    - Line 607: "`Pool<Node, uint64_t>` takes 8-byte handles for a pool past 4G items."
- **[docs/from-c.md](docs/from-c.md):** after line 235, a row: "`uint32_t next;` as an offset into a bump-allocated block, so the block can be copied or mapped" → "`Ref<Node> next;` into an `Arena`, `arena.at(next)`, `arena.ref(p)`, `import std::mem::arena;`", linking `rationale/pools.md`.
- **[docs/rationale/pools.md](docs/rationale/pools.md):**
    - The **Why** paragraph gains one paragraph: both widths, a defaulted parameter so `Pool<T>` keeps its meaning, and `Ref<T>` for an arena's many types, followed and made by the arena, `arena.at(r)` and `arena.ref(p)`, as a pool follows its handles, `p.at(h)`.
    - **Cost** gains: the 64-bit pool is 48 bytes; the decode is one load per field in either width (probe of 2026-12-17); `ref`'s encode is a subtract, a shift and an add; an inferred call is the explicit call, the same copy.
    - **Not chosen** gains bullets: segmented links (research report section 5.6), separate names such as `Pool64<T>`, raw integers or typedefs as links (report 8.1), and methods on the link that follow or make it (`r.at(arena)`, `Ref<T>::from(p, arena)`), a second spelling of the arena's.
- **`make api-docs`** rewrites `docs/api/std/mem.md`, `docs/api/std/mem/arena.md` and `docs/api/std/pool.md`.
- **Decision files:**
    - [.agents/ssot/pools.md](.agents/ssot/pools.md): the summary line names `Handle<T, I = uint32_t>`. "Not yet planned" in "Link widths from the start" becomes "Implemented by plan `std-link-widths`" with the date. A plan-choices paragraph lists `Index`'s two methods and the round-trip limit check, `_free` and `_len` of type `I`, `index()` returning `I`, `_Slot`'s default, and the 3% benchmark check. Then edit the plan-choices sentence that says `UINT32_MAX` slots.
    - [.agents/ssot/memory.md](.agents/ssot/memory.md): "Arena links" ends "Implemented by plan `std-link-widths`", with the date, in place of "Planned as `std-link-widths`". The decision's spelling, `arena.at(r)`, `arena.at_mut(r)` and `arena.ref(p)`, stays as the user's. A plan-choices paragraph says:
        - `Ref` has only `is_null()` and `==`, with no method of its own that follows or makes a link;
        - `Arena::at` is const and returns `const T *`, `at_mut` is not, and `ref` is const;
        - the three debug checks;
        - `Index` lives in `std::mem`.
    - [.agents/ssot/element-access.md](.agents/ssot/element-access.md): the pairs list gains "`Arena` `at`/`at_mut`, over a `Ref`". The known gap's example C name becomes `std__pool__Pool__at__main__Node__unsigned_int`.
    - [.agents/ssot/generics.md](.agents/ssot/generics.md): the summary line says type-parameter defaults and inference are used by std's link types.
    - [.agents/ssot/README.md](.agents/ssot/README.md): line 43 ends "`Ref<T, I = uint32_t>`, an arena link in units of `alignof(T)`, `arena.at(r)` and `arena.ref(p)`", without "decided, not planned"; line 45 "`Handle<T, I>` and `Pool<T, I>`, 32-bit by default, `I` a `mem::Index`".
- **[ROADMAP.md](ROADMAP.md)** line 37: "`std::pool` has `Handle<T>` and `Pool<T>` (…), over a 32- or 64-bit index (`plans/implemented/std-link-widths.md`)". **[NOTES.md](NOTES.md)** line 71: "the decided `std::mem::arena` `Ref<T>`" becomes "`std::mem::arena`'s `Ref<T>`".
- No change: the spec (no language change; plan `type-argument-inference` writes inference into spec 8.3), `docs/conventions.md`, the README's feature list (it names `std::pool` and `std::mem` already), `ARCHITECTURE.md` (no compiler stage), the VS Code grammar and debugger (`Pool` shows through `List`, whose fields do not change).

---

## Potential Challenges

- **`Handle<T>` inside the generic impl** — it means `Handle<T, uint32_t>`, not the impl's width. Write `Handle<T, I>` and `_Slot<T, I>` everywhere in the impls; a missed one is the checker's incompatible-struct error in `Pool<int, uint64_t>`'s tests (P1).
- **A bound's method on a field** — `h._id.as_size()` calls the bound method on an `I` reached through a struct member; the probe compiled exactly this. `set_size` on `self._len` needs a method that is not const, which every caller of it is.
- **Copies call `std::mem`'s impls from modules that do not import `std::mem`** — as `Map<int, …>`'s copies call `std::hash`'s impls today; the probe's main module did not import the trait's module.
- **`uint64_t` and `size_t` are one type** on every 64-bit target std supports (`unsigned long`), so `Pool<T, size_t>` is `Pool<T, uint64_t>`. `unsigned long long` has no impl and is the bound's error at the use.
- **`ref`'s assert and a `Builder` in progress** — a builder's elements lie past the top but inside the reservation, so `ref` checks against `_end`, not `_top`.
- **`Ref` is declared after `impl Arena` in the file** — collection runs before checking, so `impl Arena` may name it, as any module-level name can be used before its declaration.
- **`a.ref(p)` with `p` a `char *` into an `Item`** — gives `Ref<char>`, whose unit is one byte; a caller that wants a `Ref<Item>` passes an `Item *` or writes `a.ref<Item>(…)`. The doc comment of `ref` says that `T` is the pointer's target type.

---

## Critical Files

- [lib/std/pool.cove](lib/std/pool.cove) — the module this plan makes generic over `I`.
- [lib/std/mem/arena.cove](lib/std/mem/arena.cove) — `Arena`'s fields `_base` and `_end`; `make<T>` and `make_n<T>`, the shape and doc comments of a generic method of `Arena`; `Builder<T>`, the shape of a generic impl in the module.
- [lib/std/hash.cove](lib/std/hash.cove) — the precedent for a trait with `inline` impls for built-in types.
- [lib/std/mem.cove](lib/std/mem.cove) — where `Index` goes.
- [tests/std/source/pool_test.cove](tests/std/source/pool_test.cove), [tests/std/source/mem/arena_test.cove](tests/std/source/mem/arena_test.cove) — test helpers (`push_front`, `fresh`) and the abort-test pattern.
- [tests/project/test_std_element_access.sh](tests/project/test_std_element_access.sh) — one line per read-only accessor.
- [plans/type-parameter-defaults.md](plans/type-parameter-defaults.md) — the defaults' rules: a generic impl lists every parameter, and messages print every argument.
- [plans/type-argument-inference.md](plans/type-argument-inference.md) — which calls infer, and the matching rules: `Ref<T, I>` with a `Ref<Item, unsigned int>`, `const T *` with an `Item *`.
- [docs/conventions.md](docs/conventions.md) — doc comment layouts, naming (`as_`, `_mut`).
- [research/relative-pointers.md](research/relative-pointers.md) sections 8 to 8.3 — `Ref`'s lowering and the `Index` probe.

---

## Non-Goals

- Writing an arena to a file and mapping it back: waits for a first user (user decision).
- Segmented, self-relative and region-relative links (user decision).
- The based field, a language form for `n.next.key` through a link: deferred (user decision).
- Methods on `Ref` that follow or make a link, `r.at(arena)` or `Ref<T>::from(p, arena)`: the arena's methods are the one spelling.[^ref-api]
- Rewriting std's existing explicit type arguments to inferred ones: plan `type-argument-inference` leaves that to a later change.
- Generation counters and iteration for `Pool`: unchanged decisions of `.agents/ssot/pools.md`.
- An `Index` impl for widths other than 32 and 64 bits in std: the 16-bit impl lives in the tests only.

---

## Notes

[^index-shape]: The report's probe (section 8.3) used `to_size` and `set_size`. `as_size` follows the naming rule that `as_` is a constant-time view and `to_` grows with the input ([docs/conventions.md:228](docs/conventions.md#L228)). A static `Self from_size(size_t)` was rejected by the compiler ("'I' in 'I::from_size' is not a struct, trait or module"), since a bound's static functions cannot be called yet (spec 8.7). A `max()` method was not needed: the round trip finds the limit for any width, including a test's 16-bit impl, and costs the same as today's compare with `UINT32_MAX` (a `shr` and a `jne` in place of a `cmp` and a `je`).

[^index-home]: `std::ops` holds only operator traits, which the checker treats specially (spec 8.8), so `Index` does not fit there. A leaf module of its own would add a guide page, a navigation entry and an import for two methods. `std::mem` is about memory layout and already sits under both users.

[^probe]: Two probes of 2026-12-17 in scratch projects, with today's compiler and explicit type arguments in place of defaults and inference. Both used copies of `Index` and were compiled by the release build's command line without `-flto`, at `-O2 -DNDEBUG`. The first held a `Pool<T, I>` over `List<_Slot<T, I>>`: the walk over today's `std::pool` `Handle<T>` and the walk over the probe's `Handle<T, uint32_t>` were the same six instructions, `mov edx, esi`, `add eax, dword ptr [rcx + 8*rdx - 8]`, `mov esi, dword ptr [rcx + 8*rdx - 4]`, `test`, `jne`. A 64-bit pool of 16-byte slots took a `shl rsi, 4` before its loads, as any 16-byte slot does, since x86 scales stop at 8. The second put `at`, `at_mut` and `ref`, with this plan's bodies, on a three-field arena struct as generic methods `at<T, I: Index>(Ref<T, I> r) const`, called as `a.at<R4, uint32_t>(r)`. With a 4-aligned node the walk read `[rcx + 4*rdx - 4]` and `[rcx + 4*rdx]`; with an 8-aligned node `[rcx + 8*rdx - 8]`, and with `uint64_t` `[rcx + 8*rsi - 8]` with no zero-extension. `a.at_mut<R4, uint32_t>(r).key += 1` was one `inc dword ptr [rax + 4*rcx - 4]`, and `a.ref<R4, uint32_t>(p)` a `sub`, a `shr` and a `lea`. On AArch64 each step was one `add` with a shifted index and one `ldp`. The second probe also built in a debug build with `-Werror` and the strict flags of `tests/run.sh`. An inferred call makes the copy its explicit form makes, under the same C name (plan `type-argument-inference`, case C1), so `arena.at(r)` compiles to the same instructions.

[^ref-api]: The user chose the arena-side spelling. Link-side forms, `r.at(arena)`, `r.at_mut(arena)` and `Ref<T>::from(p, arena)`, are left out so that each operation has one spelling, as a pool's handles have only `p.at(h)`. Nothing needs them: a link cannot be followed without its arena, and every caller holds both. Methods on the link would add three doc comments and an API page section for no new capability. An instance setter for the encode, `n.next.set(m, arena)`, was not chosen either: it cannot appear in an initializer or a return.

[^ref-asserts]: The alignment and range check in `ref` and the null and range check in `at` cost nothing in release builds, where `NDEBUG` removes them. Without them, a debug build would turn a stack address or a null link into a read of unrelated memory with no message. That is the silent wrong answer the accurate-information rule forbids where a check is cheap.

---

## Implementation Notes

- **Size:** under `lib/`, 243 added lines, 93 of code by the plan's formula, against 280 and 110; nothing under `src/`. Tests add 268 lines against 250: the plan's steps 1 and 7 call for two benchmarks (43 lines) and the conventions' blank lines around loops, and the rows were already folded together (below) to come down from 293. Measured against plan `type-argument-inference`'s tip after the chain was rebased onto main with matrix types (2026-12-18).
- **Built on phases 1 and 2 as they are:** `test_std_pool.sh` takes the plan's C names and message unchanged; Cove's own error for a pointer to another instance of a generic (user decision 2026-12-18) meets nothing here, since no code mixes `Pool<T>` and `Pool<T, uint64_t>` pointers, and `Pool<int, uint32_t> *alias = &p;` with `Pool<int> p` is the same instance. No change under `src/` was needed.
- **`WideItem` for the plan's `Wide`:** `arena_test.cove` already declares `struct Wide`, a 32-aligned type; the 64-bit link's node is `WideItem`.
- **Rows folded to fit the test budget:** R1 and R2 are one test (`links_lead_through_a_list_and_a_copy_of_its_arena`), R3 and R4 another (`links_test_null_compare_and_write`); `four_items` returns only the head, the first `Item` being the empty arena's start (`a.mark()` before it). P3 and P4 are one test; P5 is three lines of `sizes()`, beside P6. P2's null handle reads `UINT64_MAX` in the P1 test, and its first handle's index 0 is checked in the 16-bit pool's loop; the 64-bit test checks the head's index, 2.
- **`[[exact]]` checks:** `test::equal<size_t>(c._id, 6)` is an error, since `test::equal`'s parameter is `[[exact]]`; the tests compare `_id` and `index()` in their own types, `test::equal<uint32_t>` and `test::equal<uint16_t>`.
- **The walk benchmark sums into a `long`:** the values 0 to 99,999 sum past `INT_MAX`, which an `int` sum would overflow.
- **`set_size`'s `Cost:`** says "a conversion and a store" where the plan gave `as_size`'s sentence for both.
- **`ref`'s comment on the integer subtract** went above the line, which with it passed 120 columns.
- **Debug build:** `cove test --filter arena_test::` and `pool_test::` pass with `build/debug_checked/cove` (ASan), and with the release build in debug, `--release` (five and two asserts skipped) and `--release --cflag -UNDEBUG`.
- **Probe (step 9):** as expected, register names aside. `ref4` reads `dword ptr [rcx + 4*rdx - 4]` and `[rcx + 4*rdx]`, `ref8` `qword ptr [rcx + 8*rdx - 8]` and `dword ptr [rcx + 8*rdx]`, `wide_ref8` `[rcx + 8*rsi - 8]` and `[rcx + 8*rsi]` without the `mov edx, esi`; `bump` is `mov rax, [rdi + 8]`, `mov ecx, esi`, `inc dword ptr [rax + 4*rcx - 4]`; `make_ref` is `sub`, `shr rsi, 2`, `lea eax, [rsi + 1]`. `pool4` and `pool16` are the step 1 baseline instruction for instruction, and `wide_pool16` is `pool16` without the zero-extension. On AArch64, `ref4` steps by `add x9, x8, x9, lsl #2` and `ldp w10, w9, [x9, #-4]`, `pool4` by `lsl #3` and `#-8`; the AArch64 probe is a copy of the project with `--target=aarch64-linux-gnu` in `[build]`'s `cflags`, since the C that cove writes for the host includes the host's target files.
- **Benchmarks (step 9):** medians of three runs each, Ryzen 9 7900, before and after: `Pool<int>::add, 100,000 items` 118,715 and 99,445 ns, 16% faster; `a walk of 100,000 handles` 97,964 and 98,144 ns, 0.2% slower, within the 3%. Why `add` got faster was not looked into; the only change on its path is that the new slot's id is set from the length read before `push`, where it was read again after it.
- **Manual check (hover and completion):** VS Code is not available to this run. Hover shows the type `cove check --index` records: for `docs/std/mem.md`'s `links.cove`, `arena.at(r)` in `sum` records `const struct Item * (const struct Arena *, struct Ref<struct Item, unsigned int>)`, `r` the type `struct Ref<struct Item, unsigned int>`, and `is_null` `bool (const struct Ref<struct Item, unsigned int> *)`; the members after `arena.` include `at`, `at_mut` and `ref`, and after a link `is_null`.
- **`docs/rationale/pools.md`** has no section of Cove beside its generated C, and this plan adds none: the plan lists only the Why, Cost and Not chosen additions.
- **`make test`:** 686 passed, none failed or skipped, after the chain was rebased onto main with matrix types (2026-12-18), with `PKG_CONFIG_PATH` naming the main tree's simdutf and `build/docs-venv` linked to the main tree's, so simdutf, `api-docs`, `api/examples` and the site ran.
- **Audit round 1, BLOCKING B1 (slot sizes of the 64-bit pool):** `docs/std/pool.md` said a slot is a multiple of 4 bytes, at least 4, and that a removed item's first 4 bytes hold the free link, and `docs/rationale/pools.md` the multiple of 4; a `_Slot<T, I>` is a union with an `I`, so with `uint64_t` handles both are 8. The three statements now name the handle's size, and `sizes()` pins `sizeof(_Slot<char, uint64_t>)` and `sizeof(_Slot<Triple, uint64_t>)` at 8 (invariant: a slot is `T`'s size rounded up to a multiple of `sizeof(I)`, at least `sizeof(I)`; the guide, the rationale and `sizes()` are its only readers, `Pool`'s own doc comment gives only the struct's size).
