# How std compares

`make bench-compare` measures the standard library against the C library, C++ and Rust doing the same work: sorting
100,000 ints, map lookups and inserts, formatting and parsing numbers, hashing, CRC-32, UTF-8 validation and counting,
and substring search. Each comparison sets one std function against one contender, timed by the same clock on the
same inputs, and the table gives both times and their ratio. The figures below are one run of it, pasted whole.

## Results

- Measured 2026-12-06 at commit 3ed15251 on AMD Ryzen 9 7900 12-Core Processor, Linux 6.18.58.1-microsoft-standard-WSL2.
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
| format_int | snprintf %lld (C) | 5.62 ±0.4% | 5.65 ±0.8% | 5.60 ±2.9% | 25.54 ±1.7% | – | 4.55 | 4.5 | 4.66 | – |
| format_int | to_chars (C++) | 5.62 ±1.1% | 5.61 ±1.8% | 5.60 ±3.2% | 6.19 ±0.9% | – | 1.1 | 1.1 | 1.1 | – |
| format_int | itoa (Rust) | 5.63 ±1.3% | 5.65 ±0.5% | 5.60 ±1.1% | 4.60 ±0.9% | 4.60 ±1.4% | 0.816 | 0.804 | 0.805 | 0.815 |
| format_int | Display (Rust) | 5.65 ±1.5% | 5.63 ±0.5% | 5.60 ±1.7% | 15.08 ±1.8% | 13.85 ±0.8% | 2.67 | 2.64 | 2.64 | 2.48 |
| format_double | snprintf %.17g (C) | 16.33 ±1.7% | 16.04 ±0.6% | 16.68 ±1.7% | 306.36 ±2.3% | – | 18.8 | 19 | 18.5 | – |
| format_double | to_chars (C++) | 16.40 ±1.8% | 16.13 ±1.8% | 16.62 ±1.5% | 25.94 ±1.4% | – | 1.58 | 1.61 | 1.56 | – |
| format_double | zmij (Rust) | 16.00 ±1.3% | 16.16 ±1.5% | 16.56 ±1.6% | 14.12 ±1.4% | 14.44 ±0.9% | 0.883 | 0.881 | 0.882 | 0.899 |
| format_double | Debug (Rust) | 16.03 ±1.3% | 16.12 ±1.6% | 16.46 ±1.1% | 66.10 ±1.7% | 65.62 ±2.0% | 4.12 | 4.14 | 4.03 | 4.05 |
| parse_int | strtoll (C) | 10.92 ±1.6% | 10.84 ±0.5% | 11.56 ±2.1% | 11.99 ±0.8% | – | 1.1 | 1.09 | 1.03 | – |
| parse_int | from_chars (C++) | 10.85 ±0.5% | 10.88 ±0.8% | 11.54 ±2.0% | 8.18 ±0.8% | – | 0.754 | 0.763 | 0.721 | – |
| parse_int | str::parse (Rust) | 10.84 ±2.4% | 10.88 ±0.3% | 11.47 ±2.1% | 6.71 ±1.2% | 6.59 ±1.0% | 0.618 | 0.619 | 0.585 | 0.603 |
| parse_double | strtod (C) | 14.95 ±1.0% | 14.97 ±0.8% | 14.66 ±2.9% | 87.35 ±1.5% | – | 5.84 | 5.91 | 6.01 | – |
| parse_double | from_chars (C++) | 15.22 ±1.7% | 15.00 ±1.4% | 14.92 ±2.3% | 14.10 ±0.8% | – | 0.926 | 0.957 | 0.944 | – |
| parse_double | str::parse (Rust) | 15.00 ±1.8% | 14.97 ±0.6% | 14.68 ±1.8% | 15.01 ±2.0% | 14.55 ±0.9% | 1 | 0.982 | 1 | 0.959 |
| rapidhash 16 bytes | rapidhash.h (C) | 0.93 ±1.2% | 0.92 ±1.7% | 0.94 ±2.2% | 0.99 ±1.4% | – | 1.07 | 1.07 | 1.06 | – |
| rapidhash 16 bytes | std::hash (C++) | 0.92 ±0.4% | 0.92 ±1.3% | 0.93 ±1.2% | 2.55 ±0.5% | – | 2.76 | 2.55 | 2.56 | – |
| rapidhash 16 bytes | foldhash (Rust) | 0.93 ±0.4% | 0.94 ±1.2% | 0.93 ±1.2% | 0.69 ±1.3% | 0.68 ±1.9% | 0.742 | 0.731 | 0.855 | 0.735 |
| rapidhash 4 KiB | rapidhash.h (C) | 112.93 ±2.0% | 112.73 ±0.5% | 112.40 ±0.4% | 110.91 ±1.7% | – | 0.982 | 0.966 | 0.979 | – |
| rapidhash 4 KiB | std::hash (C++) | 112.83 ±1.2% | 114.79 ±2.3% | 113.41 ±1.6% | 404.75 ±2.3% | – | 3.59 | 3.47 | 3.5 | – |
| rapidhash 4 KiB | foldhash (Rust) | 112.46 ±1.2% | 114.14 ±1.5% | 114.29 ±2.1% | 110.44 ±1.2% | 112.16 ±1.8% | 0.982 | 0.968 | 0.966 | 0.987 |
| siphash13 16 bytes | DefaultHasher (Rust) | 6.00 ±0.7% | 6.00 ±1.6% | 6.03 ±1.7% | 6.82 ±1.7% | 6.88 ±1.0% | 1.14 | 1.14 | 1.14 | 1.14 |
| crc32::update 4 KiB | zlib crc32 (C) | 57.54 ±0.8% | 58.38 ±1.2% | 57.25 ±1.5% | 754.79 ±2.4% | – | 13.1 | 13 | 13.2 | – |
| crc32::update 4 KiB | libdeflate (C) | 58.15 ±0.9% | 58.53 ±1.1% | 58.03 ±2.0% | 208.61 ±0.4% | – | 3.59 | 3.6 | 3.65 | – |
| crc32::update 4 KiB | crc32fast (Rust) | 58.63 ±1.8% | 58.78 ±0.9% | 57.78 ±0.8% | 70.98 ±1.0% | 70.68 ±1.4% | 1.21 | 1.21 | 1.22 | 1.2 |
| crc32::update 4 KiB | zlib-rs (Rust) | 58.26 ±1.8% | 58.53 ±1.9% | 57.34 ±0.4% | 213.47 ±0.5% | 216.11 ±1.8% | 3.66 | 3.67 | 3.72 | 3.67 |
| Map get, hit | unordered_map (C++) | 5.46 ±1.2% | 7.41 ±1.6% | 5.58 ±1.4% | 14.72 ±7.9% | – | 2.7 | 1.98 | 2.49 | – |
| Map get, hit | flat_hash_map (C++) | 5.48 ±1.2% | 7.45 ±1.7% | 5.55 ±0.6% | 10.45 ±2.3% | – | 1.91 | 1.44 | 1.99 | – |
| Map get, hit | HashMap SipHash (Rust) | 5.47 ±1.1% | 7.47 ±1.2% | 5.56 ±0.9% | 15.16 ±2.7% | 14.96 ±2.7% | 2.77 | 2.06 | 2.71 | 2.68 |
| Map get, hit | HashMap foldhash (Rust) | 5.50 ±1.9% | 7.42 ±1.0% | 5.54 ±1.1% | 5.56 ±1.0% | 5.63 ±2.4% | 1.01 | 0.755 | 1.04 | 1.03 |
| Map get, miss | unordered_map (C++) | 3.02 ±1.2% | 3.09 ±2.1% | 3.07 ±1.6% | 14.28 ±8.5% | – | 4.72 | 4.75 | 4.91 | – |
| Map get, miss | flat_hash_map (C++) | 3.07 ±1.5% | 3.04 ±2.2% | 3.05 ±2.2% | 6.77 ±1.2% | – | 2.2 | 2.24 | 2.27 | – |
| Map get, miss | HashMap SipHash (Rust) | 3.02 ±2.1% | 3.08 ±1.6% | 3.12 ±1.9% | 13.97 ±4.6% | 15.10 ±0.9% | 4.62 | 4.25 | 5.12 | 5.01 |
| Map get, miss | HashMap foldhash (Rust) | 3.08 ±1.4% | 3.06 ±2.3% | 3.01 ±2.3% | 2.90 ±2.0% | 2.97 ±2.2% | 0.941 | 0.933 | 0.957 | 0.972 |
| Map put 10000 u64 | unordered_map (C++) | 114595.17 ±0.9% | 111232.28 ±0.4% | 111867.31 ±1.8% | 388179.22 ±2.1% | – | 3.39 | 3.45 | 3.42 | – |
| Map put 10000 u64 | flat_hash_map (C++) | 114641.82 ±1.7% | 111387.27 ±2.4% | 111364.45 ±1.0% | 309681.42 ±1.4% | – | 2.7 | 2.72 | 2.69 | – |
| Map put 10000 u64 | HashMap SipHash (Rust) | 114229.58 ±2.3% | 111196.10 ±1.2% | 110839.29 ±1.6% | 221975.11 ±1.9% | 219715.47 ±1.2% | 1.94 | 1.98 | 1.95 | 1.97 |
| Map put 10000 u64 | HashMap foldhash (Rust) | 114291.16 ±2.0% | 110754.89 ±2.1% | 110358.33 ±0.8% | 104957.50 ±1.9% | 106676.77 ±2.7% | 0.918 | 0.913 | 0.915 | 0.951 |
| sort::sort 100000 ints | qsort (C) | 892306.38 ±1.0% | 893536.38 ±1.8% | 886576.75 ±0.6% | 6754844.50 ±2.0% | – | 7.57 | 7.48 | 7.6 | – |
| sort::sort 100000 ints | std::sort (C++) | 890444.88 ±0.9% | 884646.56 ±0.7% | 905899.69 ±1.8% | 3436247.50 ±0.4% | – | 3.86 | 3.81 | 3.77 | – |
| sort::sort 100000 ints | sort_unstable (Rust) | 889125.19 ±1.1% | 880686.88 ±1.0% | 884065.94 ±2.0% | 858636.69 ±0.4% | 857578.44 ±1.1% | 0.966 | 0.97 | 0.969 | 0.975 |
| validate 64 KiB ASCII | simdutf (C++) | 1639.91 ±1.6% | 3214.73 ±1.3% | 3224.60 ±1.1% | 577.55 ±0.7% | – | 0.352 | 0.18 | 0.177 | – |
| validate 64 KiB ASCII | str::from_utf8 (Rust) | 1633.80 ±1.4% | 3209.86 ±0.6% | 3221.90 ±1.9% | 849.19 ±1.9% | 817.97 ±2.4% | 0.52 | 0.26 | 0.255 | 0.508 |
| validate 64 KiB Cyrillic | simdutf (C++) | 32603.74 ±1.3% | 32298.32 ±2.1% | 32603.65 ±1.6% | 3371.55 ±1.0% | – | 0.103 | 0.103 | 0.103 | – |
| validate 64 KiB Cyrillic | str::from_utf8 (Rust) | 32186.95 ±0.7% | 32101.90 ±1.6% | 32274.98 ±1.2% | 26353.95 ±1.6% | 25659.50 ±0.8% | 0.819 | 0.705 | 0.797 | 0.796 |
| count 64 KiB Cyrillic | simdutf (C++) | 765.34 ±1.5% | 765.23 ±1.9% | 830.55 ±1.7% | 427.81 ±0.4% | – | 0.559 | 0.558 | 0.514 | – |
| count 64 KiB Cyrillic | chars().count() (Rust) | 767.70 ±2.8% | 765.71 ±1.2% | 838.79 ±2.1% | 1693.44 ±1.1% | 1674.21 ±1.8% | 2.21 | 2.2 | 2.01 | 2.19 |
| find "the zebra" 64 KiB | memmem (C) | 5678.95 ±0.9% | 5716.97 ±2.2% | 5282.47 ±0.9% | 5982.76 ±2.4% | – | 1.05 | 1.04 | 1.16 | – |
| find "the zebra" 64 KiB | string_view::find (C++) | 5712.54 ±2.1% | 5719.61 ±0.8% | 5310.95 ±1.4% | 62960.89 ±1.3% | – | 11 | 11 | 11.4 | – |
| find "the zebra" 64 KiB | memchr::memmem (Rust) | 5698.76 ±1.0% | 5721.25 ±1.1% | 5301.80 ±0.7% | 816.36 ±2.0% | 1119.13 ±1.5% | 0.143 | 0.148 | 0.153 | 0.184 |
| find "the zebra" 64 KiB | str::find (Rust) | 5698.11 ±1.2% | 5683.06 ±1.7% | 5280.87 ±1.4% | 24588.10 ±1.1% | 24464.38 ±1.3% | 4.32 | 4.32 | 4.63 | 4.01 |
| find "zebra" 64 KiB | memmem (C) | 409.97 ±1.2% | 411.75 ±1.4% | 416.73 ±1.7% | 7010.62 ±2.8% | – | 17.1 | 16.7 | 16.5 | – |
| find "zebra" 64 KiB | string_view::find (C++) | 410.43 ±1.4% | 410.18 ±0.8% | 413.23 ±1.4% | 409.74 ±1.8% | – | 0.998 | 0.998 | 0.996 | – |
| find "zebra" 64 KiB | memchr::memmem (Rust) | 415.99 ±1.8% | 408.14 ±1.2% | 410.53 ±0.9% | 811.13 ±1.6% | 1128.26 ±0.9% | 1.95 | 2.06 | 1.98 | 2.76 |
| find "zebra" 64 KiB | str::find (Rust) | 414.80 ±1.5% | 407.82 ±1.7% | 407.85 ±1.4% | 6648.33 ±2.0% | 8582.07 ±1.8% | 16 | 17.6 | 20.9 | 21 |

x86-64-v3

| Work | Contender | std | std -O3 | std clang 22 | Contender | Rust LLVM 20 | Ratio | Ratio -O3 | Ratio clang 22 | Ratio Rust LLVM 20 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| format_int | snprintf %lld (C) | 5.66 ±1.3% | 5.65 ±1.8% | 5.53 ±1.4% | 25.51 ±0.9% | – | 4.5 | 4.55 | 4.66 | – |
| format_int | to_chars (C++) | 5.68 ±1.6% | 5.58 ±0.5% | 5.52 ±1.9% | 6.11 ±1.8% | – | 1.07 | 1.09 | 1.1 | – |
| format_int | itoa (Rust) | 5.65 ±0.6% | 5.61 ±1.4% | 5.51 ±1.5% | 4.60 ±1.0% | 4.91 ±2.7% | 0.815 | 0.827 | 0.849 | 0.79 |
| format_int | Display (Rust) | 5.66 ±1.0% | 5.64 ±1.9% | 5.50 ±0.6% | 14.87 ±1.5% | 13.91 ±1.6% | 2.63 | 2.62 | 2.69 | 2.22 |
| format_double | snprintf %.17g (C) | 16.68 ±0.9% | 16.84 ±1.4% | 17.30 ±1.2% | 302.33 ±1.7% | – | 18.1 | 18.2 | 17.9 | – |
| format_double | to_chars (C++) | 16.52 ±1.4% | 16.88 ±0.9% | 17.35 ±1.3% | 25.85 ±2.1% | – | 1.56 | 1.55 | 1.5 | – |
| format_double | zmij (Rust) | 16.82 ±0.5% | 16.80 ±1.1% | 17.24 ±1.5% | 13.69 ±1.4% | 13.67 ±2.9% | 0.814 | 0.787 | 0.78 | 0.813 |
| format_double | Debug (Rust) | 16.76 ±0.9% | 17.00 ±1.9% | 17.44 ±1.3% | 66.40 ±1.4% | 65.82 ±1.1% | 3.96 | 3.9 | 3.89 | 3.93 |
| parse_int | strtoll (C) | 10.25 ±0.9% | 10.19 ±1.8% | 10.39 ±1.5% | 11.92 ±2.1% | – | 1.16 | 1.18 | 1.15 | – |
| parse_int | from_chars (C++) | 10.28 ±0.4% | 10.18 ±0.9% | 10.34 ±1.2% | 8.39 ±2.0% | – | 0.816 | 0.817 | 0.792 | – |
| parse_int | str::parse (Rust) | 10.27 ±1.0% | 10.16 ±0.9% | 10.32 ±0.8% | 6.80 ±1.7% | 6.56 ±1.1% | 0.662 | 0.663 | 0.653 | 0.648 |
| parse_double | strtod (C) | 14.96 ±1.9% | 15.03 ±0.9% | 14.67 ±1.0% | 89.62 ±2.8% | – | 5.99 | 6 | 6.08 | – |
| parse_double | from_chars (C++) | 14.73 ±1.3% | 14.95 ±1.1% | 14.56 ±1.7% | 14.23 ±1.5% | – | 0.966 | 0.955 | 0.963 | – |
| parse_double | str::parse (Rust) | 14.82 ±1.7% | 14.92 ±0.9% | 14.58 ±1.0% | 14.92 ±2.1% | 14.62 ±1.7% | 1.01 | 1.01 | 1.02 | 0.983 |
| rapidhash 16 bytes | rapidhash.h (C) | 0.90 ±1.5% | 0.90 ±1.3% | 0.90 ±1.5% | 0.95 ±1.7% | – | 1.06 | 1.05 | 1.04 | – |
| rapidhash 16 bytes | std::hash (C++) | 0.91 ±1.5% | 0.90 ±1.2% | 0.90 ±1.8% | 2.35 ±1.1% | – | 2.6 | 2.64 | 2.62 | – |
| rapidhash 16 bytes | foldhash (Rust) | 0.89 ±1.8% | 0.89 ±0.8% | 0.90 ±0.6% | 0.68 ±1.1% | 0.69 ±1.6% | 0.764 | 0.889 | 0.763 | 0.758 |
| rapidhash 4 KiB | rapidhash.h (C) | 113.30 ±1.3% | 112.68 ±1.2% | 112.88 ±1.4% | 103.54 ±2.3% | – | 0.914 | 0.983 | 0.914 | – |
| rapidhash 4 KiB | std::hash (C++) | 112.90 ±1.4% | 113.16 ±1.1% | 113.17 ±1.1% | 398.97 ±2.1% | – | 3.53 | 3.51 | 3.49 | – |
| rapidhash 4 KiB | foldhash (Rust) | 112.61 ±1.1% | 112.49 ±1.7% | 112.85 ±1.3% | 115.89 ±0.5% | 115.89 ±1.3% | 1.03 | 1.02 | 1.02 | 1.02 |
| siphash13 16 bytes | DefaultHasher (Rust) | 5.94 ±0.5% | 5.94 ±1.8% | 6.01 ±1.2% | 7.17 ±1.9% | 7.27 ±1.1% | 1.21 | 1.22 | 1.23 | 1.22 |
| crc32::update 4 KiB | zlib crc32 (C) | 56.91 ±0.8% | 56.98 ±5.1% | 60.00 ±1.0% | 756.70 ±1.9% | – | 13.3 | 13.5 | 12.6 | – |
| crc32::update 4 KiB | libdeflate (C) | 57.66 ±0.7% | 57.12 ±1.2% | 60.32 ±0.9% | 210.56 ±1.0% | – | 3.65 | 3.68 | 3.5 | – |
| crc32::update 4 KiB | crc32fast (Rust) | 57.35 ±1.2% | 57.23 ±1.0% | 60.65 ±1.1% | 69.59 ±0.8% | 70.53 ±0.7% | 1.21 | 1.23 | 1.18 | 1.24 |
| crc32::update 4 KiB | zlib-rs (Rust) | 57.40 ±1.3% | 57.42 ±1.0% | 60.35 ±0.5% | 211.38 ±0.6% | 211.21 ±1.4% | 3.68 | 3.74 | 3.5 | 3.7 |
| Map get, hit | unordered_map (C++) | 5.44 ±1.1% | 5.55 ±2.4% | 5.40 ±1.2% | 14.18 ±8.6% | – | 2.61 | 2.75 | 2.59 | – |
| Map get, hit | flat_hash_map (C++) | 5.48 ±1.6% | 5.58 ±1.9% | 5.42 ±0.7% | 10.21 ±2.8% | – | 1.86 | 1.91 | 2 | – |
| Map get, hit | HashMap SipHash (Rust) | 5.46 ±0.7% | 5.58 ±2.3% | 5.41 ±1.7% | 14.82 ±2.4% | 14.63 ±1.3% | 2.72 | 2.71 | 2.8 | 2.65 |
| Map get, hit | HashMap foldhash (Rust) | 5.48 ±3.6% | 5.56 ±1.5% | 5.41 ±1.9% | 5.50 ±1.2% | 5.59 ±2.0% | 1 | 1.01 | 1.01 | 1.01 |
| Map get, miss | unordered_map (C++) | 3.01 ±1.1% | 3.05 ±2.9% | 2.98 ±1.7% | 16.35 ±4.8% | – | 5.44 | 5.26 | 5.32 | – |
| Map get, miss | flat_hash_map (C++) | 3.04 ±1.7% | 3.11 ±2.8% | 2.97 ±1.6% | 7.03 ±1.5% | – | 2.31 | 2.38 | 2.33 | – |
| Map get, miss | HashMap SipHash (Rust) | 3.06 ±2.2% | 3.04 ±2.2% | 2.99 ±2.1% | 13.64 ±3.2% | 13.35 ±2.3% | 4.46 | 4.94 | 4.88 | 4.42 |
| Map get, miss | HashMap foldhash (Rust) | 2.98 ±1.0% | 3.06 ±1.9% | 2.94 ±2.2% | 2.72 ±1.3% | 2.95 ±1.5% | 0.911 | 0.913 | 0.948 | 0.957 |
| Map put 10000 u64 | unordered_map (C++) | 112376.91 ±0.4% | 113755.17 ±0.9% | 111892.72 ±0.7% | 385198.56 ±1.3% | – | 3.43 | 3.36 | 3.43 | – |
| Map put 10000 u64 | flat_hash_map (C++) | 112004.14 ±1.8% | 112879.62 ±2.4% | 113186.84 ±2.3% | 301928.17 ±1.3% | – | 2.7 | 2.64 | 2.62 | – |
| Map put 10000 u64 | HashMap SipHash (Rust) | 111917.36 ±1.4% | 113246.62 ±1.2% | 112161.66 ±1.7% | 251125.08 ±1.7% | 251774.94 ±1.1% | 2.24 | 2.23 | 2.22 | 2.24 |
| Map put 10000 u64 | HashMap foldhash (Rust) | 114914.84 ±1.7% | 113349.77 ±1.1% | 111550.35 ±1.5% | 106325.38 ±2.7% | 102826.36 ±2.0% | 0.925 | 0.911 | 0.914 | 0.926 |
| sort::sort 100000 ints | qsort (C) | 886255.94 ±2.2% | 881563.25 ±1.6% | 877237.81 ±0.8% | 6693250.00 ±1.6% | – | 7.55 | 7.67 | 7.63 | – |
| sort::sort 100000 ints | std::sort (C++) | 887281.00 ±1.7% | 883582.62 ±0.5% | 883487.56 ±1.7% | 3418992.00 ±1.6% | – | 3.85 | 3.86 | 3.89 | – |
| sort::sort 100000 ints | sort_unstable (Rust) | 875948.31 ±2.3% | 881719.44 ±0.7% | 886423.56 ±2.8% | 854840.56 ±1.3% | 860381.25 ±1.8% | 0.976 | 0.982 | 0.979 | 0.972 |
| validate 64 KiB ASCII | simdutf (C++) | 694.67 ±1.1% | 714.86 ±0.6% | 695.25 ±0.8% | 576.01 ±0.8% | – | 0.829 | 0.813 | 0.825 | – |
| validate 64 KiB ASCII | str::from_utf8 (Rust) | 693.19 ±2.3% | 713.65 ±0.5% | 696.21 ±2.0% | 1611.35 ±1.0% | 824.33 ±1.0% | 2.32 | 1.16 | 1.2 | 1.19 |
| validate 64 KiB Cyrillic | simdutf (C++) | 2749.54 ±0.6% | 2778.57 ±1.5% | 2709.85 ±1.0% | 3383.34 ±1.2% | – | 1.23 | 1.24 | 1.25 | – |
| validate 64 KiB Cyrillic | str::from_utf8 (Rust) | 2764.66 ±2.1% | 2755.13 ±1.1% | 2675.66 ±0.2% | 26009.16 ±1.5% | 25930.29 ±1.8% | 9.41 | 9.57 | 8.56 | 9.5 |
| count 64 KiB Cyrillic | simdutf (C++) | 822.17 ±2.1% | 835.32 ±1.5% | 821.54 ±1.3% | 425.25 ±2.0% | – | 0.517 | 0.522 | 0.525 | – |
| count 64 KiB Cyrillic | chars().count() (Rust) | 829.74 ±1.8% | 838.97 ±1.3% | 852.31 ±2.7% | 1684.05 ±1.0% | 1690.89 ±1.6% | 2.03 | 2.03 | 2 | 2.02 |
| find "the zebra" 64 KiB | memmem (C) | 6049.60 ±1.3% | 6089.45 ±2.2% | 5664.77 ±0.9% | 5962.87 ±1.1% | – | 0.986 | 0.993 | 1.05 | – |
| find "the zebra" 64 KiB | string_view::find (C++) | 6017.95 ±1.7% | 6098.73 ±1.1% | 5670.53 ±1.5% | 63238.69 ±2.1% | – | 10.5 | 10.5 | 11.6 | – |
| find "the zebra" 64 KiB | memchr::memmem (Rust) | 6028.13 ±1.6% | 6115.67 ±0.8% | 5660.66 ±1.7% | 792.21 ±1.2% | 867.70 ±0.5% | 0.131 | 0.137 | 0.145 | 0.142 |
| find "the zebra" 64 KiB | str::find (Rust) | 5984.60 ±2.1% | 6070.86 ±1.5% | 5693.25 ±1.8% | 24356.25 ±0.5% | 24420.67 ±0.7% | 4.07 | 4.07 | 4.31 | 4.01 |
| find "zebra" 64 KiB | memmem (C) | 411.80 ±2.2% | 412.92 ±0.4% | 413.37 ±2.4% | 6953.89 ±1.4% | – | 16.9 | 16.9 | 16.5 | – |
| find "zebra" 64 KiB | string_view::find (C++) | 409.98 ±0.8% | 413.55 ±0.4% | 414.09 ±1.9% | 417.44 ±2.2% | – | 1.02 | 0.994 | 0.984 | – |
| find "zebra" 64 KiB | memchr::memmem (Rust) | 408.89 ±0.8% | 412.26 ±1.3% | 409.27 ±0.8% | 801.87 ±1.1% | 910.29 ±1.7% | 1.96 | 2.01 | 2.02 | 2.22 |
| find "zebra" 64 KiB | str::find (Rust) | 410.76 ±1.1% | 410.79 ±1.8% | 407.33 ±1.2% | 7343.87 ±2.0% | 6720.31 ±1.5% | 17.9 | 16.1 | 20.8 | 16.4 |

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

- Hashing, sorting and finding "zebra" agree within 2% in both flag sets, `format_int` and `parse_double` within 3%,
  and map lookups and puts within 4%.
- Finding "the zebra" takes 5 to 7% less on clang 22 in both flag sets, on all four of its rows: 5,282.47 ns against
  5,678.95 beside `memmem` at default flags, 5,664.77 against 6,049.60 with `x86-64-v3`. At `-O3` it agrees with `-O2`
  within 2% in both sets.
- `format_double` takes 1 to 5% longer on clang 22 in both flag sets, on all four of its rows (16.56 ns against 16.00
  beside `zmij` at default flags, 17.35 against 16.52 beside `to_chars` with `x86-64-v3`); at default flags the
  smaller differences lie within the spreads.
- One flag set only: `parse_int` takes 6% longer on clang 22 at default flags, on all three of its rows (11.56 ns
  against 10.92 beside `strtoll`), and agrees within 2% with `x86-64-v3`.
- One flag set only: counting code points takes 8 to 9% longer on clang 22 at default flags, on both rows (830.55 ns
  against 765.34 beside simdutf), and agrees within 3% with `x86-64-v3`.
- One flag set only: CRC-32 takes 5 to 6% longer on clang 22 with `x86-64-v3`, on all four rows (60.00 ns against
  56.91 beside zlib's `crc32`), and agrees within 2% at default flags.
- One flag set only, and of `-O3` rather than clang 22: map hits take 35 to 37% longer at `-O3` than at `-O2` at
  default flags, on all four rows (7.41 ns against 5.46 beside `unordered_map`), and agree within 3% with `x86-64-v3`.
  Apart from those rows and the ASCII validation below, `-O3` agrees with `-O2` within 4% on every row in both sets.
- UTF-8 validation at default flags, std's portable code, shows code layout rather than a compiler. On the ASCII text
  the `-O2` run took 1,639.91 ns and the `Rust LLVM 20` run about 1,610 (817.97 ÷ 0.508), while the `-O3` run took
  3,214.73 and the clang 22 run 3,224.60: the same code, a different build. On the Cyrillic text the four runs agree within
  1%. With the `x86-64-v3` flags, where the SSSE3 and AVX2 code runs, they agree within 4% on both texts.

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

- On unchanged source, `memchr::memmem` is slower on LLVM 20 in both sets: 1,119.13 ns against 816.36 for "the zebra"
  at default flags, where the 1.97.1 archive took about 847 and 811 in the `-O3` and clang 22 runs, and 867.70 against
  792.21 with `x86-64-v3` (about 838 and 821 in those runs). "zebra" shows the same, 1,128.26 against 811.13 at default
  flags (about 841 and 813) and 910.29 against 801.87 with `x86-64-v3` (about 829 and 827). LLVM 20 lies 32 to 34%
  above the archive's range at default flags and 4 to 10% above it with `x86-64-v3`.
- `zmij`, `crc32fast`, `zlib-rs`, `DefaultHasher`, foldhash over 4 KiB, `str::parse` of an `f64`, `str::find` of
  "the zebra" and `chars().count()` agree within 2% of the range the 1.97.1 archive covers in its three runs, in both
  sets.
- One flag set only: `itoa`, unchanged, is 5% slower on LLVM 20 with `x86-64-v3` (4.91 ns against 4.60 to 4.68) and
  within the archive's range at default flags (4.60 against 4.51 to 4.60); `str::parse` of an `i64`, unchanged, is 3%
  faster on LLVM 20 with `x86-64-v3` (6.56 ns against 6.74 to 6.80) and within 2% of the range at default flags (6.59
  against 6.71 to 6.74).
- Of the rows whose source changed, `Display` is faster on 1.89 in both sets (13.85 ns against 14.78 to 15.08 at
  default flags, 13.91 against 14.78 to 14.87 with `x86-64-v3`), and the `HashMap` misses with foldhash are slower on
  1.89 in both sets (2.97 ns against 2.86 to 2.90 at default flags, 2.95 against 2.72 to 2.79 with `x86-64-v3`);
  `Debug`, `sort_unstable`, the `HashMap` puts with either hasher and its hits with either hasher agree within 2% of
  the range the 1.97.1 archive covers. Those differences belong to the library and the compiler together.
- Five rows move as much between runs of the same archive as between the toolchains, so they say nothing about LLVM.
  foldhash over 16 bytes took 0.69 ns in the `-O2` run at default flags, about 0.69 in the `-O3` run and 0.80 in the
  clang 22 run, where LLVM 20 took 0.68, and with `x86-64-v3` 0.68, about 0.79 and 0.69, where LLVM 20 took 0.69.
  `str::find` of "zebra" took 6,648.33 ns in the `-O2` run at default flags, about 7,180 and 8,520 in the other two,
  where LLVM 20 took 8,582.07, and with `x86-64-v3` 7,343.87, about 6,610 and 8,470, where LLVM 20 took 6,720.31.
  `str::from_utf8` of the ASCII text took 1,611.35 ns in the `-O2` run with `x86-64-v3` and about 828 and 835 in the
  other two, against 824.33 on LLVM 20, and about 822 to 849 in the three runs at default flags, against 817.97. Of the
  Cyrillic text it took about 22,630 to 26,350 ns in the three runs at default flags and 22,900 to 26,370 with
  `x86-64-v3`, against 25,659.50 and 25,930.29 on LLVM 20. The `HashMap` misses with SipHash took 13.97 ns in the
  `-O2` run at default flags and about 13.09 and 15.97 in the other two, against 15.10 on LLVM 20, and with
  `x86-64-v3` 13.64, about 15.02 and 14.59, against 13.35.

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
