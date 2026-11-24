# Goose performance techniques: what Cove can adopt, with measurements

Date: 2026-11-21. Scope: research only. It summarises Goose ([github.com/aardappel/goose](https://github.com/aardappel/goose),
Apache-2.0), a language that compiles to C, from its documents and benchmarks, and quotes none of its code. The
experiments were in a directory called `$X` below, and the harness, the Goose checkout and the compiler build it
names under `scratchpad/`; none of them was kept, only this report. It describes Cove as it was on that date: `String`,
for one, then kept 30 bytes inline.

## 0. Summary

| Result | Number (median of 5–9 interleaved runs, gcc 13 -O2 unless noted) |
|---|---|
| Cross-module calls to small non-`inline` functions, default per-module build | baseline |
| ... with `-flto` (via `cove.project` cflags+ldflags, works today) | **1.84–1.87x** faster overall (3.1–3.5x on a vector-math kernel) |
| ... with a hand-made unity TU | 1.75x (gcc), 1.86x with `-fwhole-program`; clang 1.87x |
| ... with Cove's `inline` keyword on the callees | 1.85x: same as LTO |
| binary-trees, depth 18: malloc/free vs a Goose-style mmap arena (written in Cove) | **12.1x** (gcc), 5.0x (clang); peak RSS 33.8 → 18.4 MB |
| ... the arena with 8-byte nodes and 4-byte self-relative links | 4.8x vs malloc, RSS 12.6 MB (2.7x less) |
| ... Goose's own generated C for the same benchmark | 0.17 s, vs 0.12–0.31 s for Cove arena variants. Cove matches Goose (0.174 s) once the recursion's base case is inlined by hand |
| Goose's "expert C++" (vector arena, u32 indices) | 0.28–0.34 s: the Cove arena beats it, as Goose does |
| Pushing 400M u32 into one growable vector | naive Cove realloc vector 1.10 s; with the slow path taking no pointer to the vector (a multiple-return helper) 0.34 s; arena top, no capacity check, 0.23 s |
| 8M small vectors (0–31 u32 each), all live | heap vectors 1.40 s / 928 MB; arena 0.26 s / 705 MB (**5.4x**, 1.32x less memory) |
| Many small adjacency lists (2M vertices, 12M edges): inline capacity 8 vs heap vector | **3.5x** faster overall, 1.52x less memory. Capacity 4 gives only 1.76x, so the right N matters |
| 32-bit self-relative links vs 8-byte pointers | half the memory. Traversal time equal when bandwidth-bound or cache-resident, up to 2.4x faster near the L3 boundary (noisy), 1.26x at 64 MB |

Ranked recommendations (detail in §7):

1. Offer LTO for release builds. It is a driver flag or documentation, since it already works through cflags/ldflags.
2. A `std::mem` arena with a top-of-arena vector builder. This is std only.
3. Std container rules: keep the slow path out of line, and do not let `self` escape in the hot path.
4. An inline-capacity small vector in std, using a type-carried capacity workaround that works today.
5. 32-bit handles relative to a pool base rather than self-relative references.
6. Integer generic parameters, a language change that is deferred by spec 8.
7. A unity build mode. It is mostly subsumed by LTO and costs about 6x full-build wall time.

Packed-by-default layouts, lifetime inference and Goose's other language-level memory model are not adoptable without breaking C compatibility.

## 1. Sources read

From the Goose repository (master, cloned to `scratchpad/goose`; read, not executed, except for its CMake build and its compiler on one benchmark, see §5e):

- From the first pass: `README.md`, `bench/summary.md`, the first part of `docs/goose_spec.md`, and `docs/implementation.md` §1–4.
- This pass, through a reading subagent whose citations I spot-checked:
  - `docs/implementation.md`: §5 BCE, §6 Code generation (all subsections), §7 Runtime, §9 Writing fast Goose.
  - `docs/goose_spec.md`: Appendix C (calling convention) and Appendix E.
  - `bench/results.md`, `bench/design.md`, `bench/notes.md`, `bench/slot_pool.md`, `bench/slice_pool.md`, `bench/pool_workloads.md`.
  - `bench/cpp/bintrees.cpp` and `bench/cpp/bench.h`, `bench/goose/bintrees.goose`, `bench/run_bench.py` (build flags).
  - `CMakeLists.txt` and `cmake/*.cmake`.
- From Cove: `CLAUDE.md`, `docs/tour.md`, `docs/spec.md` §8, `docs/build.md`, `src/backend/cc.{h,cpp}`, and the `src/main.cpp` call sites.

One correction to the first pass: Goose does not mark single-caller functions `noinline` in general. `GS_NOINLINE` applies only to a callee used only on a cold path (a guard's else, or an arm that returns or aborts) that is too big for its inline rules. The reason given is that the C compiler otherwise inlines a static single-caller function whatever its size (impl:4233-4243).

## 2. Environment and method

- **Hardware and tools:**
  - AMD Ryzen 9 7900 (WSL2 shows 10 CPUs, 32 MB L3), Linux 5.15 under WSL2, transparent huge pages `always`.
  - gcc 13.3 (the default `cc`) and clang 18.
  - perf from `/usr/lib/linux-tools/6.8.0-149-generic/perf`; the `perf` wrapper on PATH does not work for this kernel.
- **Compiler under test:** `build/release/cove` in the repo is stale (built 15:58, before the generics merges, so it rejects `struct Pair<T>`). I built a fresh release compiler from `git archive HEAD` in `scratchpad/covesrc` (`make PROFILE=release`) and used it throughout.
- **Harness:** `scratchpad/tools/bench.py`.
  - It runs labelled commands N times, interleaved (one warm-up each), and reports the median, min, max and spread of wall time, of each `T key=value` field the program prints on stderr (in-program `CLOCK_MONOTONIC` timings per phase), and of peak RSS (`wait4` `ru_maxrss`).
  - "Speedup" is median(first row) / median(row).
- **Noise:** spreads are mostly 1–10%. Pointer-chasing at sizes near the L3 boundary is very noisy (spread up to 120%), and those rows are flagged. Differences under about 5% are treated as no difference.

## 3. Techniques table

Requirement levels: **std** = std library module only; **driver** = build driver/`cove.project`; **backend** = C emission; **language** = spec change. "Goose's effect" is self-reported in its own notes unless marked *measured here*.

| # | Technique (Goose) | Goose's claimed effect | Adoptable in Cove? How | Level |
|---|---|---|---|---|
| 1 | Whole program as one C TU, all functions `static` | lets the C compiler inline everything, runtime included (`--standalone` in all benchmarks) | Yes. LTO gives the same result with no source changes, or a unity mode. *Measured here: 1.75–1.87x on cross-module-call-heavy code* | driver |
| 2 | Data stacks: bump allocation in 2 GB `MAP_NORESERVE` reservations, guard gap, no capacity checks, free = one store | bintrees 15.6x vs idiomatic C++, 1.9–2.0x vs expert C++ | As an opt-in `std::mem` Arena. Invariants not enforceable; debug asserts are cheap. *Measured here: 12x vs malloc on bintrees, 5.4x on many small vectors* | std |
| 3 | Topmost value grows in place, no capacity check | push 3.1x vs idiomatic C++, 1.2–1.9x vs expert | Arena vector builder. *Measured: 1.5x over a well-written realloc vector, 4.8x over the naive one* | std |
| 4 | Stack tops cached in locals (uint8_t stores alias, §6.10) | needed for most of the above; bintrees' win over Rust came from caching the pool top (notes:449) | Not a backend job for Cove. As a std design rule: keep container headers in registers by not letting `self` escape. *Measured: 3.2x on vector push* | std (guideline) |
| 5 | Relative references `T&<u32>`, `<u16>` | sexp 1.3x smaller; tree 12-byte nodes; LRU 1.5x *slower* with self-relative links (offset arithmetic on the chase path) | Self-relative `Rel32<T>` works and compiles to 2–5 instructions, but copying or a non-lvalue receiver silently breaks it. Recommend pool-base-relative indices instead | std; self-relative safely needs language |
| 6 | Inline fixed-capacity arrays `T[..N]` | records 2.0–2.3x vs Rust, 4x memory | Hand-specialized SmallVec today. *Measured 3.5x / 1.5x memory*. Generic over N needs integer generic parameters (deferred, spec 8) or the type-carried `sizeof(C)` workaround that works today | std, or language |
| 7 | Packed structs by default, aligned(1) scalars | dropping pack(1) on gap-free layouts measured no difference (notes:774) | No as a default (breaks C ABI and layout compatibility). A per-struct attribute is a user choice | (none) |
| 8 | Static lifetime inference, at most one resizable value per stack | enables 2–3 | No: needs ownership in the type system | (none) |
| 9 | Slot pools and slice pools with freelists (B+ tree of free spans) | slot_pool 0.91x the builtin; slice_pool ~1.0x | Yes, as std pools on top of the arena (fixed-size freelist is about 50 lines) | std |
| 10 | Bounds checks + BCE | checks on loaded indices are perfectly predicted, "no measurable cost" on clang (notes:337); BCE matters on MSVC (blur +82–191%) | Cove has no bounds checks, so nothing to eliminate | n/a |
| 11 | Function values are compile-time only and spliced inline | higher-order code becomes loops | Cove's monomorphized generics plus `inline` already get this when the function pointer is a constant the C compiler sees | n/a |
| 12 | Base-case inlining at recursive self-calls (§9.6) | "halves calls on tree walks" | Not done by Cove (Cove inlines nothing itself, a recorded decision). gcc does it sometimes, by luck. *Measured: 1.8x on bintrees when done by hand* | backend (conflicts with a decision) |
| 13 | Out-of-line `noinline` cold callees | keeps hot functions under inline thresholds. Abort sites cost ~24 inline-cost units each in clang, and marking them cold does not help (pool_workloads.md:107-118) | std guideline: slow paths in separate `[[gnu::noinline]]` functions. *Measured: required for the vector results* | std (guideline) |
| 14 | Destination passing, NRVO, `_er` twins for append | in-place construction | C compilers already do RVO for struct returns; Cove's multiple returns lower to a struct. Nothing to add | n/a |
| 15 | Slices and fat refs split into scalar parameters | matters on Win64/AArch64, where 16/32-byte structs go by reference; a parser "spent half its time" there (impl:5303-5321) | Relevant for `std::string::Str` on Windows and AArch64 only; SysV x86-64 passes 16 bytes in registers. Note for later | backend (later) |
| 16 | `restrict` on large by-value aggregates (>256 B passed by pointer) | avoids memcpy at each call | Low value for Cove; C passes big structs by hidden copy already | (none) |
| 17 | Magic-number division for loop-invariant divisors (libdivide style) | 4.3–7x on modulo loops | Library function in std (`std::math::Divider`), opt-in | std |
| 18 | Unsigned `/ % >>` when sign is proven; wrapping arithmetic via unsigned casts | lets the compiler use cheap ops | Not applicable: Cove keeps C semantics | n/a |
| 19 | `&&`/`||` in conditions as goto chains; speculative `&`/`|` in straight-line loops | +1.5% geomean; 5.4x on a match count, but 25–30% slower elsewhere | No: C compilers already handle C's operators; Goose had this problem because of its own lowering | n/a |
| 20 | Strip-mining, in-order float sums in 8 lanes, restated loops | 4–8x on specific loops | No: compiler territory; a user can write it in C | n/a |
| 21 | `simd fn` with per-level `target()` copies and a cpuid dispatcher (not `target_clones`) | base64 0.58 → 0.10 s; whole-suite AVX2 only 1–4% | Possible later as an attribute passed through to C; out of scope | language/backend (later) |
| 22 | FP contraction off TU-wide | bit-identical results; contraction 2x *slower* on matmul under AVX-512 | Cove emits `-std=c2x`, where gcc already defaults to `-ffp-contract=off`; clang's default is `on` within an expression. Document only | (none) |
| 23 | Inline small memeq/memcpy (≤16 B overlapping words), own integer formatting | memcmp call "a fifth of the time" on ~60 B keys; string building up to 20% faster | Yes, in `std::string` (`Str` equality, `String` append) | std |
| 24 | `print` builds a line and makes one `fwrite` | robustness, speed | Already std-io territory; optional | std |
| 25 | `MADV_NOHUGEPAGE` on the first 2 MB of each region; halving retry on reservation failure; `MADV_DONTNEED` trim | most stacks hold a few bytes, and THP would commit 2 MB each | Yes, inside `std::mem` Arena (`reserve`, `trim`) | std |

## 4. Goose benchmark attributions (from bench/results.md and notes.md)

Clang column, Goose speed over the best row of each tier (above 1 means Goose wins). Mem is memory vs the best Rust row. Attributions are Goose's own; the reading subagent supplied the citations.

| bench | vs idiomatic C++ | vs expert C++ | vs Rust | mem vs Rust | Goose's attribution |
|---|---|---|---|---|---|
| bintrees | 15.82 | 2.00 | 1.16 | 0.99 | pool released by resetting the stack pointer; the win over Rust came from keeping the builder's pool top and count in locals |
| interp | 6.13 | 1.39 | 1.29 | 2.04 | variable-size nodes (5–9 B vs 12) plus case-function dispatch |
| scene | 7.06 | 1.22 | 1.02 | 1.35 | 117 B node with inline child links |
| graph | 5.49 | 1.23 | 1.32 | 1.00 | CSR plus u32 index types; the rewrite alone gave 1.08–1.21x |
| tree | 4.07 | 1.12 | 1.03 | 1.00 | 12 B nodes with relative refs, no per-node alloc or teardown |
| lru | 4.23 | 1.09 | 1.09 | 1.03 | `in pool` links; self-relative links cost 1.5x |
| sexp | 3.41 | 1.18 | 1.16 | 2.43 | inline text, 4-byte links (1.3x smaller than 8-byte) |
| strlist | 3.27 | 1.20 | 1.22 | 1.04 | owned strings packed contiguously |
| push | 3.08 | 1.93 | 1.08 | 1.00 | references stay stable across pushes, no realloc |
| records | 2.28 | 1.42 | 2.02 | 3.98 | variable-size enum elements, text inline |
| respond | 2.08 | 1.01 | 1.35 | 1.00 | inline DTO, no heap |
| blur | 3.96 | 1.16 | 1.12 | 1.00 | loop-invariant view hoist (clang); BCE only on MSVC |
| calc | 3.74 | 0.91 | 0.89 | 1.00 | loss: global cursor, `return from` check, varint decode |
| particles, sum | ~1.0–1.5 | ~1.0–1.1 | ~1.0 | 1.00 | controls, no advantage expected |
| **geomean** | 3.54 | 1.26 | 1.19 | 1.25 | |

How those numbers were produced:

- **Setup:** Windows, MSVC and clang-cl `/O2`, one TU per program, no `-march`, no LTO. Rust `-O -C codegen-units=1`.
- **Shape of the wins:** almost all of them against *expert* C++ come from layout (inline variable-size data, 4-byte links, no per-node heap) and from bump allocation with in-place growth. Codegen-side wins are small and specific (`&&` lowering +1.5% geomean; SIMD 1–4% suite-wide).
- **Lesson for Cove:** layout and allocation, not C emission, is the lever. A C-emitting Cove gets the codegen parity Goose already has against C++ for free.

## 5. Experiments

### 5a. Cross-module inlining (`$X/xmod`, `$X/build_xmod.sh`)

**Setup.** A project with modules `vec` (struct `Vec3` and an impl with `make`, `add`, `scale`, `dot`) and `hash` (a splitmix64 `mix` and an open-addressing `Set` with `insert` and `has`). `main` runs four kernels and times each in-program:

- `vec`: 60000 steps over 4096 particles, `pos[i] = pos[i].add(vel[i].scale(0.01f)); energy += vel[i].dot(pos[i])`;
- `build`: 500k inserts;
- `probe`: 40M `has`;
- `mix`: 400M `hash::mix`.

`xmod_inline` is the same source with `inline` on the seven functions. Variants:

- per-module `-O2`;
- `-flto` (`cflags = ["-O2","-flto"]`, `ldflags = ["-flto","-O2"]` in `[profile.release]`);
- clang `-flto=thin`;
- a unity TU made by hand (`#include` of every generated `.c` in `build/release/c`), compiled with `-std=c2x -I c -I source -I <lib>`;
- gcc unity with `-fwhole-program`;
- the `inline` keyword;
- side note: `-march=native` on the gcc unity build.

**Commands.** `./build_xmod.sh`, then `python3 ../tools/bench.py 9 gcc_O2=./bin_gcc_O2 …` (results in `$X/xmod_results.txt`).

**Results** (median s, 9 runs, spread 1–9%):

| variant | total wall | vec | probe | mix | speedup (wall) |
|---|---|---|---|---|---|
| gcc -O2 per-module | 1.760 | 0.770 | 0.477 | 0.503 | 1.00 |
| gcc -flto | 0.943 | 0.250 | 0.408 | 0.278 | 1.87 |
| gcc unity | 1.007 | 0.249 | 0.470 | 0.277 | 1.75 |
| gcc unity -fwhole-program | 0.946 | 0.247 | 0.409 | 0.279 | 1.86 |
| gcc `inline` keyword | 0.948 | 0.247 | 0.411 | 0.278 | 1.86 |
| gcc unity -fwhole-program -march=native | 0.875 | 0.178 | 0.417 | 0.271 | 2.01 |
| clang -O2 per-module | 1.942 | 1.079 | 0.436 | 0.418 | 0.91 |
| clang -flto | 0.957 | 0.223 | 0.403 | 0.319 | 1.84 |
| clang -flto=thin | 0.955 | 0.229 | 0.403 | 0.314 | 1.84 |
| clang unity | 0.940 | 0.228 | 0.387 | 0.316 | 1.87 |
| clang `inline` keyword | 0.952 | 0.228 | 0.396 | 0.315 | 1.85 |

**Interpretation.**

- **Same result whichever way the body becomes visible:** LTO, unity and the `inline` keyword all reach 1.84–1.87x, with the vector kernel at 3.1–3.5x. Disassembly: in the per-module build `main` calls `vec__Vec3__add`, `__scale` and `__dot` (each a 3–4 instruction function) once per element.
- **gcc unity alone keeps calls:** it still calls `hash__Set__has` and `__insert`, so probe gains nothing (0.470 vs 0.477). gcc inlines exported (non-static) functions less eagerly than static ones in a TU. `-fwhole-program`, or LTO's linker resolution, removes the difference.
- **What a unity mode would need:** to emit everything `static` (as Goose does) or pass `-fwhole-program`. clang inlined them without that.

**Unity-build feasibility.**

- **Clash probe** (`$X/clash`): two modules with the same `static` function and variable names, and a generic copy `box::first<int>` used by both, compile as one TU with no clash. Module statics are mangled (`a__helper`, `b__helper`), and generic copies are guarded by `#ifndef box__first__int__copy__`.
- **Only real hazard:** a `#define` in one module's `.c` stays defined for every later module (`LIMIT` leaked from `a.c` into `b.c`). Spec 2.2 says macros stay in their file.
- **Sweep** (`scratchpad/tools/unity_sweep.sh`): every `tests/run/*` program was emitted, compiled as one TU with the test runner's strict flags (`-pedantic-errors -Werror -Wall -Wextra -Wstrict-prototypes -Wmissing-prototypes …`) at `-O2`, run and compared with `expected.txt`.
  - 51 of 52 pass.
  - The failure (`null_safe`) is not unity-specific: its single `.c` fails the same way at `-O2` per-module (see §6).

**Build-time cost** (`$X/buildtime`: a synthetic project of 40 modules × 40 methods, 18k lines of C, 10 cores):

| build | full build wall | rebuild after editing one module |
|---|---|---|
| gcc -O2 per-module, `-j` 10 | 1.12 s (7.1 s CPU) | 0.37 s |
| gcc `-flto=auto` | 0.97 s (1.6 s CPU) | 0.79 s |
| clang `-flto=thin` | 2.06 s | n/a |
| unity, gcc -O2 | 6.63 s | 6.6 s (everything) |
| unity, gcc -O2 -fwhole-program | 2.65 s | 2.65 s |
| unity, clang -O2 | 7.92 s | 7.9 s |

In this synthetic, LTO costs roughly nothing on a full build and about 2x on an incremental one. Unity serializes the build, about 6x slower here, and makes every edit a full rebuild.

**What a built-in mode would require (driver).**

- **LTO.** Adding `-flto` to both `CcCommand::cflags` and `ldflags` is enough. `compile_incrementally` already relinks when the command stamp changes.
  - Options: a key such as `[profile.release] lto = true` / `"thin"` (in `src/project/project.cpp`), or a `--lto` flag (`src/main.cpp`), mapping to `-flto=auto` for gcc and `-flto=thin` for clang.
  - About 20–40 lines plus docs and a project test.
  - Caveats: the compiler is detected only by command name today. clang LTO needs the LLVMgold plugin or lld (present here). gcc warns about serial LTRANS without `=auto`.
  - **Zero-code alternative:** document the cflags+ldflags recipe in `docs/build.md`. Measured above, it already works.
- **Unity.** About 60–100 lines in `src/backend/cc.cpp` and `src/main.cpp`:
  - write `unity.c` that `#include`s each module's `.c` in build order;
  - after each module, `#undef` every macro its `.c` defined. The emitter passes preprocessor lines through without interpreting them, but recognising `#define NAME` lines is easy;
  - compile once with `-fwhole-program` (gcc), or emit `static` on every non-`main` function;
  - skip `-MD` incrementality.
  - Remaining risk: passthrough C in two modules that defines the same file-scope `static` name, or `#include`s a header that defines `static` objects differently under per-module macros.
  - Benefit over LTO: none measured beyond equal speed, so it is low priority.

**Caveat.** This benchmark is the best case for inlining, made of tiny functions in hot loops. In code where cross-module calls are rare, all variants converge. The `build` kernel is too short (9 ms) to read.

### 5b. Arena modelled on Goose data stacks vs malloc (`$X/arena`)

**The arena** (`$X/arena/source/arena.cove`, about 80 lines of Cove):

- `Arena { char *top; char *last; char *base; char *end; }`.
- `Arena::reserve(bytes)` does `mmap(PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS|MAP_NORESERVE)` plus a 1 MiB `PROT_NONE` guard (`mprotect`).
- `inline void *alloc(size)` bumps by size rounded up to 16 with no capacity check, recording `last`.
- `inline void *grow_top(p, size)` resizes the topmost allocation in place.
- `mark()` / `reset(m)`: reset is one store (two with `last`).
- `T *make<T>()` and `T *make_packed<T>()` are generic methods; `alloc_align` aligns only to `alignof(T)`.
- Debug checks: `assert(top <= end)` and `assert(p == last)` in `grow_top`, compiled out by `-DNDEBUG` in release.
- Cove side requirements: `import c "sys/mman.h"` needs `cflags = ["-D_DEFAULT_SOURCE"]`, because `-std=c2x` hides `MAP_ANONYMOUS`.

**Workloads** (`trees.cove`, `vecs.cove`):

- binary-trees exactly as in Goose's `bintrees.cpp` (stretch tree, long-lived tree, `1 << (max-d+4)` trees per depth), at depth 18;
- one big vector of 400M elements;
- 8M small vectors (0–31 u32 each, xorshift lengths), all live, then summed and freed.

Vector variants:

- `HVec` (realloc doubling, the obvious Cove generic impl);
- `HVec2` (the same, but the slow path is a non-generic `[[gnu::noinline]] (void *, size_t) grow_raw(void *, size_t cap, size_t elem)` that takes values and returns two values, so the vector never escapes);
- `AVec` (at the arena top: `data[len++] = x; a.top = data + len;`, with no check);
- `ABuild` (the top is kept in the vector and committed by `finish`, Goose's cached top).

**Results** (median of 7, gcc -O2; wall includes process start and exit):

| workload | variant | wall s | spread | peak RSS MB | speedup |
|---|---|---|---|---|---|
| binary-trees d=18 | malloc/free | 1.454 | 3% | 33.8 | 1.00 |
| | arena mark/reset | 0.120 | 5% | 18.4 | **12.1** |
| 400M u32 push | HVec (naive) | 1.098 | 9% | 1529 | 1.00 |
| | HVec2 (slow path takes no pointer) | 0.343 | 5% | 1528 | 3.20 |
| | AVec (arena top) | 0.231 | 10% | 1529 | 4.76 |
| | ABuild (cached top) | 0.228 | 50% (one outlier) | 1528 | 4.83 |
| 400M u8 push | HVec (naive) | 0.765 | 1% | 384 | 1.00 |
| | AVec | 0.119 | 3% | 385 | 6.44 |
| | ABuild | 0.119 | 7% | 384 | 6.46 |
| 8M small vectors | HVec (naive) | 1.398 | 2% | 928 | 1.00 |
| | HVec2 | 1.186 | 2% | 928 | 1.18 |
| | arena (each built at the top) | 0.261 | 29% | 705 | **5.35** |

C reference for the big vector (`$X/cvec`, plain C, gcc -O2):

| variant | time |
|---|---|
| realloc doubling with locals in registers | 0.262 s |
| exact `malloc` preallocation | 0.181 s |
| struct in memory with a `noinline` `grow(&v)` | 0.98 s |
| same, with fields cached in locals | 0.317 s |

**Interpretation.**

- **binary-trees:** the 12x is allocation plus teardown, as Goose says: no `free` traversal, no malloc bookkeeping, nodes 16 B instead of 32 B malloc chunks. Of that 12x, 2.4x is gcc's luck (see 5e): gcc recursively inlined `build_a` two levels (8 self-call sites in the binary). clang does not, and gets 0.294 s (5.0x vs malloc). The honest range is 5–12x.
- **Single big vector:** most of the naive vector's cost is not realloc. It is the vector header living in memory: `push` calls an out-of-line `grow(self)`, so `self` escapes and every iteration reloads `data` and `cap` and stores `len`. perf shows 10 cycles per push.
  - This is Goose's "stack tops cached in locals" lesson (§6.10) reproduced in plain C: 0.98 vs 0.32 s.
  - Cove's multiple return values fix it within the language: `HVec2`'s slow path takes and returns values, giving 3.2x.
  - The arena adds a further 1.5x (no capacity check and no copy; realloc of a large block already uses `mremap`, so no copy there either). Against exact preallocation the arena is within 27%.
  - For `u8`, the arena's per-push store to `a.top` costs nothing measurable, since `a.top` is only written, never read, in the loop.
- **Many small vectors:** this is the real allocator win, 5.4x faster and 1.32x less memory: no malloc headers, no capacity slack, no 4→8→16→32 realloc chain, and freeing is one store.
- **Peak RSS** reflects only touched pages (`MAP_NORESERVE`), so a 16 GB reservation costs nothing.

**What Cove cannot enforce, and the cheap checks a debug build can add:**

| hazard | release behaviour | cheap debug check (implemented here) |
|---|---|---|
| overrun of the reservation | SIGSEGV on the `PROT_NONE` guard (verified: exit 139) | `assert(top <= end)` in `alloc`, which fires with file and line (verified) |
| `grow_top` on a non-topmost allocation | silently overwrites the next allocation (verified: printed 16 instead of 7) | `assert(p == last)`, which fires (verified). Costs one store per alloc in release unless `last` is compiled out |
| pushing to an `AVec` after another allocation | overwrites it | assert `data + len == a.top` at each push (debug only) |
| use after `reset` | reads stale data | ASan `ASAN_POISON_MEMORY_REGION` on reset (not implemented) |
| pointers outliving the arena | dangling after `release`/`reset` | none cheap; this is Goose's lifetime inference, which Cove does not have |

### 5c. Relative references (`$X/arena/source/rel.cove`, `links.cove`)

**Code.**

```cove
struct Rel32<T> { int32_t off; }

impl<T> Rel32<T> {
    T *get() { return self.off ? (T *)((char *)self + self.off) : NULL; }
    T *get_nn() { return (T *)((char *)self + self.off); }
    void set(T *p) { self.off = p ? (int32_t)((char *)p - (char *)self) : 0; }
}
```

`Rel16<T>` is the same, but `set` traps when the offset is out of range.

**Codegen** (gcc -O2, the shuffled-list loop):

- `get_nn` is `movslq (%rbx),%rdx; add %rdx,%rbx`: one load and one add, the same latency as a pointer load plus one cycle.
- `get` adds `test` and `cmove`: five instructions.

Cove gives `self` as a pointer, so the `&self` arithmetic is natural; no language friction there.

**Results** (median s; node sizes 16 B for pointers, 8 B for Rel32, 4 B for Rel16):

| structure | ptr8 | rel32 | rel32 no null test | rel16 | memory (RSS) |
|---|---|---|---|---|---|
| shuffled circular list, 64K nodes (1 MB), 20M steps | 0.151 | 0.138 | 0.134 | | same |
| … 256K nodes (4 MB) | 0.278 | 0.239 | 0.244 | | same |
| … 1M nodes (16 MB vs 8 MB), 9 runs | 0.854 (spread 44%) | 0.356 (29%) | 0.329 (28%) | | 22.0 / 14.4 MB |
| … 4M nodes (64 MB vs 32 MB) | 2.25 | 1.79 (31%) | 1.83 | | 82.6 / 50.7 MB |
| sequential list, 16M nodes, 200M steps | 0.315 | 0.315 | | 0.310 | 258 / 130 / 67 MB |
| complete tree depth 22, 10 traversals | 0.142 | 0.132 | | | 194 / 98 MB |
| bintrees depth 18 (arena, see 5e) | 0.120 (gcc lucky) / 0.294 (clang) | 0.308 / 0.323 | | | 18.4 / 12.6 MB |

**Interpretation.**

- **Memory:** halved, or quartered with Rel16, exactly as expected.
- **Time:**
  - When the working set fits in cache, or the walk is sequential (prefetcher-bound), time is unchanged.
  - Where the halving moves the working set under the L3 size (1M nodes: 16 → 8 MB), traversal is 2.4x faster, but the measurement is very noisy on WSL2.
  - At 64 MB, 1.26x.
- **Null test:** removing it gains about 0–8% here. Goose reports 1.10x under MSVC.
- This matches Goose: relative refs cost nothing on build-once structures, and win through memory and cache footprint.

**Cove friction** (`$X/relfriction/main.cove`, all verified):

1. **Copying silently breaks the link.** `N copy = pair[0];` copies the offset, so `copy.next.get()` points into the stack (`0x7ffe…` instead of `0x560c…`). Cove cannot forbid copying a struct. Goose builds such values only at their final address.
2. **A non-lvalue receiver breaks it too.** `by_value().next.get()` copies the receiver into a `(struct T[1]){ x }` temporary (spec 3.4 step 6) and returns a pointer relative to that temporary. That pointer is garbage, with no diagnostic.
3. **const self.** On a `const N *n`, `n.next.get()` passes a `const Rel32 *` as `self`. gcc warns `-Wdiscarded-qualifiers`, which is an error under `-Werror` or the test suite's strict flags. This is the known gap "const self" (spec 9).
4. **Range.** `Rel16` needs a range check on `set`; a 16-bit link cannot close a circular list longer than 32 KiB, which I had to restructure around. Goose emits the u32 check only when the reservation exceeds 4 GB.

**Recommendation.** A safer std alternative to self-relative pointers is **pool-relative handles**: `Idx32<T>`, a `uint32_t` index or byte offset from an arena or pool base passed explicitly (`pool.at(h)`).

- They copy freely and are valid in any receiver.
- They have the same 4-byte size.
- Goose itself prefers this form (`in pool`) for relink-heavy structures, because self-relative links were 1.5x slower on LRU.

Self-relative references are worth offering only with language support for non-copyable or pinned types: an open question for the user.

### 5d. Inline-capacity containers (`$X/arena/source/small.cove`)

**Setup.**

- `Small8<T>` is `{ uint32_t len; uint32_t cap; union { T small[8]; T *heap; }; }` (40 B for `u32`), generic over `T` with the capacity fixed by hand.
  - The fast path of `push` stays inline.
  - `[[gnu::noinline]] spill()` moves the elements to the heap past 8 and doubles from there.
- `Small4<T>` is the same code copied with 4.
- Workload: a graph with 2M vertices and 12M edges added in random source order (Poisson(6) degrees), stored as one list per vertex, then 20 passes summing `neighbour ^ v`.
- Compared against `HVec2<u32>` per vertex (the fast heap vector from 5b) and CSR as the ideal layout.

**Results** (median of 5):

| variant | total wall | build | 20 walks | peak RSS MB | speedup |
|---|---|---|---|---|---|
| heap vector per vertex | 4.135 | 2.217 | 1.553 | 161 | 1.00 |
| Small8 | 1.170 | 0.338 | 0.800 | 106 | **3.53** (RSS 1.52x less) |
| Small4 | 2.353 | 0.507 | 1.598 | 128 | 1.76 |
| CSR (two passes) | 1.065 | 0.767 | 0.297 | 161 (edge-list temporaries at peak) | 3.88 |

**Interpretation.**

- **Inline capacity:** it removes most mallocs and the pointer indirection for the about 85% of lists that fit. Building is 6.6x faster, walking 1.9x.
- **The capacity must suit the data:** with N=4, most lists spill and the walk is no faster than the heap vector. A library cannot pick one N for everyone, which is the argument for integer generic parameters.
- **CSR:** for build-once data it remains far better for walking (5.2x). Goose's graph benchmark moved to CSR for the same reason.
- **`std::string` already does this:** its `String` already has inline capacity (30 bytes inline), so the small-string case is covered.

**Workaround that works today** (`$X/capbytype/main.cove`, verified): carry the capacity in a type argument and read it with `sizeof`:

```cove
struct Cap8 { char n[8]; }
struct Small<T, C> { uint32_t len; uint32_t cap; union { T small[sizeof(C)]; T *heap; }; }
Small<uint32_t, Cap8> b = {};     // sizeof(b) == 40; Small<uint32_t, Cap4> is 24
```

The instance prints as `unsigned int small[sizeof(struct main__Cap8)];` in `cove_types.h`. It is ugly, but it gives one generic implementation for every capacity, with no compiler change. Std could predefine `Cap4`, `Cap8`, `Cap16`, `Cap32` and so on.

**What integer generic parameters would need in Cove** (a sketch of the requirement, not a design; spec 8 says they are deferred):

- **Syntax (spec 8.1, 8.2):** a value parameter in the type-parameter list, for example `struct Small<T, size_t N>` or `<T, const N: size_t>`. Which form is an open question.
  - `Parser::parse_type_params` must accept it.
  - Inside the body, `N` is an integer constant expression of that type, so `T small[N]`, `if (len < N)` and `static_assert(N > 0)` work.
- **Arguments (spec 8.3):** `Small<int, 8>`. After a type name, `<` already always starts type arguments, so an argument that does not start a type name is parsed as a constant expression. A `>` inside it needs parentheses, as in C++ (`parse_type_args`, `close_angle`).
  - The frontend must evaluate the expression to an integer: literals, enumerators, `+ - * / << >>`, casts. It must not evaluate `sizeof` of a C type it cannot lay out, or that must be rejected.
  - Instance identity is by value (`Small<int, 8>` equals `Small<int, 4+4>`), so `TypeTable::instance_tag` keys and `NamePath::type_arg_types` need a value form beside types.
- **Checking (spec 8.4):** bodies are still checked once, with `N` opaque but known to be an integer constant. Array sizes and conditions using `N` are left to the C compiler in each copy.
- **Lowering and mangling (spec 8.5):** the value prints as a decimal in the C name (`small__Small__int__8`, with `m` for a minus sign). It cannot clash with a type's mangled form, because identifiers do not start with a digit. In copies and instances, `Instances::Scope` prints `N` as its value.
- **Generic impls (spec 8.6):** `impl<T, size_t N> Small<T, N>`, and impls on one instance (`impl Small<char, 16>`).
- **Bounds (spec 8.7):** not applicable to values. A "where N > 0" constraint would be a further question.
- **Rough size and risk:** about 500–900 lines in `src/` (parser, constant evaluator, type table keys, instances, mangling), plus spec, docs and tests. Medium-high risk, mainly from parsing ambiguity and constant evaluation.

### 5e. Goose's own bintrees, Goose's C++ baselines, and Cove (`$X/goosebin`, `$X/goosecpp`)

**Building Goose.**

- The build is plain CMake of its own sources (C++20, vendored TinyCC, threads). It uses `FetchContent` only for optional packages when `GOOSE_BUILTIN_LIBS` is set, and its only `execute_process` is a local `git describe`.
- Built with `cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DGOOSE_BUILTIN_LIBS="" -DCMAKE_{C,CXX}_COMPILER=clang{,++}` and `cmake --build build -j10` in the clone. No install or network step.
- `bench/goose/bintrees.goose` with `MAXDEPTH` changed to 18 was compiled as the harness does: `goose -O2 --standalone -o bintrees.c`, then `{clang,gcc} -O2 -DGS_STACK_RESERVE=2147483648ull bintrees.c -lm -pthread`.
- Goose's C++ baselines: `bench/cpp/bintrees.cpp`, `-DVARIANT=0` (new/delete) and `1` (expert: one reused `std::vector<Node>` per tree with u32 indices), `-DBENCH_N=18`, `{clang++,g++} -std=c++20 -O2`.
- All programs print the same checksum (`8388592`, `524287`, and so on).

**Results** (median of 7, wall s and peak RSS):

| program | gcc | clang | RSS MB |
|---|---|---|---|
| Goose generated C (8 B nodes, 4 B relative links, data stack) | **0.168** | 0.186 | 16.0 |
| C++ new/delete (Goose's idiomatic) | 1.479 | 1.444 | 35.9 |
| C++ vector arena with u32 indices (Goose's expert) | 0.277 | 0.335 | 19.3 |
| Cove malloc/free | 1.574 | 1.646 | 33.8 |
| Cove arena, 16 B pointer nodes | 0.120–0.126 | 0.294–0.299 | 18.4 |
| Cove arena, 8 B Rel32 nodes | 0.307 | 0.323 | 12.6 |
| Cove arena, 8 B Rel32 nodes, base case inlined by hand | **0.174** | 0.194 | 12.6 |

**Interpretation.**

- **The memory model, done as a Cove std arena,** reaches Goose's speed: 0.174 vs 0.168 s with gcc, 0.194 vs 0.186 with clang.
- **The remaining gap was codegen, not memory.**
  - Goose's generated `make_g` builds the leaf children inline at each recursive call (base-case inlining, impl §9.6) and keeps the pool top in a local `t13`, storing it back only around calls.
  - Doing the same by hand in Cove (`build_r2`) closed the gap. gcc does it to `build_a` on its own (8 self-call sites), hence 0.12 s, but not to the Rel32 version. clang does it to neither.
- **Peak RSS:** Cove's Rel32 arena uses 12.6 MB vs Goose's 16.0 MB. Goose reserves 2 GB regions with a guard and keeps a count per pool; this is not a like-for-like memory comparison.
- **Confirms Goose's ratios:** Goose beats its expert C++ by 1.65x (gcc) and 1.80x (clang) here, matching its self-reported 1.9–2.0x.

## 6. Side findings (not asked for, worth knowing)

1. **Stale release compiler.** `build/release/cove` in the repo predates generics (built 15:58, while generics merged later), so it rejects `struct Pair<T>`. A `make PROFILE=release` is needed before using it.
2. **Undefined behaviour in a test.** `tests/run/null_safe/main.cove:139-145` assigns `chosen = absent ?? &(Limits){ 5 };` inside a `case` of a `switch`, then reads `chosen.max` after the switch (line 145).
   - The compound literal's lifetime ends with its enclosing block, so this is undefined behaviour in the test program itself.
   - gcc at `-O2` reports `-Wdangling-pointer` and `-Wuninitialized` (`<U8a20>.max is used uninitialized`).
   - The test suite compiles at `-O0`, so it passes. It would fail if a release-mode test run were ever added.
3. **Parsing friction met while writing benchmarks** (reporting, not deciding):
   - An untagged file-scope `enum { N = 4096 }` followed by a function fails to parse, with an error on the next line.
   - A file-scope array of an imported struct (`static Vec3 pos[N];`) is rejected. This is the known pass-1 gap.
   - Under strict C visibility, `main` must `import std::libc::stdint` itself to name `uint32_t`, even though its imports use it. This is by design, but every module ends up importing it.
4. **perf:** the `perf` on PATH does not work on this WSL kernel. `/usr/lib/linux-tools/6.8.0-149-generic/perf` does.

## 7. Requirements and ranked recommendations

Ranked by measured gain over cost.

1. **LTO for release builds.**
   - Gain: 1.84–1.87x on cross-module-call-heavy code, about 1.0x elsewhere.
   - Cost: zero today (document `cflags = ["-O2","-flto"]` plus `ldflags = ["-flto","-O2"]`), or about 20–40 lines for a `lto` key or `--lto` flag. Driver level, low risk.
   - It complements `inline`, which already gives the same speed for hand-picked functions but puts copies in headers (more recompiles).
   - Open question: on by default for `--release`?
2. **`std::mem` Arena** (reserve with `mmap`/`MAP_NORESERVE` plus a guard; `alloc`, `make<T>`, `mark`, `reset`, `grow_top`, `trim` via `MADV_DONTNEED`; `MADV_NOHUGEPAGE` on the first 2 MB; halving retry on reservation failure) **plus an arena vector builder.**
   - Gain: 5–12x on allocation-heavy workloads (binary-trees, many small vectors), 1.3–2.7x less memory, Goose's speed on its flagship benchmark.
   - Cost: about 150–250 lines of Cove and docs. Std only, low risk.
   - Needs a POSIX binding (`sys/mman.h` with `_DEFAULT_SOURCE`) and a Windows path (VirtualAlloc) later.
   - The invariants (topmost-only growth, lifetimes) stay unenforced, with debug asserts as measured.
   - Fits ROADMAP's planned `std::mem` arena.
3. **Std container rules,** applied to `std::string` and future containers.
   - The slow path goes in a separate `[[gnu::noinline]]` function.
   - `self` must not escape in the hot path. Measured 3.2x on push, using Cove's multiple return values for the slow path.
   - Generic functions cannot have return type lists (spec 8.1, "yet"), which forced a non-generic `void *` helper. Lifting that restriction is a language change that would make this pattern natural: an open question.
   - Inline small `memeq`/`memcpy` for `Str` equality and append (Goose: 20% on string building, memcmp a fifth of the time on short keys).
   - Cost: guideline plus local rewrites. Std only.
4. **Inline-capacity `SmallVec`** in std.
   - Gain: 3.5x and 1.5x memory on many small lists, but only with a suitable N.
   - Cost: about 100 lines of Cove using the `sizeof(C)` type-carried capacity workaround (std only), or wait for integer generic parameters (item 6).
5. **Pool-relative 32-bit handles** (`Idx32<T>` into an arena or pool) **and slot pools** with freelists.
   - Gain: half the memory for pointer-heavy structures, equal or better speed (1.0–2.4x, cache-dependent).
   - Cost: about 100 lines, std only.
   - Self-relative `Rel32<T>` is not recommended for std without language support, because copying and non-lvalue receivers silently corrupt it.
6. **Integer generic parameters.** This enables SmallVec, fixed arrays and inline strings generically. Language change touching spec 8.1–8.6 (explicitly deferred), about 500–900 lines, medium-high risk. Not urgent given the workaround.
7. **Unity build mode.** No gain over LTO measured, about 6x slower full builds, and a macro-leak fix needed. Driver, about 60–100 lines. Not recommended unless LTO proves unavailable for some toolchain.
8. **Backend base-case inlining of recursive calls.** 1.8x on bintrees, but it contradicts the recorded decision "Cove inlines nothing itself" (it leaves inlining to the C compiler). Document it in a performance guide instead.
9. **Not recommended.** These are compiler-level work that C compilers already do, or they conflict with C compatibility:
   - packed-by-default structs (break the C ABI; Goose measured no difference from dropping pack on gap-free layouts);
   - lifetime inference;
   - `&&`/`||` goto chains;
   - unsigned rewrites;
   - strip-mining;
   - FP contraction pragmas (gcc's `-std=c2x` already disables contraction);
   - `restrict` on big aggregates.

   Later candidates:
   - splitting `Str` parameters into members on Win64/AArch64 (backend, only if Cove targets them);
   - libdivide-style `Divider` (std);
   - `simd` multiversioning via `target()` (attribute pass-through).

## 8. Open questions for the user

1. Should `--release` default to LTO, and which flavour (`-flto=auto` for gcc, `-flto=thin` for clang)? Or should it be only documented or opt-in?
2. Is a unity mode wanted at all, given LTO? If so, should macro hygiene be `#undef` after each module, or rejecting module macros in unity builds?
3. `std::mem` design questions:
   - POSIX-only first?
   - Should the release build keep the `last` field (one store per alloc) for `grow_top`'s check, or only in debug?
   - Should allocation be 16-byte aligned (malloc-like) by default, with `make_packed` for dense nodes?
   - Should the arena vector own its arena pointer, or be a builder that is committed explicitly (`ABuild`)?
4. Should spec 8.1's "a generic function cannot have a return type list yet" be lifted? Measured, it is what keeps a generic container's `self` from escaping in its slow path.
5. Self-relative references: worth language support (non-copyable or pinned structs, so a value can be built only in place), or only pool-relative handles in std?
6. Integer generic parameters: keep deferred and accept the `sizeof(C)` workaround in std, or plan them? If planned, which syntax (`<T, size_t N>` vs `<T, const N: size_t>`)?
7. `const self` (spec 9) blocks `get()` on `const` receivers for any handle type. Should it be prioritised?
8. The `null_safe` test's compound literal lifetime (§6.2) needs a decision: is the test wrong, or should the lowering keep the literal alive?

## 9. Files

- Report: this file.
- Harness: `scratchpad/tools/bench.py`; unity sweep: `scratchpad/tools/unity_sweep.sh`.
- Fresh Cove compiler: `scratchpad/covesrc/build/release/cove`.
- Experiment directories:

| path | contents |
|---|---|
| `$X/xmod`, `$X/xmod_inline`, `$X/build_xmod.sh`, `$X/xmod_results.txt` | 5a |
| `$X/clash`, `$X/unity_sweep`, `$X/buildtime` | 5a unity probes |
| `$X/arena` (gcc), `$X/arena_clang` | 5b–5e: modules `arena`, `trees`, `vecs`, `rel`, `links`, `small`, `misuse`; result files `res_*.txt` |
| `$X/cvec` | C references |
| `$X/relfriction`, `$X/capbytype` | 5c and 5d probes |
| `$X/goosebin`, `$X/goosecpp`, `$X/res_bintrees.txt`, `$X/res_goose_bintrees.txt` | 5e |
