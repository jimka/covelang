# How std compares

`make bench-compare` measures the standard library against the C library, C++ and Rust doing the same work: sorting
100,000 ints, map lookups and inserts, formatting and parsing numbers, hashing, CRC-32, UTF-8 validation and counting,
and substring search. Each comparison sets one std function against one contender, timed by the same clock on the
same inputs, and the table gives both times and their ratio. The figures below are one run of it, pasted whole.

## Results

- Measured 2026-12-06 at commit a3ed49df on AMD Ryzen 9 7900 12-Core Processor, Linux 6.18.58.1-microsoft-standard-WSL2.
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
| format_int | snprintf %lld (C) | 5.45 ±1.2% | 5.42 ±1.8% | 5.42 ±0.7% | 24.81 ±2.8% | – | 4.55 | 4.55 | 4.55 | – |
| format_int | to_chars (C++) | 5.44 ±0.9% | 5.41 ±2.1% | 5.39 ±0.3% | 5.94 ±1.1% | – | 1.09 | 1.1 | 1.12 | – |
| format_int | itoa (Rust) | 5.41 ±1.0% | 5.48 ±2.0% | 5.43 ±1.1% | 4.29 ±1.6% | 4.38 ±1.0% | 0.793 | 0.812 | 0.817 | 0.818 |
| format_int | Display (Rust) | 5.42 ±2.6% | 5.48 ±1.2% | 5.41 ±0.5% | 14.26 ±2.2% | 13.20 ±1.4% | 2.63 | 2.61 | 2.64 | 2.46 |
| format_double | snprintf %.17g (C) | 15.54 ±1.7% | 15.39 ±1.0% | 15.73 ±0.6% | 299.79 ±2.0% | – | 19.3 | 19.1 | 18.5 | – |
| format_double | to_chars (C++) | 15.51 ±0.4% | 15.50 ±1.1% | 15.66 ±0.6% | 25.07 ±0.7% | – | 1.62 | 1.62 | 1.58 | – |
| format_double | zmij (Rust) | 15.55 ±1.7% | 15.33 ±1.4% | 15.75 ±1.2% | 13.88 ±1.0% | 13.76 ±1.7% | 0.893 | 0.898 | 0.866 | 0.902 |
| format_double | Debug (Rust) | 15.49 ±1.6% | 15.21 ±1.0% | 15.74 ±1.3% | 63.89 ±2.4% | 62.85 ±1.2% | 4.13 | 4.17 | 4.05 | 4.08 |
| parse_int | strtoll (C) | 10.49 ±0.6% | 10.60 ±2.7% | 11.00 ±0.5% | 11.54 ±0.7% | – | 1.1 | 1.08 | 1.12 | – |
| parse_int | from_chars (C++) | 10.46 ±0.7% | 10.52 ±1.3% | 10.96 ±1.2% | 7.88 ±1.5% | – | 0.754 | 0.759 | 0.712 | – |
| parse_int | str::parse (Rust) | 10.56 ±0.8% | 10.47 ±2.1% | 10.97 ±0.2% | 6.53 ±1.5% | 6.24 ±1.2% | 0.618 | 0.621 | 0.586 | 0.603 |
| parse_double | strtod (C) | 14.82 ±2.1% | 14.39 ±1.2% | 14.12 ±1.7% | 86.30 ±1.5% | – | 5.82 | 5.95 | 6.1 | – |
| parse_double | from_chars (C++) | 14.65 ±1.4% | 14.70 ±1.7% | 14.27 ±2.5% | 13.94 ±1.5% | – | 0.951 | 0.945 | 0.979 | – |
| parse_double | str::parse (Rust) | 14.57 ±1.1% | 14.66 ±1.5% | 14.41 ±3.6% | 14.29 ±2.1% | 14.35 ±1.8% | 0.981 | 0.959 | 1.02 | 0.994 |
| rapidhash 16 bytes | rapidhash.h (C) | 1.91 ±1.6% | 1.89 ±1.3% | 1.91 ±1.7% | 0.97 ±2.5% | – | 0.506 | 0.506 | 0.497 | – |
| rapidhash 16 bytes | std::hash (C++) | 1.92 ±1.8% | 1.96 ±1.6% | 1.92 ±0.8% | 2.29 ±1.0% | – | 1.19 | 1.26 | 1.19 | – |
| rapidhash 16 bytes | foldhash (Rust) | 1.90 ±0.8% | 1.90 ±1.4% | 1.90 ±0.7% | 0.84 ±1.4% | 0.66 ±1.4% | 0.439 | 0.345 | 0.346 | 0.348 |
| rapidhash 4 KiB | rapidhash.h (C) | 100.13 ±0.5% | 103.69 ±3.2% | 100.35 ±2.0% | 104.78 ±1.8% | – | 1.05 | 1.02 | 1.04 | – |
| rapidhash 4 KiB | std::hash (C++) | 102.13 ±1.4% | 102.37 ±2.3% | 100.97 ±1.0% | 386.30 ±1.2% | – | 3.78 | 3.78 | 3.79 | – |
| rapidhash 4 KiB | foldhash (Rust) | 99.87 ±1.3% | 101.07 ±1.6% | 99.66 ±0.9% | 105.89 ±0.8% | 105.63 ±1.6% | 1.06 | 1.05 | 1.06 | 1.05 |
| siphash13 16 bytes | DefaultHasher (Rust) | 5.83 ±1.9% | 5.83 ±1.6% | 5.78 ±1.3% | 6.56 ±0.8% | 6.61 ±2.0% | 1.12 | 1.15 | 1.14 | 1.13 |
| crc32::update 4 KiB | zlib crc32 (C) | 62.94 ±6.6% | 62.87 ±5.8% | 64.06 ±3.9% | 742.73 ±1.9% | – | 11.8 | 11.9 | 11.6 | – |
| crc32::update 4 KiB | libdeflate (C) | 68.85 ±1.4% | 68.03 ±0.8% | 67.54 ±0.6% | 243.47 ±0.7% | – | 3.54 | 3.6 | 3.6 | – |
| crc32::update 4 KiB | crc32fast (Rust) | 56.31 ±0.3% | 55.83 ±0.6% | 56.20 ±1.2% | 67.68 ±0.9% | 67.87 ±0.7% | 1.2 | 1.23 | 1.2 | 1.22 |
| crc32::update 4 KiB | zlib-rs (Rust) | 56.04 ±0.8% | 55.91 ±3.6% | 56.40 ±1.3% | 203.71 ±0.7% | 204.32 ±0.8% | 3.63 | 3.67 | 3.65 | 3.66 |
| Map get, hit | unordered_map (C++) | 6.01 ±2.1% | 6.24 ±2.5% | 6.00 ±0.8% | 14.08 ±6.6% | – | 2.34 | 2.25 | 2.49 | – |
| Map get, hit | flat_hash_map (C++) | 6.14 ±1.7% | 6.33 ±2.2% | 6.10 ±1.3% | 10.09 ±2.8% | – | 1.64 | 1.68 | 1.69 | – |
| Map get, hit | HashMap SipHash (Rust) | 6.05 ±1.6% | 6.18 ±0.7% | 6.09 ±3.7% | 14.08 ±2.2% | 14.48 ±3.0% | 2.33 | 2.45 | 2.46 | 2.42 |
| Map get, hit | HashMap foldhash (Rust) | 5.98 ±1.7% | 6.17 ±2.5% | 5.99 ±6.8% | 5.35 ±1.3% | 5.44 ±1.1% | 0.894 | 0.861 | 0.9 | 0.914 |
| Map get, miss | unordered_map (C++) | 4.01 ±0.8% | 4.22 ±1.2% | 3.92 ±1.3% | 15.06 ±6.1% | – | 3.75 | 3.72 | 3.68 | – |
| Map get, miss | flat_hash_map (C++) | 4.04 ±1.1% | 4.27 ±1.3% | 4.00 ±1.8% | 6.62 ±2.2% | – | 1.64 | 1.58 | 1.74 | – |
| Map get, miss | HashMap SipHash (Rust) | 3.95 ±1.4% | 4.23 ±1.2% | 3.95 ±1.4% | 14.92 ±4.0% | 13.87 ±1.4% | 3.78 | 3.2 | 3.35 | 3.49 |
| Map get, miss | HashMap foldhash (Rust) | 3.96 ±0.9% | 4.18 ±1.9% | 3.94 ±0.7% | 2.73 ±1.3% | 2.84 ±0.8% | 0.689 | 0.656 | 0.697 | 0.721 |
| Map put 10000 u64 | unordered_map (C++) | 110235.06 ±0.5% | 110280.17 ±4.0% | 110813.92 ±1.5% | 365087.41 ±3.0% | – | 3.31 | 3.33 | 3.4 | – |
| Map put 10000 u64 | flat_hash_map (C++) | 110969.62 ±3.4% | 113815.52 ±2.1% | 112491.55 ±2.4% | 290891.25 ±1.2% | – | 2.62 | 2.64 | 2.55 | – |
| Map put 10000 u64 | HashMap SipHash (Rust) | 110426.27 ±1.6% | 112483.66 ±2.7% | 113107.92 ±3.0% | 209001.47 ±1.4% | 209799.09 ±1.2% | 1.89 | 1.84 | 1.86 | 1.93 |
| Map put 10000 u64 | HashMap foldhash (Rust) | 109506.83 ±1.5% | 109077.98 ±0.5% | 111479.55 ±2.2% | 96974.05 ±0.3% | 96893.60 ±0.6% | 0.886 | 0.898 | 0.877 | 0.891 |
| sort::sort 100000 ints | qsort (C) | 1179405.56 ±2.4% | 1258413.75 ±1.1% | 1240478.75 ±0.6% | 6392301.50 ±0.8% | – | 5.42 | 5.1 | 5.22 | – |
| sort::sort 100000 ints | std::sort (C++) | 1195884.88 ±1.3% | 1266830.50 ±2.4% | 1253313.50 ±1.0% | 3289095.25 ±1.0% | – | 2.75 | 2.62 | 2.6 | – |
| sort::sort 100000 ints | sort_unstable (Rust) | 1166844.56 ±0.9% | 1243581.56 ±1.2% | 1241879.12 ±0.9% | 818717.88 ±1.5% | 837525.88 ±1.0% | 0.702 | 0.658 | 0.654 | 0.67 |
| validate 64 KiB ASCII | simdutf (C++) | 3085.50 ±1.0% | 1546.78 ±0.8% | 1558.89 ±1.5% | 553.06 ±0.6% | – | 0.179 | 0.357 | 0.361 | – |
| validate 64 KiB ASCII | str::from_utf8 (Rust) | 3119.53 ±1.7% | 1556.35 ±1.2% | 1562.35 ±0.6% | 801.40 ±1.1% | 796.31 ±1.0% | 0.257 | 0.51 | 0.514 | 0.508 |
| validate 64 KiB Cyrillic | simdutf (C++) | 31852.25 ±2.4% | 28277.96 ±1.2% | 26778.41 ±1.8% | 3329.84 ±6.6% | – | 0.105 | 0.127 | 0.133 | – |
| validate 64 KiB Cyrillic | str::from_utf8 (Rust) | 31022.70 ±1.4% | 27730.93 ±0.6% | 26031.13 ±1.0% | 24664.94 ±1.0% | 24799.75 ±1.3% | 0.795 | 0.899 | 0.837 | 0.792 |
| count 64 KiB Cyrillic | simdutf (C++) | 804.77 ±2.8% | 795.91 ±1.5% | 789.04 ±0.6% | 410.41 ±2.1% | – | 0.51 | 0.51 | 0.515 | – |
| count 64 KiB Cyrillic | chars().count() (Rust) | 800.80 ±1.1% | 820.98 ±2.3% | 811.21 ±3.3% | 1594.87 ±0.8% | 1597.31 ±2.0% | 1.99 | 2.17 | 2.06 | 2.12 |
| find "the zebra" 64 KiB | memmem (C) | 5853.00 ±3.9% | 5449.17 ±1.1% | 5442.49 ±1.7% | 5833.46 ±4.1% | – | 0.997 | 1.05 | 1.06 | – |
| find "the zebra" 64 KiB | string_view::find (C++) | 5868.42 ±2.0% | 5493.70 ±1.2% | 5473.00 ±1.1% | 64016.61 ±1.0% | – | 10.9 | 10.5 | 11.1 | – |
| find "the zebra" 64 KiB | memchr::memmem (Rust) | 5790.67 ±0.8% | 5455.55 ±1.3% | 5452.98 ±0.9% | 780.37 ±1.6% | 1083.48 ±2.0% | 0.135 | 0.142 | 0.151 | 0.195 |
| find "the zebra" 64 KiB | str::find (Rust) | 5804.89 ±1.7% | 5385.49 ±1.3% | 5398.55 ±0.8% | 23401.33 ±1.6% | 23452.89 ±0.9% | 4.03 | 4.32 | 4.35 | 4.31 |
| find "zebra" 64 KiB | memmem (C) | 394.38 ±2.7% | 388.75 ±1.3% | 390.33 ±0.6% | 6578.70 ±3.0% | – | 16.7 | 16.9 | 16.7 | – |
| find "zebra" 64 KiB | string_view::find (C++) | 401.12 ±2.0% | 391.54 ±0.9% | 393.85 ±1.7% | 399.54 ±2.5% | – | 0.996 | 1.01 | 1 | – |
| find "zebra" 64 KiB | memchr::memmem (Rust) | 394.02 ±1.8% | 390.20 ±2.1% | 391.32 ±1.6% | 783.29 ±1.0% | 1065.64 ±0.8% | 1.99 | 1.97 | 2.07 | 2.71 |
| find "zebra" 64 KiB | str::find (Rust) | 393.55 ±1.7% | 388.28 ±0.6% | 389.05 ±0.4% | 8202.49 ±1.6% | 6362.65 ±0.5% | 20.8 | 16.2 | 17.6 | 16.3 |

x86-64-v3

| Work | Contender | std | std -O3 | std clang 22 | Contender | Rust LLVM 20 | Ratio | Ratio -O3 | Ratio clang 22 | Ratio Rust LLVM 20 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| format_int | snprintf %lld (C) | 5.54 ±1.6% | 5.40 ±0.3% | 5.33 ±2.0% | 25.07 ±2.1% | – | 4.52 | 4.52 | 4.61 | – |
| format_int | to_chars (C++) | 5.44 ±1.0% | 5.43 ±1.1% | 5.32 ±3.0% | 5.80 ±0.5% | – | 1.07 | 1.07 | 1.1 | – |
| format_int | itoa (Rust) | 5.40 ±0.5% | 5.44 ±0.9% | 5.30 ±1.3% | 4.47 ±1.1% | 4.64 ±0.8% | 0.828 | 0.824 | 0.843 | 0.851 |
| format_int | Display (Rust) | 5.38 ±0.6% | 5.45 ±1.7% | 5.27 ±1.9% | 14.08 ±0.7% | 13.38 ±1.3% | 2.62 | 2.63 | 2.68 | 2.46 |
| format_double | snprintf %.17g (C) | 15.93 ±1.1% | 16.10 ±1.3% | 16.47 ±0.8% | 289.03 ±1.0% | – | 18.1 | 18.5 | 17.6 | – |
| format_double | to_chars (C++) | 16.02 ±1.9% | 16.56 ±2.2% | 16.47 ±1.3% | 24.52 ±1.2% | – | 1.53 | 1.5 | 1.5 | – |
| format_double | zmij (Rust) | 15.93 ±0.9% | 16.00 ±0.9% | 16.62 ±1.3% | 12.54 ±0.8% | 12.84 ±0.2% | 0.787 | 0.837 | 0.761 | 0.8 |
| format_double | Debug (Rust) | 16.14 ±1.5% | 16.11 ±0.8% | 16.48 ±0.8% | 62.39 ±1.2% | 62.67 ±1.2% | 3.87 | 4.05 | 3.94 | 3.91 |
| parse_int | strtoll (C) | 9.76 ±1.8% | 9.72 ±1.6% | 9.92 ±1.5% | 11.30 ±1.2% | – | 1.16 | 1.17 | 1.15 | – |
| parse_int | from_chars (C++) | 9.78 ±3.6% | 9.81 ±0.9% | 9.88 ±2.2% | 7.91 ±5.5% | – | 0.809 | 0.811 | 0.808 | – |
| parse_int | str::parse (Rust) | 9.80 ±0.8% | 9.75 ±0.7% | 9.94 ±1.3% | 6.43 ±1.1% | 6.29 ±1.7% | 0.657 | 0.662 | 0.65 | 0.643 |
| parse_double | strtod (C) | 14.02 ±1.2% | 14.27 ±1.5% | 13.95 ±0.7% | 83.78 ±1.8% | – | 5.98 | 5.97 | 6.12 | – |
| parse_double | from_chars (C++) | 14.46 ±2.2% | 14.37 ±4.5% | 14.03 ±0.9% | 13.93 ±2.5% | – | 0.964 | 0.955 | 0.97 | – |
| parse_double | str::parse (Rust) | 14.01 ±1.5% | 14.24 ±0.7% | 14.24 ±1.9% | 14.18 ±2.2% | 13.76 ±2.4% | 1.01 | 0.991 | 1.01 | 0.96 |
| rapidhash 16 bytes | rapidhash.h (C) | 1.89 ±0.8% | 1.90 ±1.4% | 1.90 ±0.7% | 0.89 ±0.9% | – | 0.472 | 0.474 | 0.477 | – |
| rapidhash 16 bytes | std::hash (C++) | 1.90 ±1.0% | 1.94 ±1.3% | 1.92 ±1.8% | 2.27 ±1.3% | – | 1.2 | 1.09 | 1.29 | – |
| rapidhash 16 bytes | foldhash (Rust) | 1.88 ±1.2% | 1.89 ±0.8% | 1.89 ±1.4% | 0.65 ±0.7% | 0.64 ±0.5% | 0.345 | 0.346 | 0.4 | 0.344 |
| rapidhash 4 KiB | rapidhash.h (C) | 110.63 ±1.8% | 109.82 ±2.1% | 110.51 ±1.4% | 102.32 ±3.6% | – | 0.925 | 0.963 | 0.936 | – |
| rapidhash 4 KiB | std::hash (C++) | 110.41 ±0.4% | 111.50 ±1.1% | 111.09 ±1.1% | 381.76 ±0.8% | – | 3.46 | 3.46 | 3.45 | – |
| rapidhash 4 KiB | foldhash (Rust) | 110.13 ±0.8% | 110.13 ±1.2% | 110.48 ±2.0% | 110.84 ±0.4% | 109.67 ±1.0% | 1.01 | 1 | 1 | 1.01 |
| siphash13 16 bytes | DefaultHasher (Rust) | 5.67 ±0.5% | 5.74 ±1.7% | 5.80 ±1.5% | 6.99 ±1.2% | 6.87 ±1.7% | 1.23 | 1.21 | 1.2 | 1.21 |
| crc32::update 4 KiB | zlib crc32 (C) | 61.61 ±1.1% | 63.95 ±6.4% | 63.08 ±1.6% | 739.71 ±0.9% | – | 12 | 11.8 | 11.8 | – |
| crc32::update 4 KiB | libdeflate (C) | 66.07 ±1.0% | 67.87 ±1.2% | 66.53 ±1.6% | 242.69 ±0.6% | – | 3.67 | 3.58 | 3.68 | – |
| crc32::update 4 KiB | crc32fast (Rust) | 54.78 ±1.2% | 56.57 ±1.2% | 55.22 ±1.9% | 66.59 ±0.5% | 67.70 ±1.2% | 1.22 | 1.18 | 1.21 | 1.23 |
| crc32::update 4 KiB | zlib-rs (Rust) | 54.33 ±0.7% | 56.94 ±3.3% | 55.38 ±0.8% | 200.94 ±1.3% | 200.90 ±1.1% | 3.7 | 3.56 | 3.64 | 3.67 |
| Map get, hit | unordered_map (C++) | 5.88 ±0.5% | 6.17 ±1.0% | 5.86 ±2.2% | 13.79 ±6.0% | – | 2.35 | 2.53 | 2.29 | – |
| Map get, hit | flat_hash_map (C++) | 5.99 ±1.2% | 6.23 ±4.7% | 5.91 ±0.8% | 10.35 ±1.6% | – | 1.73 | 1.67 | 1.73 | – |
| Map get, hit | HashMap SipHash (Rust) | 5.90 ±1.2% | 6.05 ±1.5% | 5.89 ±1.8% | 14.43 ±1.3% | 14.27 ±1.4% | 2.44 | 2.39 | 2.45 | 2.42 |
| Map get, hit | HashMap foldhash (Rust) | 5.89 ±0.4% | 6.02 ±2.0% | 5.83 ±1.2% | 5.45 ±0.7% | 5.33 ±1.8% | 0.925 | 0.897 | 0.916 | 0.917 |
| Map get, miss | unordered_map (C++) | 3.92 ±1.5% | 4.06 ±1.1% | 4.12 ±0.6% | 14.04 ±3.7% | – | 3.58 | 3.74 | 3.64 | – |
| Map get, miss | flat_hash_map (C++) | 3.93 ±0.9% | 4.12 ±1.0% | 4.17 ±1.0% | 7.01 ±4.6% | – | 1.78 | 1.54 | 1.66 | – |
| Map get, miss | HashMap SipHash (Rust) | 3.90 ±1.2% | 4.05 ±0.4% | 4.12 ±1.0% | 13.13 ±2.9% | 13.09 ±3.1% | 3.37 | 3.47 | 3.47 | 3.42 |
| Map get, miss | HashMap foldhash (Rust) | 3.87 ±0.8% | 4.06 ±1.1% | 4.10 ±0.9% | 2.67 ±2.3% | 2.78 ±1.5% | 0.689 | 0.638 | 0.637 | 0.709 |
| Map put 10000 u64 | unordered_map (C++) | 110148.55 ±0.8% | 108289.72 ±0.5% | 108329.67 ±0.6% | 385789.75 ±6.5% | – | 3.5 | 3.35 | 3.35 | – |
| Map put 10000 u64 | flat_hash_map (C++) | 111894.13 ±2.1% | 108691.30 ±1.1% | 111993.83 ±2.0% | 292442.12 ±1.5% | – | 2.61 | 2.71 | 2.57 | – |
| Map put 10000 u64 | HashMap SipHash (Rust) | 110381.44 ±2.1% | 107743.20 ±0.7% | 108478.50 ±0.8% | 241916.81 ±2.6% | 234884.62 ±1.8% | 2.19 | 2.21 | 2.17 | 2.07 |
| Map put 10000 u64 | HashMap foldhash (Rust) | 108715.81 ±0.4% | 107844.66 ±0.4% | 107624.91 ±1.0% | 98286.09 ±1.5% | 98332.44 ±1.2% | 0.904 | 0.901 | 0.901 | 0.865 |
| sort::sort 100000 ints | qsort (C) | 1182843.88 ±1.3% | 1174568.44 ±1.4% | 1192426.75 ±0.9% | 6375003.50 ±0.5% | – | 5.39 | 5.4 | 5.35 | – |
| sort::sort 100000 ints | std::sort (C++) | 1194969.50 ±0.8% | 1178393.38 ±1.5% | 1220864.62 ±2.8% | 3263088.25 ±0.5% | – | 2.73 | 2.76 | 2.68 | – |
| sort::sort 100000 ints | sort_unstable (Rust) | 1177942.88 ±0.9% | 1167539.56 ±1.0% | 1194480.00 ±1.7% | 821150.88 ±1.0% | 813582.06 ±1.3% | 0.697 | 0.706 | 0.683 | 0.693 |
| validate 64 KiB ASCII | simdutf (C++) | 670.75 ±0.4% | 680.65 ±1.2% | 664.19 ±1.9% | 553.59 ±1.5% | – | 0.825 | 0.812 | 0.825 | – |
| validate 64 KiB ASCII | str::from_utf8 (Rust) | 677.79 ±1.3% | 686.49 ±1.1% | 671.10 ±1.0% | 808.41 ±1.0% | 802.94 ±1.4% | 1.19 | 1.17 | 1.2 | 1.19 |
| validate 64 KiB Cyrillic | simdutf (C++) | 3189.47 ±2.8% | 3161.72 ±5.8% | 3124.41 ±8.4% | 3918.57 ±2.8% | – | 1.23 | 1.23 | 1.24 | – |
| validate 64 KiB Cyrillic | str::from_utf8 (Rust) | 3016.21 ±1.3% | 3015.69 ±1.5% | 2971.04 ±1.1% | 22979.48 ±1.3% | 26322.03 ±2.4% | 7.62 | 8.6 | 7.71 | 8.72 |
| count 64 KiB Cyrillic | simdutf (C++) | 799.40 ±1.4% | 787.58 ±1.0% | 793.10 ±1.3% | 409.98 ±1.6% | – | 0.513 | 0.517 | 0.511 | – |
| count 64 KiB Cyrillic | chars().count() (Rust) | 813.68 ±1.1% | 799.66 ±1.9% | 811.55 ±1.4% | 1814.73 ±5.9% | 1610.88 ±6.2% | 2.23 | 2.01 | 2.12 | 2.19 |
| find "the zebra" 64 KiB | memmem (C) | 5811.68 ±1.2% | 5897.71 ±2.8% | 5431.11 ±0.7% | 5700.97 ±1.4% | – | 0.981 | 0.966 | 1.05 | – |
| find "the zebra" 64 KiB | string_view::find (C++) | 5914.23 ±5.6% | 5840.62 ±1.1% | 5512.49 ±2.1% | 63605.44 ±2.1% | – | 10.8 | 9.89 | 11 | – |
| find "the zebra" 64 KiB | memchr::memmem (Rust) | 5841.60 ±1.1% | 5828.93 ±2.0% | 5562.74 ±2.0% | 789.50 ±1.9% | 841.21 ±1.5% | 0.135 | 0.13 | 0.143 | 0.152 |
| find "the zebra" 64 KiB | str::find (Rust) | 5790.52 ±0.5% | 5783.99 ±1.7% | 5437.13 ±1.8% | 23460.63 ±1.4% | 23327.97 ±1.1% | 4.05 | 4.02 | 4.3 | 4.23 |
| find "zebra" 64 KiB | memmem (C) | 390.51 ±0.5% | 390.40 ±0.6% | 392.32 ±1.0% | 6539.63 ±1.6% | – | 16.7 | 16.7 | 16.9 | – |
| find "zebra" 64 KiB | string_view::find (C++) | 401.52 ±4.7% | 393.93 ±1.6% | 398.57 ±1.5% | 396.38 ±4.9% | – | 0.987 | 1.01 | 0.99 | – |
| find "zebra" 64 KiB | memchr::memmem (Rust) | 393.64 ±1.6% | 393.27 ±0.9% | 392.54 ±0.7% | 790.54 ±1.0% | 832.41 ±1.2% | 2.01 | 1.94 | 2.01 | 2.13 |
| find "zebra" 64 KiB | str::find (Rust) | 392.73 ±1.6% | 390.71 ±1.3% | 389.65 ±0.5% | 8232.15 ±0.7% | 8344.62 ±2.2% | 21 | 16.3 | 16.4 | 21.3 |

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

- Hashing, CRC-32, map hits and puts, counting code points and finding "zebra" agree within 3% in both flag sets, and
  parsing doubles within 5%.
- Formatting agrees within 2% at default flags. With the `x86-64-v3` flags clang 22 formats doubles 2 to 4% slower
  (16.47 ns against 15.93 beside `snprintf`) and integers 2 to 4% faster (5.33 against 5.54), on all four rows of each.
- `parse_int` takes 4 to 5% longer on clang 22 at default flags, on all three of its rows (11.00 ns against 10.49
  beside `strtoll`), and 1 to 2% longer with the `x86-64-v3` flags, within the spreads (9.92 against 9.76).
- Finding "the zebra" takes 5 to 7% less on clang 22 in both sets, on all four of its rows: 5,442.49 ns against
  5,853.00 beside `memmem` at default flags, 5,431.11 against 5,811.68 with `x86-64-v3`. At `-O3` it takes as little at
  default flags (5,449.17) and as long as clang 20 with `x86-64-v3` (5,897.71).
- Sorting takes 5 to 6% longer on clang 22 at default flags, on all three of its rows (1,240,478.75 ns against
  1,179,405.56 beside `qsort`), and 6 to 7% longer at `-O3` (1,258,413.75); with the `x86-64-v3` flags the three agree
  within 3%.
- Map misses take 5 to 6% longer on clang 22 with the `x86-64-v3` flags, on all four rows (4.12 ns against 3.92 beside
  `unordered_map`), and agree at default flags. At `-O3` every map lookup row takes 2 to 7% longer, in both sets.
- UTF-8 validation at default flags, std's portable code, shows code layout rather than a compiler. On the ASCII text
  the `-O2` run took 3,085.50 ns, while the `-O3` run took 1,546.78, the clang 22 run 1,558.89 and the `Rust LLVM 20`
  run about 1,567 (796.31 ÷ 0.508): the same code, a different build. On the Cyrillic text clang 20 took 31,852.25 ns,
  `-O3` 28,277.96 and clang 22 26,778.41, which one run per build cannot tell apart from layout. With the `x86-64-v3`
  flags, where the SSSE3 and AVX2 code runs, the three agree on both texts.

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

- On unchanged source, `memchr::memmem` is slower on LLVM 20 in both sets: 1,083.48 ns against 780.37 for "the zebra"
  at default flags, where the 1.97.1 archive took 775 and 823 in the `-O3` and clang 22 runs, and 841.21 against
  789.50 with `x86-64-v3` (758 and 795 in those runs). "zebra" shows the same, 1,065.64 against 783.29 at default flags
  and 832.41 against 790.54 with `x86-64-v3`.
- `str::parse` of an `i64`, unchanged, is 2 to 4% faster on LLVM 20 in both sets (6.24 ns against 6.43 to 6.53 for the
  1.97.1 archive in the three runs at default flags, 6.29 against 6.43 to 6.46 with `x86-64-v3`). `itoa` is 4% slower
  on LLVM 20 with `x86-64-v3` (4.64 ns against 4.47 to 4.48) and agrees at default flags.
- `zmij`, `crc32fast`, `zlib-rs`, `DefaultHasher`, foldhash over 4 KiB, `str::parse` of an `f64` and `str::find` of
  "the zebra" agree within 5%.
- Of the rows whose source changed, `Display` is 5 to 8% faster on 1.89 in both sets (13.20 ns against 14.26 to 14.30
  at default flags), and `HashMap` with foldhash misses 3 to 7% slower on 1.89 (2.84 ns against 2.73 to 2.75 at
  default flags, 2.78 against 2.59 to 2.67 with `x86-64-v3`); `sort_unstable`, `Debug`, `HashMap` with SipHash and the
  other `HashMap` rows agree within 3% of the range the 1.97.1 archive covers in its three runs. Those differences belong
  to the library and the compiler together.
- Four rows move as much between runs of the same archive as between the toolchains, so they say nothing about LLVM.
  foldhash over 16 bytes took 0.84 ns in the `-O2` run at default flags and 0.66 in the `-O3` and clang 22 runs, where
  LLVM 20 took 0.66. `str::find` of "zebra" took 8,202.49 ns in the `-O2` run at default flags and about 6,290 and
  6,850 in the other two, where LLVM 20 took 6,362.65; with `x86-64-v3` it took 8,232.15 against 8,344.62 on LLVM 20,
  and about 6,370 and 6,390 in the other runs. `str::from_utf8` of the Cyrillic text took about 21,790 to 24,930 ns in
  the three runs at default flags and about 22,910 to 25,940 with `x86-64-v3`, against 24,799.75 and 26,322.03 on LLVM
  20, and `chars().count()` with `x86-64-v3` about 1,610 to 1,815 against 1,610.88.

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
