# How std compares

`make bench-compare` measures the standard library against the C library, C++ and Rust doing the same work: sorting
100,000 ints, map lookups and inserts, formatting and parsing numbers, hashing, CRC-32, UTF-8 validation and counting,
and substring search. Each comparison sets one std function against one contender, timed by the same clock on the
same inputs, and the table gives both times and their ratio. The figures below are one run of it, pasted whole.

## Results

- Measured 2026-12-06 at commit fcc7ec25 on AMD Ryzen 9 7900 12-Core Processor, Linux 6.18.58.1-microsoft-standard-WSL2.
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
| format_int | snprintf %lld (C) | 5.44 ±1.1% | 5.34 ±0.6% | 5.42 ±2.4% | 24.80 ±1.5% | – | 4.56 | 4.49 | 4.53 | – |
| format_int | to_chars (C++) | 5.39 ±1.5% | 5.32 ±0.4% | 5.45 ±1.4% | 5.90 ±1.0% | – | 1.09 | 1.09 | 1.09 | – |
| format_int | itoa (Rust) | 5.41 ±2.1% | 5.33 ±0.5% | 5.44 ±0.7% | 4.50 ±1.5% | 4.49 ±1.4% | 0.832 | 0.81 | 0.797 | 0.824 |
| format_int | Display (Rust) | 5.43 ±1.0% | 5.36 ±0.9% | 5.43 ±2.4% | 14.29 ±0.4% | 13.35 ±1.6% | 2.63 | 2.62 | 2.65 | 2.46 |
| format_double | snprintf %.17g (C) | 15.91 ±2.0% | 15.56 ±1.2% | 15.76 ±1.4% | 295.38 ±0.4% | – | 18.6 | 18.7 | 18.6 | – |
| format_double | to_chars (C++) | 15.97 ±2.2% | 15.50 ±0.4% | 15.75 ±1.3% | 24.97 ±0.8% | – | 1.56 | 1.57 | 1.57 | – |
| format_double | zmij (Rust) | 15.94 ±0.7% | 15.75 ±1.6% | 15.91 ±2.2% | 13.96 ±0.5% | 13.90 ±2.5% | 0.876 | 0.874 | 0.872 | 0.907 |
| format_double | Debug (Rust) | 15.87 ±1.0% | 15.79 ±0.7% | 15.79 ±2.0% | 65.03 ±1.0% | 63.30 ±1.3% | 4.1 | 4.06 | 4.07 | 4.12 |
| parse_int | strtoll (C) | 10.52 ±0.9% | 10.37 ±0.3% | 11.05 ±0.6% | 11.60 ±1.6% | – | 1.1 | 1.09 | 1.04 | – |
| parse_int | from_chars (C++) | 10.45 ±0.3% | 10.39 ±0.8% | 11.05 ±2.5% | 7.92 ±1.0% | – | 0.758 | 0.754 | 0.715 | – |
| parse_int | str::parse (Rust) | 10.52 ±1.0% | 10.41 ±1.5% | 11.08 ±0.7% | 6.66 ±2.3% | 6.27 ±1.1% | 0.634 | 0.619 | 0.585 | 0.602 |
| parse_double | strtod (C) | 14.52 ±2.0% | 14.31 ±1.6% | 14.28 ±1.4% | 92.64 ±1.8% | – | 6.38 | 5.89 | 5.96 | – |
| parse_double | from_chars (C++) | 14.97 ±4.2% | 14.68 ±2.2% | 14.25 ±2.0% | 14.00 ±5.0% | – | 0.935 | 0.933 | 0.959 | – |
| parse_double | str::parse (Rust) | 14.58 ±1.6% | 14.46 ±1.9% | 14.38 ±0.9% | 14.41 ±1.8% | 14.39 ±1.3% | 0.988 | 0.98 | 1.01 | 0.967 |
| rapidhash 16 bytes | rapidhash.h (C) | 1.90 ±1.6% | 1.93 ±2.0% | 1.91 ±1.4% | 0.97 ±2.0% | – | 0.51 | 0.491 | 0.5 | – |
| rapidhash 16 bytes | std::hash (C++) | 1.95 ±1.3% | 1.93 ±0.5% | 1.94 ±1.8% | 2.31 ±1.0% | – | 1.19 | 1.18 | 1.19 | – |
| rapidhash 16 bytes | foldhash (Rust) | 1.91 ±1.2% | 1.90 ±0.5% | 1.91 ±0.9% | 0.66 ±1.8% | 0.77 ±1.0% | 0.346 | 0.345 | 0.399 | 0.401 |
| rapidhash 4 KiB | rapidhash.h (C) | 101.00 ±1.1% | 100.86 ±1.3% | 100.88 ±0.7% | 105.51 ±1.4% | – | 1.04 | 1.04 | 1.04 | – |
| rapidhash 4 KiB | std::hash (C++) | 102.05 ±0.8% | 101.56 ±0.8% | 99.74 ±1.0% | 385.57 ±0.9% | – | 3.78 | 3.8 | 3.82 | – |
| rapidhash 4 KiB | foldhash (Rust) | 97.68 ±2.1% | 101.90 ±1.5% | 97.64 ±1.2% | 103.38 ±1.3% | 108.01 ±1.9% | 1.06 | 1.06 | 1.06 | 1.06 |
| siphash13 16 bytes | DefaultHasher (Rust) | 5.63 ±2.4% | 5.81 ±1.5% | 5.76 ±1.4% | 6.84 ±1.6% | 6.71 ±2.3% | 1.21 | 1.21 | 1.13 | 1.11 |
| crc32::update 4 KiB | zlib crc32 (C) | 61.78 ±2.2% | 63.65 ±2.3% | 61.72 ±1.9% | 722.30 ±1.1% | – | 11.7 | 11.9 | 11.8 | – |
| crc32::update 4 KiB | libdeflate (C) | 66.55 ±1.4% | 67.66 ±0.9% | 66.85 ±1.2% | 238.46 ±1.3% | – | 3.58 | 3.63 | 3.62 | – |
| crc32::update 4 KiB | crc32fast (Rust) | 54.63 ±0.7% | 55.89 ±0.5% | 54.39 ±0.9% | 65.95 ±0.6% | 68.90 ±5.1% | 1.21 | 1.22 | 1.23 | 1.22 |
| crc32::update 4 KiB | zlib-rs (Rust) | 54.91 ±4.1% | 56.34 ±1.0% | 54.35 ±0.6% | 203.05 ±1.6% | 208.51 ±1.5% | 3.7 | 3.67 | 3.72 | 3.71 |
| Map get, hit | unordered_map (C++) | 5.84 ±0.5% | 6.20 ±0.5% | 5.93 ±1.2% | 13.83 ±4.4% | – | 2.37 | 2.38 | 2.25 | – |
| Map get, hit | flat_hash_map (C++) | 5.94 ±0.9% | 6.37 ±0.7% | 6.00 ±1.3% | 9.85 ±3.7% | – | 1.66 | 1.56 | 1.7 | – |
| Map get, hit | HashMap SipHash (Rust) | 5.91 ±1.4% | 6.29 ±1.9% | 6.04 ±1.6% | 13.93 ±3.2% | 14.79 ±1.6% | 2.36 | 2.31 | 2.4 | 2.38 |
| Map get, hit | HashMap foldhash (Rust) | 5.89 ±2.1% | 6.19 ±0.5% | 5.94 ±1.7% | 5.22 ±0.9% | 5.52 ±2.0% | 0.885 | 0.876 | 0.902 | 0.905 |
| Map get, miss | unordered_map (C++) | 3.90 ±0.9% | 4.22 ±0.7% | 3.91 ±1.1% | 16.61 ±6.0% | – | 4.25 | 4.11 | 3.85 | – |
| Map get, miss | flat_hash_map (C++) | 3.98 ±1.5% | 4.31 ±0.7% | 3.99 ±0.9% | 6.50 ±1.7% | – | 1.64 | 1.56 | 1.67 | – |
| Map get, miss | HashMap SipHash (Rust) | 3.93 ±1.2% | 4.24 ±0.7% | 3.92 ±1.3% | 10.94 ±3.0% | 12.59 ±4.5% | 2.78 | 2.65 | 3.9 | 3.13 |
| Map get, miss | HashMap foldhash (Rust) | 3.93 ±1.2% | 4.20 ±0.4% | 3.91 ±0.8% | 2.72 ±0.3% | 2.90 ±2.6% | 0.693 | 0.666 | 0.717 | 0.72 |
| Map put 10000 u64 | unordered_map (C++) | 111219.67 ±0.6% | 112684.66 ±1.5% | 115100.55 ±1.1% | 362538.19 ±0.8% | – | 3.26 | 3.27 | 3.19 | – |
| Map put 10000 u64 | flat_hash_map (C++) | 111106.51 ±0.8% | 113042.62 ±0.9% | 117503.90 ±1.6% | 288049.61 ±1.0% | – | 2.59 | 2.57 | 2.49 | – |
| Map put 10000 u64 | HashMap SipHash (Rust) | 111340.18 ±1.0% | 113116.06 ±0.9% | 119710.67 ±2.2% | 208906.31 ±1.4% | 211528.44 ±2.6% | 1.88 | 1.85 | 1.79 | 1.82 |
| Map put 10000 u64 | HashMap foldhash (Rust) | 110447.26 ±0.3% | 111565.76 ±0.3% | 113149.15 ±0.6% | 99682.45 ±0.4% | 95083.00 ±2.6% | 0.903 | 0.881 | 0.884 | 0.853 |
| sort::sort 100000 ints | qsort (C) | 844802.19 ±2.5% | 849006.81 ±1.4% | 866850.19 ±2.4% | 6372057.00 ±0.9% | – | 7.54 | 7.59 | 7.38 | – |
| sort::sort 100000 ints | std::sort (C++) | 860666.19 ±1.3% | 862474.94 ±6.6% | 859817.38 ±3.6% | 3298749.50 ±1.6% | – | 3.83 | 3.82 | 3.88 | – |
| sort::sort 100000 ints | sort_unstable (Rust) | 845528.38 ±0.6% | 852901.31 ±0.8% | 862063.75 ±2.3% | 825616.12 ±0.7% | 808080.12 ±1.6% | 0.976 | 0.969 | 0.98 | 0.974 |
| validate 64 KiB ASCII | simdutf (C++) | 1561.64 ±1.1% | 1566.75 ±7.0% | 3102.63 ±0.7% | 547.61 ±0.4% | – | 0.351 | 0.352 | 0.181 | – |
| validate 64 KiB ASCII | str::from_utf8 (Rust) | 1558.08 ±1.1% | 1579.76 ±3.5% | 3173.17 ±1.7% | 1565.57 ±1.1% | 1545.08 ±1.1% | 1 | 0.994 | 0.252 | 0.994 |
| validate 64 KiB Cyrillic | simdutf (C++) | 28739.51 ±4.7% | 37751.83 ±1.4% | 32460.79 ±2.4% | 3600.24 ±2.5% | – | 0.125 | 0.0953 | 0.114 | – |
| validate 64 KiB Cyrillic | str::from_utf8 (Rust) | 30182.13 ±3.2% | 37703.63 ±3.1% | 31493.63 ±2.4% | 24821.16 ±1.3% | 24680.58 ±0.9% | 0.822 | 0.658 | 0.801 | 0.994 |
| count 64 KiB Cyrillic | simdutf (C++) | 730.97 ±0.5% | 779.23 ±2.8% | 797.77 ±3.8% | 406.80 ±1.3% | – | 0.557 | 0.516 | 0.52 | – |
| count 64 KiB Cyrillic | chars().count() (Rust) | 760.41 ±1.4% | 789.46 ±1.8% | 818.86 ±1.6% | 1824.96 ±6.0% | 1642.08 ±7.3% | 2.4 | 2.05 | 2.2 | 2.02 |
| find "the zebra" 64 KiB | memmem (C) | 5847.17 ±1.2% | 5605.16 ±1.7% | 5112.21 ±1.1% | 5797.82 ±1.3% | – | 0.992 | 0.995 | 1.12 | – |
| find "the zebra" 64 KiB | string_view::find (C++) | 5915.64 ±2.2% | 5684.08 ±2.9% | 5241.73 ±2.9% | 58185.66 ±1.0% | – | 9.84 | 10.4 | 12.3 | – |
| find "the zebra" 64 KiB | memchr::memmem (Rust) | 5886.63 ±0.8% | 5687.71 ±2.0% | 5157.68 ±1.8% | 813.06 ±0.3% | 1077.67 ±0.9% | 0.138 | 0.139 | 0.153 | 0.197 |
| find "the zebra" 64 KiB | str::find (Rust) | 5815.46 ±0.3% | 5623.87 ±0.6% | 5066.36 ±0.5% | 23524.72 ±0.8% | 23457.80 ±1.7% | 4.05 | 4.09 | 4.71 | 4.35 |
| find "zebra" 64 KiB | memmem (C) | 399.06 ±3.3% | 384.83 ±0.4% | 393.89 ±0.4% | 6636.17 ±1.2% | – | 16.6 | 16.7 | 16.9 | – |
| find "zebra" 64 KiB | string_view::find (C++) | 396.59 ±1.1% | 390.74 ±1.7% | 403.84 ±2.8% | 399.13 ±1.6% | – | 1.01 | 0.994 | 1.01 | – |
| find "zebra" 64 KiB | memchr::memmem (Rust) | 396.31 ±1.4% | 388.05 ±1.1% | 396.85 ±1.4% | 826.59 ±2.3% | 1083.00 ±1.7% | 2.09 | 2.06 | 2 | 2.75 |
| find "zebra" 64 KiB | str::find (Rust) | 392.67 ±1.1% | 385.04 ±0.3% | 393.52 ±1.8% | 6404.31 ±0.9% | 6392.26 ±1.9% | 16.3 | 16.2 | 21 | 16.4 |

x86-64-v3

| Work | Contender | std | std -O3 | std clang 22 | Contender | Rust LLVM 20 | Ratio | Ratio -O3 | Ratio clang 22 | Ratio Rust LLVM 20 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| format_int | snprintf %lld (C) | 5.52 ±0.7% | 5.47 ±0.8% | 5.13 ±0.6% | 25.01 ±0.7% | – | 4.53 | 4.55 | 4.62 | – |
| format_int | to_chars (C++) | 5.48 ±2.2% | 5.41 ±1.1% | 5.16 ±1.9% | 5.93 ±1.3% | – | 1.08 | 1.08 | 1.1 | – |
| format_int | itoa (Rust) | 5.28 ±0.5% | 5.41 ±0.4% | 5.22 ±1.2% | 4.40 ±1.3% | 4.78 ±1.6% | 0.833 | 0.833 | 0.849 | 0.859 |
| format_int | Display (Rust) | 5.32 ±1.0% | 5.50 ±2.3% | 5.15 ±0.7% | 13.91 ±1.5% | 13.44 ±1.5% | 2.61 | 2.68 | 2.97 | 2.45 |
| format_double | snprintf %.17g (C) | 15.63 ±1.3% | 16.22 ±1.1% | 15.81 ±0.7% | 287.07 ±1.1% | – | 18.4 | 18.1 | 18 | – |
| format_double | to_chars (C++) | 15.67 ±0.6% | 16.55 ±1.4% | 15.95 ±1.2% | 24.38 ±1.8% | – | 1.56 | 1.52 | 1.53 | – |
| format_double | zmij (Rust) | 15.90 ±1.7% | 16.16 ±1.7% | 15.86 ±1.6% | 12.63 ±0.8% | 12.96 ±1.0% | 0.795 | 0.819 | 0.814 | 0.795 |
| format_double | Debug (Rust) | 15.71 ±2.0% | 16.24 ±2.3% | 15.90 ±1.4% | 63.17 ±1.2% | 64.02 ±2.4% | 4.02 | 3.96 | 3.93 | 3.95 |
| parse_int | strtoll (C) | 9.69 ±0.6% | 9.80 ±1.0% | 9.86 ±1.4% | 11.31 ±0.7% | – | 1.17 | 1.17 | 1.16 | – |
| parse_int | from_chars (C++) | 9.91 ±1.5% | 9.96 ±1.6% | 9.78 ±2.1% | 7.87 ±1.2% | – | 0.794 | 0.811 | 0.8 | – |
| parse_int | str::parse (Rust) | 9.81 ±1.4% | 9.84 ±1.0% | 9.80 ±1.1% | 6.40 ±1.0% | 6.31 ±1.2% | 0.652 | 0.664 | 0.656 | 0.641 |
| parse_double | strtod (C) | 14.06 ±1.3% | 14.37 ±1.7% | 14.25 ±1.4% | 84.83 ±2.2% | – | 6.03 | 6 | 6 | – |
| parse_double | from_chars (C++) | 14.44 ±2.1% | 14.74 ±1.3% | 13.97 ±0.6% | 13.68 ±0.8% | – | 0.947 | 0.953 | 0.971 | – |
| parse_double | str::parse (Rust) | 14.29 ±1.8% | 14.35 ±1.4% | 14.24 ±1.2% | 14.06 ±1.7% | 14.29 ±0.9% | 0.984 | 0.994 | 1 | 0.975 |
| rapidhash 16 bytes | rapidhash.h (C) | 1.89 ±0.5% | 1.91 ±0.9% | 1.89 ±0.9% | 0.90 ±0.9% | – | 0.477 | 0.478 | 0.476 | – |
| rapidhash 16 bytes | std::hash (C++) | 1.92 ±0.8% | 1.96 ±2.2% | 1.91 ±0.9% | 2.47 ±0.9% | – | 1.29 | 1.09 | 1.19 | – |
| rapidhash 16 bytes | foldhash (Rust) | 1.89 ±1.1% | 1.92 ±0.8% | 1.92 ±0.9% | 0.76 ±0.4% | 0.64 ±1.0% | 0.399 | 0.346 | 0.343 | 0.347 |
| rapidhash 4 KiB | rapidhash.h (C) | 110.75 ±2.5% | 112.40 ±1.4% | 110.08 ±2.1% | 101.52 ±0.9% | – | 0.917 | 0.972 | 0.933 | – |
| rapidhash 4 KiB | std::hash (C++) | 112.37 ±1.4% | 112.42 ±2.7% | 110.50 ±1.0% | 389.58 ±2.2% | – | 3.47 | 3.45 | 3.49 | – |
| rapidhash 4 KiB | foldhash (Rust) | 110.19 ±0.6% | 111.50 ±2.0% | 110.88 ±2.8% | 111.54 ±1.3% | 109.48 ±2.4% | 1.01 | 1.01 | 1.01 | 0.994 |
| siphash13 16 bytes | DefaultHasher (Rust) | 5.76 ±3.1% | 5.77 ±1.9% | 5.82 ±0.8% | 6.94 ±0.7% | 6.86 ±2.0% | 1.21 | 1.28 | 1.19 | 1.22 |
| crc32::update 4 KiB | zlib crc32 (C) | 62.21 ±1.9% | 62.84 ±2.3% | 62.80 ±3.4% | 740.89 ±1.5% | – | 11.9 | 12 | 11.9 | – |
| crc32::update 4 KiB | libdeflate (C) | 66.86 ±0.9% | 67.37 ±1.8% | 67.54 ±0.9% | 245.16 ±0.8% | – | 3.67 | 3.67 | 3.65 | – |
| crc32::update 4 KiB | crc32fast (Rust) | 55.13 ±2.1% | 55.40 ±0.9% | 55.87 ±1.5% | 67.03 ±1.4% | 67.00 ±0.9% | 1.22 | 1.22 | 1.2 | 1.21 |
| crc32::update 4 KiB | zlib-rs (Rust) | 54.94 ±0.6% | 54.90 ±4.0% | 55.92 ±1.3% | 202.69 ±0.5% | 201.45 ±1.7% | 3.69 | 3.7 | 3.64 | 3.7 |
| Map get, hit | unordered_map (C++) | 5.99 ±2.9% | 5.92 ±2.8% | 5.92 ±2.6% | 14.34 ±5.3% | – | 2.39 | 2.32 | 2.53 | – |
| Map get, hit | flat_hash_map (C++) | 6.09 ±1.2% | 6.02 ±0.9% | 6.08 ±2.0% | 10.38 ±3.8% | – | 1.7 | 1.67 | 1.76 | – |
| Map get, hit | HashMap SipHash (Rust) | 6.08 ±1.9% | 6.01 ±10.3% | 5.91 ±0.8% | 14.72 ±2.5% | 15.94 ±3.6% | 2.42 | 2.59 | 2.47 | 2.65 |
| Map get, hit | HashMap foldhash (Rust) | 5.98 ±2.1% | 7.01 ±10.5% | 5.86 ±0.7% | 5.35 ±1.9% | 5.32 ±1.0% | 0.894 | 0.811 | 0.911 | 0.895 |
| Map get, miss | unordered_map (C++) | 3.91 ±1.6% | 4.08 ±0.8% | 3.89 ±1.8% | 15.11 ±5.4% | – | 3.86 | 4.01 | 3.73 | – |
| Map get, miss | flat_hash_map (C++) | 4.00 ±2.7% | 4.12 ±0.5% | 3.94 ±1.0% | 6.81 ±2.9% | – | 1.7 | 1.58 | 1.7 | – |
| Map get, miss | HashMap SipHash (Rust) | 3.94 ±1.2% | 4.07 ±0.5% | 3.93 ±3.3% | 13.31 ±2.8% | 16.27 ±1.6% | 3.38 | 3.69 | 3.67 | 4.19 |
| Map get, miss | HashMap foldhash (Rust) | 3.87 ±0.8% | 4.07 ±1.5% | 3.89 ±1.2% | 2.64 ±1.8% | 2.76 ±1.6% | 0.683 | 0.64 | 0.688 | 0.714 |
| Map put 10000 u64 | unordered_map (C++) | 110578.17 ±0.5% | 109790.11 ±0.9% | 111182.20 ±2.8% | 370721.31 ±2.5% | – | 3.35 | 3.35 | 3.3 | – |
| Map put 10000 u64 | flat_hash_map (C++) | 111806.32 ±1.7% | 110671.17 ±1.6% | 112292.59 ±2.7% | 291964.80 ±1.2% | – | 2.61 | 2.6 | 2.64 | – |
| Map put 10000 u64 | HashMap SipHash (Rust) | 110932.70 ±1.6% | 109355.81 ±2.3% | 111751.12 ±2.8% | 392572.59 ±2.2% | 243942.73 ±2.1% | 3.54 | 2.21 | 2.15 | 2.2 |
| Map put 10000 u64 | HashMap foldhash (Rust) | 109157.72 ±1.9% | 109781.60 ±1.7% | 110103.35 ±0.9% | 98012.79 ±1.2% | 95260.98 ±0.9% | 0.898 | 0.914 | 0.905 | 0.888 |
| sort::sort 100000 ints | qsort (C) | 848082.31 ±0.7% | 836747.00 ±0.8% | 852050.88 ±2.7% | 6443362.00 ±0.5% | – | 7.6 | 7.64 | 7.71 | – |
| sort::sort 100000 ints | std::sort (C++) | 861851.00 ±1.2% | 856889.06 ±1.5% | 873554.12 ±2.4% | 3312604.75 ±1.2% | – | 3.84 | 3.81 | 3.78 | – |
| sort::sort 100000 ints | sort_unstable (Rust) | 854867.38 ±1.6% | 847456.06 ±1.2% | 853704.69 ±0.7% | 830191.19 ±1.4% | 824028.38 ±1.1% | 0.971 | 0.98 | 0.982 | 0.968 |
| validate 64 KiB ASCII | simdutf (C++) | 676.45 ±1.1% | 679.98 ±1.3% | 675.75 ±2.0% | 569.42 ±5.7% | – | 0.842 | 0.824 | 0.821 | – |
| validate 64 KiB ASCII | str::from_utf8 (Rust) | 680.41 ±1.1% | 695.14 ±2.7% | 678.70 ±0.8% | 811.23 ±2.6% | 1583.64 ±2.4% | 1.19 | 1.15 | 1.19 | 2.34 |
| validate 64 KiB Cyrillic | simdutf (C++) | 3190.13 ±7.9% | 3159.74 ±5.5% | 3172.58 ±0.9% | 3925.12 ±5.1% | – | 1.23 | 1.23 | 1.23 | – |
| validate 64 KiB Cyrillic | str::from_utf8 (Rust) | 2997.95 ±2.5% | 3018.70 ±0.9% | 2981.50 ±1.8% | 25880.04 ±2.0% | 26070.90 ±3.2% | 8.63 | 8.61 | 8.73 | 8.74 |
| count 64 KiB Cyrillic | simdutf (C++) | 735.26 ±3.0% | 793.32 ±1.6% | 828.92 ±2.4% | 412.99 ±3.7% | – | 0.562 | 0.517 | 0.496 | – |
| count 64 KiB Cyrillic | chars().count() (Rust) | 768.58 ±1.7% | 810.47 ±1.7% | 841.97 ±2.2% | 1870.17 ±1.5% | 1642.34 ±7.4% | 2.43 | 2.08 | 2.18 | 2.18 |
| find "the zebra" 64 KiB | memmem (C) | 5585.91 ±1.3% | 5825.15 ±1.1% | 5114.61 ±2.7% | 5869.19 ±1.8% | – | 1.05 | 0.985 | 1.13 | – |
| find "the zebra" 64 KiB | string_view::find (C++) | 5623.82 ±1.6% | 5895.09 ±0.7% | 5201.14 ±3.3% | 62781.70 ±2.5% | – | 11.2 | 10.4 | 11.8 | – |
| find "the zebra" 64 KiB | memchr::memmem (Rust) | 5675.11 ±2.2% | 5878.88 ±1.9% | 5172.46 ±0.9% | 802.15 ±0.6% | 848.94 ±1.0% | 0.141 | 0.131 | 0.15 | 0.162 |
| find "the zebra" 64 KiB | str::find (Rust) | 5521.20 ±1.1% | 5809.20 ±0.8% | 5053.36 ±2.6% | 23589.83 ±1.2% | 23736.39 ±1.2% | 4.27 | 4.05 | 4.56 | 4.62 |
| find "zebra" 64 KiB | memmem (C) | 394.67 ±2.4% | 395.30 ±1.3% | 381.53 ±1.7% | 6679.10 ±2.2% | – | 16.9 | 16.6 | 16.7 | – |
| find "zebra" 64 KiB | string_view::find (C++) | 401.72 ±2.3% | 398.53 ±0.8% | 391.51 ±4.1% | 400.62 ±3.0% | – | 0.997 | 0.997 | 1.03 | – |
| find "zebra" 64 KiB | memchr::memmem (Rust) | 385.83 ±2.2% | 400.08 ±3.2% | 386.12 ±1.4% | 782.95 ±1.3% | 848.27 ±1.5% | 2.03 | 1.94 | 1.93 | 2.12 |
| find "zebra" 64 KiB | str::find (Rust) | 381.53 ±1.0% | 401.46 ±2.0% | 382.57 ±1.5% | 6190.57 ±1.0% | 6447.83 ±1.0% | 16.2 | 15.9 | 16.2 | 16.3 |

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

The reference `rapidhash.h` declares its functions always inlined, so its loop holds the whole hash with no call, while
std's `hash::rapidhash` is an ordinary function that its loop calls each time: the 16-byte row measures that call too.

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
time in that run, which shows how far one archive moves between runs.

std on clang 22 against clang 20, the `std` and `std clang 22` columns:

- Hashing, CRC-32, map hits and misses and sorting agree within 3% in both flag sets, finding "zebra" within 4%, and
  parsing doubles within 5%. At `-O3` sorting agrees within 2%.
- Formatting agrees within 2% at default flags. With the `x86-64-v3` flags clang 22 formats integers 1 to 7% faster, on
  all four rows (5.13 ns against 5.52 beside `snprintf`), and doubles within 2%.
- `parse_int` takes 5 to 6% longer on clang 22 at default flags, on all three of its rows (11.05 ns against 10.52
  beside `strtoll`), and agrees within 2% with the `x86-64-v3` flags.
- Map puts take 2 to 8% longer on clang 22 at default flags, on all four rows (115,100.55 ns against 111,219.67 beside
  `unordered_map`), and agree within 1% with the `x86-64-v3` flags.
- Finding "the zebra" takes 11 to 13% less on clang 22 at default flags and 8 to 9% less with `x86-64-v3`, on all four
  of its rows: 5,112.21 ns against 5,847.17 beside `memmem` at default flags, 5,114.61 against 5,585.91 with
  `x86-64-v3`. At `-O3` it takes 3 to 4% less at default flags (5,605.16) and 4 to 5% more with `x86-64-v3` (5,825.15).
- Counting code points takes 8 to 9% longer on clang 22 at default flags and 10 to 13% longer with `x86-64-v3`, on both
  rows (797.77 ns against 730.97 beside simdutf at default flags), but the `-O3` run lies between the two (779.23), so
  one run per build cannot tell the compiler from code layout here.
- At `-O3` every map lookup row takes 5 to 8% longer at default flags; with `x86-64-v3` the misses take 3 to 5% longer,
  and the hits agree within 2% but for one row whose spread is ±10.5%.
- UTF-8 validation at default flags, std's portable code, shows code layout rather than a compiler. On the ASCII text
  the `-O2` run took 1,561.64 ns and the `-O3` run 1,566.75, while the clang 22 run took 3,102.63 and the
  `Rust LLVM 20` run about 1,554 (1,545.08 ÷ 0.994): the same code, a different build. On the Cyrillic text clang 20
  took 28,739.51 ns, `-O3` 37,751.83 and clang 22 32,460.79, which one run per build cannot tell apart from layout.
  With the `x86-64-v3` flags, where the SSSE3 and AVX2 code runs, the three agree within 3% on both texts.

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

- On unchanged source, `memchr::memmem` is slower on LLVM 20 in both sets: 1,077.67 ns against 813.06 for "the zebra"
  at default flags, where the 1.97.1 archive took 791 and 789 in the `-O3` and clang 22 runs, and 848.94 against
  802.15 with `x86-64-v3` (770 and 776 in those runs). "zebra" shows the same, 1,083.00 against 826.59 at default flags
  and 848.27 against 782.95 with `x86-64-v3`.
- `str::parse` of an `i64`, unchanged, is 1 to 6% faster on LLVM 20 in both sets (6.27 ns against 6.44 to 6.66 for the
  1.97.1 archive in the three runs at default flags, 6.31 against 6.40 to 6.53 with `x86-64-v3`). `itoa` is 6 to 9%
  slower on LLVM 20 with `x86-64-v3` (4.78 ns against 4.40 to 4.51) and agrees within 4% at default flags.
- `zmij`, `crc32fast`, `zlib-rs`, `DefaultHasher`, foldhash over 4 KiB, `str::parse` of an `f64`, `str::find` of
  "the zebra" and `str::from_utf8` of the Cyrillic text agree within 5%.
- Of the rows whose source changed, `Display` is faster on 1.89 in both sets (13.35 ns against 14.04 to 14.39 at
  default flags, 13.44 against 13.91 to 15.30 with `x86-64-v3`), `HashMap` with foldhash puts 3 to 5% faster on 1.89
  (95,083.00 ns against 98,289 to 100,024 at default flags, 95,260.98 against 98,013 to 100,340 with `x86-64-v3`) and
  misses 3 to 7% slower (2.90 ns against 2.72 to 2.80 at default flags, 2.76 against 2.60 to 2.68 with `x86-64-v3`),
  and `sort_unstable` is 1 to 4% faster on 1.89 (808,080.12 ns against 825,616 to 844,822 at default flags, 824,028.38
  against 830,191 to 838,338 with `x86-64-v3`); `Debug` and the `HashMap` hits with foldhash agree within 2% of the
  range the 1.97.1 archive covers in its three runs. Those differences belong to the library and the compiler
  together.
- Five rows move as much between runs of the same archive as between the toolchains, so they say nothing about LLVM.
  foldhash over 16 bytes took 0.66 ns in the `-O2` and `-O3` runs at default flags and 0.76 in the clang 22 run, where
  LLVM 20 took 0.77, and with `x86-64-v3` 0.76 in the `-O2` run and 0.66 in the other two, where LLVM 20 took 0.64.
  `str::find` of "zebra" took 6,404.31 ns in the `-O2` run at default flags, about 6,240 and 8,260 in the other two,
  where LLVM 20 took 6,392.26. `str::from_utf8` of the ASCII text took 1,565.57 ns in the `-O2` run at default flags,
  about 1,570 in the `-O3` run and 800 in the clang 22 run, against 1,545.08 on LLVM 20, and with `x86-64-v3` about
  800 to 811 in the three runs against 1,583.64 on LLVM 20. `chars().count()` took about 1,620 to 1,825 ns in the three
  runs at default flags and 1,686 to 1,870 with `x86-64-v3`, against 1,642.08 and 1,642.34 on LLVM 20. `HashMap` with
  SipHash missed in 10.94 to 15.29 ns in the three runs at default flags against 12.59 on LLVM 20, and with
  `x86-64-v3` put 10,000 keys in 392,572.59 ns in the `-O2` run and about 241,700 and 240,300 in the other two, where
  LLVM 20 took 243,942.73.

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
