# Zig in bench-compare — Implementation Plan

## Overview

This plan adds Zig as a contender to `make bench-compare`. Every work in `bench/compare` gets one row whose contender is a function of Zig's standard library: 17 rows per flag set, which brings each table from 54 to 71 rows. The Zig loops live in a new file, `bench/compare/zig/compare.zig`, as `export fn` functions with the C signatures `bench/compare/source/foreign.h` declares. `run.py` builds that file into a static library beside the C++ and Rust archives, and the harness links it the same way. Each row uses the fastest function Zig 0.17.1's standard library has for that row's work, measured in both flag sets. The timed loop is Zig code calling Zig's standard library, compiled by Zig; the Cove harness only times it, with one call per sample. The same-answer tests run every Zig loop before it is timed. The header names Zig's version and its LLVM version.

The change touches `bench/compare/run.py` (checks, build, header), the `bench-compare` target of the `Makefile` ([Makefile:164](../Makefile#L164)), `foreign.h`, `foreign.cove`, the five `*_test.cove` files, and the documents that describe the comparison: `docs/performance.md`, which gets the new run pasted whole if this plan is the first of the stack to change its tables and only the Zig rows otherwise, and the lists of contenders and requirements. The Makefile also gets a `run.py --check` step, which checks every requirement before the second cove is built. Today that build comes first.

**Budget:** at most **300 lines** by the formula in `## Verification` (non-blank lines that are not comment-only, the `[[test]]` functions left out, Python docstrings counted), estimated at 275: about 200 in `compare.zig`, 35 in `run.py`, 17 in `foreign.h`, 15 in the test files' benchmarks and 6 in the Makefile and `foreign.cove`. With comments and blank lines, about 400.

---

## Architecture Decisions

### Decisions made by the user (2026-12-06)

- Add Zig as a contender for comparison. The user built Zig 0.17.1 from source against the system's LLVM 22.1.8; its binary is `/opt/zig/build/stage3/bin/zig`, not on `PATH`.
- `make bench-compare` needs the network for nothing and checks each requirement before it builds anything.
- Every figure quoted in the documents has its source: `docs/performance.md`'s run.
- Zig's maps allocate with `std.heap.c_allocator`; one Zig row per work; ReleaseFast only; the `run.py --check` step belongs to this plan.
- Benchmark figures across the implementation stack: each plan adds its own rows and checks the figures it quotes, and one full refresh of `docs/performance.md` runs at the end of the stack. If this plan lands first, it pastes its run whole; a plan that lands later does not paste a whole run.
- Each Zig row uses the fastest option Zig's standard library has for its work; a faster option outside the standard library (a third-party package) is out of scope.

### Zig is a third foreign archive, built like the Rust one

Zig follows the Rust contenders' precedent ([bench/compare/rust/src/lib.rs](../bench/compare/rust/src/lib.rs), [bench/compare/run.py:152](../bench/compare/run.py#L152)). Each Zig loop is an `export fn zig_<work>(in: *Inputs, n: usize) void` in `bench/compare/zig/compare.zig`, written like its Rust sibling: it reads its slices from `in` in every iteration, after `keep`, and writes its last answer into `in`. `foreign.h` declares each one. `build_foreign` builds the file into `build/foreign/libcompare_zig.a`, and `foreign.cove` links it after `compare_rust`. Rows are added the way Rust's were: one `harness::measure` line per work, after the work's Rust lines, labelled `<name> (Zig)`.

`format_table` ([bench/compare/run.py:329](../bench/compare/run.py#L329)) stays as it is. It fills the `Rust LLVM 20` cells only for labels that end in `(Rust)`, so a Zig row shows `–` there, as the C and C++ rows do.

### What a Zig row times

In every row, the timed loop is a Zig function compiled by Zig, which calls Zig's standard library, itself compiled from source into the same LLVM module. The Cove harness, `harness::measure` ([bench/compare/source/harness.cove:227](../bench/compare/source/harness.cove#L227)), calls that function through a `Loop` pointer once per sample, with the sample's iteration count `n`, and the loop runs all `n` iterations in Zig. The call from C into Zig therefore happens once per sample of 10 ms or more, never once per operation, exactly as for the Rust and C++ loops. On the shortest row, 16 bytes hashed in about 1.5 ns, that is one call in more than six million operations, far below the spread.[^one-call] Inside the loop, the only per-iteration costs besides the work are the two `keep`s, which every language's loop pays alike.

### One Zig row per work: the fastest function of Zig's standard library

Each work gets the function of Zig 0.17.1's standard library that does it fastest. An alternative replaces the obvious function only when it is faster beyond both spreads in both flag sets; [Addendum: Alternatives in Zig's standard library](#addendum-alternatives-in-zigs-standard-library) lists every alternative read and measured. Every current work has a Zig function, so no row is left without a Zig contender.

| Work | Zig contender (label) | Function |
| --- | --- | --- |
| sort 100000 ints | `mem.sortUnstable (Zig)` | `std.mem.sortUnstable(i32, sorted, {}, std.sort.asc(i32))`, pdqsort |
| Map get, hit and miss | `StringHashMap (Zig)` | `std.StringHashMap(u32)`, `getPtr`; `StringArrayHashMapUnmanaged` was slower on hits in both sets |
| Map put 10000 u64 | `AutoArrayHashMap (Zig)` | `std.AutoArrayHashMapUnmanaged(u64, u64)` from `.empty`, `put` with no reserve, then `count`; 0.92 to 0.93 of std's time where `AutoHashMap` took 1.16 to 1.19 |
| format_int | `fmt.printInt (Zig)` | `std.fmt.printInt(&in.out, x, 10, .lower, .{})` |
| format_double | `fmt.float.render (Zig)` | `std.fmt.float.render(&buffer, x, .{})`, shortest round trip, scientific |
| parse_int | `fmt.parseInt (Zig)` | `std.fmt.parseInt(i64, text, 10)` |
| parse_double | `fmt.parseFloat (Zig)` | `std.fmt.parseFloat(f64, text)` |
| rapidhash 16 bytes | `XxHash3 (Zig)` | `std.hash.XxHash3.hash(0, bytes)`; 1.49 to 1.53 ns where Wyhash took 1.70 to 1.74 |
| rapidhash 4 KiB | `Wyhash (Zig)` | `std.hash.Wyhash.hash(0, bytes)`; XxHash3 took about 100 times as long here |
| siphash13 16 bytes | `SipHash64(1, 3) (Zig)` | `std.crypto.auth.siphash.SipHash64(1, 3).toInt(bytes, &zero_key)` |
| crc32::update 4 KiB | `hash.Crc32 (Zig)` | `std.hash.Crc32.hash(bytes)` |
| validate 64 KiB ASCII and Cyrillic | `unicode.utf8ValidateSlice (Zig)` | `std.unicode.utf8ValidateSlice(text)` |
| count 64 KiB Cyrillic | `unicode.utf8CountCodepoints (Zig)` | `std.unicode.utf8CountCodepoints(text)` |
| find "the zebra" and "zebra" | `mem.find (Zig)` | `std.mem.find(u8, text, needle)` |

The formatting rows use Zig's direct functions, the counterparts of `itoa` and `zmij`, not the `print` path.[^direct-fmt] The two `rapidhash` rows have different Zig hashes because neither of Zig's fast byte hashes wins both lengths.[^wyhash] Maps allocate with `std.heap.c_allocator`, the C library's `malloc`, as std's maps and every other contender's do.[^c-allocator]

### ReleaseFast, with the flag set's processor named

Each archive is built by

```text
zig build-lib -OReleaseFast -mcpu=<cpu> -fPIC -lc --cache-dir build/zig-cache zig/compare.zig -femit-bin=build/foreign/libcompare_zig.a
```

run in `bench/compare/`. `<cpu>` is `baseline` for the default set and `x86_64_v3+pclmul` for the x86-64-v3 set, which enables what `-march=x86-64-v3 -mpclmul` enables for Cove and C++. The default set must name `baseline`: without `-mcpu`, Zig compiles for the processor it runs on.

- `-OReleaseFast` runs LLVM's `-O3` pipeline and turns every safety check off: bounds, overflow and `unreachable` checks, in the loops and in Zig's standard library alike.[^release-fast] Zig compiles its standard library from source into the same LLVM module as the loops, so the library code gets the run's flags.
- `-lc` makes `std.heap.c_allocator` available.
- `-fPIC` because the harness links a position-independent executable.[^pic]
- No `-fcompiler-rt`. A static library leaves out Zig's compiler runtime, and the one routine the archive needs from it, `__divti3`, comes from the libgcc that clang links.[^compiler-rt]

The archive is rebuilt in each `build_foreign` call, about 9 s each time, since `zig build-lib` with `-femit-bin` compiles again even when nothing changed.[^rebuild]

### Zig 0.17.1 pinned, found through `ZIG`

`run.py` reads the zig to run from the environment variable `ZIG`, default `zig`, as it reads `LLVM22_CONFIG` ([bench/compare/run.py:301](../bench/compare/run.py#L301)). The Makefile gets `ZIG ?= zig` and passes it, so the user runs `make PROFILE=release bench-compare ZIG=/opt/zig/build/stage3/bin/zig`. A value holding a `/` is made absolute against `run.py`'s working directory, the repository root, because zig runs in `bench/compare/`.

`zig version` must print exactly `0.17.1`; anything else stops the run, naming what was found. Zig's standard library changes its API between releases, so `compare.zig` compiles only on the release it was written for.[^pin] The header reads Zig's LLVM version from `zig cc --version`, whose first line names the clang that zig links, which is built from the same LLVM as its code generator: `clang version 22.1.8` here. A first line without `clang version X.Y.Z` stops the run rather than print a header without the version.[^zig-llvm]

### Every requirement checked before anything is built

`run.py --check <clang++>` runs `check_dependencies` and exits. The Makefile runs it before it builds the clang 22 cove in `build/compare-clang22`, then runs `run.py` as now. The check that the clang 22 cove exists moves from `check_dependencies` to `main`, since the Makefile builds that cove between the two calls. Today the second cove is built before `run.py` checks cargo, Abseil and simdutf, so a missing crate is found only after that build; with this step, a missing Zig, crate or library is reported first.[^check-first]

### `Inputs` repeated in Zig by hand, checked by size

Zig 0.17.1 has no `@cImport`, so `compare.zig` repeats `foreign.h`'s `Inputs` as an `extern struct`, field by field, as `lib.rs` does. Every pointer field is a C pointer, `[*c]const T` or `[*c]T`, the type Zig gives a pointer whose nullness C does not state: `text` and `needle` are null until a benchmark sets them. `map` is `?*anyopaque`. `zig_inputs_size()` returns `@sizeOf(Inputs)`, and `inputs_have_one_layout` compares it with Cove's `sizeof(Inputs)`.

### Zig's `keep`: a volatile store and an empty `asm` with a memory clobber

Zig's `keep` stores the pointer through a `*volatile` pointer into a global sink, then runs `asm volatile ("" ::: .{ .memory = true })`. The memory clobber stops the compiler from keeping values in registers across it, which is what the signal fence of `bench::keep` and the Rust `keep` does. Zig 0.17.1 has no fence builtin.

---

## Internal Structure

### `compare.zig`: the struct, `keep` and two loops

```zig
/// What every loop reads: foreign.h's `Inputs`, field by field, in the same order and with the same types.
const Inputs = extern struct {
    ints: [*c]const i32,
    sorted: [*c]i32,
    int_count: usize,
    // ... every field of foreign.h, in order ...
    map: ?*anyopaque,
    result: u64,
    out: [OUT_SIZE]u8,
    out_len: usize,
};

/// Where keep stores its pointer, as std::bench's sink.
var sink: ?*const anyopaque = null;

/// What std::bench::keep does: the compiler assumes that what `p` points to is read and changed here.
inline fn keep(p: anytype) void {
    @as(*volatile ?*const anyopaque, &sink).* = @ptrCast(p);
    asm volatile ("" ::: .{ .memory = true });
}

/// std.hash.Crc32 of in.byte_count bytes, n times; the last CRC.
export fn zig_crc32(in: *Inputs, n: usize) void {
    var crc: u32 = 0;

    for (0..n) |_| {
        keep(in.bytes);
        crc = std.hash.Crc32.hash(in.bytes[0..in.byte_count]);
        keep(&crc);
    }

    in.result = crc;
}

/// std.fmt.float.render's shortest text of doubles[i % number_count] for each i below n; the last text goes into in.out.
export fn zig_format_double(in: *Inputs, n: usize) void {
    var buffer: [std.fmt.float.min_buffer_size]u8 = undefined;
    var text: []const u8 = "";

    for (0..n) |i| {
        text = std.fmt.float.render(&buffer, in.doubles[i % in.number_count], .{}) catch unreachable;
        keep(text.ptr);
        keep(&text.len);
    }

    setOut(in, text);
}
```

`render` needs a buffer of `min_buffer_size`, 53 bytes, whatever the value. Under ReleaseFast a smaller buffer is undefined behaviour, so the loop renders into its own buffer and copies the last text into `in.out`, as `rust_format_double_zmij` does. `setOut(in, text)` copies `text` into `in.out` and sets `in.out_len`. `printInt` writes into `in.out` directly, as std's `format_int` does.

The other loops follow the same shape:

- The parse loops keep the error union and unwrap it after the loop (`value catch unreachable`), as the Rust loops keep their `Result`.
- `zig_count` unwraps `utf8CountCodepoints`'s error union in the loop, `catch unreachable`; the Cyrillic text is valid.
- `zig_find` keeps the `?usize` and writes `maxInt(u64)` for null.
- `zig_hash_xxh3` and `zig_hash_wyhash` have the shape of `zig_crc32`, with `std.hash.XxHash3.hash(0, …)` and `std.hash.Wyhash.hash(0, …)`.
- The maps follow `RustMap`. `ZigMap` holds the 2 * `key_count` keys as slices and a `std.StringHashMap(u32)` of the first `key_count`. `zig_map_new` builds it with `c_allocator` and `zig_map_free` frees it. `zig_map_get` keeps `getPtr`'s `?*u32` and writes the value or `maxInt(u64)`. `zig_map_put` builds a new `std.AutoArrayHashMapUnmanaged(u64, u64)` from `.empty` per iteration, puts with `c_allocator`, and calls `deinit(c_allocator)` after `count`. An allocation failure calls `@panic("out of memory")`, as Rust's allocation aborts.

Exported names are `foreign.h`'s. The helpers inside the file follow Zig's style (`setOut`, `ZigMap`), as `lib.rs` follows Rust's.

### `run.py`

```python
ZIG_NAME: str = os.environ.get("ZIG", "zig")  # make bench-compare passes its ZIG
# A path is made absolute here, at the repository root where make runs this script, since zig runs in bench/compare.
ZIG: str = os.path.abspath(ZIG_NAME) if os.sep in ZIG_NAME else ZIG_NAME
ZIG_VERSION: str = "0.17.1"  # zig/compare.zig is written against this release's standard library
ZIG_FLAGS: list[str] = ["-OReleaseFast", "-fPIC", "-lc"]  # LLVM -O3, no safety checks; a PIE links it; c_allocator
```

`FlagSet` gains a fourth field, `zigcpu: str`: `"baseline"` in `default` and `"x86_64_v3+pclmul"` in `v3`. The x86-64-v3 line becomes `x86-64-v3: -march=x86-64-v3 -mpclmul (Cove, C++), -C target-cpu=x86-64-v3 -C target-feature=+pclmulqdq (Rust), -mcpu=x86_64_v3+pclmul (Zig).`, and the default line `default: no target flags, -mcpu=baseline for Zig.`

In `check_dependencies(cxx)`, after the toolchain-1.89 entry:

```python
        ([ZIG, "version"], f"{ZIG} not found; install Zig {ZIG_VERSION} and pass ZIG=<its zig> to make"),
    ]
    ...
    found = output_of([ZIG, "version"]).strip()

    if found != ZIG_VERSION:
        stop(f"Zig {ZIG_VERSION} needed, {ZIG} is {found}; pass ZIG=<the zig of Zig {ZIG_VERSION}> to make")
```

The header's tool bullet gains, after Rust's sentence: `Zig: zig 0.17.1 (LLVM 22.1.8), ReleaseFast (LLVM's -O3 pipeline, no safety checks), its standard library compiled from source with the loops, std.heap.c_allocator.`, the two versions read at run time.

---

## Ordered Implementation Steps

1. **`foreign.h`** ([bench/compare/source/foreign.h](../bench/compare/source/foreign.h)). After `rust_find_str` (line 79), declare the 14 loops: `zig_sort`, `zig_map_get`, `zig_map_put`, `zig_format_int`, `zig_format_double`, `zig_parse_int`, `zig_parse_double`, `zig_hash_xxh3`, `zig_hash_wyhash`, `zig_hash_sip`, `zig_crc32`, `zig_validate`, `zig_count`, `zig_find`. Among the maps' functions (after line 89), declare `void *zig_map_new(const Inputs *in);` and `void zig_map_free(void *map);`. After `rust_inputs_size` (line 93), declare `size_t zig_inputs_size(void);`. In the comment of lines 5 and 6, name the Zig contenders and `zig/compare.zig`, and say that Zig's `Inputs` also repeats the struct by hand. Check: `grep -c '^void zig_\|^size_t zig_\|^void \*zig_' bench/compare/source/foreign.h` gives 17.

2. **`bench/compare/zig/compare.zig`** (new). The license header as three `//` lines and a blank line, then a `//!` comment saying what `lib.rs`'s says, plus that ReleaseFast removes every safety check, in the loops and in Zig's standard library alike. Then `Inputs`, `sink`, `keep`, `setOut`, `ZigMap` and the 17 exported functions of step 1, as `## Internal Structure` shows, in `lib.rs`'s order, each with a `///` comment. Check: `zig fmt --check bench/compare/zig/compare.zig` prints nothing, and `zig build-lib` with `ZIG_FLAGS` and `-mcpu=baseline` builds it.

3. **`foreign.cove`** ([bench/compare/source/foreign.cove:11](../bench/compare/source/foreign.cove#L11)). Add `"compare_zig"` after `"compare_rust"` in the `link` list. In the comment above it, change "the two archives" to "the three archives".

4. **The test files.** Add each Zig row after the work's last Rust row, with the label and function of the table in `## Architecture Decisions`. Add each Zig loop to its same-answer test, last in the `names` and `loops` arrays:
    - `sort_test.cove`: the `measure` line after line 46; `"mem.sortUnstable"`, `zig_sort` in `sorts_alike`; `test::equal<size_t>(zig_inputs_size(), sizeof(Inputs));` in `inputs_have_one_layout`; in the file comment (lines 5 and 6), Zig's `mem.sortUnstable`, and "the four languages".
    - `hash_test.cove`: `compare_rapidhash` (line 99) gains two parameters, `const char *zig_name, Loop zig_loop`, and measures them after line 103; `hashes_16_bytes` passes `"XxHash3 (Zig)", zig_hash_xxh3` and `hashes_4_kib` passes `"Wyhash (Zig)", zig_hash_wyhash`; `SipHash64(1, 3) (Zig)` after line 119; `hash.Crc32 (Zig)` after line 128; `"hash.Crc32"`, `zig_crc32` in `checksums_alike`; in `siphash13_matches_default_hasher`, `harness::run(zig_hash_sip, 1);` and `test::equal<uint64_t>(in.result, ours);` after Rust's pair; the file comment names Zig's XxHash3, Wyhash, SipHash64(1, 3) and Crc32.
    - `map_test.cove`: `{ "StringHashMap (Zig)", zig_map_get, zig_map_new, zig_map_free }` after line 31 in `GETTERS`; `AutoArrayHashMap (Zig)` after line 103; `"AutoArrayHashMap"`, `zig_map_put` in `puts_alike`; the file comment names Zig's StringHashMap and AutoArrayHashMap.
    - `fmt_test.cove`: one `measure` line in each of the four benchmarks, after lines 140, 148, 155 and 162; `"fmt.printInt"`, `zig_format_int` and `"fmt.float.render"`, `zig_format_double` in the two format tests; in `parses_alike`, `zig_parse_int` after `rust_parse_int` and `zig_parse_double` after `rust_parse_double`, with their names, and the comment and test `k < 4` (line 221) become "the first five" and `k < 5`; the file comment names Zig's printInt, float.render, parseInt and parseFloat.
    - `text_test.cove`: `unicode.utf8ValidateSlice (Zig)` after line 103 in `compare_validate`; `mem.find (Zig)` after line 115 in `compare_find`; `unicode.utf8CountCodepoints (Zig)` after line 133; the three same-answer tests gain `zig_validate`, `zig_count` and `zig_find`; the file comment names them.

    Check: `cat bench/compare/source/*_test.cove | grep -c '(Zig)"'` gives 14 (sort 1, hash 4 with the two calls of `compare_rapidhash`, map 2 with the `GETTERS` entry, fmt 4, text 3); `compare_validate`, `compare_find` and `GETTERS` each print two rows, so the tables gain 17.

5. **`run.py`** ([bench/compare/run.py](../bench/compare/run.py)).
    - Add `ZIG_NAME`, `ZIG`, `ZIG_VERSION` and `ZIG_FLAGS` after `LLVM20_TOOLCHAIN` (line 32), as `## Internal Structure` shows.
    - `FlagSet` (line 44) gains `zigcpu: str`, and its docstring names Zig's `-mcpu`. `flag_sets` (lines 126 and 137) passes `"baseline"` and `"x86_64_v3+pclmul"`, and its v3 line (line 139) adds `-mcpu={v3.zigcpu} (Zig)`.
    - `check_dependencies` (line 91) takes `cxx` alone. Its `cove22` entry (line 100) moves to `main`, and the Zig entry and version check are added.
    - `build_foreign` (line 152), after the C++ archive: `run([ZIG, "build-lib", *ZIG_FLAGS, f"-mcpu={flag_set.zigcpu}", "--cache-dir", str(HERE / "build/zig-cache"), "zig/compare.zig", f"-femit-bin={foreign / 'libcompare_zig.a'}"])`. Its docstring names three archives.
    - `describe_setup` (line 286): read `zig cc --version` and match `clang version (\d+\.\d+\.\d+)`, stopping with `cannot read zig's LLVM version from zig cc --version` when it does not match. Add the Zig sentence after Rust's (line 313), and change the default line (line 318).
    - `main` (line 359): with `--check <clang++>`, run `check_dependencies` and return. Otherwise the usage line becomes `usage: run.py --check <clang++>, then run.py <cove> <clang++> <clang 22 cove>`; after `check_dependencies(cxx)`, stop with the moved cove22 message when `[cove22, "help"]` fails.
    - The module docstring names Zig among the contenders and gives both forms of the command line.

    Check: `ZIG=/nonexistent python3 bench/compare/run.py --check clang++-20` prints `bench-compare: /nonexistent not found; install Zig 0.17.1 and pass ZIG=<its zig> to make` and exits 1.

6. **`Makefile`** ([Makefile:164](../Makefile#L164)). Add `ZIG ?= zig` after `LLVM22_CONFIG ?= llvm-config-22`. Move the environment of the `run.py` line into a recursive variable, `BENCH_ENV = LLVM22_CONFIG=$(LLVM22_CONFIG) ZIG=$(ZIG) PKG_CONFIG_PATH=…` (the current `PKG_CONFIG_PATH` expression, unchanged). In the recipe, after the `LLVM22_CONFIG` test, add `$(Q)$(BENCH_ENV) python3 bench/compare/run.py --check $(LLVM_BINDIR)/clang++`. The last line becomes `$(Q)$(BENCH_ENV) python3 bench/compare/run.py …` with its arguments unchanged. The comment above names Zig 0.17.1 (`ZIG`) among the requirements and says that `run.py --check` checks them all before the second cove is built. Check: `make -n bench-compare ZIG=/opt/zig/build/stage3/bin/zig` shows the `--check` line before the `compare-clang22` build.

7. **The run.** On a quiet machine, under the session's heavy-work lock if one is in use: `time make PROFILE=release bench-compare ZIG=/opt/zig/build/stage3/bin/zig > results.md`. It must pass every same-answer test and print 71 rows in each of the two tables. Keep `results.md` and the time it took for step 8. If a same-answer test fails, fix the Zig loop, not the test.

8. **`docs/performance.md`.**
    - Line 3: "against the C library, C++, Rust and Zig".
    - **Results** (line 8). First find out whether another plan of the stack has already added rows: `git log --oneline 6b455c06..HEAD -- docs/performance.md`.
        - If it prints nothing, this plan is the first: replace everything from the header's first bullet to the end of the `x86-64-v3` table with `results.md`, unchanged, and do the **LLVM 20 against LLVM 22** item below and step 9.
        - Otherwise, add only the 17 Zig rows of each table from `results.md`, each after its work's last Rust row, and the header's Zig sentence and Zig flags; leave every other figure, the LLVM section and step 9 for the full refresh at the end of the stack. Say in the commit message that the Zig rows come from a run of their own.
    - **Contenders** (line 142): add a row: `` `mem.sortUnstable`, `StringHashMap`, `AutoArrayHashMapUnmanaged`, `fmt.printInt`, `fmt.float.render`, `fmt.parseInt`, `fmt.parseFloat`, `hash.XxHash3`, `hash.Wyhash`, `SipHash64(1, 3)`, `hash.Crc32`, `unicode.utf8ValidateSlice`, `unicode.utf8CountCodepoints`, `mem.find` `` | the standard library of Zig 0.17.1 | compiled from source with the loops, with the run's `-mcpu` | no: `utf8ValidateSlice` and `mem.find` take their vector width from `-mcpu` at compile time; `hash.Crc32` reads a table one byte at a time. Confirm the last column on the run's archives, as the paragraph below the table says: `objdump -d bench/compare/build/foreign/libcompare_zig.a | grep -c cpuid` gives 0. After the paragraph, add: "`utf8CountCodepoints` decodes, and so checks, every sequence it counts; `mem.find` builds a Boyer–Moore–Horspool table of 256 entries on each call."
    - **How it measures** (line 172): in "Loops in each language", add "Zig's as `export fn` functions"; in "The same `keep`", say that Zig's `keep` is a volatile store and an empty `asm` with a memory clobber, Zig having no fence builtin, and that ReleaseFast removes Zig's checks, the standard library's included; in "Two flag sets", add `-mcpu=baseline` and `-mcpu=x86_64_v3+pclmul` for Zig; in "Each language at its release settings", add "Zig: `zig build-lib -OReleaseFast`, LLVM's `-O3` pipeline with every safety check off, its standard library compiled with the loops; Zig's LLVM is 22.1.8, the `std clang 22` columns' version, so a Zig row's `Ratio clang 22` compares std and Zig on the same LLVM."
    - **LLVM 20 against LLVM 22** (line 209), only when the run was pasted whole: check every bullet again against the new tables. Replace each figure with the new run's figure for the same row and column, and recompute each percentage and each "about" figure (a ratio times std's figure in the same run) the way the bullet computes it. Apply the section's own rules: a difference counts only where both flag sets show it, and a difference within the two spreads is noise. A bullet the new run no longer supports is rewritten to what the run shows, or removed. The table of standard-library diffs compares sources and stays.
    - **Running it** (line 290): the command becomes `make PROFILE=release bench-compare ZIG=/opt/zig/build/stage3/bin/zig > results.md`, with a comment that `ZIG` names a zig that is not on `PATH`. The requirements gain "Zig 0.17.1, exactly (`ZIG` names its `zig`; another release stops the run, since `zig/compare.zig` follows that release's standard library)". "It takes about 6 minutes" becomes the time step 7 took, rounded to the minute.
    - **Limits** (line 312): add "Zig's contenders are its standard library's alone; no Zig package is fetched."

9. **Figures quoted from the run**, only when step 8 pasted the run whole. Each of these quotes a row of the default table. Replace each figure with the new run's for the same row and column:
    - [docs/rationale.md:1408](../docs/rationale.md#L1408): `sort::sort` against `qsort`, with the ratio; `Map` hits and misses against `HashMap foldhash` and `flat_hash_map`; `crc32::update` against `crc32fast` and `libdeflate`; `format_int` and `format_double` against `snprintf`; `parse_double` against `strtod`.
    - [docs/std/fmt.md:111](../docs/std/fmt.md#L111) and [docs/std/fmt.md:239](../docs/std/fmt.md#L239): `format_int`, `format_double`, `parse_double` and `parse_int` against the C library.

    Check: `grep -rn 'performance.md#results' docs/` lists only these three places, and each figure in them appears in the new default table.

10. **The other documents.**
    - [docs/build.md:811](../docs/build.md#L811), [README.md:99](../README.md#L99), [docs/std/README.md:40](../docs/std/README.md#L40) and [ROADMAP.md:239](../ROADMAP.md#L239): "C, C++ and Rust" becomes "C, C++, Rust and Zig".
    - [CLAUDE.md:21](../CLAUDE.md#L21): the `make bench-compare` paragraph names Zig among the contenders and Zig 0.17.1 (`ZIG`) among the requirements, and says the requirements are checked before the clang 22 cove is built. [CLAUDE.md:10](../CLAUDE.md#L10): add `bench/compare/zig/` to the list of directories whose files carry the license header.
    - [.agents/ssot/benchmarks.md:9](../.agents/ssot/benchmarks.md#L9): append "Add Zig as a contender (user decisions, 2026-12-06): its rows use the fastest option of Zig's standard library for each work, no third-party package; maps with `std.heap.c_allocator`; one row per work; ReleaseFast only. Benchmark figures across a stack of plans: each plan adds its own rows and checks the figures it quotes, one full refresh of `docs/performance.md` runs at the end of the stack, and only the first plan of a stack to change its tables pastes a whole run." After line 15, add a paragraph "Plan choices of the bench-compare-zig plan (2026-12-06), open to change:" with: an alternative replacing a row's obvious Zig function only when faster beyond both spreads in both flag sets; `bench/compare/zig/compare.zig` built by `zig build-lib -OReleaseFast -fPIC -lc` with `-mcpu=baseline` or `-mcpu=x86_64_v3+pclmul`; `std.heap.c_allocator`; Zig 0.17.1 pinned, found through `ZIG`; `Inputs` repeated by hand and checked by size; `keep` as a volatile store and an `asm` memory clobber; `run.py --check` before the clang 22 cove is built; and the rule that every work added to `bench/compare` later carries a Zig contender where Zig's standard library has a counterpart, as it carries a Rust one.
    - [.agents/ssot/README.md:65](../.agents/ssot/README.md#L65): "comparisons with C, C++, Rust and Zig".

11. **Verify.** Run `## Verification`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `bench/compare/zig/compare.zig` |
| Modify | `bench/compare/source/foreign.h` |
| Modify | `bench/compare/source/foreign.cove` |
| Modify | `bench/compare/source/sort_test.cove` |
| Modify | `bench/compare/source/hash_test.cove` |
| Modify | `bench/compare/source/map_test.cove` |
| Modify | `bench/compare/source/fmt_test.cove` |
| Modify | `bench/compare/source/text_test.cove` |
| Modify | `bench/compare/run.py` |
| Modify | `Makefile` |
| Modify | `docs/performance.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/std/fmt.md` |
| Modify | `docs/build.md` |
| Modify | `docs/std/README.md` |
| Modify | `README.md` |
| Modify | `ROADMAP.md` |
| Modify | `CLAUDE.md` |
| Modify | `.agents/ssot/benchmarks.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

Run with `ZIG=/opt/zig/build/stage3/bin/zig` unless a case says otherwise.

| Case | Result |
| --- | --- |
| `make PROFILE=release bench-compare` on this machine | two tables of 71 rows; each work's Zig row follows its Rust rows; a Zig row's `Rust LLVM 20` and `Ratio Rust LLVM 20` cells are `–` |
| The header | a Zig sentence naming `zig 0.17.1 (LLVM 22.1.8)` and ReleaseFast; `default: no target flags, -mcpu=baseline for Zig.`; the x86-64-v3 line ends `-mcpu=x86_64_v3+pclmul (Zig).` |
| `ZIG` unset and no `zig` on `PATH` | `bench-compare: zig not found; install Zig 0.17.1 and pass ZIG=<its zig> to make`, exit 1, printed before the clang 22 cove's build starts |
| `ZIG` names a zig whose `zig version` prints `0.15.2` | `bench-compare: Zig 0.17.1 needed, <path> is 0.15.2; pass ZIG=<the zig of Zig 0.17.1> to make`, exit 1, before any build |
| `ZIG=../zig/bin/zig` (a relative path) | resolved against the repository root, and used in `bench/compare/` as that absolute path |
| `zig cc --version` without `clang version X.Y.Z` on its first line | `bench-compare: cannot read zig's LLVM version from zig cc --version`, exit 1 |
| A crate missing from cargo's cache, everything else present | the `--check` step passes, since `check_dependencies` checks tools, packages and `rapidhash.h`, not crates; the run stops at cargo's offline build with cargo's error, as today |

The same-answer tests, in `cove test --release` of `bench/compare`, after `run.py` has built the archives (each unit-testable there):

| Test | Zig loop | Must give |
| --- | --- | --- |
| `sorts_alike` | `zig_sort` | the same 100,000 sorted ints as `sort::sort` |
| `inputs_have_one_layout` | `zig_inputs_size` | Cove's `sizeof(Inputs)` |
| `gets_alike` | `zig_map_get` | 0 for the first hit, 9,999 after 10,000 gets, `UINT64_MAX` for a miss |
| `puts_alike` | `zig_map_put` | length 10,000 |
| `formats_integers_alike` | `zig_format_int` | std's exact text for n = 1, 2, 64 and 1,024 |
| `formats_doubles_alike` | `zig_format_double` | text that `strtod` reads back to the same bits (`1e0`, `1.23456789e5` and `-2.5e-300` are Zig's forms) |
| `parses_alike` | `zig_parse_int`, `zig_parse_double` | the integer, or the double's bits, of item n − 1 |
| `checksums_alike` | `zig_crc32` | std's CRC-32 of the 4 KiB |
| `siphash13_matches_default_hasher` | `zig_hash_sip` | std's `siphash13` of 16 bytes with the zero key |
| `validates_alike` | `zig_validate` | 1, 1 and 0 for ASCII, Cyrillic and Cyrillic with a 0xFF byte |
| `counts_alike` | `zig_count` | 32,768 |
| `finds_alike` | `zig_find` | `UINT64_MAX` for both needles, and std's index for the needle taken from the text |

`zig_hash_xxh3` and `zig_hash_wyhash` have no same-answer test, as foldhash and `std::hash` have none: they are other hash functions, with other answers.

---

## Verification

- **Size:** count the precedent's formula, with `bench/compare/zig/compare.zig` added, in the branch and in an export of main, and take the difference:

    ```sh
    count() {    # run in a tree's root
        files="bench/compare/source/*.h bench/compare/source/*.cove bench/compare/run.py $(ls bench/compare/zig/compare.zig 2>/dev/null)"
        code=$(cat $files | grep -cvE '^\s*($|//|#|/\*|\*)')
        tests=$(awk '/^\[\[test\]\]/{t=1} t && !/^\s*($|\/\/)/{n++} t && /^}/{t=0} END{print n+0}' bench/compare/source/*_test.cove)
        echo $((code - tests))
    }
    after=$(count)
    base=$(mktemp -d) && git archive main bench/compare | tar -x -C "$base"
    before=$(cd "$base" && count)
    echo $((after - before + 6))    # 6: the Makefile's added lines, which the formula's files leave out
    ```

    The result must be at most 300.
- **Format:** `$ZIG fmt --check bench/compare/zig/compare.zig` prints nothing.
- **The checks first:** `make PROFILE=release bench-compare ZIG=/nonexistent` prints the Zig line of `## Expected Behaviour` and no line of the `compare-clang22` build. With a script in the scratchpad that prints `0.15.2` for `version`, passed as `ZIG`, it prints the version line.
- **The run:** step 7's run passes every same-answer test, prints 71 rows per table, and is in `docs/performance.md` unchanged.
- **Figures:** every figure that `docs/performance.md`'s prose, `docs/rationale.md` and `docs/std/fmt.md` quote from the run is found in the pasted tables, in the row and column the sentence names.
- **The site:** `make docs` builds with `--strict`. `make test` is not needed: nothing under `src/`, `lib/` or `tests/` changes, and no code fence is added to a document.
- **Headers:** `head -4 bench/compare/zig/compare.zig` shows the license header and a blank line.

---

## Documentation Impact

All in steps 8 to 10. `docs/performance.md` is the page for the comparison. The other documents name the contenders in one phrase and link to it, or quote one of its rows. The spec, tour, rationale sections and `docs/from-c.md` describe no part of `bench-compare`, so they are unchanged except for the figures `docs/rationale.md` quotes.

---

## Potential Challenges

- **Zig compiles for the host by default.** Without `-mcpu=baseline`, the default set's Zig archive would use AVX-512 on this Ryzen; always pass the flag set's `-mcpu`.
- **`float.render` with a buffer under 53 bytes** traps in ReleaseSafe and hangs in ReleaseFast: the prototype's first version rendered into the 32-byte `in.out`, and `formats_doubles_alike` timed out. Render into a buffer of `std.fmt.float.min_buffer_size`.
- **cove does not relink when an archive changes.** `run_cove` deletes the test executables for this reason; when testing by hand, delete `build/release-test/compare` after rebuilding the Zig archive.
- **0.17.1's names differ from older guides:** `std.mem.indexOf` is now `std.mem.find`, `[_]u8{0} ** 16` does not parse (use `@splat(0)`), `@cImport` is gone, and `asm` clobbers are written `.{ .memory = true }`. Follow 0.17.1's sources in `/opt/zig/build/stage3/lib/zig/std/`.
- **Zig's `XxHash3` is fast on short input and very slow on long input** in 0.17.1: 1.5 ns for 16 bytes, but 11,740 to 14,092 ns for 4 KiB, about 100 times Wyhash. Keep the two hash rows on their two functions, as `## Architecture Decisions` sets them.
- **A busy machine moves the figures.** In the prototype, run beside other work, std's own `Map put` took 252,926 ns against the 114,595 of the committed run; run step 7 on a quiet machine, and run it again if std's figures stray far from the committed run's without a code change to explain it.
- **The LLVM section's bullets may not hold on a new run.** Step 8 rewrites what no longer holds; it does not keep a claim whose figures changed sides.

---

## Critical Files

- [bench/compare/rust/src/lib.rs](../bench/compare/rust/src/lib.rs): the precedent for every Zig loop, the struct mirror and `keep`.
- [bench/compare/run.py](../bench/compare/run.py): `check_dependencies`, `flag_sets`, `build_foreign`, `describe_setup`, `main`.
- [bench/compare/source/foreign.h](../bench/compare/source/foreign.h): `Inputs`, the field order to mirror.
- [bench/compare/source/map_test.cove](../bench/compare/source/map_test.cove): `GETTERS`, the one place where rows come from a table.
- [Makefile:164](../Makefile#L164): the `bench-compare` target.
- [docs/performance.md](../docs/performance.md): every section step 8 changes.
- [.agents/ssot/benchmarks.md](../.agents/ssot/benchmarks.md): the decisions and plan choices of the comparison.
- `/opt/zig/build/stage3/lib/zig/std/`: the sources of the Zig functions, for their signatures in 0.17.1.

---

## Non-Goals

- **No Zig LLVM 20 column.** Zig 0.17.1 builds against one LLVM major, 22; a Zig on LLVM 20 would be an older Zig release, with another standard library, so the column would not isolate the compiler.
- **No second Zig row per work**, such as the `print` path for formatting or `ArrayHashMap` for maps.[^direct-fmt]
- **No ReleaseSafe build.** ReleaseFast is Zig's release setting for speed, the one comparable with Cove's release profile and C++'s `-O2`.
- **No Zig packages.** Only Zig's standard library; nothing is fetched.
- **No CI or container change.** `make bench-compare` runs in neither.
- **Other plans are not edited.** Plans that add works to `bench/compare` later (std-arena-additions, std-string-builder, std-io-str, std-stable-sort, std-sort-with, std-text-speed, std-iteration-convention, std-list-operations, std-ring-buffer, std-binary-heap, std-string-additions, and new container modules) add their Zig contender in their own change where Zig's standard library has a counterpart, the fastest one by the rule of this plan, and none where it has none; they add rows to `docs/performance.md` without pasting a whole run. `plans/std-string-builder.md` already adds its own Zig row. Step 10 records the rule in `.agents/ssot/benchmarks.md`. Counterparts in 0.17.1 include `std.ArrayList`, `std.Deque`, `std.PriorityQueue`, `std.heap.ArenaAllocator`, `std.mem.sort` (stable, block sort) and `std.mem.sortUnstable` with a comparator; 0.17.1 has no `SegmentedList`. If such a plan has merged before this one, this plan's implementer adds the Zig rows for its works by the same rule and lists them in the plan's implementation notes.

---

## Addendum: Prototype

A scratch copy of `bench/compare` held `compare.zig` with the 16 functions of its first version (Wyhash for both hash rows, `AutoHashMap` for puts), built by zig 0.17.1 (LLVM 22.1.8) with `-OReleaseFast -fPIC -lc`, and the Zig rows alone in the benchmarks, with the same-answer tests extended as step 4 says. The C++ and Rust archives were the ones the last committed run left in `build/foreign`. The release cove of commit 6b455c06 built it with clang 20. Measured 2026-12-06 on the Ryzen 9 7900 under WSL2, one run per set, with other work running on the machine.

- The archive linked with no change to the link line but `compare_zig`, and with no warning. Its undefined symbols are the C library's, libpthread's and `__divti3`, which libgcc supplies. Its stack is not executable, and its code holds no `cpuid`.
- Every same-answer test passed in both sets, `inputs_have_one_layout` and `siphash13_matches_default_hasher` included, once `zig_format_double` rendered into a 53-byte buffer.
- Building the archive took 7 to 21 s per build.
- The 17 Zig pairs took 16.5 s per `cove test --bench`.

| Work | std, default | Zig, default | Ratio | std, x86-64-v3 | Zig, x86-64-v3 | Ratio |
| --- | --- | --- | --- | --- | --- | --- |
| format_int | 5.83 | 7.03 | 1.21 | 6.27 | 6.90 | 1.1 |
| format_double | 17.31 | 24.14 | 1.39 | 17.00 | 23.09 | 1.36 |
| parse_int | 11.29 | 9.35 | 0.829 | 10.35 | 9.09 | 0.878 |
| parse_double | 16.38 | 22.49 | 1.37 | 14.92 | 17.96 | 1.2 |
| rapidhash 16 bytes / Wyhash | 0.95 | 1.62 | 1.71 | 0.93 | 1.64 | 1.77 |
| rapidhash 4 KiB / Wyhash | 115.15 | 119.34 | 1.04 | 116.24 | 121.24 | 1.04 |
| siphash13 16 bytes | 6.11 | 10.27 | 1.68 | 6.14 | 10.78 | 1.76 |
| crc32::update 4 KiB | 68.89 | 7,457.03 | 108 | 59.53 | 6,741.24 | 113 |
| Map get, hit | 5.77 | 6.13 | 1.06 | 5.81 | 5.91 | 1.02 |
| Map get, miss | 3.48 | 7.51 | 2.16 | 3.13 | 5.66 | 1.81 |
| Map put 10000 u64 | 252,926.38 | 296,965.34 | 1.17 | 250,926.55 | 288,006.64 | 1.15 |
| sort 100000 ints | 912,538.50 | 3,552,475.00 | 3.89 | 890,206.25 | 3,429,335.75 | 3.85 |
| validate 64 KiB ASCII | 1,666.30 | 1,659.55 | 0.996 | 703.71 | 820.59 | 1.17 |
| validate 64 KiB Cyrillic | 33,162.78 | 85,802.79 | 2.59 | 2,755.62 | 85,006.32 | 30.8 |
| count 64 KiB Cyrillic | 836.22 | 32,500.87 | 38.9 | 770.06 | 25,938.15 | 33.7 |
| find "the zebra" 64 KiB | 5,920.16 | 23,298.91 | 3.94 | 6,230.44 | 27,322.49 | 4.39 |
| find "zebra" 64 KiB | 417.49 | 32,803.53 | 78.6 | 411.48 | 38,500.52 | 93.6 |

Figures are ns per operation, std::bench's medians; the ratio is Zig's time ÷ std's, each pair measured together. Spreads were within ±4% except the map gets (up to ±16.7%) and `parseFloat` at default flags (±11.7%). std's `Map put` figures are about twice the committed run's, so this table shows the shape of the results, not figures for the documents.

---

## Addendum: Alternatives in Zig's standard library

For each work, the alternatives in `/opt/zig/build/stage3/lib/zig/std/` of 0.17.1 that do the same work, and what was measured. The alternatives were added to the prototype of [Addendum: Prototype](#addendum-prototype) and timed against std in the same runs, default flags and then x86-64-v3, on 2026-12-06 with other work on the machine (load average about 3). Figures are ns per operation, std::bench's medians, each pair measured together; spreads within ±5% except where shown.

| Work | Alternatives read | Measured, default / x86-64-v3 | Row uses |
| --- | --- | --- | --- |
| sort | `std.sort.pdq` (what `mem.sortUnstable` calls), `std.mem.sort` (block sort, stable), `std.sort.heap`, `std.sort.insertion` | `sortUnstable` 3,740,888 / 3,497,315; `mem.sort` 5,417,015 / 5,142,086 | `mem.sortUnstable` |
| Map get | `StringHashMap` (80% maximum load, `default_max_load_percentage`), `StringArrayHashMapUnmanaged`; the unmanaged `StringHashMapUnmanaged` is the same table | hit: 6.74 / 6.44 against 8.33 / 9.13 (±9.6%); miss: 6.39 / 8.32 against 8.52 / 8.21 | `StringHashMap` |
| Map put | `AutoHashMap`, `AutoArrayHashMapUnmanaged` | 323,700 / 306,612 against 250,385 / 239,233 (std 272,412 / 256,038 in the same pairs) | `AutoArrayHashMapUnmanaged` |
| format_int | `fmt.printInt` (two digits per step, then a fixed `Writer`'s copy), `bufPrint` with `{d}` (the same writer behind a format string) | one path; not measured apart | `fmt.printInt` |
| format_double | `fmt.float.render` (Ryu), `bufPrint` with `{e}` (calls `render`) | one path | `fmt.float.render` |
| parse_int, parse_double | `fmt.parseInt` (also behind `parseUnsigned`), `fmt.parseFloat` (Eisel–Lemire with a fallback) | one path each | as listed |
| rapidhash 16 bytes | `Wyhash`, `XxHash3`, `XxHash64`, `CityHash64`, `Murmur2_64`, `Fnv1a_64`; Zig has no rapidhash | Wyhash 1.74 / 1.74, XxHash3 1.52 / 1.53, CityHash64 1.79 / 1.84, Murmur2_64 1.98 / 2.23, XxHash64 2.87 / 2.92 | `XxHash3` |
| rapidhash 4 KiB | the same | Wyhash 124.52 / 126.61, CityHash64 196.64 / 184.66, XxHash64 221.50 / 223.35, Murmur2_64 426.36 / 426.95, XxHash3 11,740 / 14,092 | `Wyhash` |
| siphash13 | `SipHash64(1, 3)` only (`SipHash128` gives 128 bits) | – | `SipHash64(1, 3)` |
| crc32::update | `hash.Crc32`, which is `crc.@"CRC-32/ISO-HDLC"`, a 256-entry table read one byte at a time; `crc.Crc32c` uses SSE4.2's `crc32` instruction but computes CRC-32C, another polynomial with other answers | – | `hash.Crc32`; anything faster needs a third-party package |
| validate | `unicode.utf8ValidateSlice` (skips leading ASCII 16 or 32 bytes at a time by `std.simd.suggestVectorLength`, then a scalar state machine); `Utf8View.init` calls it | – | `utf8ValidateSlice` |
| count | `unicode.utf8CountCodepoints` (ASCII a word at a time, then decodes each sequence); `Utf8View`'s iterator decodes too | – | `utf8CountCodepoints` |
| find | `mem.find` (linear for needles of 2 to 4 bytes, Boyer–Moore–Horspool for longer ones; SIMD only for a 1-byte needle, through `findScalarPos`), `mem.findPosLinear` | "the zebra": `find` 23,819 / 29,226, `findPosLinear` 25,592 / 114,045; "zebra": `find` 34,588 / 41,256, `findPosLinear` 21,349 / 112,870 | `mem.find`: `findPosLinear` wins "zebra" at default flags only |

Load factor is a parameter of `std.HashMap`, not another function; every map row keeps Zig's default of 80%, as the Rust and C++ maps keep theirs.

---

## Notes

[^direct-fmt]: `fmt.printInt` and `fmt.float.render` write a number's text with no format string, as std's `format_int` and `format_double`, `itoa` and `zmij` do. Zig's `print` path (`bufPrint` with `{d}` or `{e}`) parses its format at compile time and then calls the same writers; the Rust table has both kinds (`Display` and `Debug`) because Rust's direct writers are crates, not its standard library. One row per work keeps the table to the functions a Zig program reaches for first. `printInt` itself goes through a fixed-buffer `std.Io.Writer`.

[^wyhash]: Zig 0.17.1 has no rapidhash. Of its byte hashes, XxHash3 is fastest on 16 bytes in both flag sets and Wyhash, rapidhash's ancestor and the hash of `StringHashMap` and `AutoHashMap`, on 4 KiB; XxHash3's long path takes about 100 times as long there. One hash for both rows would put Zig's slower answer in one of them. The rapidhash rows' Rust contender is foldhash for the same reason: each language's fastest general-purpose byte hash.

[^one-call]: A sample lasts at least 10 ms, and at 1.5 ns per operation it holds about 6.7 million operations; one indirect call and return of a few nanoseconds adds under one part in a million. The Rust and C++ loops are called the same way, and std's own loops through the same `Loop` pointer.

[^c-allocator]: Zig's release builds of executables default to `std.heap.smp_allocator`, Zig's own allocator. Every other contender in the table allocates with glibc's `malloc`: std's `mem::heap`, `std::unordered_map`, Abseil and Rust's global allocator. `c_allocator` keeps the allocator out of the comparison, so the `Map put` row compares hash tables. The `std-string-builder` plan's prototype used `c_allocator` for its Zig loops too.

[^release-fast]: In zig 0.17.1's sources, `src/codegen/llvm.zig:589` gives the code generator `Aggressive` for every mode but Debug, and `src/zig_llvm.cpp:371` runs the `O3` module pipeline for every mode but Debug and ReleaseSmall. ReleaseFast and ReleaseSafe therefore optimize alike; ReleaseFast differs by leaving runtime safety off, which removes bounds, overflow, alignment and `unreachable` checks and makes their failures undefined behaviour. Rust's contenders keep their standard library's checks; Cove and C++ have none.

[^pic]: Clang links PIE executables by default on Ubuntu, and a non-PIC object in one fails to link. zig 0.17.1 with `-lc` already produced position-independent code in the prototype (only `R_X86_64_PC32`, `PLT32` and TLS relocations outside debug sections); `-fPIC` states the requirement rather than rely on that default.

[^compiler-rt]: zig 0.17.1 bundles its compiler runtime only into executables and shared libraries (`src/Compilation.zig:1787`, `want_compiler_rt orelse is_exe_or_dyn_lib`). The prototype's archive left `__divti3` undefined, and the harness's link resolved it from libgcc, with no change to the link line. Bundling the runtime would add a second copy of routines that Rust's archive also carries in its `compiler_builtins`.

[^rebuild]: Two identical `zig build-lib` runs in the prototype took 9.2 s and 7.4 s. Building only on the first `build_foreign` call of a flag set would save about 18 s of a run of several minutes, at the cost of a condition tying the Zig build to the Rust toolchain argument.

[^pin]: Between 0.15 and 0.17, Zig renamed `std.mem.indexOf` to `find`, replaced its I/O interfaces, removed `@cImport` and changed the `asm` clobber syntax. A different release would fail to compile `compare.zig`, or compile it against a different library, which would change the figures without the header saying so. The Rust side pins only its LLVM 20 toolchain because Rust's standard library keeps its API stable; its default toolchain's version is printed in the header.

[^zig-llvm]: `zig version` and `zig env` print Zig's release and paths, not its LLVM. zig links `libclang-cpp` and `libLLVM` of one LLVM release (`ldd` shows `/usr/lib/llvm-22/lib/libLLVM.so.22.1` and `libclang-cpp.so.22.1` here), and `zig cc --version` prints that clang's version: `Ubuntu clang version 22.1.8 (++20260714014902+ca7933e47d3a-1~exp1~20260714135019.80)`, the same string as the `std clang 22` columns' compiler.

[^check-first]: The Makefile's `bench-compare` recipe runs `$(MAKE) … ROOT_BUILDDIR=$(ROOT_BUILDDIR)/compare-clang22` before `run.py`, so `run.py`'s checks of cargo, the toolchain, pkg-config's packages and `rapidhash.h` run only after a full build of the second cove. `docs/performance.md` says the run checks each requirement before it builds anything, which the user decided. Adding Zig's check in `check_dependencies` alone would leave Zig found missing only after that build. One `--check` call before the build makes the statement true for every requirement, Zig's included, and reuses `check_dependencies` as it is.

---

## Implementation Notes

- **Two runs, the second pasted.** Step 7's first run (969 s, which included the first build of the clang 22 cove in `build/compare-clang22`) measured a tree whose documents were already edited, so its header read `at commit 83d7acd7 (with uncommitted changes)`. The document edits were set aside and the run repeated on the clean tree at the code commit (505 s, the clang 22 cove already built); that second run is the one in `docs/performance.md`, pasted unchanged. Both passed every same-answer test and printed 71 rows per table. **Running it** therefore gives both times, "about 8 minutes on the machine above, 16 with the first build of the clang 22 cove", where the plan asked for one.
- **The LLVM 20 against LLVM 22 section, rechecked.** Most bullets no longer held on the new run and were rewritten to what it shows, by the section's own rules: "the zebra" now moves in opposite directions in the two sets (13 to 15% less on clang 22 with `x86-64-v3`, 3 to 6% more at default flags), the `-O3` map-hit difference and the clang 22 differences in counting and CRC-32 with `x86-64-v3` are gone, `format_int` with `x86-64-v3` and `parse_int` at default flags now differ in one set only, and UTF-8 validation's code-layout swing at default flags runs the other way (the `-O2` run is now the slow one on ASCII). On the Rust side, `memchr::memmem` on LLVM 20 is still slower in both sets and `Display` faster; `str::parse` of an `i64`, `Debug`, the foldhash misses and `chars().count()` now differ in one set only, and `crc32fast` disagrees between the sets.
- **Figures the plan quotes.** The Zig `Map put` row came out at 0.72 of std's time in both sets (0.92 to 0.93 in the plan's prototype), and std's own figures sit a little above the committed run's (`Map put` about 120,000 ns against 114,595; `crc32::update` 61 to 75 ns against about 58). No document quotes the prototype's figures; `docs/rationale.md` and `docs/std/fmt.md` quote the new run's.
- **Small choices.** `zig_map_put` takes `in.numbers` as a slice after its `keep`, as `lib.rs`'s `put` does, and the `16 bytes` comment of `hashes_16_bytes` moved above its call, which the extra arguments made too long for a trailing comment. `foreign.cove`'s link line wraps before `"dl"` to stay within 120 columns.
- **Size.** By `## Verification`'s formula the branch adds 260 lines (254 counted in the formula's files, plus the 6 the plan allots the Makefile), within the budget of 300.
- **Audit round 1, the count sentence.** Step 8 asked for "`utf8CountCodepoints` decodes, and so checks, every sequence it counts", and the Internal Structure for `catch unreachable` inside `zig_count`'s loop; under ReleaseFast the two contradict each other. `utf8CountCodepoints` decodes only to return an error, so once the loop declares the error unreachable LLVM drops the decoding: the archive's `zig_count` holds the word-wide ASCII skip and a lead-byte length lookup, with no continuation-byte check. Invariant restored: the Contenders paragraph says what each row's timed code does. The sentence now says that the row skips ASCII a word at a time, steps by lead bytes and checks nothing, like the other counts, which all assume valid UTF-8; the loop stays as the plan wrote it, so the pasted run still holds. Readers of the sentence: only that paragraph.
- **Audit round 1, stale comments.** `bench/compare/cove.project`'s first line and the comment on `harness.cove`'s `key_data`, which `zig_map_new` now reads too, named only C++ and Rust; both now name Zig. Neither file is in the plan's table.
- **The header's commit.** The run's header names commit 83d7acd7, the code commit as it was measured. Folding the two comment fixes into that commit gave it a new id; its code is the same apart from those two comments, so the figures stand, but the id the header names is no longer on the branch.
