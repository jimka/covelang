# Bit sets

**Cost.** A `BitSet` is 32 bytes on 64-bit targets, with one bit per integer of its range in its words. `insert`, `remove`, `flip` and `contains` are a compare, a load, a shift and a store or a test. A walk is a `ctz` and an add per element, and a load per word.

On x86-64, `BitSet::count()` runs AVX-512's `vpopcntq` where the processor has it, else Harley–Seal's carry-save adders, one popcount per 64 words. It asks the processor at each call, unless the flags enable VPOPCNTDQ or the build defines `COVE_STD_NO_RUNTIME_SIMD`. A program that calls it then holds libgcc's `__cpu_indicator_init`.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| `count()` on 1,048,576 bits, on a Ryzen 9 7900, where it chooses `vpopcntq` | 0.88 to 0.93 µs | C++'s and Rust's popcount per word: 6.2 to 6.5 µs | [How std compares](../performance.md), default flags, 2026-12-10, at commit 4794612f |
| the same, with `COVE_STD_NO_RUNTIME_SIMD`, which runs SSE2 Harley–Seal | 2.6 to 3.1 µs | | `cove test --bench` of `tests/std` in plan `std-bit-set`'s measurements, 2026-12-08 |
| a walk of a half-full set, at default flags | `while (it.next(&i))`: 294,000 to 304,000 ns | std's first form, whose `next()` returns the element: 350,000 to 354,000 ns | 2026-12-09 |
| the same, with `x86-64-v3` | 217,000 to 225,000 ns | the first form: 252,000 to 256,000 ns | the same |

The compare is the check that the integer is below the set's size. It runs in every build, as the index check of a `List` does, since a wrong integer would otherwise read or write outside the set's memory without a word. For the same reason the operations on two sets compare their sizes once a call. The times below were measured for plan `std-release-checks` (2026-12-27, Ryzen 9 7900, clang 20.1.2, a project's release profile), on a machine with other work, so differences below 10% mean little:

| Work | Unchecked | Checked |
| --- | --- | --- |
| `insert` at random, 4,096 bits / 1M bits, each | 0.36 / 0.41 ns | 0.33 / 0.41 ns |
| `contains` at random, 4,096 bits / 1M bits, each | 0.28 / 0.37 ns | 0.31 / 0.38 ns |
| Sieve of Eratosthenes up to 1M | 1.21 ms | 1.27 ms |
| `union_with`, 64 / 1,000 / 1M bits, a call | 1.4 / 2.7 / 2,100 ns | 1.4 / 2.9 / 2,120 ns |
| `is_subset`, 64 / 1,000 / 1M bits, a call | 1.7 / 2.5 / 1,780 ns | 1.8 / 2.7 / 1,770 ns |

`insert_unchecked` and `contains_unchecked` are for an integer already proven, where a measurement shows the check, as [`at_unchecked`](arrays-as-slices.md) is on the containers. Debug builds `assert` the integer. In a release build, a wrong one reads or writes outside the program's memory, or sets a bit past the size, which makes `count()`, `==`, `find` and the walk wrong.

What they gain depends on the loop around them, so measure yours. These are 1,048,576 operations at random on 1M bits, in a release build (2026-12-29, Ryzen 9 7900, clang 20.1.2). Each figure is the range of five runs for the first loop and three for the second:

| Loop | Flags | `insert` | `insert_unchecked` | `contains` | `contains_unchecked` |
| --- | --- | --- | --- | --- | --- |
| indices and count read through a pointer to a struct | default | 610 to 637 µs | 490 to 511 µs | 445 to 465 µs | 375 to 385 µs |
| the same | `x86-64-v3` | 554 to 576 µs | 508 to 541 µs | 437 to 461 µs | 407 to 426 µs |
| indices in a static array, constant count | default | 452 to 458 µs | 455 to 470 µs | 404 to 409 µs | 384 to 396 µs |
| the same | `x86-64-v3` | 465 to 468 µs | 399 to 402 µs | 382 to 411 µs | 417 to 427 µs |

**Not chosen.**

- Checks in debug builds only, std's first form: a wrong integer in a release build changed memory outside the set.
- A bit-set walk whose `next()` returns the element or `NOT_FOUND`, std's first form: the C compiler kept the index as a value of its own. A walk of a half-full set took 14 to 18% longer than `while (it.next(&i))`, as the table above shows.
- A fixed-size `BitSet<N>`: it needs integer type parameters (spec section 9). A `BitSet` resized once, from an arena, serves meanwhile.
- Compressed bitmaps such as Roaring: another structure, for sparse sets over a large range, not a replacement for a dense bit set.
