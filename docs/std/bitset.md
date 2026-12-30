# std::bitset

[The standard library](README.md)

`std::bitset` is a set of small integers. `BitSet` holds the integers from 0 to `size() - 1`, its range, one bit each in
64-bit words, and its elements are those whose bit is set. `s.resize(n)` changes the range; `s.insert(i)`,
`s.remove(i)`, `s.flip(i)` and `s.contains(i)` cost a compare, a load, a shift and a store or a test, and `s.count()` counts the elements a
word at a time, or on x86-64 16 or 64 words a step with SIMD. A set keeps a `const Allocator *` from [std::mem](mem.md),
and a zero-initialized set has size 0 and allocates from `mem::heap`. `resize` returns an `Error` from
[std::error](error.md) that the caller must use. `import std::bitset;` gives these names as `bitset::name`, and passes
on `size_t` and `Error`, so `bitset::Error` and `e.failed()` need no other import.

```cove
// visited.cove
import std::bitset { BitSet };
import std::io;

int main() {
    BitSet seen = {};

    if (seen.resize(100).failed()) {
        return 1;
    }

    for (size_t i = 0; i < 100; i += 7) {
        seen.insert(i);
    }

    BitSet odd = {};

    if (odd.resize(100).failed()) {
        seen.free();

        return 1;
    }

    for (size_t i = 1; i < 100; i += 2) {
        odd.insert(i);
    }

    seen.intersect_with(&odd);
    io::printf("%zu odd multiples of 7:", seen.count());
    auto it = seen.iter();
    size_t i;

    while (it.next(&i)) {
        io::printf(" %zu", i);
    }

    io::printf("\n");
    seen.free();
    odd.free();

    return 0;
}
```

It prints:

```console
7 odd multiples of 7: 7 21 35 49 63 77 91
```

[The `std::bitset` reference](../api/std/bitset.md) gives each name. The module passes on `size_t` and `Error`.

`insert`, `remove`, `flip`, `contains`, `insert_unchecked`, `contains_unchecked`, `iter()` and `it.next(&i)` are written
`inline`, a hint: what to inline is the C compiler's choice. The costs are the work of each method's body.

[The reference](../api/std/bitset.md#impl-BitSet) gives each method with what it does and costs.

- An integer passed to `insert`, `remove`, `flip` or `contains` must be below `size()`, which every build checks. One
  that is not prints the line of the call, `main.cove:9: 100 is not below the size of the BitSet, 100`, and aborts.
  None of them grows the set: `resize` does.
- `s.insert_unchecked(i)` and `s.contains_unchecked(i)` do the same as `insert` and `contains`, but only debug builds
  check the integer. In a release build, a wrong one reads or writes outside the program's memory, or sets a bit past
  the size, which makes `count()`, `==`, `find` and the walk wrong. Use them only where the integer is proven and a
  measurement shows the check ([the timings](../rationale/bit-sets.md)).
- `union_with`, `intersect_with`, `difference_with` and `is_subset` take a set of the same size, which every build
  checks too: `main.cove:9: the BitSets have different sizes, 100 and 20`. `s.union_with(&s)` is allowed. `==` compares
  the sizes first, so sets of two sizes are unequal.
- A walk holds a copy of the set's word pointer, so it is valid until the set is resized or freed. An insert or a
  removal during a walk may or may not be seen by it, since it holds the current word's remaining elements.
- A failed `resize` returns `OUT_OF_MEMORY` (or the allocator's `Error`) and leaves the set as it was. The words
  never shrink until `free()`.
- A set has one owner, as a `List` does: copying the struct copies the word pointer, so only one copy may change the
  set or be freed. `free()` leaves it of size 0 and reusable, and a second `free()` does nothing. The allocator must
  outlive the set.
- A set of fixed size is a `BitSet` resized once, from an arena when it must not touch the heap: `BitSet<N>` needs
  integer type parameters, which are deferred ([spec section 9](../spec/9-open-questions.md)).
- `size()`, `contains`, `contains_unchecked`, `count()`, `find`, `iter()`, `is_subset` and `==` may be called on a
  `const` value; the others change the set ([the rules](README.md#rules-for-every-module)).
- On x86-64, `count()` asks the processor for `vpopcntq` or AVX2 where the flags leave the choice open, and
  `-DCOVE_STD_NO_RUNTIME_SIMD` in `[build]`'s `cflags` turns the asking off
  ([Instruction sets](../build/compiling.md#instruction-sets)).

## How it works

Integer `i` is bit `i % 64` of word `i / 64`. The set keeps one rule: every bit at or above `size()` in its words in
use is 0. `resize` keeps it, clearing the cut-off bits of the last word when it shrinks and zeroing the words it adds
when it grows, so `count()`, `==`, `find` and the walk read whole words with no mask. The union, intersection,
difference and subset loops read both sets' word pointers into locals first, so that the C compiler, which cannot
tell that a store through the words leaves the set's fields alone, vectorizes them; `is_subset` tests 16 words at a
time, so its inner loop stays vectorized and it still stops early.

A walk holds the current word's remaining elements; `next(&i)` writes the lowest, by `ctz`, and clears it, loading
the next nonzero word when none is left. It returns whether there was one and writes it through the pointer, so the
caller's loop tests the walk's own result: returning the element or `NOT_FOUND` kept the index as a value of its own,
and a walk of a half-full set took 14 to 18% longer, 350,000 to 354,000 ns against 294,000 to 304,000 at default flags
and 252,000 to 256,000 against 217,000 to 225,000 with `x86-64-v3` (plan std-bitset-walk-speed, 2026-12-09).

`count()` calls `popcount::count(words)` of `std::bitset::popcount`, a leaf module that any array of 64-bit words may
use as a `Slice<const uint64_t>` ([std::slice](slice.md)). On x86-64 its target file compiles three kernels into every
build: Harley–Seal's carry-save adders over 32-byte vectors, which add 16 vectors so that only one in 16 needs a
population count, once in SSE2 pairs and once in AVX2 registers, and AVX-512's `vpopcntq`. It chooses among them as
[Instruction sets](../build/compiling.md#instruction-sets) says: the flags' widest where they enable VPOPCNTDQ, else the widest
the processor runs, unless the build defines `COVE_STD_NO_RUNTIME_SIMD`. Elsewhere `std::bitset::popcount::portable`, a
popcount per word, which the C compiler turns into Neon's `cnt` on AArch64, runs.

[How std compares](../performance.md) measures `BitSet` against C++'s `std::bitset`, Rust's `bit-set` and Zig's
`DynamicBitSet`.
