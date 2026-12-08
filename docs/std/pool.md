# std::pool

[The standard library](README.md)

`std::pool` is pools and handles. `Pool<T>` keeps items in a grow-only array of slots and names each by a `Handle<T>`,
a 4-byte handle that copies freely, so a linked list or tree uses 4-byte links instead of 8-byte pointers. `add` reuses
the slots of removed items, the one removed last first. The slots are a [`List`](list.md), so a pool keeps a
`const Allocator *` from [std::mem](mem.md), and a zero-initialized pool is empty and allocates from `mem::heap`. `add`
returns an `Error` from [std::error](error.md) that the caller must use. `import std::pool;` gives these names as
`pool::name`, and passes on `size_t`, `uint32_t` and `Error`, so `pool::Error` and `e.failed()` need no other import.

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
        TreeNode *node = tree.at_mut(*link);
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

It prints:

```console
7 nodes of 12 bytes: 10 30 40 50 70 80 90
```

Removing an item frees its slot for the next `add` and moves no other item:

```cove
p.remove(h);                          // h's slot goes on the free list; h and its copies are now stale
Handle<Node> g, Error e = p.add(x);   // reuses h's slot: g == h is true, and p.at(h) reads x
```

| Name | What it is |
| --- | --- |
| `Handle<T>` | a typed link to an item in a `Pool<T>`, 4 bytes; its field is private, and a zero-initialized handle is the null handle |
| `Pool<T>` | a slot pool: the slots, a free list, a count and an allocator, 40 bytes on 64-bit targets; its fields are private, and a zero-initialized pool is empty |
| `Slot<T>` | internal: one slot, the item or, once removed, the link to the next free slot |
| `size_t`, `uint32_t`, `Error` | `stddef.h`'s, `stdint.h`'s and `std::error`'s own, passed on |

The methods of `Handle<T>` and `Pool<T>` are generic, so each module that uses them holds `static` copies (spec 8.5).
`add` is written `inline`, a hint: what to inline is the C compiler's choice. `[[inline]]` before a statement that calls
`p.add(x)` forces that one `add` and leaves the `push` inside it a hint; see
[Inlining where it pays](../from-c.md#inlining-where-it-pays). The costs are the work of each method's body.

| Method | Does | Cost | Result |
| --- | --- | --- | --- |
| `Pool<T>::make(alloc)` | an empty pool that allocates from `alloc`, or from `mem::heap` when it is null | a copy; a few stores | must use |
| `p.len()` | the items in use | a read of the count | must use |
| `p.at(h)` | the address of `h`'s item, read-only (`const T *`); a debug `assert` that `h` is in range | a read of the slots' pointer and an address computation; debug builds add a compare | must use |
| `p.at_mut(h)` | the address of `h`'s item, writable (`T *`); the same debug `assert` | as `at(h)` | must use |
| `p.add(x)` | `x` in the slot removed last, else in a new slot; its handle and success, or the null handle and the `Error` with the pool unchanged | a compare; reusing: a read of the free link, a store of `x` and two field updates; a new slot: a compare with `UINT32_MAX`, `List`'s `push` and a field update | must use |
| `p.remove(h)` | puts `h`'s slot on the free list; `h` and its copies become stale | a store of the link and two field updates; debug builds add a compare | |
| `p.free()` | gives the slots back, leaves the pool empty and reusable | `List`'s `free`, then two stores | |
| `h.is_null()` | whether `h` is the null handle | a compare | must use |
| `h.index()` | the index of `h`'s slot; `UINT32_MAX` for the null handle | a subtraction | must use |
| `h == g`, `h != g` | whether both name the same slot or both are null, through `ops::Eq`, which handles satisfy | a compare | must use |

A handle whose item was removed is stale. What it does after `p.remove(h)`:

| Then | Result |
| --- | --- |
| `p.at(h)` after an `add` reused the slot | the new item |
| `h == g`, for the new item's handle `g` | true |
| `p.remove(h)` after an `add` reused the slot | removes the new item |
| `p.at(h)` before any reuse | the removed item, spoiled: its first 4 bytes hold the free link, and C leaves the others unspecified |
| a write through `h` before any reuse | may change the free link: the free slots after it are then no longer listed, and while the link heads the free list, `add` takes the slot it names, live or free, if that is in range, else a new one |
| `p.remove(h)` again before any reuse | the slot is on the free list twice and the link to the free slots after it is lost, so those are no longer listed; later `add`s share the slot and then follow what was written into it, as in the row above, so they can overwrite a live item; `len()` is one too small, wrapping below 0 |

- Handles have no generation count. A handle whose item was removed reads the slot's current contents: the right type,
  a wrong value. Until `free()` it never reaches memory outside the pool, even when written through, since `add` reuses
  a free slot only when the free list names one inside the array. What it reads is not to be used: in a removed item a
  `bool` may be invalid, and a pointer or a handle garbage. Keep a removed handle out of your structure, as you would a
  freed pointer.
- `at(h)`, `at_mut(h)` and `remove(h)` check that `h` is in range with a debug `assert` only (the message names
  `List`'s `at` in `std::list`, or `at_mut` for `at_mut` and `remove`); `NDEBUG`, which a project's release build defines by default
  ([building programs](../build.md#coveproject)), removes it. In a release build the null handle, and any handle out of
  range (one from another pool or from before `free()` can be), reads or writes outside the slots, as an index out of
  range does.
- `at(h)` and `at_mut(h)` return a pointer into the slots, valid until the next `add`, which may grow and move them, or `free()`.
  Handles stay valid: find pointers again after an `add`, as `insert` does above.
- A failed `add` returns the null handle and `OUT_OF_MEMORY` (or the allocator's `Error`) and leaves the pool as it
  was. A pool holds at most `UINT32_MAX` slots.
- A slot is `T`'s size rounded up to a multiple of 4, at least 4 bytes. An over-aligned item type gets slots aligned for
  it, as in a `List`. The array never shrinks until `free()`.
- A pool has one owner, as a `List` does: copying the struct copies the block pointer, so only one copy may add, remove
  or be freed. Handles, unlike the pool, copy freely. `free()` leaves the pool empty and reusable, and a second
  `free()` does nothing.
- The allocator must outlive the pool. From an arena, the slots grow in place while they are the arena's latest
  allocation ([std::list](list.md) has the details).
- The pool has no `iter()`, which std's containers walk by ([Rules](README.md#rules-for-every-module)). A slot does
  not record whether it is in use, and recording it would cost every `add` and `remove`. Keep the handles in your
  structure, in a `List<Handle<T>>` when you need to walk them.
- `len()`, `at(h)`, `is_null()` and `index()` may be called on a `const` value; `at` returns a `const T *`, and
  `at_mut(h)`, on a pool that is not `const`, a `T *` ([the rules](README.md#rules-for-every-module)).
- `std::pool` has no `import c` line and adds no C file of its own.
