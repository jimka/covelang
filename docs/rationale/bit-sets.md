# Bit sets

**Cost.** A `BitSet` is 32 bytes on 64-bit targets, with one bit per integer of its range in its words. `insert`, `remove`, `flip` and `contains` are a load, a shift and a store or a test. A walk is a `ctz` and an add per element, and a load per word.

On x86-64, `BitSet::count()` runs AVX-512's `vpopcntq` where the processor has it, else Harley–Seal's carry-save adders, one popcount per 64 words. It asks the processor at each call, unless the flags enable VPOPCNTDQ or the build defines `COVE_STD_NO_RUNTIME_SIMD`. A program that calls it then holds libgcc's `__cpu_indicator_init`.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| `count()` on 1,048,576 bits, on a Ryzen 9 7900, where it chooses `vpopcntq` | 0.88 to 0.93 µs | C++'s and Rust's popcount per word: 6.2 to 6.5 µs | [How std compares](../performance.md), default flags, 2026-12-10, at commit 4794612f |
| the same, with `COVE_STD_NO_RUNTIME_SIMD`, which runs SSE2 Harley–Seal | 2.6 to 3.1 µs | | `cove test --bench` of `tests/std` in plan `std-bit-set`'s measurements, 2026-12-08 |
| a walk of a half-full set, at default flags | `while (it.next(&i))`: 294,000 to 304,000 ns | std's first form, whose `next()` returns the element: 350,000 to 354,000 ns | 2026-12-09 |
| the same, with `x86-64-v3` | 217,000 to 225,000 ns | the first form: 252,000 to 256,000 ns | the same |

**Not chosen.**

- A bit-set walk whose `next()` returns the element or `NOT_FOUND`, std's first form: the C compiler kept the index as a value of its own. A walk of a half-full set took 14 to 18% longer than `while (it.next(&i))`, as the table above shows.
- A fixed-size `BitSet<N>`: it needs integer type parameters (spec section 9). A `BitSet` resized once, from an arena, serves meanwhile.
- Compressed bitmaps such as Roaring: another structure, for sparse sets over a large range, not a replacement for a dense bit set.
