# Results

- Measured 2026-12-10 at commit 4794612f on AMD Ryzen 9 7900 12-Core Processor, Linux 6.18.58.1-microsoft-standard-WSL2.
- The `fs::read_file`, `fs::Dir` and `os::run` rows come from later runs of their own, on 2026-12-15, with the same
  machine and tools.
- The `path::normalize` rows come from a later run of their own, on 2026-12-16, with the same machine and tools.
- The math rows, `Mat4 product` to `Vec4d sincos_fast`, come from a later run of their own, on 2026-12-24 at commit
  86020546, with the same machine and tools: cglm 0.9.6 (C headers compiled with Cove's flags), glm 1.0.1 in its
  default configuration and, as glm SIMD, with GLM_FORCE_INTRINSICS and GLM_FORCE_DEFAULT_ALIGNED_GENTYPES, both with
  NDEBUG, DirectXMath oct2024 (vendored headers, with NDEBUG) and the crate glam 0.34.3. In the default table std's
  sine and cosine run their AVX2 and FMA copy, which they find the processor has.
- The whole-array rows, `Vec3 normalize_all` to `Mat4d affine_all`, come from the same run in the default and
  x86-64-v3 tables. In the default table std runs AVX2 there, which it finds the processor has, and the contenders run
  SSE2, the instructions they were compiled for. The x86-64-v3 table gives both sides AVX2 and FMA. The last table,
  default-no-runtime-simd, has the same rows built with `-DCOVE_STD_NO_RUNTIME_SIMD`, where both sides run SSE2; it
  comes from an earlier run of its own, on 2026-12-20, with the same machine, tools and libraries.
- The `Rng::` rows come from a later run of their own, on 2026-12-24 at commit 86020546, with the same machine and
  tools, and the crates rand 0.10.2 and rand_core 0.10.1.
- The collection rows come from a later run of their own, on 2026-12-30 at commit d527b7296, with the same machine and
  tools: the rows of `BitSet`, `Deque`, the heap, `List`, `Map`, `OrderedMap`, `SegmentedList` and the sorts. Each
  benchmark ran in three passes, in a process of its own, and each figure and ratio is from the pass with the middle
  ratio. The ratios of the three passes lay within 10% of each other in 783 of 868 cases. The other 85 are in the
  `Map` gets and put, the `OrderedMap` works on 1M keys, `deque push_back`, `Heap hold 1000 pairs` and `SegmentedList
  push 1M 32-byte`.
- The rows of the unchecked methods, `BitSet insert_unchecked`, `BitSet contains_unchecked` and `deque reads
  at_unchecked`, come from another run of three passes, on 2026-12-30, treated the same way. The checked rows, timed
  again beside them, read as in the table.
- The `spawn and join` rows come from a later run of their own, on 2026-12-23, with the same machine and tools, and
  the `Mutex` rows from another, on 2026-12-23, with the futex mutex of `plans/implemented/thread-futex.md`.
- The `DateTime::format` and `DateTime::parse` rows come from a later run of their own, on 2026-12-23, with the same
  machine and tools, and the crate jiff 0.2.37 over jiff-core 0.1.1.
- The `to_hex` to `from_url` rows come from a later run of their own, on 2026-12-31 at commit 40032dfb8, with the same
  machine and tools, and the crates base64 0.22.1, hex 0.4.3 and percent-encoding 2.3.2. Each benchmark ran in three
  passes, and each figure and ratio is from the pass with the middle ratio. The ratios of the three passes lay within
  10% of each other but for `to_hex` with x86-64-v3 and two rows of `from_base64` against simdutf.
- The `toml` rows come from another run of three passes, on 2026-12-31 at commit 715145f24, treated the same way, with
  the same machine and tools: tomlc17 at 93f6a3ee (compiled by clang at -O2 with the run's flags) and the crate toml
  1.1.5. The ratios of the three passes lay more than 10% apart in 13 cases.
- The `ini` rows come from another run of three passes, on 2027-01-01 at commit b3c1502fa, treated the same way, with
  the same machine and tools: inih at 611ab51f (compiled by clang at -O2 with the run's flags). The ratios of the three
  passes lay within 10% of each other.
- The `csv`, `json`, `protobuf` and `xml` rows come from another run of three passes, on 2027-01-01 at commit 8624e2475,
  treated the same way, with the same machine and tools: yyjson 0.13.0 and pugixml 1.15 (both compiled by clang at -O2
  with the run's flags), zsv at ad23296a and upb of protobuf 37.1 (both compiled by clang at -O3 with the run's flags),
  expat 2.6.1 (Ubuntu's library), protozero 1.8.2 (headers) and the crates csv 1.4.0, prost 0.14.6, quick-xml 0.41.0 and
  serde_json 1.0.151. The ratios of the three passes lay within 10% of each other in 657 of 712 cases. Most of the other
  55 are in the `protobuf` works, one pass of the three far from the other two. `protobuf decode by tables, items` and
  `protobuf encode by tables, items` run at two speeds in the release profile, and at the faster one at `-O3`.
- `parse_double` was timed again on 2026-12-31. In a program that calls it once it takes the time in the table. The
  whole benchmark now also reads JSON, which calls it from a second place, so clang no longer copies it into its caller
  there, and it takes 10% longer.
- Cove: release profile (-O2, LTO, no asserts), and again compiled and linked at -O3 (the std -O3 columns), Ubuntu clang
  version 20.1.2 (0ubuntu1~24.04.3); and compiled by Ubuntu clang version 22.1.8
  (++20260714014902+ca7933e47d3a-1~exp1~20260714135019.80) (the std clang 22 columns). C++: Ubuntu clang version 20.1.2
  (0ubuntu1~24.04.3), -std=c++20 -O2, libstdc++ 13. Rust: rustc 1.97.1 (LLVM 22.1.6), and rustc 1.89.0 (LLVM 20.1.7) for
  the Rust LLVM 20 columns; opt-level 3, fat LTO, one codegen unit. Zig: zig 0.17.1 (LLVM 22.1.8), ReleaseFast (LLVM's
  -O3 pipeline, no safety checks), its standard library compiled from source with the loops, std.heap.c_allocator.
- Libraries: glibc 2.39, zlib 1.3, libdeflate 1.19, simdutf 9.5.1, Abseil 20220623, {fmt} 9.1.0 (header-only),
  rapidhash.h at 1ae7842f; crates bit-set 0.8.0, bit-vec 0.8.0, bumpalo 3.20.4, crc32fast 1.5.2, foldhash 0.2.0, itoa
  1.0.18, memchr 2.8.3, zlib-rs 0.6.8, zmij 1.0.23.
- default: no target flags, -mcpu=baseline for Zig. x86-64-v3: -march=x86-64-v3 -mpclmul (Cove, C++), -C
  target-cpu=x86-64-v3 -C target-feature=+pclmulqdq (Rust), -mcpu=x86_64_v3+pclmul (Zig).
- Each figure: ns per operation, std::bench's median of 21 samples ± half the interquartile range. std is measured anew
  in each pair, its samples interleaved with the contender's. Ratio: the contender's time ÷ std's; above 1, std is
  faster.

default

| Work | Contender | std | std -O3 | std clang 22 | Contender | Rust LLVM 20 | Ratio | Ratio -O3 | Ratio clang 22 | Ratio Rust LLVM 20 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Arena make, 16-byte node | bump allocator (C) | 0.70 ±2.3% | 0.62 ±0.9% | 0.62 ±1.5% | 0.82 ±1.8% | – | 1.16 | 1.36 | 1.32 | – |
| Arena make, 16-byte node | pmr::monotonic_buffer_resource (C++) | 0.70 ±3.7% | 0.63 ±3.1% | 0.62 ±0.9% | 2.28 ±2.0% | – | 3.25 | 3.64 | 3.61 | – |
| Arena make, 16-byte node | bumpalo Bump::alloc (Rust) | 0.73 ±4.1% | 0.64 ±4.3% | 0.61 ±2.6% | 0.63 ±2.6% | 0.63 ±2.8% | 0.874 | 0.976 | 1.02 | 1.02 |
| Arena make, 16-byte node | FixedBufferAllocator (Zig) | 0.69 ±2.0% | 0.62 ±3.8% | 0.62 ±2.1% | 1.30 ±2.0% | – | 1.87 | 2.11 | 2.08 | – |
| Arena copy_str, identifier | bump allocator and memcpy (C) | 1.68 ±2.7% | 1.50 ±1.8% | 1.54 ±2.8% | 2.92 ±2.5% | – | 1.73 | 1.94 | 1.92 | – |
| Arena copy_str, identifier | monotonic_buffer_resource, memcpy (C++) | 1.68 ±1.8% | 1.50 ±2.4% | 1.59 ±2.6% | 4.52 ±1.6% | – | 2.69 | 3.16 | 3.02 | – |
| Arena copy_str, identifier | bumpalo alloc_str (Rust) | 1.65 ±2.1% | 1.50 ±4.0% | 1.53 ±1.7% | 2.52 ±2.7% | 2.77 ±2.5% | 1.53 | 1.71 | 1.66 | 1.92 |
| Arena copy_str, identifier | FixedBufferAllocator dupe (Zig) | 1.65 ±1.5% | 1.52 ±2.7% | 1.55 ±3.3% | 3.69 ±1.2% | – | 2.23 | 2.72 | 2.65 | – |
| BitSet insert 1M random | std::bitset (C++) | 567734.00 ±0.9% | 581067.34 ±1.0% | 584413.00 ±1.3% | 492027.19 ±0.4% | – | 0.867 | 0.863 | 0.856 | – |
| BitSet insert 1M random | bit-set (Rust) | 572569.72 ±0.5% | 579588.81 ±1.4% | 577692.75 ±0.7% | 514123.34 ±0.5% | 518561.12 ±1.0% | 0.898 | 0.895 | 0.907 | 0.904 |
| BitSet insert 1M random | DynamicBitSet (Zig) | 568469.34 ±0.9% | 579802.41 ±1.2% | 589055.31 ±2.4% | 535149.50 ±0.5% | – | 0.941 | 0.941 | 0.955 | – |
| BitSet insert_unchecked 1M random | std::bitset (C++) | 491742.53 ±0.5% | 493825.72 ±1.4% | 487633.56 ±0.4% | 504801.00 ±1.5% | – | 1.03 | 1.02 | 1.03 | – |
| BitSet insert_unchecked 1M random | bit-set (Rust) | 492150.66 ±1.7% | 493048.34 ±1.3% | 487743.50 ±0.3% | 522696.34 ±0.6% | 524879.09 ±1.1% | 1.06 | 1.07 | 1.06 | 1.07 |
| BitSet insert_unchecked 1M random | DynamicBitSet (Zig) | 495748.41 ±1.2% | 489938.09 ±1.0% | 489083.22 ±0.3% | 558394.16 ±1.4% | – | 1.13 | 1.12 | 1.12 | – |
| BitSet contains 1M random | std::bitset (C++) | 408893.03 ±0.5% | 423020.91 ±1.1% | 393000.94 ±0.4% | 341428.06 ±0.8% | – | 0.835 | 0.812 | 0.841 | – |
| BitSet contains 1M random | bit-set (Rust) | 407597.88 ±1.3% | 423282.16 ±1.2% | 395277.59 ±2.1% | 513136.84 ±1.0% | 513350.12 ±0.6% | 1.26 | 1.22 | 1.25 | 1.26 |
| BitSet contains 1M random | DynamicBitSet (Zig) | 428356.56 ±2.0% | 425907.50 ±2.1% | 410595.88 ±1.0% | 357965.53 ±2.0% | – | 0.836 | 0.805 | 0.843 | – |
| BitSet contains_unchecked 1M random | std::bitset (C++) | 349052.62 ±2.2% | 343549.28 ±0.3% | 345846.69 ±1.6% | 347177.69 ±3.3% | – | 0.995 | 1 | 0.997 | – |
| BitSet contains_unchecked 1M random | bit-set (Rust) | 346344.75 ±1.9% | 344273.22 ±0.8% | 354747.78 ±0.4% | 519485.56 ±0.9% | 521920.22 ±1.4% | 1.5 | 1.51 | 1.51 | 1.51 |
| BitSet contains_unchecked 1M random | DynamicBitSet (Zig) | 357231.69 ±1.8% | 346101.75 ±1.9% | 347124.47 ±1.4% | 356949.62 ±0.6% | – | 0.999 | 1 | 0.998 | – |
| BitSet union 1M bits | std::bitset (C++) | 1948.62 ±0.8% | 1965.28 ±1.3% | 1973.41 ±0.9% | 2408.65 ±1.3% | – | 1.24 | 1.23 | 1.24 | – |
| BitSet union 1M bits | bit-set (Rust) | 1945.61 ±0.7% | 1983.53 ±1.6% | 1904.96 ±1.6% | 6231.49 ±2.1% | 9292.80 ±0.2% | 3.2 | 3.23 | 3.21 | 4.77 |
| BitSet union 1M bits | DynamicBitSet (Zig) | 1945.45 ±0.9% | 1977.25 ±0.6% | 1954.09 ±0.4% | 3403.36 ±0.9% | – | 1.75 | 1.75 | 1.75 | – |
| BitSet count 1M bits | std::bitset (C++) | 832.19 ±0.6% | 840.54 ±3.0% | 837.62 ±0.7% | 5705.99 ±0.8% | – | 6.86 | 6.89 | 6.82 | – |
| BitSet count 1M bits | bit-set (Rust) | 834.69 ±1.6% | 841.03 ±2.3% | 832.71 ±0.5% | 5705.12 ±1.2% | 5709.19 ±2.4% | 6.83 | 6.86 | 6.85 | 6.86 |
| BitSet count 1M bits | DynamicBitSet (Zig) | 827.98 ±0.8% | 831.83 ±2.2% | 817.37 ±1.5% | 14923.02 ±0.4% | – | 18 | 18 | 18 | – |
| BitSet walk 1% of 1M | std::bitset (C++) | 13166.98 ±1.9% | 12402.35 ±1.7% | 13342.91 ±2.1% | 22559.12 ±1.7% | – | 1.71 | 1.79 | 1.73 | – |
| BitSet walk 1% of 1M | bit-set (Rust) | 13108.06 ±1.7% | 12376.15 ±1.7% | 12854.13 ±1.4% | 11934.56 ±2.3% | 11392.04 ±2.6% | 0.91 | 0.934 | 0.907 | 1.03 |
| BitSet walk 1% of 1M | DynamicBitSet (Zig) | 13299.20 ±2.4% | 12444.26 ±1.8% | 13097.68 ±2.2% | 11864.74 ±3.8% | – | 0.892 | 1.04 | 0.889 | – |
| BitSet walk 50% of 1M | std::bitset (C++) | 270658.23 ±1.3% | 313919.56 ±0.6% | 273269.66 ±1.6% | 1123961.94 ±1.3% | – | 4.15 | 3.57 | 4.2 | – |
| BitSet walk 50% of 1M | bit-set (Rust) | 270322.86 ±0.7% | 316418.03 ±1.8% | 275137.19 ±2.2% | 256213.70 ±1.0% | 309962.78 ±2.0% | 0.948 | 0.83 | 0.935 | 1.17 |
| BitSet walk 50% of 1M | DynamicBitSet (Zig) | 270752.44 ±2.1% | 316645.72 ±1.5% | 274061.78 ±1.5% | 252591.34 ±2.0% | – | 0.933 | 0.822 | 0.932 | – |
| Builder append, line | absl::StrAppend (C++) | 11.69 ±1.7% | 11.66 ±2.4% | 11.50 ±6.1% | 29.02 ±2.5% | – | 2.48 | 2.59 | 2.8 | – |
| Builder append, line | std::string += (C++) | 11.67 ±2.4% | 11.75 ±2.6% | 11.31 ±4.1% | 19.03 ±1.5% | – | 1.63 | 1.88 | 1.92 | – |
| Builder append, line | push_str with itoa (Rust) | 11.54 ±2.8% | 11.57 ±2.4% | 11.20 ±1.3% | 13.52 ±2.2% | 13.40 ±3.3% | 1.17 | 1.1 | 1.14 | 1.13 |
| Builder append, line | reserved appendSlice (Zig) | 11.62 ±3.1% | 11.59 ±1.6% | 11.40 ±11.7% | 15.42 ±2.1% | – | 1.33 | 1.28 | 1.29 | – |
| Builder printf, line | snprintf (C) | 29.94 ±1.7% | 32.01 ±5.8% | 30.48 ±1.9% | 60.35 ±1.2% | – | 2.02 | 1.94 | 2.05 | – |
| Builder printf, line | fmt::format_to (C++) | 30.12 ±1.6% | 32.51 ±3.9% | 29.89 ±2.0% | 68.67 ±1.7% | – | 2.28 | 2.11 | 2.34 | – |
| Builder printf, line | write! (Rust) | 29.83 ±2.1% | 30.30 ±5.2% | 31.17 ±2.1% | 44.22 ±1.6% | 40.53 ±3.5% | 1.48 | 1.29 | 1.29 | 1.23 |
| Builder printf, line | ArrayList.print (Zig) | 29.84 ±1.1% | 30.30 ±5.0% | 30.29 ±1.3% | 18.53 ±2.0% | – | 0.621 | 0.618 | 0.632 | – |
| Builder over char[256], line | fresh memory_buffer (C++) | 11.99 ±1.9% | 11.92 ±1.2% | 11.75 ±2.5% | 69.03 ±1.3% | – | 5.76 | 5.84 | 5.93 | – |
| Builder over char[256], line | fresh String (Rust) | 12.27 ±2.0% | 12.13 ±1.9% | 11.74 ±1.7% | 75.62 ±2.1% | 77.22 ±1.6% | 6.16 | 6.31 | 6.44 | 6.36 |
| Builder over char[256], line | ArrayList over [256]u8 (Zig) | 12.06 ±1.9% | 11.91 ±1.4% | 11.85 ±2.2% | 15.16 ±2.2% | – | 1.26 | 1.18 | 1.2 | – |
| Builder append, 1000 lines | absl::StrAppend (C++) | 12584.63 ±1.5% | 11848.02 ±1.2% | 12935.13 ±2.0% | 52218.21 ±1.4% | – | 4.15 | 4.45 | 4.19 | – |
| Builder append, 1000 lines | std::string += (C++) | 12461.03 ±0.6% | 11858.13 ±1.5% | 13269.93 ±2.6% | 29207.46 ±1.5% | – | 2.34 | 2.66 | 2.35 | – |
| Builder append, 1000 lines | push_str with itoa (Rust) | 12529.80 ±1.7% | 11899.97 ±2.1% | 13009.86 ±1.7% | 13754.21 ±0.9% | 15283.54 ±0.8% | 1.1 | 1.32 | 1.06 | 1.18 |
| Builder append, 1000 lines | reserved appendSlice (Zig) | 12572.29 ±1.5% | 11992.74 ±1.5% | 12992.91 ±1.5% | 14502.36 ±1.1% | – | 1.15 | 1.36 | 1.17 | – |
| Builder printf, 1000 lines | fmt::format_to (C++) | 34006.07 ±1.6% | 35982.02 ±1.3% | 34612.79 ±4.6% | 88153.93 ±3.0% | – | 2.59 | 2.41 | 2.52 | – |
| Builder printf, 1000 lines | write! (Rust) | 34089.72 ±2.7% | 36441.26 ±1.2% | 33995.14 ±4.8% | 40447.14 ±4.1% | 44340.60 ±4.0% | 1.19 | 1.19 | 1.26 | 1.27 |
| Builder printf, 1000 lines | ArrayList.print (Zig) | 34150.67 ±2.0% | 36016.64 ±2.0% | 34276.97 ±3.5% | 24969.36 ±1.9% | – | 0.731 | 0.765 | 0.798 | – |
| csv read, nfl.csv | zsv, fast engine (C) | 403005.31 ±1.4% | 400214.72 ±1.9% | 406278.88 ±1.2% | 518888.59 ±0.7% | – | 1.29 | 1.34 | 1.32 | – |
| csv read, nfl.csv | csv (Rust) | 403725.34 ±0.3% | 402325.88 ±1.1% | 405976.31 ±1.3% | 1066017.81 ±0.2% | 1063075.62 ±0.6% | 2.64 | 2.71 | 2.62 | 2.64 |
| csv read, worldcitiespop.csv | zsv, fast engine (C) | 437593.44 ±0.3% | 530063.47 ±20.9% | 454781.22 ±1.5% | 519040.72 ±0.4% | – | 1.19 | 1.2 | 1.15 | – |
| csv read, worldcitiespop.csv | csv (Rust) | 435899.41 ±0.2% | 435875.12 ±1.3% | 452349.28 ±1.2% | 1120539.38 ±1.1% | 1099418.69 ±0.4% | 2.57 | 2.58 | 2.48 | 2.53 |
| csv read, gtfs-mbta-stop-times.csv | zsv, fast engine (C) | 305490.25 ±1.5% | 306967.28 ±0.7% | 314015.56 ±1.6% | 360556.34 ±1.5% | – | 1.18 | 1.17 | 1.15 | – |
| csv read, gtfs-mbta-stop-times.csv | csv (Rust) | 303697.09 ±0.8% | 306941.38 ±1.1% | 307208.06 ±0.5% | 652989.25 ±0.7% | 640525.19 ±0.7% | 2.15 | 2.14 | 2.12 | 2.05 |
| csv read, mixed | zsv, fast engine (C) | 1695858.62 ±1.6% | 1721333.38 ±2.9% | 1718034.38 ±0.5% | 2083697.25 ±1.6% | – | 1.23 | 1.24 | 1.22 | – |
| csv read, mixed | csv (Rust) | 1692188.75 ±0.5% | 1710289.38 ±1.8% | 1714512.25 ±1.2% | 4489683.00 ±1.3% | 4366704.75 ±0.3% | 2.65 | 2.64 | 2.57 | 2.58 |
| csv read, quoted | zsv, fast engine (C) | 1421282.88 ±1.0% | 1434666.25 ±1.2% | 1393492.75 ±0.4% | 1584884.25 ±2.0% | – | 1.12 | 1.11 | 1.12 | – |
| csv read, quoted | csv (Rust) | 1411912.00 ±2.0% | 1463738.38 ±1.8% | 1391355.25 ±0.6% | 3851262.50 ±2.1% | 3588590.25 ±0.4% | 2.73 | 2.56 | 2.68 | 2.54 |
| csv two columns of numbers, worldcitiespop.csv | csv (Rust) | 1020322.12 ±2.0% | 1022813.00 ±1.6% | 1011682.56 ±0.8% | 1681744.75 ±2.2% | 1663856.00 ±0.6% | 1.65 | 1.63 | 1.64 | 1.63 |
| csv::Reader::from, 64 KiB, nfl.csv | Reader::over (std) | 541430.69 ±1.4% | 538695.12 ±1.1% | 532885.62 ±1.5% | 404520.12 ±1.1% | – | 0.747 | 0.745 | 0.76 | – |
| csv::Reader::from, 64 KiB, worldcitiespop.csv | Reader::over (std) | 611321.66 ±5.0% | 584486.00 ±1.2% | 601268.75 ±0.5% | 450806.34 ±2.3% | – | 0.737 | 0.75 | 0.751 | – |
| csv::Reader::from, 64 KiB, gtfs-mbta-stop-times.csv | Reader::over (std) | 384159.75 ±1.0% | 394297.62 ±2.2% | 386709.22 ±1.4% | 304364.17 ±1.3% | – | 0.792 | 0.78 | 0.795 | – |
| csv::Reader::from, 64 KiB, mixed | Reader::over (std) | 2344989.50 ±2.2% | 2390625.50 ±2.5% | 2351311.12 ±1.4% | 1693949.00 ±0.9% | – | 0.722 | 0.712 | 0.732 | – |
| csv::Reader::from, 64 KiB, quoted | Reader::over (std) | 1992763.50 ±1.2% | 2017254.88 ±1.6% | 1942345.88 ±0.3% | 1411968.00 ±0.4% | – | 0.709 | 0.709 | 0.715 | – |
| csv write, nfl.csv | csv (Rust) | 792090.00 ±1.8% | 793519.75 ±1.7% | 791291.94 ±0.7% | 963970.56 ±0.7% | 920265.56 ±2.1% | 1.22 | 1.21 | 1.2 | 1.15 |
| csv write, worldcitiespop.csv | csv (Rust) | 887397.50 ±2.5% | 929668.62 ±2.3% | 885713.94 ±1.7% | 1025804.12 ±1.4% | 1007537.12 ±1.8% | 1.16 | 1.17 | 1.13 | 1.15 |
| csv write, gtfs-mbta-stop-times.csv | csv (Rust) | 487495.88 ±1.0% | 514208.72 ±1.4% | 480626.34 ±1.2% | 478207.25 ±1.0% | 453382.53 ±1.2% | 0.981 | 0.975 | 0.985 | 0.902 |
| csv write, mixed | csv (Rust) | 3074824.75 ±1.9% | 3075942.75 ±2.0% | 3070793.50 ±1.4% | 4190659.50 ±1.4% | 4296897.00 ±1.4% | 1.36 | 1.39 | 1.33 | 1.37 |
| csv write, quoted | csv (Rust) | 2080379.50 ±1.7% | 1995934.38 ±1.7% | 2060381.50 ±1.1% | 2926287.75 ±2.3% | 2973556.50 ±1.1% | 1.41 | 1.43 | 1.37 | 1.42 |
| deque steady 1000 ints | ring buffer (C) | 0.66 ±2.5% | 0.64 ±1.6% | 0.67 ±0.8% | 0.80 ±2.6% | – | 1.22 | 1.25 | 1.22 | – |
| deque steady 1000 ints | std::deque (C++) | 0.66 ±2.0% | 0.64 ±1.2% | 0.67 ±0.5% | 1.26 ±1.8% | – | 1.92 | 1.94 | 1.9 | – |
| deque steady 1000 ints | VecDeque (Rust) | 0.66 ±2.6% | 0.64 ±0.7% | 0.64 ±0.5% | 1.35 ±1.1% | 1.25 ±0.8% | 2.03 | 2.04 | 2.05 | 1.99 |
| deque steady 1000 ints | Deque (Zig) | 0.71 ±1.6% | 0.64 ±1.6% | 0.66 ±0.6% | 2.34 ±2.4% | – | 3.3 | 3.4 | 3.3 | – |
| deque push_back 100000 ints | ring buffer (C) | 29297.75 ±1.2% | 29141.45 ±1.1% | 29323.61 ±1.0% | 41807.15 ±0.4% | – | 1.43 | 1.44 | 1.45 | – |
| deque push_back 100000 ints | std::deque (C++) | 28958.20 ±0.3% | 29582.09 ±0.9% | 29707.34 ±1.7% | 71843.25 ±1.4% | – | 2.48 | 2.3 | 2.48 | – |
| deque push_back 100000 ints | VecDeque (Rust) | 29742.01 ±1.8% | 29121.49 ±1.1% | 28200.04 ±1.2% | 43020.87 ±2.1% | 44218.30 ±1.4% | 1.45 | 1.46 | 1.48 | 1.48 |
| deque push_back 100000 ints | Deque (Zig) | 29124.95 ±1.1% | 29205.98 ±1.2% | 29483.38 ±2.6% | 78278.45 ±0.5% | – | 2.69 | 2.85 | 2.92 | – |
| deque push_front 100000 ints | ring buffer (C) | 39774.26 ±1.5% | 39872.91 ±0.7% | 39634.12 ±0.8% | 48258.68 ±0.2% | – | 1.21 | 1.2 | 1.21 | – |
| deque push_front 100000 ints | std::deque (C++) | 43896.78 ±1.6% | 43472.53 ±2.1% | 46657.50 ±5.6% | 68167.26 ±1.5% | – | 1.55 | 1.56 | 1.54 | – |
| deque push_front 100000 ints | VecDeque (Rust) | 43716.37 ±0.3% | 44066.10 ±0.6% | 42880.59 ±1.2% | 62759.13 ±1.0% | 61812.05 ±2.0% | 1.44 | 1.44 | 1.44 | 1.44 |
| deque push_front 100000 ints | Deque (Zig) | 43354.41 ±0.9% | 43628.07 ±0.8% | 43375.81 ±0.4% | 72775.56 ±1.1% | – | 1.68 | 1.65 | 1.64 | – |
| deque reads in 100000 ints | ring buffer (C) | 0.50 ±1.6% | 0.49 ±1.5% | 0.50 ±2.0% | 0.43 ±1.8% | – | 0.862 | 0.855 | 0.851 | – |
| deque reads in 100000 ints | std::deque (C++) | 0.50 ±1.0% | 0.52 ±1.8% | 0.50 ±1.5% | 0.81 ±0.7% | – | 1.63 | 1.61 | 1.65 | – |
| deque reads in 100000 ints | VecDeque (Rust) | 0.51 ±1.8% | 0.50 ±1.7% | 0.50 ±1.3% | 0.62 ±1.0% | 0.63 ±0.5% | 1.22 | 1.21 | 1.22 | 1.26 |
| deque reads in 100000 ints | Deque (Zig) | 0.50 ±1.0% | 0.51 ±1.0% | 0.50 ±1.4% | 0.45 ±1.3% | – | 0.914 | 0.946 | 0.924 | – |
| deque reads at_unchecked in 100000 ints | ring buffer (C) | 0.43 ±2.0% | 0.44 ±0.6% | 0.43 ±1.8% | 0.43 ±1.1% | – | 0.997 | 0.996 | 0.993 | – |
| deque reads at_unchecked in 100000 ints | std::deque (C++) | 0.43 ±1.4% | 0.43 ±0.9% | 0.43 ±2.3% | 0.84 ±1.9% | – | 1.93 | 1.94 | 1.92 | – |
| deque reads at_unchecked in 100000 ints | VecDeque (Rust) | 0.44 ±0.9% | 0.44 ±1.6% | 0.43 ±2.2% | 0.62 ±1.9% | 0.63 ±1.2% | 1.41 | 1.41 | 1.43 | 1.48 |
| deque reads at_unchecked in 100000 ints | Deque (Zig) | 0.43 ±1.2% | 0.44 ±2.1% | 0.44 ±1.5% | 0.48 ±0.9% | – | 1.11 | 1.09 | 1.09 | – |
| to_hex 4 KiB | absl::BytesToHexString (C++) | 238.58 ±1.2% | 236.19 ±0.5% | 243.78 ±1.7% | 1328.56 ±1.6% | – | 5.57 | 5.6 | 5.49 | – |
| to_hex 4 KiB | hex::encode_to_slice (Rust) | 242.57 ±1.5% | 237.75 ±1.2% | 246.48 ±1.5% | 2132.29 ±2.1% | 2097.63 ±1.2% | 8.79 | 8.66 | 8.61 | 8.59 |
| from_hex to 4 KiB | hex::decode_to_slice (Rust) | 474.02 ±2.0% | 471.78 ±0.9% | 477.75 ±1.8% | 4769.99 ±1.5% | 5009.04 ±3.0% | 10.1 | 9.98 | 10.9 | 10.4 |
| from_hex to 4 KiB | fmt.hexToBytes (Zig) | 485.79 ±3.5% | 483.19 ±1.6% | 472.80 ±2.5% | 3744.81 ±2.1% | – | 7.71 | 9.55 | 9.61 | – |
| to_base64 4 KiB | simdutf (C++) | 821.20 ±1.5% | 814.68 ±0.3% | 821.50 ±1.6% | 43.89 ±1.0% | – | 0.0534 | 0.0536 | 0.0536 | – |
| to_base64 4 KiB | absl::Base64Escape (C++) | 803.57 ±0.4% | 803.64 ±2.5% | 805.28 ±2.6% | 1123.94 ±0.7% | – | 1.4 | 1.39 | 1.39 | – |
| to_base64 4 KiB | base64 (Rust) | 819.62 ±4.2% | 813.84 ±1.3% | 810.66 ±2.0% | 1289.46 ±2.1% | 1265.87 ±1.4% | 1.57 | 1.59 | 1.57 | 1.57 |
| to_base64 4 KiB | base64.standard.Encoder (Zig) | 801.11 ±0.8% | 803.48 ±2.2% | 809.33 ±2.6% | 2152.89 ±1.3% | – | 2.69 | 2.69 | 2.73 | – |
| from_base64 to 4 KiB | simdutf (C++) | 1122.54 ±1.1% | 1108.13 ±1.2% | 1115.60 ±2.5% | 84.63 ±1.3% | – | 0.0754 | 0.0737 | 0.0729 | – |
| from_base64 to 4 KiB | absl::Base64Unescape (C++) | 1128.74 ±2.8% | 1088.91 ±1.4% | 1108.06 ±1.3% | 1732.94 ±1.7% | – | 1.54 | 1.55 | 1.54 | – |
| from_base64 to 4 KiB | base64 (Rust) | 1102.45 ±0.7% | 1097.88 ±1.7% | 1108.47 ±0.9% | 1553.37 ±1.3% | 1451.41 ±1.7% | 1.41 | 1.42 | 1.41 | 1.33 |
| from_base64 to 4 KiB | base64.standard.Decoder (Zig) | 1098.37 ±0.9% | 1110.08 ±1.6% | 1104.06 ±1.3% | 1148.44 ±2.1% | – | 1.05 | 1.04 | 1.04 | – |
| from_base64 to 4 KiB, in lines | simdutf (C++) | 1822.06 ±1.4% | 1793.57 ±2.0% | 1745.43 ±1.8% | 171.69 ±0.6% | – | 0.0942 | 0.0897 | 0.0904 | – |
| from_base64 to 4 KiB, in lines | absl::Base64Unescape (C++) | 1732.12 ±1.1% | 1752.00 ±0.9% | 1741.03 ±0.7% | 1876.42 ±0.7% | – | 1.08 | 1.06 | 1.08 | – |
| to_url 4 KiB of words | percent_encode (Rust) | 2486.91 ±2.0% | 2483.95 ±1.6% | 2461.02 ±1.9% | 6265.50 ±1.2% | 6333.64 ±1.2% | 2.52 | 2.76 | 2.8 | 2.54 |
| from_url to 4 KiB of words | percent_decode (Rust) | 2408.54 ±3.2% | 2359.34 ±0.8% | 2037.81 ±1.0% | 2797.40 ±3.4% | 2750.65 ±1.9% | 1.16 | 1.15 | 1.3 | 1.27 |
| from_url to 4 KiB of words | Uri.percentDecodeBackwards (Zig) | 2281.03 ±0.4% | 2381.56 ±1.7% | 2074.37 ±1.0% | 2958.32 ±0.5% | – | 1.3 | 1.5 | 1.81 | – |
| format_int | snprintf %lld (C) | 4.88 ±2.2% | 4.88 ±2.3% | 5.04 ±3.1% | 26.10 ±1.0% | – | 5.35 | 5.54 | 5.35 | – |
| format_int | to_chars (C++) | 4.88 ±2.9% | 4.94 ±5.6% | 5.01 ±4.3% | 6.27 ±0.7% | – | 1.29 | 1.29 | 1.28 | – |
| format_int | itoa (Rust) | 4.92 ±4.5% | 4.88 ±2.8% | 5.02 ±2.6% | 4.73 ±1.8% | 4.68 ±3.6% | 0.963 | 0.961 | 0.95 | 0.96 |
| format_int | Display (Rust) | 4.90 ±1.4% | 4.87 ±1.0% | 5.05 ±1.6% | 15.47 ±1.5% | 14.78 ±3.6% | 3.16 | 3.11 | 3.07 | 3.03 |
| format_int | fmt.printInt (Zig) | 4.87 ±1.4% | 4.94 ±3.3% | 5.03 ±2.7% | 7.04 ±1.2% | – | 1.45 | 1.42 | 1.39 | – |
| format_double | snprintf %.17g (C) | 16.48 ±1.5% | 17.28 ±2.3% | 16.68 ±2.9% | 312.14 ±1.5% | – | 18.9 | 18.5 | 19 | – |
| format_double | to_chars (C++) | 16.97 ±3.6% | 17.18 ±2.6% | 16.79 ±1.5% | 27.70 ±4.3% | – | 1.63 | 1.6 | 1.58 | – |
| format_double | zmij (Rust) | 16.94 ±1.9% | 17.11 ±1.6% | 17.45 ±3.8% | 14.73 ±2.1% | 15.04 ±1.1% | 0.87 | 0.858 | 0.847 | 0.903 |
| format_double | Debug (Rust) | 16.54 ±0.7% | 17.17 ±1.9% | 17.23 ±2.2% | 69.65 ±2.1% | 77.32 ±3.5% | 4.21 | 4.46 | 4.15 | 4.73 |
| format_double | fmt.float.render (Zig) | 16.53 ±3.1% | 17.08 ±1.8% | 16.83 ±1.5% | 24.68 ±4.2% | – | 1.49 | 1.45 | 1.44 | – |
| parse_int | strtoll (C) | 5.74 ±2.6% | 5.59 ±1.5% | 5.28 ±1.4% | 12.21 ±2.1% | – | 2.13 | 2.34 | 2.46 | – |
| parse_int | from_chars (C++) | 5.70 ±2.4% | 5.82 ±5.2% | 5.33 ±0.8% | 8.36 ±1.1% | – | 1.47 | 1.47 | 1.6 | – |
| parse_int | str::parse (Rust) | 5.76 ±2.8% | 5.56 ±0.8% | 5.29 ±1.3% | 6.94 ±2.6% | 6.84 ±3.0% | 1.21 | 1.24 | 1.31 | 1.22 |
| parse_int | fmt.parseInt (Zig) | 5.71 ±1.5% | 5.60 ±2.0% | 5.39 ±4.3% | 8.97 ±1.8% | – | 1.57 | 1.62 | 1.72 | – |
| parse_double | strtod (C) | 15.72 ±3.7% | 16.88 ±2.4% | 15.85 ±2.9% | 94.07 ±7.2% | – | 5.99 | 6.4 | 6.83 | – |
| parse_double | from_chars (C++) | 15.51 ±2.9% | 16.29 ±3.2% | 15.23 ±2.2% | 14.68 ±3.4% | – | 0.946 | 0.945 | 0.983 | – |
| parse_double | str::parse (Rust) | 15.42 ±3.5% | 16.28 ±3.0% | 15.79 ±2.4% | 15.45 ±4.0% | 16.01 ±3.8% | 1 | 0.982 | 1.01 | 0.997 |
| parse_double | fmt.parseFloat (Zig) | 15.56 ±3.0% | 16.38 ±2.3% | 15.51 ±2.1% | 18.04 ±1.5% | – | 1.16 | 1.28 | 1.36 | – |
| DateTime::format, RFC 3339 | gmtime_r and snprintf (C) | 23.70 ±3.2% | 23.69 ±1.6% | 19.30 ±1.6% | 144.85 ±3.8% | – | 6.11 | 6.02 | 7.39 | – |
| DateTime::format, RFC 3339 | std::format of sys_time (C++) | 23.62 ±0.9% | 24.24 ±2.2% | 19.01 ±4.3% | 183.36 ±3.2% | – | 7.76 | 7.82 | 9.54 | – |
| DateTime::format, RFC 3339 | jiff Timestamp Display (Rust) | 23.52 ±1.8% | 24.49 ±7.3% | 18.91 ±1.9% | 30.18 ±1.5% | 29.98 ±1.3% | 1.28 | 1.26 | 1.59 | 1.28 |
| DateTime::parse, RFC 3339 | sscanf and timegm (C) | 21.81 ±2.2% | 21.35 ±1.3% | 20.77 ±0.9% | 200.15 ±2.6% | – | 9.18 | 9.64 | 9.62 | – |
| DateTime::parse, RFC 3339 | jiff Timestamp FromStr (Rust) | 21.35 ±0.9% | 21.52 ±2.0% | 20.81 ±1.5% | 27.88 ±2.2% | 25.79 ±2.8% | 1.31 | 1.31 | 1.36 | 1.15 |
| fs::read_file, 64 KiB | std::fs::read (Rust) | 5668.86 ±0.6% | 5696.59 ±1.6% | 5689.37 ±2.3% | 5905.32 ±2.1% | 6102.78 ±1.6% | 1.04 | 1.02 | 1.01 | 1.02 |
| fs::read_file, 64 KiB | ifstream and rdbuf (C++) | 5762.23 ±1.7% | 5742.54 ±2.0% | 5695.53 ±1.1% | 52188.63 ±2.3% | – | 9.06 | 8.43 | 8.53 | – |
| fs::read_file, 64 KiB | open, fstat, read (C) | 5986.25 ±3.2% | 5690.24 ±0.7% | 5661.58 ±2.3% | 5704.38 ±3.1% | – | 0.953 | 0.991 | 0.996 | – |
| fs::read_file, 64 KiB | Dir.readFileAlloc (Zig) | 5719.60 ±0.7% | 5687.62 ±0.3% | 5681.97 ±2.2% | 5532.94 ±0.8% | – | 0.967 | 0.968 | 0.97 | – |
| fs::Dir, 1,000 entries | read_dir and file_type (Rust) | 177737.48 ±1.8% | 172525.59 ±0.4% | 177745.98 ±0.5% | 184714.78 ±2.1% | 182165.81 ±2.9% | 1.04 | 1.07 | 1.05 | 1.03 |
| fs::Dir, 1,000 entries | directory_iterator (C++) | 177436.48 ±2.4% | 171451.42 ±0.5% | 179137.22 ±2.8% | 369739.84 ±2.9% | – | 2.08 | 2.1 | 2.08 | – |
| fs::Dir, 1,000 entries | readdir (C) | 182714.47 ±2.6% | 171116.73 ±0.6% | 178079.97 ±1.8% | 178684.94 ±3.7% | – | 0.978 | 1 | 0.978 | – |
| fs::Dir, 1,000 entries | Dir.iterate (Zig) | 181677.30 ±1.2% | 171979.78 ±1.6% | 178815.75 ±0.5% | 190368.34 ±1.1% | – | 1.05 | 1.06 | 1.05 | – |
| path::normalize, 8 paths | lexically_normal (C++) | 211.25 ±0.8% | 195.84 ±0.5% | 188.41 ±0.7% | 2308.34 ±0.7% | – | 10.9 | 11.8 | 12.1 | – |
| path::normalize, 8 paths | fs.path.resolveAllocPosix (Zig) | 210.73 ±1.3% | 193.19 ±1.0% | 189.59 ±1.3% | 278.49 ±1.4% | – | 1.32 | 1.44 | 1.48 | – |
| rapidhash 16 bytes | rapidhash.h (C) | 0.94 ±2.2% | 0.95 ±1.3% | 0.95 ±1.0% | 1.01 ±1.8% | – | 1.08 | 1.06 | 1.07 | – |
| rapidhash 16 bytes | std::hash (C++) | 0.95 ±0.8% | 0.95 ±0.9% | 0.96 ±1.6% | 2.43 ±1.4% | – | 2.56 | 2.59 | 2.54 | – |
| rapidhash 16 bytes | foldhash (Rust) | 0.95 ±1.9% | 0.96 ±2.3% | 0.95 ±2.3% | 0.72 ±1.7% | 0.70 ±1.1% | 0.759 | 0.744 | 0.737 | 0.738 |
| rapidhash 16 bytes | XxHash3 (Zig) | 0.97 ±2.3% | 0.95 ±2.7% | 0.97 ±1.6% | 1.44 ±1.6% | – | 1.49 | 1.49 | 1.47 | – |
| rapidhash 4 KiB | rapidhash.h (C) | 115.92 ±2.8% | 115.21 ±1.2% | 118.02 ±2.0% | 113.07 ±2.6% | – | 0.975 | 0.973 | 0.968 | – |
| rapidhash 4 KiB | std::hash (C++) | 115.18 ±1.2% | 116.38 ±3.2% | 117.66 ±1.3% | 408.05 ±2.1% | – | 3.54 | 3.61 | 3.54 | – |
| rapidhash 4 KiB | foldhash (Rust) | 116.58 ±2.5% | 116.42 ±2.8% | 118.91 ±2.4% | 113.26 ±1.3% | 115.16 ±2.0% | 0.972 | 0.98 | 0.963 | 0.98 |
| rapidhash 4 KiB | Wyhash (Zig) | 115.25 ±2.9% | 117.23 ±1.7% | 116.83 ±3.1% | 121.55 ±3.3% | – | 1.05 | 1.02 | 1.04 | – |
| siphash13 16 bytes | DefaultHasher (Rust) | 6.25 ±3.6% | 6.17 ±0.5% | 6.30 ±1.3% | 7.26 ±3.1% | 7.67 ±3.1% | 1.16 | 1.14 | 1.13 | 1.24 |
| siphash13 16 bytes | SipHash64(1, 3) (Zig) | 6.20 ±2.7% | 6.18 ±2.0% | 6.21 ±1.5% | 10.37 ±2.1% | – | 1.67 | 1.67 | 1.69 | – |
| crc32::update 4 KiB | zlib crc32 (C) | 67.55 ±2.3% | 68.12 ±3.5% | 58.92 ±1.7% | 786.82 ±1.4% | – | 11.6 | 11.6 | 13.4 | – |
| crc32::update 4 KiB | libdeflate (C) | 71.36 ±1.2% | 71.28 ±2.7% | 59.66 ±1.3% | 256.76 ±0.5% | – | 3.6 | 3.63 | 3.66 | – |
| crc32::update 4 KiB | crc32fast (Rust) | 71.69 ±1.9% | 70.53 ±2.4% | 59.86 ±2.7% | 89.09 ±3.5% | 73.90 ±2.3% | 1.24 | 1.2 | 1.24 | 1.23 |
| crc32::update 4 KiB | zlib-rs (Rust) | 71.53 ±0.9% | 71.39 ±0.8% | 61.58 ±3.9% | 262.99 ±1.0% | 227.93 ±2.7% | 3.68 | 3.68 | 3.77 | 3.68 |
| crc32::update 4 KiB | hash.Crc32 (Zig) | 68.49 ±1.8% | 70.86 ±2.7% | 59.62 ±1.3% | 7393.15 ±6.3% | – | 108 | 105 | 113 | – |
| Heap push+pop 100000 ints | priority_queue (C++) | 2813028.75 ±2.4% | 2751673.75 ±1.1% | 2791575.25 ±0.9% | 5300138.50 ±2.1% | – | 1.88 | 1.82 | 1.9 | – |
| Heap push+pop 100000 ints | BinaryHeap (Rust) | 2725346.25 ±2.0% | 2811399.50 ±0.3% | 2785872.75 ±1.2% | 3225467.25 ±0.3% | 3384499.50 ±2.0% | 1.18 | 1.18 | 1.2 | 1.21 |
| Heap push+pop 100000 ints | PriorityQueue (Zig) | 2806671.00 ±0.6% | 2758914.75 ±1.3% | 2787378.50 ±0.8% | 5071453.50 ±0.8% | – | 1.81 | 1.81 | 1.83 | – |
| Heap push+pop 100000 records | priority_queue (C++) | 4531731.50 ±1.2% | 4565803.00 ±0.8% | 4508433.25 ±0.9% | 7059543.00 ±1.4% | – | 1.56 | 1.57 | 1.56 | – |
| Heap push+pop 100000 records | BinaryHeap (Rust) | 4605434.75 ±0.7% | 4589933.50 ±1.0% | 4502732.00 ±0.8% | 6384023.00 ±1.0% | 6380338.00 ±2.6% | 1.39 | 1.39 | 1.4 | 1.38 |
| Heap push+pop 100000 records | PriorityQueue (Zig) | 4635111.75 ±1.9% | 4589244.75 ±1.1% | 4524457.50 ±1.1% | 7564806.00 ±1.6% | – | 1.63 | 1.62 | 1.66 | – |
| Heap hold 1000 pairs | priority_queue (C++) | 137116.82 ±0.5% | 138545.05 ±1.1% | 140957.12 ±1.2% | 324685.97 ±0.6% | – | 2.37 | 2.35 | 2.36 | – |
| Heap hold 1000 pairs | BinaryHeap (Rust) | 139587.82 ±1.8% | 139572.83 ±5.7% | 147245.03 ±2.4% | 148228.84 ±0.8% | 149719.34 ±1.7% | 1.06 | 1.07 | 1.03 | 1.06 |
| Heap hold 1000 pairs | PriorityQueue (Zig) | 146717.38 ±6.5% | 138901.28 ±1.1% | 147047.05 ±2.4% | 330760.75 ±2.1% | – | 2.25 | 2.37 | 2.26 | – |
| Heap hold 100000 pairs | priority_queue (C++) | 34949796.00 ±0.9% | 34589784.00 ±1.5% | 34725178.00 ±2.3% | 66083742.00 ±0.8% | – | 1.89 | 1.9 | 1.92 | – |
| Heap hold 100000 pairs | BinaryHeap (Rust) | 37553159.00 ±1.3% | 36609115.00 ±1.1% | 36546485.00 ±0.4% | 56161192.00 ±1.2% | 55422289.00 ±0.9% | 1.5 | 1.51 | 1.52 | 1.5 |
| Heap hold 100000 pairs | PriorityQueue (Zig) | 37195395.00 ±1.0% | 36166424.00 ±1.0% | 36758469.00 ±1.2% | 65036093.00 ±0.7% | – | 1.75 | 1.77 | 1.75 | – |
| ini read, php.ini-development | inih (C) | 7365.50 ±0.9% | 7319.14 ±0.2% | 7307.55 ±0.7% | 49317.27 ±0.9% | – | 6.7 | 6.6 | 6.85 | – |
| ini read, vim.desktop | inih (C) | 1138.21 ±1.9% | 1134.36 ±1.3% | 1166.55 ±1.5% | 5208.31 ±1.6% | – | 4.58 | 4.56 | 5.16 | – |
| ini read, settings | inih (C) | 1770479.25 ±1.1% | 1763226.12 ±0.8% | 1760330.62 ±0.4% | 6059666.50 ±1.5% | – | 3.42 | 3.44 | 3.52 | – |
| ini read, short | inih (C) | 3376210.25 ±0.5% | 3278833.00 ±0.9% | 3293534.75 ±1.2% | 10689123.00 ±0.4% | – | 3.17 | 3.27 | 3.43 | – |
| FileWriter, 8 writes a line | BufWriter::write_all (Rust) | 11.40 ±2.1% | 11.74 ±4.0% | 12.20 ±1.9% | 11.23 ±2.5% | 11.80 ±1.9% | 0.985 | 1.01 | 0.991 | 1.05 |
| FileWriter, 8 writes a line | std::ofstream << (C++) | 11.29 ±0.6% | 12.37 ±1.4% | 12.22 ±2.6% | 61.67 ±3.1% | – | 5.46 | 5.29 | 5.26 | – |
| FileWriter, 8 writes a line | fwrite per piece (C) | 11.36 ±0.9% | 12.31 ±3.8% | 12.33 ±3.1% | 42.09 ±2.1% | – | 3.71 | 3.65 | 3.58 | – |
| FileWriter, 8 writes a line | File.Writer writeAll (Zig) | 11.52 ±3.2% | 12.33 ±3.6% | 12.23 ±2.3% | 17.31 ±3.1% | – | 1.5 | 1.48 | 1.48 | – |
| FileWriter, a line and a newline | BufWriter::write_all twice (Rust) | 3.53 ±3.4% | 3.30 ±1.9% | 3.24 ±2.5% | 3.27 ±2.8% | 3.40 ±0.9% | 0.926 | 1.04 | 1.04 | 0.981 |
| FileWriter, a line and a newline | std::ofstream << (C++) | 3.43 ±1.6% | 3.28 ±0.8% | 3.24 ±2.0% | 13.89 ±1.3% | – | 4.06 | 4.59 | 4.39 | – |
| FileWriter, a line and a newline | fputs and fputc (C) | 3.46 ±2.8% | 3.31 ±1.7% | 3.24 ±1.9% | 10.07 ±6.3% | – | 2.91 | 3.15 | 3.16 | – |
| FileWriter, a line and a newline | File.Writer writeAll (Zig) | 3.48 ±1.7% | 3.36 ±2.7% | 3.31 ±2.6% | 4.46 ±3.8% | – | 1.28 | 1.29 | 1.28 | – |
| File::write_line, a line | fputs and fputc (C) | 8.93 ±1.8% | 9.51 ±2.2% | 9.70 ±2.4% | 10.41 ±2.6% | – | 1.17 | 1.09 | 1.07 | – |
| Builder printf, FileWriter write | write! on a BufWriter (Rust) | 31.29 ±6.4% | 34.47 ±3.1% | 35.97 ±4.6% | 40.49 ±3.0% | 41.21 ±5.2% | 1.29 | 1.24 | 1.2 | 1.26 |
| Builder printf, FileWriter write | fmt::print to a FILE (C++) | 31.13 ±3.2% | 34.36 ±2.8% | 35.73 ±3.9% | 60.67 ±3.8% | – | 1.95 | 1.85 | 1.85 | – |
| Builder printf, FileWriter write | fprintf (C) | 31.26 ±1.4% | 35.09 ±4.4% | 35.91 ±1.9% | 66.49 ±3.0% | – | 2.13 | 1.95 | 1.94 | – |
| Builder printf, FileWriter write | File.Writer print (Zig) | 31.61 ±1.2% | 33.35 ±2.9% | 34.53 ±3.8% | 19.77 ±2.4% | – | 0.625 | 0.598 | 0.592 | – |
| json parse, repeated keys kept, twitter.json | yyjson_read (C) | 139710.28 ±2.1% | 146910.15 ±8.3% | 140188.14 ±2.3% | 143645.27 ±1.4% | – | 1.03 | 1.05 | 1.05 | – |
| json parse, repeated keys kept, twitter.json | serde_json (Rust) | 141461.15 ±1.1% | 142288.26 ±2.7% | 141980.25 ±1.7% | 1614207.12 ±1.3% | 1602080.25 ±0.5% | 11.4 | 11.1 | 11.3 | 10.9 |
| json parse, repeated keys kept, twitter.json | std.json (Zig) | 140116.12 ±1.6% | 137887.95 ±0.9% | 137650.88 ±1.4% | 1283308.75 ±1.6% | – | 9.16 | 8.83 | 8.99 | – |
| json parse, twitter.json | yyjson_read (C) | 170426.64 ±2.6% | 165199.09 ±3.1% | 159688.36 ±1.6% | 146871.57 ±3.2% | – | 0.862 | 0.889 | 0.911 | – |
| json parse, repeated keys kept, citm_catalog.json | yyjson_read (C) | 346381.44 ±1.3% | 345138.84 ±0.4% | 342430.56 ±0.4% | 364991.81 ±1.5% | – | 1.05 | 1.04 | 1.05 | – |
| json parse, repeated keys kept, citm_catalog.json | serde_json (Rust) | 347539.00 ±2.2% | 344977.28 ±1.4% | 344485.28 ±3.1% | 2497858.75 ±1.9% | 2409336.88 ±1.4% | 7.19 | 6.91 | 7 | 6.8 |
| json parse, repeated keys kept, citm_catalog.json | std.json (Zig) | 349241.09 ±1.3% | 350628.84 ±2.5% | 345016.16 ±2.3% | 2567970.50 ±3.1% | – | 7.35 | 7.25 | 7.39 | – |
| json parse, citm_catalog.json | yyjson_read (C) | 383802.09 ±1.9% | 360671.75 ±1.2% | 372521.97 ±2.1% | 378041.31 ±2.4% | – | 0.985 | 0.992 | 0.964 | – |
| json parse, repeated keys kept, canada.json | yyjson_read (C) | 1451839.00 ±1.7% | 1388740.62 ±1.6% | 1397313.62 ±2.5% | 1293987.75 ±1.5% | – | 0.891 | 0.897 | 0.901 | – |
| json parse, repeated keys kept, canada.json | serde_json (Rust) | 1406897.62 ±0.7% | 1382139.88 ±1.7% | 1418837.75 ±2.0% | 6469544.00 ±1.1% | 5864849.00 ±1.1% | 4.6 | 4.4 | 4.46 | 4.21 |
| json parse, repeated keys kept, canada.json | std.json (Zig) | 1414914.25 ±2.1% | 1377102.25 ±1.9% | 1414285.12 ±2.0% | 7699925.00 ±1.4% | – | 5.44 | 5.28 | 5.34 | – |
| json parse, canada.json | yyjson_read (C) | 1434694.88 ±2.0% | 1378002.38 ±1.6% | 1369310.50 ±0.6% | 1282417.12 ±1.7% | – | 0.894 | 0.9 | 0.906 | – |
| json parse, repeated keys kept, records | yyjson_read (C) | 3990981.50 ±1.0% | 3851293.25 ±1.8% | 3900205.00 ±1.9% | 3583696.25 ±2.4% | – | 0.898 | 0.882 | 0.889 | – |
| json parse, repeated keys kept, records | serde_json (Rust) | 6158068.25 ±11.8% | 3893941.50 ±1.5% | 3953617.50 ±2.2% | 57258816.00 ±14.8% | 30826485.00 ±1.4% | 9.3 | 6.88 | 7.32 | 7.59 |
| json parse, repeated keys kept, records | std.json (Zig) | 3982262.50 ±1.3% | 3931285.75 ±1.5% | 3908867.00 ±1.0% | 18246907.00 ±0.5% | – | 4.58 | 4.65 | 4.74 | – |
| json parse, records | yyjson_read (C) | 4387726.75 ±2.0% | 4207391.25 ±1.4% | 4239433.50 ±2.5% | 3489898.75 ±1.4% | – | 0.795 | 0.805 | 0.817 | – |
| json::Reader, all steps, twitter.json | Document::parse, keys kept (std) | 228695.58 ±1.4% | 221550.08 ±3.1% | 225432.92 ±1.3% | 142463.56 ±1.9% | – | 0.623 | 0.646 | 0.617 | – |
| json::Reader, all steps, citm_catalog.json | Document::parse, keys kept (std) | 541716.00 ±2.6% | 511264.31 ±2.4% | 516037.38 ±0.9% | 359477.72 ±4.1% | – | 0.664 | 0.688 | 0.667 | – |
| json::Reader, all steps, canada.json | Document::parse, keys kept (std) | 1742097.88 ±3.9% | 1659398.62 ±1.3% | 1658554.88 ±3.0% | 1459540.50 ±9.5% | – | 0.838 | 0.841 | 0.833 | – |
| json::Reader, all steps, records | Document::parse, keys kept (std) | 4588560.50 ±1.3% | 4392668.00 ±1.3% | 4469202.50 ±1.1% | 4006337.25 ±1.7% | – | 0.873 | 0.879 | 0.868 | – |
| json four fields, skip | yyjson (C) | 249870.59 ±1.4% | 216746.95 ±1.2% | 248326.08 ±0.9% | 149936.47 ±2.8% | – | 0.6 | 0.694 | 0.599 | – |
| json four fields, skip_unchecked | yyjson (C) | 189240.81 ±2.9% | 152838.31 ±2.0% | 187966.80 ±2.7% | 153854.36 ±2.2% | – | 0.813 | 0.985 | 0.812 | – |
| json write, compact, twitter.json | yyjson_write (C) | 166598.48 ±0.9% | 164975.97 ±2.7% | 163560.22 ±0.4% | 93163.45 ±1.5% | – | 0.559 | 0.559 | 0.544 | – |
| json write, compact, citm_catalog.json | yyjson_write (C) | 343583.84 ±0.5% | 328556.88 ±1.3% | 328338.59 ±1.7% | 159003.30 ±1.0% | – | 0.463 | 0.475 | 0.469 | – |
| json write, compact, canada.json | yyjson_write (C) | 2365871.12 ±0.6% | 2340124.12 ±0.9% | 2281234.50 ±0.7% | 1889177.38 ±1.4% | – | 0.799 | 0.798 | 0.819 | – |
| json write, compact, records | yyjson_write (C) | 4224844.75 ±1.4% | 4220651.50 ±1.8% | 4261072.50 ±1.9% | 3096678.50 ±1.0% | – | 0.733 | 0.726 | 0.726 | – |
| list insert, remove 1000 ints | std::vector (C++) | 36.43 ±0.7% | 36.44 ±1.0% | 36.90 ±1.1% | 37.13 ±0.8% | – | 1.02 | 1.04 | 1.04 | – |
| list insert, remove 1000 ints | Vec (Rust) | 36.92 ±1.1% | 36.98 ±1.7% | 37.33 ±1.1% | 36.88 ±1.0% | 38.04 ±1.1% | 0.999 | 1.01 | 1.02 | 1.01 |
| list insert, remove 1000 ints | ArrayList (Zig) | 36.82 ±0.8% | 37.05 ±1.4% | 37.12 ±1.0% | 36.86 ±0.6% | – | 1 | 0.997 | 0.998 | – |
| list extend 8 to 4096 ints | std::vector (C++) | 988.42 ±2.1% | 960.37 ±0.9% | 1057.38 ±1.5% | 2085.23 ±1.6% | – | 2.11 | 2.01 | 1.91 | – |
| list extend 8 to 4096 ints | Vec (Rust) | 944.56 ±1.1% | 960.70 ±1.3% | 1063.69 ±1.2% | 1002.85 ±1.2% | 1086.16 ±1.8% | 1.06 | 1.1 | 0.969 | 1.01 |
| list extend 8 to 4096 ints | ArrayList (Zig) | 956.44 ±1.3% | 963.71 ±0.8% | 1056.86 ±1.7% | 1051.65 ±1.3% | – | 1.1 | 1.1 | 1 | – |
| Map get, hit | unordered_map (C++) | 4.96 ±1.2% | 4.94 ±1.7% | 4.74 ±1.4% | 14.92 ±4.9% | – | 3.01 | 2.92 | 3.01 | – |
| Map get, hit | flat_hash_map (C++) | 4.96 ±1.5% | 4.92 ±0.5% | 4.96 ±2.0% | 10.31 ±1.2% | – | 2.08 | 2.18 | 2.09 | – |
| Map get, hit | HashMap SipHash (Rust) | 4.99 ±2.0% | 4.89 ±0.7% | 4.81 ±2.8% | 14.68 ±2.6% | 14.67 ±2.4% | 2.94 | 2.95 | 2.9 | 2.93 |
| Map get, hit | HashMap foldhash (Rust) | 4.98 ±1.5% | 4.68 ±0.8% | 4.79 ±1.0% | 5.47 ±1.0% | 5.34 ±0.9% | 1.1 | 1.11 | 1.12 | 1.1 |
| Map get, hit | StringHashMap (Zig) | 4.96 ±1.2% | 4.68 ±0.7% | 4.83 ±0.8% | 5.82 ±2.4% | – | 1.17 | 1.22 | 1.15 | – |
| Map get, miss | unordered_map (C++) | 2.51 ±3.2% | 2.61 ±1.6% | 2.42 ±2.4% | 14.82 ±7.0% | – | 5.91 | 5.91 | 6.07 | – |
| Map get, miss | flat_hash_map (C++) | 2.50 ±3.0% | 2.61 ±0.3% | 2.47 ±1.7% | 6.56 ±1.0% | – | 2.63 | 2.49 | 2.64 | – |
| Map get, miss | HashMap SipHash (Rust) | 2.49 ±2.6% | 2.62 ±0.8% | 2.43 ±0.6% | 13.68 ±3.9% | 12.81 ±7.3% | 5.49 | 4.86 | 5.74 | 4.76 |
| Map get, miss | HashMap foldhash (Rust) | 2.55 ±3.3% | 2.59 ±0.4% | 2.46 ±1.6% | 2.79 ±2.5% | 2.91 ±2.4% | 1.09 | 1.05 | 1.12 | 1.08 |
| Map get, miss | StringHashMap (Zig) | 2.48 ±2.9% | 2.63 ±1.4% | 2.44 ±2.2% | 6.02 ±4.2% | – | 2.43 | 2.48 | 2.48 | – |
| Map get, medium key, hit | unordered_map (C++) | 6.91 ±2.2% | 6.74 ±2.1% | 6.72 ±1.5% | 21.60 ±3.7% | – | 3.13 | 3.02 | 3.31 | – |
| Map get, medium key, hit | flat_hash_map (C++) | 6.93 ±1.2% | 6.67 ±1.6% | 6.74 ±2.9% | 12.81 ±2.7% | – | 1.85 | 2.02 | 1.92 | – |
| Map get, medium key, hit | HashMap SipHash (Rust) | 6.95 ±1.5% | 6.77 ±2.4% | 6.75 ±0.6% | 21.47 ±1.7% | 21.01 ±1.4% | 3.09 | 3.15 | 3.18 | 3.1 |
| Map get, medium key, hit | HashMap foldhash (Rust) | 6.91 ±1.0% | 6.68 ±0.8% | 6.66 ±1.5% | 7.29 ±2.0% | 7.18 ±3.0% | 1.05 | 1.1 | 1.09 | 1.08 |
| Map get, medium key, hit | StringHashMap (Zig) | 6.88 ±1.4% | 6.70 ±2.5% | 6.73 ±1.3% | 6.70 ±2.2% | – | 0.973 | 0.895 | 0.981 | – |
| Map get, medium key, miss | unordered_map (C++) | 3.75 ±1.2% | 4.00 ±1.7% | 3.79 ±1.8% | 18.48 ±9.1% | – | 4.93 | 3.96 | 4.92 | – |
| Map get, medium key, miss | flat_hash_map (C++) | 3.83 ±1.5% | 3.95 ±1.5% | 3.77 ±1.7% | 9.14 ±1.8% | – | 2.39 | 2.28 | 2.38 | – |
| Map get, medium key, miss | HashMap SipHash (Rust) | 3.97 ±4.9% | 3.96 ±1.7% | 3.83 ±1.3% | 18.04 ±5.6% | 18.16 ±2.0% | 4.55 | 4.39 | 4.7 | 4.78 |
| Map get, medium key, miss | HashMap foldhash (Rust) | 3.81 ±2.9% | 4.04 ±2.4% | 3.73 ±1.0% | 4.04 ±0.4% | 4.20 ±0.9% | 1.06 | 1.02 | 1.09 | 1.1 |
| Map get, medium key, miss | StringHashMap (Zig) | 3.73 ±1.1% | 4.00 ±2.3% | 3.74 ±1.5% | 7.45 ±6.6% | – | 2 | 1.84 | 2.03 | – |
| Map walk 10000 | unordered_map (C++) | 5512.88 ±1.8% | 5589.47 ±1.0% | 5407.11 ±0.3% | 24310.27 ±1.0% | – | 4.41 | 4.36 | 4.47 | – |
| Map walk 10000 | flat_hash_map (C++) | 5465.22 ±1.3% | 5512.98 ±1.0% | 5405.24 ±1.7% | 10052.11 ±1.4% | – | 1.84 | 1.83 | 1.84 | – |
| Map walk 10000 | HashMap SipHash (Rust) | 5582.52 ±2.0% | 5523.95 ±2.1% | 5398.32 ±0.2% | 5068.64 ±1.9% | 5030.06 ±1.5% | 0.908 | 0.899 | 0.919 | 0.92 |
| Map walk 10000 | HashMap foldhash (Rust) | 5569.59 ±0.5% | 5526.57 ±1.4% | 5413.17 ±0.6% | 5060.11 ±0.6% | 5099.34 ±0.8% | 0.909 | 0.916 | 0.921 | 0.925 |
| Map walk 10000 | StringHashMap (Zig) | 5451.47 ±1.4% | 5471.75 ±2.0% | 5417.92 ±0.5% | 8986.28 ±1.5% | – | 1.65 | 1.78 | 1.67 | – |
| Map put 10000 u64 | unordered_map (C++) | 57141.80 ±0.4% | 57424.23 ±2.0% | 57362.64 ±0.4% | 364468.53 ±2.5% | – | 6.38 | 6.42 | 6.5 | – |
| Map put 10000 u64 | flat_hash_map (C++) | 57092.24 ±1.7% | 57253.94 ±1.6% | 57002.66 ±1.9% | 287568.67 ±1.2% | – | 5.04 | 5.13 | 5.08 | – |
| Map put 10000 u64 | HashMap SipHash (Rust) | 57184.04 ±2.0% | 57275.22 ±1.6% | 56923.55 ±1.1% | 207175.38 ±0.8% | 207864.52 ±0.5% | 3.62 | 3.73 | 3.64 | 3.82 |
| Map put 10000 u64 | HashMap foldhash (Rust) | 57142.91 ±2.2% | 58121.37 ±2.3% | 56937.14 ±0.4% | 98112.39 ±0.6% | 96782.81 ±0.5% | 1.72 | 1.74 | 1.74 | 1.79 |
| Map put 10000 u64 | AutoArrayHashMap (Zig) | 56711.95 ±2.5% | 54282.85 ±2.2% | 57892.84 ±0.3% | 73247.82 ±2.6% | – | 1.29 | 1.42 | 1.25 | – |
| Mat4 product 1,024 pairs | cglm (C) | 3170.50 ±5.6% | 2953.48 ±1.6% | 3023.38 ±5.0% | 3037.07 ±9.2% | – | 0.958 | 1.02 | 0.985 | – |
| Mat4 product 1,024 pairs | glm (C++) | 2936.37 ±2.4% | 3014.38 ±1.9% | 2967.64 ±3.7% | 5489.49 ±3.1% | – | 1.87 | 1.85 | 1.87 | – |
| Mat4 product 1,024 pairs | glm SIMD (C++) | 2928.69 ±2.2% | 2920.61 ±2.6% | 2958.90 ±2.1% | 3407.87 ±3.6% | – | 1.16 | 1.2 | 1.15 | – |
| Mat4 product 1,024 pairs | DirectXMath (C++) | 2988.40 ±2.8% | 2902.06 ±3.6% | 2927.28 ±2.6% | 2993.64 ±3.1% | – | 1 | 1.01 | 1.01 | – |
| Mat4 product 1,024 pairs | glam (Rust) | 2999.50 ±3.4% | 2962.85 ±2.4% | 2946.00 ±2.1% | 2931.89 ±3.4% | 2857.74 ±2.7% | 0.977 | 0.973 | 0.981 | 0.97 |
| Mat4 transform 1,024 points | cglm (C) | 725.19 ±4.8% | 703.51 ±4.1% | 720.90 ±2.7% | 741.74 ±2.8% | – | 1.02 | 1.02 | 1.03 | – |
| Mat4 transform 1,024 points | glm (C++) | 714.90 ±1.9% | 700.30 ±2.0% | 747.71 ±5.4% | 1784.69 ±2.3% | – | 2.5 | 2.43 | 2.31 | – |
| Mat4 transform 1,024 points | glm SIMD (C++) | 718.75 ±2.3% | 709.56 ±2.6% | 712.80 ±2.7% | 1101.91 ±1.4% | – | 1.53 | 1.54 | 1.55 | – |
| Mat4 transform 1,024 points | DirectXMath (C++) | 717.05 ±3.5% | 706.92 ±3.3% | 739.31 ±3.2% | 887.31 ±3.8% | – | 1.24 | 1.23 | 1.27 | – |
| Mat4 transform 1,024 points | glam (Rust) | 716.15 ±2.0% | 720.43 ±2.4% | 708.02 ±2.2% | 700.58 ±1.9% | 698.47 ±1.5% | 0.978 | 0.974 | 0.978 | 0.983 |
| Mat4 inverse 1,024 | cglm (C) | 6401.06 ±4.8% | 6293.15 ±4.3% | 6238.44 ±2.1% | 7113.35 ±3.7% | – | 1.11 | 1.09 | 1.11 | – |
| Mat4 inverse 1,024 | glm (C++) | 6362.84 ±2.8% | 6181.00 ±1.0% | 6330.86 ±4.3% | 15428.20 ±2.4% | – | 2.42 | 2.38 | 2.36 | – |
| Mat4 inverse 1,024 | glm SIMD (C++) | 6271.12 ±1.5% | 6158.96 ±1.0% | 6346.42 ±1.0% | 6714.50 ±1.6% | – | 1.07 | 1.07 | 1.07 | – |
| Mat4 inverse 1,024 | DirectXMath (C++) | 6235.57 ±2.1% | 6230.61 ±2.1% | 6293.84 ±2.6% | 8825.04 ±2.4% | – | 1.42 | 1.41 | 1.41 | – |
| Mat4 inverse 1,024 | glam (Rust) | 6463.71 ±7.1% | 6292.49 ±3.2% | 6430.66 ±5.2% | 6816.69 ±5.6% | 6622.15 ±1.8% | 1.05 | 1.04 | 1.07 | 1.07 |
| Mat4 inverse affine 1,024 | glm (C++) | 3276.64 ±2.3% | 3238.57 ±3.1% | 3262.56 ±6.2% | 6132.15 ±2.5% | – | 1.87 | 1.87 | 1.87 | – |
| Mat4 inverse affine 1,024 | glm SIMD (C++) | 3292.57 ±1.7% | 3202.74 ±1.3% | 3276.40 ±2.0% | 5964.31 ±1.9% | – | 1.81 | 1.87 | 1.85 | – |
| Mat4 inverse affine 1,024 | glam (Rust) | 3302.57 ±1.6% | 3351.18 ±1.9% | 3258.57 ±1.9% | 4756.00 ±2.4% | 4641.38 ±1.8% | 1.44 | 1.44 | 1.45 | 1.44 |
| Mat4 inverse rigid 1,024 | cglm (C) | 1264.56 ±2.0% | 1244.43 ±0.7% | 1246.35 ±2.7% | 1806.19 ±2.1% | – | 1.43 | 1.41 | 1.43 | – |
| Mat4 transpose 1,024 | cglm (C) | 852.66 ±1.4% | 866.22 ±2.4% | 849.65 ±1.2% | 862.13 ±1.7% | – | 1.01 | 0.986 | 1.01 | – |
| Mat4 transpose 1,024 | glm (C++) | 881.19 ±2.6% | 866.05 ±1.9% | 868.68 ±2.7% | 1337.12 ±3.2% | – | 1.52 | 1.52 | 1.54 | – |
| Mat4 transpose 1,024 | glm SIMD (C++) | 877.64 ±1.5% | 883.73 ±2.8% | 849.78 ±1.5% | 1045.06 ±2.3% | – | 1.19 | 1.15 | 1.21 | – |
| Mat4 transpose 1,024 | DirectXMath (C++) | 864.11 ±1.7% | 879.91 ±1.4% | 879.62 ±3.2% | 1135.33 ±1.8% | – | 1.31 | 1.29 | 1.31 | – |
| Mat4 transpose 1,024 | glam (Rust) | 873.28 ±3.0% | 862.16 ±1.3% | 885.80 ±2.8% | 859.82 ±2.3% | 841.59 ±1.3% | 0.985 | 0.987 | 0.968 | 0.994 |
| Mat4 determinant 1,024 | cglm (C) | 1893.61 ±2.3% | 2021.13 ±1.7% | 2027.85 ±0.8% | 2361.30 ±2.2% | – | 1.25 | 1.23 | 1.22 | – |
| Mat4 determinant 1,024 | glm (C++) | 1922.53 ±2.0% | 2034.93 ±0.7% | 2059.25 ±5.7% | 1937.96 ±2.0% | – | 1.01 | 0.955 | 0.932 | – |
| Mat4 determinant 1,024 | glm SIMD (C++) | 1964.98 ±2.9% | 2022.68 ±3.7% | 2055.13 ±2.1% | 2585.72 ±2.3% | – | 1.32 | 1.28 | 1.26 | – |
| Mat4 determinant 1,024 | DirectXMath (C++) | 1945.03 ±2.9% | 2027.77 ±1.8% | 2031.45 ±1.3% | 2289.11 ±6.1% | – | 1.18 | 1.12 | 1.12 | – |
| Mat4 determinant 1,024 | glam (Rust) | 1948.99 ±2.2% | 2033.59 ±1.5% | 2034.25 ±1.4% | 2594.87 ±2.0% | 2571.38 ±0.9% | 1.33 | 1.25 | 1.24 | 1.28 |
| Mat3 inverse 1,024 | cglm (C) | 2675.58 ±2.3% | 2638.19 ±5.1% | 2661.50 ±6.7% | 2570.57 ±2.2% | – | 0.961 | 0.931 | 0.939 | – |
| Mat3 inverse 1,024 | glm (C++) | 2570.89 ±2.8% | 2688.86 ±2.0% | 2613.42 ±2.3% | 2515.27 ±1.8% | – | 0.978 | 0.946 | 0.958 | – |
| Mat3 inverse 1,024 | glm SIMD (C++) | 2640.79 ±3.0% | 2631.08 ±2.5% | 2635.94 ±1.9% | 2554.31 ±2.0% | – | 0.967 | 0.936 | 0.953 | – |
| Mat3 inverse 1,024 | glam (Rust) | 2630.36 ±3.9% | 2612.41 ±2.8% | 2688.89 ±5.7% | 2639.51 ±2.9% | 2662.31 ±1.6% | 1 | 1.03 | 1.02 | 1.01 |
| Quat product 1,024 pairs | cglm (C) | 1051.26 ±2.7% | 1073.05 ±2.8% | 1032.16 ±4.6% | 1108.74 ±3.2% | – | 1.05 | 1.02 | 1.05 | – |
| Quat product 1,024 pairs | glm (C++) | 1068.23 ±3.1% | 1069.90 ±3.4% | 1076.66 ±4.3% | 1212.27 ±3.1% | – | 1.13 | 1.14 | 1.13 | – |
| Quat product 1,024 pairs | glm SIMD (C++) | 1097.70 ±3.9% | 1066.56 ±2.6% | 1051.45 ±3.2% | 1218.65 ±2.9% | – | 1.11 | 1.13 | 1.14 | – |
| Quat product 1,024 pairs | DirectXMath (C++) | 1050.65 ±4.1% | 1054.07 ±1.8% | 1035.18 ±2.6% | 1165.31 ±2.4% | – | 1.11 | 1.13 | 1.14 | – |
| Quat product 1,024 pairs | glam (Rust) | 1029.80 ±5.2% | 1100.58 ±6.0% | 1060.87 ±1.4% | 1092.22 ±1.6% | 1063.46 ±1.4% | 1.06 | 0.991 | 1.02 | 1.03 |
| Quat rotate 1,024 points | cglm (C) | 1134.40 ±1.8% | 1130.60 ±3.3% | 1194.65 ±2.4% | 6560.50 ±1.1% | – | 5.78 | 5.8 | 5.59 | – |
| Quat rotate 1,024 points | glm (C++) | 1119.82 ±2.8% | 1152.70 ±3.2% | 1181.23 ±2.8% | 1222.33 ±3.4% | – | 1.09 | 1.1 | 1.07 | – |
| Quat rotate 1,024 points | glm SIMD (C++) | 1123.90 ±3.0% | 1116.64 ±3.0% | 1196.04 ±2.2% | 2462.51 ±3.5% | – | 2.19 | 2.18 | 1.96 | – |
| Quat rotate 1,024 points | DirectXMath (C++) | 1119.03 ±3.3% | 1155.02 ±2.3% | 1222.67 ±3.5% | 2693.45 ±2.9% | – | 2.41 | 2.37 | 2.23 | – |
| Quat rotate 1,024 points | glam (Rust) | 1120.57 ±1.8% | 1124.34 ±2.9% | 1215.96 ±3.3% | 2136.31 ±1.1% | 2143.29 ±2.4% | 1.91 | 1.92 | 1.81 | 1.95 |
| Quat to Mat4 1,024 | cglm (C) | 1510.32 ±1.9% | 1570.19 ±3.3% | 1558.67 ±2.9% | 5598.83 ±1.5% | – | 3.71 | 3.69 | 3.63 | – |
| Quat to Mat4 1,024 | glm (C++) | 1546.23 ±2.5% | 1502.90 ±2.3% | 1572.29 ±4.5% | 2491.76 ±2.4% | – | 1.61 | 1.64 | 1.64 | – |
| Quat to Mat4 1,024 | glm SIMD (C++) | 1553.43 ±1.6% | 1548.00 ±2.4% | 1558.03 ±3.6% | 2512.13 ±3.0% | – | 1.62 | 1.62 | 1.6 | – |
| Quat to Mat4 1,024 | DirectXMath (C++) | 1528.59 ±1.6% | 1521.81 ±2.7% | 1507.73 ±2.4% | 1755.26 ±2.5% | – | 1.15 | 1.12 | 1.14 | – |
| Quat to Mat4 1,024 | glam (Rust) | 1577.19 ±3.2% | 1538.22 ±3.0% | 1535.75 ±2.0% | 2851.01 ±2.7% | 2717.04 ±1.1% | 1.81 | 1.8 | 1.81 | 1.77 |
| Quat slerp 1,024 pairs | cglm (C) | 10495.94 ±4.2% | 10393.15 ±3.3% | 10433.58 ±2.8% | 12521.05 ±2.8% | – | 1.19 | 1.21 | 1.18 | – |
| Quat slerp 1,024 pairs | glm (C++) | 10632.02 ±3.2% | 10106.01 ±2.2% | 10249.26 ±3.2% | 14105.24 ±3.7% | – | 1.33 | 1.38 | 1.37 | – |
| Quat slerp 1,024 pairs | glm SIMD (C++) | 10187.42 ±2.3% | 10208.89 ±3.8% | 10246.18 ±3.9% | 13713.93 ±2.5% | – | 1.35 | 1.31 | 1.31 | – |
| Quat slerp 1,024 pairs | DirectXMath (C++) | 10385.27 ±1.8% | 10339.82 ±2.9% | 10374.19 ±1.2% | 26249.26 ±1.2% | – | 2.53 | 2.53 | 2.51 | – |
| Quat slerp 1,024 pairs | glam (Rust) | 10462.61 ±2.3% | 10245.46 ±1.9% | 10377.68 ±1.1% | 13246.37 ±2.6% | 13032.47 ±1.4% | 1.27 | 1.26 | 1.26 | 1.27 |
| Quat slerp_fast 1,024 pairs | cglm (C) | 5070.27 ±3.7% | 4910.47 ±2.2% | 4954.54 ±2.3% | 12383.71 ±3.2% | – | 2.44 | 2.49 | 2.46 | – |
| Quat slerp_fast 1,024 pairs | glm (C++) | 5092.71 ±5.7% | 4847.31 ±1.1% | 5005.83 ±3.5% | 14490.07 ±1.8% | – | 2.85 | 2.89 | 2.86 | – |
| Quat slerp_fast 1,024 pairs | glm SIMD (C++) | 5152.33 ±4.4% | 4916.84 ±1.6% | 4974.75 ±1.8% | 13846.11 ±3.1% | – | 2.69 | 2.75 | 2.71 | – |
| Quat slerp_fast 1,024 pairs | DirectXMath (C++) | 5116.80 ±2.6% | 4953.30 ±1.4% | 4988.76 ±1.2% | 27361.24 ±4.2% | – | 5.35 | 5.24 | 5.23 | – |
| Quat slerp_fast 1,024 pairs | glam (Rust) | 5466.28 ±4.5% | 5033.40 ±1.5% | 5081.04 ±10.1% | 14761.65 ±3.7% | 12957.74 ±1.0% | 2.7 | 2.62 | 2.72 | 2.61 |
| Vec3 normalize 1,024 | cglm (C) | 1899.25 ±5.1% | 1719.62 ±1.1% | 1743.78 ±2.5% | 1868.51 ±2.8% | – | 0.984 | 1.05 | 1.05 | – |
| Vec3 normalize 1,024 | glm (C++) | 1747.15 ±2.0% | 1725.69 ±0.9% | 1744.92 ±1.8% | 1795.04 ±1.2% | – | 1.03 | 1.03 | 1.03 | – |
| Vec3 normalize 1,024 | glm SIMD (C++) | 1747.55 ±1.4% | 1732.98 ±3.3% | 1767.19 ±1.8% | 1781.57 ±0.7% | – | 1.02 | 1.02 | 1.03 | – |
| Vec3 normalize 1,024 | DirectXMath (C++) | 1726.73 ±2.0% | 1703.27 ±1.5% | 1735.82 ±1.4% | 1828.84 ±1.8% | – | 1.06 | 1.04 | 1.04 | – |
| Vec3 normalize 1,024 | glam (Rust) | 1795.62 ±3.9% | 1720.50 ±1.5% | 1767.61 ±5.2% | 1781.62 ±2.4% | 1712.70 ±0.7% | 0.992 | 0.998 | 1.02 | 0.996 |
| Vec3 normalize_fast 1,024 | cglm (C) | 1041.47 ±1.9% | 1050.84 ±1.5% | 1074.15 ±4.7% | 1817.37 ±2.9% | – | 1.75 | 1.73 | 1.76 | – |
| Vec3 normalize_fast 1,024 | glm (C++) | 1054.09 ±1.4% | 1089.98 ±3.1% | 1153.36 ±9.0% | 1770.45 ±1.0% | – | 1.68 | 1.68 | 1.64 | – |
| Vec3 normalize_fast 1,024 | glm SIMD (C++) | 1060.93 ±1.8% | 1069.81 ±2.5% | 1060.15 ±1.9% | 1824.26 ±3.4% | – | 1.72 | 1.69 | 1.72 | – |
| Vec3 normalize_fast 1,024 | DirectXMath (C++) | 1062.33 ±3.4% | 1083.47 ±2.5% | 1086.56 ±2.3% | 1831.18 ±5.4% | – | 1.72 | 1.67 | 1.74 | – |
| Vec3 normalize_fast 1,024 | glam (Rust) | 1110.97 ±4.1% | 1078.12 ±2.2% | 1049.48 ±1.0% | 1778.27 ±2.2% | 1720.49 ±1.7% | 1.6 | 1.63 | 1.69 | 1.65 |
| Vec3 cross 1,024 pairs | cglm (C) | 553.79 ±0.4% | 557.79 ±2.4% | 565.51 ±2.2% | 835.48 ±1.9% | – | 1.51 | 1.47 | 1.55 | – |
| Vec3 cross 1,024 pairs | glm (C++) | 568.60 ±2.1% | 574.33 ±1.6% | 585.53 ±2.4% | 854.12 ±4.3% | – | 1.5 | 1.48 | 1.45 | – |
| Vec3 cross 1,024 pairs | glm SIMD (C++) | 562.49 ±1.8% | 572.01 ±1.3% | 566.47 ±2.4% | 905.03 ±1.7% | – | 1.61 | 1.62 | 1.59 | – |
| Vec3 cross 1,024 pairs | DirectXMath (C++) | 573.76 ±3.4% | 568.10 ±3.0% | 564.60 ±2.6% | 803.63 ±3.8% | – | 1.4 | 1.41 | 1.38 | – |
| Vec3 cross 1,024 pairs | glam (Rust) | 582.30 ±2.8% | 579.45 ±3.0% | 575.72 ±2.6% | 574.41 ±1.9% | 551.73 ±1.1% | 0.986 | 1.01 | 0.992 | 0.998 |
| Rotation from axis and angle 1,024 | cglm (C) | 6018.90 ±2.7% | 6155.61 ±3.0% | 5725.22 ±2.2% | 9133.04 ±1.0% | – | 1.52 | 1.53 | 1.64 | – |
| Rotation from axis and angle 1,024 | glm (C++) | 6226.65 ±2.9% | 6265.13 ±2.8% | 5890.84 ±2.0% | 13569.81 ±1.9% | – | 2.18 | 2.22 | 2.29 | – |
| Rotation from axis and angle 1,024 | glm SIMD (C++) | 6173.69 ±3.0% | 6258.55 ±2.6% | 5724.33 ±1.5% | 11556.61 ±2.9% | – | 1.87 | 1.91 | 1.99 | – |
| Rotation from axis and angle 1,024 | DirectXMath (C++) | 6235.49 ±1.5% | 6173.19 ±1.9% | 5716.58 ±2.2% | 8753.49 ±1.9% | – | 1.4 | 1.4 | 1.61 | – |
| Rotation from axis and angle 1,024 | glam (Rust) | 6121.75 ±2.4% | 6091.05 ±1.1% | 6284.15 ±9.4% | 7798.05 ±2.9% | 7608.42 ±1.3% | 1.27 | 1.27 | 1.29 | 1.27 |
| Look-at 1,024 cameras | cglm (C) | 5921.14 ±8.0% | 5577.77 ±1.0% | 6182.81 ±5.6% | 6374.01 ±5.0% | – | 1.08 | 1.13 | 1.06 | – |
| Look-at 1,024 cameras | glm (C++) | 5726.21 ±6.3% | 5584.14 ±6.6% | 6067.87 ±6.6% | 12731.52 ±5.1% | – | 2.22 | 2.21 | 2.19 | – |
| Look-at 1,024 cameras | glm SIMD (C++) | 5680.67 ±6.7% | 5548.52 ±1.5% | 6392.34 ±2.9% | 12952.43 ±3.0% | – | 2.28 | 2.31 | 2.3 | – |
| Look-at 1,024 cameras | DirectXMath (C++) | 5749.22 ±5.4% | 5585.16 ±2.1% | 6451.48 ±4.4% | 13563.33 ±3.0% | – | 2.36 | 2.41 | 2.43 | – |
| Look-at 1,024 cameras | glam (Rust) | 5631.65 ±1.6% | 5606.61 ±3.2% | 6506.36 ±2.1% | 13208.79 ±2.1% | 13399.94 ±2.3% | 2.35 | 2.37 | 2.37 | 2.42 |
| Perspective 1,024 projections | cglm (C) | 2488.12 ±2.8% | 2435.43 ±1.5% | 2564.20 ±4.0% | 9195.06 ±2.4% | – | 3.7 | 3.81 | 3.78 | – |
| Perspective 1,024 projections | glm (C++) | 2435.69 ±1.9% | 2422.98 ±1.6% | 2422.07 ±1.8% | 9232.82 ±2.5% | – | 3.79 | 3.82 | 3.86 | – |
| Perspective 1,024 projections | glm SIMD (C++) | 2412.38 ±1.6% | 2418.41 ±2.2% | 2440.09 ±4.0% | 9295.01 ±2.0% | – | 3.85 | 3.86 | 3.84 | – |
| Perspective 1,024 projections | DirectXMath (C++) | 2453.10 ±1.8% | 2479.78 ±3.0% | 2480.91 ±1.8% | 5246.60 ±1.7% | – | 2.14 | 2.18 | 2.19 | – |
| Perspective 1,024 projections | glam (Rust) | 2476.26 ±3.7% | 2478.07 ±2.0% | 2564.59 ±1.7% | 3990.45 ±2.0% | 3911.45 ±1.8% | 1.61 | 1.61 | 1.57 | 1.65 |
| Vec4 sincos 1,024 | glm (C++) | 675.54 ±2.7% | 696.87 ±2.0% | 728.86 ±3.7% | 4797.99 ±1.7% | – | 7.1 | 6.95 | 7.11 | – |
| Vec4 sincos 1,024 | glm SIMD (C++) | 671.00 ±0.7% | 706.18 ±2.3% | 712.00 ±3.8% | 4880.54 ±2.1% | – | 7.27 | 7.02 | 6.84 | – |
| Vec4 sincos 1,024 | DirectXMath (C++) | 695.30 ±8.6% | 715.39 ±2.5% | 716.87 ±2.9% | 1448.78 ±11.2% | – | 2.08 | 1.98 | 2.01 | – |
| Vec4 sincos_fast 1,024 | glm (C++) | 616.77 ±2.5% | 637.12 ±2.6% | 666.88 ±3.8% | 4814.52 ±1.9% | – | 7.81 | 7.69 | 7.8 | – |
| Vec4 sincos_fast 1,024 | glm SIMD (C++) | 617.53 ±1.4% | 629.44 ±3.0% | 657.99 ±2.5% | 4890.10 ±1.7% | – | 7.92 | 7.7 | 7.81 | – |
| Vec4 sincos_fast 1,024 | DirectXMath (C++) | 617.82 ±1.6% | 639.15 ±2.8% | 653.11 ±3.0% | 1011.75 ±2.2% | – | 1.64 | 1.65 | 1.68 | – |
| Mat4d product 1,024 pairs | glm (C++) | 5075.13 ±2.2% | 5123.03 ±2.8% | 5333.79 ±4.0% | 8279.32 ±2.9% | – | 1.63 | 1.63 | 1.63 | – |
| Mat4d product 1,024 pairs | glm SIMD (C++) | 4975.37 ±2.7% | 5183.41 ±3.2% | 5035.03 ±1.7% | 8098.72 ±2.1% | – | 1.63 | 1.61 | 1.59 | – |
| Mat4d product 1,024 pairs | glam (Rust) | 5065.38 ±2.2% | 5218.68 ±3.9% | 5011.76 ±2.3% | 6408.16 ±1.1% | 6274.60 ±1.7% | 1.27 | 1.26 | 1.29 | 1.27 |
| Mat4d transform 1,024 points | glm (C++) | 1224.64 ±1.0% | 1301.82 ±5.6% | 1263.97 ±0.7% | 1709.41 ±2.1% | – | 1.4 | 1.33 | 1.35 | – |
| Mat4d transform 1,024 points | glm SIMD (C++) | 1226.02 ±2.5% | 1260.05 ±2.1% | 1285.90 ±2.8% | 1656.17 ±1.3% | – | 1.35 | 1.27 | 1.22 | – |
| Mat4d transform 1,024 points | glam (Rust) | 1251.98 ±2.1% | 1233.33 ±2.8% | 1307.07 ±2.0% | 1204.12 ±3.8% | 1779.94 ±2.0% | 0.962 | 1 | 0.953 | 1.47 |
| Mat4d inverse 1,024 | glm (C++) | 10231.35 ±3.4% | 10290.39 ±2.4% | 10593.49 ±3.5% | 17367.28 ±2.8% | – | 1.7 | 1.69 | 1.7 | – |
| Mat4d inverse 1,024 | glm SIMD (C++) | 10315.33 ±2.9% | 10268.81 ±1.8% | 10476.44 ±6.4% | 17581.70 ±2.5% | – | 1.7 | 1.69 | 1.71 | – |
| Mat4d inverse 1,024 | glam (Rust) | 10426.86 ±2.7% | 10384.82 ±2.8% | 10255.89 ±3.6% | 9019.70 ±3.4% | 8926.15 ±1.5% | 0.865 | 0.878 | 0.907 | 0.866 |
| Mat4d inverse affine 1,024 | glm (C++) | 5312.47 ±2.6% | 5082.57 ±3.3% | 5179.80 ±2.1% | 6018.29 ±3.5% | – | 1.13 | 1.17 | 1.18 | – |
| Mat4d inverse affine 1,024 | glm SIMD (C++) | 5219.20 ±4.9% | 5144.75 ±2.0% | 5187.37 ±2.8% | 6110.63 ±2.9% | – | 1.17 | 1.16 | 1.17 | – |
| Mat4d inverse affine 1,024 | glam (Rust) | 5453.95 ±3.2% | 5298.00 ±2.8% | 5415.64 ±5.6% | 3950.93 ±1.9% | 3835.99 ±0.8% | 0.724 | 0.73 | 0.742 | 0.749 |
| Mat4d transpose 1,024 | glm (C++) | 1670.26 ±3.4% | 1634.88 ±2.3% | 1665.66 ±2.9% | 3256.77 ±2.4% | – | 1.95 | 1.96 | 2 | – |
| Mat4d transpose 1,024 | glm SIMD (C++) | 1641.65 ±4.3% | 1645.71 ±2.2% | 1715.28 ±3.4% | 3284.75 ±2.5% | – | 2 | 1.96 | 1.92 | – |
| Mat4d transpose 1,024 | glam (Rust) | 1690.96 ±3.0% | 1691.85 ±1.9% | 1712.38 ±3.0% | 3314.56 ±1.3% | 3255.71 ±1.2% | 1.96 | 1.9 | 1.92 | 1.94 |
| Mat4d determinant 1,024 | glm (C++) | 2410.04 ±4.4% | 2409.92 ±3.2% | 2554.87 ±2.0% | 2258.71 ±2.7% | – | 0.937 | 0.926 | 0.878 | – |
| Mat4d determinant 1,024 | glm SIMD (C++) | 2435.70 ±3.2% | 2368.22 ±2.5% | 2580.67 ±3.8% | 2246.63 ±3.0% | – | 0.922 | 0.927 | 0.88 | – |
| Mat4d determinant 1,024 | glam (Rust) | 2428.51 ±2.0% | 2440.07 ±2.3% | 2664.93 ±2.0% | 2262.74 ±2.0% | 2273.50 ±1.2% | 0.932 | 0.934 | 0.876 | 0.938 |
| Mat3d inverse 1,024 | glm (C++) | 3378.09 ±2.7% | 3335.20 ±5.1% | 3382.01 ±1.9% | 2762.28 ±4.1% | – | 0.818 | 0.818 | 0.827 | – |
| Mat3d inverse 1,024 | glm SIMD (C++) | 3368.80 ±3.3% | 3332.07 ±3.0% | 3364.98 ±2.6% | 2744.15 ±1.8% | – | 0.815 | 0.814 | 0.802 | – |
| Mat3d inverse 1,024 | glam (Rust) | 3323.82 ±1.8% | 3297.30 ±2.4% | 3347.31 ±5.5% | 2614.07 ±2.8% | 2589.30 ±1.3% | 0.786 | 0.792 | 0.768 | 0.781 |
| Quatd product 1,024 pairs | glm (C++) | 1479.62 ±2.1% | 1500.06 ±1.3% | 1493.42 ±6.3% | 1363.73 ±3.2% | – | 0.922 | 0.912 | 0.931 | – |
| Quatd product 1,024 pairs | glm SIMD (C++) | 1473.52 ±2.6% | 1484.48 ±4.0% | 1501.05 ±2.5% | 1375.93 ±2.2% | – | 0.934 | 0.929 | 0.902 | – |
| Quatd product 1,024 pairs | glam (Rust) | 1492.88 ±2.9% | 1486.18 ±1.9% | 1511.73 ±3.0% | 1426.83 ±2.1% | 1391.77 ±1.3% | 0.956 | 0.979 | 0.929 | 0.959 |
| Quatd rotate 1,024 points | glm (C++) | 1903.77 ±1.3% | 1915.66 ±1.8% | 2107.51 ±3.0% | 2063.61 ±2.1% | – | 1.08 | 1.08 | 0.984 | – |
| Quatd rotate 1,024 points | glm SIMD (C++) | 1926.47 ±3.5% | 1873.79 ±3.3% | 2483.38 ±4.5% | 2040.73 ±2.4% | – | 1.06 | 1.11 | 0.976 | – |
| Quatd rotate 1,024 points | glam (Rust) | 1901.13 ±0.9% | 1882.03 ±2.5% | 2076.11 ±2.0% | 1749.85 ±2.2% | 2473.25 ±2.5% | 0.92 | 0.934 | 0.837 | 1.31 |
| Quatd to Mat4d 1,024 | glm (C++) | 2152.68 ±1.8% | 2120.19 ±3.6% | 2103.50 ±4.3% | 2611.60 ±3.0% | – | 1.21 | 1.24 | 1.23 | – |
| Quatd to Mat4d 1,024 | glm SIMD (C++) | 2178.34 ±2.0% | 2096.48 ±3.2% | 2089.53 ±3.2% | 2679.21 ±4.0% | – | 1.23 | 1.22 | 1.23 | – |
| Quatd to Mat4d 1,024 | glam (Rust) | 2169.59 ±3.7% | 2053.92 ±3.4% | 2114.47 ±2.2% | 2247.22 ±1.1% | 2243.94 ±1.0% | 1.04 | 1.06 | 1.03 | 1.1 |
| Quatd slerp 1,024 pairs | glm (C++) | 20796.76 ±2.5% | 20660.26 ±3.1% | 20219.78 ±4.5% | 23639.27 ±3.0% | – | 1.14 | 1.17 | 1.13 | – |
| Quatd slerp 1,024 pairs | glm SIMD (C++) | 20360.22 ±1.3% | 20103.26 ±2.2% | 20172.96 ±1.9% | 23465.92 ±3.5% | – | 1.15 | 1.15 | 1.18 | – |
| Quatd slerp 1,024 pairs | glam (Rust) | 21159.89 ±2.0% | 21036.05 ±4.3% | 20037.20 ±1.9% | 24048.90 ±1.9% | 23765.28 ±1.7% | 1.14 | 1.16 | 1.17 | 1.2 |
| Quatd slerp_fast 1,024 pairs | glm (C++) | 5841.01 ±2.1% | 6075.53 ±4.7% | 5919.66 ±2.3% | 23915.46 ±2.7% | – | 4.09 | 3.96 | 3.92 | – |
| Quatd slerp_fast 1,024 pairs | glm SIMD (C++) | 5825.97 ±1.8% | 5890.48 ±2.2% | 5962.43 ±1.7% | 22743.43 ±1.2% | – | 3.9 | 3.95 | 4 | – |
| Quatd slerp_fast 1,024 pairs | glam (Rust) | 5970.91 ±3.4% | 5784.13 ±1.2% | 5982.67 ±2.5% | 25031.86 ±3.2% | 23696.32 ±1.6% | 4.19 | 4.09 | 4.03 | 4.1 |
| Vec3d normalize 1,024 | glm (C++) | 3869.84 ±1.5% | 3945.33 ±3.0% | 3881.20 ±1.4% | 2872.26 ±3.0% | – | 0.742 | 0.74 | 0.747 | – |
| Vec3d normalize 1,024 | glm SIMD (C++) | 4026.73 ±4.1% | 3936.13 ±3.9% | 3839.85 ±1.5% | 2949.37 ±3.8% | – | 0.732 | 0.736 | 0.746 | – |
| Vec3d normalize 1,024 | glam (Rust) | 3990.39 ±1.0% | 3836.11 ±0.6% | 4052.11 ±4.8% | 1491.16 ±1.1% | 2824.42 ±0.9% | 0.374 | 0.375 | 0.366 | 0.738 |
| Vec3d normalize_fast 1,024 | glm (C++) | 2790.45 ±7.0% | 2658.14 ±1.0% | 2776.10 ±6.0% | 2966.70 ±4.4% | – | 1.06 | 1.07 | 1.09 | – |
| Vec3d normalize_fast 1,024 | glm SIMD (C++) | 2690.39 ±2.2% | 2650.89 ±1.1% | 2678.68 ±1.7% | 2888.17 ±2.0% | – | 1.07 | 1.08 | 1.07 | – |
| Vec3d normalize_fast 1,024 | glam (Rust) | 2706.97 ±2.2% | 2730.05 ±5.6% | 2701.46 ±2.7% | 1479.76 ±2.3% | 2823.87 ±0.8% | 0.547 | 0.549 | 0.558 | 1.07 |
| Vec3d cross 1,024 pairs | glm (C++) | 858.64 ±2.4% | 844.48 ±1.4% | 856.94 ±3.0% | 661.66 ±4.4% | – | 0.771 | 0.787 | 0.797 | – |
| Vec3d cross 1,024 pairs | glm SIMD (C++) | 865.93 ±1.7% | 867.29 ±2.2% | 845.98 ±0.3% | 668.71 ±2.1% | – | 0.772 | 0.755 | 0.78 | – |
| Vec3d cross 1,024 pairs | glam (Rust) | 859.42 ±2.5% | 852.86 ±2.5% | 846.60 ±0.9% | 670.68 ±2.5% | 657.05 ±1.2% | 0.78 | 0.775 | 0.777 | 0.784 |
| Rotation in double from axis and angle 1,024 | glm (C++) | 10553.58 ±2.6% | 10595.52 ±3.3% | 10563.16 ±3.2% | 19363.95 ±2.5% | – | 1.83 | 1.83 | 1.86 | – |
| Rotation in double from axis and angle 1,024 | glm SIMD (C++) | 10594.47 ±4.4% | 10281.53 ±2.6% | 10398.94 ±1.7% | 19867.21 ±1.9% | – | 1.88 | 1.88 | 1.87 | – |
| Rotation in double from axis and angle 1,024 | glam (Rust) | 10446.87 ±1.5% | 10583.62 ±2.6% | 10737.51 ±3.6% | 10980.77 ±3.1% | 10858.10 ±1.3% | 1.05 | 1.06 | 1.03 | 1.06 |
| Look-at in double 1,024 cameras | glm (C++) | 9002.35 ±1.6% | 8874.68 ±0.8% | 8900.28 ±1.9% | 14318.50 ±1.8% | – | 1.59 | 1.6 | 1.6 | – |
| Look-at in double 1,024 cameras | glm SIMD (C++) | 8937.93 ±3.9% | 8912.08 ±0.8% | 9330.96 ±4.7% | 14297.92 ±2.9% | – | 1.6 | 1.59 | 1.56 | – |
| Look-at in double 1,024 cameras | glam (Rust) | 9111.25 ±4.5% | 9159.29 ±5.2% | 9108.48 ±2.8% | 7338.72 ±3.3% | 7184.56 ±1.5% | 0.805 | 0.805 | 0.818 | 0.815 |
| Perspective in double 1,024 projections | glm (C++) | 2922.98 ±2.8% | 2833.12 ±2.9% | 2959.36 ±4.0% | 10172.19 ±3.5% | – | 3.48 | 3.65 | 3.42 | – |
| Perspective in double 1,024 projections | glm SIMD (C++) | 2821.60 ±3.6% | 2914.32 ±1.7% | 2959.11 ±1.4% | 9921.71 ±2.0% | – | 3.52 | 3.59 | 3.36 | – |
| Perspective in double 1,024 projections | glam (Rust) | 2829.01 ±2.6% | 2870.82 ±1.5% | 3214.27 ±4.4% | 9195.11 ±1.7% | 8911.79 ±1.9% | 3.25 | 3.15 | 2.9 | 3.16 |
| Vec4d sincos 1,024 | glm (C++) | 1839.16 ±1.1% | 1890.30 ±2.3% | 1859.94 ±1.8% | 13519.20 ±1.1% | – | 7.35 | 7.18 | 7.45 | – |
| Vec4d sincos 1,024 | glm SIMD (C++) | 1894.86 ±1.1% | 1906.81 ±2.2% | 1867.01 ±1.2% | 13704.68 ±2.8% | – | 7.23 | 7.22 | 7.37 | – |
| Vec4d sincos_fast 1,024 | glm (C++) | 904.40 ±2.6% | 909.69 ±1.8% | 862.96 ±1.6% | 13961.32 ±3.2% | – | 15.4 | 14.9 | 15.7 | – |
| Vec4d sincos_fast 1,024 | glm SIMD (C++) | 877.00 ±3.1% | 959.33 ±3.8% | 908.03 ±1.5% | 13650.25 ±1.7% | – | 15.6 | 14.8 | 15.7 | – |
| Vec3 normalize_all 1,024 | cglm (C) | 401.17 ±1.4% | 406.16 ±2.8% | 410.92 ±4.5% | 1838.94 ±2.2% | – | 4.58 | 4.55 | 4.48 | – |
| Vec3 normalize_all 1,024 | glm (C++) | 402.08 ±4.7% | 411.57 ±5.9% | 414.03 ±5.4% | 1825.53 ±4.1% | – | 4.54 | 4.43 | 4.38 | – |
| Vec3 normalize_all 1,024 | glm SIMD (C++) | 409.91 ±3.6% | 398.08 ±0.7% | 406.04 ±3.7% | 1852.53 ±4.7% | – | 4.52 | 4.48 | 4.51 | – |
| Vec3 normalize_all 1,024 | DirectXMath (C++) | 405.52 ±4.0% | 400.60 ±1.7% | 408.60 ±5.7% | 1832.98 ±7.6% | – | 4.52 | 4.54 | 4.5 | – |
| Vec3 normalize_all 1,024 | glam Vec3 (Rust) | 402.58 ±1.4% | 393.90 ±1.0% | 412.92 ±2.6% | 839.76 ±1.9% | 855.06 ±7.7% | 2.09 | 2.11 | 2.09 | 2.09 |
| Vec3 normalize_all 1,024 | glam Vec3A (Rust) | 410.28 ±4.1% | 394.32 ±1.5% | 410.68 ±6.4% | 1751.70 ±3.0% | 1755.97 ±1.3% | 4.27 | 4.35 | 4.32 | 4.42 |
| Vec3 normalize_all_fast 1,024 | cglm (C) | 323.94 ±1.9% | 336.30 ±4.8% | 339.25 ±4.1% | 1850.26 ±1.2% | – | 5.71 | 5.57 | 5.5 | – |
| Vec3 normalize_all_fast 1,024 | glm (C++) | 321.81 ±2.1% | 325.87 ±2.4% | 344.19 ±6.0% | 1785.94 ±1.6% | – | 5.55 | 5.46 | 5.48 | – |
| Vec3 normalize_all_fast 1,024 | glm SIMD (C++) | 323.89 ±7.3% | 322.43 ±2.3% | 330.04 ±2.0% | 1827.82 ±4.1% | – | 5.64 | 5.61 | 5.57 | – |
| Vec3 normalize_all_fast 1,024 | DirectXMath (C++) | 323.72 ±1.7% | 321.29 ±1.1% | 329.41 ±2.3% | 1792.51 ±1.1% | – | 5.54 | 5.55 | 5.58 | – |
| Vec3 normalize_all_fast 1,024 | glam Vec3 (Rust) | 324.93 ±4.8% | 336.15 ±5.4% | 370.27 ±6.5% | 828.25 ±1.6% | 830.08 ±0.7% | 2.55 | 2.54 | 2.45 | 2.57 |
| Vec3 normalize_all_fast 1,024 | glam Vec3A (Rust) | 324.33 ±1.2% | 323.68 ±1.2% | 325.54 ±4.5% | 1719.65 ±0.4% | 1774.18 ±1.6% | 5.3 | 5.3 | 5.38 | 5.5 |
| Vec3 length_all 1,024 | cglm (C) | 157.01 ±2.0% | 158.34 ±1.6% | 169.86 ±8.2% | 418.97 ±1.9% | – | 2.67 | 2.6 | 2.57 | – |
| Vec3 length_all 1,024 | glm (C++) | 159.52 ±4.8% | 165.90 ±3.9% | 159.88 ±2.8% | 421.60 ±4.6% | – | 2.64 | 2.5 | 2.62 | – |
| Vec3 length_all 1,024 | glm SIMD (C++) | 157.98 ±1.8% | 159.54 ±3.9% | 165.41 ±3.9% | 422.24 ±3.5% | – | 2.67 | 2.56 | 2.56 | – |
| Vec3 length_all 1,024 | DirectXMath (C++) | 161.22 ±2.1% | 163.26 ±5.0% | 165.44 ±6.2% | 1060.47 ±2.0% | – | 6.58 | 6.93 | 6.71 | – |
| Vec3 length_all 1,024 | glam Vec3 (Rust) | 158.35 ±1.5% | 159.11 ±1.6% | 160.23 ±2.3% | 415.74 ±2.5% | 400.03 ±1.2% | 2.63 | 2.54 | 2.52 | 2.55 |
| Vec3 length_all 1,024 | glam Vec3A (Rust) | 159.92 ±1.8% | 159.85 ±2.1% | 171.32 ±4.9% | 1049.31 ±1.3% | 1045.60 ±1.5% | 6.56 | 6.55 | 6.42 | 6.59 |
| Mat4 transform_points 1,024 | cglm (C) | 303.58 ±3.2% | 296.64 ±1.8% | 305.25 ±2.0% | 769.00 ±2.8% | – | 2.53 | 2.54 | 2.51 | – |
| Mat4 transform_points 1,024 | glm (C++) | 301.84 ±2.4% | 297.08 ±2.3% | 311.77 ±5.4% | 917.69 ±1.9% | – | 3.04 | 3.18 | 3.11 | – |
| Mat4 transform_points 1,024 | glm SIMD (C++) | 297.40 ±5.2% | 296.53 ±2.9% | 311.76 ±2.5% | 605.30 ±1.3% | – | 2.04 | 2.01 | 1.96 | – |
| Mat4 transform_points 1,024 | DirectXMath (C++) | 341.01 ±8.3% | 300.95 ±2.9% | 310.20 ±1.5% | 767.60 ±2.1% | – | 2.25 | 2.37 | 2.33 | – |
| Mat4 transform_points 1,024 | glam Vec3 (Rust) | 298.14 ±2.5% | 301.59 ±3.1% | 305.13 ±2.9% | 740.80 ±3.2% | 726.77 ±0.6% | 2.48 | 2.41 | 2.38 | 2.4 |
| Mat4 transform_points 1,024 | glam Vec3A (Rust) | 305.68 ±3.4% | 303.01 ±2.8% | 302.79 ±1.7% | 612.90 ±6.6% | 598.77 ±1.1% | 2.01 | 2.03 | 1.99 | 1.96 |
| Mat3 transform_all 1,024 | cglm (C) | 267.67 ±4.8% | 257.96 ±2.3% | 256.31 ±0.8% | 732.61 ±8.2% | – | 2.74 | 2.66 | 2.68 | – |
| Mat3 transform_all 1,024 | glm (C++) | 271.08 ±3.3% | 262.62 ±2.0% | 258.16 ±1.6% | 825.11 ±2.2% | – | 3.04 | 3.07 | 3.1 | – |
| Mat3 transform_all 1,024 | glm SIMD (C++) | 272.43 ±3.9% | 264.70 ±1.4% | 261.17 ±2.6% | 916.41 ±6.0% | – | 3.36 | 3.27 | 3.35 | – |
| Mat3 transform_all 1,024 | DirectXMath (C++) | 274.14 ±2.1% | 268.71 ±2.4% | 292.60 ±6.6% | 676.84 ±3.0% | – | 2.47 | 2.48 | 2.52 | – |
| Mat3 transform_all 1,024 | glam Vec3 (Rust) | 267.93 ±2.2% | 260.82 ±2.9% | 262.26 ±2.7% | 690.29 ±4.3% | 687.14 ±0.8% | 2.58 | 2.65 | 2.67 | 2.66 |
| Mat3 transform_all 1,024 | glam Vec3A (Rust) | 269.08 ±2.6% | 268.78 ±1.8% | 260.71 ±2.2% | 526.60 ±1.5% | 502.28 ±2.0% | 1.96 | 1.9 | 1.95 | 1.96 |
| Mat4 transform_all 1,024 | cglm (C) | 360.17 ±1.9% | 350.72 ±1.4% | 359.85 ±2.8% | 733.80 ±2.8% | – | 2.04 | 2.01 | 2.04 | – |
| Mat4 transform_all 1,024 | glm (C++) | 365.49 ±3.6% | 351.16 ±2.8% | 359.68 ±5.3% | 1207.30 ±3.1% | – | 3.3 | 3.45 | 3.36 | – |
| Mat4 transform_all 1,024 | glm SIMD (C++) | 381.29 ±4.5% | 356.33 ±2.2% | 387.74 ±6.4% | 750.60 ±6.6% | – | 1.97 | 2.01 | 1.85 | – |
| Mat4 transform_all 1,024 | DirectXMath (C++) | 361.59 ±1.3% | 351.27 ±1.9% | 368.95 ±4.3% | 786.82 ±2.4% | – | 2.18 | 2.16 | 2.09 | – |
| Mat4 transform_all 1,024 | glam (Rust) | 359.97 ±2.1% | 351.90 ±1.9% | 354.74 ±1.7% | 709.11 ±4.0% | 704.26 ±5.1% | 1.97 | 2 | 2.02 | 2 |
| Mat4 transform_matrices 1,024 | cglm (C) | 1444.67 ±5.6% | 1432.38 ±3.0% | 1417.28 ±1.9% | 2891.16 ±4.7% | – | 2 | 1.94 | 1.95 | – |
| Mat4 transform_matrices 1,024 | glm (C++) | 1461.68 ±7.2% | 1405.50 ±2.8% | 1416.80 ±2.6% | 5135.10 ±7.3% | – | 3.51 | 3.57 | 3.46 | – |
| Mat4 transform_matrices 1,024 | glm SIMD (C++) | 1414.17 ±1.7% | 1409.41 ±3.1% | 1397.21 ±3.1% | 3112.59 ±1.9% | – | 2.2 | 2.19 | 2.2 | – |
| Mat4 transform_matrices 1,024 | DirectXMath (C++) | 1415.00 ±3.1% | 1416.74 ±2.0% | 1407.25 ±4.0% | 2820.83 ±4.2% | – | 1.99 | 2.08 | 2.04 | – |
| Mat4 transform_matrices 1,024 | glam (Rust) | 1446.00 ±2.7% | 1420.14 ±2.5% | 1422.65 ±7.8% | 2848.34 ±3.9% | 2754.73 ±4.5% | 1.97 | 2.01 | 1.98 | 1.99 |
| Mat4 affine_all 1,024 | cglm (C) | 1174.58 ±2.9% | 1188.61 ±3.8% | 1153.06 ±2.0% | 8198.37 ±3.1% | – | 6.98 | 6.86 | 7.04 | – |
| Mat4 affine_all 1,024 | glm (C++) | 1151.32 ±3.1% | 1198.08 ±1.9% | 1173.49 ±2.7% | 3532.26 ±3.2% | – | 3.07 | 3.05 | 3.07 | – |
| Mat4 affine_all 1,024 | glm SIMD (C++) | 1174.73 ±2.3% | 1173.84 ±5.3% | 1157.48 ±2.0% | 3659.55 ±3.4% | – | 3.12 | 3.15 | 3.11 | – |
| Mat4 affine_all 1,024 | DirectXMath (C++) | 1154.36 ±1.5% | 1161.54 ±1.5% | 1154.91 ±2.3% | 5451.67 ±1.5% | – | 4.72 | 4.57 | 4.71 | – |
| Mat4 affine_all 1,024 | glam (Rust) | 1179.41 ±2.6% | 1175.54 ±3.7% | 1152.52 ±2.2% | 3508.87 ±3.0% | 3380.55 ±1.5% | 2.98 | 2.85 | 2.92 | 2.93 |
| Vec3d normalize_all 1,024 | glm (C++) | 1278.48 ±2.2% | 1250.89 ±1.9% | 1243.21 ±0.9% | 1477.60 ±3.5% | – | 1.16 | 1.18 | 1.15 | – |
| Vec3d normalize_all 1,024 | glm SIMD (C++) | 1263.23 ±2.4% | 1273.32 ±2.6% | 1241.79 ±1.4% | 1463.29 ±4.2% | – | 1.16 | 1.17 | 1.15 | – |
| Vec3d normalize_all 1,024 | glam Vec3 (Rust) | 1333.42 ±2.8% | 1251.01 ±2.7% | 1266.35 ±5.6% | 1476.92 ±2.8% | 1443.33 ±1.1% | 1.11 | 1.15 | 1.15 | 1.16 |
| Vec3d normalize_all_fast 1,024 | glm (C++) | 1064.57 ±5.3% | 965.53 ±3.1% | 972.03 ±7.8% | 1590.43 ±3.3% | – | 1.49 | 1.53 | 1.53 | – |
| Vec3d normalize_all_fast 1,024 | glm SIMD (C++) | 1023.33 ±5.9% | 938.92 ±0.9% | 1105.39 ±3.9% | 1540.12 ±5.2% | – | 1.51 | 1.53 | 1.51 | – |
| Vec3d normalize_all_fast 1,024 | glam Vec3 (Rust) | 1075.54 ±7.6% | 970.33 ±2.8% | 952.32 ±4.2% | 1618.98 ±8.1% | 1440.26 ±0.9% | 1.51 | 1.53 | 1.51 | 1.53 |
| Vec3d length_all 1,024 | glm (C++) | 554.00 ±4.3% | 566.01 ±1.6% | 476.20 ±9.2% | 1080.72 ±5.6% | – | 1.95 | 1.97 | 1.98 | – |
| Vec3d length_all 1,024 | glm SIMD (C++) | 529.25 ±5.0% | 478.77 ±2.5% | 494.07 ±6.6% | 1011.63 ±4.5% | – | 1.91 | 1.95 | 1.96 | – |
| Vec3d length_all 1,024 | glam Vec3 (Rust) | 488.74 ±5.0% | 473.33 ±1.4% | 474.96 ±2.4% | 966.43 ±3.8% | 948.13 ±2.8% | 1.98 | 1.98 | 1.98 | 1.96 |
| Mat4d transform_points 1,024 | glm (C++) | 511.66 ±1.9% | 503.37 ±1.4% | 501.76 ±1.0% | 948.87 ±2.5% | – | 1.85 | 1.84 | 1.85 | – |
| Mat4d transform_points 1,024 | glm SIMD (C++) | 507.00 ±2.6% | 503.97 ±1.8% | 509.85 ±1.0% | 847.08 ±2.3% | – | 1.67 | 1.67 | 1.68 | – |
| Mat4d transform_points 1,024 | glam Vec3 (Rust) | 513.74 ±1.7% | 504.81 ±2.6% | 504.81 ±1.6% | 956.54 ±2.5% | 882.02 ±1.7% | 1.86 | 1.85 | 1.88 | 1.78 |
| Mat3d transform_all 1,024 | glm (C++) | 487.92 ±1.8% | 473.53 ±2.2% | 473.88 ±1.5% | 776.73 ±2.1% | – | 1.59 | 1.57 | 1.59 | – |
| Mat3d transform_all 1,024 | glm SIMD (C++) | 477.62 ±3.0% | 469.36 ±1.1% | 469.43 ±0.8% | 718.45 ±3.6% | – | 1.5 | 1.53 | 1.51 | – |
| Mat3d transform_all 1,024 | glam Vec3 (Rust) | 485.82 ±2.6% | 476.71 ±1.7% | 470.06 ±1.6% | 773.53 ±1.1% | 725.54 ±1.2% | 1.59 | 1.59 | 1.63 | 1.56 |
| Mat4d transform_all 1,024 | glm (C++) | 555.17 ±2.0% | 555.33 ±4.2% | 532.27 ±1.9% | 1495.23 ±2.3% | – | 2.69 | 2.58 | 2.72 | – |
| Mat4d transform_all 1,024 | glm SIMD (C++) | 556.01 ±3.5% | 552.87 ±3.5% | 531.27 ±1.5% | 1468.11 ±5.8% | – | 2.64 | 2.62 | 2.72 | – |
| Mat4d transform_all 1,024 | glam (Rust) | 539.77 ±2.1% | 545.37 ±2.2% | 533.78 ±0.9% | 1365.43 ±1.6% | 1333.98 ±2.5% | 2.53 | 2.5 | 2.58 | 2.53 |
| Mat4d transform_matrices 1,024 | glm (C++) | 2186.36 ±2.5% | 2098.90 ±2.0% | 2087.93 ±1.6% | 8304.76 ±2.6% | – | 3.8 | 3.77 | 3.91 | – |
| Mat4d transform_matrices 1,024 | glm SIMD (C++) | 2086.09 ±1.5% | 2105.09 ±4.6% | 2072.26 ±1.9% | 7877.79 ±2.6% | – | 3.78 | 3.69 | 3.76 | – |
| Mat4d transform_matrices 1,024 | glam (Rust) | 2132.86 ±2.7% | 2105.23 ±1.3% | 2084.15 ±1.6% | 5691.35 ±4.0% | 5654.65 ±2.7% | 2.67 | 2.65 | 2.68 | 2.72 |
| Mat4d affine_all 1,024 | glm (C++) | 2222.55 ±3.9% | 2074.80 ±2.1% | 2064.50 ±1.5% | 2373.61 ±2.9% | – | 1.07 | 1.09 | 1.11 | – |
| Mat4d affine_all 1,024 | glm SIMD (C++) | 2113.35 ±3.0% | 2100.36 ±3.1% | 2072.73 ±1.1% | 2305.58 ±1.9% | – | 1.09 | 1.1 | 1.09 | – |
| Mat4d affine_all 1,024 | glam (Rust) | 2082.28 ±4.1% | 2097.90 ±3.9% | 2079.73 ±1.6% | 2667.99 ±3.5% | 2606.82 ±2.5% | 1.28 | 1.28 | 1.3 | 1.27 |
| OrderedMap put 1M u64 | map (C++) | 187802669.00 ±1.2% | 188109055.00 ±0.9% | 192885228.00 ±4.1% | 521483069.00 ±2.4% | – | 2.78 | 2.79 | 2.83 | – |
| OrderedMap put 1M u64 | btree_map (C++) | 98742511.00 ±7.7% | 92712479.00 ±2.4% | 91513688.00 ±1.7% | 124921813.00 ±9.9% | – | 1.27 | 1.29 | 1.29 | – |
| OrderedMap put 1M u64 | BTreeMap (Rust) | 89936001.00 ±1.3% | 91545068.00 ±1.2% | 91161194.00 ±1.7% | 132368901.00 ±2.1% | 135686336.00 ±2.5% | 1.47 | 1.46 | 1.47 | 1.48 |
| OrderedMap put 1M u64 | Treap (Zig) | 192916914.00 ±1.5% | 188992428.00 ±0.9% | 187639679.00 ±1.4% | 752828335.00 ±3.0% | – | 3.9 | 4 | 3.93 | – |
| OrderedMap get 1M, hit | map (C++) | 120.22 ±2.5% | 122.54 ±4.6% | 128.57 ±4.4% | 288.18 ±2.0% | – | 2.4 | 2.52 | 2.32 | – |
| OrderedMap get 1M, hit | btree_map (C++) | 121.23 ±3.3% | 120.57 ±2.0% | 118.61 ±1.0% | 138.20 ±2.3% | – | 1.14 | 1.13 | 1.13 | – |
| OrderedMap get 1M, hit | BTreeMap (Rust) | 118.58 ±2.4% | 119.26 ±1.9% | 135.84 ±4.6% | 166.08 ±2.0% | 177.35 ±2.5% | 1.4 | 1.43 | 1.41 | 1.45 |
| OrderedMap get 1M, hit | Treap (Zig) | 120.19 ±2.7% | 129.05 ±4.4% | 131.10 ±3.8% | 800.97 ±2.7% | – | 6.66 | 7.53 | 6.97 | – |
| OrderedMap get 1M, miss | map (C++) | 127.02 ±2.4% | 124.99 ±1.7% | 124.21 ±1.4% | 327.15 ±4.3% | – | 2.58 | 2.67 | 2.48 | – |
| OrderedMap get 1M, miss | btree_map (C++) | 130.87 ±4.7% | 127.13 ±3.8% | 123.27 ±1.1% | 137.65 ±2.9% | – | 1.05 | 1.1 | 1.04 | – |
| OrderedMap get 1M, miss | BTreeMap (Rust) | 122.67 ±2.0% | 117.67 ±2.5% | 126.80 ±2.0% | 226.75 ±2.5% | 234.24 ±3.1% | 1.85 | 1.86 | 1.57 | 1.79 |
| OrderedMap get 1M, miss | Treap (Zig) | 129.84 ±5.1% | 114.48 ±1.3% | 126.50 ±2.1% | 1074.15 ±2.2% | – | 8.27 | 8.42 | 8.07 | – |
| OrderedMap walk 1M | map (C++) | 3819654.75 ±14.3% | 3025606.12 ±7.2% | 3877065.25 ±4.1% | 112915324.00 ±3.9% | – | 29.6 | 36.5 | 28.6 | – |
| OrderedMap walk 1M | btree_map (C++) | 3203982.25 ±2.5% | 2960079.12 ±7.2% | 3500254.50 ±5.0% | 6978756.00 ±3.5% | – | 2.18 | 2.81 | 2.37 | – |
| OrderedMap walk 1M | BTreeMap (Rust) | 3829792.00 ±6.5% | 3692560.00 ±5.2% | 3602414.00 ±6.1% | 16563431.00 ±2.4% | 16654626.00 ±4.1% | 4.32 | 4.31 | 4.29 | 4.93 |
| OrderedMap walk 1M | Treap (Zig) | 3881205.50 ±3.9% | 3190413.50 ±2.5% | 3825171.75 ±4.8% | 111644870.00 ±1.8% | – | 28.8 | 32 | 28.5 | – |
| OrderedMap range 16 | map (C++) | 181.60 ±4.2% | 172.83 ±3.2% | 178.30 ±3.1% | 2195.10 ±2.3% | – | 12.1 | 12.6 | 12.4 | – |
| OrderedMap range 16 | btree_map (C++) | 180.90 ±2.1% | 161.29 ±1.6% | 182.24 ±6.6% | 237.87 ±1.3% | – | 1.31 | 1.49 | 1.47 | – |
| OrderedMap range 16 | BTreeMap (Rust) | 182.45 ±5.4% | 188.68 ±3.3% | 165.48 ±2.1% | 388.91 ±6.0% | 328.82 ±2.0% | 2.13 | 2.27 | 2.13 | 2.06 |
| OrderedMap range 16 | Treap (Zig) | 176.25 ±6.2% | 166.06 ±3.6% | 164.65 ±2.8% | 2402.93 ±6.6% | – | 13.6 | 13.9 | 14.3 | – |
| OrderedMap get Str, hit | map (C++) | 82.22 ±2.0% | 81.90 ±1.9% | 86.21 ±3.1% | 116.51 ±1.6% | – | 1.42 | 1.42 | 1.42 | – |
| OrderedMap get Str, hit | btree_map (C++) | 82.13 ±0.4% | 81.64 ±0.5% | 86.05 ±3.7% | 123.25 ±0.7% | – | 1.5 | 1.52 | 1.49 | – |
| OrderedMap get Str, hit | BTreeMap (Rust) | 82.82 ±1.3% | 82.11 ±0.3% | 79.07 ±0.7% | 80.16 ±0.6% | 78.61 ±1.6% | 0.968 | 0.998 | 0.968 | 0.942 |
| OrderedMap get Str, hit | Treap (Zig) | 82.15 ±2.8% | 82.69 ±2.5% | 82.13 ±1.5% | 97.68 ±1.7% | – | 1.19 | 1.15 | 1.19 | – |
| os::run, /bin/true | posix_spawn and waitpid (C) | 467410.69 ±1.5% | 471714.66 ±1.8% | 467092.97 ±1.2% | 456502.75 ±1.1% | – | 0.977 | 0.983 | 0.973 | – |
| os::run, /bin/true | fork, execv and waitpid (C++) | 469095.09 ±1.3% | 468720.47 ±0.9% | 477264.88 ±1.1% | 1077363.38 ±1.9% | – | 2.3 | 2.31 | 2.26 | – |
| os::run, /bin/true | Command::status (Rust) | 472744.47 ±1.9% | 472534.03 ±1.7% | 482083.78 ±1.6% | 464062.41 ±1.3% | 459885.88 ±1.2% | 0.982 | 0.978 | 0.972 | 0.974 |
| os::run, /bin/true | process.spawn and wait (Zig) | 477485.88 ±1.1% | 474030.94 ±1.4% | 468207.75 ±1.9% | 1104724.88 ±2.4% | – | 2.31 | 2.37 | 2.36 | – |
| Mutex lock and unlock | pthread_mutex_lock (C) | 3.40 ±2.1% | 3.25 ±0.8% | 3.38 ±1.3% | 4.07 ±1.6% | – | 1.2 | 1.19 | 1.25 | – |
| Mutex lock and unlock | std::mutex (C++) | 3.30 ±1.2% | 3.26 ±0.4% | 3.38 ±1.5% | 4.14 ±1.8% | – | 1.26 | 1.26 | 1.33 | – |
| Mutex lock and unlock | std::sync::Mutex (Rust) | 3.21 ±1.9% | 3.27 ±2.2% | 3.31 ±0.2% | 3.19 ±1.8% | 3.38 ±1.2% | 0.996 | 0.998 | 0.998 | 1 |
| Mutex lock and unlock | std.Io.Mutex (Zig) | 3.25 ±0.7% | 3.29 ±1.3% | 3.40 ±1.6% | 3.26 ±1.3% | – | 1 | 1 | 0.992 | – |
| Mutex, 4 threads | pthread_mutex_lock (C) | 9.90 ±3.8% | 10.29 ±3.8% | 9.88 ±4.4% | 12.32 ±2.8% | – | 1.24 | 1.19 | 1.28 | – |
| Mutex, 4 threads | std::mutex (C++) | 9.53 ±2.3% | 10.18 ±1.1% | 9.92 ±2.4% | 12.34 ±2.0% | – | 1.3 | 1.15 | 1.33 | – |
| Mutex, 4 threads | std::sync::Mutex (Rust) | 9.73 ±3.4% | 10.47 ±3.4% | 9.80 ±3.3% | 28.61 ±5.9% | 30.82 ±2.6% | 2.94 | 2.64 | 3.07 | 3.1 |
| Mutex, 4 threads | std.Io.Mutex (Zig) | 9.97 ±2.7% | 10.41 ±3.3% | 10.21 ±3.9% | 9.80 ±6.8% | – | 0.984 | 0.947 | 1.04 | – |
| spawn and join | pthread_create and join (C) | 73125.99 ±1.6% | 71764.14 ±2.2% | 72979.80 ±0.9% | 72954.92 ±2.5% | – | 0.998 | 1.02 | 0.987 | – |
| spawn and join | std::thread (C++) | 72325.11 ±3.3% | 75546.01 ±6.3% | 71760.42 ±2.5% | 72818.09 ±3.1% | – | 1.01 | 1.02 | 1.01 | – |
| spawn and join | std::thread::spawn (Rust) | 71561.35 ±1.8% | 74246.34 ±3.5% | 71788.09 ±2.3% | 73294.66 ±2.3% | 75099.24 ±1.2% | 1.02 | 1.05 | 1.03 | 1.02 |
| spawn and join | std.Thread.spawn (Zig) | 72238.97 ±2.5% | 73649.11 ±3.5% | 70962.34 ±2.0% | 73290.10 ±1.8% | – | 1.01 | 1.01 | 1.03 | – |
| protobuf decode, items | upb (C) | 53858.14 ±8.1% | 51673.36 ±2.7% | 60762.51 ±2.2% | 97163.17 ±11.8% | – | 1.8 | 1.73 | 1.59 | – |
| protobuf decode, items | prost (Rust) | 57582.38 ±3.5% | 52252.02 ±2.6% | 58428.06 ±2.6% | 299740.28 ±1.1% | 289121.38 ±1.2% | 5.21 | 5.6 | 4.93 | 5.92 |
| protobuf decode by tables, items | upb (C) | 82525.41 ±5.4% | 66872.93 ±2.7% | 63669.59 ±2.0% | 104713.46 ±4.6% | – | 1.27 | 1.33 | 1.51 | – |
| protobuf decode by tables, items | prost (Rust) | 81611.53 ±6.7% | 67399.62 ±2.6% | 65321.21 ±5.1% | 289855.06 ±2.1% | 287784.41 ±0.4% | 3.55 | 4.34 | 4.42 | 4.31 |
| protobuf encode, items | upb (C) | 33254.86 ±4.1% | 29223.89 ±0.7% | 29670.56 ±3.8% | 104884.59 ±2.2% | – | 3.15 | 3.19 | 3.14 | – |
| protobuf encode, items | prost (Rust) | 33352.02 ±2.2% | 29535.60 ±0.9% | 29577.12 ±2.2% | 67173.79 ±0.7% | 67001.55 ±1.1% | 2.01 | 2.13 | 2.18 | 2.37 |
| protobuf encode by tables, items | upb (C) | 78888.98 ±2.8% | 59052.45 ±2.5% | 58375.77 ±3.3% | 102246.34 ±2.3% | – | 1.3 | 1.57 | 1.57 | – |
| protobuf encode by tables, items | prost (Rust) | 61996.34 ±10.5% | 57793.96 ±1.6% | 58319.80 ±2.4% | 64334.27 ±1.6% | 120865.95 ±14.7% | 1.04 | 1.08 | 1.1 | 1.16 |
| protobuf decode, a map tile | upb (C) | 1067496.06 ±0.4% | 1043580.81 ±4.9% | 1011471.06 ±1.4% | 2445354.00 ±0.8% | – | 2.29 | 2.29 | 2.27 | – |
| protobuf decode, a map tile | prost (Rust) | 1090987.56 ±1.0% | 992477.06 ±1.5% | 1042378.62 ±2.4% | 3803165.25 ±1.4% | 3694394.00 ±1.1% | 3.49 | 3.85 | 3.7 | 3.6 |
| protobuf decode by tables, a map tile | upb (C) | 1207547.25 ±2.4% | 1156637.00 ±0.9% | 1168708.38 ±1.1% | 2394189.38 ±3.5% | – | 1.98 | 1.99 | 1.97 | – |
| protobuf decode by tables, a map tile | prost (Rust) | 1220394.94 ±1.9% | 1170889.94 ±1.4% | 1192475.56 ±2.4% | 3744266.50 ±2.5% | 3772239.75 ±1.6% | 3.07 | 3.26 | 3.15 | 3.15 |
| protobuf encode, a map tile | upb (C) | 876104.81 ±2.5% | 815421.44 ±0.7% | 847145.81 ±2.1% | 1628818.00 ±1.7% | – | 1.86 | 2.01 | 1.94 | – |
| protobuf encode, a map tile | prost (Rust) | 872821.81 ±1.4% | 816982.50 ±1.3% | 853072.94 ±1.9% | 2718967.75 ±1.8% | 3091257.75 ±9.0% | 3.12 | 3.26 | 3.11 | 3.3 |
| protobuf encode by tables, a map tile | upb (C) | 1221925.69 ±1.4% | 1134715.81 ±1.6% | 1198049.62 ±1.7% | 1618713.12 ±6.4% | – | 1.32 | 1.45 | 1.38 | – |
| protobuf encode by tables, a map tile | prost (Rust) | 1210907.69 ±2.0% | 1137763.00 ±0.7% | 1189271.38 ±0.9% | 2677332.25 ±3.3% | 2702076.25 ±0.9% | 2.21 | 2.35 | 2.23 | 2.32 |
| protobuf decode, one item | upb (C) | 15.70 ±0.8% | 15.18 ±1.0% | 15.87 ±1.1% | 36.32 ±0.9% | – | 2.31 | 2.36 | 2.25 | – |
| protobuf decode, one item | prost (Rust) | 15.32 ±0.7% | 15.12 ±0.6% | 15.94 ±2.3% | 46.55 ±0.6% | 46.20 ±1.6% | 3.04 | 3.28 | 3.25 | 2.97 |
| protobuf decode by tables, one item | upb (C) | 23.37 ±1.3% | 22.44 ±1.7% | 22.11 ±1.5% | 35.37 ±0.7% | – | 1.51 | 1.58 | 1.64 | – |
| protobuf decode by tables, one item | prost (Rust) | 23.35 ±1.4% | 22.34 ±1.4% | 21.56 ±2.7% | 46.75 ±0.7% | 46.56 ±1.0% | 2 | 2.2 | 2.26 | 1.93 |
| protobuf encode, one item | upb (C) | 13.15 ±1.5% | 13.67 ±0.8% | 12.43 ±0.7% | 36.11 ±1.2% | – | 2.75 | 2.92 | 2.95 | – |
| protobuf encode, one item | prost (Rust) | 13.83 ±2.6% | 13.65 ±1.1% | 12.55 ±0.7% | 13.05 ±2.1% | 13.68 ±1.0% | 0.943 | 0.938 | 1.04 | 1.11 |
| protobuf encode by tables, one item | upb (C) | 25.03 ±2.1% | 23.89 ±0.6% | 25.04 ±0.6% | 35.93 ±3.3% | – | 1.44 | 1.66 | 1.46 | – |
| protobuf encode by tables, one item | prost (Rust) | 24.60 ±1.8% | 24.03 ±0.8% | 25.06 ±0.5% | 12.60 ±2.2% | 13.85 ±1.2% | 0.512 | 0.539 | 0.514 | 0.56 |
| protobuf read, items | protozero (C++) | 61303.03 ±2.0% | 61179.64 ±2.7% | 58881.80 ±1.7% | 104853.76 ±0.8% | – | 1.71 | 1.67 | 1.75 | – |
| protobuf read, a map tile | protozero (C++) | 1203836.38 ±1.5% | 1172604.75 ±1.6% | 1200832.88 ±1.1% | 1772423.62 ±1.8% | – | 1.47 | 1.57 | 1.52 | – |
| protobuf read, packed varints | protozero (C++) | 55829.30 ±29.6% | 53719.87 ±1.4% | 57308.05 ±4.8% | 157224.60 ±2.0% | – | 2.82 | 2.87 | 2.72 | – |
| protobuf read, one item | protozero (C++) | 24.15 ±0.7% | 24.27 ±1.9% | 23.97 ±1.3% | 19.82 ±1.7% | – | 0.82 | 0.76 | 0.761 | – |
| protobuf write, items | protozero (C++) | 42668.05 ±0.4% | 39696.94 ±0.5% | 43255.72 ±2.1% | 123098.33 ±0.8% | – | 2.89 | 3.16 | 2.93 | – |
| protobuf copy, a map tile | protozero (C++) | 1931125.12 ±1.5% | 1764187.75 ±5.7% | 1903627.38 ±0.9% | 3152526.25 ±0.4% | – | 1.63 | 1.83 | 1.69 | – |
| Rng::bits 4096 | PCG64 DXSM (C) | 2421.13 ±3.3% | 2439.27 ±3.0% | 2411.85 ±1.8% | 5390.35 ±1.9% | – | 2.23 | 2.19 | 2.19 | – |
| Rng::bits 4096 | mt19937_64 (C++) | 2434.01 ±2.0% | 2427.03 ±1.4% | 2461.81 ±0.9% | 6897.80 ±2.5% | – | 2.83 | 3.21 | 3.51 | – |
| Rng::bits 4096 | SmallRng next_u64 (Rust) | 2409.50 ±1.8% | 2447.51 ±3.3% | 2455.37 ±1.3% | 2475.43 ±1.8% | 2541.44 ±0.7% | 1.03 | 1.04 | 1.03 | 0.995 |
| Rng::bits 4096 | DefaultPrng next (Zig) | 2409.83 ±1.8% | 2454.03 ±1.4% | 2464.72 ±1.3% | 2423.94 ±1.8% | – | 1.01 | 0.997 | 1.01 | – |
| Rng::below 4096 | uniform_int_distribution (C++) | 3524.91 ±2.8% | 3424.95 ±1.4% | 3446.30 ±1.0% | 6804.19 ±3.0% | – | 1.93 | 2.33 | 2.5 | – |
| Rng::below 4096 | random_range (Rust) | 3538.79 ±2.0% | 3386.45 ±1.6% | 3470.06 ±2.9% | 3502.84 ±3.2% | 3627.70 ±2.4% | 0.99 | 0.993 | 0.985 | 1.07 |
| Rng::below 4096 | uintLessThan (Zig) | 3608.94 ±3.1% | 3441.91 ±2.5% | 3484.42 ±1.4% | 8541.72 ±1.6% | – | 2.37 | 2.49 | 2.39 | – |
| Rng::fraction 4096 | uniform_real_distribution (C++) | 3084.23 ±1.9% | 3081.81 ±1.6% | 3046.82 ±2.4% | 12151.92 ±2.4% | – | 3.94 | 3.99 | 3.91 | – |
| Rng::fraction 4096 | random::<f64> (Rust) | 3098.48 ±2.3% | 3024.19 ±2.7% | 3148.82 ±3.6% | 3081.83 ±3.0% | 3049.12 ±3.5% | 0.995 | 1 | 0.978 | 1.03 |
| Rng::fraction 4096 | float(f64) (Zig) | 3079.62 ±2.2% | 3017.72 ±3.0% | 3022.85 ±1.1% | 8479.47 ±1.4% | – | 2.75 | 2.76 | 2.79 | – |
| Rng::shuffle 4096 ints | std::shuffle (C++) | 3450.59 ±2.1% | 3535.99 ±3.9% | 3464.86 ±1.8% | 5550.96 ±1.7% | – | 1.61 | 1.6 | 1.59 | – |
| Rng::shuffle 4096 ints | shuffle (Rust) | 3425.03 ±3.7% | 3617.82 ±1.8% | 3460.02 ±1.0% | 6206.21 ±2.7% | 5989.65 ±1.6% | 1.81 | 1.79 | 1.77 | 1.71 |
| Rng::shuffle 4096 ints | shuffle (Zig) | 3379.23 ±1.6% | 3494.13 ±3.8% | 3453.12 ±2.4% | 4271.52 ±1.5% | – | 1.26 | 1.26 | 1.22 | – |
| Rng::fill 32 KiB | fill_bytes (Rust) | 2491.14 ±2.3% | 2586.28 ±2.3% | 2494.53 ±1.2% | 2403.65 ±0.9% | 2408.19 ±1.2% | 0.965 | 0.983 | 0.967 | 0.971 |
| Rng::fill 32 KiB | fill (Zig) | 2484.52 ±1.9% | 2612.60 ±3.9% | 2518.53 ±1.4% | 2739.62 ±1.1% | – | 1.1 | 1.11 | 1.11 | – |
| SegmentedList push 1M u32 | std::deque (C++) | 1243126.06 ±1.4% | 1419694.75 ±1.4% | 1283507.00 ±4.5% | 2118219.75 ±1.2% | – | 1.7 | 1.49 | 1.7 | – |
| SegmentedList push 1M u32 | Vec (Rust) | 189592.06 ±2.4% | 370881.50 ±1.8% | 186969.25 ±0.6% | 378882.31 ±0.5% | 380019.28 ±0.3% | 2 | 1.01 | 2.02 | 1.01 |
| SegmentedList push 1M u32 | List (std) | 190201.44 ±1.0% | 396581.88 ±1.3% | 194161.72 ±2.4% | 230107.84 ±0.5% | – | 1.21 | 0.611 | 0.994 | – |
| SegmentedList push 1M 32-byte | std::deque (C++) | 12154035.00 ±2.9% | 11658016.00 ±2.4% | 11277317.00 ±1.8% | 19463037.00 ±2.6% | – | 1.6 | 1.62 | 1.61 | – |
| SegmentedList push 1M 32-byte | Vec (Rust) | 7497038.00 ±3.8% | 7485997.00 ±2.4% | 7248369.00 ±3.3% | 18459049.00 ±3.1% | 16576328.00 ±1.7% | 2.46 | 2.5 | 2.47 | 2.52 |
| SegmentedList push 1M 32-byte | List (std) | 8975775.00 ±1.5% | 9532889.50 ±1.9% | 9127592.00 ±2.0% | 16989622.00 ±1.2% | – | 1.89 | 1.91 | 1.87 | – |
| SegmentedList push 2x500K, arena | List (std) | 316882.94 ±1.0% | 509363.62 ±0.3% | 319754.03 ±2.3% | 423785.12 ±1.0% | – | 1.34 | 0.845 | 1.16 | – |
| SegmentedList at, 1M u32 | std::deque (C++) | 1.23 ±1.7% | 1.25 ±2.2% | 1.25 ±2.2% | 1.48 ±1.6% | – | 1.2 | 1.2 | 1.2 | – |
| SegmentedList at, 1M u32 | Vec (Rust) | 1.31 ±2.1% | 1.33 ±5.6% | 1.28 ±2.8% | 0.92 ±1.5% | 0.90 ±1.4% | 0.707 | 0.696 | 0.71 | 0.71 |
| SegmentedList at, 1M u32 | List (std) | 1.32 ±2.5% | 1.28 ±2.7% | 1.27 ±2.6% | 0.62 ±1.7% | – | 0.469 | 0.468 | 0.467 | – |
| SegmentedList iter, 1M u32 | std::deque (C++) | 94799.99 ±1.8% | 62591.46 ±1.5% | 93187.91 ±1.4% | 195207.52 ±1.1% | – | 2.06 | 3.07 | 2.08 | – |
| SegmentedList iter, 1M u32 | Vec (Rust) | 95364.76 ±1.3% | 67374.58 ±1.2% | 95807.83 ±0.8% | 63529.84 ±1.8% | 63549.45 ±1.3% | 0.666 | 0.992 | 0.667 | 0.668 |
| SegmentedList iter, 1M u32 | List (std) | 94376.58 ±1.8% | 63595.34 ±3.5% | 93928.86 ±0.9% | 94717.28 ±1.8% | – | 1 | 0.994 | 1 | – |
| sort::sort 100000 ints | qsort (C) | 850810.25 ±1.0% | 826593.56 ±1.5% | 838691.31 ±1.9% | 6305286.00 ±1.4% | – | 7.41 | 7.41 | 7.43 | – |
| sort::sort 100000 ints | std::sort (C++) | 850258.25 ±2.7% | 868625.12 ±1.8% | 854592.75 ±1.5% | 3246191.00 ±1.3% | – | 3.82 | 3.77 | 3.75 | – |
| sort::sort 100000 ints | sort_unstable (Rust) | 849216.25 ±2.6% | 851564.75 ±1.5% | 844453.38 ±0.6% | 818418.12 ±1.6% | 813679.56 ±2.9% | 0.964 | 0.973 | 0.97 | 0.972 |
| sort::sort 100000 ints | mem.sortUnstable (Zig) | 856266.44 ±1.8% | 846751.81 ±1.3% | 850811.75 ±1.7% | 3310410.00 ±1.1% | – | 3.87 | 3.86 | 3.87 | – |
| sort::sort_with 100000 ints | qsort (C) | 855953.44 ±2.2% | 856561.44 ±2.5% | 846335.94 ±1.5% | 6330673.00 ±1.5% | – | 7.4 | 7.41 | 7.45 | – |
| sort::sort_with 100000 ints | std::sort, lambda (C++) | 853408.25 ±0.9% | 849452.06 ±1.5% | 879923.50 ±2.3% | 3195155.50 ±1.3% | – | 3.74 | 3.84 | 3.75 | – |
| sort::sort_with 100000 ints | sort_unstable_by (Rust) | 837795.69 ±1.2% | 852407.50 ±0.7% | 842842.69 ±0.6% | 810703.38 ±2.6% | 829585.44 ±1.6% | 0.968 | 0.971 | 0.972 | 0.964 |
| sort::sort_with 100000 ints | mem.sortUnstable, sort.desc (Zig) | 843209.25 ±1.4% | 861283.31 ±1.9% | 847123.81 ±2.1% | 3217230.50 ±1.3% | – | 3.82 | 3.84 | 3.84 | – |
| sort::sort_stable 100000 ints | qsort (C) | 1130163.50 ±1.3% | 1088260.62 ±0.8% | 1106134.38 ±0.9% | 6296050.00 ±1.9% | – | 5.57 | 5.65 | 5.63 | – |
| sort::sort_stable 100000 ints | std::stable_sort (C++) | 1118846.19 ±1.7% | 1111495.00 ±1.7% | 1113701.75 ±1.8% | 2404973.75 ±2.2% | – | 2.15 | 2.15 | 2.13 | – |
| sort::sort_stable 100000 ints | sort (Rust) | 1122820.62 ±1.8% | 1122084.94 ±1.8% | 1138519.44 ±1.4% | 1104387.88 ±1.3% | 1116872.56 ±1.7% | 0.984 | 0.983 | 0.977 | 0.992 |
| sort::sort_stable 100000 ints | mem.sort (Zig) | 1172622.44 ±5.8% | 1112376.81 ±0.4% | 1194507.00 ±5.3% | 4963562.25 ±3.7% | – | 4.23 | 4.27 | 4.14 | – |
| validate 64 KiB ASCII | simdutf (C++) | 538.61 ±1.7% | 536.37 ±1.3% | 540.91 ±3.0% | 600.91 ±2.6% | – | 1.12 | 1.11 | 1.1 | – |
| validate 64 KiB ASCII | str::from_utf8 (Rust) | 538.74 ±2.0% | 533.72 ±2.6% | 542.86 ±2.7% | 1683.43 ±1.4% | 856.04 ±1.5% | 3.12 | 1.63 | 1.59 | 1.54 |
| validate 64 KiB ASCII | unicode.utf8ValidateSlice (Zig) | 541.48 ±3.6% | 531.81 ±1.7% | 535.78 ±3.5% | 1653.38 ±1.8% | – | 3.05 | 3.17 | 3.12 | – |
| validate 64 KiB ASCII, é every 1 KiB | simdutf (C++) | 542.14 ±1.2% | 550.64 ±2.3% | 536.91 ±1.7% | 762.57 ±2.1% | – | 1.41 | 1.39 | 1.43 | – |
| validate 64 KiB ASCII, é every 1 KiB | str::from_utf8 (Rust) | 542.19 ±3.7% | 553.26 ±2.8% | 533.19 ±1.6% | 1983.66 ±4.1% | 1237.36 ±2.1% | 3.66 | 2.29 | 2.35 | 2.42 |
| validate 64 KiB ASCII, é every 1 KiB | unicode.utf8ValidateSlice (Zig) | 560.12 ±2.8% | 547.59 ±2.1% | 553.16 ±5.4% | 13747.64 ±3.1% | – | 24.5 | 48.5 | 48.9 | – |
| validate 64 KiB Cyrillic | simdutf (C++) | 3320.17 ±1.1% | 2845.71 ±3.1% | 3351.07 ±1.1% | 4044.96 ±2.6% | – | 1.22 | 1.24 | 1.24 | – |
| validate 64 KiB Cyrillic | str::from_utf8 (Rust) | 3097.51 ±2.0% | 2861.77 ±3.0% | 3051.00 ±3.2% | 26971.00 ±2.7% | 26591.35 ±2.4% | 8.71 | 9.7 | 8.83 | 9.23 |
| validate 64 KiB Cyrillic | unicode.utf8ValidateSlice (Zig) | 3202.88 ±2.6% | 2801.87 ±1.9% | 3165.62 ±1.4% | 95142.34 ±3.2% | – | 29.7 | 31 | 29.8 | – |
| count 64 KiB Cyrillic | simdutf (C++) | 450.17 ±3.9% | 452.41 ±2.2% | 447.67 ±1.3% | 476.97 ±3.2% | – | 1.06 | 1.03 | 1.02 | – |
| count 64 KiB Cyrillic | chars().count() (Rust) | 456.22 ±3.9% | 453.24 ±1.3% | 459.99 ±3.3% | 1777.83 ±6.1% | 1760.18 ±3.8% | 3.9 | 3.82 | 3.93 | 3.88 |
| count 64 KiB Cyrillic | unicode.utf8CountCodepoints (Zig) | 445.56 ±0.8% | 452.02 ±2.4% | 465.02 ±2.9% | 24342.61 ±1.0% | – | 54.6 | 55.3 | 54.6 | – |
| find "the zebra" 64 KiB | memmem (C) | 422.25 ±1.0% | 433.78 ±2.5% | 430.62 ±3.3% | 6048.79 ±2.2% | – | 14.3 | 14.3 | 14.2 | – |
| find "the zebra" 64 KiB | string_view::find (C++) | 430.12 ±2.4% | 432.96 ±2.2% | 424.54 ±1.6% | 70147.55 ±2.4% | – | 163 | 151 | 153 | – |
| find "the zebra" 64 KiB | memchr::memmem (Rust) | 438.30 ±3.2% | 434.43 ±2.1% | 424.96 ±0.9% | 887.55 ±2.1% | 1150.30 ±1.8% | 2.02 | 1.99 | 2.04 | 2.69 |
| find "the zebra" 64 KiB | str::find (Rust) | 422.10 ±1.2% | 428.29 ±3.1% | 425.54 ±1.4% | 25307.91 ±1.9% | 27192.78 ±3.5% | 60 | 60.3 | 60 | 63.6 |
| find "the zebra" 64 KiB | mem.find (Zig) | 421.43 ±1.9% | 432.81 ±1.6% | 429.49 ±2.3% | 22986.40 ±1.1% | – | 54.5 | 54.7 | 54.6 | – |
| find "zebra" 64 KiB | memmem (C) | 420.36 ±1.9% | 415.53 ±1.8% | 414.85 ±0.6% | 7068.82 ±2.9% | – | 16.8 | 17 | 16.9 | – |
| find "zebra" 64 KiB | string_view::find (C++) | 422.83 ±2.4% | 415.85 ±1.9% | 416.15 ±1.7% | 420.78 ±2.3% | – | 0.995 | 1.01 | 1.01 | – |
| find "zebra" 64 KiB | memchr::memmem (Rust) | 415.11 ±2.5% | 423.37 ±2.0% | 414.72 ±1.2% | 882.89 ±3.3% | 1139.63 ±1.2% | 2.13 | 2.07 | 2.07 | 2.75 |
| find "zebra" 64 KiB | str::find (Rust) | 425.35 ±2.7% | 419.86 ±2.8% | 425.71 ±2.7% | 8851.94 ±4.8% | 6862.47 ±2.3% | 20.8 | 17.8 | 17.4 | 16.6 |
| find "zebra" 64 KiB | mem.find (Zig) | 416.16 ±2.4% | 417.61 ±3.3% | 414.99 ±2.8% | 32318.05 ±1.7% | – | 77.7 | 77.9 | 78.5 | – |
| find "tehn" 64 KiB | memmem (C) | 710.50 ±3.3% | 718.12 ±2.7% | 708.57 ±1.8% | 9432.19 ±1.8% | – | 13.3 | 13.3 | 13.2 | – |
| find "tehn" 64 KiB | string_view::find (C++) | 728.26 ±2.8% | 711.32 ±1.3% | 706.55 ±1.7% | 61772.01 ±2.4% | – | 84.8 | 91.8 | 90.4 | – |
| find "tehn" 64 KiB | memchr::memmem (Rust) | 721.96 ±2.3% | 743.91 ±7.5% | 708.04 ±1.0% | 862.40 ±2.7% | 1147.51 ±1.7% | 1.19 | 1.21 | 1.23 | 1.61 |
| find "tehn" 64 KiB | str::find (Rust) | 704.87 ±1.3% | 735.36 ±2.9% | 712.86 ±2.6% | 16272.75 ±1.8% | 16910.48 ±2.1% | 23.1 | 24.3 | 24.6 | 23.9 |
| find "tehn" 64 KiB | mem.find (Zig) | 704.79 ±1.6% | 725.34 ±3.7% | 710.72 ±2.6% | 19832.67 ±3.4% | – | 28.1 | 36.4 | 37.2 | – |
| rfind "tehn" 64 KiB | string_view::rfind (C++) | 719.28 ±0.8% | 722.25 ±2.1% | 723.35 ±1.7% | 132283.64 ±2.5% | – | 184 | 165 | 167 | – |
| rfind "tehn" 64 KiB | memchr::memmem::rfind (Rust) | 725.81 ±2.1% | 727.19 ±13.1% | 719.69 ±2.8% | 25762.88 ±1.7% | 25828.59 ±4.1% | 35.5 | 36.9 | 35.4 | 35.6 |
| rfind "tehn" 64 KiB | str::rfind (Rust) | 730.97 ±2.6% | 726.14 ±1.9% | 718.36 ±1.6% | 22768.60 ±5.7% | 22720.22 ±6.5% | 31.1 | 26.6 | 26.2 | 31.5 |
| rfind "tehn" 64 KiB | mem.findLast (Zig) | 735.88 ±2.7% | 735.02 ±1.6% | 719.36 ±1.8% | 119749.29 ±2.7% | – | 163 | 177 | 170 | – |
| find any of "xyz" 64 KiB | strcspn (C) | 695.58 ±1.8% | 698.93 ±0.8% | 753.26 ±5.3% | 2497.55 ±3.3% | – | 3.59 | 3.54 | 3.36 | – |
| find any of "xyz" 64 KiB | string_view::find_first_of (C++) | 703.46 ±1.2% | 707.97 ±4.9% | 755.25 ±2.3% | 118598.39 ±2.2% | – | 169 | 187 | 179 | – |
| find any of "xyz" 64 KiB | memchr::memchr3 (Rust) | 706.94 ±4.9% | 702.92 ±1.8% | 764.81 ±3.2% | 633.94 ±1.4% | 632.88 ±2.1% | 0.897 | 0.904 | 0.835 | 0.897 |
| find any of "xyz" 64 KiB | mem.findAny (Zig) | 765.18 ±6.5% | 705.90 ±2.1% | 764.00 ±2.8% | 55072.89 ±6.7% | – | 72 | 66.9 | 63.4 | – |
| find any of 8 bytes 64 KiB | strcspn (C) | 1461.61 ±1.0% | 1426.93 ±8.1% | 1435.48 ±5.3% | 2611.70 ±1.6% | – | 1.79 | 1.85 | 1.81 | – |
| find any of 8 bytes 64 KiB | string_view::find_first_of (C++) | 1384.61 ±4.9% | 1430.85 ±7.7% | 1448.97 ±6.3% | 121296.70 ±2.3% | – | 87.6 | 95 | 92.8 | – |
| find any of 8 bytes 64 KiB | position over a table (Rust) | 1320.56 ±4.3% | 1301.61 ±4.2% | 1554.86 ±5.1% | 26693.36 ±2.5% | 13577.88 ±3.3% | 20.2 | 10.4 | 9.04 | 9.97 |
| find any of 8 bytes 64 KiB | mem.findAny (Zig) | 1395.96 ±2.6% | 1421.22 ±4.3% | 1503.74 ±5.6% | 121914.73 ±3.0% | – | 87.3 | 81.7 | 76.6 | – |
| toml parse, uv.lock | tomlc17 (C) | 327702.47 ±4.9% | 262740.11 ±2.3% | 335723.78 ±1.7% | 1077901.38 ±2.3% | – | 3.29 | 4.24 | 3.67 | – |
| toml parse, uv.lock | toml (Rust) | 321520.70 ±3.5% | 255984.06 ±0.7% | 322401.09 ±1.8% | 1585330.25 ±1.6% | 1555194.00 ±3.0% | 4.93 | 6.23 | 4.95 | 4.93 |
| toml parse, Cargo.web-sys.toml | tomlc17 (C) | 117329.64 ±2.8% | 121899.35 ±6.3% | 126022.41 ±2.2% | 681884.38 ±3.6% | – | 5.81 | 6.93 | 6.47 | – |
| toml parse, Cargo.web-sys.toml | toml (Rust) | 121662.94 ±3.3% | 109671.28 ±0.9% | 122172.05 ±2.4% | 699793.81 ±2.1% | 664109.75 ±0.7% | 5.75 | 6.09 | 5.64 | 5.55 |
| toml parse, items | tomlc17 (C) | 1740686.25 ±2.5% | 1556375.25 ±1.9% | 1766718.25 ±3.8% | 6369439.50 ±2.5% | – | 3.66 | 4.29 | 3.93 | – |
| toml parse, items | toml (Rust) | 1746982.88 ±4.5% | 1530755.62 ±2.9% | 1733244.00 ±2.8% | 16611537.00 ±2.3% | 15783409.00 ±6.8% | 9.51 | 10.9 | 9.76 | 9.05 |
| toml parse, tables | toml (Rust) | 3248935.50 ±4.0% | 2889193.75 ±5.3% | 3301912.75 ±6.4% | 29572683.00 ±3.3% | 27248860.00 ±2.7% | 9.1 | 10.1 | 8.84 | 8.64 |
| xml read, vk.xml | expat (C) | 1882639.88 ±1.3% | 1839239.88 ±1.5% | 1802574.12 ±1.4% | 9789441.00 ±1.8% | – | 5.2 | 5.32 | 5.3 | – |
| xml read, vk.xml | pugixml, a tree (C++) | 1908743.38 ±1.2% | 1803209.00 ±2.8% | 1795779.50 ±0.8% | 1778594.88 ±2.1% | – | 0.932 | 0.965 | 0.945 | – |
| xml read, vk.xml | quick-xml (Rust) | 1869753.25 ±1.2% | 1792826.62 ±1.9% | 1797929.50 ±1.8% | 2828667.50 ±1.0% | 4039257.25 ±1.2% | 1.51 | 1.61 | 1.61 | 2.24 |
| xml elements only, vk.xml | quick-xml (Rust) | 1783659.50 ±2.9% | 1746097.50 ±1.5% | 1773728.62 ±1.5% | 1936506.88 ±3.0% | 2760180.50 ±0.8% | 1.09 | 1.18 | 1.13 | 1.57 |
| xml read, gl.xml | expat (C) | 2079679.38 ±0.8% | 2015635.00 ±1.8% | 2019742.00 ±1.9% | 10103972.50 ±1.1% | – | 4.86 | 4.92 | 4.92 | – |
| xml read, gl.xml | pugixml, a tree (C++) | 2061366.12 ±0.4% | 2012301.88 ±1.0% | 2025650.25 ±1.5% | 1853542.00 ±0.9% | – | 0.899 | 0.904 | 0.905 | – |
| xml read, gl.xml | quick-xml (Rust) | 2073952.88 ±1.8% | 2003065.12 ±1.3% | 2008206.88 ±1.9% | 3245198.75 ±1.9% | 4974901.50 ±1.1% | 1.56 | 1.65 | 1.65 | 2.49 |
| xml elements only, gl.xml | quick-xml (Rust) | 1934931.62 ±1.5% | 1919195.75 ±2.1% | 1960319.25 ±0.9% | 2420305.38 ±1.1% | 3665768.50 ±1.5% | 1.25 | 1.32 | 1.28 | 1.9 |
| xml read, records | expat (C) | 3395643.25 ±2.0% | 3329276.50 ±0.5% | 3389303.00 ±2.4% | 14862056.00 ±1.7% | – | 4.38 | 4.42 | 4.3 | – |
| xml read, records | pugixml, a tree (C++) | 3378236.75 ±1.7% | 3325435.25 ±0.7% | 3407629.75 ±2.1% | 2870490.00 ±0.8% | – | 0.85 | 0.845 | 0.807 | – |
| xml read, records | quick-xml (Rust) | 3339879.50 ±1.6% | 3298952.25 ±0.3% | 3372340.00 ±1.8% | 5611629.00 ±1.7% | 7774387.50 ±0.3% | 1.68 | 1.73 | 1.69 | 2.36 |
| xml elements only, records | quick-xml (Rust) | 3222908.50 ±1.1% | 3180175.00 ±1.2% | 3242902.50 ±2.2% | 4599928.75 ±1.3% | 5982006.50 ±2.3% | 1.43 | 1.48 | 1.41 | 1.86 |

x86-64-v3

| Work | Contender | std | std -O3 | std clang 22 | Contender | Rust LLVM 20 | Ratio | Ratio -O3 | Ratio clang 22 | Ratio Rust LLVM 20 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Arena make, 16-byte node | bump allocator (C) | 0.61 ±1.8% | 0.62 ±1.3% | 0.62 ±2.1% | 0.84 ±1.3% | – | 1.36 | 1.33 | 1.41 | – |
| Arena make, 16-byte node | pmr::monotonic_buffer_resource (C++) | 0.63 ±2.4% | 0.63 ±1.7% | 0.62 ±0.8% | 2.25 ±1.6% | – | 3.56 | 3.61 | 3.34 | – |
| Arena make, 16-byte node | bumpalo Bump::alloc (Rust) | 0.62 ±2.0% | 0.62 ±1.8% | 0.63 ±2.4% | 0.63 ±1.7% | 0.64 ±2.4% | 1.02 | 1 | 0.995 | 1.03 |
| Arena make, 16-byte node | FixedBufferAllocator (Zig) | 0.62 ±2.5% | 0.62 ±2.1% | 0.62 ±2.0% | 1.31 ±1.9% | – | 2.14 | 2.1 | 2.15 | – |
| Arena copy_str, identifier | bump allocator and memcpy (C) | 1.81 ±2.5% | 1.60 ±2.4% | 1.55 ±2.7% | 2.56 ±2.9% | – | 1.42 | 1.89 | 1.93 | – |
| Arena copy_str, identifier | monotonic_buffer_resource, memcpy (C++) | 1.78 ±1.8% | 1.61 ±1.2% | 1.51 ±1.8% | 4.73 ±2.3% | – | 2.66 | 2.89 | 2.97 | – |
| Arena copy_str, identifier | bumpalo alloc_str (Rust) | 1.82 ±3.5% | 1.58 ±1.8% | 1.50 ±1.9% | 2.54 ±2.5% | 2.79 ±2.1% | 1.39 | 1.64 | 1.58 | 1.79 |
| Arena copy_str, identifier | FixedBufferAllocator dupe (Zig) | 1.81 ±1.5% | 1.60 ±2.8% | 1.52 ±3.0% | 3.72 ±1.3% | – | 2.06 | 2.38 | 2.48 | – |
| BitSet insert 1M random | std::bitset (C++) | 488974.94 ±1.3% | 479018.50 ±0.4% | 502965.91 ±2.9% | 500695.03 ±0.8% | – | 1.02 | 1.02 | 1.02 | – |
| BitSet insert 1M random | bit-set (Rust) | 501701.31 ±1.4% | 497984.41 ±0.6% | 500356.47 ±0.5% | 527480.06 ±1.5% | 522089.38 ±0.5% | 1.05 | 1.06 | 1.06 | 1.05 |
| BitSet insert 1M random | DynamicBitSet (Zig) | 494987.97 ±0.7% | 499833.94 ±1.9% | 493021.03 ±0.5% | 529534.06 ±0.6% | – | 1.07 | 1.06 | 1.06 | – |
| BitSet insert_unchecked 1M random | std::bitset (C++) | 508356.34 ±0.4% | 504905.19 ±0.8% | 506462.62 ±1.6% | 507512.34 ±1.5% | – | 0.998 | 0.995 | 1 | – |
| BitSet insert_unchecked 1M random | bit-set (Rust) | 510040.72 ±1.3% | 504693.91 ±0.3% | 505340.72 ±1.3% | 524230.53 ±1.5% | 524600.59 ±1.5% | 1.03 | 1.03 | 1.03 | 1.03 |
| BitSet insert_unchecked 1M random | DynamicBitSet (Zig) | 507513.41 ±0.8% | 505798.94 ±1.2% | 503883.72 ±0.6% | 527256.78 ±0.6% | – | 1.04 | 1.05 | 1.05 | – |
| BitSet contains 1M random | std::bitset (C++) | 413031.12 ±1.5% | 424837.09 ±1.1% | 436117.28 ±2.2% | 383238.66 ±1.1% | – | 0.928 | 0.863 | 0.865 | – |
| BitSet contains 1M random | bit-set (Rust) | 408365.41 ±0.5% | 415189.00 ±0.3% | 427768.44 ±1.3% | 489989.03 ±0.3% | 499220.84 ±1.4% | 1.2 | 1.16 | 1.16 | 1.16 |
| BitSet contains 1M random | DynamicBitSet (Zig) | 416051.44 ±1.2% | 423405.44 ±1.7% | 420136.72 ±0.3% | 357965.81 ±1.3% | – | 0.86 | 0.831 | 0.836 | – |
| BitSet contains_unchecked 1M random | std::bitset (C++) | 378655.72 ±0.5% | 385180.06 ±1.2% | 353129.62 ±2.9% | 372288.31 ±0.6% | – | 0.983 | 0.994 | 1.06 | – |
| BitSet contains_unchecked 1M random | bit-set (Rust) | 376887.19 ±0.4% | 380671.97 ±0.3% | 352778.41 ±0.3% | 496611.09 ±0.6% | 491913.25 ±0.6% | 1.32 | 1.3 | 1.4 | 1.32 |
| BitSet contains_unchecked 1M random | DynamicBitSet (Zig) | 376981.31 ±0.5% | 383376.03 ±1.9% | 352221.62 ±0.6% | 355728.62 ±1.0% | – | 0.944 | 0.937 | 1.01 | – |
| BitSet union 1M bits | std::bitset (C++) | 1614.62 ±1.8% | 1569.61 ±0.2% | 1597.57 ±0.3% | 1624.15 ±1.9% | – | 1.01 | 0.995 | 0.995 | – |
| BitSet union 1M bits | bit-set (Rust) | 1614.85 ±2.1% | 1622.49 ±1.3% | 1594.11 ±1.3% | 6337.51 ±1.5% | 12534.72 ±2.3% | 3.92 | 3.94 | 3.91 | 7.87 |
| BitSet union 1M bits | DynamicBitSet (Zig) | 1601.15 ±0.3% | 1588.91 ±0.8% | 1595.58 ±0.2% | 3533.96 ±1.6% | – | 2.21 | 2.21 | 2.2 | – |
| BitSet count 1M bits | std::bitset (C++) | 855.90 ±2.2% | 847.20 ±1.2% | 852.16 ±1.2% | 1813.78 ±2.2% | – | 2.12 | 2.13 | 2.11 | – |
| BitSet count 1M bits | bit-set (Rust) | 850.00 ±1.5% | 849.15 ±2.0% | 842.86 ±1.2% | 1798.00 ±1.0% | 1735.28 ±3.0% | 2.12 | 2.12 | 2.12 | 2.11 |
| BitSet count 1M bits | DynamicBitSet (Zig) | 831.75 ±2.1% | 818.99 ±1.0% | 825.63 ±2.2% | 2328.51 ±0.5% | – | 2.8 | 2.81 | 2.83 | – |
| BitSet walk 1% of 1M | std::bitset (C++) | 11878.01 ±1.2% | 13353.32 ±3.4% | 13129.23 ±2.6% | 22434.56 ±0.2% | – | 1.89 | 1.69 | 1.76 | – |
| BitSet walk 1% of 1M | bit-set (Rust) | 11868.34 ±1.9% | 13236.64 ±1.8% | 13062.91 ±1.0% | 13397.30 ±1.8% | 13732.88 ±3.4% | 1.13 | 0.967 | 0.952 | 1.01 |
| BitSet walk 1% of 1M | DynamicBitSet (Zig) | 11896.03 ±2.4% | 13200.98 ±2.0% | 12974.12 ±0.7% | 11824.82 ±1.0% | – | 0.994 | 0.836 | 0.999 | – |
| BitSet walk 50% of 1M | std::bitset (C++) | 208636.75 ±1.7% | 201581.39 ±1.0% | 202952.73 ±2.1% | 1215471.56 ±1.0% | – | 5.83 | 5.84 | 5.83 | – |
| BitSet walk 50% of 1M | bit-set (Rust) | 195233.64 ±0.2% | 201470.72 ±0.7% | 202967.00 ±0.5% | 190647.19 ±0.3% | 227287.50 ±1.4% | 0.977 | 0.974 | 1.12 | 1.12 |
| BitSet walk 50% of 1M | DynamicBitSet (Zig) | 196920.61 ±1.1% | 205245.56 ±2.2% | 204286.69 ±2.4% | 193146.75 ±0.3% | – | 0.981 | 1.26 | 0.981 | – |
| Builder append, line | absl::StrAppend (C++) | 11.85 ±1.9% | 11.87 ±2.7% | 11.57 ±2.8% | 30.88 ±2.6% | – | 2.61 | 2.71 | 2.83 | – |
| Builder append, line | std::string += (C++) | 11.83 ±11.3% | 12.29 ±3.3% | 11.36 ±1.6% | 19.36 ±5.6% | – | 1.64 | 1.62 | 2.13 | – |
| Builder append, line | push_str with itoa (Rust) | 11.73 ±1.6% | 12.00 ±2.3% | 11.49 ±2.3% | 13.63 ±1.1% | 13.69 ±1.8% | 1.16 | 1.13 | 1.16 | 1.18 |
| Builder append, line | reserved appendSlice (Zig) | 11.90 ±3.2% | 12.27 ±2.5% | 11.41 ±1.1% | 16.20 ±3.1% | – | 1.36 | 1.26 | 1.28 | – |
| Builder printf, line | snprintf (C) | 30.29 ±2.6% | 30.86 ±1.6% | 32.97 ±1.4% | 63.30 ±3.2% | – | 2.09 | 2.09 | 1.93 | – |
| Builder printf, line | fmt::format_to (C++) | 30.94 ±4.1% | 30.47 ±1.9% | 33.15 ±1.7% | 72.76 ±3.2% | – | 2.35 | 2.26 | 2.25 | – |
| Builder printf, line | write! (Rust) | 29.72 ±2.6% | 30.19 ±2.6% | 32.89 ±1.1% | 38.02 ±2.9% | 41.47 ±5.2% | 1.28 | 1.34 | 1.23 | 1.25 |
| Builder printf, line | ArrayList.print (Zig) | 30.82 ±2.2% | 30.30 ±3.1% | 32.93 ±2.1% | 17.96 ±1.0% | – | 0.583 | 0.625 | 0.576 | – |
| Builder over char[256], line | fresh memory_buffer (C++) | 12.14 ±1.3% | 12.36 ±2.2% | 11.92 ±2.2% | 72.41 ±2.3% | – | 5.97 | 5.66 | 6.25 | – |
| Builder over char[256], line | fresh String (Rust) | 12.23 ±1.9% | 12.33 ±1.7% | 11.99 ±1.8% | 78.15 ±0.5% | 79.23 ±1.0% | 6.39 | 7.87 | 6.5 | 6.56 |
| Builder over char[256], line | ArrayList over [256]u8 (Zig) | 12.09 ±1.1% | 12.19 ±1.4% | 12.16 ±1.3% | 15.43 ±1.0% | – | 1.28 | 1.22 | 1.22 | – |
| Builder append, 1000 lines | absl::StrAppend (C++) | 12475.23 ±1.7% | 12272.90 ±5.0% | 12833.35 ±3.4% | 52513.47 ±1.9% | – | 4.21 | 4.33 | 4.19 | – |
| Builder append, 1000 lines | std::string += (C++) | 12498.46 ±1.5% | 12299.08 ±3.6% | 12918.05 ±0.9% | 31681.64 ±1.6% | – | 2.53 | 2.61 | 2.51 | – |
| Builder append, 1000 lines | push_str with itoa (Rust) | 12296.88 ±1.1% | 12301.55 ±3.2% | 12837.94 ±2.0% | 13224.94 ±2.7% | 15517.81 ±1.6% | 1.08 | 1.21 | 1.23 | 1.22 |
| Builder append, 1000 lines | reserved appendSlice (Zig) | 12390.79 ±1.3% | 12355.15 ±3.8% | 13203.79 ±4.5% | 15891.38 ±2.5% | – | 1.28 | 1.35 | 1.24 | – |
| Builder printf, 1000 lines | fmt::format_to (C++) | 35076.72 ±3.6% | 34605.40 ±2.8% | 35171.37 ±1.2% | 90456.47 ±2.3% | – | 2.58 | 2.52 | 2.54 | – |
| Builder printf, 1000 lines | write! (Rust) | 35446.57 ±3.3% | 34734.40 ±1.8% | 34930.48 ±1.3% | 42575.34 ±3.5% | 45664.29 ±1.4% | 1.2 | 1.27 | 1.25 | 1.28 |
| Builder printf, 1000 lines | ArrayList.print (Zig) | 35325.44 ±2.8% | 34266.11 ±1.4% | 35103.17 ±2.0% | 27734.16 ±2.2% | – | 0.785 | 0.815 | 0.833 | – |
| csv read, nfl.csv | zsv, fast engine (C) | 384352.59 ±1.4% | 381881.06 ±0.8% | 386544.06 ±1.4% | 472477.88 ±1.6% | – | 1.23 | 1.23 | 1.25 | – |
| csv read, nfl.csv | csv (Rust) | 387724.53 ±1.6% | 383234.72 ±1.5% | 382060.06 ±1.4% | 1063168.62 ±1.3% | 1086325.94 ±1.7% | 2.74 | 2.73 | 2.79 | 2.81 |
| csv read, worldcitiespop.csv | zsv, fast engine (C) | 435382.03 ±1.6% | 435995.12 ±2.1% | 431135.81 ±0.6% | 479710.12 ±1.4% | – | 1.1 | 1.09 | 1.13 | – |
| csv read, worldcitiespop.csv | csv (Rust) | 440446.69 ±0.7% | 430310.34 ±1.4% | 433122.31 ±1.3% | 1123520.50 ±1.4% | 1132643.56 ±1.6% | 2.55 | 2.57 | 2.63 | 2.62 |
| csv read, gtfs-mbta-stop-times.csv | zsv, fast engine (C) | 294801.27 ±1.3% | 293810.34 ±1.0% | 360422.14 ±15.4% | 319320.09 ±1.0% | – | 1.08 | 1.08 | 1.08 | – |
| csv read, gtfs-mbta-stop-times.csv | csv (Rust) | 298414.09 ±1.7% | 295279.20 ±1.3% | 307758.59 ±1.5% | 638100.81 ±0.3% | 648712.75 ±5.3% | 2.14 | 2.14 | 2.21 | 2.18 |
| csv read, mixed | zsv, fast engine (C) | 1702788.25 ±1.3% | 1687159.00 ±1.6% | 2238826.25 ±20.7% | 1907006.62 ±1.6% | – | 1.12 | 1.12 | 1.23 | – |
| csv read, mixed | csv (Rust) | 1699895.38 ±1.5% | 1686696.50 ±0.4% | 1743451.62 ±2.2% | 4446333.75 ±1.4% | 4687811.25 ±2.2% | 2.62 | 2.6 | 2.66 | 2.71 |
| csv read, quoted | zsv, fast engine (C) | 1475637.12 ±2.9% | 1401472.50 ±1.3% | 1494095.25 ±4.0% | 1425330.75 ±5.3% | – | 0.966 | 0.972 | 0.955 | – |
| csv read, quoted | csv (Rust) | 1408151.50 ±0.6% | 1402452.25 ±1.2% | 1440296.38 ±1.0% | 3658962.75 ±0.7% | 3808013.75 ±2.1% | 2.6 | 2.59 | 2.69 | 2.7 |
| csv two columns of numbers, worldcitiespop.csv | csv (Rust) | 975133.94 ±0.7% | 972366.31 ±1.4% | 969859.75 ±1.8% | 1682328.12 ±1.2% | 1724206.62 ±2.6% | 1.73 | 1.73 | 1.78 | 1.74 |
| csv::Reader::from, 64 KiB, nfl.csv | Reader::over (std) | 524617.75 ±1.2% | 539724.53 ±2.7% | 526337.28 ±1.5% | 386437.31 ±2.3% | – | 0.737 | 0.742 | 0.736 | – |
| csv::Reader::from, 64 KiB, worldcitiespop.csv | Reader::over (std) | 588566.72 ±1.6% | 581622.22 ±1.8% | 598695.31 ±2.4% | 436317.03 ±0.4% | – | 0.741 | 0.744 | 0.735 | – |
| csv::Reader::from, 64 KiB, gtfs-mbta-stop-times.csv | Reader::over (std) | 376337.59 ±1.7% | 374375.56 ±0.6% | 385660.16 ±1.6% | 297033.59 ±1.4% | – | 0.789 | 0.786 | 0.79 | – |
| csv::Reader::from, 64 KiB, mixed | Reader::over (std) | 2356122.88 ±1.9% | 2325001.25 ±1.6% | 2501797.12 ±1.9% | 1707397.38 ±1.5% | – | 0.725 | 0.729 | 0.714 | – |
| csv::Reader::from, 64 KiB, quoted | Reader::over (std) | 1989951.50 ±1.6% | 1987300.88 ±1.9% | 2196010.88 ±1.1% | 1399053.38 ±1.1% | – | 0.703 | 0.706 | 0.711 | – |
| csv write, nfl.csv | csv (Rust) | 755602.56 ±1.8% | 735507.38 ±0.7% | 832323.81 ±1.4% | 946942.88 ±1.6% | 935323.56 ±2.6% | 1.25 | 1.27 | 1.26 | 1.23 |
| csv write, worldcitiespop.csv | csv (Rust) | 879011.62 ±2.7% | 848172.25 ±0.3% | 925199.06 ±1.1% | 1024977.06 ±2.0% | 1033909.62 ±5.1% | 1.17 | 1.2 | 1.2 | 1.17 |
| csv write, gtfs-mbta-stop-times.csv | csv (Rust) | 468230.38 ±1.5% | 462132.59 ±1.2% | 496036.19 ±2.2% | 469063.28 ±1.5% | 460262.50 ±2.1% | 1 | 1.02 | 1.02 | 0.978 |
| csv write, mixed | csv (Rust) | 2990661.00 ±1.5% | 2940378.00 ±2.8% | 3118514.50 ±1.9% | 4192177.50 ±1.8% | 4242375.00 ±1.0% | 1.4 | 1.41 | 1.36 | 1.4 |
| csv write, quoted | csv (Rust) | 2031918.12 ±3.1% | 1933571.25 ±1.6% | 2094308.75 ±4.3% | 2927734.50 ±1.3% | 2964122.00 ±3.2% | 1.44 | 1.48 | 1.45 | 1.45 |
| deque steady 1000 ints | ring buffer (C) | 0.66 ±0.8% | 0.65 ±1.1% | 0.66 ±1.1% | 0.80 ±1.1% | – | 1.22 | 1.25 | 1.22 | – |
| deque steady 1000 ints | std::deque (C++) | 0.66 ±0.5% | 0.66 ±1.1% | 0.67 ±1.1% | 1.30 ±0.5% | – | 1.96 | 2.01 | 1.95 | – |
| deque steady 1000 ints | VecDeque (Rust) | 0.66 ±0.7% | 0.64 ±0.5% | 0.66 ±0.4% | 1.35 ±0.9% | 1.26 ±1.1% | 2.04 | 2.1 | 1.98 | 1.97 |
| deque steady 1000 ints | Deque (Zig) | 0.66 ±0.5% | 0.65 ±2.5% | 0.66 ±0.8% | 2.19 ±0.3% | – | 3.3 | 3.43 | 3.31 | – |
| deque push_back 100000 ints | ring buffer (C) | 29682.74 ±1.6% | 37698.09 ±1.3% | 28869.92 ±0.8% | 42635.94 ±1.3% | – | 1.44 | 1.12 | 1.43 | – |
| deque push_back 100000 ints | std::deque (C++) | 29141.65 ±1.8% | 37914.61 ±0.9% | 29421.71 ±1.8% | 72713.61 ±1.8% | – | 2.5 | 1.79 | 2.41 | – |
| deque push_back 100000 ints | VecDeque (Rust) | 29126.24 ±1.7% | 37919.78 ±1.2% | 28992.57 ±1.5% | 42783.77 ±1.5% | 42527.91 ±1.0% | 1.47 | 1.13 | 1.47 | 1.47 |
| deque push_back 100000 ints | Deque (Zig) | 28747.85 ±0.3% | 37876.09 ±0.9% | 31001.45 ±3.8% | 77890.22 ±0.6% | – | 2.71 | 2.3 | 2.69 | – |
| deque push_front 100000 ints | ring buffer (C) | 39689.71 ±0.3% | 39757.06 ±1.1% | 38379.72 ±0.3% | 47714.33 ±0.3% | – | 1.2 | 1.23 | 1.2 | – |
| deque push_front 100000 ints | std::deque (C++) | 43739.32 ±1.9% | 42989.14 ±1.6% | 43600.34 ±1.4% | 67475.15 ±0.9% | – | 1.54 | 1.56 | 1.55 | – |
| deque push_front 100000 ints | VecDeque (Rust) | 42875.81 ±0.5% | 42433.05 ±1.7% | 42417.47 ±0.8% | 61866.91 ±1.7% | 60649.03 ±1.4% | 1.44 | 1.44 | 1.44 | 1.45 |
| deque push_front 100000 ints | Deque (Zig) | 43283.21 ±0.6% | 42123.82 ±0.8% | 43204.49 ±1.7% | 71465.26 ±1.7% | – | 1.65 | 1.64 | 1.68 | – |
| deque reads in 100000 ints | ring buffer (C) | 0.50 ±0.8% | 0.49 ±1.8% | 0.50 ±1.1% | 0.41 ±1.3% | – | 0.831 | 0.819 | 0.755 | – |
| deque reads in 100000 ints | std::deque (C++) | 0.50 ±1.3% | 0.50 ±2.3% | 0.51 ±1.6% | 0.76 ±1.7% | – | 1.54 | 1.52 | 1.53 | – |
| deque reads in 100000 ints | VecDeque (Rust) | 0.49 ±2.0% | 0.50 ±1.2% | 0.50 ±1.8% | 0.60 ±1.5% | 0.63 ±0.4% | 1.23 | 1.22 | 1.22 | 1.26 |
| deque reads in 100000 ints | Deque (Zig) | 0.48 ±0.6% | 0.50 ±1.4% | 0.51 ±0.3% | 0.47 ±0.9% | – | 0.964 | 1.01 | 0.955 | – |
| deque reads at_unchecked in 100000 ints | ring buffer (C) | 0.41 ±1.3% | 0.42 ±1.6% | 0.38 ±0.5% | 0.41 ±1.4% | – | 1.01 | 0.999 | 0.993 | – |
| deque reads at_unchecked in 100000 ints | std::deque (C++) | 0.41 ±1.4% | 0.41 ±1.0% | 0.38 ±1.2% | 0.77 ±0.8% | – | 1.87 | 1.89 | 2.04 | – |
| deque reads at_unchecked in 100000 ints | VecDeque (Rust) | 0.41 ±1.2% | 0.41 ±1.1% | 0.38 ±1.7% | 0.61 ±0.5% | 0.64 ±0.6% | 1.49 | 1.5 | 1.62 | 1.54 |
| deque reads at_unchecked in 100000 ints | Deque (Zig) | 0.41 ±1.4% | 0.42 ±2.5% | 0.38 ±1.7% | 0.51 ±0.6% | – | 1.24 | 1.17 | 1.27 | – |
| to_hex 4 KiB | absl::BytesToHexString (C++) | 171.36 ±3.6% | 160.72 ±1.5% | 156.21 ±3.3% | 1402.89 ±2.7% | – | 8.19 | 8.42 | 8.48 | – |
| to_hex 4 KiB | hex::encode_to_slice (Rust) | 160.91 ±2.6% | 158.32 ±1.5% | 155.01 ±0.7% | 1398.72 ±2.7% | 1366.03 ±0.3% | 8.69 | 8.72 | 8.85 | 8.7 |
| from_hex to 4 KiB | hex::decode_to_slice (Rust) | 480.44 ±2.0% | 486.48 ±2.1% | 486.30 ±1.5% | 4777.76 ±1.8% | 5509.93 ±1.6% | 9.94 | 10.8 | 10.8 | 11.3 |
| from_hex to 4 KiB | fmt.hexToBytes (Zig) | 502.29 ±1.6% | 470.97 ±0.7% | 484.20 ±1.2% | 4744.67 ±3.2% | – | 9.45 | 7.29 | 7.28 | – |
| to_base64 4 KiB | simdutf (C++) | 540.80 ±1.3% | 540.00 ±1.0% | 537.99 ±2.3% | 44.25 ±1.2% | – | 0.0818 | 0.0813 | 0.0817 | – |
| to_base64 4 KiB | absl::Base64Escape (C++) | 536.89 ±1.6% | 528.89 ±1.5% | 532.09 ±1.2% | 1140.82 ±0.6% | – | 2.12 | 2.14 | 2.13 | – |
| to_base64 4 KiB | base64 (Rust) | 527.04 ±1.9% | 528.36 ±0.9% | 525.15 ±1.3% | 1284.83 ±1.1% | 1278.76 ±1.9% | 2.44 | 2.48 | 2.47 | 2.39 |
| to_base64 4 KiB | base64.standard.Encoder (Zig) | 532.74 ±2.0% | 525.27 ±0.4% | 529.50 ±1.2% | 2206.90 ±2.5% | – | 4.14 | 4.18 | 4.11 | – |
| from_base64 to 4 KiB | simdutf (C++) | 710.37 ±2.0% | 713.40 ±1.6% | 718.06 ±1.8% | 80.52 ±1.7% | – | 0.113 | 0.112 | 0.113 | – |
| from_base64 to 4 KiB | absl::Base64Unescape (C++) | 705.76 ±1.5% | 709.96 ±1.9% | 694.86 ±1.9% | 1709.28 ±1.0% | – | 2.42 | 2.42 | 2.41 | – |
| from_base64 to 4 KiB | base64 (Rust) | 733.19 ±2.8% | 696.97 ±1.4% | 703.84 ±1.2% | 1623.22 ±2.1% | 1439.94 ±0.6% | 2.21 | 2.21 | 2.18 | 2.05 |
| from_base64 to 4 KiB | base64.standard.Decoder (Zig) | 696.10 ±1.2% | 695.02 ±1.0% | 693.63 ±1.9% | 1140.26 ±1.3% | – | 1.64 | 1.64 | 1.62 | – |
| from_base64 to 4 KiB, in lines | simdutf (C++) | 1240.37 ±0.6% | 1258.81 ±2.4% | 1244.51 ±1.5% | 157.88 ±0.9% | – | 0.127 | 0.129 | 0.126 | – |
| from_base64 to 4 KiB, in lines | absl::Base64Unescape (C++) | 1249.84 ±3.2% | 1273.52 ±1.2% | 1235.96 ±1.3% | 1875.70 ±1.2% | – | 1.5 | 1.48 | 1.51 | – |
| to_url 4 KiB of words | percent_encode (Rust) | 2392.61 ±1.8% | 2493.44 ±0.5% | 2352.28 ±1.2% | 6808.49 ±2.6% | 7017.07 ±1.9% | 2.85 | 2.52 | 2.67 | 2.91 |
| from_url to 4 KiB of words | percent_decode (Rust) | 2067.66 ±1.4% | 2062.09 ±1.6% | 2614.25 ±2.7% | 2673.38 ±1.2% | 2716.96 ±1.4% | 1.29 | 1.31 | 1.04 | 1.04 |
| from_url to 4 KiB of words | Uri.percentDecodeBackwards (Zig) | 2083.97 ±1.0% | 2012.86 ±0.9% | 2553.43 ±0.7% | 3727.49 ±0.6% | – | 1.79 | 1.3 | 1.03 | – |
| format_int | snprintf %lld (C) | 4.92 ±1.9% | 4.94 ±3.5% | 5.09 ±4.9% | 27.03 ±2.2% | – | 5.49 | 5.47 | 5.46 | – |
| format_int | to_chars (C++) | 4.93 ±1.5% | 4.97 ±2.8% | 5.06 ±1.7% | 6.25 ±2.2% | – | 1.27 | 1.31 | 1.25 | – |
| format_int | itoa (Rust) | 4.91 ±1.6% | 4.93 ±1.0% | 5.02 ±1.7% | 4.77 ±2.9% | 4.96 ±2.2% | 0.973 | 0.975 | 0.962 | 0.989 |
| format_int | Display (Rust) | 4.92 ±2.1% | 4.89 ±2.4% | 5.07 ±4.2% | 15.20 ±2.6% | 14.83 ±2.2% | 3.09 | 3.18 | 3.04 | 2.89 |
| format_int | fmt.printInt (Zig) | 4.89 ±3.6% | 4.90 ±0.7% | 5.07 ±3.1% | 7.04 ±1.7% | – | 1.44 | 1.44 | 1.4 | – |
| format_double | snprintf %.17g (C) | 17.95 ±4.2% | 17.41 ±2.4% | 18.16 ±2.6% | 321.09 ±3.1% | – | 17.9 | 18.9 | 18 | – |
| format_double | to_chars (C++) | 17.29 ±2.6% | 17.04 ±10.4% | 18.27 ±2.5% | 26.79 ±2.8% | – | 1.55 | 1.57 | 1.48 | – |
| format_double | zmij (Rust) | 17.20 ±2.3% | 17.39 ±1.3% | 17.96 ±1.9% | 14.08 ±2.5% | 14.11 ±2.8% | 0.818 | 0.819 | 0.781 | 0.809 |
| format_double | Debug (Rust) | 17.25 ±1.6% | 17.57 ±1.3% | 17.61 ±1.7% | 70.58 ±4.8% | 80.18 ±1.0% | 4.09 | 4.48 | 4.44 | 4.61 |
| format_double | fmt.float.render (Zig) | 17.58 ±2.4% | 17.27 ±2.2% | 17.53 ±1.6% | 24.22 ±2.7% | – | 1.38 | 1.38 | 1.35 | – |
| parse_int | strtoll (C) | 5.65 ±1.2% | 5.70 ±1.5% | 5.21 ±1.2% | 12.98 ±3.0% | – | 2.3 | 2.35 | 2.56 | – |
| parse_int | from_chars (C++) | 5.72 ±4.3% | 5.61 ±1.6% | 5.13 ±2.2% | 8.70 ±2.5% | – | 1.52 | 1.53 | 1.67 | – |
| parse_int | str::parse (Rust) | 5.83 ±3.1% | 5.77 ±2.6% | 5.20 ±2.7% | 7.02 ±2.3% | 6.95 ±2.1% | 1.2 | 1.22 | 1.35 | 1.21 |
| parse_int | fmt.parseInt (Zig) | 5.62 ±1.9% | 5.75 ±8.0% | 5.22 ±3.2% | 9.24 ±1.9% | – | 1.65 | 1.69 | 1.81 | – |
| parse_double | strtod (C) | 16.18 ±3.7% | 16.59 ±1.5% | 16.69 ±4.9% | 98.62 ±6.7% | – | 6.1 | 6.61 | 6.72 | – |
| parse_double | from_chars (C++) | 15.62 ±2.4% | 16.35 ±5.5% | 16.81 ±1.5% | 15.14 ±3.7% | – | 0.969 | 0.968 | 0.988 | – |
| parse_double | str::parse (Rust) | 15.76 ±3.5% | 16.32 ±3.4% | 16.58 ±0.7% | 15.81 ±4.4% | 16.32 ±3.0% | 1 | 0.972 | 1.01 | 1.01 |
| parse_double | fmt.parseFloat (Zig) | 16.78 ±2.5% | 16.35 ±2.2% | 16.64 ±2.4% | 22.72 ±4.0% | – | 1.35 | 1.36 | 1.33 | – |
| DateTime::format, RFC 3339 | gmtime_r and snprintf (C) | 23.43 ±1.5% | 23.69 ±2.1% | 19.85 ±2.9% | 139.23 ±1.2% | – | 5.94 | 6.14 | 7.16 | – |
| DateTime::format, RFC 3339 | std::format of sys_time (C++) | 23.37 ±1.1% | 23.60 ±1.6% | 19.85 ±2.6% | 181.43 ±1.2% | – | 7.76 | 7.86 | 9.16 | – |
| DateTime::format, RFC 3339 | jiff Timestamp Display (Rust) | 23.41 ±1.4% | 23.30 ±2.0% | 19.74 ±0.9% | 30.74 ±0.6% | 32.00 ±1.7% | 1.31 | 1.32 | 1.58 | 1.34 |
| DateTime::parse, RFC 3339 | sscanf and timegm (C) | 19.73 ±3.9% | 20.34 ±3.4% | 19.38 ±1.6% | 204.70 ±3.9% | – | 10.4 | 10.1 | 10.8 | – |
| DateTime::parse, RFC 3339 | jiff Timestamp FromStr (Rust) | 19.53 ±2.8% | 19.77 ±1.7% | 19.41 ±1.1% | 28.20 ±4.9% | 25.17 ±0.6% | 1.44 | 1.44 | 1.43 | 1.29 |
| fs::read_file, 64 KiB | std::fs::read (Rust) | 5705.63 ±0.3% | 5720.67 ±0.3% | 5708.37 ±0.2% | 5829.34 ±0.4% | 5834.54 ±1.7% | 1.02 | 1.02 | 1.02 | 1.02 |
| fs::read_file, 64 KiB | ifstream and rdbuf (C++) | 5710.43 ±0.2% | 5499.85 ±0.8% | 5732.68 ±0.3% | 48700.20 ±0.8% | – | 8.53 | 8.49 | 9.1 | – |
| fs::read_file, 64 KiB | open, fstat, read (C) | 5696.59 ±0.2% | 5601.60 ±0.4% | 5708.02 ±0.2% | 5660.93 ±0.4% | – | 0.994 | 0.991 | 0.996 | – |
| fs::read_file, 64 KiB | Dir.readFileAlloc (Zig) | 5703.60 ±0.3% | 5599.25 ±0.5% | 5680.10 ±0.2% | 5498.68 ±0.2% | – | 0.964 | 0.961 | 0.97 | – |
| fs::Dir, 1,000 entries | read_dir and file_type (Rust) | 179014.89 ±0.4% | 173267.47 ±0.6% | 178210.64 ±0.3% | 185457.31 ±0.9% | 185685.98 ±0.5% | 1.04 | 1.05 | 1.04 | 1.04 |
| fs::Dir, 1,000 entries | directory_iterator (C++) | 179090.14 ±0.6% | 173303.58 ±1.2% | 178518.05 ±0.4% | 368143.91 ±1.5% | – | 2.06 | 2.09 | 2.05 | – |
| fs::Dir, 1,000 entries | readdir (C) | 179631.53 ±0.7% | 172990.67 ±2.1% | 179045.86 ±0.6% | 176010.12 ±1.2% | – | 0.98 | 0.995 | 0.98 | – |
| fs::Dir, 1,000 entries | Dir.iterate (Zig) | 179106.83 ±0.5% | 172299.30 ±0.4% | 178585.55 ±0.7% | 189836.41 ±0.7% | – | 1.06 | 1.08 | 1.06 | – |
| path::normalize, 8 paths | lexically_normal (C++) | 216.97 ±0.3% | 181.77 ±0.8% | 212.33 ±0.8% | 2337.83 ±0.3% | – | 10.8 | 13 | 10.9 | – |
| path::normalize, 8 paths | fs.path.resolveAllocPosix (Zig) | 211.87 ±0.6% | 177.20 ±1.4% | 213.18 ±1.8% | 395.30 ±1.3% | – | 1.87 | 1.94 | 1.83 | – |
| rapidhash 16 bytes | rapidhash.h (C) | 0.93 ±2.2% | 0.93 ±2.0% | 0.94 ±1.8% | 0.96 ±2.1% | – | 1.04 | 1.11 | 1.03 | – |
| rapidhash 16 bytes | std::hash (C++) | 0.93 ±2.5% | 0.92 ±2.6% | 0.93 ±3.6% | 2.43 ±1.8% | – | 2.61 | 2.86 | 2.65 | – |
| rapidhash 16 bytes | foldhash (Rust) | 0.93 ±2.2% | 0.93 ±2.3% | 0.92 ±1.3% | 0.72 ±2.3% | 0.71 ±1.8% | 0.781 | 0.749 | 0.766 | 0.748 |
| rapidhash 16 bytes | XxHash3 (Zig) | 0.96 ±10.2% | 0.92 ±0.9% | 0.94 ±1.6% | 1.43 ±12.1% | – | 1.48 | 1.54 | 1.57 | – |
| rapidhash 4 KiB | rapidhash.h (C) | 117.58 ±1.5% | 116.86 ±1.7% | 118.27 ±1.7% | 120.03 ±2.5% | – | 1.02 | 0.97 | 0.972 | – |
| rapidhash 4 KiB | std::hash (C++) | 118.15 ±2.3% | 115.06 ±1.1% | 118.00 ±2.2% | 414.19 ±2.1% | – | 3.51 | 3.53 | 3.57 | – |
| rapidhash 4 KiB | foldhash (Rust) | 117.36 ±1.8% | 115.42 ±1.1% | 117.33 ±0.6% | 118.98 ±1.8% | 120.93 ±1.5% | 1.01 | 1.03 | 1.03 | 1.03 |
| rapidhash 4 KiB | Wyhash (Zig) | 116.91 ±2.6% | 117.91 ±1.4% | 117.52 ±1.6% | 121.27 ±2.7% | – | 1.04 | 1.02 | 1.04 | – |
| siphash13 16 bytes | DefaultHasher (Rust) | 6.14 ±2.1% | 6.18 ±2.0% | 6.32 ±3.2% | 7.43 ±1.7% | 7.70 ±2.9% | 1.21 | 2.62 | 1.19 | 1.22 |
| siphash13 16 bytes | SipHash64(1, 3) (Zig) | 6.09 ±2.7% | 6.10 ±1.2% | 6.23 ±3.2% | 10.66 ±2.7% | – | 1.75 | 1.74 | 1.78 | – |
| crc32::update 4 KiB | zlib crc32 (C) | 61.24 ±3.3% | 58.55 ±3.8% | 59.59 ±2.4% | 782.74 ±4.0% | – | 12.8 | 13.3 | 13.2 | – |
| crc32::update 4 KiB | libdeflate (C) | 64.29 ±5.7% | 59.29 ±2.2% | 60.21 ±1.4% | 237.03 ±4.8% | – | 3.69 | 3.65 | 3.65 | – |
| crc32::update 4 KiB | crc32fast (Rust) | 58.15 ±1.0% | 58.91 ±2.3% | 59.74 ±3.0% | 73.26 ±1.7% | 74.12 ±3.4% | 1.26 | 1.23 | 1.24 | 1.19 |
| crc32::update 4 KiB | zlib-rs (Rust) | 60.83 ±5.7% | 59.33 ±1.3% | 59.65 ±1.2% | 228.35 ±5.9% | 223.08 ±4.4% | 3.75 | 3.72 | 3.72 | 3.52 |
| crc32::update 4 KiB | hash.Crc32 (Zig) | 58.81 ±0.8% | 60.03 ±2.8% | 59.97 ±2.2% | 6816.60 ±1.6% | – | 116 | 115 | 115 | – |
| Heap push+pop 100000 ints | priority_queue (C++) | 2793468.00 ±0.3% | 2779419.00 ±0.2% | 2791714.00 ±0.4% | 5242558.50 ±0.3% | – | 1.88 | 1.83 | 1.89 | – |
| Heap push+pop 100000 ints | BinaryHeap (Rust) | 2790417.50 ±2.1% | 2811134.25 ±0.4% | 2791672.00 ±1.0% | 3330341.25 ±1.9% | 3398682.50 ±2.3% | 1.19 | 1.18 | 1.19 | 1.22 |
| Heap push+pop 100000 ints | PriorityQueue (Zig) | 2777154.75 ±1.7% | 2809697.25 ±0.5% | 2778890.25 ±2.3% | 5049839.50 ±0.6% | – | 1.82 | 1.81 | 1.8 | – |
| Heap push+pop 100000 records | priority_queue (C++) | 4492546.00 ±3.5% | 4551068.50 ±1.8% | 4338624.50 ±1.4% | 7021184.50 ±2.5% | – | 1.56 | 1.54 | 1.53 | – |
| Heap push+pop 100000 records | BinaryHeap (Rust) | 4575931.00 ±1.0% | 4468271.00 ±2.0% | 4414001.50 ±2.4% | 6146592.00 ±1.4% | 5811116.50 ±0.7% | 1.34 | 1.34 | 1.31 | 1.33 |
| Heap push+pop 100000 records | PriorityQueue (Zig) | 4500071.25 ±2.0% | 4384144.50 ±0.8% | 4453565.25 ±1.2% | 7262284.50 ±1.4% | – | 1.61 | 1.64 | 1.62 | – |
| Heap hold 1000 pairs | priority_queue (C++) | 142760.02 ±0.7% | 140484.03 ±1.7% | 140929.27 ±1.7% | 332883.97 ±0.7% | – | 2.33 | 2.33 | 2.36 | – |
| Heap hold 1000 pairs | BinaryHeap (Rust) | 145362.87 ±2.0% | 142074.08 ±0.9% | 145241.94 ±0.8% | 152209.81 ±2.9% | 151948.79 ±0.7% | 1.05 | 1.03 | 1.02 | 1.05 |
| Heap hold 1000 pairs | PriorityQueue (Zig) | 144239.55 ±1.5% | 143447.21 ±1.3% | 147953.54 ±1.8% | 322807.30 ±1.6% | – | 2.24 | 2.29 | 2.23 | – |
| Heap hold 100000 pairs | priority_queue (C++) | 35653833.00 ±1.9% | 35327946.00 ±1.0% | 35027125.00 ±1.4% | 66983897.00 ±1.3% | – | 1.88 | 1.85 | 1.87 | – |
| Heap hold 100000 pairs | BinaryHeap (Rust) | 37750672.00 ±1.0% | 37780045.00 ±1.2% | 36983017.00 ±1.2% | 55018461.00 ±0.7% | 54881533.00 ±1.7% | 1.46 | 1.45 | 1.47 | 1.46 |
| Heap hold 100000 pairs | PriorityQueue (Zig) | 37648420.00 ±0.6% | 37438769.00 ±0.9% | 38123245.00 ±1.1% | 64810612.00 ±0.3% | – | 1.72 | 1.69 | 1.73 | – |
| ini read, php.ini-development | inih (C) | 6720.98 ±1.0% | 6915.98 ±3.0% | 6762.21 ±1.2% | 47135.45 ±1.5% | – | 7.01 | 7.24 | 7.09 | – |
| ini read, vim.desktop | inih (C) | 1113.16 ±0.6% | 1108.46 ±0.6% | 1149.14 ±1.8% | 5130.06 ±0.4% | – | 4.61 | 4.58 | 4.47 | – |
| ini read, settings | inih (C) | 1770944.88 ±0.7% | 1777720.12 ±1.9% | 1806431.00 ±2.5% | 5905804.50 ±0.3% | – | 3.33 | 3.33 | 3.28 | – |
| ini read, short | inih (C) | 3646603.50 ±1.3% | 3640011.50 ±1.0% | 3634630.25 ±1.1% | 10449508.00 ±0.5% | – | 2.87 | 2.9 | 2.86 | – |
| FileWriter, 8 writes a line | BufWriter::write_all (Rust) | 11.91 ±1.2% | 12.47 ±2.1% | 12.10 ±1.6% | 12.03 ±2.7% | 12.53 ±0.7% | 1.01 | 0.992 | 1.01 | 1.02 |
| FileWriter, 8 writes a line | std::ofstream << (C++) | 11.52 ±3.2% | 12.38 ±3.0% | 12.12 ±2.1% | 62.93 ±1.4% | – | 5.46 | 5.16 | 5.51 | – |
| FileWriter, 8 writes a line | fwrite per piece (C) | 11.97 ±5.1% | 12.42 ±2.8% | 12.11 ±0.8% | 43.54 ±3.0% | – | 3.64 | 3.51 | 3.71 | – |
| FileWriter, 8 writes a line | File.Writer writeAll (Zig) | 11.90 ±2.9% | 12.38 ±1.7% | 12.00 ±1.2% | 17.52 ±4.6% | – | 1.47 | 1.48 | 1.6 | – |
| FileWriter, a line and a newline | BufWriter::write_all twice (Rust) | 3.53 ±1.1% | 3.37 ±1.4% | 3.40 ±1.8% | 3.28 ±1.9% | 3.58 ±1.5% | 0.93 | 1.05 | 1.02 | 1.02 |
| FileWriter, a line and a newline | std::ofstream << (C++) | 3.59 ±2.2% | 3.34 ±1.3% | 3.47 ±3.0% | 14.78 ±3.3% | – | 4.12 | 4.54 | 4.38 | – |
| FileWriter, a line and a newline | fputs and fputc (C) | 3.56 ±1.4% | 3.36 ±3.0% | 3.43 ±2.4% | 9.84 ±4.2% | – | 2.76 | 3.2 | 3.2 | – |
| FileWriter, a line and a newline | File.Writer writeAll (Zig) | 3.53 ±2.5% | 3.36 ±1.9% | 3.43 ±2.8% | 4.54 ±2.9% | – | 1.28 | 1.28 | 1.24 | – |
| File::write_line, a line | fputs and fputc (C) | 9.50 ±1.5% | 9.46 ±3.3% | 9.74 ±1.2% | 10.52 ±3.5% | – | 1.11 | 1.12 | 1.12 | – |
| Builder printf, FileWriter write | write! on a BufWriter (Rust) | 33.78 ±5.6% | 34.43 ±4.2% | 31.37 ±2.9% | 41.24 ±3.1% | 44.40 ±2.0% | 1.22 | 1.29 | 1.45 | 1.27 |
| Builder printf, FileWriter write | fmt::print to a FILE (C++) | 35.80 ±4.6% | 34.91 ±4.8% | 32.15 ±2.0% | 62.69 ±2.1% | – | 1.75 | 1.76 | 2.01 | – |
| Builder printf, FileWriter write | fprintf (C) | 32.45 ±3.6% | 35.44 ±4.4% | 31.59 ±1.1% | 66.78 ±1.9% | – | 2.06 | 1.9 | 2.18 | – |
| Builder printf, FileWriter write | File.Writer print (Zig) | 35.44 ±4.2% | 36.31 ±2.1% | 31.54 ±1.5% | 20.29 ±3.5% | – | 0.573 | 0.594 | 0.681 | – |
| json parse, repeated keys kept, twitter.json | yyjson_read (C) | 140154.23 ±1.0% | 143629.20 ±1.5% | 144093.69 ±1.6% | 153930.37 ±1.0% | – | 1.1 | 1.03 | 1.02 | – |
| json parse, repeated keys kept, twitter.json | serde_json (Rust) | 144289.19 ±2.7% | 146075.25 ±2.2% | 144597.92 ±2.7% | 1597412.12 ±3.0% | 1596828.50 ±2.7% | 11.1 | 11.1 | 10.9 | 11.1 |
| json parse, repeated keys kept, twitter.json | std.json (Zig) | 141644.33 ±2.0% | 143784.41 ±2.5% | 145045.59 ±2.4% | 1253846.38 ±2.0% | – | 8.85 | 8.75 | 8.63 | – |
| json parse, twitter.json | yyjson_read (C) | 162859.56 ±2.8% | 166093.64 ±3.2% | 167758.94 ±2.4% | 155031.31 ±1.3% | – | 0.952 | 0.9 | 0.881 | – |
| json parse, repeated keys kept, citm_catalog.json | yyjson_read (C) | 355049.06 ±2.3% | 351063.44 ±0.6% | 354823.75 ±1.3% | 366920.16 ±2.2% | – | 1.03 | 1.04 | 1.04 | – |
| json parse, repeated keys kept, citm_catalog.json | serde_json (Rust) | 359095.88 ±5.0% | 351426.94 ±0.7% | 362490.16 ±1.4% | 2423800.25 ±9.1% | 2444077.00 ±2.4% | 6.75 | 6.74 | 6.74 | 6.76 |
| json parse, repeated keys kept, citm_catalog.json | std.json (Zig) | 356630.22 ±2.0% | 354924.53 ±1.1% | 357419.62 ±0.6% | 2498003.00 ±2.5% | – | 7 | 7.01 | 6.96 | – |
| json parse, citm_catalog.json | yyjson_read (C) | 372184.03 ±2.1% | 370567.59 ±1.8% | 369825.12 ±1.6% | 368678.50 ±2.0% | – | 0.991 | 0.985 | 1.01 | – |
| json parse, repeated keys kept, canada.json | yyjson_read (C) | 1421271.12 ±2.2% | 1396031.50 ±1.1% | 1442531.25 ±2.5% | 1265205.81 ±1.5% | – | 0.89 | 0.889 | 0.892 | – |
| json parse, repeated keys kept, canada.json | serde_json (Rust) | 1405298.12 ±1.8% | 1417200.12 ±5.3% | 1437886.50 ±2.8% | 6118341.00 ±3.0% | 5793387.00 ±3.6% | 4.35 | 4.31 | 4.31 | 4.1 |
| json parse, repeated keys kept, canada.json | std.json (Zig) | 1416829.75 ±1.1% | 1400379.38 ±0.5% | 1396641.00 ±2.4% | 7594388.00 ±0.9% | – | 5.36 | 5.24 | 5.29 | – |
| json parse, canada.json | yyjson_read (C) | 1408060.00 ±1.8% | 1410793.25 ±1.8% | 1408419.38 ±1.0% | 1258818.31 ±1.0% | – | 0.894 | 0.882 | 0.892 | – |
| json parse, repeated keys kept, records | yyjson_read (C) | 3944194.75 ±2.6% | 3883684.00 ±1.8% | 4108245.50 ±3.6% | 3638399.00 ±3.0% | – | 0.922 | 0.91 | 0.887 | – |
| json parse, repeated keys kept, records | serde_json (Rust) | 4040900.50 ±1.8% | 4021589.25 ±2.7% | 4025115.50 ±1.8% | 29390733.00 ±2.2% | 31244165.00 ±10.1% | 7.27 | 7.16 | 7.18 | 7.54 |
| json parse, repeated keys kept, records | std.json (Zig) | 3983553.00 ±1.7% | 3949947.75 ±1.7% | 4104552.00 ±1.1% | 18212575.00 ±1.3% | – | 4.57 | 4.62 | 4.53 | – |
| json parse, records | yyjson_read (C) | 4325008.00 ±1.6% | 4292953.75 ±0.8% | 4288947.25 ±1.2% | 3615596.00 ±1.5% | – | 0.836 | 0.825 | 0.816 | – |
| json::Reader, all steps, twitter.json | Document::parse, keys kept (std) | 205799.56 ±3.2% | 206395.34 ±2.3% | 219412.19 ±1.1% | 142013.23 ±2.8% | – | 0.69 | 0.692 | 0.652 | – |
| json::Reader, all steps, citm_catalog.json | Document::parse, keys kept (std) | 504041.34 ±1.5% | 501089.56 ±1.0% | 519544.06 ±2.2% | 358209.09 ±1.6% | – | 0.711 | 0.707 | 0.706 | – |
| json::Reader, all steps, canada.json | Document::parse, keys kept (std) | 1688579.50 ±1.5% | 1667147.75 ±1.7% | 1690303.62 ±1.5% | 1416422.62 ±1.1% | – | 0.839 | 0.844 | 0.838 | – |
| json::Reader, all steps, records | Document::parse, keys kept (std) | 4424591.50 ±1.1% | 4459135.75 ±2.5% | 4509686.25 ±2.0% | 3963368.25 ±1.5% | – | 0.896 | 0.888 | 0.883 | – |
| json four fields, skip | yyjson (C) | 236172.36 ±1.8% | 204021.86 ±1.7% | 258604.34 ±2.2% | 160555.89 ±1.7% | – | 0.68 | 0.763 | 0.599 | – |
| json four fields, skip_unchecked | yyjson (C) | 160674.58 ±1.4% | 129546.41 ±1.5% | 174183.33 ±1.9% | 159858.48 ±3.2% | – | 0.995 | 1.19 | 0.888 | – |
| json write, compact, twitter.json | yyjson_write (C) | 163596.20 ±1.6% | 159284.94 ±0.8% | 162709.06 ±1.8% | 99799.42 ±1.5% | – | 0.61 | 0.622 | 0.575 | – |
| json write, compact, citm_catalog.json | yyjson_write (C) | 333366.00 ±1.1% | 326131.03 ±0.6% | 341665.91 ±0.5% | 156775.81 ±1.8% | – | 0.47 | 0.471 | 0.472 | – |
| json write, compact, canada.json | yyjson_write (C) | 2339806.62 ±2.3% | 2322537.62 ±1.5% | 2376482.12 ±1.1% | 1822947.50 ±1.5% | – | 0.779 | 0.791 | 0.784 | – |
| json write, compact, records | yyjson_write (C) | 4271151.00 ±1.1% | 4278469.75 ±2.7% | 4280562.00 ±0.9% | 3137688.00 ±0.8% | – | 0.735 | 0.743 | 0.752 | – |
| list insert, remove 1000 ints | std::vector (C++) | 36.88 ±1.2% | 36.94 ±2.1% | 36.76 ±1.2% | 37.51 ±0.8% | – | 1.02 | 1.02 | 1.03 | – |
| list insert, remove 1000 ints | Vec (Rust) | 36.71 ±1.1% | 37.20 ±0.7% | 37.08 ±1.4% | 37.00 ±1.4% | 37.05 ±1.5% | 1.01 | 1.01 | 1 | 1 |
| list insert, remove 1000 ints | ArrayList (Zig) | 37.31 ±1.0% | 35.96 ±1.7% | 37.14 ±1.9% | 37.09 ±1.2% | – | 0.994 | 0.998 | 0.993 | – |
| list extend 8 to 4096 ints | std::vector (C++) | 976.35 ±1.3% | 1062.23 ±1.1% | 1065.99 ±1.4% | 1953.96 ±1.4% | – | 2 | 1.92 | 1.82 | – |
| list extend 8 to 4096 ints | Vec (Rust) | 960.31 ±1.6% | 1060.55 ±1.2% | 1064.23 ±1.3% | 965.35 ±1.7% | 972.16 ±1.1% | 1.01 | 0.934 | 1 | 0.92 |
| list extend 8 to 4096 ints | ArrayList (Zig) | 969.27 ±1.3% | 1070.62 ±1.1% | 1063.46 ±0.7% | 1067.64 ±0.9% | – | 1.1 | 0.996 | 1 | – |
| Map get, hit | unordered_map (C++) | 4.91 ±1.7% | 5.98 ±10.0% | 5.44 ±4.2% | 14.62 ±4.9% | – | 2.98 | 2.86 | 2.83 | – |
| Map get, hit | flat_hash_map (C++) | 4.85 ±1.9% | 4.83 ±1.7% | 5.05 ±1.9% | 9.64 ±2.9% | – | 1.99 | 1.99 | 2.07 | – |
| Map get, hit | HashMap SipHash (Rust) | 4.92 ±1.4% | 4.89 ±0.9% | 4.94 ±2.5% | 14.14 ±1.5% | 14.08 ±1.9% | 2.87 | 2.92 | 2.87 | 2.85 |
| Map get, hit | HashMap foldhash (Rust) | 5.25 ±1.1% | 4.82 ±0.8% | 4.90 ±1.6% | 5.73 ±0.9% | 5.38 ±1.3% | 1.09 | 1.1 | 1.1 | 1.1 |
| Map get, hit | StringHashMap (Zig) | 4.92 ±0.9% | 4.88 ±1.0% | 4.96 ±1.3% | 5.58 ±2.5% | – | 1.13 | 1.22 | 1.19 | – |
| Map get, miss | unordered_map (C++) | 2.49 ±0.9% | 2.52 ±2.4% | 2.53 ±0.4% | 14.91 ±5.3% | – | 5.98 | 5.62 | 5.95 | – |
| Map get, miss | flat_hash_map (C++) | 2.65 ±2.9% | 2.64 ±2.1% | 2.58 ±2.9% | 6.85 ±5.1% | – | 2.59 | 2.59 | 2.51 | – |
| Map get, miss | HashMap SipHash (Rust) | 2.51 ±1.2% | 2.61 ±1.8% | 2.55 ±1.6% | 13.83 ±1.0% | 12.24 ±1.3% | 5.51 | 5.45 | 6.03 | 5.13 |
| Map get, miss | HashMap foldhash (Rust) | 2.52 ±2.7% | 2.54 ±1.4% | 2.55 ±0.9% | 2.58 ±2.6% | 2.81 ±1.2% | 1.02 | 1.04 | 1.03 | 1.14 |
| Map get, miss | StringHashMap (Zig) | 2.61 ±2.1% | 2.66 ±2.0% | 2.55 ±1.2% | 5.77 ±6.5% | – | 2.21 | 2.38 | 2.41 | – |
| Map get, medium key, hit | unordered_map (C++) | 6.62 ±1.4% | 6.91 ±3.1% | 6.39 ±1.5% | 19.65 ±7.6% | – | 2.97 | 3.04 | 2.9 | – |
| Map get, medium key, hit | flat_hash_map (C++) | 6.61 ±0.9% | 6.95 ±2.5% | 6.94 ±8.7% | 12.44 ±1.2% | – | 1.88 | 1.9 | 1.93 | – |
| Map get, medium key, hit | HashMap SipHash (Rust) | 6.56 ±0.7% | 6.64 ±2.7% | 6.37 ±1.3% | 20.92 ±1.2% | 20.61 ±0.7% | 3.19 | 3.09 | 3.2 | 3.15 |
| Map get, medium key, hit | HashMap foldhash (Rust) | 6.56 ±1.1% | 6.82 ±1.5% | 6.84 ±2.3% | 7.17 ±0.9% | 7.28 ±1.0% | 1.09 | 1.07 | 1.1 | 1.1 |
| Map get, medium key, hit | StringHashMap (Zig) | 6.51 ±2.8% | 6.84 ±4.2% | 6.53 ±1.5% | 6.57 ±2.9% | – | 1.01 | 1.1 | 1.05 | – |
| Map get, medium key, miss | unordered_map (C++) | 3.78 ±1.0% | 3.89 ±2.4% | 3.83 ±1.3% | 19.12 ±9.9% | – | 5.06 | 4.34 | 4.24 | – |
| Map get, medium key, miss | flat_hash_map (C++) | 3.74 ±0.5% | 3.82 ±1.3% | 3.60 ±3.5% | 8.96 ±3.1% | – | 2.39 | 2.27 | 2.32 | – |
| Map get, medium key, miss | HashMap SipHash (Rust) | 3.74 ±1.0% | 3.84 ±1.2% | 3.78 ±2.0% | 17.88 ±2.1% | 17.61 ±1.6% | 4.77 | 4.61 | 5.46 | 4.87 |
| Map get, medium key, miss | HashMap foldhash (Rust) | 3.74 ±1.8% | 3.80 ±1.4% | 3.69 ±2.3% | 3.89 ±1.9% | 3.96 ±1.4% | 1.04 | 1.02 | 1.06 | 1.12 |
| Map get, medium key, miss | StringHashMap (Zig) | 3.72 ±1.8% | 3.72 ±2.0% | 3.78 ±1.2% | 7.34 ±6.1% | – | 1.97 | 2.13 | 2.81 | – |
| Map walk 10000 | unordered_map (C++) | 4379.94 ±1.2% | 4220.76 ±1.5% | 4304.53 ±1.2% | 24625.72 ±1.2% | – | 5.62 | 5.61 | 5.58 | – |
| Map walk 10000 | flat_hash_map (C++) | 4337.08 ±0.4% | 4419.85 ±1.3% | 4302.00 ±1.3% | 10114.67 ±1.7% | – | 2.33 | 2.33 | 2.33 | – |
| Map walk 10000 | HashMap SipHash (Rust) | 4276.27 ±1.4% | 4248.60 ±0.7% | 4383.10 ±1.2% | 4474.22 ±1.4% | 4487.31 ±0.6% | 1.05 | 1.06 | 1.04 | 1.08 |
| Map walk 10000 | HashMap foldhash (Rust) | 4301.07 ±1.3% | 4285.72 ±0.3% | 4296.16 ±1.0% | 4545.73 ±1.7% | 4833.22 ±1.6% | 1.06 | 1.06 | 1.06 | 1.09 |
| Map walk 10000 | StringHashMap (Zig) | 4255.80 ±1.4% | 4423.58 ±2.1% | 4397.12 ±2.2% | 9707.09 ±1.8% | – | 2.28 | 2.09 | 1.76 | – |
| Map put 10000 u64 | unordered_map (C++) | 57044.78 ±1.3% | 55977.06 ±2.6% | 54805.66 ±1.2% | 370628.47 ±1.7% | – | 6.5 | 6.43 | 6.62 | – |
| Map put 10000 u64 | flat_hash_map (C++) | 57283.81 ±3.3% | 56974.64 ±1.2% | 53813.80 ±2.3% | 291998.94 ±2.0% | – | 5.1 | 5.09 | 5.22 | – |
| Map put 10000 u64 | HashMap SipHash (Rust) | 55622.72 ±0.9% | 55623.74 ±0.4% | 54691.80 ±2.7% | 237589.45 ±0.3% | 235480.39 ±0.9% | 4.27 | 4.28 | 4.35 | 4.26 |
| Map put 10000 u64 | HashMap foldhash (Rust) | 56965.50 ±2.0% | 55756.07 ±1.1% | 54486.43 ±1.8% | 101863.72 ±3.5% | 92414.84 ±0.8% | 1.79 | 1.77 | 1.8 | 1.74 |
| Map put 10000 u64 | AutoArrayHashMap (Zig) | 56824.32 ±2.2% | 55658.41 ±2.0% | 54345.33 ±1.0% | 83191.84 ±5.7% | – | 1.46 | 1.32 | 1.36 | – |
| Mat4 product 1,024 pairs | cglm (C) | 1440.35 ±2.6% | 1417.26 ±2.6% | 1429.61 ±2.9% | 1621.90 ±2.4% | – | 1.13 | 1.14 | 1.16 | – |
| Mat4 product 1,024 pairs | glm (C++) | 1393.30 ±2.3% | 1415.81 ±1.6% | 1397.33 ±2.8% | 4880.81 ±1.6% | – | 3.5 | 3.46 | 3.52 | – |
| Mat4 product 1,024 pairs | glm SIMD (C++) | 1400.68 ±3.2% | 1406.51 ±2.5% | 1383.94 ±1.3% | 2720.14 ±2.0% | – | 1.94 | 1.93 | 1.96 | – |
| Mat4 product 1,024 pairs | DirectXMath (C++) | 1398.53 ±1.9% | 1418.61 ±2.5% | 1387.22 ±1.8% | 2732.43 ±1.8% | – | 1.95 | 1.96 | 1.99 | – |
| Mat4 product 1,024 pairs | glam (Rust) | 1423.53 ±2.2% | 1402.04 ±1.4% | 1377.62 ±2.8% | 2311.01 ±2.3% | 2354.58 ±3.3% | 1.62 | 1.62 | 1.63 | 1.62 |
| Mat4 transform 1,024 points | cglm (C) | 491.94 ±2.0% | 499.72 ±2.4% | 482.11 ±1.1% | 870.42 ±2.4% | – | 1.77 | 1.72 | 1.81 | – |
| Mat4 transform 1,024 points | glm (C++) | 486.05 ±2.1% | 498.92 ±2.0% | 487.99 ±1.9% | 1539.69 ±1.2% | – | 3.17 | 3.25 | 3.22 | – |
| Mat4 transform 1,024 points | glm SIMD (C++) | 476.17 ±1.3% | 488.45 ±2.2% | 477.37 ±0.7% | 1072.31 ±2.1% | – | 2.25 | 2.26 | 2.26 | – |
| Mat4 transform 1,024 points | DirectXMath (C++) | 479.10 ±2.1% | 503.40 ±1.5% | 484.02 ±2.6% | 1120.60 ±2.0% | – | 2.34 | 2.32 | 2.3 | – |
| Mat4 transform 1,024 points | glam (Rust) | 495.39 ±2.5% | 501.40 ±1.4% | 490.31 ±2.5% | 875.08 ±1.1% | 855.66 ±2.5% | 1.77 | 1.75 | 1.77 | 1.75 |
| Mat4 inverse 1,024 | cglm (C) | 5011.67 ±1.4% | 5179.12 ±4.1% | 4992.83 ±0.8% | 5592.68 ±1.6% | – | 1.12 | 1.12 | 1.12 | – |
| Mat4 inverse 1,024 | glm (C++) | 5066.41 ±5.2% | 5308.56 ±4.1% | 5119.24 ±7.2% | 16301.12 ±1.7% | – | 3.22 | 3.11 | 3.13 | – |
| Mat4 inverse 1,024 | glm SIMD (C++) | 4923.62 ±1.0% | 5057.83 ±2.3% | 4916.35 ±2.0% | 6378.97 ±1.1% | – | 1.3 | 1.34 | 1.33 | – |
| Mat4 inverse 1,024 | DirectXMath (C++) | 5172.51 ±7.9% | 5402.90 ±3.9% | 5096.88 ±3.9% | 7232.01 ±6.4% | – | 1.4 | 1.41 | 1.43 | – |
| Mat4 inverse 1,024 | glam (Rust) | 5000.82 ±1.4% | 5244.50 ±1.4% | 4977.92 ±3.0% | 6363.12 ±1.4% | 7579.04 ±0.5% | 1.27 | 1.29 | 1.29 | 1.27 |
| Mat4 inverse affine 1,024 | glm (C++) | 2774.15 ±1.2% | 2838.75 ±1.6% | 2788.30 ±1.3% | 5057.72 ±1.2% | – | 1.82 | 1.81 | 1.81 | – |
| Mat4 inverse affine 1,024 | glm SIMD (C++) | 2809.21 ±2.1% | 2874.69 ±1.1% | 2778.28 ±2.8% | 5149.68 ±2.5% | – | 1.83 | 1.81 | 1.8 | – |
| Mat4 inverse affine 1,024 | glam (Rust) | 2932.40 ±3.0% | 2888.58 ±2.5% | 2817.14 ±0.8% | 4054.45 ±1.7% | 3891.02 ±2.4% | 1.38 | 1.39 | 1.38 | 1.32 |
| Mat4 inverse rigid 1,024 | cglm (C) | 1046.97 ±1.4% | 1059.97 ±3.5% | 1020.10 ±0.7% | 1787.79 ±1.6% | – | 1.71 | 1.72 | 1.69 | – |
| Mat4 transpose 1,024 | cglm (C) | 857.75 ±1.8% | 882.32 ±3.9% | 842.15 ±0.9% | 833.55 ±2.4% | – | 0.972 | 0.978 | 1 | – |
| Mat4 transpose 1,024 | glm (C++) | 879.55 ±1.2% | 855.93 ±1.4% | 844.25 ±0.6% | 1199.16 ±1.3% | – | 1.36 | 1.43 | 1.38 | – |
| Mat4 transpose 1,024 | glm SIMD (C++) | 856.13 ±1.7% | 867.05 ±1.9% | 848.84 ±0.8% | 928.24 ±1.6% | – | 1.08 | 1.1 | 1.12 | – |
| Mat4 transpose 1,024 | DirectXMath (C++) | 864.22 ±1.6% | 859.58 ±2.2% | 845.55 ±0.9% | 1199.94 ±1.9% | – | 1.39 | 1.45 | 1.47 | – |
| Mat4 transpose 1,024 | glam (Rust) | 858.20 ±3.1% | 883.18 ±3.1% | 849.69 ±1.9% | 858.11 ±2.5% | 841.49 ±2.7% | 1 | 0.986 | 0.991 | 0.99 |
| Mat4 determinant 1,024 | cglm (C) | 1713.94 ±1.9% | 1769.20 ±5.2% | 1671.15 ±0.9% | 2162.42 ±1.4% | – | 1.26 | 1.3 | 1.25 | – |
| Mat4 determinant 1,024 | glm (C++) | 1683.00 ±2.3% | 1652.24 ±1.3% | 1658.35 ±1.8% | 1808.31 ±1.9% | – | 1.07 | 1.07 | 1.06 | – |
| Mat4 determinant 1,024 | glm SIMD (C++) | 1719.77 ±6.2% | 1815.71 ±6.9% | 1684.17 ±3.6% | 2718.59 ±5.0% | – | 1.58 | 1.69 | 1.56 | – |
| Mat4 determinant 1,024 | DirectXMath (C++) | 1720.52 ±7.2% | 1670.12 ±1.6% | 1723.35 ±8.0% | 1939.64 ±3.6% | – | 1.13 | 1.12 | 1.12 | – |
| Mat4 determinant 1,024 | glam (Rust) | 1715.38 ±2.0% | 1667.81 ±1.1% | 1689.84 ±2.2% | 2522.22 ±1.3% | 2475.05 ±4.5% | 1.47 | 1.48 | 1.46 | 1.48 |
| Mat3 inverse 1,024 | cglm (C) | 2611.43 ±1.7% | 2565.69 ±1.7% | 2592.95 ±0.9% | 2121.31 ±1.7% | – | 0.812 | 0.813 | 0.827 | – |
| Mat3 inverse 1,024 | glm (C++) | 2658.76 ±6.1% | 2651.56 ±3.0% | 2672.68 ±5.5% | 2136.75 ±2.4% | – | 0.804 | 0.786 | 0.789 | – |
| Mat3 inverse 1,024 | glm SIMD (C++) | 2613.50 ±2.0% | 2710.39 ±5.1% | 2632.11 ±2.3% | 2164.24 ±1.7% | – | 0.828 | 0.795 | 0.799 | – |
| Mat3 inverse 1,024 | glam (Rust) | 2644.24 ±6.3% | 2616.26 ±2.6% | 2672.44 ±1.7% | 2501.64 ±5.7% | 2408.56 ±4.6% | 0.946 | 0.915 | 0.907 | 0.906 |
| Quat product 1,024 pairs | cglm (C) | 876.75 ±2.6% | 878.49 ±1.7% | 870.74 ±1.6% | 869.41 ±2.3% | – | 0.992 | 1.01 | 1.01 | – |
| Quat product 1,024 pairs | glm (C++) | 907.10 ±1.0% | 877.13 ±1.7% | 872.09 ±1.5% | 976.25 ±1.2% | – | 1.08 | 1.13 | 1.1 | – |
| Quat product 1,024 pairs | glm SIMD (C++) | 893.88 ±1.5% | 862.89 ±1.0% | 884.33 ±2.8% | 966.26 ±5.0% | – | 1.08 | 1.11 | 1.12 | – |
| Quat product 1,024 pairs | DirectXMath (C++) | 878.33 ±1.4% | 854.57 ±1.3% | 868.07 ±2.1% | 1033.61 ±1.1% | – | 1.18 | 1.24 | 1.18 | – |
| Quat product 1,024 pairs | glam (Rust) | 868.50 ±2.2% | 864.18 ±3.0% | 864.82 ±0.9% | 902.14 ±2.2% | 876.53 ±0.4% | 1.04 | 1.02 | 1.01 | 1.02 |
| Quat rotate 1,024 points | cglm (C) | 893.34 ±2.4% | 884.08 ±1.5% | 983.80 ±2.2% | 5247.37 ±1.8% | – | 5.87 | 5.9 | 5.56 | – |
| Quat rotate 1,024 points | glm (C++) | 904.92 ±2.1% | 893.34 ±2.3% | 998.51 ±2.4% | 1084.06 ±5.1% | – | 1.2 | 1.16 | 1.08 | – |
| Quat rotate 1,024 points | glm SIMD (C++) | 878.49 ±1.9% | 884.95 ±1.2% | 969.73 ±1.7% | 2010.34 ±1.1% | – | 2.29 | 2.25 | 2.05 | – |
| Quat rotate 1,024 points | DirectXMath (C++) | 867.56 ±2.9% | 905.61 ±2.3% | 981.74 ±1.7% | 2335.73 ±2.4% | – | 2.69 | 2.61 | 2.36 | – |
| Quat rotate 1,024 points | glam (Rust) | 908.85 ±3.5% | 906.69 ±1.8% | 984.97 ±2.3% | 2093.73 ±2.8% | 2052.86 ±0.8% | 2.3 | 2.38 | 2.15 | 2.34 |
| Quat to Mat4 1,024 | cglm (C) | 1475.52 ±3.0% | 1468.32 ±1.9% | 1455.18 ±1.7% | 5711.62 ±5.1% | – | 3.87 | 4.01 | 3.86 | – |
| Quat to Mat4 1,024 | glm (C++) | 1436.15 ±2.4% | 1435.83 ±1.5% | 1420.89 ±1.4% | 2140.75 ±1.5% | – | 1.49 | 1.49 | 1.49 | – |
| Quat to Mat4 1,024 | glm SIMD (C++) | 1417.82 ±1.6% | 1435.19 ±1.7% | 1425.06 ±3.2% | 2098.86 ±2.0% | – | 1.48 | 1.5 | 1.51 | – |
| Quat to Mat4 1,024 | DirectXMath (C++) | 1421.39 ±1.2% | 1428.00 ±2.0% | 1421.07 ±0.9% | 1609.61 ±2.4% | – | 1.13 | 1.16 | 1.14 | – |
| Quat to Mat4 1,024 | glam (Rust) | 1441.36 ±2.1% | 1428.08 ±1.4% | 1433.77 ±3.0% | 2160.97 ±1.9% | 2194.08 ±2.6% | 1.5 | 1.52 | 1.48 | 1.54 |
| Quat slerp 1,024 pairs | cglm (C) | 8752.52 ±1.4% | 8825.54 ±2.0% | 8552.74 ±2.6% | 12297.21 ±1.4% | – | 1.4 | 1.39 | 1.43 | – |
| Quat slerp 1,024 pairs | glm (C++) | 8683.05 ±2.5% | 8842.20 ±1.9% | 8648.88 ±1.4% | 14112.95 ±2.6% | – | 1.63 | 1.58 | 1.57 | – |
| Quat slerp 1,024 pairs | glm SIMD (C++) | 8641.43 ±1.0% | 8818.77 ±1.0% | 8677.16 ±2.0% | 13276.70 ±1.7% | – | 1.54 | 1.55 | 1.52 | – |
| Quat slerp 1,024 pairs | DirectXMath (C++) | 8802.14 ±8.3% | 8876.37 ±2.4% | 8897.86 ±6.2% | 15600.10 ±7.2% | – | 1.77 | 1.74 | 1.75 | – |
| Quat slerp 1,024 pairs | glam (Rust) | 8711.52 ±1.0% | 8715.12 ±1.3% | 8692.34 ±2.2% | 11392.11 ±1.5% | 12702.66 ±7.4% | 1.31 | 1.3 | 1.31 | 1.29 |
| Quat slerp_fast 1,024 pairs | cglm (C) | 3504.92 ±1.5% | 3561.00 ±2.2% | 3543.89 ±1.8% | 11999.72 ±2.5% | – | 3.42 | 3.36 | 3.44 | – |
| Quat slerp_fast 1,024 pairs | glm (C++) | 3494.46 ±1.2% | 3514.44 ±2.3% | 3575.36 ±3.3% | 13691.71 ±1.8% | – | 3.92 | 3.88 | 3.84 | – |
| Quat slerp_fast 1,024 pairs | glm SIMD (C++) | 3584.98 ±7.6% | 3475.90 ±0.9% | 3552.81 ±2.7% | 13549.01 ±3.5% | – | 3.78 | 3.82 | 3.81 | – |
| Quat slerp_fast 1,024 pairs | DirectXMath (C++) | 3586.57 ±0.6% | 4012.56 ±8.4% | 3560.00 ±2.6% | 15459.38 ±1.5% | – | 4.31 | 4.4 | 4.35 | – |
| Quat slerp_fast 1,024 pairs | glam (Rust) | 3507.10 ±0.8% | 3917.83 ±5.6% | 3525.12 ±2.1% | 11333.76 ±1.1% | 12524.37 ±8.3% | 3.23 | 3.34 | 3.25 | 3.4 |
| Vec3 normalize 1,024 | cglm (C) | 1715.16 ±0.6% | 1762.83 ±3.8% | 1720.31 ±2.5% | 1818.76 ±1.7% | – | 1.06 | 1.03 | 1.07 | – |
| Vec3 normalize 1,024 | glm (C++) | 1734.62 ±2.2% | 1773.90 ±6.8% | 1728.60 ±6.6% | 873.85 ±3.9% | – | 0.504 | 0.503 | 0.504 | – |
| Vec3 normalize 1,024 | glm SIMD (C++) | 1719.82 ±1.0% | 1944.25 ±6.0% | 1769.58 ±8.0% | 868.70 ±3.3% | – | 0.505 | 0.504 | 0.508 | – |
| Vec3 normalize 1,024 | DirectXMath (C++) | 1704.71 ±0.7% | 1824.71 ±3.3% | 1745.32 ±2.6% | 1775.18 ±1.4% | – | 1.04 | 1.05 | 1.02 | – |
| Vec3 normalize 1,024 | glam (Rust) | 1709.78 ±1.1% | 2047.82 ±0.5% | 1708.37 ±1.0% | 1730.27 ±1.3% | 1742.47 ±1.7% | 1.01 | 1 | 1.02 | 1.01 |
| Vec3 normalize_fast 1,024 | cglm (C) | 937.76 ±2.1% | 947.27 ±1.9% | 938.36 ±1.8% | 1796.00 ±1.7% | – | 1.92 | 1.92 | 1.92 | – |
| Vec3 normalize_fast 1,024 | glm (C++) | 943.02 ±1.2% | 1042.64 ±6.1% | 941.63 ±2.0% | 858.43 ±1.7% | – | 0.91 | 0.982 | 0.924 | – |
| Vec3 normalize_fast 1,024 | glm SIMD (C++) | 938.97 ±1.2% | 1010.14 ±3.8% | 940.18 ±1.7% | 858.02 ±1.0% | – | 0.914 | 0.989 | 0.933 | – |
| Vec3 normalize_fast 1,024 | DirectXMath (C++) | 935.55 ±1.2% | 966.22 ±2.9% | 951.44 ±1.3% | 1781.01 ±0.5% | – | 1.9 | 1.97 | 1.89 | – |
| Vec3 normalize_fast 1,024 | glam (Rust) | 942.03 ±1.1% | 986.27 ±5.4% | 979.96 ±2.8% | 1745.45 ±6.1% | 1760.41 ±2.0% | 1.85 | 1.9 | 1.85 | 1.79 |
| Vec3 cross 1,024 pairs | cglm (C) | 499.99 ±1.6% | 512.19 ±2.6% | 494.78 ±1.0% | 704.08 ±2.4% | – | 1.41 | 1.41 | 1.45 | – |
| Vec3 cross 1,024 pairs | glm (C++) | 504.65 ±1.7% | 510.51 ±1.5% | 488.82 ±1.2% | 752.65 ±2.4% | – | 1.49 | 1.49 | 1.52 | – |
| Vec3 cross 1,024 pairs | glm SIMD (C++) | 499.16 ±1.6% | 502.43 ±2.0% | 495.48 ±1.6% | 763.20 ±1.9% | – | 1.53 | 1.55 | 1.57 | – |
| Vec3 cross 1,024 pairs | DirectXMath (C++) | 500.78 ±1.6% | 500.51 ±2.1% | 503.37 ±2.6% | 659.50 ±2.6% | – | 1.32 | 1.43 | 1.35 | – |
| Vec3 cross 1,024 pairs | glam (Rust) | 499.83 ±0.9% | 496.30 ±2.0% | 494.21 ±1.5% | 478.14 ±1.1% | 476.98 ±3.4% | 0.957 | 0.978 | 0.979 | 0.948 |
| Rotation from axis and angle 1,024 | cglm (C) | 4906.01 ±1.6% | 4959.02 ±3.5% | 4854.03 ±3.4% | 9115.94 ±1.8% | – | 1.86 | 1.81 | 1.73 | – |
| Rotation from axis and angle 1,024 | glm (C++) | 4949.50 ±1.6% | 5064.90 ±2.3% | 4782.44 ±1.2% | 13525.39 ±1.4% | – | 2.73 | 2.74 | 2.86 | – |
| Rotation from axis and angle 1,024 | glm SIMD (C++) | 4914.76 ±1.0% | 4910.77 ±1.0% | 4752.51 ±4.1% | 10241.34 ±0.6% | – | 2.08 | 2.1 | 2.15 | – |
| Rotation from axis and angle 1,024 | DirectXMath (C++) | 4934.17 ±1.6% | 4977.92 ±2.9% | 4850.68 ±2.0% | 5712.67 ±0.9% | – | 1.16 | 1.19 | 1.2 | – |
| Rotation from axis and angle 1,024 | glam (Rust) | 5043.00 ±3.5% | 5131.83 ±4.6% | 4767.71 ±1.7% | 7335.78 ±2.1% | 7201.49 ±3.1% | 1.45 | 1.43 | 1.49 | 1.42 |
| Look-at 1,024 cameras | cglm (C) | 5149.44 ±1.7% | 5413.45 ±6.9% | 5144.40 ±0.9% | 5124.37 ±4.4% | – | 0.995 | 0.965 | 0.999 | – |
| Look-at 1,024 cameras | glm (C++) | 5136.81 ±0.5% | 5246.85 ±2.8% | 5165.80 ±0.8% | 11272.08 ±1.4% | – | 2.19 | 2.19 | 2.18 | – |
| Look-at 1,024 cameras | glm SIMD (C++) | 5196.11 ±0.9% | 5317.37 ±2.6% | 5243.27 ±2.5% | 12139.78 ±0.9% | – | 2.34 | 2.41 | 2.34 | – |
| Look-at 1,024 cameras | DirectXMath (C++) | 5224.45 ±2.3% | 5368.98 ±2.6% | 5249.89 ±2.6% | 13204.51 ±1.3% | – | 2.53 | 2.53 | 2.57 | – |
| Look-at 1,024 cameras | glam (Rust) | 5196.87 ±0.9% | 5360.76 ±4.2% | 5270.29 ±3.8% | 11725.61 ±1.2% | 11950.29 ±3.0% | 2.26 | 2.23 | 2.3 | 2.31 |
| Perspective 1,024 projections | cglm (C) | 1921.70 ±2.2% | 1871.95 ±0.8% | 1932.57 ±2.3% | 8820.28 ±1.5% | – | 4.59 | 4.72 | 4.63 | – |
| Perspective 1,024 projections | glm (C++) | 1910.38 ±1.8% | 1895.05 ±2.1% | 1950.08 ±4.5% | 8972.07 ±2.7% | – | 4.7 | 4.63 | 4.62 | – |
| Perspective 1,024 projections | glm SIMD (C++) | 1905.41 ±1.8% | 1901.84 ±1.6% | 1868.00 ±0.7% | 8884.46 ±1.5% | – | 4.66 | 4.62 | 4.62 | – |
| Perspective 1,024 projections | DirectXMath (C++) | 1940.52 ±1.6% | 1926.30 ±1.5% | 1930.38 ±2.2% | 3529.98 ±1.7% | – | 1.82 | 1.87 | 1.87 | – |
| Perspective 1,024 projections | glam (Rust) | 1905.30 ±1.4% | 1878.16 ±1.1% | 1936.07 ±2.8% | 3601.77 ±1.7% | 3722.19 ±2.6% | 1.89 | 1.92 | 1.91 | 1.92 |
| Vec4 sincos 1,024 | glm (C++) | 494.56 ±1.0% | 494.59 ±2.2% | 498.84 ±2.7% | 4836.69 ±1.1% | – | 9.78 | 10 | 9.78 | – |
| Vec4 sincos 1,024 | glm SIMD (C++) | 491.36 ±1.0% | 487.33 ±3.5% | 490.85 ±1.6% | 4795.83 ±1.1% | – | 9.76 | 10.1 | 9.86 | – |
| Vec4 sincos 1,024 | DirectXMath (C++) | 502.11 ±3.4% | 506.59 ±3.6% | 505.99 ±2.0% | 618.49 ±1.5% | – | 1.23 | 1.24 | 1.24 | – |
| Vec4 sincos_fast 1,024 | glm (C++) | 427.16 ±0.8% | 425.36 ±1.6% | 422.52 ±1.4% | 4809.62 ±1.5% | – | 11.3 | 11.5 | 11.6 | – |
| Vec4 sincos_fast 1,024 | glm SIMD (C++) | 431.55 ±2.1% | 431.22 ±1.4% | 433.66 ±1.8% | 4779.97 ±1.5% | – | 11.1 | 11.4 | 11.5 | – |
| Vec4 sincos_fast 1,024 | DirectXMath (C++) | 432.57 ±1.7% | 431.64 ±3.0% | 430.20 ±1.6% | 518.42 ±1.9% | – | 1.2 | 1.11 | 1.11 | – |
| Mat4d product 1,024 pairs | glm (C++) | 2642.73 ±0.8% | 2819.87 ±2.8% | 2704.49 ±0.9% | 4561.07 ±1.2% | – | 1.73 | 1.75 | 1.83 | – |
| Mat4d product 1,024 pairs | glm SIMD (C++) | 2706.01 ±2.6% | 2858.80 ±3.7% | 2736.91 ±1.2% | 2977.39 ±1.1% | – | 1.1 | 1.08 | 1.13 | – |
| Mat4d product 1,024 pairs | glam (Rust) | 2655.67 ±1.2% | 2745.16 ±1.5% | 2753.54 ±1.9% | 6186.71 ±1.2% | 6655.03 ±6.5% | 2.33 | 2.14 | 2.14 | 2.41 |
| Mat4d transform 1,024 points | glm (C++) | 948.42 ±1.9% | 963.02 ±2.5% | 943.66 ±1.5% | 1161.58 ±2.0% | – | 1.22 | 1.24 | 1.22 | – |
| Mat4d transform 1,024 points | glm SIMD (C++) | 949.43 ±1.3% | 960.75 ±1.8% | 961.36 ±1.8% | 1071.81 ±2.0% | – | 1.13 | 1.17 | 1.13 | – |
| Mat4d transform 1,024 points | glam (Rust) | 955.99 ±1.8% | 985.96 ±2.4% | 959.35 ±2.3% | 787.71 ±1.6% | 868.10 ±2.6% | 0.824 | 0.89 | 0.828 | 0.907 |
| Mat4d inverse 1,024 | glm (C++) | 7147.88 ±1.7% | 7346.15 ±2.3% | 7234.62 ±2.3% | 16062.79 ±3.1% | – | 2.25 | 2.28 | 2.3 | – |
| Mat4d inverse 1,024 | glm SIMD (C++) | 7147.29 ±2.0% | 7243.20 ±2.2% | 7204.29 ±1.5% | 10331.98 ±3.4% | – | 1.45 | 1.44 | 1.44 | – |
| Mat4d inverse 1,024 | glam (Rust) | 8630.50 ±2.9% | 7510.65 ±7.1% | 7309.32 ±3.1% | 6946.95 ±6.0% | 6331.68 ±3.4% | 0.805 | 0.987 | 1.21 | 0.874 |
| Mat4d inverse affine 1,024 | glm (C++) | 3892.34 ±4.4% | 3571.99 ±7.2% | 3325.05 ±3.1% | 6062.56 ±3.0% | – | 1.56 | 1.59 | 1.6 | – |
| Mat4d inverse affine 1,024 | glm SIMD (C++) | 3842.33 ±3.5% | 3371.90 ±1.7% | 3474.33 ±3.5% | 5858.98 ±2.9% | – | 1.52 | 1.6 | 1.55 | – |
| Mat4d inverse affine 1,024 | glam (Rust) | 3402.64 ±5.3% | 3349.43 ±3.6% | 3271.99 ±1.5% | 3634.22 ±4.7% | 3591.24 ±1.3% | 1.07 | 1.07 | 1.09 | 1.09 |
| Mat4d transpose 1,024 | glm (C++) | 1666.92 ±1.1% | 1645.10 ±1.7% | 1638.47 ±1.4% | 1830.95 ±1.1% | – | 1.1 | 1.1 | 1.1 | – |
| Mat4d transpose 1,024 | glm SIMD (C++) | 1650.81 ±2.3% | 1655.94 ±1.4% | 1640.22 ±0.9% | 1802.82 ±0.7% | – | 1.09 | 1.1 | 1.1 | – |
| Mat4d transpose 1,024 | glam (Rust) | 1621.05 ±1.8% | 1637.35 ±1.9% | 1614.87 ±1.6% | 3209.30 ±0.6% | 1650.68 ±2.3% | 1.98 | 1.96 | 1.98 | 0.995 |
| Mat4d determinant 1,024 | glm (C++) | 2376.61 ±6.9% | 2301.75 ±7.1% | 1949.33 ±1.3% | 1952.07 ±8.7% | – | 0.821 | 0.823 | 0.885 | – |
| Mat4d determinant 1,024 | glm SIMD (C++) | 2141.04 ±5.0% | 2197.81 ±7.7% | 1952.25 ±1.6% | 1742.82 ±1.7% | – | 0.814 | 0.818 | 0.879 | – |
| Mat4d determinant 1,024 | glam (Rust) | 2180.31 ±2.1% | 2127.76 ±5.3% | 1968.39 ±3.3% | 2059.56 ±1.3% | 2108.18 ±3.4% | 0.945 | 1.01 | 1.05 | 0.97 |
| Mat3d inverse 1,024 | glm (C++) | 3833.16 ±2.7% | 3723.10 ±2.4% | 3751.02 ±2.8% | 2425.89 ±3.1% | – | 0.633 | 0.66 | 0.645 | – |
| Mat3d inverse 1,024 | glm SIMD (C++) | 3685.27 ±1.3% | 3740.20 ±1.5% | 3691.03 ±2.5% | 2449.53 ±1.8% | – | 0.665 | 0.656 | 0.649 | – |
| Mat3d inverse 1,024 | glam (Rust) | 3727.47 ±4.3% | 3718.57 ±2.2% | 3703.86 ±1.1% | 2324.61 ±2.7% | 2390.36 ±3.6% | 0.624 | 0.632 | 0.633 | 0.654 |
| Quatd product 1,024 pairs | glm (C++) | 913.01 ±1.7% | 928.83 ±6.0% | 890.49 ±0.9% | 818.80 ±3.6% | – | 0.897 | 0.933 | 0.907 | – |
| Quatd product 1,024 pairs | glm SIMD (C++) | 916.63 ±2.0% | 906.60 ±1.4% | 919.28 ±2.9% | 811.99 ±3.3% | – | 0.886 | 0.898 | 0.899 | – |
| Quatd product 1,024 pairs | glam (Rust) | 898.33 ±0.9% | 925.64 ±2.3% | 901.66 ±2.5% | 991.65 ±1.4% | 989.86 ±1.0% | 1.1 | 1.12 | 1.11 | 1.06 |
| Quatd rotate 1,024 points | glm (C++) | 1000.05 ±2.1% | 1061.04 ±2.9% | 1085.02 ±2.0% | 1068.57 ±1.8% | – | 1.07 | 1.09 | 1 | – |
| Quatd rotate 1,024 points | glm SIMD (C++) | 1000.74 ±2.7% | 1030.40 ±5.3% | 1066.26 ±0.8% | 1071.17 ±1.5% | – | 1.07 | 1.07 | 1.03 | – |
| Quatd rotate 1,024 points | glam (Rust) | 1010.09 ±2.9% | 1016.38 ±3.1% | 1071.87 ±5.2% | 1210.00 ±4.9% | 1154.23 ±2.0% | 1.2 | 1.17 | 1.1 | 1.15 |
| Quatd to Mat4d 1,024 | glm (C++) | 1658.54 ±1.5% | 1696.98 ±3.7% | 1654.54 ±1.2% | 2161.37 ±1.7% | – | 1.3 | 1.28 | 1.3 | – |
| Quatd to Mat4d 1,024 | glm SIMD (C++) | 1641.22 ±0.9% | 1719.55 ±5.9% | 1682.04 ±2.3% | 2158.58 ±1.1% | – | 1.32 | 1.28 | 1.3 | – |
| Quatd to Mat4d 1,024 | glam (Rust) | 1641.24 ±1.0% | 1823.50 ±4.7% | 1654.21 ±2.3% | 2074.31 ±2.2% | 2152.64 ±4.7% | 1.26 | 1.15 | 1.25 | 1.23 |
| Quatd slerp 1,024 pairs | glm (C++) | 16925.68 ±1.0% | 16948.60 ±2.2% | 16657.64 ±1.6% | 22738.09 ±1.6% | – | 1.34 | 1.31 | 1.34 | – |
| Quatd slerp 1,024 pairs | glm SIMD (C++) | 16879.28 ±1.0% | 18119.27 ±7.3% | 16345.52 ±1.8% | 22897.83 ±1.2% | – | 1.36 | 1.27 | 1.39 | – |
| Quatd slerp 1,024 pairs | glam (Rust) | 16974.94 ±1.1% | 17233.00 ±2.1% | 16497.23 ±0.9% | 23152.97 ±2.3% | 22846.15 ±2.3% | 1.36 | 1.34 | 1.38 | 1.34 |
| Quatd slerp_fast 1,024 pairs | glm (C++) | 3744.67 ±2.3% | 3750.45 ±1.6% | 3774.62 ±4.7% | 22505.70 ±1.9% | – | 6.01 | 6.03 | 6.13 | – |
| Quatd slerp_fast 1,024 pairs | glm SIMD (C++) | 3840.41 ±2.5% | 3794.74 ±3.5% | 3841.28 ±3.2% | 23602.96 ±1.9% | – | 6.15 | 6.15 | 6.16 | – |
| Quatd slerp_fast 1,024 pairs | glam (Rust) | 3757.96 ±1.3% | 3788.51 ±1.5% | 3808.75 ±2.8% | 23308.05 ±1.9% | 22987.22 ±2.7% | 6.2 | 6.23 | 6.01 | 6.19 |
| Vec3d normalize 1,024 | glm (C++) | 2880.22 ±1.8% | 2843.35 ±1.4% | 2846.89 ±1.9% | 1105.68 ±1.3% | – | 0.384 | 0.389 | 0.383 | – |
| Vec3d normalize 1,024 | glm SIMD (C++) | 2839.04 ±1.1% | 2932.24 ±9.2% | 2961.05 ±8.5% | 1090.02 ±1.5% | – | 0.384 | 0.39 | 0.385 | – |
| Vec3d normalize 1,024 | glam (Rust) | 2862.74 ±3.7% | 2864.72 ±2.0% | 2871.82 ±4.2% | 1108.69 ±2.3% | 1095.09 ±1.0% | 0.387 | 0.38 | 0.391 | 0.391 |
| Vec3d normalize_fast 1,024 | glm (C++) | 1878.15 ±1.1% | 1883.32 ±2.4% | 1884.82 ±2.4% | 1105.90 ±1.4% | – | 0.589 | 0.578 | 0.583 | – |
| Vec3d normalize_fast 1,024 | glm SIMD (C++) | 1869.85 ±1.2% | 1881.56 ±1.4% | 1884.21 ±0.9% | 1092.22 ±2.1% | – | 0.584 | 0.579 | 0.589 | – |
| Vec3d normalize_fast 1,024 | glam (Rust) | 1865.91 ±8.8% | 1880.94 ±3.7% | 1942.74 ±1.3% | 1112.27 ±9.3% | 1087.17 ±1.9% | 0.596 | 0.579 | 0.575 | 0.565 |
| Vec3d cross 1,024 pairs | glm (C++) | 570.14 ±0.6% | 569.63 ±2.3% | 562.38 ±1.2% | 742.74 ±1.3% | – | 1.3 | 1.34 | 1.34 | – |
| Vec3d cross 1,024 pairs | glm SIMD (C++) | 567.91 ±0.8% | 574.30 ±2.6% | 574.75 ±1.2% | 740.34 ±1.3% | – | 1.3 | 1.3 | 1.32 | – |
| Vec3d cross 1,024 pairs | glam (Rust) | 570.03 ±0.5% | 573.12 ±1.0% | 571.46 ±1.5% | 704.67 ±1.1% | 702.80 ±1.4% | 1.24 | 1.23 | 1.24 | 1.23 |
| Rotation in double from axis and angle 1,024 | glm (C++) | 9355.55 ±3.0% | 9391.91 ±3.9% | 9064.22 ±2.6% | 17897.58 ±2.2% | – | 1.91 | 1.98 | 2.01 | – |
| Rotation in double from axis and angle 1,024 | glm SIMD (C++) | 9377.98 ±1.9% | 9640.62 ±3.2% | 9058.32 ±2.7% | 16313.47 ±1.9% | – | 1.74 | 1.76 | 1.82 | – |
| Rotation in double from axis and angle 1,024 | glam (Rust) | 9359.59 ±0.6% | 9519.79 ±3.9% | 9123.72 ±1.2% | 11068.29 ±1.1% | 11556.77 ±3.0% | 1.18 | 1.19 | 1.23 | 1.19 |
| Look-at in double 1,024 cameras | glm (C++) | 7206.16 ±3.4% | 7115.31 ±1.6% | 7075.61 ±1.3% | 13534.14 ±3.1% | – | 1.88 | 1.88 | 1.9 | – |
| Look-at in double 1,024 cameras | glm SIMD (C++) | 7296.28 ±2.9% | 7260.25 ±2.7% | 7253.51 ±2.6% | 13571.80 ±1.9% | – | 1.86 | 1.87 | 1.85 | – |
| Look-at in double 1,024 cameras | glam (Rust) | 7053.00 ±1.8% | 7237.52 ±4.5% | 7089.09 ±3.9% | 6746.94 ±1.7% | 6895.13 ±2.1% | 0.957 | 0.952 | 0.957 | 0.963 |
| Perspective in double 1,024 projections | glm (C++) | 2216.48 ±1.6% | 2308.54 ±2.4% | 2278.55 ±1.3% | 9317.78 ±1.4% | – | 4.2 | 4.13 | 4.06 | – |
| Perspective in double 1,024 projections | glm SIMD (C++) | 2232.70 ±2.4% | 2327.98 ±5.1% | 2234.16 ±1.5% | 9566.01 ±1.3% | – | 4.28 | 4.33 | 4.24 | – |
| Perspective in double 1,024 projections | glam (Rust) | 2265.15 ±2.7% | 2315.78 ±2.9% | 2328.54 ±1.9% | 8965.09 ±1.8% | 9207.47 ±2.0% | 3.96 | 3.91 | 3.92 | 3.95 |
| Vec4d sincos 1,024 | glm (C++) | 1561.37 ±1.7% | 1583.44 ±7.0% | 1566.22 ±1.9% | 13547.08 ±1.1% | – | 8.68 | 8.56 | 8.73 | – |
| Vec4d sincos 1,024 | glm SIMD (C++) | 1589.15 ±3.6% | 1549.46 ±1.3% | 1553.21 ±2.6% | 13886.05 ±1.9% | – | 8.74 | 8.72 | 8.45 | – |
| Vec4d sincos_fast 1,024 | glm (C++) | 563.59 ±1.5% | 564.22 ±1.4% | 550.39 ±1.0% | 14053.01 ±2.0% | – | 24.9 | 23.6 | 24.9 | – |
| Vec4d sincos_fast 1,024 | glm SIMD (C++) | 552.66 ±1.8% | 555.10 ±2.8% | 583.00 ±7.2% | 13600.71 ±1.0% | – | 24.6 | 24.5 | 23.5 | – |
| Vec3 normalize_all 1,024 | cglm (C) | 405.00 ±1.9% | 403.58 ±3.6% | 401.64 ±3.0% | 1799.42 ±0.7% | – | 4.44 | 4.57 | 4.5 | – |
| Vec3 normalize_all 1,024 | glm (C++) | 404.84 ±1.5% | 405.93 ±2.6% | 405.37 ±1.8% | 1769.83 ±1.1% | – | 4.37 | 4.44 | 4.52 | – |
| Vec3 normalize_all 1,024 | glm SIMD (C++) | 410.71 ±2.0% | 402.79 ±1.8% | 397.26 ±1.7% | 1816.10 ±2.5% | – | 4.42 | 4.49 | 4.49 | – |
| Vec3 normalize_all 1,024 | DirectXMath (C++) | 408.41 ±2.2% | 448.74 ±4.7% | 401.72 ±1.7% | 1794.44 ±1.0% | – | 4.39 | 4.52 | 4.47 | – |
| Vec3 normalize_all 1,024 | glam Vec3 (Rust) | 409.45 ±1.6% | 466.05 ±5.6% | 395.74 ±1.4% | 545.29 ±1.5% | 587.77 ±5.1% | 1.33 | 1.33 | 1.37 | 1.4 |
| Vec3 normalize_all 1,024 | glam Vec3A (Rust) | 406.92 ±1.9% | 397.92 ±2.0% | 400.12 ±1.5% | 1724.02 ±1.5% | 1781.69 ±1.4% | 4.24 | 4.32 | 4.32 | 4.38 |
| Vec3 normalize_all_fast 1,024 | cglm (C) | 326.21 ±4.4% | 320.48 ±1.2% | 321.19 ±2.3% | 1827.84 ±2.4% | – | 5.6 | 5.67 | 5.6 | – |
| Vec3 normalize_all_fast 1,024 | glm (C++) | 329.64 ±6.2% | 322.37 ±2.2% | 316.50 ±1.0% | 1789.62 ±2.0% | – | 5.43 | 5.53 | 5.52 | – |
| Vec3 normalize_all_fast 1,024 | glm SIMD (C++) | 325.36 ±1.9% | 322.95 ±5.1% | 320.58 ±3.5% | 1768.80 ±1.0% | – | 5.44 | 5.51 | 5.64 | – |
| Vec3 normalize_all_fast 1,024 | DirectXMath (C++) | 329.32 ±2.3% | 323.21 ±4.5% | 327.38 ±2.3% | 1790.46 ±1.6% | – | 5.44 | 5.51 | 5.46 | – |
| Vec3 normalize_all_fast 1,024 | glam Vec3 (Rust) | 330.46 ±2.3% | 328.35 ±4.2% | 321.27 ±4.9% | 550.86 ±1.3% | 585.82 ±4.4% | 1.67 | 1.66 | 1.67 | 1.81 |
| Vec3 normalize_all_fast 1,024 | glam Vec3A (Rust) | 358.25 ±7.5% | 317.14 ±1.8% | 325.35 ±0.8% | 1746.84 ±6.9% | 1764.49 ±1.3% | 4.88 | 5.43 | 5.37 | 5.44 |
| Vec3 length_all 1,024 | cglm (C) | 169.28 ±1.6% | 161.63 ±6.8% | 159.89 ±2.5% | 151.42 ±1.4% | – | 0.894 | 0.961 | 0.948 | – |
| Vec3 length_all 1,024 | glm (C++) | 169.53 ±2.0% | 162.24 ±2.8% | 169.19 ±7.2% | 161.22 ±5.7% | – | 0.951 | 1.01 | 0.966 | – |
| Vec3 length_all 1,024 | glm SIMD (C++) | 167.58 ±2.0% | 164.78 ±5.1% | 161.65 ±1.6% | 305.26 ±1.6% | – | 1.82 | 1.92 | 1.9 | – |
| Vec3 length_all 1,024 | DirectXMath (C++) | 167.43 ±3.6% | 159.51 ±1.8% | 159.40 ±2.5% | 1049.17 ±2.8% | – | 6.27 | 6.51 | 6.61 | – |
| Vec3 length_all 1,024 | glam Vec3 (Rust) | 175.10 ±4.1% | 163.70 ±1.9% | 160.32 ±3.1% | 163.51 ±7.3% | 163.54 ±3.1% | 0.934 | 1.02 | 1.02 | 1.01 |
| Vec3 length_all 1,024 | glam Vec3A (Rust) | 169.09 ±3.2% | 160.36 ±1.6% | 159.04 ±2.5% | 1059.72 ±2.2% | 1062.08 ±0.7% | 6.27 | 6.53 | 6.54 | 6.5 |
| Mat4 transform_points 1,024 | cglm (C) | 234.84 ±1.8% | 236.29 ±4.3% | 231.69 ±1.9% | 451.08 ±2.2% | – | 1.92 | 1.87 | 1.91 | – |
| Mat4 transform_points 1,024 | glm (C++) | 237.47 ±3.0% | 233.27 ±6.1% | 233.35 ±1.7% | 698.58 ±2.6% | – | 2.94 | 3 | 2.93 | – |
| Mat4 transform_points 1,024 | glm SIMD (C++) | 237.95 ±2.4% | 230.73 ±1.7% | 232.90 ±1.9% | 415.13 ±1.8% | – | 1.74 | 1.77 | 1.75 | – |
| Mat4 transform_points 1,024 | DirectXMath (C++) | 233.42 ±1.5% | 230.74 ±0.8% | 237.70 ±3.4% | 692.28 ±1.6% | – | 2.97 | 3.02 | 2.95 | – |
| Mat4 transform_points 1,024 | glam Vec3 (Rust) | 234.98 ±1.9% | 235.83 ±5.2% | 239.11 ±4.4% | 525.25 ±1.8% | 537.91 ±1.9% | 2.24 | 2.25 | 2.22 | 2.29 |
| Mat4 transform_points 1,024 | glam Vec3A (Rust) | 234.51 ±1.5% | 230.30 ±1.2% | 236.42 ±1.8% | 429.65 ±1.4% | 442.81 ±1.6% | 1.83 | 1.89 | 1.85 | 1.9 |
| Mat3 transform_all 1,024 | cglm (C) | 205.53 ±6.7% | 198.84 ±0.8% | 202.38 ±1.5% | 348.18 ±7.6% | – | 1.69 | 1.63 | 1.65 | – |
| Mat3 transform_all 1,024 | glm (C++) | 201.59 ±2.3% | 198.19 ±1.6% | 201.26 ±1.3% | 626.54 ±1.3% | – | 3.11 | 3.17 | 3.12 | – |
| Mat3 transform_all 1,024 | glm SIMD (C++) | 203.22 ±1.2% | 205.73 ±4.6% | 201.85 ±1.8% | 628.78 ±1.5% | – | 3.09 | 3.13 | 3.14 | – |
| Mat3 transform_all 1,024 | DirectXMath (C++) | 201.67 ±1.2% | 208.86 ±7.0% | 204.38 ±1.3% | 556.01 ±1.0% | – | 2.76 | 2.68 | 2.78 | – |
| Mat3 transform_all 1,024 | glam Vec3 (Rust) | 205.43 ±5.0% | 236.97 ±6.0% | 205.28 ±4.0% | 389.18 ±3.7% | 396.04 ±4.6% | 1.89 | 1.89 | 1.91 | 1.91 |
| Mat3 transform_all 1,024 | glam Vec3A (Rust) | 202.18 ±2.2% | 218.41 ±6.1% | 199.00 ±0.5% | 434.90 ±2.0% | 456.15 ±4.0% | 2.15 | 2.17 | 2.23 | 2.23 |
| Mat4 transform_all 1,024 | cglm (C) | 260.66 ±2.4% | 258.70 ±3.2% | 260.21 ±1.5% | 501.72 ±1.0% | – | 1.92 | 1.97 | 2.03 | – |
| Mat4 transform_all 1,024 | glm (C++) | 258.24 ±1.3% | 271.03 ±6.0% | 264.81 ±3.1% | 872.04 ±1.9% | – | 3.38 | 3.43 | 3.39 | – |
| Mat4 transform_all 1,024 | glm SIMD (C++) | 266.73 ±5.0% | 257.86 ±3.9% | 258.64 ±1.9% | 494.38 ±3.1% | – | 1.85 | 1.9 | 1.91 | – |
| Mat4 transform_all 1,024 | DirectXMath (C++) | 306.17 ±0.3% | 282.21 ±7.4% | 255.96 ±1.0% | 700.05 ±1.4% | – | 2.29 | 2.55 | 2.72 | – |
| Mat4 transform_all 1,024 | glam (Rust) | 267.05 ±5.9% | 261.45 ±4.8% | 255.50 ±1.9% | 506.35 ±2.7% | 520.02 ±2.4% | 1.9 | 2 | 1.95 | 1.95 |
| Mat4 transform_matrices 1,024 | cglm (C) | 1058.40 ±9.0% | 1086.67 ±5.2% | 1044.90 ±2.4% | 1537.05 ±4.8% | – | 1.45 | 1.42 | 1.43 | – |
| Mat4 transform_matrices 1,024 | glm (C++) | 999.15 ±0.9% | 1024.24 ±1.9% | 1035.38 ±1.4% | 4547.25 ±2.1% | – | 4.55 | 4.35 | 4.24 | – |
| Mat4 transform_matrices 1,024 | glm SIMD (C++) | 1005.47 ±1.6% | 1083.06 ±5.4% | 1006.99 ±1.7% | 1927.00 ±2.0% | – | 1.92 | 1.84 | 1.92 | – |
| Mat4 transform_matrices 1,024 | DirectXMath (C++) | 1007.97 ±1.7% | 1126.74 ±6.3% | 1015.60 ±1.1% | 2343.46 ±1.5% | – | 2.32 | 2.16 | 2.31 | – |
| Mat4 transform_matrices 1,024 | glam (Rust) | 1013.21 ±2.2% | 1079.15 ±7.5% | 1018.43 ±3.7% | 1953.57 ±1.3% | 2071.93 ±3.0% | 1.93 | 1.96 | 1.91 | 1.99 |
| Mat4 affine_all 1,024 | cglm (C) | 1150.31 ±2.3% | 1143.41 ±1.0% | 1137.54 ±1.2% | 7665.55 ±2.9% | – | 6.66 | 6.82 | 6.76 | – |
| Mat4 affine_all 1,024 | glm (C++) | 1182.17 ±3.0% | 1190.35 ±4.2% | 1170.58 ±2.2% | 3043.35 ±2.1% | – | 2.57 | 2.55 | 2.6 | – |
| Mat4 affine_all 1,024 | glm SIMD (C++) | 1153.88 ±2.2% | 1165.52 ±2.2% | 1274.08 ±6.4% | 2554.78 ±2.6% | – | 2.21 | 2.17 | 2.05 | – |
| Mat4 affine_all 1,024 | DirectXMath (C++) | 1171.96 ±1.8% | 1175.08 ±4.7% | 1159.26 ±1.1% | 4401.47 ±1.7% | – | 3.76 | 3.72 | 3.69 | – |
| Mat4 affine_all 1,024 | glam (Rust) | 1175.76 ±5.7% | 1139.22 ±1.9% | 1157.10 ±1.7% | 2494.31 ±3.4% | 2533.43 ±1.4% | 2.12 | 2.19 | 2.17 | 2.17 |
| Vec3d normalize_all 1,024 | glm (C++) | 1280.01 ±2.0% | 1293.20 ±7.9% | 1267.39 ±4.9% | 1086.89 ±1.2% | – | 0.849 | 0.858 | 0.865 | – |
| Vec3d normalize_all 1,024 | glm SIMD (C++) | 1294.99 ±2.4% | 1264.39 ±2.2% | 1296.48 ±6.7% | 1109.22 ±1.2% | – | 0.857 | 0.88 | 0.868 | – |
| Vec3d normalize_all 1,024 | glam Vec3 (Rust) | 1271.39 ±3.1% | 1273.16 ±2.4% | 1255.32 ±1.7% | 1060.68 ±1.4% | 1131.04 ±4.1% | 0.834 | 0.845 | 0.841 | 0.874 |
| Vec3d normalize_all_fast 1,024 | glm (C++) | 969.09 ±7.2% | 992.89 ±4.8% | 953.10 ±1.5% | 1112.69 ±7.0% | – | 1.15 | 1.11 | 1.16 | – |
| Vec3d normalize_all_fast 1,024 | glm SIMD (C++) | 953.16 ±1.8% | 972.37 ±3.6% | 950.37 ±2.6% | 1091.13 ±1.1% | – | 1.14 | 1.12 | 1.15 | – |
| Vec3d normalize_all_fast 1,024 | glam Vec3 (Rust) | 949.08 ±2.5% | 947.44 ±1.9% | 965.74 ±2.2% | 1071.45 ±3.3% | 1105.46 ±1.8% | 1.13 | 1.12 | 1.09 | 1.16 |
| Vec3d length_all 1,024 | glm (C++) | 477.34 ±1.7% | 483.22 ±3.6% | 489.58 ±4.0% | 482.22 ±2.7% | – | 1.01 | 1 | 0.976 | – |
| Vec3d length_all 1,024 | glm SIMD (C++) | 502.38 ±5.3% | 474.81 ±0.8% | 483.55 ±0.7% | 488.36 ±7.3% | – | 0.972 | 1.01 | 1.01 | – |
| Vec3d length_all 1,024 | glam Vec3 (Rust) | 484.92 ±2.5% | 474.69 ±1.5% | 489.09 ±6.0% | 479.55 ±1.8% | 474.57 ±1.7% | 0.989 | 1 | 0.987 | 0.994 |
| Mat4d transform_points 1,024 | glm (C++) | 462.85 ±1.3% | 458.61 ±0.7% | 472.72 ±1.1% | 666.20 ±2.0% | – | 1.44 | 1.43 | 1.46 | – |
| Mat4d transform_points 1,024 | glm SIMD (C++) | 465.06 ±1.3% | 460.14 ±1.0% | 471.66 ±2.0% | 653.02 ±0.9% | – | 1.4 | 1.42 | 1.38 | – |
| Mat4d transform_points 1,024 | glam Vec3 (Rust) | 491.90 ±5.8% | 463.42 ±2.1% | 461.01 ±2.8% | 802.99 ±8.7% | 682.16 ±1.3% | 1.63 | 1.49 | 1.5 | 1.42 |
| Mat3d transform_all 1,024 | glm (C++) | 439.16 ±4.3% | 430.53 ±2.7% | 428.88 ±1.9% | 667.77 ±4.3% | – | 1.52 | 1.42 | 1.45 | – |
| Mat3d transform_all 1,024 | glm SIMD (C++) | 419.03 ±1.2% | 419.32 ±2.0% | 432.13 ±5.7% | 528.33 ±1.3% | – | 1.26 | 1.27 | 1.25 | – |
| Mat3d transform_all 1,024 | glam Vec3 (Rust) | 419.17 ±1.5% | 423.80 ±2.2% | 429.94 ±2.1% | 660.45 ±2.9% | 632.00 ±2.9% | 1.58 | 1.53 | 1.56 | 1.45 |
| Mat4d transform_all 1,024 | glm (C++) | 523.42 ±2.1% | 519.72 ±1.9% | 528.85 ±1.4% | 808.19 ±7.7% | – | 1.54 | 1.51 | 1.52 | – |
| Mat4d transform_all 1,024 | glm SIMD (C++) | 521.63 ±1.0% | 533.93 ±3.6% | 528.46 ±1.9% | 563.88 ±0.5% | – | 1.08 | 1.04 | 1.07 | – |
| Mat4d transform_all 1,024 | glam (Rust) | 522.68 ±1.1% | 516.24 ±1.6% | 526.44 ±1.1% | 810.61 ±1.5% | 822.93 ±3.2% | 1.55 | 1.53 | 1.53 | 1.55 |
| Mat4d transform_matrices 1,024 | glm (C++) | 2056.41 ±2.1% | 2055.94 ±1.5% | 2035.09 ±1.9% | 4898.58 ±1.1% | – | 2.38 | 2.24 | 2.23 | – |
| Mat4d transform_matrices 1,024 | glm SIMD (C++) | 2054.98 ±8.0% | 2232.62 ±4.2% | 2068.18 ±2.9% | 2108.69 ±6.3% | – | 1.03 | 1.01 | 1.05 | – |
| Mat4d transform_matrices 1,024 | glam (Rust) | 2107.71 ±1.4% | 2147.26 ±3.3% | 2069.24 ±3.0% | 4758.48 ±2.2% | 4600.60 ±1.2% | 2.26 | 2.04 | 1.98 | 2.14 |
| Mat4d affine_all 1,024 | glm (C++) | 2111.77 ±3.0% | 2129.39 ±5.3% | 2110.66 ±3.2% | 2568.48 ±3.1% | – | 1.22 | 1.32 | 1.29 | – |
| Mat4d affine_all 1,024 | glm SIMD (C++) | 2115.70 ±2.2% | 2088.96 ±1.8% | 2096.76 ±1.5% | 2724.92 ±1.6% | – | 1.29 | 1.31 | 1.29 | – |
| Mat4d affine_all 1,024 | glam (Rust) | 2180.03 ±7.0% | 2105.34 ±2.9% | 2083.85 ±2.4% | 3066.06 ±6.2% | 2890.05 ±1.3% | 1.41 | 1.4 | 1.4 | 1.37 |
| OrderedMap put 1M u64 | map (C++) | 192574882.00 ±1.6% | 189520376.00 ±1.5% | 191056600.00 ±2.3% | 534419966.00 ±1.7% | – | 2.78 | 2.71 | 2.69 | – |
| OrderedMap put 1M u64 | btree_map (C++) | 91323824.00 ±2.1% | 87226488.00 ±1.0% | 87602094.00 ±1.2% | 116501132.00 ±1.1% | – | 1.28 | 1.26 | 1.28 | – |
| OrderedMap put 1M u64 | BTreeMap (Rust) | 91439065.00 ±2.0% | 92804070.00 ±1.2% | 91239250.00 ±1.8% | 131404438.00 ±2.4% | 135072667.00 ±1.4% | 1.44 | 1.44 | 1.46 | 1.49 |
| OrderedMap put 1M u64 | Treap (Zig) | 188293954.00 ±1.3% | 192588631.00 ±2.4% | 188975491.00 ±0.9% | 733660195.00 ±1.9% | – | 3.9 | 3.84 | 3.9 | – |
| OrderedMap get 1M, hit | map (C++) | 132.41 ±2.8% | 122.76 ±2.4% | 122.79 ±3.2% | 332.37 ±2.0% | – | 2.51 | 2.42 | 2.52 | – |
| OrderedMap get 1M, hit | btree_map (C++) | 124.28 ±3.6% | 122.45 ±3.8% | 127.87 ±3.3% | 136.88 ±1.5% | – | 1.1 | 1.18 | 1.13 | – |
| OrderedMap get 1M, hit | BTreeMap (Rust) | 117.53 ±1.7% | 129.55 ±4.4% | 130.81 ±3.3% | 167.95 ±2.2% | 178.02 ±2.7% | 1.43 | 1.68 | 1.43 | 1.43 |
| OrderedMap get 1M, hit | Treap (Zig) | 128.60 ±3.2% | 135.72 ±8.2% | 119.18 ±2.6% | 999.33 ±3.7% | – | 7.77 | 8.4 | 6.3 | – |
| OrderedMap get 1M, miss | map (C++) | 126.65 ±2.4% | 127.38 ±3.0% | 124.32 ±1.8% | 338.92 ±3.5% | – | 2.68 | 2.57 | 2.67 | – |
| OrderedMap get 1M, miss | btree_map (C++) | 133.64 ±2.9% | 134.48 ±4.9% | 128.35 ±2.6% | 137.69 ±3.9% | – | 1.03 | 1.05 | 1.02 | – |
| OrderedMap get 1M, miss | BTreeMap (Rust) | 126.30 ±1.8% | 131.61 ±3.6% | 125.23 ±2.7% | 234.57 ±2.5% | 228.92 ±1.7% | 1.86 | 1.81 | 1.83 | 1.69 |
| OrderedMap get 1M, miss | Treap (Zig) | 135.81 ±2.6% | 125.55 ±3.0% | 125.30 ±3.8% | 1169.13 ±2.7% | – | 8.61 | 8.33 | 8.1 | – |
| OrderedMap walk 1M | map (C++) | 3039083.62 ±3.0% | 3537167.50 ±5.3% | 3430867.12 ±2.5% | 104864048.00 ±1.4% | – | 34.5 | 31.8 | 32.3 | – |
| OrderedMap walk 1M | btree_map (C++) | 3563593.75 ±8.5% | 4426288.12 ±39.6% | 3672446.25 ±5.5% | 7989361.00 ±6.3% | – | 2.24 | 2.5 | 2.19 | – |
| OrderedMap walk 1M | BTreeMap (Rust) | 3719769.25 ±6.7% | 3543574.00 ±8.2% | 3243786.00 ±4.7% | 15384393.00 ±3.3% | 16575505.00 ±2.3% | 4.14 | 4.35 | 4.35 | 5.16 |
| OrderedMap walk 1M | Treap (Zig) | 3738918.00 ±4.0% | 3391896.25 ±6.8% | 3906651.50 ±4.0% | 106276583.00 ±1.6% | – | 28.4 | 31.7 | 28.2 | – |
| OrderedMap range 16 | map (C++) | 168.06 ±3.9% | 186.47 ±3.7% | 168.21 ±3.0% | 2090.34 ±2.0% | – | 12.4 | 10.9 | 12.1 | – |
| OrderedMap range 16 | btree_map (C++) | 175.36 ±2.9% | 158.75 ±1.9% | 167.38 ±2.2% | 256.80 ±4.6% | – | 1.46 | 1.49 | 1.48 | – |
| OrderedMap range 16 | BTreeMap (Rust) | 157.98 ±1.6% | 166.99 ±2.7% | 160.77 ±1.5% | 333.74 ±1.8% | 379.94 ±4.4% | 2.11 | 2.16 | 2.12 | 2.2 |
| OrderedMap range 16 | Treap (Zig) | 179.58 ±6.8% | 164.06 ±2.4% | 176.51 ±6.1% | 2519.70 ±7.3% | – | 14 | 14.6 | 14.4 | – |
| OrderedMap get Str, hit | map (C++) | 83.91 ±0.3% | 82.11 ±1.0% | 81.27 ±1.0% | 113.96 ±1.9% | – | 1.36 | 1.43 | 1.42 | – |
| OrderedMap get Str, hit | btree_map (C++) | 87.51 ±2.4% | 81.01 ±0.5% | 81.80 ±1.0% | 125.60 ±1.2% | – | 1.44 | 1.5 | 1.51 | – |
| OrderedMap get Str, hit | BTreeMap (Rust) | 86.97 ±1.6% | 82.79 ±2.1% | 81.99 ±0.2% | 78.90 ±1.0% | 78.91 ±1.8% | 0.907 | 0.996 | 0.986 | 0.962 |
| OrderedMap get Str, hit | Treap (Zig) | 86.15 ±0.9% | 83.57 ±2.0% | 82.91 ±2.2% | 96.38 ±0.9% | – | 1.12 | 1.19 | 1.17 | – |
| os::run, /bin/true | posix_spawn and waitpid (C) | 466490.44 ±1.9% | 466544.19 ±2.0% | 466868.59 ±0.8% | 452884.06 ±1.8% | – | 0.971 | 0.977 | 0.976 | – |
| os::run, /bin/true | fork, execv and waitpid (C++) | 469513.97 ±1.1% | 473855.19 ±1.5% | 474174.78 ±2.6% | 1069798.75 ±1.8% | – | 2.28 | 2.24 | 2.29 | – |
| os::run, /bin/true | Command::status (Rust) | 470703.16 ±2.0% | 474333.88 ±1.9% | 469163.00 ±1.7% | 456628.84 ±1.3% | 464717.88 ±1.4% | 0.97 | 0.976 | 0.983 | 0.991 |
| os::run, /bin/true | process.spawn and wait (Zig) | 476496.78 ±2.7% | 472827.12 ±3.1% | 470229.66 ±1.3% | 1113408.62 ±2.8% | – | 2.34 | 2.38 | 2.37 | – |
| Mutex lock and unlock | pthread_mutex_lock (C) | 3.30 ±1.4% | 3.36 ±2.6% | 3.33 ±0.9% | 4.16 ±2.3% | – | 1.26 | 1.26 | 1.26 | – |
| Mutex lock and unlock | std::mutex (C++) | 3.24 ±1.0% | 3.36 ±2.1% | 3.41 ±3.5% | 4.07 ±1.4% | – | 1.26 | 1.34 | 1.24 | – |
| Mutex lock and unlock | std::sync::Mutex (Rust) | 3.26 ±2.0% | 3.40 ±2.8% | 3.33 ±2.3% | 3.31 ±2.4% | 3.41 ±1.3% | 1.02 | 0.999 | 1 | 0.993 |
| Mutex lock and unlock | std.Io.Mutex (Zig) | 3.24 ±0.5% | 3.35 ±1.8% | 3.35 ±0.8% | 3.24 ±0.6% | – | 1 | 1.02 | 0.993 | – |
| Mutex, 4 threads | pthread_mutex_lock (C) | 9.66 ±1.3% | 9.68 ±4.9% | 10.67 ±3.8% | 12.18 ±1.9% | – | 1.26 | 1.27 | 1.2 | – |
| Mutex, 4 threads | std::mutex (C++) | 9.54 ±2.9% | 9.38 ±0.9% | 10.36 ±1.7% | 12.65 ±2.3% | – | 1.33 | 1.16 | 1.17 | – |
| Mutex, 4 threads | std::sync::Mutex (Rust) | 9.81 ±1.9% | 10.09 ±3.7% | 10.40 ±2.9% | 30.03 ±5.6% | 28.66 ±4.8% | 3.06 | 2.87 | 2.18 | 2.97 |
| Mutex, 4 threads | std.Io.Mutex (Zig) | 9.91 ±2.5% | 9.95 ±3.2% | 10.78 ±2.9% | 10.03 ±7.5% | – | 1.01 | 1.01 | 0.916 | – |
| spawn and join | pthread_create and join (C) | 77843.50 ±5.0% | 72229.86 ±1.3% | 75477.98 ±3.9% | 76984.08 ±5.8% | – | 0.989 | 0.997 | 0.987 | – |
| spawn and join | std::thread (C++) | 76435.62 ±3.2% | 73006.39 ±2.6% | 74328.41 ±4.5% | 76857.03 ±3.1% | – | 1.01 | 1.02 | 0.99 | – |
| spawn and join | std::thread::spawn (Rust) | 71985.26 ±2.2% | 75155.38 ±2.9% | 74689.05 ±2.0% | 73133.21 ±1.4% | 72526.95 ±5.3% | 1.02 | 1.03 | 1.02 | 1 |
| spawn and join | std.Thread.spawn (Zig) | 70629.73 ±1.6% | 74246.32 ±1.7% | 75163.43 ±1.7% | 72631.23 ±1.8% | – | 1.03 | 1.03 | 1.02 | – |
| protobuf decode, items | upb (C) | 52060.79 ±3.1% | 52322.39 ±1.9% | 55317.01 ±1.5% | 86796.70 ±1.9% | – | 1.67 | 1.81 | 1.68 | – |
| protobuf decode, items | prost (Rust) | 52876.45 ±1.6% | 51099.87 ±3.9% | 57367.40 ±3.7% | 293517.16 ±0.6% | 292683.41 ±0.6% | 5.55 | 5.76 | 5.16 | 5.48 |
| protobuf decode by tables, items | upb (C) | 64748.57 ±1.6% | 64509.86 ±1.6% | 71713.16 ±1.3% | 86035.96 ±4.5% | – | 1.33 | 1.46 | 1.28 | – |
| protobuf decode by tables, items | prost (Rust) | 65396.52 ±1.8% | 65308.09 ±2.9% | 73355.41 ±2.0% | 295645.25 ±1.1% | 298856.06 ±1.9% | 4.52 | 4.53 | 3.88 | 4.45 |
| protobuf encode, items | upb (C) | 30558.77 ±1.8% | 28652.62 ±2.7% | 29850.33 ±2.1% | 90654.09 ±1.5% | – | 2.97 | 3.32 | 3.08 | – |
| protobuf encode, items | prost (Rust) | 30579.19 ±1.2% | 29099.49 ±1.1% | 29812.61 ±1.0% | 64589.17 ±1.6% | 70093.63 ±2.9% | 2.11 | 2.26 | 2.21 | 2.4 |
| protobuf encode by tables, items | upb (C) | 58719.83 ±2.0% | 57829.75 ±2.1% | 59598.32 ±1.8% | 90520.74 ±4.0% | – | 1.54 | 1.57 | 1.55 | – |
| protobuf encode by tables, items | prost (Rust) | 58361.02 ±2.5% | 58399.14 ±2.3% | 59115.37 ±1.7% | 63915.13 ±1.5% | 69507.76 ±2.0% | 1.1 | 1.09 | 1.1 | 1.14 |
| protobuf decode, a map tile | upb (C) | 1040199.12 ±2.4% | 1001193.25 ±1.2% | 1036420.38 ±2.3% | 2310267.25 ±1.4% | – | 2.22 | 2.34 | 2.32 | – |
| protobuf decode, a map tile | prost (Rust) | 1037670.50 ±2.1% | 999679.31 ±1.4% | 1049518.44 ±2.4% | 3809840.75 ±1.4% | 3766653.00 ±1.9% | 3.67 | 3.83 | 3.64 | 3.66 |
| protobuf decode by tables, a map tile | upb (C) | 1197931.56 ±0.5% | 1163720.50 ±0.9% | 1211832.31 ±1.3% | 2281419.38 ±0.6% | – | 1.9 | 2 | 1.95 | – |
| protobuf decode by tables, a map tile | prost (Rust) | 1218323.75 ±1.6% | 1169528.12 ±1.9% | 1204924.12 ±1.4% | 3856959.75 ±1.8% | 3781136.00 ±2.0% | 3.17 | 3.27 | 3.15 | 3.22 |
| protobuf encode, a map tile | upb (C) | 827727.88 ±1.0% | 784406.75 ±1.3% | 855565.19 ±0.7% | 1630426.25 ±0.8% | – | 1.97 | 2.09 | 1.9 | – |
| protobuf encode, a map tile | prost (Rust) | 827110.19 ±1.1% | 808050.38 ±3.2% | 860644.12 ±1.8% | 2561919.00 ±0.8% | 2636807.75 ±2.3% | 3.1 | 3.29 | 3 | 3.11 |
| protobuf encode by tables, a map tile | upb (C) | 1182538.75 ±1.8% | 1120237.06 ±1.2% | 1180150.19 ±0.9% | 1642066.75 ±1.9% | – | 1.39 | 1.47 | 1.38 | – |
| protobuf encode by tables, a map tile | prost (Rust) | 1170800.38 ±1.2% | 1119549.19 ±0.9% | 1190142.31 ±1.4% | 2557601.00 ±2.4% | 2678497.00 ±0.6% | 2.18 | 2.3 | 2.18 | 2.23 |
| protobuf decode, one item | upb (C) | 15.64 ±1.3% | 14.46 ±1.0% | 16.54 ±0.8% | 36.59 ±1.5% | – | 2.34 | 2.55 | 2.21 | – |
| protobuf decode, one item | prost (Rust) | 15.96 ±2.4% | 14.40 ±0.7% | 16.54 ±1.1% | 50.32 ±1.9% | 50.00 ±1.5% | 3.15 | 3.34 | 2.88 | 3.12 |
| protobuf decode by tables, one item | upb (C) | 22.68 ±1.2% | 22.00 ±1.4% | 24.64 ±2.0% | 36.51 ±1.3% | – | 1.61 | 1.68 | 1.48 | – |
| protobuf decode by tables, one item | prost (Rust) | 22.52 ±0.8% | 21.66 ±0.8% | 24.65 ±0.9% | 48.36 ±2.3% | 48.98 ±1.8% | 2.15 | 2.22 | 1.93 | 2.12 |
| protobuf encode, one item | upb (C) | 12.60 ±1.2% | 13.24 ±0.7% | 12.81 ±0.7% | 38.23 ±0.6% | – | 3.03 | 2.95 | 3.15 | – |
| protobuf encode, one item | prost (Rust) | 12.56 ±0.9% | 13.24 ±2.2% | 12.89 ±0.9% | 13.62 ±0.8% | 14.29 ±1.9% | 1.09 | 1.03 | 1.06 | 1.1 |
| protobuf encode by tables, one item | upb (C) | 25.04 ±1.0% | 25.15 ±2.0% | 25.18 ±0.6% | 38.26 ±1.3% | – | 1.53 | 1.56 | 1.6 | – |
| protobuf encode by tables, one item | prost (Rust) | 25.08 ±0.3% | 24.88 ±0.4% | 25.23 ±0.7% | 13.52 ±0.9% | 14.18 ±0.7% | 0.539 | 0.545 | 0.542 | 0.56 |
| protobuf read, items | protozero (C++) | 61868.18 ±1.7% | 61415.30 ±0.9% | 62530.67 ±1.7% | 100735.24 ±1.3% | – | 1.63 | 1.67 | 1.68 | – |
| protobuf read, a map tile | protozero (C++) | 1170139.62 ±1.1% | 1178376.75 ±1.4% | 1212148.38 ±1.1% | 1782644.75 ±2.3% | – | 1.52 | 1.5 | 1.48 | – |
| protobuf read, packed varints | protozero (C++) | 60376.46 ±3.1% | 55963.18 ±5.9% | 54771.04 ±6.0% | 147987.30 ±2.2% | – | 2.45 | 2.63 | 2.64 | – |
| protobuf read, one item | protozero (C++) | 24.25 ±0.6% | 24.28 ±1.0% | 25.52 ±2.8% | 19.31 ±1.6% | – | 0.796 | 0.763 | 0.752 | – |
| protobuf write, items | protozero (C++) | 42682.57 ±1.0% | 39567.62 ±0.9% | 43001.84 ±0.5% | 121151.52 ±1.0% | – | 2.84 | 3.1 | 2.91 | – |
| protobuf copy, a map tile | protozero (C++) | 1935779.25 ±1.3% | 1780839.00 ±1.8% | 1925759.62 ±2.6% | 3126563.75 ±1.1% | – | 1.62 | 1.75 | 1.62 | – |
| Rng::bits 4096 | PCG64 DXSM (C) | 2800.95 ±2.0% | 2537.03 ±3.7% | 3247.71 ±2.4% | 4620.97 ±2.2% | – | 1.65 | 1.84 | 1.45 | – |
| Rng::bits 4096 | mt19937_64 (C++) | 2841.04 ±2.9% | 2448.09 ±1.8% | 3206.56 ±1.0% | 5617.94 ±2.9% | – | 1.98 | 2.57 | 2.46 | – |
| Rng::bits 4096 | SmallRng next_u64 (Rust) | 2814.80 ±2.6% | 2400.18 ±0.6% | 3260.60 ±1.4% | 3252.88 ±2.0% | 2503.57 ±3.2% | 1.16 | 1.33 | 0.987 | 0.999 |
| Rng::bits 4096 | DefaultPrng next (Zig) | 2784.97 ±1.5% | 2396.95 ±1.1% | 3323.23 ±2.3% | 2390.26 ±0.9% | – | 0.858 | 0.998 | 0.752 | – |
| Rng::below 4096 | uniform_int_distribution (C++) | 3403.87 ±2.3% | 3417.10 ±2.3% | 3484.32 ±2.8% | 6480.54 ±1.6% | – | 1.9 | 1.87 | 2.34 | – |
| Rng::below 4096 | random_range (Rust) | 3510.23 ±3.4% | 3394.79 ±1.7% | 3415.40 ±3.3% | 4110.52 ±2.6% | 3500.71 ±2.5% | 1.17 | 1.01 | 1.16 | 1.03 |
| Rng::below 4096 | uintLessThan (Zig) | 3429.93 ±2.1% | 3417.42 ±0.1% | 3440.97 ±3.1% | 8258.92 ±2.8% | – | 2.41 | 2.37 | 2.4 | – |
| Rng::fraction 4096 | uniform_real_distribution (C++) | 3001.09 ±2.1% | 2868.44 ±3.2% | 4176.89 ±2.4% | 11089.12 ±2.1% | – | 3.7 | 3.7 | 2.64 | – |
| Rng::fraction 4096 | random::<f64> (Rust) | 2899.86 ±4.1% | 2818.75 ±4.4% | 4087.41 ±1.8% | 4555.39 ±2.4% | 3417.03 ±1.3% | 1.57 | 1.56 | 1.11 | 1.14 |
| Rng::fraction 4096 | float(f64) (Zig) | 2892.79 ±3.2% | 2814.85 ±5.0% | 4142.13 ±3.0% | 9505.95 ±3.8% | – | 3.29 | 3.21 | 2.22 | – |
| Rng::shuffle 4096 ints | std::shuffle (C++) | 3592.86 ±2.1% | 3453.34 ±1.8% | 3557.24 ±1.4% | 5401.09 ±2.3% | – | 1.5 | 1.5 | 1.45 | – |
| Rng::shuffle 4096 ints | shuffle (Rust) | 3647.02 ±3.1% | 3461.97 ±1.0% | 3540.90 ±1.3% | 6270.16 ±2.5% | 5882.77 ±0.6% | 1.72 | 1.73 | 1.73 | 1.71 |
| Rng::shuffle 4096 ints | shuffle (Zig) | 3605.86 ±3.2% | 3430.85 ±1.1% | 3559.84 ±1.2% | 4413.65 ±2.9% | – | 1.22 | 1.23 | 1.21 | – |
| Rng::fill 32 KiB | fill_bytes (Rust) | 2596.87 ±3.5% | 2563.56 ±2.0% | 3591.01 ±1.3% | 2867.09 ±2.6% | 2590.62 ±2.7% | 1.1 | 1.1 | 0.795 | 0.976 |
| Rng::fill 32 KiB | fill (Zig) | 2551.26 ±1.7% | 2579.29 ±1.9% | 3568.64 ±3.2% | 2793.20 ±1.3% | – | 1.09 | 0.941 | 0.742 | – |
| SegmentedList push 1M u32 | std::deque (C++) | 1246902.50 ±1.7% | 1256243.81 ±0.9% | 1410058.00 ±2.0% | 2056650.88 ±1.8% | – | 1.65 | 1.69 | 1.49 | – |
| SegmentedList push 1M u32 | Vec (Rust) | 187610.62 ±0.5% | 194514.25 ±3.6% | 374857.12 ±0.4% | 376615.38 ±0.2% | 382104.34 ±0.7% | 2.01 | 2 | 1.02 | 2 |
| SegmentedList push 1M u32 | List (std) | 191161.58 ±1.5% | 190442.94 ±0.5% | 376665.22 ±0.7% | 230133.28 ±1.4% | – | 1.2 | 1.21 | 0.501 | – |
| SegmentedList push 1M 32-byte | std::deque (C++) | 10794340.00 ±1.1% | 11610091.00 ±1.3% | 11826464.00 ±1.9% | 15074588.00 ±2.1% | – | 1.4 | 1.37 | 1.36 | – |
| SegmentedList push 1M 32-byte | Vec (Rust) | 6664863.00 ±2.5% | 7488729.00 ±2.3% | 6696751.00 ±2.2% | 16851929.00 ±1.8% | 16299339.00 ±1.7% | 2.53 | 2.49 | 2.52 | 2.62 |
| SegmentedList push 1M 32-byte | List (std) | 9667133.00 ±1.6% | 8913573.50 ±2.6% | 8700706.50 ±1.7% | 18547389.00 ±1.8% | – | 1.92 | 1.89 | 1.91 | – |
| SegmentedList push 2x500K, arena | List (std) | 413924.03 ±1.9% | 417888.03 ±1.2% | 419198.66 ±1.6% | 429451.56 ±2.0% | – | 1.04 | 1.04 | 0.909 | – |
| SegmentedList at, 1M u32 | std::deque (C++) | 1.40 ±2.0% | 1.42 ±2.5% | 1.39 ±1.4% | 1.40 ±2.0% | – | 0.995 | 0.996 | 0.99 | – |
| SegmentedList at, 1M u32 | Vec (Rust) | 1.37 ±1.0% | 1.39 ±3.0% | 1.38 ±1.9% | 0.89 ±0.9% | 0.86 ±1.3% | 0.652 | 0.616 | 0.637 | 0.611 |
| SegmentedList at, 1M u32 | List (std) | 1.35 ±2.1% | 1.35 ±2.2% | 1.39 ±2.4% | 0.56 ±1.6% | – | 0.415 | 0.426 | 0.368 | – |
| SegmentedList iter, 1M u32 | std::deque (C++) | 30352.40 ±0.7% | 30017.17 ±1.3% | 29861.58 ±0.6% | 197942.73 ±0.6% | – | 6.52 | 6.63 | 9.92 | – |
| SegmentedList iter, 1M u32 | Vec (Rust) | 30508.18 ±1.9% | 31257.03 ±1.8% | 31305.93 ±1.1% | 29933.17 ±1.5% | 30216.75 ±0.8% | 0.981 | 0.991 | 0.986 | 0.975 |
| SegmentedList iter, 1M u32 | List (std) | 30324.98 ±1.1% | 30250.10 ±2.5% | 31205.71 ±1.2% | 29590.94 ±0.5% | – | 0.976 | 0.995 | 0.987 | – |
| sort::sort 100000 ints | qsort (C) | 852895.56 ±1.6% | 847298.94 ±1.7% | 846839.62 ±1.7% | 6303312.00 ±1.1% | – | 7.39 | 7.4 | 7.46 | – |
| sort::sort 100000 ints | std::sort (C++) | 853382.06 ±1.7% | 845189.38 ±1.4% | 841447.00 ±0.9% | 3283329.00 ±1.1% | – | 3.85 | 3.83 | 3.82 | – |
| sort::sort 100000 ints | sort_unstable (Rust) | 840331.31 ±1.2% | 819847.69 ±0.7% | 829808.06 ±0.2% | 821414.56 ±0.4% | 807836.75 ±0.6% | 0.977 | 0.98 | 0.979 | 0.973 |
| sort::sort 100000 ints | mem.sortUnstable (Zig) | 846383.88 ±0.7% | 844420.69 ±1.3% | 837838.06 ±1.4% | 3181111.25 ±1.2% | – | 3.76 | 3.75 | 3.75 | – |
| sort::sort_with 100000 ints | qsort (C) | 846432.00 ±2.3% | 856190.62 ±2.2% | 835702.75 ±2.3% | 6255727.50 ±1.2% | – | 7.39 | 7.43 | 7.38 | – |
| sort::sort_with 100000 ints | std::sort, lambda (C++) | 860173.56 ±1.8% | 855537.56 ±1.0% | 835562.44 ±1.5% | 3248822.25 ±2.1% | – | 3.78 | 3.75 | 3.8 | – |
| sort::sort_with 100000 ints | sort_unstable_by (Rust) | 844813.75 ±1.6% | 846817.56 ±1.2% | 848916.69 ±1.7% | 818217.56 ±0.5% | 828606.88 ±1.2% | 0.969 | 0.978 | 0.98 | 0.973 |
| sort::sort_with 100000 ints | mem.sortUnstable, sort.desc (Zig) | 844506.12 ±2.1% | 851899.50 ±2.1% | 830194.38 ±2.3% | 3138767.00 ±0.6% | – | 3.72 | 3.64 | 3.7 | – |
| sort::sort_stable 100000 ints | qsort (C) | 1141362.75 ±1.8% | 1137799.56 ±1.3% | 1126498.88 ±1.7% | 6334032.00 ±2.1% | – | 5.55 | 5.55 | 5.64 | – |
| sort::sort_stable 100000 ints | std::stable_sort (C++) | 1161262.56 ±2.2% | 1138321.50 ±1.6% | 1128380.25 ±1.2% | 2443101.75 ±2.0% | – | 2.1 | 2.12 | 2.15 | – |
| sort::sort_stable 100000 ints | sort (Rust) | 1141209.50 ±1.3% | 1136703.19 ±0.4% | 1096920.62 ±1.8% | 1116865.62 ±0.6% | 1133308.31 ±2.2% | 0.979 | 0.98 | 0.984 | 0.985 |
| sort::sort_stable 100000 ints | mem.sort (Zig) | 1153847.12 ±1.9% | 1142299.94 ±0.9% | 1124102.88 ±0.3% | 4626329.50 ±1.6% | – | 4.01 | 3.96 | 4.08 | – |
| validate 64 KiB ASCII | simdutf (C++) | 472.90 ±1.0% | 487.83 ±1.8% | 473.65 ±1.3% | 595.90 ±1.4% | – | 1.26 | 1.26 | 1.26 | – |
| validate 64 KiB ASCII | str::from_utf8 (Rust) | 471.67 ±3.4% | 475.00 ±1.2% | 475.32 ±2.4% | 863.75 ±2.5% | 871.90 ±3.5% | 1.83 | 1.83 | 3.58 | 1.84 |
| validate 64 KiB ASCII | unicode.utf8ValidateSlice (Zig) | 470.57 ±1.1% | 473.18 ±2.3% | 481.18 ±2.7% | 849.62 ±1.0% | – | 1.81 | 1.82 | 1.77 | – |
| validate 64 KiB ASCII, é every 1 KiB | simdutf (C++) | 524.04 ±2.3% | 532.41 ±5.0% | 542.62 ±2.4% | 772.25 ±3.4% | – | 1.47 | 1.47 | 1.44 | – |
| validate 64 KiB ASCII, é every 1 KiB | str::from_utf8 (Rust) | 520.62 ±1.9% | 518.44 ±1.6% | 548.79 ±3.7% | 1286.26 ±2.4% | 1296.73 ±3.4% | 2.47 | 2.41 | 3.67 | 2.39 |
| validate 64 KiB ASCII, é every 1 KiB | unicode.utf8ValidateSlice (Zig) | 514.08 ±1.7% | 535.25 ±3.3% | 544.03 ±1.5% | 13770.62 ±1.3% | – | 26.8 | 26.2 | 49 | – |
| validate 64 KiB Cyrillic | simdutf (C++) | 2905.24 ±2.4% | 3347.60 ±1.8% | 3336.86 ±0.4% | 3557.55 ±2.1% | – | 1.22 | 1.23 | 1.25 | – |
| validate 64 KiB Cyrillic | str::from_utf8 (Rust) | 2860.52 ±4.1% | 3111.85 ±1.3% | 3227.47 ±4.8% | 26703.48 ±1.8% | 27722.64 ±2.6% | 9.34 | 8.78 | 8.62 | 8.85 |
| validate 64 KiB Cyrillic | unicode.utf8ValidateSlice (Zig) | 2848.89 ±3.3% | 3175.48 ±0.9% | 3185.80 ±2.8% | 86155.98 ±2.9% | – | 30.2 | 29.5 | 27.8 | – |
| count 64 KiB Cyrillic | simdutf (C++) | 453.10 ±2.4% | 456.03 ±3.9% | 450.11 ±3.0% | 463.37 ±1.9% | – | 1.02 | 1.03 | 1.05 | – |
| count 64 KiB Cyrillic | chars().count() (Rust) | 453.04 ±1.9% | 463.14 ±2.6% | 453.09 ±3.0% | 1798.50 ±5.1% | 1998.69 ±4.6% | 3.97 | 4.04 | 4.08 | 4.32 |
| count 64 KiB Cyrillic | unicode.utf8CountCodepoints (Zig) | 456.03 ±2.8% | 450.31 ±2.0% | 462.90 ±1.5% | 25859.96 ±2.4% | – | 56.7 | 74.2 | 57.7 | – |
| find "the zebra" 64 KiB | memmem (C) | 424.18 ±2.0% | 424.87 ±2.0% | 436.24 ±2.3% | 6047.01 ±1.4% | – | 14.3 | 14.3 | 14.2 | – |
| find "the zebra" 64 KiB | string_view::find (C++) | 441.07 ±2.9% | 428.51 ±2.1% | 434.61 ±3.0% | 69501.48 ±1.7% | – | 158 | 153 | 153 | – |
| find "the zebra" 64 KiB | memchr::memmem (Rust) | 432.18 ±2.9% | 435.78 ±2.6% | 426.41 ±2.4% | 855.47 ±2.8% | 918.45 ±1.3% | 1.98 | 1.93 | 1.94 | 2.11 |
| find "the zebra" 64 KiB | str::find (Rust) | 431.92 ±2.1% | 427.07 ±1.8% | 426.89 ±1.7% | 25311.25 ±2.2% | 27196.78 ±2.1% | 58.6 | 61.7 | 60.3 | 63.1 |
| find "the zebra" 64 KiB | mem.find (Zig) | 426.69 ±1.9% | 445.60 ±3.5% | 428.19 ±1.7% | 27385.11 ±1.5% | – | 64.2 | 64.1 | 63.8 | – |
| find "zebra" 64 KiB | memmem (C) | 416.95 ±1.4% | 421.71 ±2.2% | 437.99 ±2.6% | 7132.21 ±2.3% | – | 17.1 | 16.7 | 17.8 | – |
| find "zebra" 64 KiB | string_view::find (C++) | 413.72 ±0.7% | 420.90 ±2.6% | 444.58 ±1.2% | 420.49 ±1.9% | – | 1.02 | 1.01 | 0.986 | – |
| find "zebra" 64 KiB | memchr::memmem (Rust) | 419.50 ±1.5% | 426.03 ±3.1% | 419.87 ±1.7% | 847.52 ±2.8% | 926.18 ±2.2% | 2.02 | 1.93 | 2.46 | 2.16 |
| find "zebra" 64 KiB | str::find (Rust) | 425.49 ±2.9% | 424.20 ±3.4% | 423.98 ±2.9% | 7483.26 ±2.1% | 9098.79 ±1.9% | 17.6 | 21.5 | 17.1 | 21.3 |
| find "zebra" 64 KiB | mem.find (Zig) | 419.54 ±2.1% | 426.87 ±2.3% | 425.68 ±2.4% | 38706.49 ±3.3% | – | 92.3 | 95 | 93.3 | – |
| find "tehn" 64 KiB | memmem (C) | 785.19 ±1.6% | 804.27 ±1.8% | 808.08 ±1.9% | 9406.67 ±1.2% | – | 12 | 11.8 | 12.1 | – |
| find "tehn" 64 KiB | string_view::find (C++) | 806.30 ±3.2% | 802.79 ±2.7% | 805.42 ±3.5% | 69648.64 ±1.5% | – | 86.4 | 77.6 | 82.5 | – |
| find "tehn" 64 KiB | memchr::memmem (Rust) | 812.87 ±2.7% | 807.78 ±3.9% | 796.14 ±1.8% | 844.15 ±2.0% | 919.14 ±1.7% | 1.04 | 1.02 | 1.03 | 1.13 |
| find "tehn" 64 KiB | str::find (Rust) | 798.68 ±2.1% | 792.82 ±1.9% | 790.11 ±2.6% | 17391.51 ±3.5% | 18257.43 ±4.3% | 21.8 | 21 | 21.7 | 22.4 |
| find "tehn" 64 KiB | mem.find (Zig) | 793.92 ±2.2% | 814.52 ±2.7% | 801.35 ±1.6% | 120853.73 ±4.1% | – | 152 | 152 | 151 | – |
| rfind "tehn" 64 KiB | string_view::rfind (C++) | 804.44 ±1.5% | 807.69 ±3.4% | 797.16 ±1.4% | 131997.78 ±1.1% | – | 164 | 152 | 150 | – |
| rfind "tehn" 64 KiB | memchr::memmem::rfind (Rust) | 798.35 ±0.6% | 804.24 ±3.2% | 828.53 ±2.6% | 26549.92 ±8.1% | 26639.43 ±2.9% | 33.3 | 33.2 | 32.9 | 31.9 |
| rfind "tehn" 64 KiB | str::rfind (Rust) | 801.44 ±2.6% | 802.88 ±1.0% | 799.23 ±1.6% | 19849.79 ±4.0% | 28134.93 ±5.2% | 24.8 | 27.5 | 30.9 | 32.9 |
| rfind "tehn" 64 KiB | mem.findLast (Zig) | 809.83 ±2.5% | 807.62 ±1.1% | 805.78 ±3.0% | 108233.09 ±1.9% | – | 134 | 134 | 133 | – |
| find any of "xyz" 64 KiB | strcspn (C) | 696.48 ±2.0% | 697.96 ±2.0% | 761.40 ±2.8% | 2496.61 ±2.0% | – | 3.58 | 3.58 | 3.26 | – |
| find any of "xyz" 64 KiB | string_view::find_first_of (C++) | 705.22 ±2.4% | 720.48 ±4.0% | 750.61 ±1.0% | 117375.69 ±1.6% | – | 166 | 171 | 156 | – |
| find any of "xyz" 64 KiB | memchr::memchr3 (Rust) | 698.80 ±2.6% | 703.66 ±1.2% | 775.86 ±2.8% | 629.43 ±0.9% | 635.31 ±1.2% | 0.901 | 0.905 | 0.829 | 0.894 |
| find any of "xyz" 64 KiB | mem.findAny (Zig) | 691.24 ±0.6% | 709.36 ±3.0% | 755.12 ±2.9% | 49463.23 ±1.7% | – | 71.6 | 75.9 | 70.7 | – |
| find any of 8 bytes 64 KiB | strcspn (C) | 1342.06 ±4.5% | 1450.28 ±1.1% | 1453.31 ±3.6% | 2572.93 ±2.5% | – | 1.92 | 1.79 | 1.72 | – |
| find any of 8 bytes 64 KiB | string_view::find_first_of (C++) | 1376.99 ±4.3% | 1416.47 ±3.8% | 1638.36 ±1.8% | 120790.97 ±1.7% | – | 87.7 | 87.2 | 73.8 | – |
| find any of 8 bytes 64 KiB | position over a table (Rust) | 1309.23 ±3.4% | 1338.44 ±4.9% | 1513.77 ±2.8% | 15645.47 ±2.3% | 14001.09 ±3.0% | 12 | 12 | 17.7 | 10.7 |
| find any of 8 bytes 64 KiB | mem.findAny (Zig) | 1329.74 ±4.2% | 1401.94 ±2.7% | 1562.73 ±2.7% | 116611.20 ±0.7% | – | 87.7 | 90.2 | 78.6 | – |
| toml parse, uv.lock | tomlc17 (C) | 375969.12 ±2.3% | 250869.52 ±2.9% | 396478.44 ±3.4% | 1139203.12 ±2.1% | – | 3.03 | 3.97 | 2.96 | – |
| toml parse, uv.lock | toml (Rust) | 371822.03 ±1.7% | 251334.94 ±1.6% | 379327.00 ±2.8% | 1663687.38 ±3.4% | 1682738.00 ±2.1% | 4.47 | 6.47 | 4.42 | 4.93 |
| toml parse, Cargo.web-sys.toml | tomlc17 (C) | 122773.14 ±1.4% | 110404.52 ±2.1% | 126133.89 ±2.4% | 774377.31 ±1.0% | – | 6.31 | 5.95 | 5.57 | – |
| toml parse, Cargo.web-sys.toml | toml (Rust) | 123250.02 ±1.7% | 113834.33 ±2.2% | 131717.16 ±1.8% | 692773.56 ±2.6% | 687770.25 ±4.4% | 5.62 | 5.66 | 5.31 | 5.48 |
| toml parse, items | tomlc17 (C) | 1833345.00 ±3.2% | 1513485.12 ±2.8% | 1761047.25 ±1.5% | 6779593.50 ±2.0% | – | 3.7 | 4 | 3.6 | – |
| toml parse, items | toml (Rust) | 1775567.38 ±1.1% | 1499988.25 ±1.8% | 1775483.25 ±2.2% | 16549588.00 ±3.8% | 20192375.00 ±6.6% | 9.32 | 10 | 9.54 | 10 |
| toml parse, tables | toml (Rust) | 3303029.25 ±8.0% | 2783402.75 ±1.4% | 3363162.00 ±5.2% | 29778219.00 ±4.7% | 28918298.00 ±3.6% | 9.02 | 10 | 9.21 | 8.89 |
| xml read, vk.xml | expat (C) | 1801843.12 ±0.9% | 1771998.38 ±2.3% | 1776302.50 ±1.4% | 9667265.00 ±1.9% | – | 5.37 | 5.49 | 5.58 | – |
| xml read, vk.xml | pugixml, a tree (C++) | 1815661.88 ±1.5% | 1828041.50 ±2.4% | 1767771.88 ±1.8% | 1705648.38 ±1.0% | – | 0.939 | 0.983 | 1.01 | – |
| xml read, vk.xml | quick-xml (Rust) | 1852621.00 ±6.7% | 1775112.12 ±1.1% | 1755342.25 ±0.9% | 2613870.50 ±3.2% | 3755094.00 ±1.5% | 1.41 | 1.44 | 1.4 | 2.12 |
| xml elements only, vk.xml | quick-xml (Rust) | 1754792.75 ±2.1% | 1719014.88 ±2.6% | 1715584.88 ±1.3% | 1577750.62 ±2.8% | 2469859.38 ±0.4% | 0.899 | 0.928 | 0.908 | 1.44 |
| xml read, gl.xml | expat (C) | 2032528.12 ±1.0% | 1994468.12 ±0.9% | 1920543.88 ±1.6% | 9909137.00 ±1.5% | – | 4.88 | 5.18 | 5.28 | – |
| xml read, gl.xml | pugixml, a tree (C++) | 2050382.25 ±1.7% | 1943413.88 ±2.4% | 1884306.88 ±2.2% | 1852277.12 ±1.6% | – | 0.903 | 0.958 | 0.988 | – |
| xml read, gl.xml | quick-xml (Rust) | 2006672.88 ±1.0% | 1974185.75 ±1.7% | 1912353.12 ±3.4% | 2788431.25 ±1.7% | 4500857.00 ±1.4% | 1.39 | 1.45 | 1.42 | 2.36 |
| xml elements only, gl.xml | quick-xml (Rust) | 1930108.38 ±1.4% | 1862699.75 ±2.4% | 1882588.75 ±1.4% | 1908128.75 ±1.5% | 3329286.00 ±2.1% | 0.989 | 1.05 | 1.02 | 1.77 |
| xml read, records | expat (C) | 3304825.75 ±0.9% | 3305111.50 ±3.7% | 3219589.75 ±1.4% | 14762143.00 ±1.3% | – | 4.47 | 4.59 | 4.72 | – |
| xml read, records | pugixml, a tree (C++) | 3317458.75 ±0.9% | 3416782.50 ±3.1% | 3146590.50 ±2.1% | 2817675.50 ±1.8% | – | 0.849 | 0.918 | 0.902 | – |
| xml read, records | quick-xml (Rust) | 3322572.00 ±1.9% | 3314792.00 ±1.8% | 3129050.50 ±1.4% | 5080941.50 ±0.8% | 7139374.50 ±0.4% | 1.53 | 1.59 | 1.6 | 2.21 |
| xml elements only, records | quick-xml (Rust) | 3247109.25 ±2.0% | 3088014.00 ±0.5% | 3146430.75 ±2.2% | 4023906.00 ±1.8% | 5522298.50 ±1.0% | 1.24 | 1.28 | 1.29 | 1.74 |

default-no-runtime-simd, the whole-array works alone

| Work | Contender | std | std -O3 | std clang 22 | Contender | Rust LLVM 20 | Ratio | Ratio -O3 | Ratio clang 22 | Ratio Rust LLVM 20 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Vec3 normalize_all 1,024 | cglm (C) | 984.20 ±1.2% | 976.36 ±2.1% | 1001.68 ±3.1% | 2023.09 ±7.1% | – | 2.06 | 2.19 | 2.12 | – |
| Vec3 normalize_all 1,024 | glm (C++) | 1014.73 ±1.3% | 1001.75 ±1.5% | 1038.86 ±1.8% | 2234.50 ±2.6% | – | 2.2 | 2.23 | 2.21 | – |
| Vec3 normalize_all 1,024 | glm SIMD (C++) | 1003.45 ±2.9% | 1010.00 ±1.3% | 1031.54 ±2.1% | 2199.32 ±3.8% | – | 2.19 | 2.25 | 2.21 | – |
| Vec3 normalize_all 1,024 | DirectXMath (C++) | 1003.11 ±1.9% | 1003.34 ±1.4% | 1017.01 ±1.4% | 2229.19 ±1.4% | – | 2.22 | 2.27 | 2.24 | – |
| Vec3 normalize_all 1,024 | glam Vec3 (Rust) | 974.05 ±4.4% | 985.00 ±1.3% | 986.41 ±2.8% | 983.91 ±5.0% | 1054.27 ±5.4% | 1.01 | 1.03 | 1.01 | 1.03 |
| Vec3 normalize_all 1,024 | glam Vec3A (Rust) | 967.06 ±2.4% | 971.92 ±4.1% | 972.18 ±2.6% | 2070.34 ±1.7% | 2120.22 ±4.1% | 2.14 | 2.18 | 2.16 | 2.16 |
| Vec3 normalize_all_fast 1,024 | cglm (C) | 690.39 ±4.3% | 700.57 ±4.3% | 750.38 ±6.0% | 1915.22 ±4.4% | – | 2.77 | 2.82 | 2.77 | – |
| Vec3 normalize_all_fast 1,024 | glm (C++) | 714.31 ±5.9% | 701.70 ±8.6% | 707.33 ±7.7% | 1904.01 ±3.3% | – | 2.67 | 2.82 | 2.92 | – |
| Vec3 normalize_all_fast 1,024 | glm SIMD (C++) | 674.43 ±2.4% | 662.76 ±3.6% | 704.03 ±6.5% | 1917.94 ±1.9% | – | 2.84 | 2.9 | 2.86 | – |
| Vec3 normalize_all_fast 1,024 | DirectXMath (C++) | 687.03 ±5.4% | 658.44 ±1.8% | 754.47 ±5.9% | 1984.24 ±2.2% | – | 2.89 | 2.9 | 2.78 | – |
| Vec3 normalize_all_fast 1,024 | glam Vec3 (Rust) | 685.16 ±2.6% | 668.91 ±4.9% | 682.03 ±3.1% | 905.45 ±0.9% | 928.33 ±7.1% | 1.32 | 1.35 | 1.35 | 1.35 |
| Vec3 normalize_all_fast 1,024 | glam Vec3A (Rust) | 697.74 ±5.0% | 660.30 ±1.3% | 668.27 ±4.6% | 1906.89 ±3.8% | 1899.85 ±2.2% | 2.73 | 2.78 | 2.74 | 2.82 |
| Vec3 length_all 1,024 | cglm (C) | 350.53 ±1.9% | 359.16 ±8.2% | 333.91 ±1.9% | 448.99 ±3.5% | – | 1.28 | 1.26 | 1.3 | – |
| Vec3 length_all 1,024 | glm (C++) | 346.25 ±2.0% | 343.68 ±4.6% | 327.51 ±2.9% | 437.20 ±1.1% | – | 1.26 | 1.3 | 1.35 | – |
| Vec3 length_all 1,024 | glm SIMD (C++) | 345.82 ±2.6% | 352.16 ±5.5% | 334.15 ±3.4% | 443.89 ±2.7% | – | 1.28 | 1.28 | 1.32 | – |
| Vec3 length_all 1,024 | DirectXMath (C++) | 347.76 ±2.4% | 371.69 ±6.3% | 326.27 ±3.1% | 1187.46 ±2.9% | – | 3.41 | 3.05 | 3.82 | – |
| Vec3 length_all 1,024 | glam Vec3 (Rust) | 363.05 ±5.4% | 359.09 ±5.8% | 350.75 ±4.9% | 434.52 ±3.0% | 426.83 ±1.3% | 1.2 | 1.27 | 1.26 | 1.28 |
| Vec3 length_all 1,024 | glam Vec3A (Rust) | 350.97 ±3.7% | 337.33 ±5.6% | 336.83 ±2.4% | 1143.25 ±2.9% | 1137.26 ±8.7% | 3.26 | 3.46 | 3.35 | 3.26 |
| Mat4 transform_points 1,024 | cglm (C) | 652.57 ±2.9% | 632.90 ±1.5% | 634.70 ±2.2% | 810.34 ±2.7% | – | 1.24 | 1.23 | 1.25 | – |
| Mat4 transform_points 1,024 | glm (C++) | 669.81 ±3.4% | 650.25 ±2.4% | 641.06 ±2.8% | 1009.36 ±3.4% | – | 1.51 | 1.51 | 1.56 | – |
| Mat4 transform_points 1,024 | glm SIMD (C++) | 649.39 ±2.8% | 640.40 ±2.6% | 663.66 ±3.5% | 623.76 ±3.4% | – | 0.961 | 0.973 | 0.987 | – |
| Mat4 transform_points 1,024 | DirectXMath (C++) | 658.11 ±3.4% | 643.85 ±4.6% | 655.19 ±1.9% | 765.38 ±2.1% | – | 1.16 | 1.2 | 1.21 | – |
| Mat4 transform_points 1,024 | glam Vec3 (Rust) | 674.37 ±1.7% | 634.35 ±2.4% | 636.47 ±1.6% | 806.91 ±4.5% | 795.59 ±2.6% | 1.2 | 1.21 | 1.22 | 1.23 |
| Mat4 transform_points 1,024 | glam Vec3A (Rust) | 684.63 ±2.1% | 636.32 ±1.4% | 636.90 ±2.9% | 658.62 ±2.4% | 642.37 ±3.2% | 0.962 | 1 | 1.04 | 0.994 |
| Mat3 transform_all 1,024 | cglm (C) | 559.89 ±1.2% | 534.84 ±2.1% | 536.71 ±2.2% | 735.82 ±1.4% | – | 1.31 | 1.35 | 1.33 | – |
| Mat3 transform_all 1,024 | glm (C++) | 559.52 ±2.5% | 540.65 ±1.8% | 550.07 ±1.2% | 866.51 ±1.8% | – | 1.55 | 1.58 | 1.57 | – |
| Mat3 transform_all 1,024 | glm SIMD (C++) | 563.03 ±1.0% | 537.59 ±2.0% | 553.36 ±1.5% | 929.04 ±2.0% | – | 1.65 | 1.69 | 1.63 | – |
| Mat3 transform_all 1,024 | DirectXMath (C++) | 561.75 ±1.1% | 544.24 ±1.6% | 548.79 ±2.4% | 700.23 ±2.7% | – | 1.25 | 1.27 | 1.35 | – |
| Mat3 transform_all 1,024 | glam Vec3 (Rust) | 566.41 ±1.8% | 537.25 ±1.7% | 547.49 ±2.0% | 759.13 ±2.8% | 734.91 ±2.1% | 1.34 | 1.37 | 1.36 | 1.34 |
| Mat3 transform_all 1,024 | glam Vec3A (Rust) | 565.09 ±1.5% | 536.89 ±2.7% | 561.20 ±2.6% | 554.66 ±3.4% | 544.92 ±2.2% | 0.982 | 1.01 | 0.962 | 1.01 |
| Mat4 transform_all 1,024 | cglm (C) | 775.85 ±1.5% | 755.84 ±2.1% | 743.93 ±1.5% | 806.75 ±3.7% | – | 1.04 | 1.01 | 1.01 | – |
| Mat4 transform_all 1,024 | glm (C++) | 791.26 ±2.0% | 750.47 ±3.8% | 745.63 ±1.9% | 1290.94 ±1.9% | – | 1.63 | 1.66 | 1.69 | – |
| Mat4 transform_all 1,024 | glm SIMD (C++) | 767.53 ±3.5% | 731.29 ±2.7% | 736.00 ±1.2% | 769.37 ±2.7% | – | 1 | 1.01 | 1.02 | – |
| Mat4 transform_all 1,024 | DirectXMath (C++) | 765.70 ±1.9% | 774.05 ±5.9% | 746.97 ±3.2% | 837.01 ±2.8% | – | 1.09 | 1.14 | 1.11 | – |
| Mat4 transform_all 1,024 | glam (Rust) | 747.32 ±2.0% | 746.54 ±1.4% | 744.15 ±1.5% | 738.52 ±2.1% | 791.78 ±3.9% | 0.988 | 1.03 | 0.988 | 1.02 |
| Mat4 transform_matrices 1,024 | cglm (C) | 2956.16 ±2.0% | 3365.38 ±5.9% | 3058.12 ±4.1% | 2853.36 ±1.7% | – | 0.965 | 1.01 | 0.985 | – |
| Mat4 transform_matrices 1,024 | glm (C++) | 2982.46 ±2.7% | 3247.87 ±2.1% | 2965.59 ±2.7% | 5197.17 ±3.6% | – | 1.74 | 1.76 | 1.77 | – |
| Mat4 transform_matrices 1,024 | glm SIMD (C++) | 2988.85 ±3.7% | 3116.45 ±6.6% | 2908.43 ±3.1% | 3276.33 ±2.0% | – | 1.1 | 1.07 | 1.11 | – |
| Mat4 transform_matrices 1,024 | DirectXMath (C++) | 2985.91 ±4.8% | 3080.93 ±3.9% | 3084.97 ±3.7% | 3143.21 ±6.2% | – | 1.05 | 1.03 | 1.03 | – |
| Mat4 transform_matrices 1,024 | glam (Rust) | 2969.76 ±2.2% | 3025.87 ±2.4% | 3008.11 ±2.0% | 2985.26 ±2.6% | 2998.03 ±4.6% | 1.01 | 0.954 | 0.991 | 1 |
| Mat4 affine_all 1,024 | cglm (C) | 2203.77 ±2.2% | 2186.42 ±1.6% | 2177.81 ±1.7% | 8593.33 ±2.3% | – | 3.9 | 3.91 | 3.94 | – |
| Mat4 affine_all 1,024 | glm (C++) | 2187.76 ±1.8% | 2218.59 ±2.6% | 2148.08 ±1.8% | 3729.15 ±3.4% | – | 1.7 | 1.69 | 1.73 | – |
| Mat4 affine_all 1,024 | glm SIMD (C++) | 2196.69 ±2.0% | 2373.08 ±7.0% | 2233.12 ±4.0% | 3785.99 ±2.3% | – | 1.72 | 1.84 | 1.72 | – |
| Mat4 affine_all 1,024 | DirectXMath (C++) | 2162.31 ±2.7% | 2247.28 ±2.9% | 2189.10 ±2.8% | 5647.56 ±2.7% | – | 2.61 | 2.59 | 2.58 | – |
| Mat4 affine_all 1,024 | glam (Rust) | 2200.21 ±1.9% | 2328.95 ±7.0% | 2159.54 ±1.4% | 3569.48 ±2.0% | 3613.98 ±1.2% | 1.62 | 1.63 | 1.66 | 1.67 |
| Vec3d normalize_all 1,024 | glm (C++) | 2690.31 ±2.6% | 3062.51 ±2.5% | 2639.40 ±2.5% | 1621.57 ±5.1% | – | 0.603 | 0.596 | 0.59 | – |
| Vec3d normalize_all 1,024 | glm SIMD (C++) | 2688.96 ±6.7% | 2907.89 ±6.7% | 2680.80 ±3.0% | 1586.12 ±3.5% | – | 0.59 | 0.561 | 0.589 | – |
| Vec3d normalize_all 1,024 | glam Vec3 (Rust) | 2673.76 ±2.5% | 2626.25 ±4.5% | 2592.50 ±1.1% | 1593.72 ±2.8% | 1580.64 ±1.0% | 0.596 | 0.589 | 0.6 | 0.587 |
| Vec3d normalize_all_fast 1,024 | glm (C++) | 1574.30 ±1.4% | 1546.90 ±1.4% | 1595.24 ±8.0% | 1568.40 ±1.4% | – | 0.996 | 1 | 0.968 | – |
| Vec3d normalize_all_fast 1,024 | glm SIMD (C++) | 1603.86 ±3.7% | 1542.69 ±1.5% | 1585.10 ±1.5% | 1583.31 ±1.1% | – | 0.987 | 0.997 | 0.984 | – |
| Vec3d normalize_all_fast 1,024 | glam Vec3 (Rust) | 1641.40 ±7.3% | 1558.92 ±1.8% | 1575.54 ±2.7% | 1638.70 ±6.1% | 1525.85 ±1.4% | 0.998 | 1 | 0.988 | 0.996 |
| Vec3d length_all 1,024 | glm (C++) | 1017.26 ±0.7% | 1011.92 ±7.2% | 987.80 ±1.9% | 1011.16 ±0.9% | – | 0.994 | 1.01 | 1.01 | – |
| Vec3d length_all 1,024 | glm SIMD (C++) | 1024.72 ±1.5% | 1013.93 ±2.2% | 988.59 ±1.5% | 1000.59 ±1.7% | – | 0.976 | 0.986 | 1 | – |
| Vec3d length_all 1,024 | glam Vec3 (Rust) | 1073.18 ±3.1% | 986.47 ±1.5% | 1047.12 ±6.3% | 1052.52 ±2.7% | 1039.55 ±3.7% | 0.981 | 1.01 | 0.975 | 0.987 |
| Mat4d transform_points 1,024 | glm (C++) | 1041.50 ±3.5% | 1029.98 ±1.5% | 1034.47 ±1.8% | 984.57 ±1.9% | – | 0.945 | 0.961 | 0.97 | – |
| Mat4d transform_points 1,024 | glm SIMD (C++) | 1044.61 ±3.1% | 1035.96 ±1.4% | 1042.68 ±1.1% | 930.11 ±1.5% | – | 0.89 | 0.863 | 0.873 | – |
| Mat4d transform_points 1,024 | glam Vec3 (Rust) | 1032.98 ±1.7% | 1056.77 ±2.1% | 1044.15 ±0.8% | 1015.49 ±1.0% | 975.20 ±1.5% | 0.983 | 0.962 | 0.974 | 0.927 |
| Mat3d transform_all 1,024 | glm (C++) | 856.18 ±2.1% | 884.71 ±1.4% | 875.67 ±2.3% | 803.18 ±2.1% | – | 0.938 | 0.912 | 0.905 | – |
| Mat3d transform_all 1,024 | glm SIMD (C++) | 862.94 ±0.9% | 868.12 ±3.1% | 877.59 ±1.5% | 771.63 ±2.1% | – | 0.894 | 0.872 | 0.864 | – |
| Mat3d transform_all 1,024 | glam Vec3 (Rust) | 884.42 ±3.5% | 858.66 ±2.2% | 868.35 ±1.7% | 820.53 ±2.2% | 780.07 ±2.3% | 0.928 | 0.954 | 0.944 | 0.906 |
| Mat4d transform_all 1,024 | glm (C++) | 1164.29 ±2.3% | 1143.30 ±1.7% | 1183.31 ±3.8% | 1508.91 ±2.4% | – | 1.3 | 1.31 | 1.31 | – |
| Mat4d transform_all 1,024 | glm SIMD (C++) | 1220.64 ±6.4% | 1144.18 ±1.8% | 1233.50 ±5.7% | 1548.64 ±4.2% | – | 1.27 | 1.3 | 1.26 | – |
| Mat4d transform_all 1,024 | glam (Rust) | 1165.89 ±3.1% | 1160.54 ±5.1% | 1170.22 ±3.9% | 1488.99 ±2.4% | 1463.39 ±2.4% | 1.28 | 1.25 | 1.26 | 1.26 |
| Mat4d transform_matrices 1,024 | glm (C++) | 4618.09 ±3.4% | 4811.29 ±6.8% | 4766.38 ±1.7% | 8682.04 ±3.1% | – | 1.88 | 3.48 | 1.81 | – |
| Mat4d transform_matrices 1,024 | glm SIMD (C++) | 4659.28 ±1.5% | 4542.41 ±1.0% | 4750.31 ±1.5% | 8195.87 ±2.2% | – | 1.76 | 1.79 | 1.78 | – |
| Mat4d transform_matrices 1,024 | glam (Rust) | 4653.70 ±2.0% | 4503.59 ±1.5% | 4739.54 ±2.2% | 6481.41 ±2.9% | 5616.69 ±2.9% | 1.39 | 1.3 | 1.26 | 1.24 |
| Mat4d affine_all 1,024 | glm (C++) | 2877.60 ±2.6% | 2934.51 ±3.5% | 2888.32 ±1.9% | 2418.01 ±1.1% | – | 0.84 | 0.831 | 0.846 | – |
| Mat4d affine_all 1,024 | glm SIMD (C++) | 2806.21 ±2.3% | 3048.76 ±6.6% | 2849.91 ±1.2% | 2409.97 ±1.7% | – | 0.859 | 0.834 | 0.855 | – |
| Mat4d affine_all 1,024 | glam (Rust) | 3025.53 ±6.2% | 2946.92 ±1.9% | 2848.88 ±2.1% | 2980.74 ±7.0% | 2801.08 ±3.0% | 0.985 | 0.98 | 1 | 0.978 |
