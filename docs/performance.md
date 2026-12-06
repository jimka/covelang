# How std compares

`make bench-compare` measures the standard library against the C library, C++ and Rust doing the same work: sorting
100,000 ints, map lookups and inserts, formatting and parsing numbers, hashing, CRC-32, UTF-8 validation and counting,
and substring search. Each comparison sets one std function against one contender, timed by the same clock on the
same inputs, and the table gives both times and their ratio. The figures below are one run of it, pasted whole.

## Results

- Measured 2026-12-06 at commit 26b4dcf7 on AMD Ryzen 9 7900 12-Core Processor, Linux 6.18.58.1-microsoft-standard-WSL2.
- Cove: release profile (-O2, LTO, no asserts), and again compiled and linked at -O3 (the std -O3 columns), Ubuntu clang
  version 20.1.2 (0ubuntu1~24.04.3); and compiled by Ubuntu clang version 22.1.8
  (++20260714014902+ca7933e47d3a-1~exp1~20260714135019.80) (the std clang 22 columns). C++: Ubuntu clang version 20.1.2
  (0ubuntu1~24.04.3), -std=c++20 -O2, libstdc++ 13. Rust: rustc 1.97.1 (LLVM 22.1.6), and rustc 1.89.0 (LLVM 20.1.7) for
  the Rust LLVM 20 columns; opt-level 3, fat LTO, one codegen unit.
- Libraries: glibc 2.39, zlib 1.3, libdeflate 1.19, simdutf 9.5.1, Abseil 20220623, rapidhash.h at 1ae7842f; crates
  crc32fast 1.5.2, foldhash 0.2.0, itoa 1.0.18, memchr 2.8.3, zlib-rs 0.6.8, zmij 1.0.23.
- default: no target flags. x86-64-v3: -march=x86-64-v3 -mpclmul (Cove, C++), -C target-cpu=x86-64-v3 -C
  target-feature=+pclmulqdq (Rust).
- Each figure: ns per operation, std::bench's median of 21 samples ± half the interquartile range. std is measured anew
  in each pair, its samples interleaved with the contender's. Ratio: the contender's time ÷ std's; above 1, std is
  faster.

default

| Work | Contender | std | std -O3 | std clang 22 | Contender | Rust LLVM 20 | Ratio | Ratio -O3 | Ratio clang 22 | Ratio Rust LLVM 20 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| format_int | snprintf %lld (C) | 5.60 ±2.0% | 5.57 ±1.7% | 5.71 ±2.5% | 26.16 ±2.5% | – | 4.68 | 4.52 | 4.47 | – |
| format_int | to_chars (C++) | 5.64 ±1.8% | 5.67 ±2.8% | 5.51 ±0.8% | 6.28 ±2.3% | – | 1.11 | 1.09 | 1.14 | – |
| format_int | itoa (Rust) | 5.61 ±1.5% | 5.59 ±2.7% | 5.57 ±0.8% | 4.66 ±1.3% | 4.68 ±1.3% | 0.83 | 0.792 | 0.793 | 0.824 |
| format_int | Display (Rust) | 5.67 ±2.4% | 5.63 ±2.7% | 5.65 ±2.0% | 14.96 ±1.1% | 14.17 ±1.2% | 2.64 | 2.62 | 2.66 | 2.52 |
| format_double | snprintf %.17g (C) | 16.75 ±1.4% | 16.10 ±1.3% | 16.51 ±1.9% | 311.19 ±2.5% | – | 18.6 | 19.1 | 19 | – |
| format_double | to_chars (C++) | 16.34 ±1.2% | 16.29 ±2.1% | 16.59 ±1.4% | 25.59 ±1.8% | – | 1.57 | 1.58 | 1.59 | – |
| format_double | zmij (Rust) | 16.63 ±1.7% | 16.12 ±1.4% | 16.27 ±1.7% | 14.44 ±2.7% | 14.57 ±1.6% | 0.868 | 0.868 | 0.879 | 0.907 |
| format_double | Debug (Rust) | 16.29 ±0.7% | 16.00 ±0.6% | 16.07 ±1.6% | 66.82 ±1.9% | 67.50 ±2.6% | 4.1 | 4.13 | 4.17 | 4.14 |
| parse_int | strtoll (C) | 10.96 ±1.6% | 10.60 ±0.2% | 11.23 ±2.0% | 11.99 ±1.7% | – | 1.09 | 1.09 | 1.06 | – |
| parse_int | from_chars (C++) | 10.86 ±1.7% | 10.80 ±2.5% | 11.27 ±0.5% | 8.21 ±1.6% | – | 0.755 | 0.758 | 0.726 | – |
| parse_int | str::parse (Rust) | 10.71 ±0.8% | 11.02 ±2.0% | 11.29 ±1.4% | 6.60 ±1.4% | 6.61 ±1.8% | 0.616 | 0.622 | 0.588 | 0.602 |
| parse_double | strtod (C) | 14.91 ±1.9% | 15.43 ±2.2% | 14.44 ±1.9% | 89.56 ±1.3% | – | 6.01 | 5.87 | 5.98 | – |
| parse_double | from_chars (C++) | 14.97 ±2.3% | 15.12 ±1.3% | 14.58 ±2.5% | 14.30 ±2.6% | – | 0.956 | 0.937 | 0.952 | – |
| parse_double | str::parse (Rust) | 15.20 ±2.5% | 15.08 ±1.4% | 14.59 ±1.4% | 14.82 ±1.7% | 14.54 ±1.6% | 0.975 | 0.969 | 1 | 0.968 |
| rapidhash 16 bytes | rapidhash.h (C) | 0.93 ±1.1% | 0.91 ±0.9% | 0.91 ±1.9% | 0.98 ±1.7% | – | 1.06 | 1.07 | 1.06 | – |
| rapidhash 16 bytes | std::hash (C++) | 0.93 ±1.4% | 0.94 ±1.0% | 0.92 ±1.0% | 2.36 ±1.8% | – | 2.54 | 2.5 | 2.55 | – |
| rapidhash 16 bytes | foldhash (Rust) | 0.93 ±1.4% | 0.93 ±1.1% | 0.94 ±2.2% | 0.69 ±1.6% | 0.69 ±1.1% | 0.737 | 0.73 | 0.853 | 0.727 |
| rapidhash 4 KiB | rapidhash.h (C) | 110.57 ±1.0% | 113.21 ±1.2% | 112.12 ±1.0% | 107.67 ±1.5% | – | 0.974 | 0.96 | 0.97 | – |
| rapidhash 4 KiB | std::hash (C++) | 111.89 ±0.9% | 114.45 ±1.2% | 111.98 ±0.9% | 391.89 ±1.0% | – | 3.5 | 3.51 | 3.49 | – |
| rapidhash 4 KiB | foldhash (Rust) | 110.41 ±1.2% | 113.50 ±1.3% | 111.67 ±1.8% | 109.19 ±1.7% | 111.96 ±1.7% | 0.989 | 0.969 | 0.975 | 0.995 |
| siphash13 16 bytes | DefaultHasher (Rust) | 6.04 ±2.1% | 6.06 ±2.2% | 5.96 ±1.0% | 6.98 ±1.6% | 6.80 ±1.1% | 1.16 | 1.14 | 1.13 | 1.12 |
| crc32::update 4 KiB | zlib crc32 (C) | 64.82 ±4.2% | 65.02 ±5.2% | 64.62 ±3.4% | 756.92 ±1.1% | – | 11.7 | 11.8 | 11.9 | – |
| crc32::update 4 KiB | libdeflate (C) | 70.30 ±1.7% | 69.07 ±1.0% | 68.14 ±1.6% | 252.39 ±2.2% | – | 3.59 | 3.63 | 3.65 | – |
| crc32::update 4 KiB | crc32fast (Rust) | 57.24 ±1.3% | 57.85 ±2.5% | 57.54 ±0.9% | 68.89 ±0.6% | 69.08 ±1.0% | 1.2 | 1.21 | 1.23 | 1.19 |
| crc32::update 4 KiB | zlib-rs (Rust) | 57.12 ±1.8% | 58.46 ±1.3% | 57.66 ±2.0% | 210.13 ±1.0% | 210.49 ±0.7% | 3.68 | 3.64 | 3.67 | 3.71 |
| Map get, hit | unordered_map (C++) | 5.52 ±3.0% | 5.46 ±1.3% | 5.44 ±3.1% | 14.98 ±2.9% | – | 2.71 | 2.77 | 2.76 | – |
| Map get, hit | flat_hash_map (C++) | 5.59 ±2.1% | 5.45 ±3.3% | 5.45 ±2.3% | 11.16 ±1.8% | – | 2 | 1.98 | 1.94 | – |
| Map get, hit | HashMap SipHash (Rust) | 5.53 ±1.5% | 5.63 ±1.8% | 5.54 ±2.2% | 15.14 ±2.5% | 15.34 ±5.2% | 2.74 | 2.8 | 2.79 | 2.76 |
| Map get, hit | HashMap foldhash (Rust) | 5.52 ±2.6% | 5.46 ±1.7% | 5.42 ±1.2% | 5.59 ±2.6% | 5.47 ±0.5% | 1.01 | 1.04 | 1.01 | 1.02 |
| Map get, miss | unordered_map (C++) | 3.03 ±1.3% | 3.07 ±2.4% | 3.09 ±2.6% | 16.19 ±5.3% | – | 5.34 | 4.99 | 5.43 | – |
| Map get, miss | flat_hash_map (C++) | 3.12 ±2.0% | 3.09 ±1.9% | 3.11 ±2.0% | 6.97 ±2.5% | – | 2.23 | 2.25 | 2.38 | – |
| Map get, miss | HashMap SipHash (Rust) | 3.07 ±2.5% | 3.09 ±1.8% | 3.06 ±1.6% | 14.09 ±3.8% | 15.09 ±3.2% | 4.58 | 4.38 | 4.99 | 5 |
| Map get, miss | HashMap foldhash (Rust) | 3.03 ±2.3% | 3.01 ±1.7% | 3.00 ±2.4% | 2.80 ±1.3% | 2.94 ±1.0% | 0.925 | 0.936 | 0.944 | 0.989 |
| Map put 10000 u64 | unordered_map (C++) | 108723.06 ±0.6% | 110704.69 ±1.1% | 110390.03 ±1.1% | 379266.56 ±0.8% | – | 3.49 | 3.46 | 3.48 | – |
| Map put 10000 u64 | flat_hash_map (C++) | 110387.68 ±2.0% | 111001.94 ±2.3% | 115111.55 ±3.6% | 301868.36 ±2.0% | – | 2.73 | 2.72 | 2.64 | – |
| Map put 10000 u64 | HashMap SipHash (Rust) | 111271.93 ±2.5% | 111442.15 ±2.8% | 111369.02 ±2.0% | 217118.23 ±2.4% | 223869.41 ±3.1% | 1.95 | 1.98 | 1.97 | 1.94 |
| Map put 10000 u64 | HashMap foldhash (Rust) | 109402.51 ±2.2% | 110021.55 ±3.0% | 110609.65 ±1.6% | 102499.91 ±2.4% | 100264.72 ±2.0% | 0.937 | 0.909 | 0.917 | 0.899 |
| sort::sort 100000 ints | qsort (C) | 872902.12 ±1.9% | 879375.50 ±1.0% | 867150.44 ±3.4% | 6662045.00 ±1.4% | – | 7.63 | 7.57 | 7.7 | – |
| sort::sort 100000 ints | std::sort (C++) | 883878.69 ±3.0% | 885775.25 ±1.0% | 893725.50 ±2.1% | 3404177.75 ±2.6% | – | 3.85 | 3.81 | 3.81 | – |
| sort::sort 100000 ints | sort_unstable (Rust) | 883812.12 ±2.8% | 885626.25 ±1.1% | 893601.12 ±2.9% | 843379.25 ±1.8% | 851491.56 ±1.9% | 0.954 | 0.966 | 0.946 | 0.969 |
| validate 64 KiB ASCII | simdutf (C++) | 1613.94 ±0.9% | 3258.56 ±2.5% | 3180.98 ±2.8% | 573.13 ±1.4% | – | 0.355 | 0.179 | 0.181 | – |
| validate 64 KiB ASCII | str::from_utf8 (Rust) | 1645.34 ±2.3% | 3269.56 ±1.6% | 3270.75 ±1.5% | 854.44 ±1.5% | 814.48 ±1.5% | 0.519 | 0.254 | 0.256 | 0.505 |
| validate 64 KiB Cyrillic | simdutf (C++) | 32623.54 ±2.5% | 33721.90 ±2.1% | 32390.83 ±0.8% | 3656.89 ±4.1% | – | 0.112 | 0.111 | 0.116 | – |
| validate 64 KiB Cyrillic | str::from_utf8 (Rust) | 32250.86 ±1.9% | 33016.49 ±2.1% | 31883.25 ±1.2% | 26077.41 ±3.2% | 25770.47 ±2.0% | 0.809 | 0.684 | 0.798 | 0.81 |
| count 64 KiB Cyrillic | simdutf (C++) | 764.01 ±3.4% | 762.26 ±3.3% | 815.49 ±0.8% | 429.43 ±2.8% | – | 0.562 | 0.558 | 0.522 | – |
| count 64 KiB Cyrillic | chars().count() (Rust) | 801.11 ±1.3% | 781.61 ±2.5% | 836.72 ±0.7% | 1807.11 ±1.4% | 1755.78 ±5.7% | 2.26 | 2.24 | 1.99 | 2.29 |
| find "the zebra" 64 KiB | memmem (C) | 5582.47 ±3.4% | 5744.24 ±2.0% | 5311.74 ±1.2% | 5842.64 ±3.0% | – | 1.05 | 1.05 | 1.13 | – |
| find "the zebra" 64 KiB | string_view::find (C++) | 5813.71 ±2.4% | 5724.36 ±2.1% | 5294.62 ±3.4% | 64654.98 ±2.5% | – | 11.1 | 11.1 | 12.3 | – |
| find "the zebra" 64 KiB | memchr::memmem (Rust) | 5726.66 ±2.7% | 5745.31 ±2.1% | 5468.01 ±1.6% | 838.17 ±2.7% | 1100.46 ±2.0% | 0.146 | 0.147 | 0.152 | 0.184 |
| find "the zebra" 64 KiB | str::find (Rust) | 5585.32 ±0.9% | 5655.18 ±2.2% | 5228.28 ±1.1% | 24104.29 ±1.6% | 23925.88 ±1.5% | 4.32 | 4.33 | 4.6 | 4.06 |
| find "zebra" 64 KiB | memmem (C) | 403.02 ±2.1% | 405.56 ±1.0% | 409.64 ±2.1% | 6754.20 ±1.3% | – | 16.8 | 16.9 | 16.9 | – |
| find "zebra" 64 KiB | string_view::find (C++) | 408.93 ±1.6% | 411.14 ±1.0% | 412.48 ±1.4% | 405.73 ±1.1% | – | 0.992 | 1 | 0.995 | – |
| find "zebra" 64 KiB | memchr::memmem (Rust) | 410.93 ±1.2% | 410.73 ±1.7% | 406.49 ±1.3% | 810.88 ±1.5% | 1137.43 ±2.5% | 1.97 | 2.1 | 1.98 | 2.77 |
| find "zebra" 64 KiB | str::find (Rust) | 405.61 ±1.8% | 406.97 ±2.0% | 399.85 ±1.3% | 6541.25 ±1.7% | 8500.18 ±2.0% | 16.1 | 17.7 | 21 | 20.9 |

x86-64-v3

| Work | Contender | std | std -O3 | std clang 22 | Contender | Rust LLVM 20 | Ratio | Ratio -O3 | Ratio clang 22 | Ratio Rust LLVM 20 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| format_int | snprintf %lld (C) | 5.60 ±1.6% | 5.56 ±1.1% | 5.42 ±0.8% | 25.33 ±1.6% | – | 4.53 | 4.54 | 4.7 | – |
| format_int | to_chars (C++) | 5.63 ±1.8% | 5.55 ±1.7% | 5.49 ±1.7% | 6.08 ±1.6% | – | 1.08 | 1.08 | 1.1 | – |
| format_int | itoa (Rust) | 5.77 ±1.4% | 5.55 ±1.4% | 5.50 ±1.8% | 4.58 ±1.1% | 4.87 ±1.5% | 0.795 | 0.834 | 0.856 | 0.849 |
| format_int | Display (Rust) | 5.64 ±1.8% | 5.59 ±0.6% | 5.55 ±1.9% | 15.03 ±1.3% | 14.12 ±1.6% | 2.67 | 2.64 | 2.68 | 2.5 |
| format_double | snprintf %.17g (C) | 16.98 ±1.5% | 16.57 ±2.4% | 16.84 ±0.7% | 317.78 ±2.5% | – | 18.7 | 18.1 | 17.8 | – |
| format_double | to_chars (C++) | 16.84 ±2.1% | 17.03 ±1.3% | 16.71 ±1.4% | 25.54 ±1.5% | – | 1.52 | 1.53 | 1.53 | – |
| format_double | zmij (Rust) | 17.08 ±2.2% | 16.61 ±1.3% | 16.78 ±1.3% | 13.76 ±2.4% | 13.27 ±2.1% | 0.805 | 0.794 | 0.767 | 0.811 |
| format_double | Debug (Rust) | 16.74 ±1.7% | 16.32 ±1.0% | 16.74 ±0.6% | 66.61 ±2.6% | 64.74 ±1.1% | 3.98 | 3.97 | 3.9 | 3.96 |
| parse_int | strtoll (C) | 10.08 ±1.0% | 10.14 ±1.4% | 10.14 ±1.0% | 11.88 ±1.7% | – | 1.18 | 1.17 | 1.16 | – |
| parse_int | from_chars (C++) | 10.13 ±1.1% | 10.04 ±1.2% | 10.20 ±1.4% | 8.21 ±2.1% | – | 0.811 | 0.815 | 0.798 | – |
| parse_int | str::parse (Rust) | 10.24 ±3.3% | 10.19 ±1.8% | 10.23 ±1.1% | 6.74 ±1.8% | 6.46 ±1.7% | 0.658 | 0.658 | 0.656 | 0.64 |
| parse_double | strtod (C) | 14.83 ±1.5% | 14.94 ±1.8% | 14.67 ±1.4% | 89.73 ±2.0% | – | 6.05 | 5.91 | 6.03 | – |
| parse_double | from_chars (C++) | 15.24 ±2.3% | 15.19 ±5.5% | 14.40 ±1.5% | 14.63 ±1.5% | – | 0.96 | 0.936 | 0.965 | – |
| parse_double | str::parse (Rust) | 15.15 ±2.5% | 14.69 ±2.2% | 14.34 ±1.2% | 15.09 ±2.1% | 14.86 ±1.5% | 0.996 | 1 | 1.05 | 0.996 |
| rapidhash 16 bytes | rapidhash.h (C) | 0.90 ±2.2% | 0.89 ±1.5% | 0.89 ±1.0% | 0.94 ±1.4% | – | 1.04 | 1.05 | 1.05 | – |
| rapidhash 16 bytes | std::hash (C++) | 0.90 ±1.0% | 0.91 ±1.1% | 0.91 ±3.3% | 2.39 ±1.3% | – | 2.64 | 2.82 | 2.62 | – |
| rapidhash 16 bytes | foldhash (Rust) | 0.89 ±1.0% | 0.90 ±1.6% | 0.89 ±0.7% | 0.68 ±0.8% | 0.69 ±1.4% | 0.762 | 0.878 | 0.769 | 0.767 |
| rapidhash 4 KiB | rapidhash.h (C) | 112.05 ±1.3% | 113.15 ±1.1% | 111.38 ±0.7% | 104.04 ±1.3% | – | 0.928 | 0.98 | 0.92 | – |
| rapidhash 4 KiB | std::hash (C++) | 114.01 ±1.8% | 113.07 ±2.1% | 112.67 ±2.1% | 394.28 ±1.6% | – | 3.46 | 3.52 | 3.5 | – |
| rapidhash 4 KiB | foldhash (Rust) | 112.95 ±3.0% | 112.55 ±1.9% | 111.10 ±2.3% | 116.81 ±1.5% | 116.65 ±1.2% | 1.03 | 1.03 | 1.03 | 1.03 |
| siphash13 16 bytes | DefaultHasher (Rust) | 5.94 ±1.1% | 5.88 ±2.5% | 5.98 ±2.1% | 7.71 ±1.8% | 7.44 ±1.9% | 1.3 | 1.2 | 1.19 | 1.26 |
| crc32::update 4 KiB | zlib crc32 (C) | 64.22 ±2.6% | 64.43 ±2.8% | 64.88 ±2.0% | 765.22 ±1.2% | – | 11.9 | 11.8 | 11.8 | – |
| crc32::update 4 KiB | libdeflate (C) | 68.99 ±1.0% | 67.77 ±1.3% | 68.55 ±1.7% | 252.63 ±1.2% | – | 3.66 | 3.66 | 3.64 | – |
| crc32::update 4 KiB | crc32fast (Rust) | 57.19 ±2.3% | 57.16 ±1.9% | 58.72 ±9.5% | 69.16 ±1.2% | 69.55 ±2.5% | 1.21 | 1.22 | 1.21 | 1.24 |
| crc32::update 4 KiB | zlib-rs (Rust) | 57.15 ±1.4% | 56.86 ±1.9% | 56.55 ±1.1% | 209.08 ±0.9% | 206.82 ±1.2% | 3.66 | 3.71 | 3.65 | 3.68 |
| Map get, hit | unordered_map (C++) | 5.37 ±3.0% | 5.40 ±1.2% | 5.90 ±2.1% | 14.87 ±4.2% | – | 2.77 | 2.82 | 2.55 | – |
| Map get, hit | flat_hash_map (C++) | 5.53 ±3.5% | 5.57 ±2.6% | 5.91 ±3.2% | 13.64 ±6.7% | – | 2.47 | 1.95 | 1.76 | – |
| Map get, hit | HashMap SipHash (Rust) | 5.42 ±1.8% | 5.46 ±0.9% | 5.98 ±2.8% | 14.88 ±5.0% | 14.99 ±5.1% | 2.74 | 2.7 | 2.55 | 2.74 |
| Map get, hit | HashMap foldhash (Rust) | 5.32 ±3.1% | 5.35 ±0.8% | 5.82 ±2.2% | 5.33 ±2.4% | 5.56 ±0.7% | 1 | 1.01 | 0.947 | 1.02 |
| Map get, miss | unordered_map (C++) | 3.04 ±3.4% | 3.06 ±2.5% | 3.00 ±4.4% | 18.32 ±6.0% | – | 6.02 | 6.05 | 5.82 | – |
| Map get, miss | flat_hash_map (C++) | 3.04 ±1.4% | 3.12 ±1.8% | 3.08 ±2.5% | 6.89 ±2.8% | – | 2.27 | 2.15 | 2.42 | – |
| Map get, miss | HashMap SipHash (Rust) | 2.98 ±1.6% | 3.05 ±2.7% | 2.91 ±3.2% | 13.91 ±2.3% | 12.83 ±3.2% | 4.67 | 4.78 | 4.78 | 4.31 |
| Map get, miss | HashMap foldhash (Rust) | 2.95 ±1.8% | 2.97 ±2.2% | 2.88 ±2.4% | 2.72 ±1.8% | 2.80 ±1.8% | 0.922 | 0.918 | 0.972 | 0.961 |
| Map put 10000 u64 | unordered_map (C++) | 112756.59 ±2.2% | 110239.16 ±4.3% | 111251.77 ±1.5% | 383451.53 ±2.3% | – | 3.4 | 3.42 | 3.4 | – |
| Map put 10000 u64 | flat_hash_map (C++) | 113526.54 ±2.3% | 111640.35 ±2.9% | 111204.75 ±2.5% | 303339.17 ±1.3% | – | 2.67 | 2.65 | 2.65 | – |
| Map put 10000 u64 | HashMap SipHash (Rust) | 112979.30 ±2.4% | 110101.97 ±2.7% | 115247.69 ±4.1% | 248794.78 ±2.3% | 411606.31 ±1.5% | 2.2 | 2.25 | 2.19 | 3.56 |
| Map put 10000 u64 | HashMap foldhash (Rust) | 115218.71 ±2.5% | 108536.34 ±1.0% | 110381.23 ±2.3% | 105847.17 ±2.5% | 100908.52 ±2.5% | 0.919 | 0.916 | 0.92 | 0.916 |
| sort::sort 100000 ints | qsort (C) | 898101.56 ±2.4% | 873262.31 ±2.0% | 900033.56 ±3.2% | 6637965.00 ±1.4% | – | 7.39 | 7.71 | 7.65 | – |
| sort::sort 100000 ints | std::sort (C++) | 888481.50 ±1.9% | 910276.00 ±1.4% | 877906.56 ±1.7% | 3389873.75 ±1.3% | – | 3.82 | 3.78 | 3.87 | – |
| sort::sort 100000 ints | sort_unstable (Rust) | 880955.06 ±0.8% | 881828.19 ±2.7% | 863656.69 ±1.0% | 867287.81 ±1.4% | 861220.31 ±1.9% | 0.984 | 0.98 | 0.98 | 0.953 |
| validate 64 KiB ASCII | simdutf (C++) | 688.45 ±1.1% | 723.63 ±3.2% | 686.25 ±1.2% | 572.38 ±1.9% | – | 0.831 | 0.809 | 0.832 | – |
| validate 64 KiB ASCII | str::from_utf8 (Rust) | 698.92 ±1.0% | 713.46 ±2.8% | 692.28 ±2.2% | 1633.69 ±1.3% | 838.87 ±1.0% | 2.34 | 1.16 | 1.2 | 1.19 |
| validate 64 KiB Cyrillic | simdutf (C++) | 3239.01 ±4.3% | 3217.83 ±8.1% | 3135.82 ±8.4% | 3847.01 ±6.2% | – | 1.19 | 1.18 | 1.23 | – |
| validate 64 KiB Cyrillic | str::from_utf8 (Rust) | 3096.85 ±1.7% | 3062.36 ±2.0% | 2988.62 ±2.7% | 26496.90 ±1.9% | 26657.36 ±2.0% | 8.56 | 8.72 | 7.78 | 8.84 |
| count 64 KiB Cyrillic | simdutf (C++) | 820.42 ±1.1% | 810.42 ±2.4% | 822.34 ±2.1% | 417.96 ±1.3% | – | 0.509 | 0.515 | 0.516 | – |
| count 64 KiB Cyrillic | chars().count() (Rust) | 844.71 ±1.5% | 867.81 ±2.3% | 840.12 ±1.7% | 1717.55 ±4.2% | 1797.36 ±5.1% | 2.03 | 2.16 | 2.13 | 2.12 |
| find "the zebra" 64 KiB | memmem (C) | 5979.49 ±1.7% | 5943.00 ±2.9% | 5661.77 ±2.8% | 5927.92 ±1.7% | – | 0.991 | 0.987 | 1.04 | – |
| find "the zebra" 64 KiB | string_view::find (C++) | 6016.37 ±1.7% | 6085.61 ±2.9% | 5743.55 ±4.1% | 59580.81 ±1.6% | – | 9.9 | 10.2 | 11.5 | – |
| find "the zebra" 64 KiB | memchr::memmem (Rust) | 6039.30 ±1.5% | 6122.55 ±2.7% | 5617.15 ±2.9% | 791.93 ±1.0% | 884.08 ±2.2% | 0.131 | 0.136 | 0.147 | 0.144 |
| find "the zebra" 64 KiB | str::find (Rust) | 5941.34 ±0.8% | 5904.76 ±1.9% | 5661.31 ±1.8% | 24430.49 ±2.5% | 24238.66 ±3.8% | 4.11 | 4.06 | 4.34 | 4.02 |
| find "zebra" 64 KiB | memmem (C) | 406.24 ±2.5% | 408.63 ±3.1% | 405.76 ±1.3% | 6839.32 ±1.6% | – | 16.8 | 16.8 | 16.6 | – |
| find "zebra" 64 KiB | string_view::find (C++) | 404.86 ±0.8% | 424.88 ±2.0% | 408.82 ±0.7% | 409.39 ±2.6% | – | 1.01 | 1 | 0.99 | – |
| find "zebra" 64 KiB | memchr::memmem (Rust) | 417.52 ±1.7% | 414.18 ±3.9% | 405.43 ±1.0% | 787.40 ±1.8% | 864.21 ±2.2% | 1.89 | 2.03 | 2.02 | 2.1 |
| find "zebra" 64 KiB | str::find (Rust) | 403.05 ±1.1% | 410.41 ±2.2% | 404.86 ±2.2% | 7065.57 ±1.8% | 6605.10 ±1.6% | 17.5 | 16.1 | 20.9 | 16.1 |

## Contenders

| Contender | Version | Where its code comes from | Chooses instructions at run time |
| --- | --- | --- | --- |
| glibc's `qsort`, `snprintf`, `strtoll`, `strtod` and `memmem` | glibc 2.39 | precompiled library | no: one implementation each, none an IFUNC |
| zlib's `crc32` | zlib 1.3 | precompiled library | no: a table, with no PCLMULQDQ code in Ubuntu's `libz.so.1.3` |
| `libdeflate_crc32` | libdeflate 1.19 | precompiled library | yes: PCLMULQDQ, or VPCLMULQDQ on 128-bit registers; Ubuntu's `libdeflate.so.0` has no wider code |
| `rapidhash_withSeed` | `rapidhash.h` at commit `1ae7842f` | header compiled as C by cove's build, with the run's flags | no |
| `std::sort`, `std::unordered_map`, `std::hash`, `std::string_view::find` | libstdc++ 13 | headers compiled with the run's flags | no |
| `std::to_chars` and `std::from_chars` | libstdc++ 13 | precompiled in `libstdc++.so` for floating point; headers for integers | no |
| `absl::flat_hash_map` with `absl::Hash` | Abseil 20220623 | header template compiled with the run's flags, over Ubuntu's precompiled hash and table libraries | no |
| simdutf's validation and counting | simdutf 9.5.1 | precompiled static library (`make simdutf`) | yes: the widest of its kernels the processor runs |
| `sort_unstable`, `HashMap`, `DefaultHasher`, `Display`, `Debug`, `str::parse`, `str::from_utf8`, `chars().count()`, `str::find` | the standard library of rustc 1.97.1, or of 1.89.0 in the `Rust LLVM 20` columns | the bitcode the toolchain ships, compiled again by fat LTO with the run's flags | no |
| `itoa`, `zmij`, `foldhash`, `memchr::memmem` | crates of `Cargo.lock` | compiled with the run's flags | `memchr::memmem`: yes, SSE2 or AVX2 |
| `crc32fast` | crc32fast 1.5.2 | compiled with the run's flags | yes: AVX-512 VPCLMULQDQ, PCLMULQDQ or a table |
| `zlib_rs::crc32::crc32` | zlib-rs 0.6.8 | compiled with the run's flags, its default features | yes: PCLMULQDQ or a table |

The last column comes from each library as built here: its disassembly, and for a choice made at run time the source
that makes it. crc32fast compiles its AVX-512 VPCLMULQDQ path on rustc 1.89 and later, and both flag sets' archives hold
it; this Ryzen 9 7900 has the features, so `crc32fast` runs it in both sets. zlib-rs compiles its VPCLMULQDQ path only
when AVX-512 is enabled at compile time, which neither set does, so it runs PCLMULQDQ. std's `crc32::update` chooses
at run time too, the widest carry-less-multiply fold the processor runs, here the 512-bit one in both sets. Its other
code is chosen at compile time, so at default flags its UTF-8 validation is portable code (SSSE3 and AVX2 need flags
that default x86-64 lacks), against contenders that choose wider instructions as they run; the `x86-64-v3` table is
where both sides may use the same instructions. Rust's `str::from_utf8` is scalar code, a word at a time, in the `x86-64-v3`
archive too: its disassembly there holds no vector register.

The reference `rapidhash.h` declares its functions always inlined, so its loop holds the whole hash with no call. std's
`hash::rapidhash` is `inline` up to 16 bytes, a hint, and calls `rapidhash_long` above.

## How it measures

- **One clock.** `std::bench` times every contender, std's and the others alike, so every figure comes from the same
  calibration, the same 21 samples and the same median ([std::bench](std/bench.md)). Each figure is nanoseconds per
  operation, and its spread half the interquartile range.
- **Loops in each language.** Every contender is one loop function with the same C signature, which runs the work `n`
  times: std's, the C libraries' and simdutf's in Cove, C++'s as `extern "C"` functions, Rust's as `#[no_mangle] extern
  "C"` functions. The call through a pointer happens once per sample of 10 ms or more, never per operation. Each loop
  reads its inputs again in every iteration, so no compiler can move a length test out of the loop on one side only.
- **The same inputs.** Cove makes the inputs once from fixed generators, those of std's own benchmarks in `tests/std`,
  and hands them to every loop by pointer, so all sides read the same bytes.
- **The same `keep`.** Every loop passes its inputs and its result to a `keep` that does what `bench::keep` does, a
  volatile store of a pointer and a signal fence, so each language pays the same to stop its compiler from removing the
  work. Rust's loops read the harness's arrays without bounds checks, as Cove and C++ do; the contenders' own code keeps
  its checks.
- **Pairs.** Each comparison is std against one contender, their samples interleaved, so drift in the machine's speed
  reaches both alike; std is measured anew in each pair.
- **Same answers first.** Before each run of the benchmarks, `cove test --release`, with the same flags and the same
  archives, runs every contender of a work on the same case and requires the same answer: the same sorted ints, map
  values, texts that read back to the same double, parsed values, CRC-32s, validation results, counts and indexes, and
  `hash::rapidhash` equal to the reference at every length from 0 to 300 bytes. Each loop's answer is cleared before it
  runs, so a loop that writes none fails.
- **Two flag sets.** `default` has no target flags. `x86-64-v3` gives `-march=x86-64-v3 -mpclmul` to Cove and C++ and
  `-C target-cpu=x86-64-v3 -C target-feature=+pclmulqdq` to Rust, on a processor that has every feature they enable.
  std chooses its code at compile time, CRC-32 on x86-64 apart ([Instruction sets](build.md#instruction-sets)), so its
  other default figures are of its portable or SSE2 code, while several contenders choose at run time (above).
- **Each language at its release settings.** Cove: the release profile, `-O2` with LTO and no asserts. C++: clang++ 20
  at `-O2`. Rust: cargo's release profile at `opt-level = 3`, with fat LTO, one codegen unit and `panic = "abort"`.
  Within each flag set, std is measured four times, each its own `cove test --bench`: in the release profile; compiled
  and linked at `-O3`, LTO still on (`std -O3`); compiled by clang 22 instead of clang 20 (`std clang 22`), the C++
  archive staying on clang 20; and against the Rust contenders built by rustc 1.89, whose LLVM is 20 (`Rust LLVM 20`).
  Each ratio is the pair of its own run, the contender measured anew in it, so it need not equal the contender's figure
  in the `Contender` column divided by std's in its own. The loops written in Cove, around the C libraries,
  `rapidhash.h` and simdutf, are compiled as std is (the libraries themselves stay precompiled, `rapidhash.h` aside) in
  the `-O3` and clang 22 runs, so those rows' `Ratio -O3` and `Ratio clang 22` compare std and the contender built the
  same way.

## LLVM 20 against LLVM 22

The `std clang 22` columns change only the C compiler of Cove's build, from clang 20 to clang 22, which compiled the
generated C with no warning; the `Rust LLVM 20` columns change only the Rust toolchain, from rustc 1.97.1 (LLVM 22) to
1.89.0 (LLVM 20). Each column comes from a run of its own, not from one pair interleaved with the `std` or `Contender`
column, so a difference within the two spreads is noise. std's own figure also moves from one run to the next as its
code's layout changes: the `Ratio Rust LLVM 20` column divides by std's figure in that run, which the table does not
show, so for the Rust rows compare the `Contender` and `Rust LLVM 20` figures directly. The rustc 1.97.1 archive is
measured again in the `-O3` and clang 22 runs: a ratio there times std's figure in the same run gives the contender's
time in that run, which shows how far one archive moves between runs. Below, a difference counts only where both flag
sets show it, each from runs of its own; one that a single flag set shows is marked so, since one run per build cannot
tell the compiler from code layout there.

std on clang 22 against clang 20, the `std` and `std clang 22` columns:

- Hashing, map misses, sorting and finding "zebra" agree within 3% in both flag sets, CRC-32 within 4%, and
  formatting and map puts within 5%.
- Finding "the zebra" takes 4 to 9% less on clang 22 in both flag sets, on all four of its rows: 5,311.74 ns against
  5,582.47 beside `memmem` at default flags, 5,661.77 against 5,979.49 with `x86-64-v3`. At `-O3` it agrees with `-O2`
  within 3% in both sets.
- `parse_double` takes 1 to 6% less on clang 22 in both flag sets, on all three of its rows (14.44 ns against 14.91
  beside `strtod` at default flags, 14.67 against 14.83 with `x86-64-v3`).
- One flag set only: `parse_int` takes 2 to 5% longer on clang 22 at default flags, on all three of its rows (11.23 ns
  against 10.96 beside `strtoll`), and agrees within 1% with `x86-64-v3`.
- One flag set only: map hits take 7 to 10% longer on clang 22 with `x86-64-v3`, on all four rows (5.90 ns against
  5.37 beside `unordered_map`), and agree within 3% at default flags. At `-O3` every map lookup row agrees with `-O2`
  within 3% in both sets.
- One flag set only: counting code points takes 4 to 7% longer on clang 22 at default flags, on both rows (815.49 ns
  against 764.01 beside simdutf), and agrees within 1% with `x86-64-v3`.
- UTF-8 validation at default flags, std's portable code, shows code layout rather than a compiler. On the ASCII text
  the `-O2` run took 1,613.94 ns and the `Rust LLVM 20` run about 1,613 (814.48 ÷ 0.505), while the `-O3` run took
  3,258.56 and the clang 22 run 3,180.98: the same code, a different build. On the Cyrillic text the three agree within
  5%. With the `x86-64-v3` flags, where the SSSE3 and AVX2 code runs, the three agree within 6% on both texts.

Rust on LLVM 20 against LLVM 22, the `Contender` and `Rust LLVM 20` columns. A row isolates the compiler only where its
library source is the same in both releases. The crates are the same source on both toolchains, from `Cargo.lock`; the
standard library's sources, diffed between the two releases' `rust-src`:

| Rust row | Its standard library source, 1.89.0 against 1.97.1 |
| --- | --- |
| `sort_unstable` | changed: the pivot read is bounds-checked, `choose_pivot` is `#[inline]`, the small sorts refactored |
| `HashMap` | changed: hashbrown 0.15.4 against 0.17.1, its raw table rewritten |
| `Display` | changed: integer formatting restructured, `fmt::write` rewritten |
| `Debug` | changed: `fmt::write` rewritten, the exponent form's digits restructured |
| `str::parse` | unchanged for `i64`; for `f64` moved and its traits renamed, the algorithm the same |
| `DefaultHasher` | the same code, its attributes and `const fn` changed |
| `str::from_utf8`, `chars().count()` | unchanged but for one expression written with `is_multiple_of` |
| `str::find` | unchanged on x86-64 |

- On unchanged source, `memchr::memmem` is slower on LLVM 20 in both sets: 1,100.46 ns against 838.17 for "the zebra"
  at default flags, where the 1.97.1 archive took 845 and 831 in the `-O3` and clang 22 runs, and 884.08 against
  791.93 with `x86-64-v3` (833 and 826 in those runs). "zebra" shows the same, 1,137.43 against 810.88 at default flags
  (863 and 805) and 864.21 against 787.40 with `x86-64-v3` (841 and 819).
- `zmij`, `crc32fast`, `zlib-rs`, `DefaultHasher`, foldhash over 4 KiB, `str::parse` of an `f64` and `str::find` of
  "the zebra" agree within 2% of the range the 1.97.1 archive covers in its three runs, in both sets.
- One flag set only: `str::parse` of an `i64`, unchanged, is 4% faster on LLVM 20 with `x86-64-v3` (6.46 ns against
  6.71 to 6.74) and within the archive's range at default flags (6.61 against 6.60 to 6.85); `itoa` is 3 to 6% slower
  on LLVM 20 with `x86-64-v3` (4.87 ns against 4.58 to 4.71) and within 1% of the range at default flags (4.68 against
  4.42 to 4.66).
- Of the rows whose source changed, `Display` is faster on 1.89 in both sets (14.17 ns against 14.75 to 15.03 at
  default flags, 14.12 against 14.76 to 15.03 with `x86-64-v3`); `Debug`, `sort_unstable`, the `HashMap` puts and hits
  with foldhash and the hits with SipHash agree within 2% of the range the 1.97.1 archive covers. One flag set only:
  the `HashMap` misses with foldhash are slower on 1.89 at default flags (2.94 ns against 2.80 to 2.83) and at the top
  of the archive's range with `x86-64-v3` (2.80 against 2.72 to 2.80); with SipHash, its puts of 10,000 keys took
  411,606.31 ns on 1.89 with `x86-64-v3` against 247,729 to 252,392, but within 2% of the range at default flags
  (223,869.41 against 217,118 to 220,655), and its misses 12.83 ns against 13.91 to 14.58 with `x86-64-v3`, within the
  range at default flags. Those differences belong to the library and the compiler together.
- Five rows move as much between runs of the same archive as between the toolchains, so they say nothing about LLVM.
  foldhash over 16 bytes took 0.69 ns in the `-O2` run at default flags, 0.68 in the `-O3` run and 0.80 in the clang 22
  run, where LLVM 20 took 0.69, and with `x86-64-v3` 0.68, 0.79 and 0.68, where LLVM 20 took 0.69. `str::find` of
  "zebra" took 6,541.25 ns in the `-O2` run at default flags, about 7,200 and 8,400 in the other two, where LLVM 20 took
  8,500.18, and with `x86-64-v3` 7,065.57, about 6,610 and 8,460, where LLVM 20 took 6,605.10. `str::from_utf8` of the
  ASCII text took 1,633.69 ns in the `-O2` run with `x86-64-v3` and about 830 in the other two, against 838.87 on LLVM
  20, and about 830 to 854 in the three runs at default flags, against 814.48. Of the Cyrillic text it took about 22,580
  to 26,080 ns in the three runs at default flags and 23,250 to 26,700 with `x86-64-v3`, against 25,770.47 and 26,657.36
  on LLVM 20. `chars().count()` took about 1,665 to 1,807 ns in the three runs at default flags and 1,718 to 1,874 with
  `x86-64-v3`, against 1,755.78 and 1,797.36 on LLVM 20.

## Running it

```console
$ make simdutf SIMDUTF_REPO=~/cpp/external_repos/simdutf    # once; a local clone needs no network
$ make PROFILE=release bench-compare > results.md
```

It needs clang++ 20, cargo with the crates of `bench/compare/rust/Cargo.lock` in its cache (it runs `--offline
--locked`), the rustup toolchain 1.89 (`rustup toolchain install 1.89`), clang 22 from apt.llvm.org (`llvm.sh 22`,
with `llvm-22-dev`; `LLVM22_CONFIG` names another `llvm-config`), zlib and libdeflate (`zlib1g-dev`,
`libdeflate-dev`), Abseil (`libabsl-dev`) and simdutf 9.5 or later (`make simdutf`). It checks each before it builds
anything and stops at the first one missing, with the fix. It builds a second cove, whose C compiler is clang 22, in
`build/compare-clang22`, for this benchmark alone. Build steps and cove's output go to standard error, the Markdown
alone to standard output. It takes about 6 minutes on the machine above, and runs on a quiet machine best.

`bench/compare/source/third_party/rapidhash.h` is the reference as vendored; `run.py` checks its SHA-256 and stops
when the file differs. To fetch it again:

```console
$ curl -o bench/compare/source/third_party/rapidhash.h https://raw.githubusercontent.com/Nicoshev/rapidhash/1ae7842f59f25929a338e5a76e3fa350673e48e1/rapidhash.h
```

## Limits

- zlib-ng and `ryu` are not available offline; `zlib-rs`, the Rust port of zlib-ng, and `zmij`, the Rust port of the
  algorithm `fmt::format_double` ports, stand in for them. Rust's `Display` writes no exponent for doubles, so `Debug`
  stands in for it there.
- The `x86-64-v3` set runs only on x86-64.
- The machine is WSL2 on Windows, whose timer and scheduling add noise; the spread shows how much.
- The figures are of one machine and one commit, which the header names; a later commit may differ.
