# How it measures

- **One clock.** `std::bench` times every contender, std's and the others alike, so every figure comes from the same
  calibration, the same 21 samples and the same median ([std::bench](../std/bench.md)). Each figure is nanoseconds per
  operation, and its spread half the interquartile range.
- **Loops in each language.** Every contender is one loop function with the same C signature, which runs the work `n`
  times: std's, the C libraries' and simdutf's in Cove, C++'s as `extern "C"` functions, Rust's as `#[no_mangle] extern
  "C"` functions, Zig's as `export fn` functions. The call through a pointer happens once per sample of 10 ms or more,
  never per operation. Each loop reads its inputs again in every iteration, so no compiler can move a length test out of
  the loop on one side only.
- **The same inputs.** Cove makes the inputs once from fixed generators, those of std's own benchmarks in `tests/std`,
  and hands them to every loop by pointer, so all sides read the same bytes. The JSON, CSV, TOML, INI, XML and
  Protocol Buffers works are the exception. Three of the JSON documents are files of the nativejson-benchmark
  collection, which `make bench-deps` fetches at a pinned commit and checks by SHA-256. The fourth, `records`, is 4 MB
  of random objects from a fixed generator, too long for the processor to learn its branches. The CSV works do the same,
  with three files of rust-csv's benchmarks and two texts of 4 MB: `mixed`, with a field in quotes in a fifth of the
  rows, and `quoted`, with every field in quotes. For TOML, `uv.lock` and `Cargo.web-sys.toml` are files of the projects
  jiter and toml, fetched and checked in the same way, and `items` and `tables` are generated. For INI,
  `php.ini-development` is PHP's commented configuration and `vim.desktop` Vim's desktop entry, mostly translations.
  `settings` and `short` are 4 MB each of generated sections, `short` with entries such as `k7=512`. For XML, `vk.xml`
  and `gl.xml` are the registries of Vulkan and OpenGL, and `records` is 4 MB of generated elements with prose. For
  Protocol Buffers, the map tile is a file of 1 MB of Mapbox's mvt-fixtures, fetched and checked in the same way, and
  the items and the packed numbers are generated.
- **The same `keep`.** Every loop passes its inputs and its result to a `keep` that does what `bench::keep` does, a
  volatile store of a pointer and a signal fence, so each language pays the same to stop its compiler from removing the
  work; Zig, which has no fence builtin, follows its volatile store with an empty `asm` with a memory clobber. Rust's
  loops read the harness's arrays without bounds checks, as Cove and C++ do; the Rust contenders' own code keeps its
  checks. Zig's ReleaseFast removes every check, in the loops and in Zig's standard library alike.
- **Memory kept.** The JSON, TOML and XML works tell glibc's `malloc` to keep freed memory in the process. Otherwise each
  parse of a long document would take fresh pages from the kernel, and the page faults, the same for each side, would
  hide the parsers' difference.
- **Pairs.** Each comparison is std against one contender, their samples interleaved, so drift in the machine's speed
  reaches both alike; std is measured anew in each pair.
- **Same answers first.** Before each run of the benchmarks, `cove test --release`, with the same flags and the same
  archives, runs every contender of a work on the same case and requires the same answer: the same sorted ints, map
  values, texts that read back to the same double, parsed values, CRC-32s, validation results, counts and indexes, list
  checksums, the same encoded and decoded bytes, the same popped ints and record keys and a heap hold's sum of keys,
  deque sums, and `hash::rapidhash` equal to the reference at every length from 0 to 300 bytes. For JSON it is the count
  of values, the bytes of all texts and the sum of the numbers' bits, and for TOML the first two. For INI it is the count
  of entries and the bytes of their sections, names and values. For XML it is the count
  of elements and of attributes and the bytes of all values and texts, decoded, and std and expat must agree on whether
  each of some 20,000 damaged texts is well-formed. For Protocol Buffers it is the count of fields, the bytes of texts,
  the sum of the numbers and the written bytes, and std and protozero must agree on whether damaged messages are right.
  For generated messages, std's two paths, upb and prost must all write the same bytes, and each must read them. std and
  upb must also agree on whether each of some 19,000 changed messages is right.
  For CSV it is the
  count of rows and of fields, the bytes of all fields, decoded, the sum of the numbers, and the written text. zsv's
  bytes are not compared, since its fast engine leaves the quotes of a field that holds a `""`. Each loop's answer is
  cleared before it runs, so a loop that writes none fails.
- **Two flag sets.** `default` has no target flags. `x86-64-v3` gives `-march=x86-64-v3 -mpclmul` to Cove and C++ and
  `-C target-cpu=x86-64-v3 -C target-feature=+pclmulqdq` to Rust and `-mcpu=x86_64_v3+pclmul` to Zig, on a processor
  that has every feature they enable; Zig gets `-mcpu=baseline` in `default`, since it compiles for the processor it
  runs on without one.
  std chooses its code at compile time where the flags decide. On x86-64, CRC-32, UTF-8 validation and counting,
  `Str::find`, `rfind` and `find_any`, `BitSet::count` and `std::math`'s whole-array functions ask the processor where
  the flags do not decide ([Instruction sets](../build/compiling.md#instruction-sets)), so its other default figures are
  of its portable or SSE2 code, while several contenders choose at run time ([Contenders](contenders.md)).
- **A third table for the whole-array works.** In the default table, std's whole-array functions of `std::math` run
  AVX2 and the contenders' loops SSE2, since those libraries choose their instructions when they are compiled. The
  table `default-no-runtime-simd` holds the same 16 works built with `-DCOVE_STD_NO_RUNTIME_SIMD`, where both sides run
  SSE2. It comes from a run of those works alone, with `run.py`'s flag sets extended by that one; `make bench-compare`
  itself does not print it.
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
