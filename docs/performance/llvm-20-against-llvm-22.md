# LLVM 20 against LLVM 22

The `std clang 22` columns change only the C compiler of Cove's build, from clang 20 to clang 22, which compiled the
generated C with no warning; the `Rust LLVM 20` columns change only the Rust toolchain, from rustc 1.97.1 (LLVM 22) to
1.89.0 (LLVM 20). Each column comes from a run of its own, not from one pair interleaved with the `std` or `Contender`
column, so a difference within the two spreads is noise. std's own figure also moves from one run to the next as its
code's layout changes. The `Rust LLVM 20` run builds std as the `std` column's run does, so its std figures show how
far the same build moves between two runs. The table does not show them: the `Ratio Rust LLVM 20` column divides by
them, so for the Rust rows compare the `Contender` and `Rust LLVM 20` figures directly. They are in cove's output for
each pair, which `run.py` sends to standard error, as are the rustc 1.97.1 archive's figures in the `-O3` and clang 22
runs, which show how far one archive moves between runs; the figures below that the table lacks come from there.
Below, a difference counts only where both flag sets show it, each from runs of its own, and where it is larger than
the same build moved between its two runs. One that a single flag set shows is marked so, since one run per build
cannot tell the compiler from code layout there.

std on clang 22 against clang 20, the `std` and `std clang 22` columns, and `-O3` against `-O2`, the `std` and
`std -O3` columns:

- More than a third of the works agree within 6% on clang 22 in both flag sets: `rapidhash`, `siphash13`,
  `format_int`, `format_double`, the three sorts, the heap's pushes and pops, the deque's queue and its pushes at the
  front, three of the builders' works, validating ASCII and the text with an é every 1 KiB, counting code points,
  finding "the zebra" and "tehn", `rfind`, `BitSet`'s insert and its walk of a half-full set, and walking a `Map`.
- In the page's previous run, of 2026-12-09, clang 22's walk of a 10,000-entry `Map` took 24 to 56% longer than clang
  20's. Plan `std-map-walk-speed` has since changed the walk, and now the two agree within 4% in both flag sets.
- Two works differ in both flag sets by more than the same build moved between its two runs. `parse_int` takes 6 to 8%
  less on clang 22 at default flags and 7 to 11% less with `x86-64-v3` (5.28 ns against 5.74 beside `strtoll` at
  default flags), where the same build moved within 3%. A `FileWriter`'s line and newline take 5 to 8% less on clang
  22 at default flags and 3 to 4% less with `x86-64-v3`, and 3 to 7% less at `-O3` in both sets, where the same build
  moved within 2%.
- On most other works some row differs by more, but the same `-O2` build moved as far between its two runs, so those
  rows show the run, not the compiler. `Map`'s gets differ by up to 27% on clang 22, where the same build moved by up
  to 21%. At default flags, CRC-32 takes 13 to 17% less on clang 22, and the same build took 9 to 16% less in its
  second run (60.22 ns against 71.69 beside `crc32fast`). `Arena::make` takes 10 to 16% less on clang 22, and the same
  build 10 to 15% less in its second run.
- Some works take one of two levels from run to run ([Limits](limits.md)), so a build's figure there shows the level,
  not the compiler. 100,000 pushes at the back of a `Deque` take 30 to 33% more on clang 22 with `x86-64-v3`, and 29
  to 33% more at `-O3` at default flags; each agrees within 3% in the other flag set. `SegmentedList`'s walk takes 31
  to 33% less on clang 22 and at `-O3` at default flags, and the same build took 33 to 34% less in its second run.
- One flag set only, at default flags: on clang 22, `Builder::printf` written through a `FileWriter` takes 9 to 15%
  longer, where the same build moved by up to 8%. With `x86-64-v3` it takes 3 to 11% less on clang 22. `List`'s
  extend, whose rows come from the run of 2026-12-24, agrees within 4% on clang 22 in both flag sets (1,122.10 ns
  against 1,098.77 beside `Vec` at default flags).
- One flag set only, with `x86-64-v3`: on clang 22, `BitSet`'s test of 1M random integers takes 5 to 11% less
  (371,261.00 ns against 415,550.59 beside `bit-set`), the deque's random reads 7% less and `SegmentedList::at` 12 to
  28% less (1.29 ns against 1.78 beside `std::deque`), while `OrderedMap`'s put takes 8 to 15% longer. At default
  flags they differ by 10% at most. `find_any` takes 6 to 19% longer on clang 22 with `x86-64-v3`, where the same
  build moved by up to 7%; at default flags its rows spread from 2% less to 18% longer.
- One flag set only, at `-O3`: with `x86-64-v3`, `BitSet`'s union takes 7 to 10% longer and `OrderedMap`'s put 7 to
  12% longer; at default flags, parsing doubles takes 5 to 7% longer and `printf` over 1,000 lines 5 to 7% longer. The
  same build moved within 4% there.
- Elsewhere a single row may differ by more than its spread while the other rows of its work do not. On clang 22
  at default flags, in the run of 2026-12-10, `list insert, remove 1000 ints` took 10% longer beside `std::vector`
  (44.45 ns against 40.41) and was level beside `Vec` (40.00 against 39.98). The run of 2026-12-24, which the table
  now holds for those rows, reads both pairs level. Such a row shows one pair's run, not a build.

Rust on LLVM 20 against LLVM 22, the `Contender` and `Rust LLVM 20` columns. A row isolates the compiler only where its
library source is the same in both releases. The crates are the same source on both toolchains, from `Cargo.lock`; the
standard library's sources, diffed between the two releases' `rust-src`:

| Rust row | Its standard library source, 1.89.0 against 1.97.1 |
| --- | --- |
| `sort_unstable`, `sort_unstable_by` | changed: the pivot read is bounds-checked, `choose_pivot` is `#[inline]`, the small sorts refactored |
| `sort` | changed: the pivot copy is read through `MaybeUninit`, the pivot read is bounds-checked and `choose_pivot` is `#[inline]` (shared with `sort_unstable`), the small sorts refactored |
| `HashMap` | changed: hashbrown 0.15.4 against 0.17.1, its raw table rewritten |
| `Display` | changed: integer formatting restructured, `fmt::write` rewritten |
| `Debug` | changed: `fmt::write` rewritten, the exponent form's digits restructured |
| `str::parse` | unchanged for `i64`; for `f64` moved and its traits renamed, the algorithm the same |
| `DefaultHasher` | the same code, its attributes and `const fn` changed |
| `str::from_utf8`, `chars().count()` | unchanged but for one expression written with `is_multiple_of` |
| `str::find` | unchanged on x86-64 |
| `Vec` and the slice iterator, `VecDeque`, `BinaryHeap`, `BTreeMap`, `BufWriter` | changed |

- On unchanged source, `memchr::memmem` is slower on LLVM 20 at default flags on all three texts, 28 to 30% above the
  range the 1.97.1 archive covers in its three runs: 1,150.30 ns against 863.50 to 887.55 for "the zebra", 1,139.63
  against 858.90 to 882.89 for "zebra" and 1,147.51 against 862.40 to 897.79 for "tehn". With `x86-64-v3` it is 7%
  above for "the zebra" (918.45 against 825.49 to 855.47) and 9% above for "tehn" (919.14 against 823.44 to 844.15),
  and within the range for "zebra" (926.18 against 821.17 to 1,034.12).
- bumpalo's `alloc_str`, also unchanged, is slower on LLVM 20 in both sets: 2.77 ns against 2.52 to 2.56 at default
  flags, 8% above the range, and 2.79 against 2.38 to 2.60 with `x86-64-v3`, 7% above.
- `zmij`, `crc32fast`, `zlib-rs`, `str::parse`, `memchr::memchr3`, `itoa`, foldhash, bumpalo's `alloc` and
  `bit-set`'s insert, test, count and walks agree within 3% of the range the 1.97.1 archive covers, in both sets.
- One flag set only, at default flags: `bit-set`'s union is 41% slower on LLVM 20 (10,164.55 ns against 6,816.81 to
  7,219.92), `DefaultHasher` 6% slower (7.67 against 7.02 to 7.26) and `str::find` of "zebra" 8% faster (6,862.47
  against 7,428.32 to 8,851.94). With `x86-64-v3` each lies within the archive's range, which there is wide for the
  first two: 6,745.09 to 13,654.17 for the union and 7.43 to 16.18 for `DefaultHasher`. With `x86-64-v3` only,
  `chars().count()` is 7% slower on LLVM 20 (1,998.69 against 1,798.50 to 1,869.25). `str::find` of "the zebra" is 5%
  slower on LLVM 20 at default flags and 3% with `x86-64-v3`, and of "tehn" within the range at default flags and 5%
  slower with `x86-64-v3`.
- Of the rows whose source changed, one is slower on 1.89 in both sets: `VecDeque`'s random reads (0.68 ns against 0.65
  to 0.66 at default flags, 0.69 against 0.64 to 0.66 with `x86-64-v3`). At default flags only, `BinaryHeap`'s hold of
  1,000 pairs is 10% slower on 1.89, while `BTreeMap`'s walk is 10% faster (15.17 ms against 16.77 to 17.31), and so is
  `Vec`'s `extend_from_slice` in the run of 2026-12-24, by 11% (920.52 ns against 1,037.87 to 1,105.52). With
  `x86-64-v3` only, `BinaryHeap`'s pushes and pops of records are 11% slower on 1.89 and the `HashMap` misses with
  foldhash 6%. The other rows whose source changed agree within 4% of the archive's range in both sets, but for those of
  the next bullet. These differences belong to the library and the compiler together.
- Some rows move as much between runs of the same archive as between the toolchains, so they say nothing about LLVM.
  `str::from_utf8` takes one of two levels from run to run: on the ASCII text it took 1,683.43 ns in the `-O2` run at
  default flags and 872.52 and 863.12 in the other two, 863.75, 868.95 and 1,703.29 with `x86-64-v3`, and 856.04 and
  871.90 on LLVM 20; the text with an é every 1 KiB moves alike. So its `Ratio` on those texts is 3.12 or 3.66 in the
  `std` column at default flags and 1.59 to 2.35 in the `-O3` and clang 22 columns. The loop of `iter().position`
  over a table, for any of 8 bytes, took 26,693.36 ns in the `-O2` run at default flags and 13,543.92 to 14,048.54 in
  the other three, and with `x86-64-v3` 14,001.09 to 16,070.74 in three runs and 26,796.84 in the clang 22 run.
  `Vec`'s walk in the `SegmentedList` rows takes one of two levels too ([Limits](limits.md)): 102,920.44 ns on LLVM 20 at
  default flags, against 68,210.38 to 70,729.00. The walk of the `HashMap` with foldhash (5,525.46 to 7,029.57 ns at
  default flags, its spreads up to 23%), `str::rfind` (18,822.65 to 22,768.60 at default flags, 19,849.79 to
  24,684.19 with `x86-64-v3`, where LLVM 20 took 28,134.93), `DefaultHasher` with `x86-64-v3` (7.43 to 16.18) and
  `str::find` of "zebra" (7,428.32 to 8,851.94 at default flags, 7,259.53 to 9,135.35 with `x86-64-v3`) moved by 19
  to 118% between the archive's own runs.
