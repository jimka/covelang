---
depends-on: [std-error, std-mem, std-vec, generic-results, const-self]
---

# std::pool — Implementation Plan

## Overview

The standard library gets pool-relative links, in one module, `std::pool` ([lib/std/pool.cove](lib/std/pool.cove), new):

- **`Handle<T>`**, a 32-bit typed handle: the index of an item's slot in a pool, plus one, so a zero-initialized handle is the *null handle*. It copies freely, compares with `==`, and is resolved through its pool, `p.at(h)`.
- **`Pool<T>`**, a *slot pool*: a grow-only array of slots, kept in a `Vec`, with a *free list*, a chain of removed slots that `add` reuses. Removing an item never moves the others, so every handle to a live item stays valid.
- **`Slot<T>`**, one slot: the item, or, once removed, the link to the next free slot, in one union. Users never name it.

A linked list or tree whose links are `Handle<Node>` instead of `Node *` uses 4-byte links in place of 8-byte pointers, and the links stay correct when a node is copied, unlike self-relative references (NOTES.md "What is left" item 8). The work also adds one run test, the page `docs/std/pool.md` with its index line, and short additions to the tour, the rationale, From C to Cove, the README, CLAUDE.md, NOTES.md and ROADMAP.md. Neither the compiler nor the spec changes: this is a library-only change. The design was checked with a prototype of the module on the prototypes of `std::error`, `std::mem`, `std::mem::arena` and `std::vec` from the `std-vec` planning, built with the compiler from `main` at 8e643f7.[^prototype]

**Budget: 0 lines of `src/`.** `lib/std/pool.cove`: at most 70 lines of code (lines that are neither blank nor comments, braces included) and 120 lines in all. The prototype has 61 code lines and 106 in all. The test is about 215 lines, the docs page about 130.

---

## Decisions Made by the User

Made on 2026-11-22; not open, except what is marked as a plan choice (relabelled 2026-11-22).

1. Handles are 32-bit and typed, resolved through the pool (`p.at(h)`), and copy freely.
2. Slots have no generation counter, as in Goose. A *stale handle*, one whose item was removed, reads whatever now lives in its slot: the right type, a wrong value, never memory outside the pool. Handles stay 4 bytes and nothing is checked. The docs say so.
3. A container holds a `const Allocator *`; a null pointer means `mem::heap`, so a zero-initialized pool is empty and works.
4. Access is checked by a debug `assert` only, with nothing in a release build.
5. A failed allocation returns an `Error` (`OUT_OF_MEMORY`) that the caller must use; nothing aborts.
6. std style: methods over private fields (`len()`, not a public field); constants uppercase, types CamelCase, functions snake_case.
7. Plan choice, not the user's and open to change (relabelled 2026-11-22; the user was not asked): `add` keeps its bounds compare on the free list's head (decision "`add` checks the free list's head with one compare"), so decision 2's guarantee, never memory outside the pool, covers writes through stale handles and double removes too, at one compare per `add`.
8. Every std module whose API returns an `Error` passes it on: `std::pool` writes `export import std::error { Error };`, as `std::io` does, so `pool::Error` works and `e.failed()` needs no other import.

---

## Architecture Decisions

### Follow `std::vec`'s shape, and keep the slots in a `Vec`

`lib/std/pool.cove` is built as `lib/std/vec.cove` is (`plans/std-vec.md`, "Follow `std::string`'s shape"): a header comment, the listed re-exports `export import std::libc::stddef { size_t };` ([lib/std/string.cove:4](lib/std/string.cove#L4)) and `export import std::error { Error };` (user decision 8; the codes are then written `error::OUT_OF_MEMORY` and `error::STD`), private fields that start with `_`, a `static Self make(const Allocator *alloc)`, `const` methods where they only read, and a `free()` that leaves the container empty and reusable ([lib/std/string.cove:219](lib/std/string.cove#L219)). C headers come through `std::libc::<topic>` modules.

The slots are a `Vec<Slot<T>>`. Growth, the doubling policy, the null-means-heap rule, `make`, `free` and the debug `assert` of `at` all come from `Vec`, so `Pool` adds no allocation code of its own.[^on-vec] The docs page copies [docs/std/string.md](docs/std/string.md)'s layout, and the test copies [tests/run/std_string/main.cove](tests/run/std_string/main.cove)'s style.

### A handle holds its slot index plus one, so zero is null

```cove
struct Handle<T> {
    uint32_t _id;    // the slot's index plus one; 0 for the null handle
}
```

`Handle<T>` never stores a `T`; the parameter only makes `Handle<Node>` and `Handle<Edge>` different types. A zero-initialized handle (`Handle<Node> h = {};`) is null, so a zero-initialized node has null links, and no slot is wasted.[^plus-one]

| Item's slot | `_id` | `h.index()` | `h.is_null()` |
| --- | --- | --- | --- |
| (none: `{}`) | 0 | `UINT32_MAX` | true |
| 0 | 1 | 0 | false |
| 41 | 42 | 41 | false |

`index()` returns `_id - 1` in `uint32_t`, which wraps to `UINT32_MAX` for the null handle. `at` and `remove` instead compute the index as `(size_t)h._id - 1`, a 64-bit subtraction, so the C compiler folds the `- 1` into the address (`-8(%rcx,%rdx,8)`), and the null handle becomes `SIZE_MAX`, which `Vec::at`'s debug `assert(i < len)` rejects.[^size-t-index]

### A slot is a union of the item and the free link

```cove
struct Slot<T> {
    union {
        T _item;          // the item, while the slot is in use
        uint32_t _next;   // the id of the next free slot, 0 for none, once removed
    };
}
```

A slot is as large as `T`, or 4 bytes when `T` is smaller. Spec 8.2 allows the anonymous union in a generic struct, as `SmallVec` uses one. `Slot<T>` must be exported, since `Pool<T>`'s field names it, but its fields are private and the docs call it internal.

### The free list starts in the pool and reuses the last removed slot first

```cove
struct Pool<T> {
    Vec<Slot<T>> _slots;    // every slot ever used, in use or free; never shrinks
    uint32_t _free;         // the id of the first free slot, 0 for none
    uint32_t _len;          // the items in use
}
```

`remove(h)` writes the current `_free` into `h`'s slot as `_next` and makes `h._id` the new `_free`. `add(x)` takes the slot `_free` names, if any, and moves `_free` to that slot's `_next`; otherwise it pushes a new slot. So the slot removed last is reused first.[^lifo] A zero-initialized `Pool` has an empty `Vec`, no free slot and no items. A pool is 40 bytes on 64-bit targets.

| Steps, on a pool with slots 0–4 in use | Free list after (by slot) | Next `add` takes |
| --- | --- | --- |
| `remove` slot 2 | 2 | slot 2 |
| then `remove` slot 4 | 4, 2 | slot 4, then 2, then new slot 5 |
| `free()` | (empty, no slots) | new slot 0 |

### `add` checks the free list's head with one compare

```cove
if ((size_t)id - 1 < self._slots.len()) {    // id is self._free
```

`add` reuses the slot `_free` names only when it lies inside the array; otherwise it pushes a new slot. The same compare handles an empty free list (`_free` 0 becomes `SIZE_MAX`). This one compare on `add` is what makes user decision 2 hold for writes as well as reads (plan choice 7, not the user's): a write through a stale handle into a removed slot, or a second `remove` of one handle, can overwrite a free link. Without the check, a later `add` could then write an item at that garbage index, outside the array. With it, the worst outcome is two handles sharing one slot, a wrong value, and free slots the pool no longer reuses.[^guard] `at` and `remove` check nothing in release builds.

What a stale handle `h` does, after `p.remove(h)`:

| Then | Result |
| --- | --- |
| `p.at(h)` after an `add` reused the slot | the new item: test line 4 prints `20` through the stale handle |
| `h == g`, for the new item's handle `g` | true |
| `p.at(h)` before any reuse | the removed item, except its first 4 bytes, which hold the free link |
| write through `h` before any reuse | may change the free link: the next `add` still reuses the slot, and the one after it pushes a new slot if the link is out of range (test line 10), or shares a live slot if it is in range |
| `p.remove(h)` again | the slot is on the free list twice, so two later `add`s can share it, and `len()` is one too small |

A null handle, or a handle from another pool, is out of range: `at` and `remove` stop at `Vec::at`'s debug `assert`, and a release build reads or writes outside the array, as with an index out of range.

### Handles compare with `==` through `ops::Eq`

```cove
impl<T> ops::Eq for Handle<T> {
    bool equals(const Self *other) const { return self._id == other._id; }
}
```

`h == g` and `h != g` call it (spec 8.8), and a `Handle<T>` satisfies an `ops::Eq` bound. The trait impl for every instance lives in the generic's module, as spec 8.6 requires.[^eq]

### At most `UINT32_MAX` slots

`add` returns the null handle and `OUT_OF_MEMORY` when the pool already has `UINT32_MAX` slots, before it pushes, so an id never wraps to 0. The test cannot reach it, since it needs at least 16 GiB of slots.

### Methods that only read are `const`

With `const-self`, `Handle`'s `is_null()` and `index()`, `Eq`'s `equals`, and `Pool`'s `len()` and `at(h)` are `const`. `at` returns `T *` from a `const` receiver because `Vec::at` is `const` and returns a pointer into the block, as in C's shallow `const`.

---

## Public API

### `std::pool` (`lib/std/pool.cove`)

```cove
export import std::libc::stddef { size_t };
export import std::error { Error };

struct Handle<T> { uint32_t _id; }

impl<T> Handle<T> {
    bool is_null() const;
    uint32_t index() const;
}

impl<T> ops::Eq for Handle<T> {
    bool equals(const Self *other) const;
}

struct Slot<T> { union { T _item; uint32_t _next; }; }

struct Pool<T> { Vec<Slot<T>> _slots; uint32_t _free; uint32_t _len; }

impl<T> Pool<T> {
    static Self make(const Allocator *alloc);
    size_t len() const;
    T *at(Handle<T> h) const;
    (Handle<T>, Error) add(T x);
    void remove(Handle<T> h);
    void free();
}
```

`add` needs `plans/generic-results.md`, and the `const` methods need `plans/const-self.md`.

### What each function does and costs

Costs are for `gcc -O2`. Every function is generic, so each is a `static` copy in each module that uses it (spec 8.5), which the C compiler inlines. `std::pool` has nothing else to compile, so it adds no C file.

| Function | Does | Cost |
| --- | --- | --- |
| `Pool<T>::make(alloc)` | an empty pool that allocates from `alloc`; null means `mem::heap` | a copy; a few stores |
| `p.len()` | the items in use | inlined; a load |
| `p.at(h)` | the address of `h`'s item; debug `assert` that `h` is in range | inlined; an address computation from the slots' base. A step `h = p.at(h).next` is one load, with the base in a register |
| `p.add(x)` | `x` in the slot removed last, else in a new slot; its handle and success, or the null handle and the `Error`, pool unchanged | inlined; reuse: a compare, a load of the link, a store of `x`, two field updates; new slot: `Vec::push` and a compare against `UINT32_MAX` |
| `p.remove(h)` | puts `h`'s slot on the free list; `h` and its copies become stale | inlined; two stores and a decrement |
| `p.free()` | gives the slots back to the allocator, leaves the pool empty and reusable | `Vec::free`, then two stores |
| `h.is_null()`, `h.index()` | whether `h` is null; its slot index, `UINT32_MAX` for null | inlined; a compare; a subtract |
| `h == g`, `h != g` | same slot, or both null | inlined; a compare |

A handle is 4 bytes; a slot is `T`'s size, at least 4 bytes; the pool grows as `Vec` does, doubling from 4 slots.

---

## Internal Structure

### `lib/std/pool.cove`, in order

1. Header comment, three lines: `// std::pool: Handle<T>, a 32-bit typed handle, and Pool<T>, a grow-only array of slots with a free list, so that`, `// linked structures use 4-byte links that copy freely; see the standard library reference, docs/std/pool.md in the` and `// Cove repository. Slots have no generation count: a stale handle reads whatever now lives in its slot.`
2. Imports: `export import std::libc::stddef { size_t };`, `export import std::error { Error };` (with the comment `// Importers get pool::Error, the result of add, with its methods.`), `import std::mem { Allocator };`, `import std::ops;`, `import std::vec { Vec };`, `import std::libc::stdint;` (for `uint32_t` and `UINT32_MAX`).
3. `struct Handle<T>`, `impl<T> Handle<T>`, `impl<T> ops::Eq for Handle<T>`, `struct Slot<T>`, `struct Pool<T>`, `impl<T> Pool<T>`. Every declaration and function gets a `/** */` comment. There is no `static` helper function: a generic body may not call one (spec 8.1). `std::mem` and `std::vec` pass on `Error` too, but their lists leave it out, since a name bound by two imports of one file is an error even when both name the same declaration.

`Handle`'s methods are one statement each: `return self._id == 0;` and `return self._id - 1;`.

### `Pool<T>`'s methods

```cove
static Self make(const Allocator *alloc) { return (Self){ ._slots = Vec<Slot<T>>::make(alloc) }; }

size_t len() const { return self._len; }

T *at(Handle<T> h) const { return &self._slots.at((size_t)h._id - 1)._item; }

(Handle<T>, Error) add(T x) {
    uint32_t id = self._free;

    // id - 1 in size_t: the null id 0 becomes SIZE_MAX, so one compare skips both an empty free list and an id
    // that a write through a stale handle left out of range.
    if ((size_t)id - 1 < self._slots.len()) {
        Slot<T> *slot = self._slots.data() + (id - 1);
        self._free = slot._next;
        slot._item = x;
    } else {
        if (self._slots.len() == UINT32_MAX) {
            return (Handle<T>){}, (Error){ error::OUT_OF_MEMORY, error::STD };
        }

        Error e = self._slots.push((Slot<T>){ ._item = x });

        if (e.failed()) {
            return (Handle<T>){}, e;
        }

        id = (uint32_t)self._slots.len();
    }

    self._len++;

    return (Handle<T>){ id }, (Error){};
}

void remove(Handle<T> h) {
    self._slots.at((size_t)h._id - 1)._next = self._free;
    self._free = h._id;
    self._len--;
}

void free() {
    self._slots.free();
    self._free = 0;
    self._len = 0;
}
```

`self._slots.at(…)` returns a `Slot<T> *`, and `._item` and `._next` auto-deref it (spec 4.1). `slot._item = x` overwrites the free link that `self._free` has just read. `(Slot<T>){ ._item = x }` names the union member, so `-Wmissing-field-initializers` stays quiet. `free` resets `_free`, since a free link would name a slot that no longer exists.

---

## Ordered Implementation Steps

1. **Check the dependencies.** `test -f lib/std/error.cove && test -f lib/std/mem.cove && test -f lib/std/mem/arena.cove && test -f lib/std/vec.cove` must succeed. Read `lib/std/vec.cove`: `Vec<T>` must have `make(const Allocator *)`, `len() const`, `data() const`, `at(size_t) const`, `push(T)` returning `Error`, and `free()`. A scratch file with `struct B<T> { T x; } impl<T> B<T> { (T, bool) get() const { return self.x, true; } } int main() { const B<int> b = { 3 }; int v, bool ok = b.get(); return v - 3 + !ok; }` must build with `-Werror`. If any check fails, stop: `std-error`, `std-mem`, `std-vec`, `generic-results` and `const-self` must land first (frontmatter). Use `Vec`'s final names if they differ from these.
2. **Create `lib/std/pool.cove`** per Public API and Internal Structure. Check: `build/debug_checked/cove run` of `docs/std/pool.md`'s `tree.cove` (Documentation Impact), saved as a scratch file, prints `7 nodes of 12 bytes: 10 30 40 50 70 80 90` with the strict flags of `tests/run.sh` and `-Werror`.
3. **Check the traversal.** Do Verification's assembly check. If the loop holds more than one load per step, stop and report.
4. **Create `tests/run/std_pool/main.cove` and `expected.txt`** from the Addendum. Check: `make test` passes `run/std_pool`.
5. **Create `docs/std/pool.md`** and edit [docs/std/README.md](docs/std/README.md) (Documentation Impact). Check: `make test` compiles `tree.cove` from the page.
6. **Update the tour, rationale, From C to Cove, README, CLAUDE.md, NOTES.md and ROADMAP.md** (Documentation Impact). Check: `make test` passes; `grep -ln 'std::pool' README.md docs/tour.md docs/rationale.md docs/from-c.md CLAUDE.md NOTES.md ROADMAP.md docs/std/README.md` lists all eight files; `grep -n 'Idx32' NOTES.md` prints nothing.
7. **Count the budget.** `grep -cvE '^\s*$|^\s*//|^\s*/?\*' lib/std/pool.cove` is at most 70 and `wc -l < lib/std/pool.cove` at most 120. `git diff --stat main -- src docs/spec.md` is empty.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/pool.cove` |
| Create | `tests/run/std_pool/main.cove` |
| Create | `tests/run/std_pool/expected.txt` |
| Create | `docs/std/pool.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/from-c.md` |
| Modify | `README.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |
| Modify | `ROADMAP.md` |

---

## Expected Behaviour

All cases are unit-testable in `tests/run/std_pool/`, whose generated C compiles with `-pedantic-errors -Werror` and the other strict flags. The Addendum has the whole test. It declares `struct Node { Handle<Node> next; int value; }` and `struct TreeNode { Handle<TreeNode> left; Handle<TreeNode> right; int key; }`, and prints a list as the pool's `len()`, a colon, then each node as ` value@slot`. Its output, line by line:

| # | Code | Prints | Shows |
| --- | --- | --- | --- |
| 1 | `Pool<Node> p = {};`, `Handle<Node> head = {};`; `p.len()`, `sizeof(Handle<Node>)`, `sizeof(Node)`, `head.is_null()` | `0 4 8 1` | an empty zero-initialized pool; 4-byte handles; a zero handle is null |
| 2 | add 0 to 4 at the list's front, keeping 2's handle as `two` | `5: 4@4 3@3 2@2 1@1 0@0` | new slots in order |
| 3 | unlink 2, `p.remove(two)` | `4: 4@4 3@3 1@1 0@0` | removal |
| 4 | add 20 at the front; `head.index()`, `head == two`, `head != two`, `p.at(two).value` | `2 1 0 20` | reuse of slot 2; the stale `two` equals the new handle and reads 20 |
| 5 | unlink and remove 4, then 1 | `3: 20@2 3@3 0@0` | |
| 6 | add 30, 31, 32 at the front | `6: 32@5 31@4 30@1 20@2 3@3 0@0` | the slot removed last first (1, then 4), then a new slot 5 |
| 7 | `Handle<Node> none = {};` `none.is_null()`, `none.index()`, `none == (Handle<Node>){}` | `1 4294967295 1` | the null handle |
| 8 | `p.free(); p.free();` then `p.len()` | `0` | a second `free` does nothing |
| 9 | add 7, declaring the `Error` as `pool::Error`; its `index()` and value | `0 7` | after `free`, slots start at 0 again; `pool::Error` is `Error` |
| 10 | `Pool<int> q = {};` add 1 (`a`) and 2 (`b`); `q.remove(a)`; `*q.at(a) = 1000000;`; add 3 (`c`) and 4 (`d`); `c.index()`, `d.index()`, `q.len()`, `*q.at(b)`, `*q.at(c)`, `*q.at(d)` | `0 2 3 2 3 4` | the stale write overwrote slot 0's free link with 1000000; `c` still reuses slot 0, and `d` takes a new slot because the link is out of range; `b` is untouched |
| 11 | in a 1 MiB arena, `Pool<TreeNode>::make(&from_arena)`; insert 50, 30, 80, 10, 40, 70, 90 into a search tree; `t.len()`, `sizeof(TreeNode)`, the keys in order | `7 12: 10 30 40 50 70 80 90` | a tree in an arena pool; 12-byte nodes, against 24 with pointers |
| 12 | in a second 1 MiB arena, `Pool<int>` adds its `len()` until `add` fails; that `Error`'s `is(OUT_OF_MEMORY, STD)`, its handle's `is_null()`, then `ints.len()`, the last good handle's `index()` and item, `error::message(e)` | `1 1 262144 262143 262143 out of memory` | failure returns the null handle and `OUT_OF_MEMORY`, and leaves the pool as it was |

Line 4's `head != two` prints 0 because `head` is the new handle in `two`'s slot. Line 12's count is 1 MiB of 4-byte slots, which the slots' `Vec` reaches by growing in place at the arena's top.

The debug check of `at` cannot run in `tests/run/`, which expects exit status 0. It is checked by hand (Verification): a `Pool<int>` with one item, then `io::printf("%d\n", *q.at(none));` with `Handle<int> none = {};`, exits 134 from the failed `assert` of `Vec::at` in a debug build.

---

## Verification

- `make` then `make test`: all tests pass, including `run/std_pool` and the whole-file block of `docs/std/pool.md`.
- `tests/run/std_pool/main.cove` gives the same output with `--cflag -DNDEBUG --cflag -O2`, and with `--cc clang-18 --cflag -O1 --cflag -fsanitize=address,undefined --cflag -fno-sanitize-recover=all` (no report). The prototype passed both.
- The `at` misuse program of Expected Behaviour exits 134.
- **Assembly check:** `cove emit` a file with `[[gnu::noinline]] static long walk(const Pool<Node> *p, Handle<Node> h)` that sums `p.at(h).value` while `!h.is_null()`, stepping `h = p.at(h).next`, and a `main` that builds a 1000-node list and prints `walk(&p, head)`. Compile its `main.c` with `gcc -std=c2x -O2 -DNDEBUG -S` and with `clang-18 -std=c2x -O2 -DNDEBUG -S`. `walk` must load the slots' base once before the loop, and the loop must hold one load of the value and one load of the next handle, each addressed as base plus index times 8 minus a constant (`-8(%rcx,%rdx,8)`), besides a zero-extending `movl` and the null test. The prototype gave exactly this with both compilers.[^size-t-index]
- Budget: step 7.

---

## Documentation Impact

CLAUDE.md requires, for a new std module: its own `docs/std/` page and an index line, the README feature list, and the tour, rationale and From C to Cove where they cover it. The spec does not change. Each edit below is found by its words, since `std-error`, `std-mem` and `std-vec` edit the same lists first.

- **`docs/std/pool.md` (new)**, laid out as [docs/std/string.md](docs/std/string.md): the back link `[The standard library](README.md)`; an intro paragraph (`Pool<T>` keeps items in a grow-only array of slots and names them by `Handle<T>`, a 4-byte handle that copies freely, so a linked list or tree uses 4-byte links instead of 8-byte pointers; removed slots are reused, last removed first; the slots are a [`Vec`](vec.md), so the pool keeps a `const Allocator *` from [std::mem](mem.md), and a zero-initialized pool is empty and allocates from `mem::heap`; `add` returns an `Error` from [std::error](error.md) that the caller must use; `import std::pool;` gives the names as `pool::name` and passes on `size_t` and `Error`, so `pool::Error` and `e.failed()` need no other import); this whole-file example, which prints `7 nodes of 12 bytes: 10 30 40 50 70 80 90`:

  ```cove
  // tree.cove
  import std::io;
  import std::error { Error };
  import std::pool { Pool, Handle };

  /** A node of a binary search tree, linked by 4-byte handles into the tree's pool. */
  struct TreeNode {
      Handle<TreeNode> left;
      Handle<TreeNode> right;
      int key;
  }

  /** Adds key to the tree under root, the null handle while the tree is empty; the Error of a failed add. */
  Error insert(Pool<TreeNode> *tree, Handle<TreeNode> *root, int key) {
      Handle<TreeNode> added, Error e = tree.add((TreeNode){ .key = key });

      if (e.failed()) {
          return e;
      }

      // Found after add, which may move the slots and with them every TreeNode pointer; handles stay valid.
      Handle<TreeNode> *link = root;

      while (!link.is_null()) {
          TreeNode *node = tree.at(*link);
          link = key < node.key ? &node.left : &node.right;
      }

      *link = added;

      return e;
  }

  /** Prints the keys under h in order. */
  void print_in_order(const Pool<TreeNode> *tree, Handle<TreeNode> h) {
      if (h.is_null()) {
          return;
      }

      print_in_order(tree, tree.at(h).left);
      io::printf(" %d", tree.at(h).key);
      print_in_order(tree, tree.at(h).right);
  }

  int main() {
      Pool<TreeNode> tree = {};
      Handle<TreeNode> root = {};
      const int keys[] = { 50, 30, 80, 10, 40, 70, 90 };

      for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
          Error e = insert(&tree, &root, keys[i]);

          if (e.failed()) {
              io::printf("%s\n", error::message(e));
              return 1;
          }
      }

      io::printf("%zu nodes of %zu bytes:", tree.len(), sizeof(TreeNode));
      print_in_order(&tree, root);
      io::printf("\n");
      tree.free();

      return 0;
  }
  ```

  Then a fragment (a `cove` block with no file label) on removal:

  ```cove
  p.remove(h);                          // h's slot goes on the free list; h and its copies are now stale
  Handle<Node> g, Error e = p.add(x);   // reuses h's slot: g == h is true, and p.at(h) reads x
  ```

  Then tables: names (`Handle<T>`, `Pool<T>`, `Slot<T>` marked internal, `size_t` and `Error` passed on), and the methods of `Handle` and `Pool` with the Cost column of Public API and a Result column (`make`, `len`, `at`, `add`, `is_null`, `index` must use). Then the stale-handle table of the decision "`add` checks the free list's head with one compare". Then bullets:
  - Handles have no generation count. A handle whose item was removed reads the slot's current contents: the right type, a wrong value. It never reaches memory outside the pool, even when written through, because `add` reuses a free slot only when the free list names one inside the array. Keep a removed handle out of your structure, as you would a freed pointer.
  - `at(h)` and `remove(h)` check `h` with a debug `assert` only (the message names `Vec::at` in `std::vec`); `-DNDEBUG` removes it. The null handle, or a handle from another pool, is then an index out of range.
  - `at(h)` returns a pointer into the slots, valid until the next `add`, which may grow and move them, or `free()`. Handles stay valid; find pointers again after an `add`, as `insert` does above.
  - A failed `add` returns the null handle and `OUT_OF_MEMORY` (or the allocator's `Error`) and leaves the pool as it was. A pool holds at most `UINT32_MAX` slots.
  - A slot is `T`'s size, at least 4 bytes. Removed slots stay in the array and are reused; the array never shrinks until `free()`.
  - A pool has one owner, as a `Vec` does: copying the struct copies the block pointer, so only one copy may add, remove or be freed. Handles, unlike the pool, copy freely. `free()` leaves the pool empty and reusable, and a second `free()` does nothing.
  - The allocator must outlive the pool. From an arena, the slots grow in place while they are the arena's latest allocation ([std::vec](vec.md) has the details).
  - The pool has no iteration: a slot does not record whether it is in use, so keep the handles in your structure.
  - `len()`, `at(h)`, `is_null()` and `index()` may be called on a `const` value; `at` still returns a `T *`.
  - `std::pool` has no `import c` line and adds no C file.
- **[docs/std/README.md](docs/std/README.md)**: at the end of the Modules list, after the `std::vec` line, add `- [`std::pool`](pool.md), 32-bit typed handles and `Pool<T>`, a slot pool with a free list, for linked structures with 4-byte links.`
- **[docs/tour.md](docs/tour.md)**: in section 7, after the `- **Containers:**` bullet that `std-vec` adds, add: "- **Pools:** `import std::pool;` gives `Pool<T>` and `Handle<T>`, a 4-byte link to an item in the pool that copies freely: a list node holds `Handle<Node> next;` instead of `Node *next;`. `Handle<Node> h, Error e = p.add(node);` adds an item, `p.at(h)` is its address and `p.remove(h)` frees its slot for reuse. [The reference](std/pool.md) has the details." In section 10, the standard library line lists `std::pool` too.
- **[docs/rationale.md](docs/rationale.md), "The standard library"**: the first paragraph also lists `std::pool`, handles and slot pools. Add to **Why**: "`std::pool` gives linked structures 4-byte links: a `Handle<T>` is a slot index into a `Pool<T>`, so a list or tree node with two links shrinks from 24 to 12 bytes. Links of that size, measured as self-relative offsets, halved the memory of pointer-heavy structures and made a traversal 1.26 to 2.4 times faster when the halving brought the working set under the L3 cache, and no slower otherwise. A step through a handle is one load from the pool's base, which stays in a register. Unlike an offset from the link's own address, a handle stays correct when the node is copied." Add to **Not chosen**: "Self-relative references (`Rel32<T>`, an offset from the field's own address): copying the struct or calling a method on a temporary receiver breaks them silently, and Cove cannot forbid either (NOTES.md, 'Types that cannot be copied')." "Generation counters in handles and slots: they double a handle to 8 bytes and add a compare to every access; Goose has none either, and a stale handle reads a wrong value of the right type, inside the pool."
- **[docs/from-c.md](docs/from-c.md), C-patterns table**: after the row that `std-vec` adds for `Vec<int>`, add `| `struct node *next;` into an array of nodes, or `uint32_t next;` indexes with a hand-written free list | `Handle<Node> next;` into a `Pool<Node>`, `import std::pool;` | [The standard library](rationale.md#the-standard-library) |`.
- **[README.md](README.md)**, the standard library line of the feature list: lists `std::pool` too.
- **[CLAUDE.md](CLAUDE.md), "Decisions already made"**: in the Containers bullet that `std-vec` adds, replace its last sentence, "Pools and handles are a later plan (`std-pool`).", with: "Pools (user decisions, 2026-11-22): `std::pool` (`lib/std/pool.cove`) holds `Handle<T>`, a typed 32-bit handle whose private `_id` is the slot index plus one, so a zero-initialized handle is null, compared through `impl<T> ops::Eq for Handle<T>`, and `Pool<T>`, a `Vec<Slot<T>>` (`Slot<T>` a union of the item and the next free id) with a free list headed by `_free` that `add` reuses last removed first; no generation counters, so a stale handle reads the slot's current item, and `add` reuses a free slot only when its id is inside the array, so stale writes and double removes never reach outside it; `at(h)` and `remove(h)` index with `(size_t)h._id - 1` through `Vec::at`, checked by its debug `assert` only; `add` returns `(Handle<T>, Error)`, `OUT_OF_MEMORY` at `UINT32_MAX` slots or when the `Vec` cannot grow; `std::pool` passes on `Error`." (Relabelled 2026-11-22: only what the remaining user decisions say is recorded as the user's; the rest, `add`'s compare among it, is marked as plan choices; see Implementation Notes.)
- **[NOTES.md](NOTES.md)**: in the status paragraph, after the `std::vec` sentence that `std-vec` adds, add "`std::pool` has 32-bit typed handles and slot pools." Update the test count in that paragraph to the total `make test` reports. In "What is left", item 8 ("Types that cannot be copied"), replace "(`Idx32<T>`, used as `pool.at(h)`)" with "(`std::pool`'s `Handle<T>`, used as `pool.at(h)`)". Add a row to the plan table for this plan when it is merged.
- **[ROADMAP.md](ROADMAP.md)**: the "Today std holds" line lists `std::pool`. In the tier 1 row of `std::vec`, `std::map`, `std::set`, after the sentence `std-vec` adds, add "`std::pool` (`Handle<T>`, `Pool<T>`) is planned in `plans/std-pool.md`."

No existing page refers to a renamed or removed name.

---

## Potential Challenges

- **`(size_t)h._id - 1` must stay 64-bit in `at` and `remove`.** In `uint32_t` the C compiler must wrap the subtraction, which costs one more instruction per step; `index()` alone uses `uint32_t`.
- **`at(h)`'s pointer dies at the next `add`.** The test's `insert` and the docs' `insert` find the link after `add`; code that holds a `T *` across an `add` reads freed memory when the slots grow.
- **`std-vec` may finish with other names** for `Vec`'s methods. Step 1 reads `lib/std/vec.cove`; use its names.
- **`slot._item = x` must come after `self._free = slot._next`:** the item overwrites the link.
- **Test line 12's 262144** depends on `std::mem::arena` growing the topmost block in place, as `plans/std-vec.md`'s arena row does. Fix the expected text only after checking that the slots grew in place.
- **`failed()` needs only `import std::pool;`**, which passes on `Error` with its impl (spec 2.2, 3.5); the test and the docs example still import `std::error` for `error::message` and the codes.

---

## Critical Files

- `plans/std-vec.md` and `lib/std/vec.cove` once landed: `Vec<T>`'s methods, the module shape this plan follows, and `Vec::at`'s debug `assert`.
- [lib/std/string.cove](lib/std/string.cove): the module shape, listed re-export, `_` private fields and the reusable `free()`.
- `plans/std-mem.md`, `plans/std-error.md`: `Allocator`, `mem::heap`, `arena.allocator()`, `Error`, `OUT_OF_MEMORY`, `STD`, and the convention of values first.
- `plans/generic-results.md` and `plans/const-self.md`: `(Handle<T>, Error) add(T x)` in a generic impl, and trailing `const` methods, including `ops::Eq`'s.
- [docs/spec.md](docs/spec.md) sections 8.1–8.8 (generic functions and structs, anonymous members, copies, generic trait impls, operator traits) and 4.1 (auto-deref).
- [docs/std/string.md](docs/std/string.md) and [docs/std/README.md](docs/std/README.md): the page layout and the index.
- [tests/run/std_string/main.cove](tests/run/std_string/main.cove) and [tests/run.sh](tests/run.sh): test style, the strict C flags (line 31) and how doc blocks are compiled.

---

## Non-Goals

- **Generation counters:** user decision 2.
- **A separate array-plus-handles type with no free list:** a `Pool` that never removes is that type; its only extra cost is one compare per `add` and 8 bytes of fields.
- **Iterating over the items:** a slot does not record whether it is in use.
- **More methods** (`reserve`, `clear`, compaction, shrinking, a handle made from a raw index): each waits for a user.
- **Handles into a `Vec`, an arena or raw memory**, byte-offset handles, and 16- or 64-bit handles.
- **Self-relative references:** NOTES.md "What is left" item 8.
- **Item types aligned above `max_align_t`:** `Vec::reserve` rejects them at compile time.

---

## Addendum: Test Files

### `tests/run/std_pool/main.cove`

```cove
import std::io;
import std::error { Error, OUT_OF_MEMORY, STD };
import std::mem { Allocator };
import std::mem::arena { Arena, GUARD_SIZE };
import std::pool { Pool, Handle };

/** A node of a singly linked list. */
struct Node {
    Handle<Node> next;
    int value;
}

/** A node of a binary search tree. */
struct TreeNode {
    Handle<TreeNode> left;
    Handle<TreeNode> right;
    int key;
}

/** Adds value at the front of the list that head starts, moving head to the new node; the Error of a failed add. */
static Error push_front(Pool<Node> *p, Handle<Node> *head, int value) {
    Handle<Node> h, Error e = p.add((Node){ *head, value });

    if (!e.failed()) {
        *head = h;
    }

    return e;
}

/** Prints the pool's item count, then each value of the list from head with its slot index. */
static void print_list(const Pool<Node> *p, Handle<Node> head) {
    io::printf("%zu:", p.len());

    for (Handle<Node> h = head; !h.is_null(); h = p.at(h).next) {
        io::printf(" %d@%u", p.at(h).value, h.index());
    }

    io::printf("\n");
}

/** Adds key to the tree under root; the Error of a failed add. */
static Error insert(Pool<TreeNode> *t, Handle<TreeNode> *root, int key) {
    Handle<TreeNode> added, Error e = t.add((TreeNode){ .key = key });

    if (e.failed()) {
        return e;
    }

    Handle<TreeNode> *link = root;    // found after add, which may move the slots

    while (!link.is_null()) {
        TreeNode *n = t.at(*link);
        link = key < n.key ? &n.left : &n.right;
    }

    *link = added;

    return e;
}

/** Prints the keys under h in order. */
static void print_in_order(const Pool<TreeNode> *t, Handle<TreeNode> h) {
    if (h.is_null()) {
        return;
    }

    print_in_order(t, t.at(h).left);
    io::printf(" %d", t.at(h).key);
    print_in_order(t, t.at(h).right);
}

int main() {
    Pool<Node> p = {};
    Handle<Node> head = {};

    io::printf("%zu %zu %zu %d\n", p.len(), sizeof(Handle<Node>), sizeof(Node), head.is_null());

    Handle<Node> two = {};

    for (int i = 0; i < 5; i++) {
        if (push_front(&p, &head, i).failed()) {
            return 1;
        }

        if (i == 2) {
            two = head;
        }
    }

    print_list(&p, head);

    Handle<Node> three = p.at(head).next;
    p.at(three).next = p.at(two).next;
    p.remove(two);
    print_list(&p, head);

    if (push_front(&p, &head, 20).failed()) {
        return 1;
    }

    io::printf("%u %d %d %d\n", head.index(), head == two, head != two, p.at(two).value);

    Handle<Node> four = p.at(head).next;
    p.at(head).next = p.at(four).next;
    p.remove(four);
    Handle<Node> one = p.at(three).next;
    p.at(three).next = p.at(one).next;
    p.remove(one);
    print_list(&p, head);

    for (int v = 30; v <= 32; v++) {
        if (push_front(&p, &head, v).failed()) {
            return 1;
        }
    }

    print_list(&p, head);

    Handle<Node> none = {};
    io::printf("%d %u %d\n", none.is_null(), none.index(), none == (Handle<Node>){});

    p.free();
    p.free();
    io::printf("%zu\n", p.len());

    Handle<Node> first, pool::Error e = p.add((Node){ .value = 7 });    // the re-export: e takes Error values below

    if (e.failed()) {
        return 1;
    }

    io::printf("%u %d\n", first.index(), p.at(first).value);
    p.free();

    Pool<int> q = {};
    Handle<int> a, Error ea = q.add(1);
    Handle<int> b, Error eb = q.add(2);

    if (ea.failed() || eb.failed()) {
        return 1;
    }

    q.remove(a);
    *q.at(a) = 1000000;    // a write through a stale handle: it overwrites the removed slot's free-list link
    Handle<int> c, Error ec = q.add(3);
    Handle<int> d, Error ed = q.add(4);

    if (ec.failed() || ed.failed()) {
        return 1;
    }

    io::printf("%u %u %zu %d %d %d\n", c.index(), d.index(), q.len(), *q.at(b), *q.at(c), *q.at(d));
    q.free();

    Arena arena, Error reserved = Arena::reserve(GUARD_SIZE);

    if (reserved.failed()) {
        return 1;
    }

    Allocator from_arena = arena.allocator();
    Pool<TreeNode> t = Pool<TreeNode>::make(&from_arena);
    Handle<TreeNode> root = {};
    const int keys[] = { 50, 30, 80, 10, 40, 70, 90 };

    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        if (insert(&t, &root, keys[i]).failed()) {
            return 1;
        }
    }

    io::printf("%zu %zu:", t.len(), sizeof(TreeNode));
    print_in_order(&t, root);
    io::printf("\n");
    arena.release();

    Arena small, Error reserved_small = Arena::reserve(GUARD_SIZE);

    if (reserved_small.failed()) {
        return 1;
    }

    Allocator from_small = small.allocator();
    Pool<int> ints = Pool<int>::make(&from_small);
    Handle<int> last = {};

    for (;;) {
        Handle<int> h, Error added = ints.add((int)ints.len());

        if (added.failed()) {
            io::printf("%d %d ", added.is(OUT_OF_MEMORY, STD), h.is_null());
            e = added;
            break;
        }

        last = h;
    }

    io::printf("%zu %u %d %s\n", ints.len(), last.index(), *ints.at(last), error::message(e));
    small.release();

    return 0;
}
```

### `tests/run/std_pool/expected.txt`

```text
0 4 8 1
5: 4@4 3@3 2@2 1@1 0@0
4: 4@4 3@3 1@1 0@0
2 1 0 20
3: 20@2 3@3 0@0
6: 32@5 31@4 30@1 20@2 3@3 0@0
1 4294967295 1
0
0 7
0 2 3 2 3 4
7 12: 10 30 40 50 70 80 90
1 1 262144 262143 262143 out of memory
```

---

## Notes

[^prototype]: The prototype was `lib/std/pool.cove` as described here, with two changes the compiler at 8e643f7 needs: `add` took an output parameter (`Error add(T x, Handle<T> *out)`), since a generic function cannot yet return several values, and no method was `const`. It ran in a copy of `lib/` through `COVE_HOME`, on the `std-vec` planning's prototypes of `std::error`, `std::mem`, `std::mem::arena` and `std::vec` (the version with private fields and `len()`/`data()`). The Addendum's test, with each `add` rewritten to the output-parameter form and `const Pool<…> *` parameters made non-`const`, printed the Addendum's `expected.txt` with gcc 13.3 under every strict flag of `tests/run.sh` except `-Wcast-qual` (which only the prototype `Vec`'s missing `const` tripped), with `-O2 -DNDEBUG`, and with clang 18 under ASan and UBSan. The docs example, in the same form, printed its line and built with `-Werror` and the strict flags. A non-generic function returning `(Handle<TreeNode>, Error)` destructured into `Handle<TreeNode> added, Error e = …;` parsed and ran, so the generic type in a destructuring declaration is not a parser problem. `struct Node { Handle<Node> next; int value; }`, which names an instance of a generic over the struct being declared, compiled and is 8 bytes, and the phantom type parameter of `Handle<T>` was accepted. The prototype imported `std::error` without `export`; passing `Error` on with a listed `export import`, with `e.failed()` then working through the re-export alone, was checked by `plans/std-io-errors.md`'s prototype of `std::io`.

[^on-vec]: Building directly on the allocator would repeat `Vec`'s growth, its overflow test, its `grow()` call and its `free`, about 30 lines. A free list kept in a separate index array would add 4 bytes per slot, the memory the module exists to save; the union adds nothing for any `T` of at least 4 bytes.

[^plus-one]: Two other null values were considered. Reserving slot 0 wastes one `T` per pool and makes the first `add` special. `UINT32_MAX` as null leaves a zero-initialized handle naming slot 0, a live item, so a node made with `{}` would link to the pool's first item. Storing the index plus one costs nothing at the access: `-8(%rcx,%rdx,8)` addresses the slot directly.

[^size-t-index]: Measured on the prototype's `walk` loop. With `h._id - 1` in `uint32_t`, gcc emitted `leal -1(%rsi), %eax` before the address computation and clang `decl %esi`, one more instruction on the loop's dependency chain. With `(size_t)h._id - 1` both folded it into the address: gcc `movl %esi, %esi; leaq -8(%rdi,%rsi,8), %rax`, clang `movl %esi, %edx; movslq -4(%rcx,%rdx,8), %rsi; …; movl -8(%rcx,%rdx,8), %esi`. The `movl` zero-extends the 32-bit handle. A self-relative link (`Rel32<T>`) compiled to `movslq (%rbx), %rdx; add %rdx, %rbx`; the handle step is the same one load, with the pool's base held in a register.

[^lifo]: Reusing the slot removed last needs only the one `_free` field and touches a slot that is likely still in cache. A first-in, first-out list would need a tail field too, and spreads reuse across the array.

[^guard]: Checked on the prototype. With the compare replaced by `if (id != 0)`, the test's line-10 sequence (a write through a stale handle into a removed slot of a `Pool<int>`) made the second `add` write at slot 999999 of a 2-slot array, and clang's AddressSanitizer reported a SEGV in `Pool::add`. With the compare, it prints `0 2 3 2 3 4` and ASan is silent. The compare is on `add`'s path only, never on `at`; it keeps user decision 2 ("never memory outside the pool") true for writes through stale handles and double removes, which would otherwise corrupt the free list.

[^eq]: A public id field, or comparing `h.index() == g.index()`, would break the private-field rule or read awkwardly. The impl is 3 lines, gives `==` and `!=` the C meaning on the id, and lets generic code bounded by `ops::Eq` take handles. Spec 8.8 lowers `h == g` to `equals(&h, &g)`, inlined to one compare.

---

## Implementation Notes

- **The user's answers of 2026-11-22.** *Relabel*, asked about choices recorded as the user's though the user was not asked: "Keep the choices, but mark them as plan choices in the plans and CLAUDE.md, so they stay open to change. Bookkeeping only, done on the phase 7-9 branches." Here that is decision 7, `add`'s compare, marked in the decisions, in the architecture text that leaned on it and in the CLAUDE.md bullet; the footnote that quoted decision 2 as "never memory corruption" now quotes its words. The choice is unchanged. *"Yes to all three."*, to questions from std-vec's report: two are CLAUDE.md corrections, made here in a commit of their own (`grow`'s form is a plan choice, while the separate growth path with no escaping `self` stays the user's, and generic copies are `static inline` when the generic is written `inline`); the third concerns another plan.
- **No inlining or registers promised.** Where the plan's text or cost rows say "inlined" or "in a register", std-vec's outcome replaces it: the docs state the work of each method's body.
- **`uint32_t` is passed on.** The plan imports `std::libc::stdint` plainly, but `index()` returns a `uint32_t`, and a std module passes on the types its API returns (user decision of 2026-11-22 in std-mem, `docs/std/README.md`). The module writes `export import std::libc::stdint { uint32_t };`, which gives it `UINT32_MAX` too.
- **The page corrects the plan's facts.** A slot is the item's size rounded up to a multiple of 4, not "`T`'s size, at least 4 bytes" (a 6-byte item takes 8). A handle from another pool can be in range. The guarantee of decision 2 is for the handle itself and lasts until `free()`: an older handle is then out of range, and a pointer or handle read from a removed item is garbage. A removal through a stale handle after a reuse removes the new item, a row the table lacked, and `len()` can wrap below 0. An out-of-range free link is followed once the array has grown past it. The rationale's figures are the research report's: it measured self-relative links, not handles, found them slower for some structures, and had 1.26 times at 64 MB, above the L3 cache, so "no slower otherwise" is dropped.
- **CLAUDE.md's bullet.** Pools get a bullet of their own after Containers, whose sentence on a later plan is dropped: the plan's text would have stood between the containers' decisions and their plan choices. ROADMAP.md says what `std::pool` has in place of "is planned in", which the implemented move makes stale.
- **The tests.** The Addendum's rows and output are unchanged and come first; its `main` is split into one function per group, as `tests/run/std_vec` is, and its loops are bounded, so that they end on a broken library. 18 lines follow for what the page says beyond them (stale removes and writes, the free link at the end of the array, a failing and moving allocator, `free` with a free list, sizes, the `ops::Eq` bound, the passed-on names). `tests/diagnostics/std_pool_must_use` and `tests/project/test_std_pool.sh` (the debug `assert`s, typed handles, the alignment limit, no C file, only `uint32_t` of `stdint.h` passed on) follow std-vec's. 43 broken copies of the module each fail one of the three. The page's example and the tests have the blank line before `return` that the conventions ask for.
- **Manual checks** (Verification), on the final code with gcc 13.3 and clang 18. The run test prints its expected output without a diagnostic under the strict flags at `-O2`, with and without `NDEBUG`, and under both compilers' ASan and UBSan. The null-handle program exits 134. `walk` loads the base once and has one load of the value and one of the next handle per step in both compilers, as the plan's footnote shows. The limit, which no test reaches, was run by hand with both compilers: in a 16 GiB reservation with the length set to `UINT32_MAX - 1`, `add` gives index 4294967294, the next one the null handle and `OUT_OF_MEMORY`, and a removed slot is still reused.
- **`add` at several call sites** (reported as a question, nothing changed). `gcc -O2` inlines `add` at one site and calls it at two, where clang inlines it. Both compilers inline `at` and `remove` at 20 sites at `-O2 -DNDEBUG`. Median user seconds of 5 runs at `-O2 -DNDEBUG` (400 million `add`s, 8-byte `Node` or a 32-byte item written `(Big){ .a = i, .d = i }` unless the row says otherwise; churn is `at`, `remove`, `add` in two loops over 1024 live items), as written and with `inline` written on `add` in a scratch copy:

  | Program | gcc | gcc, `inline` | clang | clang, `inline` |
  | --- | --- | --- | --- | --- |
  | `Node`, one loop | 0.781 | 0.801 | 0.806 | 0.842 |
  | `Node`, two loops | 2.009 | 0.801 | 0.808 | 0.800 |
  | `Node`, churn | 3.339 | 1.005 | 1.492 | 1.481 |
  | 32 bytes, one loop | 7.298 | 7.322 | 0.899 | 0.899 |
  | 32 bytes, two loops | 4.862 | 7.396 | 0.867 | 0.901 |
  | 32 bytes, churn | 4.324 | 4.723 | 1.591 | 1.586 |
  | 32 bytes, two loops, `(Big){ i, i, i, i }` | 2.467 | 0.826 | 1.003 | 1.049 |
  | 32 bytes, two loops, `(Big){ .d = i }` | 4.993 | 4.547 | 0.863 | 0.928 |

  The hint would make the 8-byte cases 2.5 and 3.3 times faster with gcc, while for a 32-byte item it depends on how the argument is written: two loops are 3.0 times faster with every field set, 1.1 times faster with the last alone and 1.5 times slower with the first and last. In the last case one loop is as slow without the hint: gcc's inlined loop stores the argument on the stack in 8-byte parts and loads it back in 16-byte ones.
- **Audit round 1's fixes**, with their invariants; the module is unchanged.
  - *The tests sit on each rule's boundary*: the null handle equals only itself; a free link is in range only below the slots' count, not their capacity; `add` keeps an out-of-range link, also when it fails; `free` keeps the allocator. `at`, `remove` and `add` read these rules, and no code changed. The stronger test caught the audit's seven broken copies before anything else was touched.
  - *A second remove overwrites the only link to the free slots after it*: the page's row says that they are lost and that a live item can be overwritten, which the plan's table lacks. It is read by the page only; decision 2 still holds, as the overwrite is inside the array.
  - *A step through a handle reads the slots' pointer and the link*: the plan's "one load" holds where the C compiler keeps the pointer in a register, which the docs don't promise. It is read by the rationale's Why and Cost and the page's cost row, which now agree.
- **The advisories of rounds 1 and 2**, fixed at convergence as the user decided for this run, with their invariants; the module is unchanged.
  - *The page claims of a removed item only what C gives*: the link's 4 bytes, the others unspecified, and values that may be invalid. The test row that read the other bytes is gone. The two rows on a spoiled link say "no longer listed" and that the link is followed while it heads the list.
  - *Only `uint32_t` of `stdint.h` is passed on*, which the project test checks.
  - *CLAUDE.md's bullet lists only the plan's choices as such*: the passed-on C names, which follow the rule in the Memory bullet, left it.
  - *Wording and layout*: "on 64-bit targets" in the rationale, the tour's blank line, a test parameter's name, a null check in the test, and the timing note no longer says what gcc does at `-O1`.
  - *Left*: a test row for a free link further than one past the last slot. The reviewer calls the broken copy it would catch contrived and the row optional; the row at the boundary pins the rule, and another would need more test machinery.
- **The final round's advisories**, not reviewed again: the timings have the two further literals and no longer present the 32-byte slowdown as general. Left: three broken copies the reviewer calls contrived, with no change required (`==` on the id's low bits, a range check with a hole one past the end, and the `UINT32_MAX` limit, which is checked by hand), and CLAUDE.md's Containers bullet, which still describes `grow`'s form before labelling it a plan choice, since the approved correction allowed no other wording change (reported as a question).
- **Budget.** `src/` and the spec are unchanged. `lib/std/pool.cove` has 61 code lines of 70 and 110 lines of 120. The run test is longer than the plan's estimate of 215 lines, for the added rows.
