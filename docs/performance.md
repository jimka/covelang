# How std compares

`make bench-compare` measures the standard library against the C library, C++ and Rust doing the same work: sorting
100,000 ints, map lookups and inserts, formatting and parsing numbers, hashing, CRC-32, UTF-8 validation and counting,
and substring search. Each comparison sets one std function against one contender, timed by the same clock on the
same inputs, and the table gives both times and their ratio. The figures below are one run of it, pasted whole.

## Results

- Measured 2026-12-06 at commit 4d2ea7af on AMD Ryzen 9 7900 12-Core Processor, Linux 6.18.58.1-microsoft-standard-WSL2.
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
| format_int | snprintf %lld (C) | 5.98 ±2.7% | 6.01 ±1.1% | 5.99 ±2.3% | 27.25 ±1.1% | – | 4.56 | 4.5 | 4.58 | – |
| format_int | to_chars (C++) | 6.01 ±3.3% | 6.02 ±0.9% | 5.95 ±1.0% | 6.73 ±3.7% | – | 1.12 | 1.08 | 1.1 | – |
| format_int | itoa (Rust) | 5.88 ±0.5% | 6.02 ±2.7% | 5.94 ±0.9% | 4.80 ±0.3% | 4.91 ±2.6% | 0.817 | 0.811 | 0.813 | 0.819 |
| format_int | Display (Rust) | 5.91 ±1.3% | 6.00 ±2.1% | 6.01 ±1.8% | 15.43 ±1.2% | 14.82 ±1.7% | 2.61 | 2.61 | 2.68 | 2.49 |
| format_double | snprintf %.17g (C) | 17.09 ±1.9% | 16.89 ±1.4% | 17.51 ±1.7% | 322.01 ±1.9% | – | 18.8 | 19.3 | 18.5 | – |
| format_double | to_chars (C++) | 16.87 ±1.7% | 17.32 ±3.2% | 17.39 ±1.0% | 27.58 ±2.7% | – | 1.63 | 1.63 | 1.59 | – |
| format_double | zmij (Rust) | 16.63 ±1.7% | 16.87 ±0.9% | 17.28 ±0.9% | 14.91 ±0.9% | 15.27 ±0.4% | 0.897 | 0.885 | 0.869 | 0.887 |
| format_double | Debug (Rust) | 16.58 ±1.3% | 16.97 ±1.5% | 17.30 ±1.0% | 70.11 ±2.3% | 67.90 ±1.3% | 4.23 | 4.11 | 4.11 | 4.03 |
| parse_int | strtoll (C) | 11.45 ±0.8% | 11.45 ±1.1% | 12.09 ±1.2% | 12.56 ±0.9% | – | 1.1 | 1.1 | 1.04 | – |
| parse_int | from_chars (C++) | 11.54 ±2.6% | 11.60 ±1.7% | 12.12 ±0.9% | 8.72 ±1.9% | – | 0.756 | 0.76 | 0.719 | – |
| parse_int | str::parse (Rust) | 11.43 ±0.6% | 11.41 ±1.3% | 12.16 ±1.2% | 7.06 ±1.3% | 6.85 ±0.2% | 0.618 | 0.616 | 0.583 | 0.599 |
| parse_double | strtod (C) | 15.83 ±1.0% | 16.19 ±2.0% | 15.30 ±1.5% | 95.70 ±2.3% | – | 6.05 | 5.87 | 6.22 | – |
| parse_double | from_chars (C++) | 16.09 ±1.6% | 16.58 ±1.6% | 15.27 ±1.4% | 14.88 ±1.1% | – | 0.925 | 0.913 | 0.968 | – |
| parse_double | str::parse (Rust) | 15.73 ±1.5% | 16.10 ±1.2% | 15.35 ±1.6% | 15.35 ±1.5% | 15.27 ±1.4% | 0.976 | 0.98 | 1.02 | 0.972 |
| rapidhash 16 bytes | rapidhash.h (C) | 2.12 ±2.1% | 2.09 ±1.1% | 2.10 ±1.1% | 1.05 ±1.5% | – | 0.498 | 0.504 | 0.501 | – |
| rapidhash 16 bytes | std::hash (C++) | 2.14 ±2.7% | 2.08 ±2.1% | 2.10 ±1.3% | 2.71 ±2.7% | – | 1.27 | 1.29 | 1.19 | – |
| rapidhash 16 bytes | foldhash (Rust) | 2.08 ±1.3% | 2.08 ±2.3% | 2.11 ±1.9% | 0.73 ±0.7% | 0.72 ±1.2% | 0.35 | 0.347 | 0.342 | 0.346 |
| rapidhash 4 KiB | rapidhash.h (C) | 110.57 ±2.1% | 112.19 ±2.2% | 111.58 ±1.1% | 115.48 ±2.1% | – | 1.04 | 1.04 | 1.04 | – |
| rapidhash 4 KiB | std::hash (C++) | 111.42 ±2.4% | 110.84 ±1.0% | 110.87 ±2.0% | 423.49 ±1.5% | – | 3.8 | 3.8 | 3.8 | – |
| rapidhash 4 KiB | foldhash (Rust) | 109.81 ±1.2% | 109.94 ±1.3% | 109.87 ±0.8% | 115.97 ±2.5% | 116.19 ±1.3% | 1.06 | 1.05 | 1.05 | 1.06 |
| siphash13 16 bytes | DefaultHasher (Rust) | 6.39 ±2.4% | 6.42 ±1.5% | 6.37 ±0.8% | 7.31 ±1.4% | 7.25 ±3.1% | 1.14 | 1.14 | 1.15 | 1.11 |
| crc32::update 4 KiB | zlib crc32 (C) | 1635.74 ±1.7% | 1584.54 ±2.1% | 1579.05 ±2.0% | 799.52 ±3.3% | – | 0.489 | 0.508 | 0.503 | – |
| crc32::update 4 KiB | libdeflate (C) | 1631.46 ±2.2% | 1635.71 ±3.5% | 1639.76 ±1.6% | 249.11 ±6.5% | – | 0.153 | 0.152 | 0.151 | – |
| crc32::update 4 KiB | crc32fast (Rust) | 1597.27 ±1.7% | 1594.29 ±1.2% | 1602.46 ±2.0% | 73.92 ±1.5% | 73.46 ±1.1% | 0.0463 | 0.0465 | 0.0462 | 0.0462 |
| crc32::update 4 KiB | zlib-rs (Rust) | 1585.92 ±0.3% | 1590.16 ±1.5% | 1585.73 ±0.3% | 225.87 ±1.6% | 221.40 ±0.7% | 0.142 | 0.141 | 0.14 | 0.139 |
| Map get, hit | unordered_map (C++) | 6.63 ±1.5% | 6.86 ±1.5% | 6.66 ±2.0% | 16.90 ±4.3% | – | 2.55 | 2.38 | 2.38 | – |
| Map get, hit | flat_hash_map (C++) | 6.71 ±1.9% | 6.87 ±2.6% | 6.60 ±0.8% | 12.18 ±3.7% | – | 1.82 | 1.67 | 1.8 | – |
| Map get, hit | HashMap SipHash (Rust) | 6.55 ±2.0% | 6.88 ±2.0% | 6.52 ±0.9% | 16.47 ±2.4% | 15.67 ±3.6% | 2.52 | 2.33 | 2.41 | 2.4 |
| Map get, hit | HashMap foldhash (Rust) | 6.58 ±1.5% | 6.76 ±1.8% | 6.45 ±0.8% | 6.08 ±1.4% | 5.91 ±0.7% | 0.924 | 0.896 | 0.922 | 0.907 |
| Map get, miss | unordered_map (C++) | 4.44 ±2.9% | 4.67 ±1.9% | 4.46 ±2.0% | 18.71 ±6.1% | – | 4.21 | 3.2 | 3.71 | – |
| Map get, miss | flat_hash_map (C++) | 4.47 ±1.4% | 4.69 ±1.3% | 4.43 ±3.8% | 7.42 ±3.3% | – | 1.66 | 1.53 | 1.68 | – |
| Map get, miss | HashMap SipHash (Rust) | 4.38 ±2.7% | 4.58 ±0.4% | 4.32 ±1.6% | 14.69 ±2.6% | 16.02 ±2.3% | 3.36 | 3.35 | 3.19 | 3.67 |
| Map get, miss | HashMap foldhash (Rust) | 4.35 ±1.6% | 4.58 ±1.5% | 4.37 ±0.7% | 3.03 ±1.9% | 3.11 ±1.5% | 0.698 | 0.67 | 0.694 | 0.697 |
| Map put 10000 u64 | unordered_map (C++) | 120851.11 ±1.5% | 126154.41 ±3.0% | 122480.66 ±1.5% | 406060.09 ±1.0% | – | 3.36 | 3.22 | 3.35 | – |
| Map put 10000 u64 | flat_hash_map (C++) | 122667.92 ±1.7% | 127877.93 ±4.1% | 123030.23 ±1.1% | 320108.03 ±1.3% | – | 2.61 | 2.49 | 2.65 | – |
| Map put 10000 u64 | HashMap SipHash (Rust) | 121173.47 ±2.0% | 124672.17 ±2.0% | 121510.55 ±1.2% | 230005.94 ±1.9% | 227338.72 ±0.6% | 1.9 | 1.84 | 1.93 | 1.91 |
| Map put 10000 u64 | HashMap foldhash (Rust) | 121662.43 ±2.6% | 124882.44 ±1.4% | 120872.20 ±1.6% | 109730.06 ±1.3% | 105142.88 ±1.1% | 0.902 | 0.887 | 0.904 | 0.886 |
| sort::sort 100000 ints | qsort (C) | 1370909.62 ±1.0% | 1399531.00 ±3.0% | 1371448.38 ±1.0% | 7078408.00 ±1.5% | – | 5.16 | 5.04 | 5.16 | – |
| sort::sort 100000 ints | std::sort (C++) | 1390142.50 ±1.7% | 1368288.00 ±1.6% | 1416780.12 ±5.3% | 3633237.00 ±2.1% | – | 2.61 | 2.66 | 2.51 | – |
| sort::sort 100000 ints | sort_unstable (Rust) | 1369062.25 ±2.3% | 1359927.25 ±1.0% | 1373623.38 ±1.1% | 903806.56 ±2.3% | 894249.31 ±0.6% | 0.66 | 0.663 | 0.652 | 0.697 |
| validate 64 KiB ASCII | simdutf (C++) | 1741.54 ±3.3% | 1733.88 ±2.3% | 1710.37 ±1.1% | 616.37 ±2.7% | – | 0.354 | 0.351 | 0.356 | – |
| validate 64 KiB ASCII | str::from_utf8 (Rust) | 1734.39 ±2.5% | 1705.77 ±0.7% | 1717.95 ±2.3% | 885.71 ±1.6% | 865.13 ±1.7% | 0.511 | 0.521 | 0.511 | 0.255 |
| validate 64 KiB Cyrillic | simdutf (C++) | 28508.22 ±2.0% | 34707.20 ±1.2% | 33589.69 ±5.4% | 4019.17 ±5.8% | – | 0.141 | 0.115 | 0.117 | – |
| validate 64 KiB Cyrillic | str::from_utf8 (Rust) | 27773.56 ±1.9% | 33969.23 ±1.0% | 31456.83 ±4.0% | 27438.21 ±3.9% | 27145.26 ±1.6% | 0.988 | 0.798 | 0.756 | 0.796 |
| count 64 KiB Cyrillic | simdutf (C++) | 873.15 ±3.6% | 801.00 ±0.5% | 800.02 ±0.6% | 454.90 ±2.0% | – | 0.521 | 0.556 | 0.56 | – |
| count 64 KiB Cyrillic | chars().count() (Rust) | 887.94 ±1.6% | 809.42 ±1.9% | 824.56 ±2.4% | 1778.33 ±2.7% | 1739.94 ±1.5% | 2 | 2.21 | 2.13 | 1.95 |
| find "the zebra" 64 KiB | memmem (C) | 5981.35 ±3.6% | 6459.49 ±2.2% | 6417.90 ±1.4% | 6521.27 ±2.6% | – | 1.09 | 0.972 | 0.982 | – |
| find "the zebra" 64 KiB | string_view::find (C++) | 6160.00 ±2.2% | 6505.59 ±2.3% | 6450.06 ±2.5% | 63892.36 ±1.6% | – | 10.4 | 10.4 | 9.86 | – |
| find "the zebra" 64 KiB | memchr::memmem (Rust) | 5987.42 ±0.8% | 6406.78 ±1.2% | 6379.30 ±1.3% | 852.04 ±2.2% | 1169.13 ±0.7% | 0.142 | 0.133 | 0.14 | 0.185 |
| find "the zebra" 64 KiB | str::find (Rust) | 5980.09 ±1.9% | 6390.73 ±1.7% | 6376.52 ±0.7% | 25816.75 ±2.5% | 25678.86 ±0.5% | 4.32 | 4.02 | 4.04 | 4.1 |
| find "zebra" 64 KiB | memmem (C) | 435.28 ±2.2% | 434.93 ±2.2% | 438.64 ±4.2% | 7299.60 ±1.0% | – | 16.8 | 16.6 | 16.8 | – |
| find "zebra" 64 KiB | string_view::find (C++) | 434.85 ±1.2% | 446.28 ±3.2% | 434.10 ±1.0% | 431.59 ±0.6% | – | 0.993 | 0.981 | 1 | – |
| find "zebra" 64 KiB | memchr::memmem (Rust) | 430.85 ±0.7% | 430.03 ±1.1% | 429.07 ±0.8% | 852.50 ±0.9% | 1181.92 ±1.3% | 1.98 | 1.98 | 2.08 | 2.75 |
| find "zebra" 64 KiB | str::find (Rust) | 431.82 ±2.1% | 429.41 ±0.5% | 429.64 ±1.0% | 6958.16 ±1.5% | 8915.26 ±1.4% | 16.1 | 16.2 | 17.8 | 20.7 |

x86-64-v3

| Work | Contender | std | std -O3 | std clang 22 | Contender | Rust LLVM 20 | Ratio | Ratio -O3 | Ratio clang 22 | Ratio Rust LLVM 20 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| format_int | snprintf %lld (C) | 5.98 ±0.3% | 5.94 ±0.7% | 5.88 ±2.6% | 27.04 ±0.6% | – | 4.52 | 4.52 | 4.64 | – |
| format_int | to_chars (C++) | 5.96 ±0.8% | 5.92 ±1.7% | 5.79 ±0.4% | 6.38 ±0.6% | – | 1.07 | 1.09 | 1.1 | – |
| format_int | itoa (Rust) | 5.98 ±1.2% | 5.94 ±2.2% | 5.81 ±0.7% | 4.89 ±0.8% | 5.19 ±1.3% | 0.818 | 0.834 | 0.83 | 0.874 |
| format_int | Display (Rust) | 6.02 ±0.8% | 5.91 ±1.0% | 5.83 ±0.9% | 15.61 ±0.6% | 14.55 ±0.6% | 2.59 | 2.63 | 2.71 | 2.44 |
| format_double | snprintf %.17g (C) | 17.69 ±1.1% | 17.67 ±1.0% | 17.65 ±0.3% | 320.09 ±1.0% | – | 18.1 | 18.3 | 18.2 | – |
| format_double | to_chars (C++) | 17.67 ±0.7% | 17.62 ±0.9% | 17.63 ±0.6% | 27.07 ±0.7% | – | 1.53 | 1.54 | 1.54 | – |
| format_double | zmij (Rust) | 17.71 ±0.8% | 17.83 ±1.3% | 17.61 ±0.2% | 14.37 ±0.8% | 14.07 ±0.7% | 0.812 | 0.817 | 0.813 | 0.801 |
| format_double | Debug (Rust) | 17.79 ±0.7% | 17.63 ±1.1% | 17.62 ±0.3% | 69.86 ±0.7% | 70.07 ±1.3% | 3.93 | 3.93 | 3.93 | 3.96 |
| parse_int | strtoll (C) | 10.70 ±1.2% | 10.68 ±0.5% | 10.77 ±0.4% | 12.55 ±0.9% | – | 1.17 | 1.17 | 1.16 | – |
| parse_int | from_chars (C++) | 10.84 ±0.9% | 10.80 ±1.4% | 10.82 ±1.7% | 8.75 ±1.0% | – | 0.807 | 0.816 | 0.797 | – |
| parse_int | str::parse (Rust) | 10.70 ±0.6% | 10.67 ±1.4% | 10.83 ±1.0% | 7.06 ±1.6% | 6.88 ±1.3% | 0.659 | 0.66 | 0.65 | 0.64 |
| parse_double | strtod (C) | 15.55 ±1.1% | 15.68 ±1.4% | 15.43 ±0.5% | 93.63 ±1.5% | – | 6.02 | 5.98 | 6.07 | – |
| parse_double | from_chars (C++) | 15.73 ±1.9% | 15.85 ±1.0% | 15.60 ±1.1% | 14.87 ±0.7% | – | 0.946 | 0.949 | 0.953 | – |
| parse_double | str::parse (Rust) | 15.47 ±0.9% | 15.68 ±1.0% | 15.66 ±1.5% | 15.47 ±0.8% | 15.20 ±1.4% | 1 | 0.986 | 1.01 | 0.985 |
| rapidhash 16 bytes | rapidhash.h (C) | 2.09 ±2.4% | 2.09 ±1.2% | 2.12 ±2.0% | 0.99 ±1.9% | – | 0.473 | 0.476 | 0.471 | – |
| rapidhash 16 bytes | std::hash (C++) | 2.09 ±1.3% | 2.08 ±1.2% | 2.09 ±0.9% | 2.50 ±1.3% | – | 1.19 | 1.2 | 1.19 | – |
| rapidhash 16 bytes | foldhash (Rust) | 2.08 ±0.7% | 2.07 ±0.5% | 2.07 ±0.6% | 0.72 ±0.5% | 0.83 ±1.1% | 0.346 | 0.347 | 0.346 | 0.399 |
| rapidhash 4 KiB | rapidhash.h (C) | 120.65 ±0.3% | 121.89 ±1.9% | 120.67 ±1.4% | 114.94 ±1.1% | – | 0.953 | 0.927 | 0.967 | – |
| rapidhash 4 KiB | std::hash (C++) | 122.25 ±0.7% | 120.30 ±1.5% | 120.65 ±0.6% | 421.22 ±1.0% | – | 3.45 | 3.49 | 3.46 | – |
| rapidhash 4 KiB | foldhash (Rust) | 120.53 ±0.3% | 119.86 ±1.4% | 120.10 ±1.1% | 121.99 ±0.6% | 121.79 ±1.2% | 1.01 | 1.01 | 1.01 | 1.01 |
| siphash13 16 bytes | DefaultHasher (Rust) | 6.30 ±1.7% | 6.28 ±1.9% | 6.42 ±0.8% | 7.87 ±1.2% | 7.80 ±1.3% | 1.25 | 1.21 | 1.19 | 1.24 |
| crc32::update 4 KiB | zlib crc32 (C) | 236.15 ±5.1% | 228.29 ±2.5% | 238.70 ±2.2% | 828.65 ±2.0% | – | 3.51 | 3.56 | 3.39 | – |
| crc32::update 4 KiB | libdeflate (C) | 233.54 ±10.1% | 233.43 ±9.2% | 231.41 ±10.2% | 241.72 ±8.9% | – | 1.04 | 0.97 | 0.984 | – |
| crc32::update 4 KiB | crc32fast (Rust) | 222.13 ±2.2% | 221.08 ±1.3% | 220.92 ±1.2% | 74.05 ±1.2% | 74.37 ±0.4% | 0.333 | 0.331 | 0.332 | 0.333 |
| crc32::update 4 KiB | zlib-rs (Rust) | 220.52 ±0.3% | 222.61 ±1.9% | 220.93 ±0.4% | 222.37 ±1.1% | 221.09 ±0.9% | 1.01 | 1.02 | 1 | 1 |
| Map get, hit | unordered_map (C++) | 6.66 ±1.2% | 6.74 ±0.5% | 6.55 ±2.0% | 16.15 ±5.3% | – | 2.42 | 2.53 | 2.42 | – |
| Map get, hit | flat_hash_map (C++) | 6.67 ±1.2% | 6.84 ±2.4% | 6.58 ±3.8% | 11.43 ±5.2% | – | 1.71 | 1.68 | 1.72 | – |
| Map get, hit | HashMap SipHash (Rust) | 6.63 ±1.5% | 6.77 ±1.3% | 6.44 ±2.3% | 15.76 ±2.0% | 15.88 ±1.8% | 2.38 | 2.37 | 2.45 | 2.45 |
| Map get, hit | HashMap foldhash (Rust) | 6.58 ±1.5% | 6.73 ±0.7% | 6.45 ±0.7% | 5.85 ±1.8% | 5.84 ±0.8% | 0.89 | 0.86 | 0.901 | 0.899 |
| Map get, miss | unordered_map (C++) | 4.28 ±2.3% | 4.58 ±1.6% | 4.27 ±1.3% | 17.73 ±4.1% | – | 4.14 | 3.81 | 4.47 | – |
| Map get, miss | flat_hash_map (C++) | 4.28 ±2.1% | 4.54 ±1.6% | 4.23 ±1.5% | 7.16 ±1.8% | – | 1.67 | 1.56 | 1.67 | – |
| Map get, miss | HashMap SipHash (Rust) | 4.23 ±0.7% | 4.53 ±1.3% | 4.22 ±1.1% | 15.11 ±2.8% | 13.72 ±1.4% | 3.57 | 3.44 | 3.55 | 3.25 |
| Map get, miss | HashMap foldhash (Rust) | 4.23 ±0.4% | 4.52 ±0.8% | 4.26 ±1.1% | 2.98 ±2.5% | 3.05 ±1.5% | 0.704 | 0.64 | 0.692 | 0.724 |
| Map put 10000 u64 | unordered_map (C++) | 121416.44 ±0.3% | 120539.42 ±0.9% | 122025.34 ±0.6% | 411052.19 ±2.2% | – | 3.39 | 3.34 | 3.3 | – |
| Map put 10000 u64 | flat_hash_map (C++) | 121924.10 ±0.3% | 120816.06 ±0.5% | 124459.99 ±1.7% | 317477.47 ±0.8% | – | 2.6 | 2.63 | 2.53 | – |
| Map put 10000 u64 | HashMap SipHash (Rust) | 120815.89 ±0.7% | 119591.38 ±2.1% | 121953.12 ±1.0% | 262610.03 ±1.6% | 264913.27 ±1.1% | 2.17 | 2.18 | 2.16 | 2.26 |
| Map put 10000 u64 | HashMap foldhash (Rust) | 120444.62 ±0.2% | 119388.52 ±1.0% | 125100.20 ±2.3% | 109257.81 ±1.1% | 105328.85 ±0.4% | 0.907 | 0.89 | 0.884 | 0.898 |
| sort::sort 100000 ints | qsort (C) | 1296788.50 ±3.6% | 1279040.75 ±2.0% | 1312204.00 ±0.4% | 7033122.50 ±2.1% | – | 5.42 | 5.49 | 5.37 | – |
| sort::sort 100000 ints | std::sort (C++) | 1314782.88 ±1.0% | 1317704.88 ±2.7% | 1325616.12 ±1.0% | 3651523.50 ±2.6% | – | 2.78 | 2.73 | 2.72 | – |
| sort::sort 100000 ints | sort_unstable (Rust) | 1291968.38 ±2.3% | 1275402.50 ±1.0% | 1305274.62 ±0.7% | 908324.38 ±1.2% | 902882.81 ±0.9% | 0.703 | 0.704 | 0.689 | 0.698 |
| validate 64 KiB ASCII | simdutf (C++) | 731.58 ±1.5% | 771.18 ±2.0% | 731.26 ±2.6% | 602.19 ±0.6% | – | 0.823 | 0.799 | 0.83 | – |
| validate 64 KiB ASCII | str::from_utf8 (Rust) | 736.43 ±1.0% | 773.07 ±2.0% | 734.50 ±1.5% | 872.73 ±1.3% | 890.18 ±1.7% | 1.19 | 1.13 | 2.33 | 1.2 |
| validate 64 KiB Cyrillic | simdutf (C++) | 3496.30 ±9.0% | 3413.77 ±6.7% | 3419.50 ±7.0% | 4278.52 ±8.0% | – | 1.22 | 1.25 | 1.25 | – |
| validate 64 KiB Cyrillic | str::from_utf8 (Rust) | 3148.74 ±7.4% | 3280.72 ±7.0% | 3149.17 ±6.6% | 28087.10 ±2.5% | 24791.50 ±2.0% | 8.92 | 8.87 | 8.88 | 7.68 |
| count 64 KiB Cyrillic | simdutf (C++) | 874.32 ±2.2% | 800.63 ±0.6% | 864.19 ±1.0% | 454.05 ±2.4% | – | 0.519 | 0.558 | 0.517 | – |
| count 64 KiB Cyrillic | chars().count() (Rust) | 867.66 ±0.6% | 824.74 ±2.3% | 874.20 ±2.1% | 1752.78 ±1.3% | 1791.72 ±7.2% | 2.02 | 2.15 | 2.07 | 2.19 |
| find "the zebra" 64 KiB | memmem (C) | 6435.48 ±2.0% | 5979.51 ±1.0% | 5555.60 ±0.6% | 6290.12 ±1.7% | – | 0.977 | 1.05 | 1.13 | – |
| find "the zebra" 64 KiB | string_view::find (C++) | 6504.89 ±3.2% | 6026.92 ±0.9% | 5606.75 ±0.9% | 66462.95 ±0.9% | – | 10.2 | 11 | 11.3 | – |
| find "the zebra" 64 KiB | memchr::memmem (Rust) | 6398.31 ±0.6% | 5989.75 ±1.6% | 5522.42 ±0.7% | 834.94 ±0.8% | 917.81 ±1.6% | 0.13 | 0.139 | 0.152 | 0.153 |
| find "the zebra" 64 KiB | str::find (Rust) | 6356.62 ±0.7% | 5965.37 ±0.3% | 5522.52 ±1.0% | 25674.10 ±0.4% | 25667.21 ±0.6% | 4.04 | 4.31 | 4.65 | 4.3 |
| find "zebra" 64 KiB | memmem (C) | 431.88 ±1.0% | 431.76 ±1.4% | 433.48 ±1.8% | 7213.16 ±0.9% | – | 16.7 | 16.7 | 16.7 | – |
| find "zebra" 64 KiB | string_view::find (C++) | 434.94 ±1.3% | 432.99 ±1.0% | 433.59 ±1.5% | 434.08 ±0.8% | – | 0.998 | 0.998 | 1.01 | – |
| find "zebra" 64 KiB | memchr::memmem (Rust) | 429.64 ±1.0% | 429.69 ±0.9% | 430.63 ±1.3% | 831.05 ±0.5% | 916.10 ±1.3% | 1.93 | 1.93 | 1.92 | 2.12 |
| find "zebra" 64 KiB | str::find (Rust) | 432.51 ±1.3% | 428.37 ±0.9% | 428.16 ±0.4% | 6947.87 ±0.5% | 7104.39 ±0.6% | 16.1 | 16.4 | 17.5 | 16.6 |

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
show, so for the Rust rows compare the `Contender` and `Rust LLVM 20` figures directly.

std on clang 22 against clang 20, the `std` and `std clang 22` columns:

- Most rows agree within their spreads, in both flag sets.
- `parse_int` takes 6% longer on clang 22 at default flags, on all three of its rows (12.09 ns against 11.45 beside
  `strtoll`), and agrees with the `x86-64-v3` flags; a trial run before these figures measured the same 6%.
- With the `x86-64-v3` flags, finding "the zebra" takes 5,555.60 ns on clang 22 against 6,435.48 on clang 20, 14%
  less, as in the trial run; at `-O3` it takes 5,979.51. At default flags clang 22 takes 7% longer (6,417.90 against
  5,981.35).
- UTF-8 validation of the Cyrillic text at default flags, std's portable code, takes 28,508 ns on clang 20, 33,590 on
  clang 22 and 34,707 at `-O3`; the trial run measured 42,013, 31,529 and 35,279. The order changes from run to run,
  so this row shows layout and code placement, not one compiler being faster. With the `x86-64-v3` flags, where the
  SSSE3 and AVX2 code runs, the three agree.
- Counting the Cyrillic text's code points takes 8% less at `-O3` in both sets (801.00 ns against 873.15 at default
  flags), and on clang 22 at default flags (800.02).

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

- On unchanged source, `memchr::memmem` is slower on LLVM 20 in both sets and both runs: 1,169.13 ns against 852.04
  for "the zebra" at default flags, 917.81 against 834.94 with `x86-64-v3`. `str::find` of "zebra" is 28% slower on
  LLVM 20 at default flags (8,915.26 against 6,958.16) and agrees with `x86-64-v3`.
- `str::from_utf8` of the Cyrillic text is 12% faster on LLVM 20 with `x86-64-v3` (24,791.50 ns against 28,087.10), as
  in the trial run, and agrees at default flags. foldhash over 16 bytes is 15% slower on LLVM 20 with `x86-64-v3`
  (0.83 ns against 0.72), and `itoa` 6% slower there.
- `zmij`, `crc32fast`, `zlib-rs`, `str::parse`, `DefaultHasher`, `chars().count()` and foldhash over 4 KiB agree within
  3%.
- Of the rows whose source changed, `Display` is 4 to 7% faster on 1.89 in both sets, and `HashMap` with foldhash puts
  4% faster; `HashMap` with SipHash misses moves 9% each way, slower on 1.89 at default flags and faster with
  `x86-64-v3`; `sort_unstable`, `Debug` and the other `HashMap` rows agree within 5%. Those differences belong to the
  library and the compiler together.
- Two rows show what one run cannot separate. In the `Rust LLVM 20` run at default flags, ASCII validation's ratio is
  0.255 against `str::from_utf8`'s unchanged 865 ns, so std took about 3,390 ns there against 1,734 in the `-O2` run;
  the trial run showed the same, so that build's layout slows std's ASCII path, while the code is the `-O2` run's. With
  `x86-64-v3`, the clang 22 run's ratio of 2.33 for `str::from_utf8` on ASCII puts that contender at about 1,710 ns,
  against about 873 in the `-O2` and `-O3` runs with the same archive: one run's outlier, not a compiler's effect.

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
