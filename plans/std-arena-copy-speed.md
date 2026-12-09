---
depends-on: [std-licence-notes]
---

# Arena Copies Without a memcpy Call — Implementation Plan

## Overview

`Arena::copy_str` ([lib/std/mem/arena.cove:149-157](lib/std/mem/arena.cove#L149)) bumps the arena's top and calls `memcpy` for the string's bytes. For the identifiers of `bench/compare`, 3 to 14 bytes, the call into glibc's `memcpy` is most of the time: std took 2.66 ns per copy against bumpalo's `alloc_str` at 2.46 ns, a ratio of 0.927 at default flags ([docs/performance.md:41](docs/performance.md#L41)). This plan copies 8 to 32 bytes inline with two copies of a fixed size that overlap in the middle, and keeps the `memcpy` call for every other length. A copy of a fixed size compiles to one load and one store, so the common case calls nothing. In the study's prototype, std's time fell 37 to 41%, to 1.6 to 1.8 ns, and the ratio against bumpalo rose to 1.48 to 1.62 in both flag sets. In this plan's measurements of single lengths, 8 to 32 bytes take 39 to 58% of today's time, and lengths that still call `memcpy` take up to 0.24 ns (11%) more ([Addendum: Measurements](#addendum-measurements)); `## Questions for the User

None open. The one question this plan raised was answered on 2026-12-09: lengths that still call `memcpy` (1 to 7 and 33 to 64 bytes) pay up to 0.24 ns more per copy, 1.00 to 1.11 of today's time, after the two range tests. The user chose "Accept the small cost (Recommended)": the 8-to-32-byte path ships as planned, and the implementer records the cost in the Implementation Notes and in `.agents/ssot/memory.md`'s plan choices with that date.

---

## Addendum: Measurements

All on the Ryzen 9 7900 under WSL2 of `docs/performance.md`, 2026-12-09, release profile (`-O2`, LTO, no asserts), clang 20.1.2; "v3" is `-march=x86-64-v3 -mpclmul`. Each figure is `std::bench`'s median of 21 samples, ns per copy.

**The study's prototype on `bench/compare`'s row** (`arena_test::copies_identifiers`, identifiers of 3 to 14 bytes, `char[16]` halves, conditions `s.len - 8 <= 8` and `s.len - 17 <= 15`; logs in `/tmp/claude-1000/s/900594461387/scratchpad/gaps/out/ar-*.txt` and `ar3-*.txt`):

| Flags | std today | std with the change | bumpalo `alloc_str`, same runs | Ratio with the change |
| --- | --- | --- | --- | --- |
| default, 3 runs | 2.67 to 2.71 | 1.69 to 1.82 | 2.75 to 2.78 | 1.54 to 1.62 |
| v3, 2 runs | 2.65 to 2.80 | 1.57 to 1.65 | 2.40 to 2.44 | 1.48 to 1.53 |

In the first default run the change also led the C bump allocator with `memcpy` (2.56 ns, 1.47), `monotonic_buffer_resource` (4.39, 2.5) and Zig's `FixedBufferAllocator` (3.56, 2.04).

**This plan's micro-benchmark, by length.** A scratch project copies one fixed length per pair from a 4 KiB source, at offsets 0 to 7 in turn, 1,024 copies to a reset, today's `copy_str` and the new one interleaved in one binary; "mixed" draws each length from 1 to 40 by xorshift. Two builds per flag set. Run 1's new copy had `char[16]` halves, run 2's `Vec16u8`; below 8 and above 32 the two run the same code. Each cell is the new copy's time as a fraction of today's in the same pair.

| Length | Today, default | Default, run 1 | Default, run 2 | v3, run 1 | v3, run 2 |
| --- | --- | --- | --- | --- | --- |
| 3 | 2.31 to 2.44 | 1.08 | 1.01 | 1.09 | 1.10 |
| 5 | 2.75 to 2.78 | 1.06 | 1.01 | 1.08 | 1.09 |
| 7 | 2.48 to 2.78 | 1.10 | 1.00 | 1.05 | 1.08 |
| 8 | 2.52 | 0.389 | – | 0.420 | – |
| 12 | 2.69 to 2.77 | 0.395 | 0.477 | 0.422 | 0.512 |
| 16 | 2.48 | 0.430 | – | 0.462 | – |
| 17 | 2.49 | 0.526 | – | 0.581 | – |
| 24 | 2.39 to 2.48 | 0.530 | 0.508 | 0.572 | 0.554 |
| 32 | 2.49 | 0.508 | – | 0.551 | – |
| 33 | 2.54 to 2.65 | 1.07 | 0.985 | 1.08 | 1.09 |
| 64 | 2.31 to 2.39 | 1.09 | 1.01 | 1.95 | 1.11 |
| 200 | 3.27 | 1.01 | – | 0.988 | – |
| mixed, 1 to 40 | 2.91 to 3.27 | 0.654 | 0.629 | 0.629 | 0.679 |

v3's run 1 at 64 bytes (4.08 ns against 2.09) did not repeat in run 2 and is taken as that build's layout. In the same binaries, `Vec16u8` halves took 0.935 to 0.989 of `char[16]` halves' time at 17, 24 and 32 bytes.

**Code generation.** The C that the new `copy_str` lowers to, with `alloc` beside it, was compiled with clang 20 at `-O2`, at `-O2 -march=x86-64-v3` and for `aarch64-linux-gnu` (`/tmp/claude-1000/s/900594461387/scratchpad/arena-copy/asm/`). On x86-64 each range test is a `lea` and one `cmp`/`ja`, the same as `s.len - 8 <= 8`. 8 to 16 bytes are two `movq` loads and two stores; 17 to 32 two `movups` loads and two stores, `vmovups` with v3; on AArch64 `ldr`/`ldur` of `x` and `q` registers. Only the `else` branch calls `memcpy`. With `char[16]` halves clang kept the tail in a stack slot (`movaps %xmm0, (%rsp)` and back) at `-O2` and with v3; `Vec16u8` halves stay in registers. The prototype's arena tests, `## Tests`' two included, passed in debug, `--release`, `--release --cflag -UNDEBUG` and debug under `-fsanitize=undefined` (27, 25 with 2 skipped, 27 and 27).

**Variants measured and not chosen** (one build per flag set, same micro-benchmark): one range test for 8 to 32 with the 8-or-16 choice inside cost the same as two tests on every length (0.99 to 1.02 of today's at default and 1.08 to 1.10 with v3 below 8 and above 32). Inlining 1 to 7 bytes too, 4 to 7 as two 4-byte halves and 1 to 3 as the first, middle and last byte, made 3 to 7 bytes 0.62 to 0.83 of today's at default and 0.76 to 1.01 with v3, and mixed lengths 0.54 and 0.73, but 33 and 64 bytes 1.08 to 1.13 at default and 1.49 to 1.52 with v3.

---

## Notes

[^codegen]: Checked on the C the method lowers to, with clang 20 at `-O2`, with `x86-64-v3` and for AArch64 ([Addendum: Measurements](#addendum-measurements), Code generation). `Vec16u8` rather than a `char[16]` array, because clang kept a `char[16]` tail half in a stack slot between its load and its store; `Vec16u8` stays in a register and measured 1 to 6% faster at 17 to 32 bytes. `Vec16u8` is a portable vector type (`std::types::vector`), one SSE2 or Neon register, scalar code where a target has no vectors, so the method needs no target file.

[^loads-first]: A `Str` that points at memory at or above the top is a view of freed memory, so this is a misuse, but it costs nothing to get right: the prototype loads first too. `memcpy` itself, in the other branch, has undefined behaviour for overlapping buffers, as today.

[^other-lengths]: The figures are the addendum's micro-benchmark. One range test with the 8-or-16 choice inside measured the same as two tests, so the plan keeps the simpler two-branch chain. Making 1 to 7 bytes inline too sped those lengths up but slowed 33 and 64 bytes by up to 52% with `x86-64-v3` in its build; it also goes past the user's 8 to 32, so it is not part of this plan (`## Non-Goals`).

[^resize]: `arena_resize` runs when a `List` or `String` over `arena.allocator()` grows, copying the old block, whose size starts at a container's first capacity and doubles. Its call already goes through `AllocatorFunctions`, and its lengths are not the identifiers' 3 to 32 bytes.
