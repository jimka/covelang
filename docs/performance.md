# How std compares

`make bench-compare` measures the standard library against the C library, C++, Rust and Zig doing the same work: sorting
100,000 ints, by `<`, by a comparator and stably, hash and ordered map lookups, inserts and walks, ordered ranges,
formatting and parsing numbers, hashing, CRC-32, UTF-8 validation and counting, substring search forwards and backwards,
finding any of a set of bytes, building strings, arena allocation and string copies, list insert, remove and extend,
binary heaps, a double-ended queue, bit-set operations, pushing to, indexing and walking a segmented list, and writing
lines to a file. Each
comparison sets one std function against one contender, timed by the same clock on the same inputs, and the table gives
both times and their ratio. The figures below are one run of it, pasted whole, but for the `sort::sort_with` rows, from
a later run the same day, the `Builder` and `Arena` rows, from two runs the next day, and the rows of ASCII with an é
every 1 KiB and of "tehn", from a run on 2026-12-07 at commit 61e15857, after plan `std-text-speed` changed
`utf8::validate` and `Str::find`, the `list` rows, from a run on 2026-12-07 at commit a7bd8928, after plan
`std-list-operations` added them, the `sort::sort_stable` rows, from a run on 2026-12-07 at commit 77d56624, after plan
`std-stable-sort` added them, the `FileWriter`, `File::write_line` and `Builder printf, FileWriter write` rows, from a
run on 2026-12-07 at commit 13a2fcd8, after plan `std-io-str` added them, and the `rfind` and `find any` rows, from a
run on 2026-12-07 at commit a8ab224d, after plan `std-string-additions` added them, and the `count` rows, from a run on
2026-12-07 at commit ecbb7c8b, after plan `std-utf8-count-speed` changed `utf8::count`, and the `Map walk` rows, from a
run on 2026-12-08 at commit cf0d8bdf, after plan `std-iteration-convention` added them, and the `Heap` rows, from a run
on 2026-12-08 at commit 6ee5c6a1, after plan `std-binary-heap` added them, and the `deque` rows, from a run on
2026-12-08 at commit 8876e2e0, after plan `std-ring-buffer` added them, and the `BitSet` rows, from a run on 2026-12-08
at commit 8be9aaa8, after plan `std-bit-set` added them, and the `SegmentedList` rows, from a run on 2026-12-08 at
commit 850c0583, after plan `std-segmented-list` added them, and the `OrderedMap` rows, from a run on 2026-12-09, after
plan `generic-ord-compare` changed their node search, each on the same machine and setup with its functions added.
The other validation and search rows predate plan `std-text-speed`, so they show std as it was before it.

## Results

- Measured 2026-12-06 at commit 83d7acd7 on AMD Ryzen 9 7900 12-Core Processor, Linux 6.18.58.1-microsoft-standard-WSL2.
- Cove: release profile (-O2, LTO, no asserts), and again compiled and linked at -O3 (the std -O3 columns), Ubuntu clang
  version 20.1.2 (0ubuntu1~24.04.3); and compiled by Ubuntu clang version 22.1.8
  (++20260714014902+ca7933e47d3a-1~exp1~20260714135019.80) (the std clang 22 columns). C++: Ubuntu clang version 20.1.2
  (0ubuntu1~24.04.3), -std=c++20 -O2, libstdc++ 13. Rust: rustc 1.97.1 (LLVM 22.1.6), and rustc 1.89.0 (LLVM 20.1.7) for
  the Rust LLVM 20 columns; opt-level 3, fat LTO, one codegen unit. Zig: zig 0.17.1 (LLVM 22.1.8), ReleaseFast (LLVM's
  -O3 pipeline, no safety checks), its standard library compiled from source with the loops, std.heap.c_allocator.
- Libraries: glibc 2.39, zlib 1.3, libdeflate 1.19, simdutf 9.5.1, Abseil 20220623, {fmt} 9.1.0, rapidhash.h at 1ae7842f; crates
  bumpalo 3.20.4 (in the `Arena` rows' run), crc32fast 1.5.2, foldhash 0.2.0, itoa 1.0.18, memchr 2.8.3, zlib-rs 0.6.8, zmij 1.0.23.
- default: no target flags, -mcpu=baseline for Zig. x86-64-v3: -march=x86-64-v3 -mpclmul (Cove, C++), -C
  target-cpu=x86-64-v3 -C target-feature=+pclmulqdq (Rust), -mcpu=x86_64_v3+pclmul (Zig).
- Each figure: ns per operation, std::bench's median of 21 samples ± half the interquartile range. std is measured anew
  in each pair, its samples interleaved with the contender's. Ratio: the contender's time ÷ std's; above 1, std is
  faster.

default

| Work | Contender | std | std -O3 | std clang 22 | Contender | Rust LLVM 20 | Ratio | Ratio -O3 | Ratio clang 22 | Ratio Rust LLVM 20 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Arena make, 16-byte node | bump allocator (C) | 0.63 ±1.7% | 0.64 ±2.6% | 0.64 ±1.1% | 0.85 ±1.3% | – | 1.34 | 1.35 | 1.33 | – |
| Arena make, 16-byte node | pmr::monotonic_buffer_resource (C++) | 0.64 ±3.7% | 0.63 ±2.6% | 0.63 ±2.2% | 2.32 ±0.9% | – | 3.65 | 3.7 | 3.67 | – |
| Arena make, 16-byte node | bumpalo Bump::alloc (Rust) | 0.63 ±1.1% | 0.63 ±1.0% | 0.63 ±0.6% | 0.64 ±1.6% | 0.64 ±1.5% | 1.02 | 1 | 1.01 | 0.978 |
| Arena make, 16-byte node | FixedBufferAllocator (Zig) | 0.63 ±1.9% | 0.64 ±9.2% | 0.63 ±1.0% | 1.37 ±0.3% | – | 2.16 | 2.14 | 2.24 | – |
| Arena make, 16-byte node | ArenaAllocator (Zig) | 0.63 ±1.7% | 0.63 ±1.8% | 0.63 ±1.3% | 4.05 ±1.2% | – | 6.4 | 6.41 | 6.86 | – |
| Arena copy_str, identifier | bump allocator and memcpy (C) | 2.81 ±2.6% | 2.76 ±0.8% | 3.01 ±1.0% | 3.04 ±2.5% | – | 1.08 | 1.09 | 0.867 | – |
| Arena copy_str, identifier | monotonic_buffer_resource, memcpy (C++) | 2.81 ±2.5% | 2.76 ±0.6% | 3.01 ±1.6% | 4.82 ±1.0% | – | 1.71 | 1.68 | 1.56 | – |
| Arena copy_str, identifier | bumpalo alloc_str (Rust) | 2.81 ±1.3% | 2.78 ±1.0% | 3.07 ±2.8% | 2.81 ±1.7% | 2.79 ±2.1% | 1 | 0.936 | 0.867 | 1.01 |
| Arena copy_str, identifier | FixedBufferAllocator dupe (Zig) | 2.78 ±1.8% | 2.78 ±2.7% | 2.98 ±2.5% | 4.21 ±1.8% | – | 1.51 | 1.42 | 1.28 | – |
| Arena copy_str, identifier | ArenaAllocator dupe (Zig) | 2.81 ±2.8% | 2.79 ±1.1% | 3.02 ±2.7% | 6.30 ±1.5% | – | 2.24 | 2.07 | 1.93 | – |
| Builder append, line | absl::StrAppend (C++) | 11.48 ±2.3% | 11.43 ±1.8% | 11.50 ±1.5% | 29.94 ±1.5% | – | 2.61 | 2.6 | 2.64 | – |
| Builder append, line | std::string += (C++) | 11.44 ±3.7% | 11.74 ±2.7% | 11.51 ±2.1% | 19.49 ±2.1% | – | 1.7 | 1.7 | 1.74 | – |
| Builder append, line | push_str with itoa (Rust) | 11.47 ±2.5% | 11.49 ±0.6% | 11.68 ±2.2% | 13.62 ±1.1% | 14.06 ±0.8% | 1.19 | 1.19 | 1.19 | 1.22 |
| Builder append, line | reserved appendSlice (Zig) | 11.60 ±1.7% | 11.58 ±1.3% | 11.58 ±0.6% | 15.09 ±1.8% | – | 1.3 | 1.35 | 1.41 | – |
| Builder printf, line | snprintf (C) | 31.19 ±1.8% | 30.52 ±1.8% | 31.64 ±1.6% | 62.48 ±1.7% | – | 2 | 2.06 | 1.99 | – |
| Builder printf, line | fmt::format_to (C++) | 32.31 ±8.6% | 30.51 ±4.7% | 31.42 ±7.7% | 69.51 ±2.2% | – | 2.15 | 2.28 | 2.3 | – |
| Builder printf, line | write! (Rust) | 32.37 ±0.6% | 29.98 ±5.0% | 31.41 ±2.2% | 37.85 ±0.9% | 38.25 ±2.3% | 1.17 | 1.3 | 1.25 | 1.22 |
| Builder printf, line | ArrayList.print (Zig) | 31.11 ±1.9% | 30.17 ±2.0% | 31.13 ±1.9% | 16.95 ±0.7% | – | 0.545 | 0.577 | 0.534 | – |
| Builder over char[256], line | fresh memory_buffer (C++) | 11.70 ±1.1% | 11.88 ±1.7% | 11.84 ±1.3% | 69.39 ±1.6% | – | 5.93 | 5.93 | 6.07 | – |
| Builder over char[256], line | fresh String (Rust) | 11.84 ±1.5% | 11.76 ±1.7% | 11.77 ±0.8% | 76.85 ±1.2% | 79.23 ±1.4% | 6.49 | 6.42 | 6.38 | 6.74 |
| Builder over char[256], line | ArrayList over [256]u8 (Zig) | 11.90 ±0.7% | 11.89 ±1.8% | 12.05 ±2.1% | 14.85 ±0.6% | – | 1.25 | 1.34 | 1.36 | – |
| Builder append, 1000 lines | absl::StrAppend (C++) | 12595.43 ±2.1% | 12254.31 ±1.7% | 13274.02 ±1.8% | 53322.86 ±1.8% | – | 4.23 | 4.31 | 4.01 | – |
| Builder append, 1000 lines | std::string += (C++) | 12845.53 ±1.7% | 12395.58 ±1.6% | 13318.74 ±2.7% | 30376.71 ±1.5% | – | 2.36 | 2.5 | 2.29 | – |
| Builder append, 1000 lines | push_str with itoa (Rust) | 12840.83 ±1.5% | 12331.71 ±1.0% | 13453.80 ±1.3% | 13826.47 ±1.6% | 14630.64 ±2.0% | 1.08 | 1.17 | 1.04 | 1.11 |
| Builder append, 1000 lines | reserved appendSlice (Zig) | 12701.13 ±1.0% | 12561.14 ±2.7% | 13495.43 ±2.0% | 15314.01 ±2.2% | – | 1.21 | 1.21 | 1.08 | – |
| Builder printf, 1000 lines | fmt::format_to (C++) | 32976.12 ±1.4% | 34229.21 ±2.0% | 33440.22 ±2.2% | 86105.73 ±1.5% | – | 2.61 | 2.63 | 2.7 | – |
| Builder printf, 1000 lines | write! (Rust) | 33416.11 ±1.8% | 34671.60 ±1.3% | 33991.59 ±1.4% | 40873.64 ±2.0% | 43136.74 ±1.5% | 1.22 | 1.22 | 1.22 | 1.27 |
| Builder printf, 1000 lines | ArrayList.print (Zig) | 34170.01 ±1.7% | 34480.75 ±1.5% | 33949.19 ±1.4% | 28084.82 ±2.5% | – | 0.822 | 0.756 | 0.787 | – |
| format_int | snprintf %lld (C) | 6.05 ±1.3% | 6.08 ±2.3% | 6.06 ±3.5% | 27.60 ±1.6% | – | 4.56 | 4.69 | 4.79 | – |
| format_int | to_chars (C++) | 5.95 ±0.7% | 6.14 ±1.6% | 6.04 ±1.7% | 6.55 ±1.9% | – | 1.1 | 1.1 | 1.09 | – |
| format_int | itoa (Rust) | 5.95 ±1.8% | 6.18 ±2.0% | 6.06 ±1.1% | 4.81 ±1.7% | 4.88 ±0.8% | 0.809 | 0.772 | 0.816 | 0.819 |
| format_int | Display (Rust) | 6.14 ±1.7% | 6.17 ±1.5% | 6.09 ±1.4% | 16.19 ±1.4% | 14.98 ±1.3% | 2.64 | 2.68 | 2.64 | 2.48 |
| format_int | fmt.printInt (Zig) | 6.09 ±1.4% | 6.13 ±2.4% | 5.95 ±0.8% | 7.34 ±0.8% | – | 1.21 | 1.2 | 1.22 | – |
| format_double | snprintf %.17g (C) | 17.31 ±2.6% | 17.67 ±1.7% | 17.42 ±1.3% | 330.31 ±2.5% | – | 19.1 | 18.9 | 18.8 | – |
| format_double | to_chars (C++) | 17.08 ±2.5% | 17.74 ±1.6% | 17.48 ±1.2% | 27.98 ±2.4% | – | 1.64 | 1.57 | 1.58 | – |
| format_double | zmij (Rust) | 16.72 ±1.3% | 17.87 ±1.0% | 17.36 ±1.3% | 15.08 ±1.5% | 15.32 ±1.8% | 0.902 | 0.872 | 0.886 | 0.896 |
| format_double | Debug (Rust) | 17.24 ±3.1% | 18.14 ±3.3% | 17.26 ±1.2% | 71.39 ±2.1% | 71.39 ±0.5% | 4.14 | 4.18 | 4.35 | 4.16 |
| format_double | fmt.float.render (Zig) | 17.33 ±1.6% | 17.74 ±1.1% | 17.30 ±1.0% | 25.64 ±2.4% | – | 1.48 | 1.44 | 1.45 | – |
| parse_int | strtoll (C) | 11.83 ±1.3% | 12.44 ±4.0% | 12.24 ±1.4% | 12.92 ±2.1% | – | 1.09 | 1.08 | 1.04 | – |
| parse_int | from_chars (C++) | 11.96 ±1.7% | 12.24 ±4.6% | 12.12 ±0.7% | 9.05 ±1.8% | – | 0.756 | 0.746 | 0.717 | – |
| parse_int | str::parse (Rust) | 11.89 ±2.5% | 12.01 ±1.8% | 12.24 ±2.4% | 7.34 ±2.3% | 6.89 ±0.8% | 0.618 | 0.616 | 0.581 | 0.598 |
| parse_int | fmt.parseInt (Zig) | 11.32 ±1.9% | 11.79 ±1.3% | 12.45 ±2.3% | 9.31 ±2.2% | – | 0.822 | 0.807 | 0.764 | – |
| parse_double | strtod (C) | 15.91 ±2.0% | 16.41 ±2.5% | 15.46 ±2.6% | 97.05 ±2.5% | – | 6.1 | 6.17 | 6.3 | – |
| parse_double | from_chars (C++) | 16.19 ±0.8% | 16.61 ±2.6% | 15.84 ±1.3% | 15.60 ±2.0% | – | 0.964 | 0.93 | 0.97 | – |
| parse_double | str::parse (Rust) | 16.12 ±1.7% | 16.51 ±4.4% | 16.55 ±3.5% | 16.21 ±1.2% | 15.75 ±1.6% | 1.01 | 0.984 | 1.05 | 0.981 |
| parse_double | fmt.parseFloat (Zig) | 16.07 ±1.8% | 16.35 ±2.6% | 15.60 ±1.4% | 19.55 ±1.4% | – | 1.22 | 1.18 | 1.22 | – |
| rapidhash 16 bytes | rapidhash.h (C) | 1.00 ±1.7% | 0.99 ±1.8% | 0.99 ±1.4% | 1.06 ±1.3% | – | 1.06 | 1.08 | 1.07 | – |
| rapidhash 16 bytes | std::hash (C++) | 1.00 ±1.3% | 1.00 ±1.4% | 1.01 ±0.9% | 2.55 ±1.5% | – | 2.56 | 2.55 | 2.54 | – |
| rapidhash 16 bytes | foldhash (Rust) | 1.00 ±1.1% | 1.01 ±1.2% | 1.01 ±1.2% | 0.75 ±1.7% | 0.74 ±1.2% | 0.75 | 0.845 | 0.741 | 0.744 |
| rapidhash 16 bytes | XxHash3 (Zig) | 0.99 ±1.2% | 0.99 ±0.9% | 1.00 ±1.2% | 1.47 ±2.1% | – | 1.49 | 1.49 | 1.48 | – |
| rapidhash 4 KiB | rapidhash.h (C) | 116.74 ±0.7% | 120.83 ±1.5% | 120.60 ±1.2% | 112.71 ±0.6% | – | 0.965 | 0.97 | 0.966 | – |
| rapidhash 4 KiB | std::hash (C++) | 118.91 ±1.9% | 122.90 ±1.8% | 124.59 ±1.7% | 423.70 ±3.1% | – | 3.56 | 3.51 | 3.42 | – |
| rapidhash 4 KiB | foldhash (Rust) | 123.09 ±1.6% | 121.72 ±2.6% | 125.59 ±1.8% | 119.08 ±1.7% | 119.42 ±1.2% | 0.967 | 0.979 | 0.947 | 0.985 |
| rapidhash 4 KiB | Wyhash (Zig) | 121.10 ±2.7% | 120.08 ±1.8% | 121.08 ±1.9% | 126.46 ±1.5% | – | 1.04 | 1.04 | 1.03 | – |
| siphash13 16 bytes | DefaultHasher (Rust) | 6.58 ±2.0% | 6.42 ±0.8% | 6.50 ±1.0% | 7.55 ±1.6% | 7.71 ±1.2% | 1.15 | 1.14 | 1.22 | 1.2 |
| siphash13 16 bytes | SipHash64(1, 3) (Zig) | 6.49 ±1.3% | 6.59 ±4.2% | 6.67 ±4.2% | 10.93 ±1.8% | – | 1.69 | 1.65 | 1.64 | – |
| crc32::update 4 KiB | zlib crc32 (C) | 71.44 ±2.7% | 70.13 ±3.3% | 69.94 ±2.3% | 832.02 ±2.3% | – | 11.6 | 11.8 | 11.8 | – |
| crc32::update 4 KiB | libdeflate (C) | 75.37 ±5.0% | 74.21 ±1.5% | 73.67 ±1.6% | 267.48 ±2.9% | – | 3.55 | 3.6 | 3.65 | – |
| crc32::update 4 KiB | crc32fast (Rust) | 74.16 ±2.2% | 74.42 ±7.5% | 72.52 ±8.2% | 89.57 ±0.9% | 78.02 ±10.4% | 1.21 | 1.16 | 1.26 | 1.19 |
| crc32::update 4 KiB | zlib-rs (Rust) | 64.31 ±2.9% | 61.64 ±1.1% | 61.54 ±0.9% | 237.90 ±6.2% | 225.73 ±3.1% | 3.7 | 3.67 | 3.7 | 3.6 |
| crc32::update 4 KiB | hash.Crc32 (Zig) | 64.06 ±1.6% | 61.09 ±2.8% | 61.46 ±1.3% | 7040.78 ±1.1% | – | 110 | 114 | 114 | – |
| Heap push+pop 100000 ints | priority_queue (C++) | 2832721.50 ±0.7% | 2837503.25 ±2.4% | 2869923.50 ±2.5% | 5271545.00 ±1.3% | – | 1.86 | 1.88 | 1.91 | – |
| Heap push+pop 100000 ints | BinaryHeap (Rust) | 2887193.50 ±2.1% | 2812758.50 ±3.1% | 2919977.75 ±3.4% | 3401951.75 ±1.7% | 3420258.50 ±1.8% | 1.18 | 1.19 | 1.18 | 1.15 |
| Heap push+pop 100000 ints | PriorityQueue (Zig) | 2841740.00 ±1.0% | 2840812.00 ±4.2% | 2962070.50 ±2.9% | 5140586.00 ±2.2% | – | 1.81 | 1.8 | 1.75 | – |
| Heap push+pop 100000 records | priority_queue (C++) | 4867208.50 ±4.2% | 4818529.50 ±6.5% | 4650804.50 ±2.1% | 7662952.00 ±3.0% | – | 1.57 | 1.57 | 1.62 | – |
| Heap push+pop 100000 records | BinaryHeap (Rust) | 4765892.75 ±3.7% | 4688012.00 ±3.4% | 4553240.75 ±1.8% | 6256281.50 ±2.1% | 6222594.00 ±1.8% | 1.31 | 1.33 | 1.37 | 1.36 |
| Heap push+pop 100000 records | PriorityQueue (Zig) | 4582791.25 ±0.9% | 4647420.00 ±2.6% | 4554994.50 ±1.5% | 7650185.00 ±2.0% | – | 1.67 | 1.68 | 1.68 | – |
| Heap hold 1000 pairs | priority_queue (C++) | 145155.67 ±4.8% | 147976.43 ±2.1% | 149558.57 ±2.4% | 344970.47 ±2.6% | – | 2.38 | 2.29 | 2.25 | – |
| Heap hold 1000 pairs | BinaryHeap (Rust) | 142909.49 ±2.3% | 149577.70 ±3.0% | 145301.97 ±3.4% | 156326.27 ±2.5% | 154602.74 ±6.5% | 1.09 | 1.03 | 1.1 | 1.04 |
| Heap hold 1000 pairs | PriorityQueue (Zig) | 145137.61 ±5.2% | 144425.05 ±2.7% | 146354.98 ±1.4% | 338927.09 ±1.3% | – | 2.34 | 2.33 | 2.32 | – |
| Heap hold 100000 pairs | priority_queue (C++) | 38241550.00 ±2.3% | 37777528.00 ±3.2% | 38137079.00 ±4.8% | 64622097.00 ±1.1% | – | 1.69 | 1.72 | 1.69 | – |
| Heap hold 100000 pairs | BinaryHeap (Rust) | 37721746.00 ±3.4% | 37198846.00 ±1.4% | 38077418.00 ±2.5% | 57445952.00 ±3.1% | 56446168.00 ±1.6% | 1.52 | 1.55 | 1.49 | 1.47 |
| Heap hold 100000 pairs | PriorityQueue (Zig) | 37817519.00 ±1.9% | 36867381.00 ±1.6% | 38067786.00 ±5.5% | 67030450.00 ±1.6% | – | 1.77 | 1.8 | 1.76 | – |
| deque steady 1000 ints | ring buffer (C) | 0.71 ±1.2% | 0.71 ±1.7% | 0.70 ±2.3% | 0.87 ±1.8% | – | 1.24 | 1.23 | 1.25 | – |
| deque steady 1000 ints | std::deque (C++) | 0.71 ±3.7% | 0.71 ±1.8% | 0.70 ±2.8% | 1.39 ±2.6% | – | 1.96 | 1.88 | 1.93 | – |
| deque steady 1000 ints | VecDeque (Rust) | 0.71 ±1.6% | 0.70 ±2.7% | 0.72 ±2.2% | 1.42 ±1.0% | 1.44 ±1.8% | 2.02 | 2.02 | 2.01 | 2.08 |
| deque steady 1000 ints | Deque (Zig) | 0.70 ±2.2% | 0.71 ±3.0% | 0.71 ±3.2% | 2.32 ±1.1% | – | 3.3 | 3.25 | 3.26 | – |
| deque push_back 100000 ints | ring buffer (C) | 31181.72 ±2.4% | 31293.67 ±2.3% | 31207.20 ±1.8% | 44923.85 ±2.8% | – | 1.44 | 1.44 | 1.43 | – |
| deque push_back 100000 ints | std::deque (C++) | 31132.46 ±2.2% | 31528.25 ±2.4% | 31352.70 ±2.5% | 75758.34 ±1.6% | – | 2.43 | 2.45 | 2.46 | – |
| deque push_back 100000 ints | VecDeque (Rust) | 31150.72 ±2.2% | 30582.53 ±1.3% | 31685.85 ±3.1% | 45510.37 ±2.5% | 46991.52 ±3.9% | 1.46 | 1.47 | 1.48 | 1.5 |
| deque push_back 100000 ints | Deque (Zig) | 30673.38 ±1.5% | 30868.43 ±2.8% | 31297.17 ±2.2% | 84498.09 ±2.5% | – | 2.75 | 2.64 | 3.14 | – |
| deque push_front 100000 ints | ring buffer (C) | 41412.56 ±1.8% | 41594.09 ±2.4% | 41678.86 ±2.1% | 50107.29 ±1.3% | – | 1.21 | 1.23 | 1.25 | – |
| deque push_front 100000 ints | std::deque (C++) | 45280.05 ±1.8% | 45460.55 ±2.6% | 47230.36 ±2.7% | 70462.93 ±2.0% | – | 1.56 | 1.58 | 1.57 | – |
| deque push_front 100000 ints | VecDeque (Rust) | 44943.96 ±2.9% | 45457.45 ±2.0% | 47279.75 ±3.4% | 65261.84 ±2.0% | 67484.80 ±2.0% | 1.45 | 1.47 | 1.42 | 1.49 |
| deque push_front 100000 ints | Deque (Zig) | 45956.56 ±2.6% | 45719.27 ±1.9% | 45655.12 ±2.1% | 77445.23 ±3.0% | – | 1.69 | 1.68 | 1.65 | – |
| deque reads in 100000 ints | ring buffer (C) | 0.45 ±2.0% | 0.48 ±1.6% | 0.45 ±2.0% | 0.44 ±2.0% | – | 0.983 | 0.957 | 0.993 | – |
| deque reads in 100000 ints | std::deque (C++) | 0.43 ±2.2% | 0.46 ±1.5% | 0.46 ±1.8% | 0.87 ±3.3% | – | 2.03 | 1.98 | 1.9 | – |
| deque reads in 100000 ints | VecDeque (Rust) | 0.45 ±2.8% | 0.45 ±2.4% | 0.46 ±1.6% | 0.64 ±5.1% | 0.65 ±1.8% | 1.42 | 1.43 | 1.39 | 1.48 |
| deque reads in 100000 ints | Deque (Zig) | 0.43 ±1.9% | 0.46 ±3.1% | 0.46 ±1.5% | 0.49 ±2.9% | – | 1.13 | 1.08 | 1.09 | – |
| BitSet insert 1M random | std::bitset (C++) | 526550.00 ±1.6% | 541348.00 ±1.5% | 543216.00 ±1.8% | 541957.62 ±1.5% | – | 1.03 | 0.99 | 0.997 | – |
| BitSet insert 1M random | bit-set (Rust) | 522686.38 ±1.9% | 528734.28 ±1.6% | 522980.81 ±1.3% | 548145.31 ±1.3% | 559504.12 ±1.3% | 1.05 | 1.05 | 1.07 | 1.07 |
| BitSet insert 1M random | DynamicBitSet (Zig) | 524502.34 ±2.0% | 521312.94 ±1.3% | 524203.53 ±1.8% | 587201.41 ±1.1% | – | 1.12 | 1.1 | 1.09 | – |
| BitSet contains 1M random | std::bitset (C++) | 364167.12 ±1.0% | 371196.69 ±3.4% | 368699.06 ±4.2% | 362573.12 ±0.8% | – | 0.996 | 0.996 | 1 | – |
| BitSet contains 1M random | bit-set (Rust) | 361998.00 ±1.4% | 364638.62 ±1.8% | 369448.81 ±2.1% | 552009.50 ±1.2% | 546709.06 ±2.0% | 1.52 | 1.52 | 1.52 | 1.5 |
| BitSet contains 1M random | DynamicBitSet (Zig) | 365727.75 ±1.8% | 368683.41 ±1.9% | 364976.44 ±0.9% | 370228.62 ±1.8% | – | 1.01 | 0.986 | 1.02 | – |
| BitSet union 1M bits | std::bitset (C++) | 2117.98 ±2.0% | 2108.77 ±1.6% | 2117.16 ±2.2% | 2580.20 ±1.7% | – | 1.22 | 1.22 | 1.22 | – |
| BitSet union 1M bits | bit-set (Rust) | 2100.66 ±1.2% | 2125.75 ±2.3% | 2081.72 ±1.3% | 6921.00 ±4.6% | 13045.81 ±1.5% | 3.29 | 3.24 | 3.27 | 6.23 |
| BitSet union 1M bits | DynamicBitSet (Zig) | 2079.39 ±0.8% | 2094.08 ±1.7% | 2137.20 ±2.6% | 3635.20 ±1.7% | – | 1.75 | 1.74 | 1.75 | – |
| BitSet count 1M bits | std::bitset (C++) | 898.94 ±2.5% | 896.47 ±1.4% | 904.51 ±2.6% | 6328.28 ±2.3% | – | 7.04 | 6.83 | 6.73 | – |
| BitSet count 1M bits | bit-set (Rust) | 894.70 ±2.2% | 894.57 ±1.8% | 933.83 ±3.2% | 6234.49 ±5.1% | 6258.79 ±3.0% | 6.97 | 6.86 | 6.99 | 6.83 |
| BitSet count 1M bits | DynamicBitSet (Zig) | 884.03 ±2.1% | 874.16 ±0.7% | 909.05 ±2.7% | 16043.12 ±3.9% | – | 18.1 | 18.1 | 17.5 | – |
| BitSet walk 1% of 1M | std::bitset (C++) | 12594.99 ±3.2% | 14336.23 ±4.0% | 12410.81 ±3.2% | 23512.32 ±1.9% | – | 1.87 | 1.68 | 1.92 | – |
| BitSet walk 1% of 1M | bit-set (Rust) | 12250.19 ±0.9% | 14262.03 ±1.1% | 12759.06 ±2.9% | 12081.91 ±3.3% | 13710.63 ±3.2% | 0.986 | 0.836 | 0.923 | 0.973 |
| BitSet walk 1% of 1M | DynamicBitSet (Zig) | 12317.25 ±4.2% | 14129.87 ±1.4% | 12792.97 ±3.3% | 14238.00 ±3.1% | – | 1.16 | 0.98 | 1.11 | – |
| BitSet walk 50% of 1M | std::bitset (C++) | 306656.41 ±1.0% | 315071.67 ±1.4% | 340065.31 ±2.1% | 1185483.69 ±1.3% | – | 3.87 | 3.79 | 3.49 | – |
| BitSet walk 50% of 1M | bit-set (Rust) | 312338.97 ±1.6% | 314527.14 ±1.3% | 338932.28 ±0.6% | 272030.91 ±2.0% | 285540.77 ±1.9% | 0.871 | 0.876 | 0.804 | 0.876 |
| BitSet walk 50% of 1M | DynamicBitSet (Zig) | 309593.75 ±1.6% | 316996.16 ±2.8% | 343979.50 ±2.8% | 275056.70 ±1.5% | – | 0.888 | 0.891 | 0.798 | – |
| FileWriter, 8 writes a line | BufWriter::write_all (Rust) | 11.40 ±1.5% | 11.74 ±3.5% | 12.30 ±3.6% | 11.26 ±1.8% | 11.58 ±1.9% | 0.987 | 0.952 | 0.989 | 0.964 |
| FileWriter, 8 writes a line | std::ofstream << (C++) | 11.60 ±2.8% | 12.77 ±4.8% | 12.38 ±3.0% | 61.85 ±1.7% | – | 5.33 | 5.06 | 5.06 | – |
| FileWriter, 8 writes a line | fwrite per piece (C) | 11.58 ±1.9% | 12.16 ±5.4% | 12.11 ±3.3% | 46.42 ±1.7% | – | 4.01 | 3.94 | 3.87 | – |
| FileWriter, 8 writes a line | File.Writer writeAll (Zig) | 11.56 ±2.2% | 11.77 ±2.9% | 12.12 ±3.5% | 16.56 ±2.2% | – | 1.43 | 1.45 | 1.45 | – |
| FileWriter, a line and a newline | BufWriter::write_all twice (Rust) | 3.81 ±1.4% | 3.70 ±2.1% | 4.14 ±0.9% | 3.74 ±1.4% | 3.32 ±2.0% | 0.982 | 0.97 | 0.833 | 0.891 |
| FileWriter, a line and a newline | std::ofstream << (C++) | 3.80 ±1.0% | 3.72 ±1.3% | 4.15 ±1.3% | 13.75 ±0.8% | – | 3.62 | 3.65 | 3.3 | – |
| FileWriter, a line and a newline | fputs and fputc (C) | 3.77 ±0.9% | 3.66 ±2.4% | 4.16 ±1.8% | 17.38 ±1.0% | – | 4.61 | 4.87 | 4.37 | – |
| FileWriter, a line and a newline | File.Writer writeAll (Zig) | 3.77 ±0.8% | 3.68 ±1.6% | 4.12 ±3.1% | 4.13 ±1.4% | – | 1.1 | 1.08 | 1.01 | – |
| File::write_line, a line | fputs and fputc (C) | 15.83 ±1.6% | 15.67 ±2.2% | 15.99 ±2.7% | 17.11 ±1.5% | – | 1.08 | 1.12 | 1.11 | – |
| Builder printf, FileWriter write | write! on a BufWriter (Rust) | 32.01 ±1.7% | 32.41 ±1.7% | 30.77 ±2.1% | 40.54 ±1.7% | 38.58 ±2.4% | 1.27 | 1.19 | 1.33 | 1.22 |
| Builder printf, FileWriter write | fmt::print to a FILE (C++) | 32.72 ±2.3% | 33.09 ±1.6% | 31.68 ±5.0% | 66.91 ±1.2% | – | 2.05 | 2.03 | 2.15 | – |
| Builder printf, FileWriter write | fprintf (C) | 32.63 ±1.1% | 32.53 ±3.0% | 31.23 ±4.5% | 72.64 ±0.6% | – | 2.23 | 2.26 | 2.38 | – |
| Builder printf, FileWriter write | File.Writer print (Zig) | 31.92 ±1.5% | 32.98 ±4.3% | 30.92 ±2.9% | 18.94 ±1.7% | – | 0.593 | 0.569 | 0.626 | – |
| list insert, remove 1000 ints | std::vector (C++) | 38.05 ±1.2% | 38.37 ±1.6% | 37.26 ±1.4% | 39.03 ±1.4% | – | 1.03 | 1.03 | 1.02 | – |
| list insert, remove 1000 ints | Vec (Rust) | 38.59 ±3.2% | 39.18 ±4.1% | 38.47 ±1.5% | 39.46 ±4.2% | 38.81 ±3.6% | 1.02 | 1.02 | 1 | 1.03 |
| list insert, remove 1000 ints | ArrayList (Zig) | 38.35 ±2.0% | 38.47 ±4.7% | 37.62 ±0.9% | 38.48 ±1.8% | – | 1 | 1.01 | 1.01 | – |
| list extend 8 to 4096 ints | std::vector (C++) | 1189.17 ±1.8% | 1119.27 ±1.2% | 1089.19 ±1.5% | 2109.91 ±0.9% | – | 1.77 | 1.8 | 1.92 | – |
| list extend 8 to 4096 ints | Vec (Rust) | 1203.13 ±2.5% | 1108.20 ±1.4% | 1092.32 ±1.1% | 1098.92 ±1.4% | 898.16 ±1.3% | 0.913 | 0.911 | 0.947 | 0.756 |
| list extend 8 to 4096 ints | ArrayList (Zig) | 1191.47 ±1.6% | 1090.81 ±1.3% | 1095.62 ±1.2% | 1095.67 ±1.9% | – | 0.92 | 1.01 | 1 | – |
| Map get, hit | unordered_map (C++) | 6.06 ±1.2% | 5.95 ±2.7% | 6.38 ±10.0% | 16.49 ±7.4% | – | 2.72 | 2.74 | 2.75 | – |
| Map get, hit | flat_hash_map (C++) | 6.13 ±4.4% | 6.00 ±2.4% | 5.87 ±3.3% | 12.64 ±4.5% | – | 2.06 | 2 | 1.94 | – |
| Map get, hit | HashMap SipHash (Rust) | 6.13 ±2.3% | 6.08 ±2.0% | 6.11 ±5.4% | 17.18 ±5.4% | 16.53 ±3.8% | 2.8 | 2.8 | 2.88 | 2.77 |
| Map get, hit | HashMap foldhash (Rust) | 6.06 ±2.8% | 5.93 ±2.1% | 5.96 ±4.3% | 6.07 ±2.3% | 5.91 ±1.0% | 1 | 1.04 | 1.02 | 0.991 |
| Map get, hit | StringHashMap (Zig) | 5.88 ±1.6% | 5.91 ±2.5% | 6.22 ±10.9% | 6.16 ±2.9% | – | 1.05 | 1.06 | 1.14 | – |
| Map get, miss | unordered_map (C++) | 3.28 ±2.3% | 3.29 ±1.9% | 3.29 ±3.6% | 17.13 ±7.4% | – | 5.23 | 5.22 | 5.3 | – |
| Map get, miss | flat_hash_map (C++) | 3.42 ±3.6% | 3.32 ±3.6% | 3.33 ±3.5% | 8.02 ±3.9% | – | 2.35 | 2.22 | 2.29 | – |
| Map get, miss | HashMap SipHash (Rust) | 3.48 ±2.9% | 3.39 ±3.4% | 3.35 ±5.6% | 14.63 ±2.7% | 15.72 ±2.0% | 4.2 | 4.95 | 3.97 | 4.7 |
| Map get, miss | HashMap foldhash (Rust) | 3.41 ±3.2% | 3.27 ±2.4% | 3.31 ±5.8% | 3.14 ±2.6% | 3.16 ±1.3% | 0.92 | 0.937 | 0.928 | 0.952 |
| Map get, miss | StringHashMap (Zig) | 3.31 ±1.4% | 3.29 ±2.7% | 3.74 ±6.2% | 6.03 ±3.8% | – | 1.82 | 1.9 | 2.37 | – |
| Map walk 10000 | unordered_map (C++) | 5918.34 ±1.5% | 5844.58 ±1.6% | 6159.79 ±0.6% | 26912.79 ±1.8% | – | 4.55 | 4.77 | 4.33 | – |
| Map walk 10000 | flat_hash_map (C++) | 5822.87 ±1.8% | 5815.89 ±3.0% | 6078.31 ±0.9% | 11244.78 ±0.4% | – | 1.93 | 1.91 | 1.83 | – |
| Map walk 10000 | HashMap SipHash (Rust) | 6044.23 ±4.4% | 5790.57 ±3.1% | 6098.32 ±1.5% | 5707.24 ±6.0% | 5564.86 ±1.2% | 0.944 | 0.956 | 0.903 | 0.956 |
| Map walk 10000 | HashMap foldhash (Rust) | 5840.45 ±2.1% | 5969.64 ±3.4% | 6060.17 ±2.0% | 5657.21 ±13.4% | 5624.58 ±1.2% | 0.969 | 0.921 | 0.903 | 0.969 |
| Map walk 10000 | StringHashMap (Zig) | 5854.86 ±2.6% | 5800.00 ±1.9% | 6078.46 ±1.6% | 10152.01 ±2.8% | – | 1.73 | 1.86 | 1.78 | – |
| Map put 10000 u64 | unordered_map (C++) | 125199.14 ±3.9% | 121888.11 ±1.6% | 119615.39 ±1.5% | 435833.56 ±3.9% | – | 3.48 | 3.39 | 3.48 | – |
| Map put 10000 u64 | flat_hash_map (C++) | 123468.52 ±3.5% | 122661.47 ±3.0% | 119990.02 ±1.6% | 337721.00 ±3.5% | – | 2.74 | 2.64 | 2.67 | – |
| Map put 10000 u64 | HashMap SipHash (Rust) | 124029.95 ±2.8% | 122966.27 ±1.4% | 120701.38 ±1.0% | 247170.97 ±4.0% | 238647.36 ±3.7% | 1.99 | 1.91 | 1.95 | 2.01 |
| Map put 10000 u64 | HashMap foldhash (Rust) | 121593.81 ±4.0% | 122825.35 ±3.1% | 120963.04 ±1.7% | 115134.12 ±2.4% | 107379.52 ±2.1% | 0.947 | 0.913 | 0.899 | 0.905 |
| Map put 10000 u64 | AutoArrayHashMap (Zig) | 121337.27 ±3.4% | 121805.59 ±1.6% | 117756.21 ±1.1% | 87320.84 ±10.1% | – | 0.72 | 0.694 | 0.677 | – |
| OrderedMap put 1M u64 | map (C++) | 212444653.00 ±2.6% | 210089710.00 ±1.3% | 211195578.00 ±2.3% | 625559966.00 ±3.9% | – | 2.94 | 3.02 | 3.04 | – |
| OrderedMap put 1M u64 | btree_map (C++) | 100115920.00 ±2.8% | 103524010.00 ±4.1% | 99425887.00 ±2.6% | 124503899.00 ±2.5% | – | 1.24 | 1.28 | 1.29 | – |
| OrderedMap put 1M u64 | BTreeMap (Rust) | 100548634.00 ±3.2% | 100989651.00 ±1.7% | 99952938.00 ±3.7% | 152443519.00 ±1.6% | 150791255.00 ±2.5% | 1.52 | 1.59 | 1.61 | 1.53 |
| OrderedMap put 1M u64 | Treap (Zig) | 209098762.00 ±2.5% | 206367704.00 ±1.6% | 208998919.00 ±2.1% | 870780629.00 ±4.0% | – | 4.16 | 4.33 | 4.24 | – |
| OrderedMap get 1M, hit | map (C++) | 147.49 ±7.9% | 153.06 ±5.5% | 141.84 ±4.5% | 287.52 ±3.5% | – | 1.95 | 1.83 | 1.99 | – |
| OrderedMap get 1M, hit | btree_map (C++) | 147.90 ±2.7% | 151.39 ±1.3% | 147.04 ±2.3% | 175.14 ±2.6% | – | 1.18 | 1.1 | 1.15 | – |
| OrderedMap get 1M, hit | BTreeMap (Rust) | 137.95 ±4.4% | 137.61 ±4.4% | 132.54 ±1.7% | 197.21 ±2.4% | 194.73 ±4.4% | 1.43 | 1.44 | 1.51 | 1.46 |
| OrderedMap get 1M, hit | Treap (Zig) | 131.93 ±4.9% | 137.64 ±1.9% | 134.85 ±4.3% | 878.47 ±4.5% | – | 6.66 | 6.48 | 6.44 | – |
| OrderedMap get 1M, miss | map (C++) | 154.95 ±7.4% | 165.25 ±2.1% | 147.32 ±9.6% | 316.07 ±4.1% | – | 2.04 | 1.84 | 2.09 | – |
| OrderedMap get 1M, miss | btree_map (C++) | 164.20 ±4.9% | 175.17 ±5.8% | 159.63 ±2.2% | 160.84 ±3.8% | – | 0.98 | 1.04 | 1.11 | – |
| OrderedMap get 1M, miss | BTreeMap (Rust) | 130.96 ±5.6% | 156.13 ±5.8% | 166.65 ±3.8% | 230.91 ±3.7% | 260.26 ±3.4% | 1.76 | 1.8 | 1.57 | 1.73 |
| OrderedMap get 1M, miss | Treap (Zig) | 138.64 ±4.6% | 142.20 ±2.3% | 143.67 ±3.9% | 1047.72 ±2.7% | – | 7.56 | 7.68 | 7.88 | – |
| OrderedMap walk 1M | map (C++) | 5039410.50 ±5.8% | 5173169.75 ±8.3% | 4914460.50 ±5.4% | 123186908.00 ±1.9% | – | 24.4 | 22.8 | 25 | – |
| OrderedMap walk 1M | btree_map (C++) | 4102474.50 ±3.1% | 4130364.00 ±4.8% | 4377223.00 ±5.8% | 9295722.00 ±3.1% | – | 2.27 | 2.48 | 2.48 | – |
| OrderedMap walk 1M | BTreeMap (Rust) | 4214980.50 ±3.8% | 4632742.25 ±7.0% | 5288078.50 ±3.2% | 17426148.00 ±4.3% | 16662949.00 ±2.1% | 4.13 | 3.64 | 3.28 | 4.05 |
| OrderedMap walk 1M | Treap (Zig) | 3951355.00 ±8.6% | 4634937.25 ±5.6% | 3983159.00 ±9.0% | 120447291.00 ±2.3% | – | 30.5 | 25 | 29.7 | – |
| OrderedMap range 16 | map (C++) | 235.90 ±3.4% | 221.42 ±6.4% | 223.51 ±4.5% | 2069.54 ±3.0% | – | 8.77 | 9.05 | 9.13 | – |
| OrderedMap range 16 | btree_map (C++) | 228.07 ±2.2% | 235.42 ±2.4% | 232.85 ±5.9% | 302.15 ±2.8% | – | 1.32 | 1.32 | 1.38 | – |
| OrderedMap range 16 | BTreeMap (Rust) | 216.16 ±5.9% | 228.80 ±5.1% | 220.19 ±7.8% | 467.17 ±4.2% | 484.66 ±1.8% | 2.16 | 2.12 | 2.19 | 2.14 |
| OrderedMap range 16 | Treap (Zig) | 207.83 ±2.8% | 208.51 ±1.2% | 209.88 ±2.1% | 2436.12 ±1.8% | – | 11.7 | 11.5 | 11.6 | – |
| OrderedMap get Str, hit | map (C++) | 82.32 ±1.6% | 82.00 ±1.5% | 87.55 ±3.1% | 119.06 ±3.0% | – | 1.45 | 1.43 | 1.31 | – |
| OrderedMap get Str, hit | btree_map (C++) | 82.69 ±0.9% | 85.09 ±5.4% | 86.50 ±3.2% | 126.60 ±1.9% | – | 1.53 | 1.49 | 1.48 | – |
| OrderedMap get Str, hit | BTreeMap (Rust) | 82.43 ±1.9% | 82.95 ±2.1% | 85.38 ±1.4% | 83.64 ±1.4% | 84.14 ±2.5% | 1.01 | 1 | 0.975 | 0.976 |
| OrderedMap get Str, hit | Treap (Zig) | 82.86 ±3.7% | 84.25 ±5.2% | 85.38 ±3.0% | 96.98 ±3.0% | – | 1.17 | 1.16 | 1.11 | – |
| SegmentedList push 1M u32 | std::deque (C++) | 1521352.62 ±3.8% | 1583841.62 ±2.9% | 1363553.12 ±3.0% | 2288567.62 ±1.8% | – | 1.5 | 1.5 | 1.7 | – |
| SegmentedList push 1M u32 | Vec (Rust) | 410245.00 ±1.0% | 415668.25 ±2.5% | 204254.12 ±0.8% | 423835.41 ±3.8% | 416199.00 ±1.8% | 1.03 | 0.998 | 2.02 | 1.01 |
| SegmentedList push 1M u32 | List (std) | 404215.00 ±1.0% | 417118.75 ±2.5% | 215330.14 ±3.0% | 403675.19 ±1.3% | – | 0.999 | 0.617 | 0.972 | – |
| SegmentedList push 1M 32-byte | std::deque (C++) | 11989512.00 ±3.6% | 12116285.00 ±2.0% | 11713191.00 ±7.3% | 20687466.00 ±3.3% | – | 1.73 | 1.72 | 1.75 | – |
| SegmentedList push 1M 32-byte | Vec (Rust) | 7510409.00 ±2.6% | 7454183.00 ±5.1% | 7049943.00 ±1.8% | 18813847.00 ±2.2% | 18713705.00 ±2.8% | 2.51 | 2.54 | 2.65 | 2.55 |
| SegmentedList push 1M 32-byte | List (std) | 9962455.50 ±3.4% | 9783977.50 ±1.0% | 9621494.50 ±2.9% | 19274802.00 ±3.5% | – | 1.93 | 1.91 | 1.9 | – |
| SegmentedList push 2x500K, arena | List (std) | 357313.66 ±2.4% | 350713.00 ±1.9% | 341564.34 ±2.0% | 446212.88 ±1.8% | – | 1.25 | 1.38 | 1.35 | – |
| SegmentedList at, 1M u32 | std::deque (C++) | 1.44 ±5.0% | 1.39 ±2.8% | 1.35 ±2.2% | 1.76 ±3.9% | – | 1.22 | 1.2 | 1.2 | – |
| SegmentedList at, 1M u32 | Vec (Rust) | 1.42 ±3.0% | 1.38 ±3.0% | 1.30 ±3.9% | 0.92 ±2.3% | 0.91 ±2.0% | 0.647 | 0.704 | 0.733 | 0.672 |
| SegmentedList at, 1M u32 | List (std) | 1.39 ±2.4% | 1.47 ±6.1% | 1.31 ±3.2% | 0.67 ±4.6% | – | 0.485 | 0.445 | 0.483 | – |
| SegmentedList iter, 1M u32 | std::deque (C++) | 105553.05 ±4.6% | 103402.70 ±1.6% | 70201.95 ±1.8% | 216249.38 ±2.8% | – | 2.05 | 2.05 | 3.03 | – |
| SegmentedList iter, 1M u32 | Vec (Rust) | 105519.49 ±1.6% | 104241.68 ±2.2% | 70259.93 ±2.3% | 105318.48 ±2.8% | 68736.70 ±1.3% | 0.998 | 0.662 | 0.975 | 0.673 |
| SegmentedList iter, 1M u32 | List (std) | 104920.05 ±2.2% | 102019.01 ±1.2% | 70223.86 ±1.7% | 69786.73 ±1.0% | – | 0.665 | 1 | 0.993 | – |
| sort::sort 100000 ints | qsort (C) | 975406.88 ±3.3% | 952733.81 ±1.5% | 974194.50 ±2.9% | 7294789.00 ±2.6% | – | 7.48 | 7.56 | 7.27 | – |
| sort::sort 100000 ints | std::sort (C++) | 992446.56 ±2.5% | 959628.94 ±1.7% | 975928.00 ±2.4% | 3693415.00 ±3.3% | – | 3.72 | 3.89 | 3.71 | – |
| sort::sort 100000 ints | sort_unstable (Rust) | 956466.75 ±1.5% | 946522.88 ±1.5% | 963213.94 ±2.0% | 924194.06 ±1.0% | 916028.62 ±1.1% | 0.966 | 0.98 | 0.965 | 0.965 |
| sort::sort 100000 ints | mem.sortUnstable (Zig) | 940640.75 ±2.7% | 941480.75 ±1.1% | 946990.50 ±2.0% | 3591298.25 ±0.4% | – | 3.82 | 3.89 | 3.87 | – |
| sort::sort_with 100000 ints | qsort (C) | 933825.50 ±1.4% | 938049.81 ±3.6% | 924810.25 ±1.9% | 7081945.50 ±1.7% | – | 7.58 | 7.52 | 7.6 | – |
| sort::sort_with 100000 ints | std::sort, lambda (C++) | 947584.06 ±2.3% | 944084.44 ±1.6% | 936124.62 ±1.3% | 3567020.50 ±0.6% | – | 3.76 | 3.85 | 3.81 | – |
| sort::sort_with 100000 ints | sort_unstable_by (Rust) | 948685.69 ±0.8% | 946980.94 ±0.8% | 951970.62 ±1.8% | 915070.56 ±0.9% | 908906.38 ±2.0% | 0.965 | 0.969 | 0.956 | 0.969 |
| sort::sort_with 100000 ints | mem.sortUnstable, sort.desc (Zig) | 930665.12 ±1.4% | 927126.75 ±0.9% | 934201.50 ±1.5% | 3567767.25 ±1.3% | – | 3.83 | 3.84 | 3.85 | – |
| sort::sort_stable 100000 ints | qsort (C) | 1187855.44 ±4.0% | 1151564.19 ±0.9% | 1166844.94 ±1.9% | 6798985.00 ±2.0% | – | 5.72 | 5.78 | 5.88 | – |
| sort::sort_stable 100000 ints | std::stable_sort (C++) | 1211592.00 ±2.8% | 1189785.19 ±2.5% | 1208914.44 ±2.2% | 2539419.62 ±2.3% | – | 2.1 | 2.1 | 2.06 | – |
| sort::sort_stable 100000 ints | sort (Rust) | 1212783.88 ±1.2% | 1197532.31 ±2.4% | 1201050.06 ±2.9% | 1188126.69 ±1.6% | 1213219.50 ±1.2% | 0.98 | 1.01 | 0.981 | 0.999 |
| sort::sort_stable 100000 ints | mem.sort (Zig) | 1212665.38 ±2.5% | 1199422.88 ±1.5% | 1191120.31 ±1.1% | 5027092.00 ±2.8% | – | 4.15 | 4.17 | 4.16 | – |
| validate 64 KiB ASCII | simdutf (C++) | 3395.18 ±0.6% | 1753.78 ±1.4% | 1742.97 ±2.4% | 610.83 ±1.4% | – | 0.18 | 0.352 | 0.349 | – |
| validate 64 KiB ASCII | str::from_utf8 (Rust) | 3495.36 ±1.6% | 1744.32 ±2.7% | 1752.57 ±1.3% | 902.58 ±2.3% | 881.39 ±2.4% | 0.258 | 0.507 | 0.996 | 0.503 |
| validate 64 KiB ASCII | unicode.utf8ValidateSlice (Zig) | 3488.03 ±1.6% | 1727.76 ±1.4% | 1753.71 ±3.0% | 1741.12 ±1.6% | – | 0.499 | 1 | 0.997 | – |
| validate 64 KiB ASCII, é every 1 KiB | simdutf (C++) | 489.45 ±2.2% | 518.78 ±1.0% | 519.58 ±3.5% | 721.85 ±2.4% | – | 1.47 | 1.39 | 1.38 | – |
| validate 64 KiB ASCII, é every 1 KiB | str::from_utf8 (Rust) | 488.34 ±1.1% | 514.84 ±1.8% | 508.05 ±1.7% | 1201.10 ±1.2% | 1235.36 ±3.9% | 2.46 | 2.33 | 2.35 | 2.53 |
| validate 64 KiB ASCII, é every 1 KiB | unicode.utf8ValidateSlice (Zig) | 486.41 ±1.4% | 512.98 ±0.5% | 505.65 ±1.0% | 13216.65 ±2.4% | – | 27.2 | 25.2 | 25.3 | – |
| validate 64 KiB Cyrillic | simdutf (C++) | 34875.44 ±2.6% | 42542.93 ±2.6% | 30985.93 ±2.4% | 3894.68 ±4.0% | – | 0.112 | 0.0931 | 0.13 | – |
| validate 64 KiB Cyrillic | str::from_utf8 (Rust) | 34902.09 ±1.7% | 41386.73 ±2.5% | 29526.10 ±1.3% | 24314.98 ±1.5% | 24170.07 ±2.1% | 0.697 | 0.665 | 0.937 | 0.703 |
| validate 64 KiB Cyrillic | unicode.utf8ValidateSlice (Zig) | 35673.41 ±2.6% | 41476.49 ±1.1% | 29560.18 ±0.8% | 90913.39 ±3.8% | – | 2.55 | 2.15 | 3.06 | – |
| count 64 KiB Cyrillic | simdutf (C++) | 468.45 ±3.3% | 463.54 ±0.8% | 459.72 ±1.0% | 473.26 ±2.5% | – | 1.01 | 1.05 | 1.06 | – |
| count 64 KiB Cyrillic | chars().count() (Rust) | 467.37 ±1.7% | 476.99 ±3.2% | 463.54 ±1.2% | 1964.92 ±6.1% | 1830.59 ±4.3% | 4.2 | 3.86 | 4.15 | 3.84 |
| count 64 KiB Cyrillic | unicode.utf8CountCodepoints (Zig) | 460.28 ±1.7% | 461.78 ±2.0% | 456.16 ±3.2% | 26511.64 ±1.6% | – | 57.6 | 55.3 | 56.6 | – |
| find "the zebra" 64 KiB | memmem (C) | 6172.20 ±3.3% | 6082.21 ±0.9% | 6500.38 ±1.6% | 6542.00 ±3.8% | – | 1.06 | 1.05 | 0.977 | – |
| find "the zebra" 64 KiB | string_view::find (C++) | 6395.23 ±3.5% | 6169.32 ±2.0% | 6611.79 ±5.5% | 69800.33 ±2.6% | – | 10.9 | 10.5 | 9.76 | – |
| find "the zebra" 64 KiB | memchr::memmem (Rust) | 6194.60 ±2.4% | 6196.31 ±1.2% | 6546.69 ±1.0% | 923.04 ±1.5% | 1198.71 ±1.0% | 0.149 | 0.141 | 0.139 | 0.182 |
| find "the zebra" 64 KiB | str::find (Rust) | 6329.59 ±3.1% | 6079.65 ±3.2% | 6713.35 ±3.7% | 26854.09 ±2.3% | 25716.81 ±0.8% | 4.24 | 4.4 | 3.88 | 4.04 |
| find "the zebra" 64 KiB | mem.find (Zig) | 6132.84 ±2.5% | 6059.40 ±0.9% | 6427.58 ±1.6% | 23741.38 ±3.8% | – | 3.87 | 3.93 | 3.65 | – |
| find "zebra" 64 KiB | memmem (C) | 455.41 ±2.0% | 439.61 ±0.8% | 431.30 ±1.8% | 7553.77 ±2.1% | – | 16.6 | 16.7 | 16.8 | – |
| find "zebra" 64 KiB | string_view::find (C++) | 448.04 ±2.4% | 444.47 ±1.6% | 435.32 ±1.1% | 442.41 ±1.6% | – | 0.987 | 1.01 | 0.999 | – |
| find "zebra" 64 KiB | memchr::memmem (Rust) | 441.25 ±1.7% | 440.91 ±1.4% | 441.84 ±0.7% | 905.18 ±1.3% | 1197.12 ±2.2% | 2.05 | 1.97 | 2.05 | 2.66 |
| find "zebra" 64 KiB | str::find (Rust) | 441.46 ±2.6% | 435.92 ±1.4% | 427.50 ±1.9% | 7681.73 ±2.2% | 7152.01 ±0.5% | 17.4 | 21.1 | 16.2 | 16.6 |
| find "zebra" 64 KiB | mem.find (Zig) | 432.99 ±1.7% | 438.47 ±2.3% | 427.39 ±1.1% | 34124.06 ±3.2% | – | 78.8 | 77.8 | 77.6 | – |
| find "tehn" 64 KiB | memmem (C) | 576.90 ±0.9% | 592.95 ±1.6% | 583.36 ±0.7% | 8869.94 ±1.4% | – | 15.4 | 15.1 | 15.2 | – |
| find "tehn" 64 KiB | string_view::find (C++) | 582.59 ±0.6% | 589.65 ±2.1% | 595.24 ±5.8% | 60230.77 ±0.6% | – | 103 | 98 | 102 | – |
| find "tehn" 64 KiB | memchr::memmem (Rust) | 582.92 ±1.5% | 594.77 ±0.6% | 592.29 ±2.0% | 815.27 ±2.1% | 1059.33 ±1.3% | 1.4 | 1.32 | 1.35 | 1.83 |
| find "tehn" 64 KiB | str::find (Rust) | 579.99 ±1.0% | 589.48 ±1.3% | 582.14 ±0.5% | 15756.26 ±1.4% | 15477.95 ±1.6% | 27.2 | 27.5 | 26.6 | 27 |
| find "tehn" 64 KiB | mem.find (Zig) | 578.73 ±0.8% | 569.79 ±1.1% | 590.14 ±1.4% | 18557.29 ±1.2% | – | 32.1 | 32.2 | 31.8 | – |
| rfind "tehn" 64 KiB | string_view::rfind (C++) | 723.22 ±1.0% | 717.48 ±1.2% | 728.64 ±0.3% | 119131.87 ±1.7% | – | 165 | 169 | 163 | – |
| rfind "tehn" 64 KiB | memchr::memmem::rfind (Rust) | 729.42 ±1.8% | 725.68 ±3.2% | 730.24 ±1.7% | 31014.02 ±1.0% | 27096.08 ±4.2% | 42.5 | 34.9 | 35.7 | 36 |
| rfind "tehn" 64 KiB | str::rfind (Rust) | 726.59 ±0.5% | 724.08 ±0.7% | 733.35 ±0.8% | 21958.17 ±2.4% | 21860.72 ±4.3% | 30.2 | 25.4 | 31 | 29.6 |
| rfind "tehn" 64 KiB | mem.findLast (Zig) | 727.92 ±1.5% | 726.32 ±0.5% | 733.33 ±0.5% | 120610.94 ±1.7% | – | 166 | 167 | 148 | – |
| find any of "xyz" 64 KiB | strcspn (C) | 697.57 ±1.7% | 700.68 ±2.7% | 691.23 ±0.5% | 2530.59 ±2.3% | – | 3.63 | 3.57 | 3.61 | – |
| find any of "xyz" 64 KiB | string_view::find_first_of (C++) | 695.73 ±0.6% | 711.44 ±9.9% | 697.34 ±7.7% | 121194.86 ±1.9% | – | 174 | 189 | 170 | – |
| find any of "xyz" 64 KiB | memchr::memchr3 (Rust) | 705.60 ±2.1% | 709.92 ±3.1% | 701.05 ±2.6% | 641.34 ±1.8% | 650.56 ±1.1% | 0.909 | 0.915 | 0.907 | 0.913 |
| find any of "xyz" 64 KiB | mem.findAny (Zig) | 691.61 ±0.8% | 706.95 ±0.6% | 695.04 ±0.8% | 52775.35 ±0.6% | – | 76.3 | 75.2 | 68 | – |
| find any of 8 bytes 64 KiB | strcspn (C) | 1336.28 ±4.1% | 1347.23 ±7.1% | 1329.24 ±5.1% | 2554.78 ±2.8% | – | 1.91 | 1.92 | 1.95 | – |
| find any of 8 bytes 64 KiB | string_view::find_first_of (C++) | 1401.89 ±5.5% | 1464.69 ±2.4% | 1320.11 ±5.0% | 121749.84 ±1.7% | – | 86.8 | 92.3 | 91.7 | – |
| find any of 8 bytes 64 KiB | position over a table (Rust) | 1357.10 ±5.7% | 1398.98 ±4.2% | 1454.62 ±1.4% | 13915.46 ±2.7% | 27407.59 ±1.9% | 10.3 | 19.5 | 9.63 | 19.4 |
| find any of 8 bytes 64 KiB | mem.findAny (Zig) | 1305.97 ±4.6% | 1422.50 ±4.6% | 1461.61 ±5.4% | 119219.62 ±1.1% | – | 91.3 | 82.3 | 84.7 | – |

x86-64-v3

| Work | Contender | std | std -O3 | std clang 22 | Contender | Rust LLVM 20 | Ratio | Ratio -O3 | Ratio clang 22 | Ratio Rust LLVM 20 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Arena make, 16-byte node | bump allocator (C) | 0.63 ±2.7% | 0.64 ±2.7% | 0.62 ±0.7% | 0.83 ±0.5% | – | 1.31 | 1.32 | 1.36 | – |
| Arena make, 16-byte node | pmr::monotonic_buffer_resource (C++) | 0.63 ±1.6% | 0.63 ±1.4% | 0.64 ±1.6% | 2.32 ±1.3% | – | 3.66 | 3.63 | 3.59 | – |
| Arena make, 16-byte node | bumpalo Bump::alloc (Rust) | 0.64 ±1.2% | 0.63 ±1.0% | 0.63 ±1.2% | 0.64 ±1.0% | 0.63 ±0.8% | 1.01 | 1.01 | 1.01 | 0.937 |
| Arena make, 16-byte node | FixedBufferAllocator (Zig) | 0.63 ±0.7% | 0.63 ±0.6% | 0.63 ±0.8% | 1.34 ±1.1% | – | 2.14 | 2.13 | 2.2 | – |
| Arena make, 16-byte node | ArenaAllocator (Zig) | 0.64 ±1.3% | 0.64 ±2.2% | 0.63 ±1.4% | 4.10 ±0.9% | – | 6.4 | 6.35 | 6.42 | – |
| Arena copy_str, identifier | bump allocator and memcpy (C) | 3.00 ±0.7% | 3.00 ±1.9% | 2.78 ±0.8% | 2.61 ±0.8% | – | 0.872 | 1 | 1.09 | – |
| Arena copy_str, identifier | monotonic_buffer_resource, memcpy (C++) | 2.97 ±0.7% | 3.01 ±1.8% | 2.77 ±1.0% | 4.66 ±1.0% | – | 1.57 | 1.49 | 1.75 | – |
| Arena copy_str, identifier | bumpalo alloc_str (Rust) | 3.00 ±1.8% | 3.00 ±1.0% | 2.77 ±2.2% | 2.45 ±1.0% | 2.44 ±1.7% | 0.815 | 0.859 | 0.936 | 0.873 |
| Arena copy_str, identifier | FixedBufferAllocator dupe (Zig) | 3.01 ±2.5% | 2.97 ±1.8% | 2.77 ±0.5% | 3.59 ±2.3% | – | 1.19 | 1.3 | 1.45 | – |
| Arena copy_str, identifier | ArenaAllocator dupe (Zig) | 2.99 ±2.1% | 2.98 ±1.6% | 2.79 ±1.8% | 5.55 ±1.4% | – | 1.85 | 1.83 | 2.2 | – |
| Builder append, line | absl::StrAppend (C++) | 11.60 ±1.5% | 11.46 ±0.4% | 11.32 ±3.2% | 29.89 ±1.1% | – | 2.58 | 2.59 | 2.63 | – |
| Builder append, line | std::string += (C++) | 11.63 ±7.1% | 11.49 ±1.1% | 11.33 ±2.1% | 19.54 ±1.6% | – | 1.68 | 1.68 | 1.73 | – |
| Builder append, line | push_str with itoa (Rust) | 11.58 ±1.1% | 11.52 ±1.5% | 11.35 ±1.1% | 14.04 ±1.9% | 14.12 ±1.2% | 1.21 | 1.23 | 1.2 | 1.21 |
| Builder append, line | reserved appendSlice (Zig) | 11.82 ±2.2% | 11.81 ±2.0% | 11.31 ±0.6% | 15.59 ±1.9% | – | 1.32 | 1.38 | 1.32 | – |
| Builder printf, line | snprintf (C) | 29.08 ±1.2% | 29.60 ±1.9% | 29.33 ±0.8% | 62.61 ±0.9% | – | 2.15 | 2.1 | 2.14 | – |
| Builder printf, line | fmt::format_to (C++) | 28.78 ±2.5% | 29.52 ±0.8% | 28.67 ±0.7% | 68.14 ±1.8% | – | 2.37 | 2.33 | 2.46 | – |
| Builder printf, line | write! (Rust) | 28.73 ±2.4% | 29.90 ±1.6% | 28.74 ±3.0% | 39.07 ±1.5% | 38.28 ±1.1% | 1.36 | 1.36 | 1.37 | 1.35 |
| Builder printf, line | ArrayList.print (Zig) | 28.82 ±2.4% | 29.26 ±1.1% | 29.51 ±4.3% | 17.09 ±1.0% | – | 0.593 | 0.576 | 0.577 | – |
| Builder over char[256], line | fresh memory_buffer (C++) | 12.02 ±1.3% | 11.93 ±0.7% | 11.74 ±1.8% | 68.16 ±1.6% | – | 5.67 | 5.74 | 5.97 | – |
| Builder over char[256], line | fresh String (Rust) | 12.20 ±5.9% | 12.01 ±0.8% | 11.70 ±1.1% | 76.39 ±3.9% | 85.12 ±0.8% | 6.26 | 6.21 | 6.52 | 7.02 |
| Builder over char[256], line | ArrayList over [256]u8 (Zig) | 12.17 ±2.1% | 12.16 ±0.7% | 11.78 ±1.4% | 15.40 ±1.5% | – | 1.27 | 1.32 | 1.27 | – |
| Builder append, 1000 lines | absl::StrAppend (C++) | 12363.80 ±1.5% | 11996.63 ±1.8% | 12202.73 ±1.4% | 52403.37 ±2.1% | – | 4.24 | 4.54 | 4.36 | – |
| Builder append, 1000 lines | std::string += (C++) | 12536.03 ±2.6% | 11925.94 ±1.9% | 12274.41 ±2.3% | 30465.79 ±1.4% | – | 2.43 | 2.54 | 2.48 | – |
| Builder append, 1000 lines | push_str with itoa (Rust) | 12576.48 ±1.0% | 11928.20 ±1.1% | 12316.80 ±1.3% | 14017.79 ±2.0% | 14025.03 ±1.7% | 1.11 | 1.17 | 1.14 | 1.13 |
| Builder append, 1000 lines | reserved appendSlice (Zig) | 12585.86 ±1.5% | 12041.94 ±2.0% | 12450.03 ±0.7% | 15370.61 ±1.9% | – | 1.22 | 1.25 | 1.23 | – |
| Builder printf, 1000 lines | fmt::format_to (C++) | 33411.96 ±2.8% | 32087.73 ±1.2% | 32405.96 ±2.9% | 85306.65 ±2.5% | – | 2.55 | 2.73 | 2.68 | – |
| Builder printf, 1000 lines | write! (Rust) | 33325.15 ±0.9% | 32493.95 ±0.8% | 31939.77 ±1.6% | 42225.65 ±1.0% | 43070.13 ±3.4% | 1.27 | 1.34 | 1.31 | 1.3 |
| Builder printf, 1000 lines | ArrayList.print (Zig) | 33615.97 ±1.0% | 32634.15 ±1.4% | 31978.92 ±0.6% | 27417.73 ±1.2% | – | 0.816 | 0.829 | 0.849 | – |
| format_int | snprintf %lld (C) | 6.10 ±1.4% | 6.08 ±1.4% | 5.88 ±1.8% | 27.72 ±0.9% | – | 4.54 | 4.54 | 4.63 | – |
| format_int | to_chars (C++) | 6.00 ±1.7% | 6.04 ±1.4% | 5.88 ±1.7% | 6.52 ±2.1% | – | 1.09 | 1.07 | 1.09 | – |
| format_int | itoa (Rust) | 6.04 ±2.5% | 5.94 ±1.8% | 5.87 ±0.7% | 4.93 ±1.5% | 5.20 ±0.8% | 0.817 | 0.83 | 0.829 | 0.852 |
| format_int | Display (Rust) | 6.09 ±2.2% | 5.93 ±0.4% | 5.90 ±1.0% | 15.72 ±1.8% | 15.01 ±1.4% | 2.58 | 2.65 | 2.71 | 2.48 |
| format_int | fmt.printInt (Zig) | 6.09 ±1.6% | 5.93 ±1.3% | 5.80 ±1.0% | 7.28 ±0.9% | – | 1.2 | 1.21 | 1.23 | – |
| format_double | snprintf %.17g (C) | 17.54 ±0.7% | 17.76 ±2.4% | 18.38 ±1.5% | 326.70 ±1.4% | – | 18.6 | 18.4 | 17.7 | – |
| format_double | to_chars (C++) | 18.12 ±3.1% | 17.96 ±2.1% | 18.11 ±1.2% | 27.58 ±1.4% | – | 1.52 | 1.54 | 1.5 | – |
| format_double | zmij (Rust) | 17.93 ±1.4% | 17.77 ±0.9% | 18.28 ±1.0% | 14.63 ±0.7% | 14.20 ±1.9% | 0.816 | 0.813 | 0.792 | 0.799 |
| format_double | Debug (Rust) | 17.68 ±0.9% | 17.62 ±1.3% | 18.20 ±1.9% | 70.52 ±1.4% | 74.91 ±2.7% | 3.99 | 3.93 | 3.88 | 4.17 |
| format_double | fmt.float.render (Zig) | 17.72 ±1.2% | 17.66 ±1.2% | 18.32 ±1.3% | 24.20 ±1.7% | – | 1.37 | 1.38 | 1.33 | – |
| parse_int | strtoll (C) | 11.00 ±3.7% | 10.74 ±0.6% | 10.93 ±1.8% | 12.68 ±1.8% | – | 1.15 | 1.19 | 1.14 | – |
| parse_int | from_chars (C++) | 11.06 ±1.5% | 10.78 ±1.1% | 10.89 ±0.4% | 8.97 ±1.0% | – | 0.81 | 0.808 | 0.801 | – |
| parse_int | str::parse (Rust) | 10.98 ±1.3% | 10.96 ±2.0% | 10.94 ±0.9% | 7.18 ±0.6% | 7.15 ±4.0% | 0.655 | 0.664 | 0.65 | 0.659 |
| parse_int | fmt.parseInt (Zig) | 10.98 ±0.8% | 10.89 ±0.7% | 11.07 ±2.1% | 9.51 ±1.0% | – | 0.866 | 0.887 | 0.859 | – |
| parse_double | strtod (C) | 15.61 ±1.6% | 16.12 ±1.6% | 15.56 ±1.8% | 97.05 ±1.9% | – | 6.22 | 5.93 | 6.11 | – |
| parse_double | from_chars (C++) | 15.96 ±0.9% | 16.03 ±1.4% | 15.79 ±1.3% | 15.38 ±2.3% | – | 0.964 | 0.963 | 0.962 | – |
| parse_double | str::parse (Rust) | 16.09 ±2.1% | 16.03 ±1.2% | 15.96 ±2.4% | 15.87 ±2.1% | 15.84 ±1.2% | 0.987 | 0.999 | 1.01 | 0.99 |
| parse_double | fmt.parseFloat (Zig) | 15.56 ±1.7% | 15.65 ±1.1% | 15.61 ±1.3% | 18.82 ±1.1% | – | 1.21 | 1.2 | 1.23 | – |
| rapidhash 16 bytes | rapidhash.h (C) | 0.95 ±0.5% | 0.96 ±1.4% | 0.95 ±1.1% | 1.00 ±1.1% | – | 1.05 | 1.04 | 1.06 | – |
| rapidhash 16 bytes | std::hash (C++) | 0.96 ±1.0% | 0.97 ±2.0% | 0.96 ±2.3% | 2.33 ±1.9% | – | 2.43 | 2.61 | 2.63 | – |
| rapidhash 16 bytes | foldhash (Rust) | 0.97 ±1.1% | 0.96 ±1.3% | 0.96 ±1.4% | 0.75 ±2.7% | 0.86 ±1.1% | 0.774 | 0.765 | 0.767 | 0.887 |
| rapidhash 16 bytes | XxHash3 (Zig) | 0.95 ±1.3% | 0.95 ±1.1% | 0.96 ±1.5% | 1.46 ±1.1% | – | 1.54 | 1.54 | 1.53 | – |
| rapidhash 4 KiB | rapidhash.h (C) | 120.42 ±1.6% | 119.29 ±1.0% | 119.18 ±0.5% | 111.42 ±2.2% | – | 0.925 | 0.981 | 0.952 | – |
| rapidhash 4 KiB | std::hash (C++) | 120.45 ±0.9% | 122.22 ±1.5% | 120.66 ±2.1% | 427.23 ±1.6% | – | 3.55 | 3.46 | 3.49 | – |
| rapidhash 4 KiB | foldhash (Rust) | 121.01 ±1.3% | 120.81 ±0.7% | 121.11 ±1.3% | 124.12 ±1.9% | 123.49 ±1.0% | 1.03 | 1.02 | 1.03 | 1.02 |
| rapidhash 4 KiB | Wyhash (Zig) | 118.31 ±0.9% | 118.85 ±1.3% | 119.02 ±1.4% | 123.36 ±0.8% | – | 1.04 | 1.03 | 1.05 | – |
| siphash13 16 bytes | DefaultHasher (Rust) | 6.39 ±1.8% | 6.29 ±1.0% | 6.49 ±2.0% | 7.77 ±1.6% | 7.85 ±2.6% | 1.22 | 1.24 | 1.26 | 1.24 |
| siphash13 16 bytes | SipHash64(1, 3) (Zig) | 6.33 ±0.7% | 6.41 ±2.4% | 6.59 ±3.4% | 11.08 ±1.8% | – | 1.75 | 1.74 | 1.71 | – |
| crc32::update 4 KiB | zlib crc32 (C) | 68.86 ±4.4% | 68.54 ±4.8% | 67.95 ±2.3% | 821.15 ±1.6% | – | 11.9 | 12 | 12.1 | – |
| crc32::update 4 KiB | libdeflate (C) | 73.48 ±0.7% | 72.87 ±0.9% | 73.08 ±2.5% | 268.49 ±1.1% | – | 3.65 | 3.64 | 3.64 | – |
| crc32::update 4 KiB | crc32fast (Rust) | 73.46 ±1.7% | 72.68 ±2.9% | 69.58 ±9.1% | 88.66 ±2.9% | 90.93 ±1.7% | 1.21 | 1.22 | 1.24 | 1.24 |
| crc32::update 4 KiB | zlib-rs (Rust) | 67.60 ±7.2% | 60.57 ±1.2% | 60.75 ±1.2% | 236.81 ±9.3% | 224.87 ±1.1% | 3.5 | 3.71 | 3.67 | 3.71 |
| crc32::update 4 KiB | hash.Crc32 (Zig) | 61.41 ±2.1% | 60.14 ±1.4% | 60.80 ±1.7% | 6938.90 ±1.3% | – | 113 | 115 | 114 | – |
| Heap push+pop 100000 ints | priority_queue (C++) | 2908443.25 ±4.3% | 2847775.50 ±2.4% | 2843973.50 ±1.2% | 5377440.00 ±1.1% | – | 1.85 | 1.79 | 1.9 | – |
| Heap push+pop 100000 ints | BinaryHeap (Rust) | 2891274.25 ±1.7% | 2886937.50 ±2.7% | 2951468.50 ±3.9% | 3471612.00 ±3.6% | 3441050.50 ±1.6% | 1.2 | 1.2 | 1.18 | 1.2 |
| Heap push+pop 100000 ints | PriorityQueue (Zig) | 2887500.50 ±3.0% | 2853791.50 ±0.8% | 2841608.00 ±0.9% | 5191933.00 ±3.2% | – | 1.8 | 1.78 | 1.82 | – |
| Heap push+pop 100000 records | priority_queue (C++) | 4690940.00 ±1.8% | 4725741.00 ±3.5% | 4701996.00 ±2.5% | 7557468.00 ±2.5% | – | 1.61 | 1.56 | 1.57 | – |
| Heap push+pop 100000 records | BinaryHeap (Rust) | 4577719.50 ±3.5% | 4700615.00 ±2.6% | 4874292.00 ±4.5% | 5969597.50 ±1.9% | 5867812.00 ±2.2% | 1.3 | 1.28 | 1.23 | 1.28 |
| Heap push+pop 100000 records | PriorityQueue (Zig) | 4683709.00 ±6.1% | 4596555.75 ±2.2% | 4667423.25 ±2.1% | 7635893.50 ±2.9% | – | 1.63 | 1.67 | 1.62 | – |
| Heap hold 1000 pairs | priority_queue (C++) | 146797.48 ±1.4% | 147728.32 ±2.1% | 149645.52 ±1.1% | 343155.84 ±2.3% | – | 2.34 | 2.3 | 2.31 | – |
| Heap hold 1000 pairs | BinaryHeap (Rust) | 151009.14 ±4.0% | 149608.33 ±2.3% | 144051.73 ±1.0% | 158752.36 ±2.3% | 160237.88 ±2.5% | 1.05 | 1.06 | 1.07 | 1.03 |
| Heap hold 1000 pairs | PriorityQueue (Zig) | 150872.86 ±2.7% | 149328.84 ±3.7% | 146095.07 ±1.3% | 328397.75 ±3.3% | – | 2.18 | 2.2 | 2.27 | – |
| Heap hold 100000 pairs | priority_queue (C++) | 37951787.00 ±2.1% | 38755300.00 ±3.3% | 38552536.00 ±3.3% | 64928497.00 ±1.2% | – | 1.71 | 1.66 | 1.67 | – |
| Heap hold 100000 pairs | BinaryHeap (Rust) | 38257428.00 ±2.2% | 38485288.00 ±1.5% | 38232055.00 ±2.6% | 56744999.00 ±1.5% | 58221980.00 ±4.8% | 1.48 | 1.49 | 1.5 | 1.48 |
| Heap hold 100000 pairs | PriorityQueue (Zig) | 38372173.00 ±2.3% | 39367073.00 ±3.1% | 39054359.00 ±5.4% | 65977039.00 ±1.4% | – | 1.72 | 1.69 | 1.7 | – |
| deque steady 1000 ints | ring buffer (C) | 0.73 ±1.9% | 0.72 ±1.7% | 0.72 ±3.2% | 0.87 ±2.2% | – | 1.2 | 1.21 | 1.21 | – |
| deque steady 1000 ints | std::deque (C++) | 0.70 ±1.1% | 0.72 ±2.9% | 0.71 ±3.6% | 1.40 ±1.5% | – | 1.98 | 1.96 | 1.99 | – |
| deque steady 1000 ints | VecDeque (Rust) | 0.71 ±1.7% | 0.71 ±3.5% | 0.71 ±2.4% | 1.44 ±1.7% | 1.42 ±2.0% | 2.03 | 2.03 | 2.02 | 2.07 |
| deque steady 1000 ints | Deque (Zig) | 0.70 ±2.8% | 0.70 ±2.8% | 0.70 ±5.5% | 2.35 ±2.4% | – | 3.35 | 3.36 | 3.33 | – |
| deque push_back 100000 ints | ring buffer (C) | 30716.04 ±2.3% | 40573.88 ±2.1% | 31616.70 ±2.7% | 44737.54 ±4.2% | – | 1.46 | 1.12 | 1.45 | – |
| deque push_back 100000 ints | std::deque (C++) | 31055.10 ±2.1% | 40995.12 ±2.2% | 31466.20 ±3.6% | 76121.27 ±2.4% | – | 2.45 | 1.86 | 2.38 | – |
| deque push_back 100000 ints | VecDeque (Rust) | 30920.88 ±2.1% | 40966.27 ±2.6% | 30692.90 ±1.9% | 46273.27 ±2.6% | 46511.73 ±4.1% | 1.5 | 1.11 | 1.49 | 1.51 |
| deque push_back 100000 ints | Deque (Zig) | 30752.05 ±1.4% | 40110.12 ±3.2% | 31395.37 ±2.0% | 84058.55 ±2.4% | – | 2.73 | 2.33 | 2.81 | – |
| deque push_front 100000 ints | ring buffer (C) | 41381.52 ±2.1% | 42407.36 ±2.5% | 41579.22 ±1.2% | 50902.59 ±2.2% | – | 1.23 | 1.21 | 1.23 | – |
| deque push_front 100000 ints | std::deque (C++) | 45893.50 ±1.9% | 46294.16 ±2.8% | 46148.53 ±1.8% | 71811.38 ±2.5% | – | 1.56 | 1.57 | 1.55 | – |
| deque push_front 100000 ints | VecDeque (Rust) | 44918.47 ±2.1% | 46925.45 ±3.9% | 46902.43 ±3.1% | 66761.52 ±2.9% | 65475.41 ±1.4% | 1.49 | 1.42 | 1.43 | 1.43 |
| deque push_front 100000 ints | Deque (Zig) | 45441.93 ±2.9% | 46791.23 ±2.0% | 47078.54 ±2.3% | 80477.19 ±2.2% | – | 1.77 | 1.72 | 1.65 | – |
| deque reads in 100000 ints | ring buffer (C) | 0.44 ±3.0% | 0.45 ±2.8% | 0.39 ±2.3% | 0.43 ±1.7% | – | 0.996 | 0.995 | 1.04 | – |
| deque reads in 100000 ints | std::deque (C++) | 0.43 ±1.5% | 0.45 ±2.8% | 0.40 ±1.5% | 0.82 ±2.2% | – | 1.91 | 1.9 | 2.09 | – |
| deque reads in 100000 ints | VecDeque (Rust) | 0.43 ±2.1% | 0.46 ±2.9% | 0.40 ±2.3% | 0.64 ±2.1% | 0.67 ±3.1% | 1.49 | 1.47 | 1.62 | 1.57 |
| deque reads in 100000 ints | Deque (Zig) | 0.44 ±2.0% | 0.46 ±2.6% | 0.40 ±1.9% | 0.52 ±1.6% | – | 1.19 | 1.21 | 1.28 | – |
| BitSet insert 1M random | std::bitset (C++) | 543568.00 ±1.5% | 527302.50 ±0.6% | 550818.00 ±2.8% | 534408.34 ±1.3% | – | 0.983 | 1 | 0.983 | – |
| BitSet insert 1M random | bit-set (Rust) | 541339.75 ±0.6% | 532070.66 ±0.8% | 537482.78 ±0.9% | 559815.75 ±1.4% | 558311.38 ±1.3% | 1.03 | 1.04 | 1.04 | 1.04 |
| BitSet insert 1M random | DynamicBitSet (Zig) | 542768.72 ±1.9% | 529080.34 ±1.7% | 536282.62 ±1.3% | 567503.88 ±1.7% | – | 1.05 | 1.07 | 1.05 | – |
| BitSet contains 1M random | std::bitset (C++) | 399633.19 ±1.1% | 401972.97 ±1.0% | 368404.62 ±3.1% | 393919.38 ±2.2% | – | 0.986 | 1 | 1.06 | – |
| BitSet contains 1M random | bit-set (Rust) | 398581.31 ±0.2% | 401772.78 ±1.9% | 368446.47 ±2.6% | 527539.91 ±1.0% | 516222.47 ±1.3% | 1.32 | 1.32 | 1.41 | 1.29 |
| BitSet contains 1M random | DynamicBitSet (Zig) | 397363.38 ±1.4% | 402466.50 ±2.2% | 368157.41 ±2.2% | 378246.00 ±1.6% | – | 0.952 | 0.925 | 1 | – |
| BitSet union 1M bits | std::bitset (C++) | 1712.65 ±1.0% | 1728.54 ±2.4% | 1692.49 ±2.4% | 1693.23 ±1.1% | – | 0.989 | 0.98 | 0.994 | – |
| BitSet union 1M bits | bit-set (Rust) | 1705.79 ±1.8% | 1698.84 ±2.1% | 1715.43 ±1.8% | 6902.97 ±2.1% | 9805.17 ±1.1% | 4.05 | 3.95 | 4.04 | 5.81 |
| BitSet union 1M bits | DynamicBitSet (Zig) | 1735.73 ±1.1% | 1694.43 ±2.8% | 1697.64 ±1.9% | 3778.39 ±1.0% | – | 2.18 | 2.24 | 2.2 | – |
| BitSet count 1M bits | std::bitset (C++) | 880.25 ±2.5% | 906.92 ±2.3% | 944.63 ±3.5% | 1904.24 ±3.4% | – | 2.16 | 2.14 | 2.17 | – |
| BitSet count 1M bits | bit-set (Rust) | 923.27 ±2.2% | 914.42 ±4.3% | 894.92 ±2.1% | 1917.50 ±4.8% | 1946.45 ±3.6% | 2.08 | 2.09 | 2.19 | 2.14 |
| BitSet count 1M bits | DynamicBitSet (Zig) | 890.24 ±3.3% | 884.32 ±2.1% | 872.88 ±2.7% | 2515.62 ±3.1% | – | 2.83 | 2.84 | 2.84 | – |
| BitSet walk 1% of 1M | std::bitset (C++) | 12817.95 ±4.8% | 12377.16 ±2.8% | 12422.18 ±2.9% | 23634.40 ±2.3% | – | 1.84 | 1.92 | 1.95 | – |
| BitSet walk 1% of 1M | bit-set (Rust) | 12915.95 ±2.9% | 12252.42 ±2.2% | 12522.24 ±1.9% | 13526.59 ±5.2% | 13374.64 ±4.8% | 1.05 | 1.12 | 1.22 | 0.953 |
| BitSet walk 1% of 1M | DynamicBitSet (Zig) | 12812.71 ±2.4% | 12347.71 ±3.2% | 13000.60 ±4.3% | 12393.17 ±2.3% | – | 0.967 | 0.986 | 0.991 | – |
| BitSet walk 50% of 1M | std::bitset (C++) | 243019.53 ±1.4% | 284499.72 ±7.2% | 246265.31 ±1.9% | 1260760.19 ±1.7% | – | 5.19 | 4.47 | 5.08 | – |
| BitSet walk 50% of 1M | bit-set (Rust) | 245388.34 ±2.5% | 279992.03 ±1.9% | 248689.89 ±2.6% | 192916.56 ±3.6% | 191453.25 ±2.9% | 0.786 | 0.689 | 0.891 | 0.806 |
| BitSet walk 50% of 1M | DynamicBitSet (Zig) | 242929.75 ±1.8% | 281403.28 ±1.8% | 252509.92 ±1.9% | 211304.00 ±1.9% | – | 0.87 | 0.757 | 0.832 | – |
| FileWriter, 8 writes a line | BufWriter::write_all (Rust) | 11.70 ±2.6% | 12.17 ±2.0% | 11.70 ±3.2% | 11.60 ±2.0% | 11.32 ±1.7% | 0.991 | 0.934 | 0.981 | 0.94 |
| FileWriter, 8 writes a line | std::ofstream << (C++) | 11.75 ±3.6% | 11.71 ±2.0% | 11.73 ±2.0% | 62.81 ±2.1% | – | 5.34 | 5.4 | 5.29 | – |
| FileWriter, 8 writes a line | fwrite per piece (C) | 12.03 ±2.8% | 11.95 ±1.3% | 11.90 ±1.3% | 47.34 ±2.0% | – | 3.93 | 3.94 | 3.92 | – |
| FileWriter, 8 writes a line | File.Writer writeAll (Zig) | 11.72 ±2.2% | 12.03 ±3.2% | 11.82 ±2.7% | 16.86 ±2.4% | – | 1.44 | 1.47 | 1.43 | – |
| FileWriter, a line and a newline | BufWriter::write_all twice (Rust) | 3.73 ±1.3% | 3.77 ±1.4% | 3.83 ±1.2% | 3.67 ±1.8% | 3.20 ±2.8% | 0.983 | 0.89 | 0.932 | 0.826 |
| FileWriter, a line and a newline | std::ofstream << (C++) | 3.75 ±1.3% | 3.86 ±1.0% | 3.97 ±2.0% | 14.07 ±2.6% | – | 3.75 | 3.52 | 3.44 | – |
| FileWriter, a line and a newline | fputs and fputc (C) | 3.78 ±1.4% | 3.81 ±1.8% | 3.91 ±1.9% | 18.11 ±1.6% | – | 4.79 | 4.54 | 4.55 | – |
| FileWriter, a line and a newline | File.Writer writeAll (Zig) | 3.80 ±2.0% | 3.79 ±1.5% | 3.86 ±1.5% | 4.32 ±2.9% | – | 1.14 | 1.12 | 1.09 | – |
| File::write_line, a line | fputs and fputc (C) | 16.19 ±2.4% | 16.00 ±1.0% | 15.40 ±1.1% | 17.92 ±1.5% | – | 1.11 | 1.06 | 1.15 | – |
| Builder printf, FileWriter write | write! on a BufWriter (Rust) | 29.58 ±1.6% | 29.73 ±0.4% | 31.44 ±1.3% | 41.77 ±2.8% | 38.48 ±3.5% | 1.41 | 1.45 | 1.34 | 1.3 |
| Builder printf, FileWriter write | fmt::print to a FILE (C++) | 30.16 ±4.4% | 30.05 ±2.0% | 31.95 ±2.1% | 67.49 ±4.0% | – | 2.24 | 2.24 | 2.12 | – |
| Builder printf, FileWriter write | fprintf (C) | 30.18 ±2.2% | 30.50 ±1.9% | 31.97 ±2.2% | 74.42 ±1.6% | – | 2.47 | 2.44 | 2.31 | – |
| Builder printf, FileWriter write | File.Writer print (Zig) | 29.96 ±1.4% | 30.60 ±0.8% | 31.56 ±1.3% | 19.22 ±1.1% | – | 0.642 | 0.633 | 0.605 | – |
| list insert, remove 1000 ints | std::vector (C++) | 37.49 ±1.7% | 37.69 ±1.1% | 38.31 ±2.4% | 38.73 ±2.5% | – | 1.03 | 1.02 | 1.03 | – |
| list insert, remove 1000 ints | Vec (Rust) | 38.54 ±2.1% | 38.83 ±1.1% | 39.62 ±4.9% | 38.45 ±1.8% | 38.02 ±1.2% | 0.998 | 1.01 | 0.96 | 1.02 |
| list insert, remove 1000 ints | ArrayList (Zig) | 37.56 ±3.6% | 39.21 ±2.7% | 38.81 ±3.3% | 37.89 ±1.1% | – | 1.01 | 1 | 0.99 | – |
| list extend 8 to 4096 ints | std::vector (C++) | 1196.43 ±1.8% | 1122.74 ±1.3% | 1090.77 ±2.0% | 2017.73 ±2.4% | – | 1.69 | 2.09 | 1.84 | – |
| list extend 8 to 4096 ints | Vec (Rust) | 1189.86 ±1.1% | 1125.82 ±1.1% | 1100.99 ±1.4% | 1013.42 ±1.9% | 1104.77 ±1.8% | 0.852 | 0.954 | 0.918 | 0.995 |
| list extend 8 to 4096 ints | ArrayList (Zig) | 1202.25 ±2.7% | 1135.56 ±1.2% | 1089.56 ±1.0% | 1081.70 ±1.8% | – | 0.9 | 1 | 1.01 | – |
| Map get, hit | unordered_map (C++) | 5.81 ±2.9% | 5.83 ±2.1% | 5.72 ±2.0% | 17.09 ±6.6% | – | 2.94 | 2.55 | 2.92 | – |
| Map get, hit | flat_hash_map (C++) | 5.91 ±2.2% | 5.99 ±4.3% | 5.80 ±1.7% | 12.20 ±3.9% | – | 2.06 | 1.99 | 2.02 | – |
| Map get, hit | HashMap SipHash (Rust) | 5.95 ±2.3% | 5.98 ±3.4% | 5.91 ±1.6% | 16.73 ±3.6% | 16.31 ±1.3% | 2.81 | 3.04 | 2.7 | 2.73 |
| Map get, hit | HashMap foldhash (Rust) | 5.72 ±1.2% | 5.94 ±1.5% | 5.83 ±2.3% | 6.29 ±2.5% | 6.03 ±1.8% | 1.1 | 1.02 | 1.01 | 1.04 |
| Map get, hit | StringHashMap (Zig) | 5.73 ±1.8% | 5.78 ±1.6% | 5.67 ±1.5% | 6.62 ±1.5% | – | 1.16 | 1.08 | 1.17 | – |
| Map get, miss | unordered_map (C++) | 3.19 ±1.4% | 3.21 ±2.2% | 3.22 ±3.7% | 16.70 ±5.9% | – | 5.24 | 5.59 | 5.59 | – |
| Map get, miss | flat_hash_map (C++) | 3.21 ±1.6% | 3.34 ±3.0% | 3.23 ±1.3% | 7.26 ±4.6% | – | 2.26 | 2.21 | 2.23 | – |
| Map get, miss | HashMap SipHash (Rust) | 3.21 ±1.5% | 3.25 ±2.0% | 3.22 ±1.7% | 15.87 ±2.8% | 15.50 ±3.8% | 4.95 | 4.63 | 4.93 | 4.72 |
| Map get, miss | HashMap foldhash (Rust) | 3.22 ±2.4% | 3.21 ±3.2% | 3.08 ±1.8% | 2.96 ±2.2% | 3.12 ±1.8% | 0.921 | 0.911 | 0.956 | 0.978 |
| Map get, miss | StringHashMap (Zig) | 3.12 ±2.1% | 3.15 ±0.6% | 3.09 ±2.2% | 5.98 ±2.6% | – | 1.91 | 1.86 | 2.28 | – |
| Map walk 10000 | unordered_map (C++) | 5448.34 ±2.6% | 5432.05 ±1.7% | 8098.50 ±1.2% | 26736.97 ±2.1% | – | 4.91 | 5.05 | 3.32 | – |
| Map walk 10000 | flat_hash_map (C++) | 5463.59 ±3.4% | 5415.39 ±2.7% | 8117.83 ±2.2% | 11171.84 ±3.3% | – | 2.04 | 1.99 | 1.34 | – |
| Map walk 10000 | HashMap SipHash (Rust) | 5407.06 ±1.2% | 5356.42 ±1.6% | 8131.69 ±3.5% | 4965.12 ±0.5% | 5117.79 ±1.8% | 0.918 | 0.942 | 0.617 | 0.968 |
| Map walk 10000 | HashMap foldhash (Rust) | 5379.28 ±1.3% | 5298.38 ±0.7% | 8098.90 ±1.3% | 5025.71 ±1.8% | 5095.00 ±1.5% | 0.934 | 0.958 | 0.622 | 0.957 |
| Map walk 10000 | StringHashMap (Zig) | 5373.12 ±0.9% | 5372.72 ±3.8% | 8076.06 ±3.2% | 9845.10 ±0.8% | – | 1.83 | 1.83 | 1.07 | – |
| Map put 10000 u64 | unordered_map (C++) | 119481.50 ±1.7% | 118834.09 ±0.8% | 118684.14 ±0.5% | 401800.34 ±1.2% | – | 3.36 | 3.43 | 3.41 | – |
| Map put 10000 u64 | flat_hash_map (C++) | 120345.00 ±2.2% | 118841.38 ±0.9% | 123300.14 ±4.4% | 319965.88 ±2.1% | – | 2.66 | 2.66 | 2.54 | – |
| Map put 10000 u64 | HashMap SipHash (Rust) | 121150.13 ±3.0% | 120104.66 ±2.0% | 120139.24 ±1.6% | 270496.84 ±2.2% | 265215.31 ±2.5% | 2.23 | 2.2 | 2.22 | 2.2 |
| Map put 10000 u64 | HashMap foldhash (Rust) | 120747.45 ±2.1% | 118543.95 ±1.6% | 119177.83 ±2.2% | 108772.78 ±2.5% | 108349.45 ±2.6% | 0.901 | 0.907 | 0.904 | 0.91 |
| Map put 10000 u64 | AutoArrayHashMap (Zig) | 117479.23 ±0.4% | 118633.92 ±1.6% | 118399.65 ±0.4% | 84803.87 ±3.3% | – | 0.722 | 0.664 | 0.695 | – |
| OrderedMap put 1M u64 | map (C++) | 209261384.00 ±3.3% | 216133715.00 ±1.6% | 196489324.00 ±1.9% | 635220352.00 ±3.8% | – | 3.04 | 3.03 | 2.96 | – |
| OrderedMap put 1M u64 | btree_map (C++) | 100368768.00 ±1.6% | 101247205.00 ±3.9% | 88573704.00 ±5.5% | 128425798.00 ±2.4% | – | 1.28 | 1.25 | 1.21 | – |
| OrderedMap put 1M u64 | BTreeMap (Rust) | 101497140.00 ±2.2% | 102647728.00 ±2.8% | 85818780.00 ±2.7% | 161451017.00 ±2.9% | 152159752.00 ±4.2% | 1.59 | 1.53 | 1.51 | 1.61 |
| OrderedMap put 1M u64 | Treap (Zig) | 210599306.00 ±2.6% | 211575204.00 ±2.9% | 192058155.00 ±1.3% | 898795688.00 ±2.9% | – | 4.27 | 4.22 | 4.1 | – |
| OrderedMap get 1M, hit | map (C++) | 142.38 ±6.3% | 145.40 ±5.7% | 148.49 ±3.3% | 277.02 ±3.7% | – | 1.95 | 1.95 | 1.97 | – |
| OrderedMap get 1M, hit | btree_map (C++) | 151.13 ±2.8% | 152.35 ±2.5% | 149.16 ±4.2% | 171.11 ±3.7% | – | 1.13 | 1.17 | 1.05 | – |
| OrderedMap get 1M, hit | BTreeMap (Rust) | 131.96 ±3.7% | 143.00 ±4.1% | 142.07 ±4.6% | 196.42 ±3.8% | 193.20 ±2.5% | 1.49 | 1.41 | 1.42 | 1.37 |
| OrderedMap get 1M, hit | Treap (Zig) | 134.58 ±2.8% | 152.36 ±3.6% | 136.26 ±2.7% | 765.31 ±3.0% | – | 5.69 | 6.27 | 5.9 | – |
| OrderedMap get 1M, miss | map (C++) | 157.93 ±10.2% | 157.39 ±6.4% | 152.12 ±5.1% | 305.44 ±6.6% | – | 1.93 | 2.06 | 2.11 | – |
| OrderedMap get 1M, miss | btree_map (C++) | 157.60 ±4.3% | 163.44 ±4.4% | 160.45 ±4.8% | 161.22 ±4.1% | – | 1.02 | 1.11 | 1.04 | – |
| OrderedMap get 1M, miss | BTreeMap (Rust) | 159.09 ±3.9% | 147.04 ±6.3% | 145.51 ±3.4% | 235.03 ±3.8% | 249.59 ±5.7% | 1.48 | 1.68 | 1.74 | 1.72 |
| OrderedMap get 1M, miss | Treap (Zig) | 138.56 ±6.0% | 143.17 ±3.3% | 145.62 ±3.4% | 1075.67 ±3.5% | – | 7.76 | 7.09 | 7.21 | – |
| OrderedMap walk 1M | map (C++) | 4696249.00 ±7.8% | 5294431.00 ±9.5% | 4848289.00 ±9.9% | 123165905.00 ±2.2% | – | 26.2 | 22.2 | 24.7 | – |
| OrderedMap walk 1M | btree_map (C++) | 4602657.75 ±7.3% | 4069464.25 ±2.8% | 4183494.75 ±4.1% | 10929085.00 ±6.0% | – | 2.37 | 2.49 | 2.4 | – |
| OrderedMap walk 1M | BTreeMap (Rust) | 4633863.00 ±8.6% | 4044890.50 ±6.4% | 4182579.00 ±3.0% | 17052265.00 ±3.7% | 16413324.00 ±0.9% | 3.68 | 4.03 | 3.84 | 4.02 |
| OrderedMap walk 1M | Treap (Zig) | 4418932.75 ±8.8% | 4495896.25 ±6.5% | 4300807.25 ±7.5% | 118130909.00 ±1.4% | – | 26.7 | 25.7 | 27.4 | – |
| OrderedMap range 16 | map (C++) | 214.07 ±5.2% | 220.26 ±8.4% | 224.61 ±7.4% | 2040.17 ±3.2% | – | 9.53 | 9.52 | 9.03 | – |
| OrderedMap range 16 | btree_map (C++) | 233.18 ±2.9% | 237.96 ±4.7% | 228.20 ±1.8% | 310.99 ±4.9% | – | 1.33 | 1.29 | 1.37 | – |
| OrderedMap range 16 | BTreeMap (Rust) | 210.91 ±4.6% | 205.90 ±1.0% | 232.62 ±3.9% | 465.13 ±1.9% | 470.07 ±3.7% | 2.21 | 2.25 | 2.18 | 2.07 |
| OrderedMap range 16 | Treap (Zig) | 211.54 ±5.0% | 208.14 ±2.6% | 196.57 ±3.8% | 2436.39 ±4.4% | – | 11.5 | 11.4 | 12.3 | – |
| OrderedMap get Str, hit | map (C++) | 82.43 ±1.6% | 86.00 ±1.7% | 85.38 ±2.5% | 117.59 ±1.4% | – | 1.43 | 1.35 | 1.34 | – |
| OrderedMap get Str, hit | btree_map (C++) | 82.99 ±2.3% | 85.77 ±1.7% | 83.28 ±1.7% | 126.60 ±1.8% | – | 1.53 | 1.48 | 1.52 | – |
| OrderedMap get Str, hit | BTreeMap (Rust) | 84.20 ±3.8% | 85.38 ±2.3% | 83.01 ±1.6% | 81.43 ±5.4% | 81.80 ±2.1% | 0.967 | 0.981 | 0.973 | 0.998 |
| OrderedMap get Str, hit | Treap (Zig) | 81.80 ±0.8% | 86.11 ±1.6% | 82.93 ±1.1% | 92.50 ±0.5% | – | 1.13 | 1.12 | 1.13 | – |
| SegmentedList push 1M u32 | std::deque (C++) | 1369716.50 ±3.2% | 1340003.62 ±2.4% | 1302706.00 ±1.1% | 2388111.75 ±2.0% | – | 1.74 | 1.72 | 1.75 | – |
| SegmentedList push 1M u32 | Vec (Rust) | 204957.88 ±1.1% | 205112.25 ±0.8% | 203794.50 ±1.9% | 417372.06 ±3.7% | 425925.47 ±2.2% | 2.04 | 2.02 | 1.99 | 1.99 |
| SegmentedList push 1M u32 | List (std) | 206147.52 ±1.8% | 207264.78 ±2.1% | 204480.39 ±2.5% | 257168.91 ±3.7% | – | 1.25 | 2.01 | 1.99 | – |
| SegmentedList push 1M 32-byte | std::deque (C++) | 12044389.00 ±2.1% | 11974614.00 ±2.3% | 11673220.00 ±2.4% | 17457927.00 ±2.7% | – | 1.45 | 1.48 | 1.45 | – |
| SegmentedList push 1M 32-byte | Vec (Rust) | 7417004.00 ±6.0% | 7239391.00 ±2.9% | 7504871.00 ±3.0% | 19242442.00 ±3.0% | 19432519.00 ±2.2% | 2.59 | 2.69 | 2.59 | 2.68 |
| SegmentedList push 1M 32-byte | List (std) | 10076233.00 ±1.7% | 9671566.50 ±1.6% | 9575902.00 ±3.0% | 18993828.00 ±3.8% | – | 1.89 | 1.9 | 1.93 | – |
| SegmentedList push 2x500K, arena | List (std) | 465277.84 ±2.1% | 446489.44 ±1.1% | 451657.22 ±2.9% | 507268.25 ±2.1% | – | 1.09 | 1.07 | 1.1 | – |
| SegmentedList at, 1M u32 | std::deque (C++) | 1.70 ±0.9% | 1.71 ±3.2% | 1.34 ±5.7% | 1.56 ±2.5% | – | 0.921 | 0.933 | 1.12 | – |
| SegmentedList at, 1M u32 | Vec (Rust) | 1.73 ±2.9% | 1.68 ±2.7% | 1.35 ±5.1% | 1.03 ±2.4% | 0.97 ±1.7% | 0.594 | 0.589 | 0.71 | 0.576 |
| SegmentedList at, 1M u32 | List (std) | 1.74 ±2.0% | 1.67 ±1.2% | 1.32 ±3.8% | 0.67 ±1.7% | – | 0.388 | 0.397 | 0.437 | – |
| SegmentedList iter, 1M u32 | std::deque (C++) | 33964.82 ±4.2% | 33443.03 ±3.4% | 32937.01 ±1.7% | 332138.72 ±2.8% | – | 9.78 | 9.7 | 9.82 | – |
| SegmentedList iter, 1M u32 | Vec (Rust) | 34355.17 ±2.1% | 33418.70 ±2.2% | 33444.61 ±1.8% | 35031.81 ±3.7% | 33139.94 ±2.4% | 1.02 | 1 | 0.968 | 1 |
| SegmentedList iter, 1M u32 | List (std) | 34539.37 ±1.9% | 33430.39 ±2.6% | 34132.70 ±6.6% | 34068.90 ±3.0% | – | 0.986 | 0.981 | 0.969 | – |
| sort::sort 100000 ints | qsort (C) | 924231.62 ±1.1% | 931133.31 ±1.3% | 947140.69 ±2.5% | 7051845.50 ±0.8% | – | 7.63 | 7.59 | 7.48 | – |
| sort::sort 100000 ints | std::sort (C++) | 954151.56 ±2.8% | 953794.56 ±1.4% | 936027.50 ±1.2% | 3652383.00 ±2.8% | – | 3.83 | 3.81 | 3.91 | – |
| sort::sort 100000 ints | sort_unstable (Rust) | 945900.88 ±2.9% | 942436.12 ±1.4% | 939075.50 ±1.9% | 936178.56 ±1.4% | 934316.31 ±1.6% | 0.99 | 0.982 | 1 | 0.981 |
| sort::sort 100000 ints | mem.sortUnstable (Zig) | 931341.50 ±1.1% | 932885.12 ±1.7% | 933034.62 ±2.3% | 3496577.75 ±2.2% | – | 3.75 | 3.77 | 3.8 | – |
| sort::sort_with 100000 ints | qsort (C) | 931184.50 ±2.8% | 933829.00 ±1.3% | 929048.50 ±1.9% | 7114463.00 ±2.3% | – | 7.64 | 7.55 | 7.58 | – |
| sort::sort_with 100000 ints | std::sort, lambda (C++) | 943025.06 ±3.3% | 937489.12 ±0.7% | 933338.56 ±0.6% | 3598766.25 ±2.5% | – | 3.82 | 3.8 | 3.8 | – |
| sort::sort_with 100000 ints | sort_unstable_by (Rust) | 931420.75 ±1.5% | 934077.44 ±0.9% | 928002.25 ±0.9% | 911156.06 ±1.6% | 903930.44 ±1.0% | 0.978 | 0.974 | 0.989 | 0.968 |
| sort::sort_with 100000 ints | mem.sortUnstable, sort.desc (Zig) | 931541.25 ±1.7% | 928005.69 ±0.4% | 925193.94 ±0.3% | 3454814.00 ±1.3% | – | 3.71 | 3.73 | 3.74 | – |
| sort::sort_stable 100000 ints | qsort (C) | 1177404.62 ±2.1% | 1177140.75 ±1.5% | 1161492.69 ±1.0% | 6707633.50 ±1.8% | – | 5.7 | 5.7 | 5.73 | – |
| sort::sort_stable 100000 ints | std::stable_sort (C++) | 1201331.81 ±1.5% | 1208446.50 ±1.1% | 1194372.69 ±2.1% | 2506755.00 ±1.3% | – | 2.09 | 2.09 | 2.13 | – |
| sort::sort_stable 100000 ints | sort (Rust) | 1215456.88 ±1.9% | 1193880.19 ±1.1% | 1208595.75 ±1.2% | 1194692.88 ±1.1% | 1187858.19 ±1.8% | 0.983 | 0.982 | 1.01 | 0.976 |
| sort::sort_stable 100000 ints | mem.sort (Zig) | 1197051.75 ±1.4% | 1209951.12 ±1.8% | 1215548.44 ±2.5% | 4689922.50 ±1.7% | – | 3.92 | 3.97 | 3.92 | – |
| validate 64 KiB ASCII | simdutf (C++) | 736.56 ±1.7% | 753.43 ±0.9% | 735.03 ±0.7% | 618.26 ±2.1% | – | 0.839 | 0.814 | 0.83 | – |
| validate 64 KiB ASCII | str::from_utf8 (Rust) | 745.66 ±1.3% | 754.64 ±1.2% | 746.09 ±1.3% | 884.97 ±2.1% | 893.50 ±1.6% | 1.19 | 1.17 | 2.31 | 1.19 |
| validate 64 KiB ASCII | unicode.utf8ValidateSlice (Zig) | 746.42 ±1.8% | 758.44 ±0.9% | 751.37 ±1.3% | 879.70 ±2.0% | – | 1.18 | 1.15 | 1.17 | – |
| validate 64 KiB ASCII, é every 1 KiB | simdutf (C++) | 524.88 ±1.5% | 522.40 ±1.2% | 519.08 ±3.5% | 720.74 ±1.1% | – | 1.37 | 1.39 | 1.38 | – |
| validate 64 KiB ASCII, é every 1 KiB | str::from_utf8 (Rust) | 511.42 ±2.4% | 520.56 ±1.5% | 515.01 ±2.3% | 1831.20 ±3.4% | 1209.69 ±2.8% | 3.58 | 2.33 | 2.41 | 2.47 |
| validate 64 KiB ASCII, é every 1 KiB | unicode.utf8ValidateSlice (Zig) | 500.37 ±1.6% | 524.83 ±2.2% | 515.69 ±1.2% | 24699.66 ±1.9% | – | 49.4 | 25 | 25.2 | – |
| validate 64 KiB Cyrillic | simdutf (C++) | 3486.43 ±7.0% | 3488.90 ±9.6% | 3442.51 ±2.4% | 4225.53 ±7.7% | – | 1.21 | 1.21 | 1.24 | – |
| validate 64 KiB Cyrillic | str::from_utf8 (Rust) | 3269.26 ±2.9% | 3300.03 ±0.9% | 3225.86 ±1.3% | 29019.74 ±2.7% | 25024.71 ±2.0% | 8.88 | 7.59 | 8.78 | 7.56 |
| validate 64 KiB Cyrillic | unicode.utf8ValidateSlice (Zig) | 3325.98 ±1.2% | 3315.79 ±1.0% | 3281.72 ±1.9% | 95295.78 ±1.7% | – | 28.7 | 28.5 | 28.9 | – |
| count 64 KiB Cyrillic | simdutf (C++) | 460.53 ±3.0% | 466.33 ±1.9% | 460.47 ±3.4% | 480.50 ±1.3% | – | 1.04 | 1.04 | 1.05 | – |
| count 64 KiB Cyrillic | chars().count() (Rust) | 468.19 ±1.3% | 467.02 ±1.3% | 463.51 ±1.4% | 1850.44 ±6.6% | 1832.78 ±6.0% | 3.95 | 3.89 | 3.99 | 3.97 |
| count 64 KiB Cyrillic | unicode.utf8CountCodepoints (Zig) | 458.54 ±0.9% | 465.27 ±1.2% | 464.28 ±1.8% | 27191.85 ±1.4% | – | 59.3 | 74.1 | 72.4 | – |
| find "the zebra" 64 KiB | memmem (C) | 6480.13 ±1.6% | 6476.13 ±2.9% | 5617.50 ±1.2% | 6353.66 ±1.3% | – | 0.98 | 0.976 | 1.12 | – |
| find "the zebra" 64 KiB | string_view::find (C++) | 6602.44 ±2.7% | 6512.21 ±1.9% | 5622.36 ±1.7% | 67386.58 ±1.6% | – | 10.2 | 10.9 | 12.1 | – |
| find "the zebra" 64 KiB | memchr::memmem (Rust) | 6611.43 ±2.5% | 6542.30 ±1.9% | 5722.62 ±1.4% | 850.04 ±1.7% | 933.03 ±1.9% | 0.129 | 0.137 | 0.149 | 0.149 |
| find "the zebra" 64 KiB | str::find (Rust) | 6545.53 ±2.3% | 6392.64 ±0.6% | 5631.90 ±1.2% | 26449.48 ±1.7% | 26005.07 ±1.7% | 4.04 | 4.04 | 4.7 | 4.31 |
| find "the zebra" 64 KiB | mem.find (Zig) | 6392.45 ±2.1% | 6435.04 ±1.0% | 5553.36 ±0.9% | 27921.02 ±1.7% | – | 4.37 | 4.34 | 5.04 | – |
| find "zebra" 64 KiB | memmem (C) | 431.60 ±0.9% | 430.68 ±1.1% | 433.35 ±0.9% | 7264.94 ±1.0% | – | 16.8 | 16.9 | 16.7 | – |
| find "zebra" 64 KiB | string_view::find (C++) | 443.06 ±1.9% | 438.29 ±2.5% | 438.50 ±1.0% | 437.50 ±1.9% | – | 0.987 | 1.01 | 0.995 | – |
| find "zebra" 64 KiB | memchr::memmem (Rust) | 441.70 ±1.9% | 442.10 ±0.8% | 442.17 ±2.0% | 853.44 ±2.2% | 951.08 ±2.9% | 1.93 | 2.01 | 1.92 | 2.13 |
| find "zebra" 64 KiB | str::find (Rust) | 432.26 ±1.3% | 432.11 ±1.2% | 431.53 ±1.2% | 7083.42 ±2.3% | 7281.41 ±1.2% | 16.4 | 20.4 | 17.5 | 16.7 |
| find "zebra" 64 KiB | mem.find (Zig) | 430.00 ±1.3% | 433.35 ±1.5% | 435.21 ±0.8% | 39725.11 ±2.0% | – | 92.4 | 91.2 | 91.6 | – |
| find "tehn" 64 KiB | memmem (C) | 581.42 ±1.0% | 579.50 ±0.6% | 565.12 ±1.2% | 8832.98 ±1.1% | – | 15.2 | 15.2 | 15.8 | – |
| find "tehn" 64 KiB | string_view::find (C++) | 585.17 ±1.0% | 580.50 ±1.0% | 572.95 ±2.4% | 60776.58 ±1.2% | – | 104 | 109 | 112 | – |
| find "tehn" 64 KiB | memchr::memmem (Rust) | 586.62 ±1.3% | 581.82 ±1.0% | 574.46 ±1.5% | 791.42 ±1.6% | 833.40 ±1.2% | 1.35 | 1.29 | 1.34 | 1.4 |
| find "tehn" 64 KiB | str::find (Rust) | 572.79 ±0.5% | 576.89 ±1.3% | 561.50 ±0.8% | 15362.18 ±1.5% | 15338.39 ±2.5% | 26.8 | 27.6 | 28.1 | 26.8 |
| find "tehn" 64 KiB | mem.find (Zig) | 584.07 ±1.4% | 577.87 ±1.0% | 547.92 ±1.5% | 112916.74 ±0.5% | – | 193 | 194 | 200 | – |
| rfind "tehn" 64 KiB | string_view::rfind (C++) | 823.41 ±1.7% | 804.04 ±1.4% | 805.01 ±1.7% | 122722.08 ±1.5% | – | 149 | 147 | 147 | – |
| rfind "tehn" 64 KiB | memchr::memmem::rfind (Rust) | 827.26 ±0.7% | 841.85 ±5.5% | 807.40 ±3.1% | 26039.26 ±2.9% | 25368.97 ±3.0% | 31.5 | 31 | 31.8 | 31.4 |
| rfind "tehn" 64 KiB | str::rfind (Rust) | 835.09 ±2.0% | 807.41 ±2.3% | 807.07 ±0.9% | 22417.60 ±3.9% | 24892.98 ±1.4% | 26.8 | 28.2 | 27.5 | 30.6 |
| rfind "tehn" 64 KiB | mem.findLast (Zig) | 803.84 ±1.4% | 806.83 ±0.6% | 806.93 ±0.6% | 108298.92 ±1.4% | – | 135 | 134 | 134 | – |
| find any of "xyz" 64 KiB | strcspn (C) | 690.95 ±0.9% | 693.31 ±4.3% | 753.18 ±1.1% | 2567.14 ±3.4% | – | 3.72 | 3.58 | 3.33 | – |
| find any of "xyz" 64 KiB | string_view::find_first_of (C++) | 701.90 ±1.8% | 698.36 ±2.8% | 751.14 ±1.0% | 119424.52 ±2.2% | – | 170 | 173 | 159 | – |
| find any of "xyz" 64 KiB | memchr::memchr3 (Rust) | 700.84 ±2.3% | 701.61 ±0.8% | 849.70 ±12.3% | 648.88 ±3.1% | 653.95 ±2.6% | 0.926 | 0.92 | 0.804 | 0.933 |
| find any of "xyz" 64 KiB | mem.findAny (Zig) | 694.83 ±1.1% | 704.50 ±3.2% | 753.12 ±1.7% | 47310.40 ±1.5% | – | 68.1 | 74.2 | 62.8 | – |
| find any of 8 bytes 64 KiB | strcspn (C) | 1395.47 ±6.0% | 1347.44 ±2.4% | 1502.69 ±3.4% | 2617.05 ±2.4% | – | 1.88 | 1.91 | 1.74 | – |
| find any of 8 bytes 64 KiB | string_view::find_first_of (C++) | 1333.03 ±4.8% | 1448.87 ±4.5% | 1454.33 ±3.5% | 118979.61 ±1.7% | – | 89.3 | 84.3 | 82.8 | – |
| find any of 8 bytes 64 KiB | position over a table (Rust) | 1429.10 ±2.0% | 1421.90 ±4.6% | 1485.90 ±3.4% | 27276.66 ±1.2% | 15607.31 ±2.5% | 19.1 | 19.2 | 18.1 | 11.6 |
| find any of 8 bytes 64 KiB | mem.findAny (Zig) | 1420.72 ±3.9% | 1407.21 ±3.6% | 1434.61 ±2.3% | 116793.09 ±3.8% | – | 82.2 | 86.7 | 79.5 | – |

## Contenders

| Contender | Version | Where its code comes from | Chooses instructions at run time |
| --- | --- | --- | --- |
| glibc's `qsort`, `snprintf`, `strtoll`, `strtod` and `memmem` | glibc 2.39 | precompiled library | no: one implementation each, none an IFUNC |
| glibc's `strcspn` | glibc 2.39 | precompiled library | yes: an IFUNC, here its SSE4.2 version, `pcmpistri` over 16 bytes a step |
| glibc's `fwrite`, `fputs`, `fputc` and `fprintf` over a stream with a 64 KiB `setvbuf` buffer | glibc 2.39 | precompiled library | their copies into the buffer call `memcpy`, which glibc picks at run time, as it does for std's `FileWriter` |
| zlib's `crc32` | zlib 1.3 | precompiled library | no: a table, with no PCLMULQDQ code in Ubuntu's `libz.so.1.3` |
| `libdeflate_crc32` | libdeflate 1.19 | precompiled library | yes: PCLMULQDQ, or VPCLMULQDQ on 128-bit registers; Ubuntu's `libdeflate.so.0` has no wider code |
| `rapidhash_withSeed` | `rapidhash.h` at commit `1ae7842f` | header compiled as C by cove's build, with the run's flags | no |
| a bump allocator, an offset and a capacity over one `malloc` of 1 MiB | `bench/compare/source/bump.h` | header compiled as C by cove's build, with the run's flags | no |
| a ring buffer, the classic power-of-two ring with head and tail counters, grown by `realloc` | `bench/compare/source/c_ring.h` | header compiled as C by cove's build, with the run's flags | no |
| `std::sort`, `std::stable_sort`, `std::unordered_map`, `std::hash`, `std::string_view::find`, `rfind` and `find_first_of`, `std::string` with `std::to_string`, `std::pmr::monotonic_buffer_resource` over a 1 MiB buffer, `std::vector` with `insert` and `erase`, `std::priority_queue` by `std::greater` or a `>` on the key over a reserved `std::vector`, `std::deque`, `std::map` with `find` and `lower_bound` | libstdc++ 13 | headers compiled with the run's flags; `monotonic_buffer_resource`'s `release` precompiled in `libstdc++.so` | no |
| `std::bitset<N>` with `_Find_first` and `_Find_next` | libstdc++ 13 | header compiled with the run's flags | no |
| `std::ofstream` with `<<`, over a 64 KiB buffer given by `pubsetbuf` | libstdc++ 13 | precompiled in `libstdc++.so` (`basic_filebuf<char>`, `__ostream_insert`) | its copies call glibc's `memcpy` |
| `std::to_chars` and `std::from_chars` | libstdc++ 13 | precompiled in `libstdc++.so` for floating point; headers for integers | no |
| `absl::flat_hash_map` with `absl::Hash` | Abseil 20220623 | header template compiled with the run's flags, over Ubuntu's precompiled hash and table libraries | no |
| `absl::btree_map` with `find` and `lower_bound` | Abseil 20220623 | header template compiled with the run's flags | no |
| `absl::StrAppend` | Abseil 20220623 | header compiled with the run's flags, over Ubuntu's precompiled `absl_strings` | no |
| {fmt}'s `format_to` and `memory_buffer`, and `fmt::print` to a `FILE *` with a 64 KiB `setvbuf` buffer, standing in for C++23's `std::print`, which libstdc++ 13 lacks | {fmt} 9.1.0 | header-only (`FMT_HEADER_ONLY`), compiled with the run's flags | no |
| simdutf's validation and counting | simdutf 9.5.1 | precompiled static library (`make simdutf`) | yes: the widest of its kernels the processor runs |
| `sort_unstable`, `sort`, `HashMap`, `DefaultHasher`, `Display`, `Debug`, `str::parse`, `str::from_utf8`, `chars().count()`, `str::find`, `str::rfind`, `iter().position` over a `[bool; 256]` table, `String` with `push_str` and `write!`, `Vec` with `insert`, `remove`, `extend_from_slice`, `push`, checked indexing and `iter()`, `BinaryHeap::with_capacity` of `Reverse` or of a reversed `Ord`, `VecDeque`, `BTreeMap` with `get` and `range`, `BufWriter::with_capacity(65536, …)` over a `File` with `write_all` and `write!` | the standard library of rustc 1.97.1, or of 1.89.0 in the `Rust LLVM 20` columns | the bitcode the toolchain ships, compiled again by fat LTO with the run's flags | no |
| `itoa`, `zmij`, `foldhash`, `memchr::memmem`, `memchr::memmem::rfind`, `memchr::memchr3`, bumpalo's `Bump` with `alloc` and `alloc_str` | crates of `Cargo.lock` | compiled with the run's flags | `memchr::memmem` and `memchr::memchr3`: yes, SSE2 or AVX2; `memmem::rfind`: no, its reverse finder runs Rabin–Karp or Two-Way |
| `bit_set::BitSet<u64>` | bit-set 0.8.0, over bit-vec 0.8.0 | compiled with the run's flags | no |
| `crc32fast` | crc32fast 1.5.2 | compiled with the run's flags | yes: AVX-512 VPCLMULQDQ, PCLMULQDQ or a table |
| `zlib_rs::crc32::crc32` | zlib-rs 0.6.8 | compiled with the run's flags, its default features | yes: PCLMULQDQ or a table |
| `mem.sortUnstable`, `mem.sort`, `StringHashMap`, `AutoArrayHashMapUnmanaged`, `fmt.printInt`, `fmt.float.render`, `fmt.parseInt`, `fmt.parseFloat`, `hash.XxHash3`, `hash.Wyhash`, `SipHash64(1, 3)`, `hash.Crc32`, `unicode.utf8ValidateSlice`, `unicode.utf8CountCodepoints`, `mem.find`, `mem.findLast`, `mem.findAny`, `ArrayList(u8)` with `ensureUnusedCapacity`, `appendSliceBounded`, `fmt.printInt` and `print`, and over a buffer by `initBuffer`, `heap.FixedBufferAllocator` over 1 MiB and `heap.ArenaAllocator` over the page allocator, with `create` and `dupe`, `ArrayList(i32)` with `insert`, `orderedRemove` and `appendSlice`, `PriorityQueue` with `ensureTotalCapacityPrecise`, `push` and `pop`, `Deque` with `pushBack`, `pushFront`, `popFront` and `at`, `bit_set.DynamicBitSet` with `set`, `isSet`, `setUnion`, `count` and `iterator`, `Treap` with `getEntryFor`, `inorderIterator` and `next`, its nodes allocated one by one, `Io.File.Writer` over a 64 KiB buffer, streaming, with `writeAll`, `writeByte` and `print`, on `Io.Threaded`'s single-threaded `Io` | the standard library of Zig 0.17.1 | compiled from source with the loops, with the run's `-mcpu` | no: `utf8ValidateSlice` and `mem.find` take their vector width from `-mcpu` at compile time; `hash.Crc32` reads a table one byte at a time |

`boost::dynamic_bitset` is not installed and Rust's `fixedbitset` and `bitvec` are not in cargo's cache, so they are not
measured.

The last column comes from each library as built here: its disassembly, and for a choice made at run time the source
that makes it. crc32fast compiles its AVX-512 VPCLMULQDQ path on rustc 1.89 and later, and both flag sets' archives hold
it; this Ryzen 9 7900 has the features, so `crc32fast` runs it in both sets. zlib-rs compiles its VPCLMULQDQ path only
when AVX-512 is enabled at compile time, which neither set does, so it runs PCLMULQDQ. std's `crc32::update` chooses at
run time too, the widest carry-less-multiply fold the processor runs, here the 512-bit one in both sets, and since plan
`std-text-speed` so do `utf8::validate`'s kernel and `Str::find`'s pair search, here AVX2 in both sets, and since plan `std-string-additions` `Str::rfind`'s pair search and `Str::find_any`'s kernels, AVX2 here, and `pcmpestri` for texts below 32 bytes, which no row measures, and since plan `std-utf8-count-speed` `utf8::count`'s kernel, AVX2 in both sets, and since plan `std-bit-set` `BitSet::count`'s kernel, `vpopcntq` in both sets; the validation
and search rows that predate that plan show portable code at default flags. Its other code is chosen at compile time;
the `x86-64-v3` table is where both sides may use the same instructions. Rust's `str::from_utf8` is scalar code, a word at a time, in the `x86-64-v3`
archive too: its disassembly there holds no vector register. Zig's `utf8CountCodepoints` skips ASCII a word at a time,
then steps one sequence at a time by its lead byte; its source also decodes each sequence, only to report an error, and
the loop's `catch unreachable` lets ReleaseFast drop that decoding, so like the other counts the row checks nothing.
`mem.find` builds a Boyer–Moore–Horspool table of 256 entries on each call.

The reference `rapidhash.h` declares its functions always inlined, so its loop holds the whole hash with no call. std's
`hash::rapidhash` is `inline` up to 16 bytes, a hint, and calls an out-of-line function above.

Every arena contender reuses one region of 1 MiB, freed where std's loop resets: the C bump allocator over one `malloc`,
`monotonic_buffer_resource` over a static buffer with no upstream memory, bumpalo's `Bump` made once per thread with
that capacity, Zig's `FixedBufferAllocator` over a static buffer, and its `ArenaAllocator` over the page allocator,
which keeps one chunk after its first reset with `retain_capacity`. Zig's two are called through `std.mem.Allocator`,
its allocator interface, as Zig code calls them; Zig 0.17.1's `ArenaAllocator` is thread-safe and pays an atomic add and
a compare-and-swap per allocation.

## How it measures

- **One clock.** `std::bench` times every contender, std's and the others alike, so every figure comes from the same
  calibration, the same 21 samples and the same median ([std::bench](std/bench.md)). Each figure is nanoseconds per
  operation, and its spread half the interquartile range.
- **Loops in each language.** Every contender is one loop function with the same C signature, which runs the work `n`
  times: std's, the C libraries' and simdutf's in Cove, C++'s as `extern "C"` functions, Rust's as `#[no_mangle] extern
  "C"` functions, Zig's as `export fn` functions. The call through a pointer happens once per sample of 10 ms or more,
  never per operation. Each loop reads its inputs again in every iteration, so no compiler can move a length test out of
  the loop on one side only.
- **The same inputs.** Cove makes the inputs once from fixed generators, those of std's own benchmarks in `tests/std`,
  and hands them to every loop by pointer, so all sides read the same bytes.
- **The same `keep`.** Every loop passes its inputs and its result to a `keep` that does what `bench::keep` does, a
  volatile store of a pointer and a signal fence, so each language pays the same to stop its compiler from removing the
  work; Zig, which has no fence builtin, follows its volatile store with an empty `asm` with a memory clobber. Rust's
  loops read the harness's arrays without bounds checks, as Cove and C++ do; the Rust contenders' own code keeps its
  checks. Zig's ReleaseFast removes every check, in the loops and in Zig's standard library alike.
- **Pairs.** Each comparison is std against one contender, their samples interleaved, so drift in the machine's speed
  reaches both alike; std is measured anew in each pair.
- **Same answers first.** Before each run of the benchmarks, `cove test --release`, with the same flags and the same
  archives, runs every contender of a work on the same case and requires the same answer: the same sorted ints, map
  values, texts that read back to the same double, parsed values, CRC-32s, validation results, counts and indexes, list
  checksums, the same popped ints and record keys and a heap hold's sum of keys, deque sums, and `hash::rapidhash`
  equal to the reference at every length from 0 to 300 bytes. Each loop's answer is cleared before it runs, so a loop
  that writes none fails.
- **Two flag sets.** `default` has no target flags. `x86-64-v3` gives `-march=x86-64-v3 -mpclmul` to Cove and C++ and
  `-C target-cpu=x86-64-v3 -C target-feature=+pclmulqdq` to Rust and `-mcpu=x86_64_v3+pclmul` to Zig, on a processor
  that has every feature they enable; Zig gets `-mcpu=baseline` in `default`, since it compiles for the processor it
  runs on without one.
  std chooses its code at compile time where the flags decide, and on x86-64 CRC-32, UTF-8 validation and
  `Str::find` ask the processor where they cannot ([Instruction sets](build.md#instruction-sets)), so its other default
  figures are of its portable or SSE2 code, while several contenders choose at run time (above).
- **Each language at its release settings.** Cove: the release profile, `-O2` with LTO and no asserts. C++: clang++ 20
  at `-O2`. Rust: cargo's release profile at `opt-level = 3`, with fat LTO, one codegen unit and `panic = "abort"`.
  Zig: `zig build-lib -OReleaseFast`, LLVM's `-O3` pipeline with every safety check off, its standard library compiled
  with the loops; Zig's LLVM is 22.1.8, the `std clang 22` columns' version, so a Zig row's `Ratio clang 22` compares
  std and Zig on the same LLVM.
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

- Sorting, hashing 16 bytes, parsing doubles and counting code points agree within 3% in both flag sets, and
  `format_double`, hashing 4 KiB, `siphash13` and map puts within 5%.
- Map lookups agree within 6% in both flag sets but for one pair: beside Zig's `StringHashMap` at default flags, the
  clang 22 run's misses took 3.74 ns ±6.2% against 3.31, 13% more, where the other four miss rows agree within 4%.
- Finding "the zebra" moves in opposite directions: 13 to 15% less on clang 22 with `x86-64-v3`, on all five of its
  rows (5,617.50 ns against 6,480.13 beside `memmem`), and 3 to 6% more at default flags (6,500.38 against 6,172.20).
  The two sets disagree, so the run shows code layout here, not a compiler. At `-O3` it agrees with `-O2` within 4% in
  both sets.
- One flag set only: finding "zebra" takes up to 5% less on clang 22 at default flags, on four of its five rows
  (431.30 ns against 455.41 beside `memmem`), and agrees within 2% with `x86-64-v3`.
- One flag set only: `format_int` takes 2 to 5% less on clang 22 with `x86-64-v3`, on all five rows (5.80 ns against
  6.09 beside `fmt.printInt`), and agrees within 3% at default flags.
- One flag set only: `parse_int` takes 1 to 10% longer on clang 22 at default flags, on all four rows (12.24 ns against
  11.83 beside `strtoll`, 12.45 against 11.32 beside `fmt.parseInt`), and agrees within 2% with `x86-64-v3`.
- CRC-32 takes up to 5% less on clang 22 on nine of its ten rows across the two sets, beyond the spreads only beside
  `zlib-rs` and `hash.Crc32` at default flags (61.46 ns against 64.06 beside `hash.Crc32`). The tenth, `zlib-rs`'s
  pair with `x86-64-v3`, shows 10% less because its `-O2` figure, 67.60 ±7.2%, stands above both other runs' 60.57
  and 60.75.
- Apart from that pair and the UTF-8 validation below, `-O3` agrees with `-O2` within 5% on every row in both sets but
  one: `format_double` beside `zmij` at default flags, 17.87 ns at `-O3` against 16.72, 7% more, a row that agrees
  within 1% with `x86-64-v3`.
- UTF-8 validation at default flags, in the ASCII and Cyrillic rows, which ran std's portable code then, shows code
  layout rather than a compiler. On the ASCII text the `-O2` run took 3,395.18 ns beside simdutf, while the `-O3` run
  took 1,753.78, the clang 22 run 1,742.97 and the `Rust LLVM 20` run about 1,752 (881.39 ÷ 0.503): the same code, a
  different build. On the Cyrillic text the `-O2` run took 34,875.44 ns, the `-O3` run 42,542.93, the clang 22 run
  30,985.93 and the `Rust LLVM 20` run about 34,380 (24,170.07 ÷ 0.703). With the `x86-64-v3` flags, where the SSSE3
  and AVX2 code runs, they agree within 3% on both texts. Since plan `std-text-speed`, std reads ASCII 64 bytes a step
  and runs a kernel at any flags: in its run of 2026-12-07, the `-O2`, `-O3` and clang 22 columns took 504.58, 504.52
  and 498.38 ns on the ASCII text beside simdutf at default flags, and 489.45, 518.78 and 519.58 on the text with an é
  every 1 KiB, 6% apart. `str::from_utf8` keeps a swing of its own: in that run's `x86-64-v3` table the rustc 1.97.1
  archive took 1,584.77 ns on ASCII beside std's `-O2` figure and about 806 to 816 beside the other two.

Rust on LLVM 20 against LLVM 22, the `Contender` and `Rust LLVM 20` columns. A row isolates the compiler only where its
library source is the same in both releases. The crates are the same source on both toolchains, from `Cargo.lock`; the
standard library's sources, diffed between the two releases' `rust-src`:

| Rust row | Its standard library source, 1.89.0 against 1.97.1 |
| --- | --- |
| `sort_unstable` | changed: the pivot read is bounds-checked, `choose_pivot` is `#[inline]`, the small sorts refactored |
| `sort` | changed: the pivot copy is read through `MaybeUninit`, the pivot read is bounds-checked and `choose_pivot` is `#[inline]` (shared with `sort_unstable`), the small sorts refactored |
| `HashMap` | changed: hashbrown 0.15.4 against 0.17.1, its raw table rewritten |
| `Display` | changed: integer formatting restructured, `fmt::write` rewritten |
| `Debug` | changed: `fmt::write` rewritten, the exponent form's digits restructured |
| `str::parse` | unchanged for `i64`; for `f64` moved and its traits renamed, the algorithm the same |
| `DefaultHasher` | the same code, its attributes and `const fn` changed |
| `str::from_utf8`, `chars().count()` | unchanged but for one expression written with `is_multiple_of` |
| `str::find` | unchanged on x86-64 |

- On unchanged source, `memchr::memmem` is slower on LLVM 20 in both sets: 1,198.71 ns against 923.04 for "the zebra"
  at default flags, where the 1.97.1 archive took about 874 and 910 in the `-O3` and clang 22 runs, and 933.03 against
  850.04 with `x86-64-v3` (about 896 and 853 in those runs). "zebra" shows the same, 1,197.12 against 905.18 at
  default flags (about 869 and 906) and 951.08 against 853.44 with `x86-64-v3` (about 889 and 849). LLVM 20 lies 30 to
  32% above the archive's range at default flags and 4 to 7% above it with `x86-64-v3`.
- `zmij`, `zlib-rs`, `DefaultHasher`, foldhash over 4 KiB, `str::parse` of an `f64` and `str::find` of "the zebra"
  agree within 3% of the range the 1.97.1 archive covers in its three runs, in both sets, and so does `chars().count()`
  in the `count` rows' run (1,830.59 ns against 1,841.73 to 1,964.92 at default flags, 1,832.78 against 1,818.53 to
  1,851.64 with `x86-64-v3`).
- One flag set only: `itoa`, unchanged, is 5% slower on LLVM 20 with `x86-64-v3` (5.20 ns against 4.87 to 4.93) and
  within the archive's range at default flags (4.88 against 4.77 to 4.94); `str::parse` of an `i64`, unchanged, is 3%
  faster on LLVM 20 at default flags (6.89 ns against 7.11 to 7.40) and within the range with `x86-64-v3` (7.15
  against 7.11 to 7.28).
- Of the rows whose source changed, `Display` is faster on 1.89 in both sets (14.98 ns against 16.08 to 16.54 at
  default flags, 15.01 against 15.71 to 15.99 with `x86-64-v3`). `Debug` is slower on 1.89 with `x86-64-v3` only
  (74.91 ns against 69.25 to 70.62) and within the range at default flags (71.39 against 71.39 to 75.83), and the
  `HashMap` misses with foldhash are slower on 1.89 with `x86-64-v3` only (3.12 ns against 2.92 to 2.96) and within 1%
  of the range at default flags (3.16 against 3.06 to 3.14); `sort_unstable`, `sort`, the `HashMap` puts with either
  hasher and its hits with either hasher agree within 3% of the range the 1.97.1 archive covers. Those differences
  belong to the library and the compiler together.
- Five rows move as much between runs of the same archive as between the toolchains, so they say nothing about LLVM.
  foldhash over 16 bytes took 0.75 ns in the `-O2` run at default flags, about 0.85 in the `-O3` run and 0.75 in the
  clang 22 run, where LLVM 20 took 0.74; with `x86-64-v3` it took 0.75, about 0.73 and 0.74, where LLVM 20 took 0.86,
  a difference one flag set shows. `str::find` of "zebra" took 7,681.73 ns in the `-O2` run at default flags, about
  9,198 and 6,926 in the other two, where LLVM 20 took 7,152.01, and with `x86-64-v3` 7,083.42, about 8,815 and 7,552,
  where LLVM 20 took 7,281.41. `str::from_utf8` of the ASCII text took 902.58 ns in the `-O2` run at default flags and
  about 884 and 1,746 in the other two, against 881.39 on LLVM 20, and with `x86-64-v3` 884.97, about 883 and 1,723,
  against 893.50. Of the Cyrillic text it took about 24,310 to 27,670 ns in the three runs at default flags and 25,050
  to 29,020 with `x86-64-v3`, against 24,170.07 and 25,024.71 on LLVM 20. The `HashMap` misses with SipHash took
  14.63 ns in the `-O2` run at default flags and about 16.78 and 13.30 in the other two, against 15.72 on LLVM 20, and
  with `x86-64-v3` 15.87, about 15.05 and 15.87, against 15.50.
- `crc32fast` took 78.02 ns ±10.4% on LLVM 20 at default flags, below the 86.33 to 91.38 of the 1.97.1 archive's
  three runs, and 90.93 with `x86-64-v3`, above its 86.28 to 88.67: the two sets disagree.

## Running it

```console
$ make simdutf SIMDUTF_REPO=~/cpp/external_repos/simdutf    # once; a local clone needs no network
$ make PROFILE=release bench-compare ZIG=/opt/zig/build/stage3/bin/zig > results.md    # ZIG: a zig not on PATH
```

It needs clang++ 20, cargo with the crates of `bench/compare/rust/Cargo.lock` in its cache (it runs `--offline
--locked`), the rustup toolchain 1.89 (`rustup toolchain install 1.89`), clang 22 from apt.llvm.org (`llvm.sh 22`, with
`llvm-22-dev`; `LLVM22_CONFIG` names another `llvm-config`), zlib and libdeflate (`zlib1g-dev`, `libdeflate-dev`),
Abseil (`libabsl-dev`), {fmt} (`libfmt-dev`, used header-only), simdutf 9.5 or later (`make simdutf`) and Zig 0.17.1, exactly (`ZIG` names its `zig`; another
release stops the run, since `zig/compare.zig` follows that release's standard library). It checks each before it builds
anything and stops at the first one missing, with the fix. It builds a second cove, whose C compiler is clang 22, in
`build/compare-clang22`, for this benchmark alone. Build steps and cove's output go to standard error, the Markdown
alone to standard output. It takes about 8 minutes on the machine above, 16 with the first build of the clang 22 cove,
and runs on a quiet machine best.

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
- Zig's contenders are its standard library's alone; no Zig package is fetched.
- Boost is not installed, so `boost::circular_buffer` is not compared.
- `List`'s `extend` by 8 ints took 1.09 to 1.17 times the time of Rust's `Vec` and Zig's `ArrayList` in the release
  profile (`Ratio` 0.852 to 0.92). At `-O3` and on clang 22 the same std code was level with `ArrayList` (1 to 1.01)
  and took 1.05 to 1.10 times `Vec`'s time (0.911 to 0.954). Each loop is a compare, a `memcpy` call and an add; std's
  differs from `Vec`'s by its test of an empty slice and by calling `memcpy` through the PLT where Rust calls it
  through the GOT, and one run per build cannot tell those from code layout. `Vec`'s own loop moves as much between
  builds: 1,098.92 ns at default flags, and 898.16 on LLVM 20.
- The `SegmentedList` push of 1M `uint32_t` and walk rows take one of two levels from one benchmark process to the next,
  on both sides of a pair alike: 0.20 or 0.41 ms per push loop for `SegmentedList`, `List` and `Vec`, and 70 or 105 µs
  per walk at default flags, so a ratio of about 0.6 or 2 against `List` or `Vec` there compares two processes' levels,
  not two containers. Within one level they are level (0.97 to 1.03). The cause, the heap's state or the pages the
  elements land on, is not measured. In the `x86-64-v3` set, clang 20's `at` took 1.70 ns in the rows against
  `std::deque` where it took 1.44 at default flags, and `std::deque` 0.92 to 0.93 of that time; compiled by clang 22 it
  took 1.34 ns, 1.12 times as fast as `std::deque`. The loop is scalar in both sets.
- `OrderedMap`'s put of 1M `uint64_t` keys took 192 to 216 ms in the pairs with `std::map` and Zig's `Treap` and 86 to
  104 ms in the pairs with the two B-trees, whose loops free far fewer, larger blocks; the cause, perhaps the heap's state
  after a million small frees, is not measured, and if it is that, the ratios against `std::map` and `Treap` there
  understate std's lead. In the run of 2026-12-08 std's gets of 1M keys also read lower in the default table's pairs
  with `Treap`; in this one they read 132 to 144 ns there, against 131 to 175 in its other pairs, within the spread.
- `OrderedMap`'s get of an identifier took 0.99 to 1.03 times the time of Rust's `BTreeMap` (Ratio 0.967 to 1.01),
  level within the spread but not clearly at parity. Plan `generic-ord-compare` took one `memcmp` per node visited off
  it, stopping each node's search at an equal key with one three-way `compare`: in a run on the same day with the
  earlier search, std took 87 to 95 ns where it now takes 82 to 87, and the ratio was 0.878 to 0.956. perf put 46% of
  the row's cycles in glibc's `memcmp` before that change (plan `std-ordered-map`); what remains of the gap is not
  measured apart.
- The machine is WSL2 on Windows, whose timer and scheduling add noise; the spread shows how much.
- The figures are of one machine and one commit, which the header names; a later commit may differ.
