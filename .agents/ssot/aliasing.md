# Aliasing

Cove passes `restrict` through as written and adds it nowhere; std writes no `restrict`, and a loop copies into a local what a store could otherwise make it read again.

## Decisions

No `restrict` in std (user decision, 2026-12-23, on [research/restrict.md](../../research/restrict.md)): std's functions take no `restrict` parameters. A loop that stores through a pointer, and reads a field of `self` or a value behind another pointer that it never writes, copies that value into a local before the loop, as `BitSet`'s `union_with`, `intersect_with` and `difference_with` and `sort`'s `_partition` and `_partition_stable` do; [docs/conventions.md](../../docs/conventions.md) (Functions) states the idiom for all Cove code. The research's reasons: no std function measured faster with `restrict` (the stable sort's two-buffer routines, `std::math::arrays`' `length_f`, `length_d`, `affine_f` and `affine_d`, and `Builder::printf` with `restrict` on its `self` patched into the generated C); clang 20 honours `restrict` only on a function parameter, never on a local or a struct member, so a `Slice<T>` parameter cannot carry it; and it would add contracts no tool checks, breaking ones std has (`normalize_f(v, v, n)` and `transform_f` in place, `a.union_with(&a)`).

Cove adds `restrict` nowhere in the C it writes, and the research recommends keeping it so: Cove cannot prove two pointers apart, and where they are apart, the processor already runs the loads early. This is the current state and the research's recommendation, not a user decision.

## Known gaps

- The research measured at `-O2` on x86-64 (Zen 4) only, with clang 20; `-O3`, `x86-64-v3`, AArch64 and RISC-V hardware were not measured. A new kernel whose loop clang vectorizes behind an overlap check, and whose calls are mostly a word or two long, is the one place `restrict` measured a gain (about a cycle per call on `BitSet`'s word loop at 1 and 2 words, a loss at 4); measure such a kernel before adding it.
