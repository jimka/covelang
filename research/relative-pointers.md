# Relative pointers: which base, which form, and what they cost in Cove

Date: 2026-12-15; sections 5.6 and 8.1 to 8.3 added on 2026-12-16. Scope: whether Cove should have 32-bit relative pointers as a language feature, a std type, both,
or not at all, and in what form. It answers open question 5 of [Goose performance](goose-performance.md) (section 8),
which asked whether self-relative references deserve language support. It starts from a prototype the user brought
from work (`relptr.h`, `demo.c`, `bench.c`, `codegen.c` and `results.txt`), described in section 1.

Section 1 says what the prototype adds to the earlier findings. Section 2 compares the bases. Section 3 probes what a
library type can do in Cove today and gives the smallest language rules. Section 4 covers the copy trap. Section 5 gives
the code clang 20 makes for each form and the workloads for timing. Section 6 covers prior art, and section 7 the fit
with the rest of Cove. Sections 8 to 10 give the recommendation, what it cannot fix and the questions for the user.

The probes, the rebuilt prototype and the new workloads are in the session's scratchpad
(`/tmp/claude-1000/s/693183171830/scratchpad/`), which a reboot clears. Their code and output are quoted here. The
Cove probes ran on `build/debug_checked/cove`, built at 04:41 after the last change under `src/` (04:26). The
timings of sections 5.5 and 5.6 were made afterwards, by the main session, with the programs of section 5.4 and a
segmented mode added to the prototype.

## Summary

- **The base decides everything else.** Four bases were compared:
    - **self:** the field's own address;
    - **region:** the field's address masked to a 4 GiB-aligned region;
    - **cage:** a global base;
    - **explicit:** a pool or arena passed by the code, as `Handle<T>` does today.
- **Only the cage and explicit bases survive every copy.** A self-relative link breaks on any copy of its holder, even
  a copy to another slot in the same region. A region-relative link survives copies inside its region, but breaks on
  a copy to the stack, the heap, a by-value parameter or a return. Section 2.2 has the measured matrix.
- **A base in a register costs least on the pointer chase.** For a `Handle<T>` with 8-byte slots, clang 20 folds the
  decode into the next load's addressing mode, `[base + id*8 - 8]`. It does the same for an arena-relative `Ref<T>`
  in 4-byte units, `[base + off*4]`. A self-relative link adds one or two adds to every step of the chase. A
  region-relative link adds an `or` there. Timed on a list that stays in L1, `Handle<T>` and `Ref<T>` take 1.15
  times as long as a pointer, and the other 32-bit forms 1.32 to 1.38 times.
- **Halving the links pays wherever the data outgrows a cache.** Every 4-byte form about halves the time of a
  list that then fits in L1. On a 4M-node tree beyond the L3, the build is 32% faster and the search 15 to 18%
  (section 5.5).
- **Segments do not get around the size limit cheaply.** A link whose top bits pick its base from a table takes
  2.87 times as long as a pointer on a list in L1. On the list where halving should help, it takes 1.14 times as
  long. It never beat pointers on time. Its 32 bits reach no further than a one-base link's, so it saves no memory
  that such a link does not (section 5.6).
- **Encoding is where relative links cost.** In the prototype's model, the compiler encodes on every store and decodes
  with a null test on every load. That doubles the instructions of an LRU loop, from 104 to between 173 and 202.
  The same LRU written with handles in locals, in Cove, takes 113 (`Handle<T>`) and 119 (`Ref<T>`). This explains
  Goose's finding that self-relative links were 1.5x slower on its LRU. Timed in cache, the self-relative and
  region LRU take 2.8 times as long as `abs64`, the cage 1.5 times, and `Handle<T>` and `Ref<T>` 1.1 times.
- **A library type cannot make a self-relative link safe in Cove.** A copy, a temporary receiver, a by-value
  parameter and a promoted method on a temporary all silently break it (section 3.1). `ops::Eq` on offsets gives
  wrong answers. Making the trap a compile-time error needs types that cannot be copied. Such types could then never
  be a type argument of `List`, `Pool` or `sort`, since those copy `T`. C code and `memcpy` would still copy them
  freely.
- **Two languages put relative pointers in and took them out:**
    - **Jai** removed them, saying they "had too many downsides to having them built in automatically".
    - **Odin** replaced `#relative` with the library package `core:relative`.
    - **Zig** closed its "pinned structs" proposal as not planned in April 2026.
- **Recommendation: a std type, no language feature now.**
    - **Keep** `Handle<T>` for pools of one type.
    - **Add** `Ref<T>` to `std::mem::arena`: a 32-bit offset from the arena's start in 4-byte units, plus one, reaching
      16 GiB, with 0 as null. It copies freely, survives relocation of the whole arena, and allows any number of
      arenas. `Arena` itself does not change (section 8.2).
    - **Make both one-field structs,** not typedefs. That makes links to different types different types at no run-time
      cost (section 8.1).
    - **Offer the wider path from the start,** as the user leans (section 8.3). A structure past 4G objects or 16 GiB
      takes the same types over a 64-bit index, and plain pointers stay the third path.
    - **Do not adopt** self-relative, region-relative or segmented forms.
    - **Keep the based field as the one language form worth revisiting:** a field whose base is a named global,
      copy-safe, as Goose's `in pool` and MSVC's `__based` are. Decide it on the compiler port's evidence.
- **For the most common case, nothing changes:** a `T *` field stays 8 bytes and means what C says. Code that opts in
  writes `a.at(n.next).key` instead of `n.next.key`, and `n.next = a.ref(m)` instead of `n.next = m`.

## 1. What the new prototype adds

`relptr.h` writes the field type as `PTR(T)` and its decode and encode as `GET(f)` and `SET(f, p)`. The idea is that
a compiler would insert these on every load and store of a field of that type, so locals stay ordinary pointers. A
`-D` flag picks one of four modes, with null as offset 0 in every relative mode:

| Mode | Field | Target |
| --- | --- | --- |
| `abs64` | `T *` | the pointer |
| `self32` | `int32_t` | `&field + off` |
| `region32` | `uint32_t` | `(&field & ~(4 GiB - 1)) \| off`, in 4 GiB-aligned regions of 4 GiB |
| `cage32` | `uint32_t` | `cage_base + off`, a global, as V8 and HotSpot do |

What it adds to [Goose performance](goose-performance.md), section 5c:

- **Two new bases.** The earlier work measured only self-relative `Rel32<T>` and recommended pool-relative handles.
  The region and cage modes are new, and so is the comparison of all four in one harness.
- **Relocation.** `demo.c` copies a region's bytes to a new address and searches the tree there with no fix-up. The
  cage mode must rebase its global first. The earlier report did not test this.
- **New numbers.** `results.txt` holds three rounds with gcc `-O2 -march=native` on the user's work machine. That
  machine is not the Ryzen 9 7900 of this report: its `list-tiny` takes 1.33 ns per node with pointers in every
  round, against 0.85 here with the same gcc build. The earlier report used gcc 13 `-O2` and clang 18 on this
  machine.

Where they agree with the earlier findings:

- **Memory is halved:** 128 against 256 MB for the large list, 48 against 96 MB for the tree.
- **The decode is a few instructions:** 2 to 5 before, 2 to 5 again under clang 20 (section 5.1).
- **Speed is equal or better when the halving moves the working set into a faster cache.** In `list-small`, 4096
  nodes take 64 KB with pointers and 32 KB with 4-byte links. A 32 KB L1 data cache, as the Ryzen 9 7900 has, holds
  the relative list and not the absolute one. That gives 1.57 against 2.40 ns per node.
- **The decode costs when everything already fits:** `list-tiny` takes 1.33 ns per node with pointers, 1.89
  self-relative and about 1.60 for region and cage. That order matches the extra instructions on the chase path
  (section 5.1).

Where they differ:

- **Self-relative is the slowest decode.** The earlier report measured only that form, so it could not show that the
  region and cage forms take one operation fewer on the chase.
- **The tree build is often faster with relative links** in `results.txt`, at 2445 to 4444 ms against 3941 to 4727 ms.
  That spread is wider than the difference between the modes, so these rounds cannot decide it. The same holds for
  `bst-find` (3780 to 6630 ms) and `list-large` (148 to 202 ns). The pinned, quieter rounds of section 5.5 do decide
  it: every 32-bit mode builds the tree 32% faster, searches it 15 to 18% faster and walks the large list 7 to 8%
  faster.
- **The LRU loss gets an explanation.** The earlier report quoted Goose's LRU, 1.5x slower with self-relative links.
  Section 5.2 shows why: the encode on every store, not the decode.

## 2. Which base

### 2.1 What each base needs

| Base | Decode needs | Encode needs | Holds targets in |
| --- | --- | --- | --- |
| self | the field's address | both addresses | ±2 GiB of the field |
| region | the field's address, masked | the target's low 32 bits | one 4 GiB-aligned region |
| cage | one global | the global | 4 GiB above the global |
| explicit (`Handle<T>`, `Ref<T>`) | the pool or arena, passed by the code | the same | one pool or arena |

The region mode reserves 8 GiB to find one aligned 4 GiB region. A 47-bit address space holds at most about 16,000
regions.

### 2.2 Which copies each base survives

`copies.c` builds a link `n[0].next` to `n[3]` in a region, then reads it back through six kinds of copy. Each line
below is a real run of the program, built with clang 20 at `-O2` for one mode:

```c
n[1] = n[0];                         /* a copy within the region */
Node on_stack = n[0];                /* a copy to the stack */
Node r = returned(&n[0]);            /* a return by value */
through_parameter(n[0], target);     /* a by-value parameter */
*heap = n[0];                        /* a copy to the heap */
SET(other[0].next, &other[3]);       /* a second region, live at the same time */
```

```console
abs64     within region ok      stack ok      return ok      parameter ok      heap ok      second region ok
self32    within region BROKEN  stack BROKEN  return BROKEN  parameter BROKEN  heap BROKEN  second region ok
region32  within region ok      stack BROKEN  return BROKEN  parameter BROKEN  heap BROKEN  second region ok
cage32    within region ok      stack ok      return ok      parameter ok      heap ok      second region BROKEN
scaled32  within region ok      stack ok      return ok      parameter ok      heap ok      second region BROKEN
```

`scaled32` is a mode added for this report: the cage base, with the offset counting 4-byte units (section 5.1). With
`RELPTR_CHECKED`, the cage mode reports the second region instead of reading garbage:
`relptr: pointer outside cage (./relptr2.h:129)`.

`demo.c` covers the whole-region copy. All four relative modes find 1000 of 1000 keys after the region moves to a new
address, the cage and scaled modes once their global is rebased:

```console
mode: self32, sizeof(Node) = 12
after relocating 0x76da00000000 -> 0x76d800000000: found 1000/1000 keys
struct copy to stack: root BROKEN (0x7ffdba4be938 vs 0x76d800000044)
mode: region32, sizeof(Node) = 12
after relocating 0x75ad00000000 -> 0x75ab00000000: found 1000/1000 keys
struct copy to stack: root BROKEN (0x7fff00000044 vs 0x75ab00000044)
mode: cage32, sizeof(Node) = 12
after relocating 0x7ea000000000 -> 0x7e9e00000000: found 1000/1000 keys
struct copy to stack: root OK (0x7e9e00000044 vs 0x7e9e00000044)
```

### 2.3 The bases weighed

| | self | region | cage | explicit |
| --- | --- | --- | --- | --- |
| Decode on the chase path (section 5.1) | load + 1–2 adds | load + `or` | load + add | load, decode folded into the next load |
| Encode on a store | sub, null select | a plain 32-bit store | sub, null select | none when the code holds handles |
| Copy of the holder inside its memory | **breaks** | survives | survives | survives |
| Copy to the stack or heap, parameter, return | **breaks** | **breaks** | survives | survives |
| Whole block moved (`memcpy`, `realloc`, a file mapped back) | survives | survives if the new place is a region | survives after rebasing | survives |
| Shared memory at different addresses | survives | survives if both map aligned | survives, one base per process | survives |
| Several arenas at once | yes | yes, a region each | **one per global** | yes |
| Threads | nothing shared | nothing shared | a shared global, or a `thread_local` one per thread | nothing shared |
| Needs from the type system | no copies | no copies out of the region | the base's name | the code passes the base |

Two facts decide the choice:

- **Breaking on a copy is not a corner case.** `Node copy = *n;`, passing a node by value and returning one are
  ordinary C. With the self base, even `n[1] = n[0]` inside the arena breaks. The region base saves only the copies
  inside its region.
- **The explicit base is the only one with no global state that still survives every copy.** It is what `Handle<T>`
  already is. Its cost is in the source: the code names the pool or arena at every access.

A self-relative link behaves like an absolute pointer only while its holder stays put relative to its target. An
absolute pointer breaks when its target moves. A self-relative link breaks when either end moves alone:

- A `List` that grows moves its whole block, so links between its elements survive.
- `List::remove` shifts a run of elements, `swap_remove` and `sort` move single ones, and those links break.

Probe 3 in section 3.1 shows both.

## 3. Library type or language feature

### 3.1 A library `Rel<T>` today

This is the self-relative type of the earlier report, with `get` made const:

```cove
struct Rel<T> {
    int32_t off;    // target - &this, 0 for null
}

impl<T> Rel<T> {
    T *get() const {
        return self.off ? (T *)((char *)self + self.off) : nullptr;
    }

    void set(T *p) {
        self.off = p ? (int32_t)((char *)p - (char *)self) : 0;
    }
}

struct Node {
    int key;
    Rel<Node> next;
}
```

`get` on a `const` receiver now works, which the earlier report's gap 3 lacked, since const methods have been merged
since. Probe 1 links four nodes in a static array and reads the link four ways:

```cove
io::printf("through get: %d\n", n.next.get().key);
Node copy = pool[0];
io::printf("copy: %s\n", copy.next.get() == &pool[1] ? "OK" : "BROKEN");
io::printf("temporary: %s\n", by_value(0).next.get() == &pool[1] ? "OK" : "BROKEN");
const Node *c = &pool[1];
io::printf("const: %d\n", c.next.get().key);
```

```console
through get: 10
copy: BROKEN
temporary: BROKEN
const: 20
```

Probe 3 tries the other places a value is copied or compared. Here `Links` holds a `Rel<Links> next`, `Item`
composes `Links`, and `GNode<T>` is a generic node:

```cove
impl<T> ops::Eq for Rel<T> {
    bool equals(const Self *other) const { return self.off == other.off; }
}
// two links to one target, from two places
io::printf("eq: %s\n", items[0].next == items[1].next ? "equal" : "UNEQUAL");
io::printf("promoted lvalue: %s\n", items[0].next.get() == &items[2].links ? "OK" : "BROKEN");
io::printf("promoted temporary: %s\n", item_by_value(0).next.get() == &items[2].links ? "OK" : "BROKEN");
io::printf("parameter: %s\n", param_ok(items[0], &items[2].links) ? "OK" : "BROKEN");
io::printf("generic: %.1f\n", g[0].next.get().value);
// l: a List<GNode<int>> whose element 0 links to element 3, then grown to 1000 elements
io::printf("after growth: %d (want 30)\n", l.at(0).next.get().value);
// elements 0 and 1 swapped
io::printf("after swap: %d (want 30)\n", l.at(1).next.get() ? l.at(1).next.get().value : -1);
```

```console
eq: UNEQUAL
promoted lvalue: OK
promoted temporary: BROKEN
parameter: BROKEN
generic: 2.5
after growth: 30 (want 30)
after swap: 40 (want 30)
```

What a library type gets wrong, silently:

- **Copies:** a struct copy, a by-value parameter and a return all copy the offset.
- **Temporary receivers:** Cove copies a receiver that is not an lvalue into `(struct T[1]){ x }` (spec 3.4 step 6),
  and compose copies just the composed field. Either way, `get` decodes against the copy.
- **Equality:** `ops::Eq` cannot compare offsets, since two links to one target from two places differ. A correct
  `equals` must decode both sides.
- **Containers:** a swap, `sort`, `remove` or `swap_remove` moves elements one by one.

What works: generics (`GNode<T>` holding a `Rel<GNode<T>>`), const receivers, links inside a `List` block that moves
as a whole, and promotion through an lvalue.

### 3.2 What would need language support

Probe 2 writes each use that a pointer field allows. Each is an error today, by Cove or by clang:

| Cove source, with `Rel<Node> next` | Result today |
| --- | --- |
| `int k = n.next.key;` | Cove: `'struct Rel<struct Node>' has no member named 'key'` |
| `int k = n.next?.key ?? 0;` | Cove: `'?.' needs a pointer, but the operand has type 'struct Rel<struct Node>'; use '.' (spec 4.4)` |
| `Node *m = n.next ?? n;` | Cove: `'??' needs a pointer on its left, or a '?.' chain that gives a value, but the left operand has type 'struct Rel<struct Node>' (spec 4.4)` |
| `if (n.next == nullptr)` | clang: `invalid operands to binary expression ('struct eqnull__Rel__eqnull__Node' and 'nullptr_t')` |
| `if (n.next)` | Cove: `a condition cannot have the structure or union type 'struct Rel<struct Node>' (C23 6.8.4, 6.8.5)` |
| `n.next = &nodes[1];` | Cove: `cannot convert 'struct Node *' to 'struct Rel<struct Node>': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)` |
| `Node fresh = { 1, &nodes[1] };` | Cove: `'next' needs braces of its own, as Cove rejects C's brace elision (C23 6.7.10)` |
| `Node *m = n.next;` | Cove: `cannot convert 'struct Rel<struct Node>' to 'struct Node *'` |
| `int k = n.next->key;` | clang: `member reference type 'struct arrow__Rel__arrow__Node' is not a pointer` |
| `int k = (*n.next).key;` | clang: `indirection requires pointer operand` |

Two side findings:

- `== nullptr` and `*` on a structure reach clang, which names the generated C, though spec 7.4's conversion rules
  would let Cove report them.
- Probe 4 shows the C23 place for an attribute that applies to a pointer type, `struct Node *[[gnu::aligned(8)]] next;`,
  already parses, and Cove passes it to clang. An unknown Cove attribute, such as `[[relative]]`, is an error that
  lists the known ones.

Every form a language feature would give a meaning to is an error now, so none changes the meaning of a valid program.
That is the rule auto-deref and slices followed.

### 3.3 The smallest rule sets

Two language forms are possible. Both write the base in the field's declarator and change nothing else.

**Form A: a self-relative field.** This is Jai's `*~s32` and Goose's `T&<u32>`, written
`Node *[[relative]] next;`.

- **Storage:** the field is an `int32_t` in the generated C.
- **Decode:** reading the field as a value, or `.`, `?.`, `??`, `->` and `*` through it.
- **Encode:** assignment and initialization of the field.
- **Rejected:** taking the field's address, `++`, `--` and compound assignment on it.
- **Pinned holder:** a struct holding such a field cannot be copied (section 4). Assigning it, initializing it from
  another one, passing or returning it by value and using it as a temporary receiver are errors. So is passing it as
  a type argument to a generic whose body copies `T`.

The lowering, with the receiver evaluated once through a temporary as `?.` already does:

```c
/* n.next.key */
((struct main__Node *)((char *)&n->next + n->next))->key
/* Node *m = n.next; */
struct main__Node *m = n->next ? (struct main__Node *)((char *)&n->next + n->next) : nullptr;
/* a.next = b; with a debug check that the offset fits and is not 0 */
a->next = b ? (int32_t)((char *)b - (char *)&a->next) : 0;
```

**Form B: a based field.** This is Goose's `T&<u32 in pool>`, MSVC's `__based(p)` and HotSpot's compressed oops,
written `Node *[[based(ast::base)]] next;`, where `ast::base` is a global `char *`.

- **Storage:** the field is a `uint32_t` counting 4-byte units from the base.
- **Decode, encode and rejections:** the same places as form A.
- **Equality:** `==` and `!=` between two fields of one base compare the stored numbers, which is correct for a base.
- **No copy rule:** a copy is harmless, so the copy rules, the generics rule and the temporary-receiver rule of form A
  are not needed.
- **Generics:** the attribute belongs to a field, not a type, so it is never a type argument, and generics need no
  change.

The lowering:

```c
/* n.next.key: the decode folds into the load's address when the base is in a register */
((struct main__Node *)(ast__base + (size_t)n->next * 4))->key
/* Node *m = n.next; */
struct main__Node *m = n->next ? (struct main__Node *)(ast__base + (size_t)n->next * 4) : nullptr;
/* a.next = b; with a range and alignment check, as slices check, in every build or under asserts */
a->next = b ? (uint32_t)((size_t)((char *)b - ast__base) >> 2) : 0;
```

Cost in `src/`, estimated rather than measured, against the 110 code lines of the slices rules:

- **Form B:** about 150 to 250 code lines, for the attribute, a field flag in `SemType`, the decode and encode at the
  places `?.` and conversions already visit, and the rejections. Add docs and a spec section.
- **Form A:** form B's lines, plus about 250 to 400 for the copy rules. Those need the copy sites listed in section 4,
  and an inference of which generics copy `T`, like the one that `const-type-arguments` built for qualifiers.

The cost at run time is that of section 5.1.

## 4. The copy trap

Making a broken copy a compile-time error needs a type that cannot be copied: Goose's rule, Swift's deleted copy
constructors, Zig's withdrawn pinned structs. Cove makes or allows a copy at each of these places:

1. assignment of a struct, `a = b`, and initialization from an lvalue;
2. a by-value parameter and a return;
3. a temporary receiver, `(struct T[1]){ x }` (spec 3.4 step 6), and a promoted method on one (compose);
4. an operator trait's operand that is not an lvalue, copied (spec 8.8);
5. a value in a return type list, `struct <C name>__ret`, and a destructuring;
6. `?:` with struct branches, and a compound literal of the struct;
7. a generic body that copies a `T`. Bodies are checked once, so a `T` may be copied in every generic, which makes
   `List<Node>::push`, `Pool<Node>::add` and `sort` copies.

Cove's checker sees all seven. A rule there would be complete for Cove code. It would also forbid nearly everything
std offers for such a node, because std's containers copy elements.

What no rule can catch:

- **C functions that take `void *`:** `memcpy`, `memmove`, `qsort`, `realloc` and C code reached through `import c`.
  Cove knows C function signatures through libclang, so it could refuse to pass a pinned struct by value to a C
  function. It cannot see what a C function does with a pointer.
- **Moves inside std:** `List::remove` shifts elements with `memmove`, through a `T *`.

Can Cove reject copies of a C struct it does not own? The question does not arise for relative links. Only Cove
syntax could declare such a field, so every struct holding one is a Cove struct. C code that includes the header Cove
writes sees an `int32_t` or `uint32_t` field, so it cannot follow the link by mistake. It can still copy the struct.

The other way out is a base that makes copies harmless:

- **The region base** makes copies harmless only inside the region.
- **The cage, based and explicit bases** make every copy harmless. They pay with a base the code or the type must
  name.

## 5. Performance under clang 20

### 5.1 The code clang 20 makes for each mode

`codegen.c` built with `$(llvm-config-20 --bindir)/clang` (20.1.2) at `-O2`. `-O3` gives identical code in every mode,
and `-march=native` changes only scheduling and one `lea`. The loop of `sum_list`, for `for (; n; n = GET(n->next))
s += n->key;`:

```text
abs64     movsxd rcx,[rdi] / add rax,rcx / mov rdi,[rdi+8] / test rdi,rdi / jne
self32    movsxd rcx,[rdi] / add rax,rcx / movsxd rcx,[rdi+4] / add rdi,rcx / add rdi,4 / test rcx,rcx / jne
          (-march=native: lea rdi,[rdi+rcx+4] in place of the two adds)
region32  movsxd rax,[rdi] / add rax,rdx / mov edx,[rdi+4] / test rdx,rdx / je
          add rdi,4 / and rdi,rcx / or rdi,rdx / test rdi,rdi / jne
cage32    movsxd rax,[rdi] / add rax,rdx / mov edi,[rdi+4] / test rdi,rdi / je / add rdi,rcx / ... / jne
scaled32  as cage32, with lea rdi,[rcx+4*rdx] in place of the add
```

On the chase path, from one node's address to the next:

| Mode | Operations after the load of the link |
| --- | --- |
| `abs64` | none |
| `self32` | two adds, or one three-part `lea` |
| `region32` | one `or`; the `add` and `and` work on the previous address, in parallel with the load |
| `cage32`, `scaled32` | one `add` or `lea`, the base hoisted into a register |

That order matches `list-tiny` in `results.txt`, where the decode is all that differs: 1.33 ns, then 1.60 for region
and cage, then 1.89 for self.

Storing a link, `store_next`, at `-O2`:

| Mode | Instructions |
| --- | --- |
| `abs64` | `mov [rdi+8],rsi` |
| `self32` | `lea`, `mov`, `sub`, `xor`, `test`, `cmovne`, `mov` |
| `region32` | `mov [rdi+4],esi`: null's low 32 bits are 0, so no test |
| `cage32` | `mov`, `mov`, `sub`, `xor`, `test`, `cmovne`, `mov` |
| `scaled32` | `mov`, `sub`, `shr`, `xor`, `test`, `cmove`, `mov` |

gcc 13 at `-O2 -march=native` makes the same loops in substance. Its self-relative loop uses one
`lea rdi,4[rdi+rax]`, and it peels the null test out of the loop.

### 5.2 The relinking workload

`lru.c` is an LRU cache over a circular doubly linked list with a sentinel node:

- **Hit:** the node moves to the front, an unlink and a push, six link stores.
- **Miss:** the tail node takes the new key.
- **Key index:** an array of node numbers, the same in every mode, so only the links differ.
- **Node size:** 24 bytes with pointers, 16 with 32-bit links.
- **Checksum:** it covers the values read and a walk of the final list, so a broken link changes it.

The Cove version, in `covebench`, does the same work twice:

- **With `std::pool`'s `Handle<T>`**, handles in locals, as code that uses handles writes it.
- **With the probe `Ref<T>`** of section 8, pointers in locals and refs in the nodes.

Every build prints the same hits and checksum for the same arguments. These were checked on tiny sizes, in all five C
modes, both Cove forms and all four flag sets: 28 runs agree on `eb45026e866484ca` for capacity 1000 and 200,000
accesses.

Instructions in the whole LRU function at `-O2` (`-march=native` within 6 of these):

| Form | Instructions |
| --- | --- |
| C `abs64` | 104 |
| C `region32` | 173 |
| C `cage32` | 183 |
| C `scaled32` | 197 |
| C `self32` | 202 |
| Cove `Handle<T>` (`std::pool`) | 113 |
| Cove `Ref<T>` probe | 119 |

The prototype's model nearly doubles the loop. That model decodes with a null test on every load and encodes with a
null test on every store. Here is part of the self-relative hit path:

```text
lea    rcx,[rdx+rax*1+0x8]
test   rdx,rdx
lea    rbx,[r12+rax*1+0xc]
cmove  rcx,rdx
...
sub    r10d,r8d
test   r12,r12
cmove  r10d,r11d
mov    DWORD PTR [rcx+0xc],r10d
```

Handle-style code stores the 4-byte value it already holds, and it tests null only where the logic needs it. A
language feature that inserts decode and encode at every field access pays the doubled count. A non-null variant, as
Swift's `RelativeDirectPointer` offers, would drop the selects. This explains Goose's 1.5x LRU loss with self-relative
links better than the decode does.

### 5.3 The Cove loops

`sum_handle_list` and `sum_ref_list` from `covebench`, built by cove with `-O2`:

```cove
[[gnu::noinline]] static int64_t sum_handle_list(const Pool<HNode> *pool, Handle<HNode> h) {
    int64_t s = 0;

    while (!h.is_null()) {
        const HNode *n = pool.at(h);
        s += n.key;
        h = n.next;
    }

    return s;
}
```

```text
main__sum_handle_list:                           main__sum_ref_list:
  mov    ecx,esi                                   mov    ecx,esi
  movsxd rdx,DWORD PTR [rdi+rcx*8-0x8]             movsxd rdx,DWORD PTR [rdi+rcx*4]
  add    rax,rdx                                   add    rax,rdx
  mov    esi,DWORD PTR [rdi+rcx*8-0x4]             mov    esi,DWORD PTR [rdi+rcx*4+0x4]
  test   esi,esi                                   test   esi,esi
  jne    <loop>                                    jne    <loop>
```

The decode is the addressing mode itself. The chase matches `abs64`'s load, test and branch, with one `mov` the
processor removes at rename. Equal instructions do not mean equal time, though: on a list that stays in L1, both
loops take 1.15 times as long as `abs64` (section 5.5).

For the 12-byte tree node, a `Handle<T>` adds one `lea r10,[r10+r10*2]` per step, since 12 is no scale an address can
use: `[rdi+r10*4-0xc]`. The `Ref<T>` loop has none, because its offset counts 4-byte units whatever the node's size.
That is one reason to count `Ref<T>` in bytes from the arena rather than in slots. The other is that one arena holds
nodes of many types.

The probe first counted 8-byte units, as HotSpot does, and crashed in the tree test. `make_n` packs 12-byte nodes, so
every other node is only 4-aligned. A scale of 4 serves every object that holds a 32-bit field or a pointer, and still
reaches 16 GiB.

### 5.4 Workloads for the main session to time

Built, not timed. `build_all.sh` compiles everything with clang 20 into `bin/<set>/`, for the sets `O2`, `O3`,
`O2-native` and `O3-native`. `run_all.sh [ROUNDS] [SET ...]` runs each program once per round, with the modes
interleaved:

```sh
S=/tmp/claude-1000/s/693183171830/scratchpad
$S/build_all.sh               # compiles only
$S/run_all.sh 5 O2 O2-native  # times: 5 rounds of the two flag sets
```

| Program | What it runs |
| --- | --- |
| `bin/<set>/bench2_<MODE>` | `bench.c` unchanged in its work, for `ABS`, `SELF`, `REGION`, `CAGE` and `SCALED` |
| `bin/<set>/lru_<MODE> CAP OPS` | the LRU of section 5.2; `run_all.sh` uses 4096 × 50M (in cache) and 4194304 × 20M (64 MB of nodes) |
| `bin/<set>/covebench handle` and `ref` | `bench.c`'s list and tree workloads with `Handle<T>`/`Pool<T>`, and with `Ref<T>`; the same sizes and passes |
| `bin/<set>/covebench handle lru CAP OPS`, `ref lru CAP OPS` | the LRU in Cove |
| `bin/<set>/covebench handle bstcheck`, `ref bstcheck` | a correctness check: every key found |

Sources: `extra/relptr2.h` (`relptr.h` plus `MODE_SCALED`), `extra/bench2.c`, `extra/lru.c`, `extra/copies.c`,
`extra/demo2.c` and `covebench/source/main.cove`. The C prototype as the user brought it is in `relptr/`.

### 5.5 Timings

The main session timed the programs after the rest of this report was written. It used clang 20 on a Ryzen 9 7900
under WSL2. Transparent huge pages were set to `madvise`, so every mode ran on 4 KiB pages.

The method:

- Each run was pinned to one core (`taskset -c 22`).
- Each round ran every program once, in a new random order, so drift spread over all the modes.
- Each cell is a median over the rounds.
- Each ratio is against `abs64` from the same rounds.

There were three sets of rounds:

- **The prototype's four modes,** rebuilt from `relptr/` with one change: an argument picks the parts to run. They
  had 10 rounds of the in-cache lists and 6 of the large list and the tree. The load average was near 1. Most
  ranges, from fastest to slowest round, were 1 to 4% of the median.
- **`scaled32` and the C LRU:** 5 rounds. Other sessions' editor checks kept the load average at 3 to 4. The
  in-cache ranges were 2 to 12%. The large workloads' ranges reached 20 to 30%.
- **`Handle<T>` and `Ref<T>`:** 5 rounds under the same load, with `abs64` in the same rounds as the reference. The
  in-cache and LRU ranges were 2 to 16%. The large workloads' ranges were 13 to 35%.

The first run of `covebench` gave nonsense, a tree build of -130 ms among it. The program timed with
`timespec_get(TIME_UTC)`, the wall clock, as `std::bench` does. WSL2 adjusts the wall clock to the host's, so a
timed interval can jump. With `clock_gettime(CLOCK_MONOTONIC)` and `-D_DEFAULT_SOURCE`, the results became steady.
Its LRU checksums did not change.

Clang 20 at `-O2 -march=native`. The `abs64` column gives times from the quiet rounds. The other columns give ratios
to `abs64` from their own rounds, so below 1 is faster:

| Workload | abs64 | self32 | region32 | cage32 | scaled32 | `Handle<T>` | `Ref<T>` |
| --- | --- | --- | --- | --- | --- | --- | --- |
| list-tiny | 0.85 ns/node | 1.38 | 1.34 | 1.34 | 1.32 | 1.15 | 1.16 |
| list-small | 2.12 ns/node | 0.59 | 0.55 | 0.54 | 0.56 | 0.51 | 0.50 |
| list-large | 129 ns/node | 0.93 | 0.92 | 0.92 | 0.84 * | 0.89 * | 0.84 * |
| bst-build | 2206 ms | 0.68 | 0.68 | 0.68 | 0.72 * | 0.76 * | 0.72 * |
| bst-find | 2919 ms | 0.85 | 0.85 | 0.82 | 0.84 * | 0.93 * | 0.75 * |
| lru 4096 | 4.50 ns/op | 2.83 | 2.81 | 1.47 | 1.52 | 1.11 | 1.12 |
| lru 4M | 85 ns/op | 3.10 | 2.97 | 1.28 | 1.30 | 1.08 * | 1.06 * |

A star marks a ratio from the loaded rounds with a range of 13% or more. It gives the direction, not the size.

The other builds:

- **gcc 13 `-O2 -march=native`** gives the same ratios within a few percent, except self32 on `list-tiny`: 1.56
  against clang's 1.38.
- **`-O3`** gives the same ratios as `-O2` in every cell, as the assembly predicted.
- **Without `-march=native`,** clang's `list-tiny` ratios rise to 1.68 for self32, 1.47 for region32 and 1.41 for
  cage32. `Handle<T>` and `Ref<T>` rise to 1.20. The other workloads stay within their ranges.
- **Touching the tree's pages before the build** takes about 4% off every mode's build. The relative modes keep
  their lead, so it comes from the links, not from fewer page faults.

The predictions against the results:

- **list-tiny: partly refuted.** `Handle<T>` and `Ref<T>` are the cheapest 32-bit forms, at 1.15 against 1.32 to
  1.38. They are not free, though their loop has as many instructions as `abs64`'s. The chase is a chain of
  dependent loads, so latency counts, not instructions. A scaled index in the address probably adds a cycle to each
  load on Zen 4. No performance counters were read to confirm it.
- **list-small: confirmed.** Every 4-byte form about halves the time, as the list fits in L1.
- **LRU in cache: confirmed.** The C relative modes take 1.5 to 2.8 times as long. `Handle<T>` and `Ref<T>` take
  1.11 and 1.12 times as long.
- **Large sizes: refuted.** In quiet rounds they are steady, and every 4-byte form wins. The list is 7 to 8% faster,
  the tree build 32% and the search 15 to 18%. Both trees exceed the 32 MB L3. The gain probably comes from more of
  the tree's upper levels staying in cache, and from fewer TLB misses on 4 KiB pages.

### 5.6 Segmented links

A 32-bit link names at most 2^32 places, so its reach is 2^32 times its unit, per base. That gives 16 GiB for
`Ref<T>` in 4-byte units and 4G objects for `Handle<T>`. A segmented link spends some of its bits on choosing a base.
On 2026-12-16 the main session added one such form, `seg32`, to the prototype's `relptr.h`:

- the top 4 bits pick one of 16 segment bases from a global table;
- the low 28 bits are the offset in 4-byte units, 1 GiB per segment;
- 0 is null.

```c
static inline void *rel_seg_get(uint32_t o) {
    return o ? seg_base[o >> SEG_SHIFT] + (size_t)(o & ((1u << SEG_SHIFT) - 1)) * 4 : NULL;
}
```

With `seg32`, `demo.c` found all 1000 keys, also after the region moved. The timing used clang 20 at
`-O2 -march=native` and the method of section 5.5, with `abs64` and `cage32` in the same rounds:

| Workload | Rounds | abs64 | cage32 | seg32 |
| --- | --- | --- | --- | --- |
| list-tiny | 8 | 0.80 ns/node | 1.35 | 2.87 |
| list-small | 8 | 2.03 ns/node | 0.54 | 1.14 |
| list-large | 4 | 144 ns/node | 1.00 * | 1.00 * |
| bst-build | 4 | 3577 ms | 0.80 * | 0.89 * |
| bst-find | 4 | 4550 ms | 0.86 * | 1.00 * |

The in-cache ranges were 2 to 6%, except cage32's 21% on `list-small`. During the large rounds the load average rose
to 5.5, and their ranges were 10 to 35%. A star marks those ratios: they give the direction, not the size.

What the numbers show:

- **The table load sits on the chase's critical path.** The base cannot load before the link, and the next node
  cannot load before the base. Each step gains a dependent load.
- **It cancels the gain of halving.** On `list-small`, every one-base form runs at about 0.5. `seg32` runs 14% slower
  than pointers.
- **It never beat pointers on time.** On the large workloads it was even with `abs64` within the noise, where
  `cage32` was ahead.
- **It does not raise the total.** 32 bits still name 2^32 places, spread over 16 bases. What segments buy is bases
  that need not be adjacent. On 64-bit Linux one `MAP_NORESERVE` reservation already gives that: `Arena` reserves its
  address space without committing memory, so a 16 GiB arena costs nothing until its pages are touched.

It saves no memory that a one-base link does not. Within its 16 GiB, `cage32` and `Ref<T>` halve the links too, and
run faster. Past 16 GiB it cannot reach, any more than they can. A slower path that saves memory past the limit needs
more reach per link, which section 8.3 lists.

## 6. Prior art

A research subagent gathered these from the sources listed at the end. Items marked *secondary* rest on a secondary
source only.

- **Jai** (`*~s16`, `*~s32`): a field of signed offsets from its own address. The Jai community wiki says they "have
  been removed from the language… had too many downsides to having them built in automatically… e.g. runtime checks
  for relative pointer safety are difficult to implement". A library form replaced them. *Secondary*; the removal
  date is unknown.
- **Odin** (`#relative(i32) ^T`): self-relative, chosen for memcpy-able data and size. In 2023, Ginger Bill proposed
  replacing it with a core package, and `core:relative` now holds `Pointer($T, $Backing)` with 0 as nil.
  `#relative` became an error.
- **V8 pointer compression:** 32-bit values in one 4 GB-aligned cage, with the base in the root register and a
  branchless add on decompression. The heap is up to 43% smaller. An Octane regression of about 35% was recovered step
  by step. The later sandbox uses 40-bit offsets from a 1 TB reservation at about 1% cost.
- **HotSpot compressed oops:** 32-bit offsets scaled by 8 from the heap base, reaching 32 GB, on by default. The
  decode folds into x86 addressing, as `[r12 + r11*8 + 0xc]`. A reference shrinks from 8 to 4 bytes, and one test needed
  40% less heap.
- **Boost.Interprocess `offset_ptr`:** an offset from `this`, for shared memory that maps at different addresses.
  Null is offset 1, so that 0 can point at itself. The copy constructor re-encodes against the new address, so copies
  work. C++ can do that; C and Cove cannot, as a struct copy is a byte copy.
- **Swift `RelativeDirectPointer`:** an `int32_t` offset in read-only runtime metadata, which saves relocations at
  load time. Its copy and move constructors are deleted: "They shouldn't be constructed or copied."
- **Cap'n Proto and FlatBuffers:** offsets in immutable wire buffers. Cap'n Proto counts words from the end of the
  pointer, and FlatBuffers uses unsigned forward offsets. A buffer moves as a whole, and pointers are never copied out
  of it.
- **Goose:**
    - `T&<u32>` is self-relative, and a value holding one "cannot be copied in any way".
    - `T&<u32 in pool>` counts from a named global array and "copies like any other".
    - Its LRU: self-relative links 3,189 ms against 2,266 ms for `i32` indices under clang.
    - Pool-relative links led the Rust and C++ arenas under clang.
- **Zig:** no relative-pointer proposal. Pinned structs (#7769) were accepted in 2021, then closed as not planned on
  2026-04-21 in favour of checks in user code. The self-hosted compiler uses `u32` indices. Peak memory for building
  Zig fell from 11.3 to 3.8 GiB, credited to data-oriented layouts.
- **MSVC `__based(p)`:** a pointer based on a pointer variable, for data saved to disk and reloaded elsewhere. On 64-bit
  targets the offset is 64 bits, so it saves no space. Copies are harmless.
- **WG14:** no paper on relative or based pointers was found. The provenance papers (N2090, N2263, N2363) bear on
  whether `base + offset` makes a valid pointer. Inside one object from one allocation, it does.
- **Others:** rkyv's `RelPtr` (archived data that is never moved alone), the Linux kernel's PREL32 references
  (`__ksymtab`, half the size, no relocations at boot), LLVM's relative vtables (read-only vtables) and Apple's
  Objective-C relative method lists (about 40 MB saved system-wide). All are read-only or never copied.

The pattern:

- **Global bases copy freely:** V8, HotSpot and MSVC.
- **Self-relative forms** either forbid copies (Swift, Goose), fix them up in a C++ copy constructor (Boost), or live
  in buffers that are never copied apart (Cap'n Proto, FlatBuffers, rkyv, kernel and runtime metadata).
- **Removed:** two languages put self-relative pointers in the language and then took them out.

## 7. Fit with the rest of Cove

- **Debugger:** gdb and LLDB see what the C declares.
    - A self-relative or based field lowers to an integer and shows as one. A printer would need to know it is a link,
      and today's names file has `function` and `type` lines only, so it would need field lines.
    - A library `Ref<T>` or `Handle<T>` shows as a struct with one number. The scripts can match it by its `type`
      line, as they match `List`, but they cannot decode it without the arena or pool.
    - A based field's base is a global, so a printer could decode it.
- **Editor index and hover:** a library type needs nothing new. A field form would need hover to show the declared
  `Node *` with its attribute, and the index to record the field's base. Both are small.
- **Diagnostics:** both language forms report at the Cove expression.
    - Form B's range check on encoding can only run at run time. It would print the Cove line and abort, as slices'
      `_index_failed` does.
    - Form A's copy errors would be compile-time, at each of section 4's sites.
- **API docs:** `Ref<T>` gets a doc comment with its cost, like `Handle<T>`, and `make api-docs` lists it.
- **std containers:**
    - `List`, `SmallList`, `Deque`, `Heap`, `Map` and `Set` hold no links.
    - `SegmentedList` holds a table of shelf pointers, one per shelf.
    - `OrderedMap` holds a parent pointer per 512-byte node and edges in inner nodes, a small share of its bytes.
    - Halving those would save little. Their nodes come from an `Allocator`, often the heap, so there is no common
      base.
    - `Pool<T>` already uses 32-bit handles.
    - None of them would change.
- **The compiler port:** one arena per process is the natural home for 32-bit links: one base, never freed.
    - The C++ compiler's AST is "linked by raw pointers, chibicc style" in an arena (`src/parse/ast.h`).
    - `sizeof(cove::Expr)` is 896 bytes with clang 20, and `Expr` has 16 raw pointer fields (128 bytes) besides its
      `std::string`s and `std::vector`s. `Stmt` is 312 bytes, `Decl` 448 and `Type` 856.
    - Halving the pointers would save about 7% of an `Expr`.
    - The port's lever is node layout, as Zig's numbers show, and 4-byte links matter only once nodes are small.
- **Serialization:**
    - **`Ref<T>`:** an arena whose links are `Ref<T>` can be written to a file and mapped back at any address with no
      fix-up, as `demo.c` showed for the cage mode with the base rebased. Absolute pointers inside it would break.
      `Ref<T>`'s reserved first 8 bytes could hold a header.
    - **Std additions:** writing an arena out and mapping one back would need two functions in `std::mem::arena`.
    - **Self- and region-relative links** relocate too, but give up copy safety for it.
- **Spec section 9:** nothing here resolves an open question.
    - A field form would meet null-coalescing assignment, `n.next ??= m`, which would decode, test and encode.
    - NOTES.md item 7, types that cannot be copied, stays as it is unless the user picks form A.

## 8. Recommendation

**A std type, no language feature now.**

1. **Keep `Handle<T>` and `Pool<T>` as they are** for pools of one type with reuse. Their decode needs no extra
   instruction for slot sizes of 1, 2, 4 or 8 bytes, and one `lea` otherwise (section 5.3).
2. **Add `Ref<T>` to `std::mem::arena`:** a 4-byte link into an `Arena`, holding the target's offset from the arena's
   start in 4-byte units. Its parts:
    - `uint32_t _id`, the offset plus one, so 0 is null as in `Handle<T>`, and `Arena` needs no change (section 8.2);
    - `arena.at(r)`, `arena.at_mut(r)` and `arena.ref(p)`, the decode and encode, `inline`;
    - `r.is_null()` and `ops::Eq`, which compare the offsets. That is correct for one base.

   It differs from `Handle<T>` in three ways. One arena holds many types. There is no free list. And any 4-aligned
   object can be a target, arrays from `make_n` included.
3. **Make both links one-field structs,** as `Handle<T>` is today (section 8.1).
4. **Offer the wider path from the start:** the same types over a 64-bit index, for a structure past 4G objects or
   16 GiB (section 8.3).
5. **Do not adopt self-relative, region-relative or segmented links,** in the language or in std. Copies break the
   first two silently in ordinary code, and Cove can make that an error only by banning the nodes from every std
   container. Segments cost more than they save (section 5.6).
6. **Keep form B, the based field, on the list,** and decide it on the compiler port's evidence. It is copy-safe and
   makes `n.next.key` work. It is the only language form whose rules stay small (section 3.3).

**The lowering of `Ref<T>`,** after the probe in `covebench`, with the plus-one encoding of section 8.2, inside
`std::mem::arena`:

```cove
struct Ref<T> {
    uint32_t _id;    // the target's offset from the arena's start, in 4-byte units, plus one; 0 for null
}

impl Arena {
    inline const T *at<T>(Ref<T> r) const {
        return (const T *)(self._base + (size_t)r._id * 4 - 4);
    }

    inline Ref<T> ref<T>(const T *p) const {
        return (Ref<T>){ (uint32_t)(((size_t)((const char *)p - self._base) >> 2) + 1) };
    }
}
```

**Cost:**

- **Run time:** the decode needs no extra instruction in a loop, folded into the load's address as section 5.3
  shows. On a list that stays in L1, it still takes 1.15 times as long as a pointer, the least of the 32-bit forms.
  Where the halved links let the data fit a faster cache, it is faster: 0.50 times on a list that then fits in L1.
  The encode is a subtraction and a shift. A debug `assert` would check that `p` lies inside the arena and is 4-aligned, as
  `Pool::at` checks its handle.
- **Memory:** 4 bytes per link instead of 8.
- **Code:** about 40 code lines of Cove in `std::mem::arena`, with doc comments, tests and a `docs/std/mem.md`
  section, and no `src/` change.

**Effect on the most common case:** none. A `T *` field stays 8 bytes and means what C says; nothing converts.
Code that opts in to `Ref<T>` writes:

| With `T *` | With `Ref<T>` |
| --- | --- |
| `n.next.key` | `a.at(n.next).key` |
| `n.next = m;` | `n.next = a.ref(m);` |
| `if (n.next != nullptr)` | `if (!n.next.is_null())` |
| `Node copy = *n;` keeps the link | the same |

### 8.1 Why one-field structs, not `uint32_t` or a typedef

`Handle<T>` is a struct holding one `uint32_t`, and `Ref<T>` would be too. There are five reasons. The first two
were probed with the compiler on 2026-12-16.

1. **Each link type is distinct.** Passing a `Handle<B>` to a `Pool<A>` is an error:

    ```text
    mix.cove:12:17: error: cannot convert 'struct Handle<struct B>' to 'struct Handle<struct A>': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)
    ```

    With `typedef uint32_t Id;`, both `Id b = n;` and `a + b * 7` compile without a word. A count, an index or a
    key could be passed where a link is meant.
2. **Only a struct can carry the target type.** Cove rejects `typedef uint32_t Id<T>;`, since type parameters are
   allowed only on functions, impls, traits and structs (spec 8.1). `T` is never stored. It only makes
   `Handle<Item>` and `Handle<Word>` different types.
3. **Methods belong to the link alone.** `is_null()`, `index()` and `ops::Eq` sit on `Handle<T>`. An impl on
   `uint32_t` would apply to every `uint32_t` in the program.
4. **The encoding stays private.** `_id` means "index plus one". Code cannot make a handle from an index or forget
   the plus one, and the zero value `(Handle<T>){}` is null.
5. **It costs nothing at run time.** The struct has the integer's size and alignment. The x86-64 calling convention
   passes it in a register, and the loops of section 5.3 keep the handle in `esi`.

The price is a little writing: `(Handle<T>){}` for null, and `is_null()` or `equals` instead of `==`, since C has
no `==` on structures. It is C's usual strong-typedef idiom, as in the Linux kernel's `atomic_t` and `pte_t`.

### 8.2 Null without a reserved header

The probe of section 5.3 kept the arena's first 8 bytes unused, so that offset 0 could mean null. `Ref<T>` can use
`Handle<T>`'s encoding instead: it stores the offset plus one, and 0 is null. Then `Arena` needs no change. It keeps
no reserved header, and `alloc` returns what it returns today. `Ref<T>` becomes a pure addition.

The decode becomes `base + id*4 - 4`. Clang 20 folds the `- 4` into the load, as it folds `Handle<T>`'s `- 8`:

```text
movsxd  rdx, dword ptr [rdi + 4*rcx - 4]    ; the node's key
mov     esi, dword ptr [rdi + 4*rcx]        ; its next link
```

These are the instructions of the loop timed in section 5.5, with other displacements. On AArch64, one `add`
computes the node's address and both loads take small offsets from it. The loop needs that `add` with or without
the `- 4`, since it reads two fields. The example program of the main session, a tree in an arena moved by `memcpy`,
ran with this encoding and found every key: 1000 nodes in 12,000 bytes, with no header.

### 8.3 Three paths, all from the start

On 2026-12-16 the user leaned towards having every path in std from the start. If the wider path arrives later,
programs will by then have built their own variants, and few will switch. The paths depend on the size of one
structure:

| Structure | Link | Why |
| --- | --- | --- |
| Up to 4G objects (`Handle<T>`) or 16 GiB (`Ref<T>`) | a 32-bit link from one base | halves memory, faster where that lets the data fit a cache |
| Larger, and the pool or arena may move or be written to a file | a 64-bit index from the same base | as fast as a pointer, and valid after the block moves |
| Larger, and nothing moves | a plain pointer | fast and simple, with no std type needed |

There is no segmented form (user decision, 2026-12-16). Section 5.6 found it slower than a pointer where it should
help, and never faster. It also reaches no further than a one-base link, so it saves neither time nor memory.

A path that saves memory past the limit, even at some speed, needs more reach per link. None of these was measured:

| Form | Bytes per link | Reach | Expected cost |
| --- | --- | --- | --- |
| 32-bit, 8-byte units | 4 | 32 GiB | the same single load, since x86 scales go up to 8, but targets must be 8-aligned, so a 12-byte node takes 16 |
| 32-bit, 16-byte units | 4 | 64 GiB | one more shift, and 16-byte alignment |
| `Handle<T>`, counting objects | 4 | 4G objects, such as 256 GiB of 64-byte nodes | none; it exists |
| 40-bit link | 5 | 1 TiB in bytes, 4 TiB in 4-byte units | a wider load and a mask, and a packed layout for the struct |

The limit applies to each structure, not to the program. A program needs the 64-bit path only when one pool or arena
alone outgrows 4G objects or 16 GiB.

A 64-bit index needs the same code as the 32-bit one, with a wider integer. So one implementation should take the
index type as a type parameter, `Handle<T, I>` and `Pool<T, I>`, rather than a second module. A generic body cannot
cast an `I` or compare it with a literal: it can only copy, assign, take the address of and take the size of an `I`,
and use what its bounds add (spec 8.4). The index type therefore needs a bound. A probe on 2026-12-16 found one that
works today:

```cove
/** An integer type a link can store: converts to and from an index. */
trait Index {
    size_t to_size() const;
    void set_size(size_t n);
}

impl Index for uint32_t {
    size_t to_size() const {
        return *self;
    }

    void set_size(size_t n) {
        *self = (uint32_t)n;
    }
}
```

With a second impl for `uint64_t`, `H<int, uint32_t>` took 4 bytes and `H<int, uint64_t>` 8, and both gave the right
indices. A static `Self from_size(size_t)` in the trait did not work, since `I::from_size` is rejected: "'I' in
'I::from_size' is not a struct, trait or module". The setter avoids that. In std the impls would be `inline`, so a
copy in the header lets the C compiler fold them into the decode. Before a plan, the generated code should be checked
to show the same load as section 8.2.

There are three ways to spell the two widths:

- **A. Type-parameter defaults first.** With `Pool<T, I: Index = uint32_t>`, `Pool<Item>` keeps its meaning, and only
  a large structure writes `Pool<Item, uint64_t>`. One name per type, and no change for the common case. It needs
  defaults for type parameters, which the generics decisions defer (`.agents/ssot/generics.md`). Default arguments
  for functions already exist.
- **B. The index type always written.** `Pool<Item, uint32_t>` and `Handle<Item, uint32_t>` everywhere, in every link
  field too. No language change, but every use spells the width, and today's `Pool<T>` code changes.
- **C. Separate names.** `Pool<T>` beside `Pool64<T>`, `Handle<T>` beside `Handle64<T>`, and `Ref<T>` beside
  `Ref64<T>`. No language change and no change for today's code, but two names per type. Cove has no generic typedef
  (section 8.1), so the pair cannot be two names for one generic type. Each name is a struct of its own, with methods
  that forward to a shared internal one.

Recommended: A, since it gives one name per type and leaves the common case as it is. Its cost is a language feature
the generics decisions list as deferred. If that feature should wait, C, whose cost is a second name and forwarding
methods.

`Ref<T, I>` also needs a unit. The user chose `alignof(T)` for both widths (section 10, question 2), so each type
reaches as far as its alignment allows, and one decode serves both widths.

**Cost of the three paths from the start:**

- **Run time:** none for the 32-bit links beyond section 8's, as long as the trait calls fold as expected.
- **Code:** the `Index` trait and its two impls, `Pool` and `Handle` made generic over `I`, and `Ref<T, I>`. With A,
  also type-parameter defaults in `src/`. That is more than section 8's 40 lines, but it is one implementation per
  type, not one per width.

## 9. What it cannot fix

- **The arena must be named.** `Ref<T>` does not record which arena it belongs to. A link decoded against the wrong
  arena reads that arena's bytes, as a handle given to the wrong pool does. A debug range check catches a link past
  the end, not one into the wrong arena.
- **Every target must be in the arena.** Encoding a stack or heap address gives a wrong offset. The debug check
  catches that; release builds do not.
- **No `.` through the link.** `a.at(n.next).key` stays longer than `n.next.key` until a language form exists.
- **Size limit:** 16 GiB per arena with 4-byte units, and 4G objects per pool. A larger structure takes the 64-bit path
  of section 8.3, or plain pointers. Segments do not get around the limit at an acceptable cost (section 5.6).
- **A cost on small data.** Whether 4-byte links pay depends on the data. They win where halving the links moves the
  working set into a faster cache, or keeps more of a large structure cached. On data that already fits in L1,
  `Ref<T>` takes about 1.15 times as long as a pointer, and on an in-cache LRU 1.1 times (section 5.5).
- **No portable answer for C code.** C code that copies a structure is unaffected by `Ref<T>`. It would break a
  self-relative form, which is one more reason against that form.

## 10. Questions for the user

1. **All three paths from the start?** The user leans that way (section 8.3), so that programs do not settle on their
   own variants before std has one. This report first recommended adding `Ref<T>` with its first user, the compiler
   port's AST, which would gain about 7% per `Expr`. If all three come from the start, how should the 64-bit width be
   spelled? As a defaulted type parameter, `Pool<T, I: Index = uint32_t>`, which needs type-parameter defaults first
   (A, recommended)? Always written, as `Pool<Item, uint32_t>` (B)? Or as separate names such as `Pool64<T>` (C)? And
   is the 64-bit width wanted for `Ref<T>` too, or only for `Handle<T>`? For the common case nothing changes under A
   or C.

    **Answered (2026-12-16):** all three paths from the start, spelled as A. The 64-bit width covers `Handle<T>`,
    `Pool<T>` and `Ref<T>`.
2. **Its unit.** 4-byte units (recommended): 16 GiB per arena, any 4-aligned target, arrays of 12-byte nodes
   included. Or 8-byte units, as HotSpot: 32 GiB, but only 8-aligned targets, so a packed array of 12-byte nodes cannot
   be linked. Or bytes: 4 GiB, any target. With 4-byte units, `a.ref(p)` on a `char` buffer at an odd address would
   fail the debug check.

    **Answered (2026-12-16):** the unit is `alignof(T)`, for both widths, after the user asked for every object size
    to be served. A probe showed that `alignof(T)` works in a generic body. The decode folds into one load for
    alignments up to 8, and takes one more `shl` at 16. Each type reaches as far as its alignment allows: 4 GiB for
    `Ref<char>`, 16 GiB for 4-aligned nodes (any struct holding a `Ref` is at least 4-aligned), 32 GiB for 8-aligned
    ones and 64 GiB for 16-aligned ones. A debug assert in `ref()` catches a target out of reach.
3. **The based field (form B).** Keep it as a deferred candidate, to decide once the port shows how many link accesses
   its code makes (recommended)? Or drop it? If kept, the spelling is open: `Node *[[based(ast::base)]] next;`, the C23
   place for an attribute on a pointer type, or something else.

    **Answered (2026-12-16):** deferred, to decide once the compiler port shows how often its code follows links.
4. **Self-relative links and types that cannot be copied (NOTES.md item 7).** Record that relative pointers no longer
   motivate it, since the cage, based and explicit bases avoid the trap, and Jai and Odin removed their built-in
   forms (recommended)? Item 7 would stay open for intrusive lists and other values that point into themselves. Or
   keep relative pointers as one of its uses?

    **Answered (2026-12-16):** item 7 rewritten. Relative pointers no longer motivate it, and it stays open for
    values that point into themselves.
5. **Writing an arena to a file and mapping it back.** Should `std::mem::arena` get these two functions, with
   `Ref<T>` as the link that survives them? Or is that outside std's scope until a program asks?

    **Answered (2026-12-16):** wait for a first user, such as the compiler port's caches.

## Sources

- The user's prototype: `relptr.h`, `demo.c`, `bench.c`, `codegen.c`, `Makefile` and `results.txt` (gcc 13 `-O2
  -march=native`, three rounds).
- [Jai Community wiki, Overview](https://github.com/Jai-Community/Jai-Community-Library/wiki/Overview);
  [Forrest Smith, Learning Jai via Advent of Code](https://www.forrestthewoods.com/blog/learning-jai-via-advent-of-code/).
- [Ginger Bill, Relative Pointers](https://www.gingerbill.org/article/2020/05/17/relative-pointers/);
  [Odin issue 2788](https://github.com/odin-lang/Odin/issues/2788);
  [Odin `core:relative`](https://pkg.odin-lang.org/core/relative/).
- [V8, Pointer Compression in V8](https://v8.dev/blog/pointer-compression); [V8, The V8 Sandbox](https://v8.dev/blog/sandbox).
- [Oracle, Compressed oops](https://docs.oracle.com/javase/8/docs/technotes/guides/vm/performance-enhancements-7.html);
  [Aleksey Shipilёv, JVM Anatomy Quark 23: Compressed References](https://shipilev.net/jvm/anatomy-quarks/23-compressed-references/).
- [Boost.Interprocess, offset_ptr](https://www.boost.org/doc/libs/release/doc/html/interprocess/offset_ptr.html).
- [Swift, `RelativePointer.h`](https://raw.githubusercontent.com/swiftlang/swift/main/include/swift/Basic/RelativePointer.h).
- [Cap'n Proto encoding](https://capnproto.org/encoding.html); [FlatBuffers internals](https://flatbuffers.dev/internals/).
- [Goose reference](https://github.com/aardappel/goose/blob/master/docs/reference.md);
  [Goose benchmark results](https://github.com/aardappel/goose/blob/master/bench/results.md).
- [Zig issue 7769, pinned structs](https://github.com/ziglang/zig/issues/7769);
  [Zig, Goodbye to the C++ implementation](https://ziglang.org/news/goodbye-cpp/).
- [Microsoft, Based pointers](https://learn.microsoft.com/en-us/cpp/cpp/based-pointers-cpp).
- [rkyv, relative pointers](https://rkyv.org/architecture/relative-pointers.html);
  [Linux PREL32 references](https://lkml.iu.edu/hypermail/linux/kernel/1708.1/05018.html);
  [LLVM D72959, relative vtables](https://reviews.llvm.org/D72959);
  [WWDC20 session 10163](https://developer.apple.com/videos/play/wwdc2020/10163/).
- Cove: [Goose performance](goose-performance.md) sections 0, 3, 5c, 7 and 8; [Language-level slices](language-slices.md);
  `NOTES.md` item 7; `docs/spec/9-open-questions.md`; `.agents/ssot/` files `pools.md`, `temporary-receivers.md`,
  `auto-deref.md`, `null-safe-access.md`, `conversions.md`, `lowering.md`, `compose.md`, `generics.md`,
  `bounds-and-operator-traits.md`, `const-methods.md`, `memory.md`, `containers.md`, `array-slices.md`,
  `string-literals-as-str.md`, `impls-on-built-in-and-pointer-types.md` and `editor-support.md`;
  `lib/std/pool.cove`, `lib/std/mem/arena.cove` and `lib/std/ordered.cove`; `editors/vscode/debugger/cove_gdb.py`;
  `src/parse/ast.h`.
