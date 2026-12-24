# Limits

- zlib-ng and `ryu` are not available offline; `zlib-rs`, the Rust port of zlib-ng, and `zmij`, the Rust port of the
  algorithm `fmt::format_double` ports, stand in for them. Rust's `Display` writes no exponent for doubles, so `Debug`
  stands in for it there.
- The `x86-64-v3` set runs only on x86-64.
- Zig's contenders are its standard library's alone; no Zig package is fetched.
- Boost is not installed, so `boost::circular_buffer` is not compared.
- `List`'s `extend` by 8 ints took 0.91 to 1.10 times the time of Rust's `Vec` (`Ratio` 0.91 to 1.1) in the release
  profile, at `-O3` and on clang 22, in both flag sets. It was level in the release profile at default flags (1.01)
  and ahead at `-O3` with `x86-64-v3` (1.1), but behind in the other four runs (0.91 to 0.927) and against Rust on
  LLVM 20 (0.821 and 0.916). It was level with or ahead of Zig's `ArrayList` in all six runs (0.993 to 1.09). Both
  loops moved between runs: std's took 1,022.32 to 1,148.71 ns across the eight runs, and `Vec`'s 1,036.91 to
  1,126.32 in Rust 1.97.1's six (920.52 and 1,051.72 in the `Rust LLVM 20` runs).
- Each `extend` loop is a compare, a `memcpy` call and an add, and runs at one of two levels by where its branches fall.
  In a build of the benchmark's loops alone, std's took 1,123 to 1,146 ns in seven code placements. `Vec`'s, the same
  code each time, took 1,027 to 1,143. std's test of an empty slice took a branch of its own, so its loop stayed at the
  higher level. Since that test became part of the room compare, std's took 1,032 to 1,060 ns in three of six placements
  and 1,129 to 1,134 in the others. In the run of 2026-12-24, std's read 1,022.32 ns once, at `-O3` with `x86-64-v3`,
  and 1,098.77 to 1,148.71 in its other seven runs. Calling `memcpy` through the GOT, as Rust does, changed nothing
  (1,127 against 1,123 ns).
- `Arena::make` read 0.69 to 0.73 ns in the `std` column's run at default flags and 0.61 to 0.64 in every other run,
  the same build included. So that column's 0.874 against bumpalo compares a high reading; the other runs give 0.976
  to 1.03.
- `Deque`'s 100,000 pushes at the back take one of two levels from one run to the next, about 31 or 41 µs (31,205.20
  to 32,472.25 ns, or 40,479.30 to 42,295.47), while the contenders' figures move less. The `std` column's runs read
  the lower level in both flag sets, and the `-O3` run at default flags and the clang 22 run with `x86-64-v3` the
  higher. So std's lead there reads 1.44 to 2.88 in the `std` column and 1.09 to 2.15 in those two runs. In this run
  each build read one level, but in the page's previous run, of 2026-12-09, the `std` column read the higher level at
  default flags, so which build reads which level changes from run to run.
- `BitSet`'s walk of a half-full set took one of two levels with `x86-64-v3`, about 290 or 220 µs: 286,299.45 to
  296,570.36 ns in the `std` and clang 22 runs, and 217,389.08 to 223,460.98 in the `-O3` and `Rust LLVM 20` runs, the
  same `-O2` build at both. Rust's `bit-set` and Zig's `DynamicBitSet` read 211,611.06 to 249,767.39. So the `std`
  column's 0.751 and 0.759 compare std's higher level; at the lower level the ratios are 0.968 to 1.11. At default
  flags std and both contenders read 271 to 305 µs in every run, Rust's at 0.96 to 0.988 of std's time and Zig's at
  0.958 to 1.07. Every language's loop keeps each pass's sum.
- The `SegmentedList` push of 1M `uint32_t` and walk rows take one of two levels from one benchmark process to the next:
  about 0.2 or 0.4 ms per push loop for `SegmentedList`, and 0.2, 0.25 or 0.4 for `List`, while `Vec`'s read 0.40 to
  0.42 ms in every run; and 70 or 103 µs per walk at default flags for all three. So a ratio of 0.50 to 0.68, or 1.49
  to 2.07, against `List` or `Vec` there compares two processes' levels, not two containers. At the same level the
  walks are level (0.965 to 1.01), and so are the pushes (0.992 to 1.05). Where `List`'s pushes read 0.25 ms and
  `SegmentedList`'s 0.2, `List` took 1.19 to 1.21 times as long. The cause, the heap's state or the pages the elements
  land on, is not measured. In the `x86-64-v3` set, clang 20's `at` took 1.70 to 1.78 ns in the rows against
  `std::deque`, where it took 1.39 to 1.49 at default flags, and `std::deque` took 0.928 to 1 of its time; compiled by
  clang 22 it took 1.29 ns, 1.2 times as fast as `std::deque`. The loop is scalar in both sets.
- `OrderedMap`'s put of 1M `uint64_t` keys took 209 to 234 ms in the pairs with `std::map` and Zig's `Treap` and 100 to
  118 ms in the pairs with the two B-trees, whose loops free far fewer, larger blocks; the cause, perhaps the heap's
  state after a million small frees, is not measured, and if it is that, the ratios against `std::map` and `Treap`
  there understate std's lead.
- `OrderedMap`'s get of an identifier took 0.99 to 1.07 times the time of Rust's `BTreeMap` (`Ratio` 0.937 to 1.01).
  It was level within the spread in four of its six pairs, and behind it beyond the spreads in the release profile at
  default flags and in clang 22's run with `x86-64-v3`, so it is not clearly at parity. Plan `generic-ord-compare`
  took one `memcmp` per node visited off it, stopping each node's search at an equal key with one three-way `compare`;
  what remains of the gap is not measured apart.
- The table's `os::run` rows were measured before `spawn` stopped checking a program named with a `/`. They show
  `os::run` of `/bin/true` at 1.01 to 1.03 times the time of Rust's `Command::status` (`Ratio` 0.970 to 0.991), level
  within the spread in three of its eight pairs. The check, a `stat` and an `access`, took about 4 to 8 µs of the 470.
  `spawn` now passes such a name to `posix_spawn` unchecked, as Rust does. A run of the `os::run` rows alone after
  that change read `Ratio` 0.983 to 1.01 against `Command::status`, level within the spread in all eight pairs. std's
  child still closes every descriptor from 3 up, which adds at most about 2 µs; Rust's child resets `SIGPIPE`
  instead, which takes about as long ([Processes](../rationale/processes.md)).
- `Rng::fill` of 32 KiB took 2,491.14 ns against 2,403.65 for Rust's `fill_bytes` of the same generator at default
  flags (`Ratio` 0.965, beyond both spreads; 0.983 at `-O3`, 0.967 on clang 22 and 0.971 against Rust on LLVM 20).
  The run of 2026-12-23, before the loop below changed, read 2,669.39 against 2,417.94 (0.906). With `x86-64-v3` std
  leads in the release profile and at `-O3` (1.1). It leads Zig's `fill` in every run at default flags (1.1 to 1.11)
  and in the release profile with `x86-64-v3` (1.09); Zig's loop itself took 2,420.97 to 2,793.20 ns across the
  `x86-64-v3` runs.
- At default flags std's `fill` loop counted the length down beside its pointer, one operation more per two words
  than Rust's. It now runs to an end pointer, the same instructions as Rust's, and took 2,500 to 2,613 ns in five code
  placements against 2,617 to 2,684 before, Rust's 2,414 to 2,506. What remains is placement: the processor's integer
  schedulers fill in some placements of the same code and not in others, and a loop left rolled took 2,425 ns in one
  and 2,856 in another.
- Compiled by clang 22 with `x86-64-v3`, `Rng`'s `fraction` and `fill` take 38 to 43% longer than compiled by clang 20
  (3,591.01 against 2,596.87 ns for `fill`), and `bits` 28 to 39% longer than clang 20's `-O3` build: clang 22 carries
  the generator's state in vector registers between the steps. In the run of 2026-12-24 clang 20's `-O2` build read
  `bits` at 2,784.97 to 2,841.04 ns with `x86-64-v3`, against 2,396.95 to 2,537.03 at `-O3` and 2,409.50 to 2,434.01 at
  default flags. So the `std` column's 0.858 against Zig's `DefaultPrng` there compares that higher reading. At default
  flags the two compilers' code is level. Cove builds with clang 20.
- The machine is WSL2 on Windows, whose timer and scheduling add noise; the spread shows how much.
- The figures are of one machine and one commit, which the header names; a later commit may differ.
- A math work makes 1,024 independent calls a pass, so the compiler may compute several calls of a contender's scalar
  code at once, which a program that calls once per frame does not get. In both flag sets it does so for cglm's look-at
  and 3×3 inverse, glm's 4×4 determinant and `Mat3d` inverse, and glam's look-at in `double` and `Quatd` product. With
  `x86-64-v3` it also does so for glm's `Vec3` and `Vec3d` normalize. std's functions are vector code within one call,
  so they cannot be combined across calls. std's remaining rows below 1 are mostly of this kind. The lowest is glam's
  `Vec3d` normalize at default flags, at `Ratio` 0.374. A program that has its inputs in arrays can call std's
  [whole-array functions](../std/math.md#whole-arrays), which compute several items at once; their rows follow.
- In the run of 2026-12-24 the compiler also computes several of glam's `Vec3d` normalize calls at once. The `Vec3d`
  normalize and normalize_fast rows both time it: two at default flags in Rust 1.97.1's build, none in Rust 1.89's, and
  four with `x86-64-v3` in both.
- `Vec3d` normalize at the default flags takes about 1.35 times glm's time for another reason: std divides each of the
  three lanes, two SSE2 divisions, where glm divides once and multiplies, with a larger rounding error. Against glam,
  which also divides once and computes two calls at once there, it takes 2.7 times.
- Since commit 381b8139 of 2026-12-20, the Rust loops run each pass through a closure that takes the inputs by
  reference. LLVM therefore moves the arrays' addresses and the count out of the loop, as C's alias rules already let
  clang do for the C++ loops. It then computes two of glam's calls at once at default flags, and four with `x86-64-v3`,
  for `Mat4d` inverse, inverse affine and determinant and `Mat3d` inverse, in both Rust builds. The run of 2026-12-20
  predates that change, which is why std led glam there in it and trails in the run of 2026-12-24. With the loop put
  back to one call per item, on the same machine and code as the run of 2026-12-24, std's code for one call leads glam's
  at default flags:
    - `Mat4d` inverse: `Ratio` 1.33 to 1.37, against 0.865 to 0.907 with the calls combined.
    - `Mat4d` inverse affine: 1.05, against 0.724 to 0.749.
    - `Mat4d` determinant: 1.45 to 1.50, against 0.876 to 0.938.
    - `Mat3d` inverse: 1.17 to 1.18, against 0.768 to 0.792.
    - `Vec3d` normalize: 0.75 to 0.76, against 0.374, still behind for its three divisions (above).
- The same change moved the two loads of glam's `Mat4` transpose out of the loop without combining calls: with one
  load each per item it took 1,077 ns, `Ratio` 1.25, and now 874 ns, level with std's (0.968 to 0.994).
- In the default table, std's whole-array functions lead every contender, but std runs AVX2 there and the contenders
  SSE2. The default-no-runtime-simd table, from the run of 2026-12-20, compares SSE2 with SSE2. There these rows are
  behind:
    - `Vec3d normalize_all`, at `Ratio` 0.56 to 0.60: the same three divisions as `normalize`'s. `normalize_all_fast`
      divides once, as the contenders do, and is level with them.
    - `Mat4d transform_points`, down to 0.86, and `Mat3d transform_all`, down to 0.86: an SSE2 register holds two
      doubles, so a `Vec3d` takes two and leaves one lane unused.
    - `Mat4d affine_all`, down to 0.83 against glm's scalar code.
    - `Mat4 transform_matrices`, `Mat4 transform_points`, `Mat3 transform_all`, `Mat4 transform_all` and
      `Vec3d length_all` are level, at 0.95 to 1.04 against the fastest contender.
- With `x86-64-v3`, `Vec3d normalize_all` is behind, at 0.83 to 0.88, again for its three divisions. `Vec3d length_all`
  and `Mat4d transform_matrices` are level with the fastest contender, at 0.97 to 1.05. `Vec3 length_all` reads 0.89 to
  0.96 against cglm, behind beyond the spreads in the release profile, and 0.93 to 1.02 against glm and glam.
- The whole-array works have 1,024 items, which fit the processor's caches. Over millions of items, memory decides and
  the gain goes. There `Vec3f`'s 16 bytes also cost more than the 12 of the contenders' packed vectors. The contenders
  in turn write to a separate array here. In place, clang does not combine their calls.
- glibc picks an FMA form of `sinf`, `cosf`, `sincosf`, `sin` and `cos` at run time on a processor that has FMA, so glam
  and cglm, which call them, get FMA in the default-flag build. std's sine kernels now pick an AVX2 and FMA copy too. So
  at default flags `Mat4f::rotation` leads glam's by 1.27 and cglm's by 1.52, against 1.05 and 1.26 in the run of
  2026-12-20. `Mat4d::rotation` stays in SSE2 at the default flags, where a call of the copy cost it about 11 %. It
  leads glam's by 1.03 to 1.06 there.
