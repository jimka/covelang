# How std compares

`make bench-compare` measures the standard library against the C library, C++, Rust and Zig doing the same work: sorting
100,000 ints, by `<`, by a comparator and stably, hash and ordered map lookups, inserts and walks, ordered ranges,
formatting and parsing numbers, formatting and parsing RFC 3339 times, hashing, CRC-32, UTF-8 validation and counting,
substring search forwards and backwards, finding any of a set of bytes, building strings, arena allocation and string
copies, list insert, remove and extend, binary heaps, a double-ended queue, bit-set operations, pushing to, indexing and
walking a segmented list, writing lines to a file, reading a file whole, listing a directory, normalizing paths, running
a program, random numbers, bounded integers, fractions, shuffles and byte fills, hexadecimal, base64 and URL text,
locking a mutex in one thread and in four, starting threads, and vector, matrix and quaternion math in `float` and
`double`. Each comparison sets one std function against one contender, timed by the same clock on the same inputs, and
the table gives both times and their ratio. The tables of [Results](performance/results.md) come from one run of it, on
2026-12-10 at commit 4794612f, except for the rows that later runs replaced or added, as their header says. The other
pages quote these tables, unless they name another measurement.

The figures and the notes on them are on these pages. How to run the comparison follows the list.

- [Results](performance/results.md)
- [Contenders](performance/contenders.md)
- [How it measures](performance/how-it-measures.md)
- [LLVM 20 against LLVM 22](performance/llvm-20-against-llvm-22.md)
- [Limits](performance/limits.md)

## Running it

```console
$ make simdutf SIMDUTF_REPO=~/cpp/external_repos/simdutf    # once; a local clone needs no network
$ make bench-deps    # once: the libraries and test files below, as the Makefile pins them
$ make PROFILE=release bench-compare ZIG=/opt/zig/build/stage3/bin/zig > results.md    # ZIG: a zig not on PATH
```

It needs clang++ 20, cargo with the crates of `bench/compare/rust/Cargo.lock` in its cache (it runs `--offline
--locked`), the rustup toolchain 1.89 (`rustup toolchain install 1.89`), clang 22 from apt.llvm.org (`llvm.sh 22`, with
`llvm-22-dev`; `LLVM22_CONFIG` names another `llvm-config`), zlib and libdeflate (`zlib1g-dev`, `libdeflate-dev`),
Abseil (`libabsl-dev`), {fmt} (`libfmt-dev`, used header-only), expat (`libexpat1-dev`), cglm 0.9.6 and glm 1.0.1 (`make bench-deps`, which
builds them into `build/bench-deps`; `CGLM_REPO` and `GLM_REPO` may name local clones), yyjson 0.13.0 and the JSON files
`twitter.json`, `citm_catalog.json` and `canada.json` (`make bench-deps` too; `YYJSON_REPO` may name a local clone and
`JSON_DATA_URL` a `file://` directory), zsv and the CSV files `nfl.csv`, `worldcitiespop.csv` and
`gtfs-mbta-stop-times.csv` (`make bench-deps` too, with `ZSV_REPO` and `CSV_DATA_URL`), tomlc17 at a pinned commit and
the TOML files `uv.lock` and `Cargo.web-sys.toml` (the same, with `TOMLC17_REPO` and `TOML_DATA_URL`), pugixml
1.15 and the XML files `vk.xml` and `gl.xml` (the same, with `PUGIXML_REPO` and `XML_DATA_URL`), inih at a pinned commit
and the INI files `php.ini-development` and `vim.desktop` (the same, with `INIH_REPO` and `INI_DATA_URL`), protozero
1.8.2 and a map tile (the same, with `PROTOZERO_REPO` and `PROTOBUF_DATA_URL`), upb from protobuf 37.1's release archive
(the same, with `UPB_URL`), simdutf 9.5 or later
(`make simdutf`) and Zig 0.17.1, exactly (`ZIG` names its `zig`; another release stops the run, since
`zig/compare.zig` follows that release's standard library). It checks each before it builds anything and stops at the
first one missing, with the fix. It builds a second cove, whose C compiler is clang 22, in `build/compare-clang22`, for
this benchmark alone. Build steps and cove's output go to standard error, the Markdown alone to standard output. It
takes about an hour on the machine that [Results](performance/results.md) names, 80 minutes with the first builds of
both coves, and runs on a quiet machine best.

`bench/compare/source/third_party/rapidhash.h` is the reference as vendored; `run.py` checks its SHA-256 and stops
when the file differs. To fetch it again:

```console
$ curl -o bench/compare/source/third_party/rapidhash.h https://raw.githubusercontent.com/Nicoshev/rapidhash/1ae7842f59f25929a338e5a76e3fa350673e48e1/rapidhash.h
```
