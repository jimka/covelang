# String performance research for Cove's `std::string`

Research run of 2026-11-23, on `feature/string-update` (section 1). The prototypes, benchmark programs, harness, data
and results it names were in a research directory, called `R/` below, which was not kept: only this report is in the
repository, and the paths under `R/` only say where each figure came from. Its first two recommendations, `ap7` and
`gr6`'s rounding, are in `lib/std/string.cove` since `plans/implemented/string-append.md`.

## Summary

Ratios are times against the branch (`cur`) unless another base is named; "1.5x" means 1.5 times faster. Every
variant named here passed the fuzz program under ASan and UBSan.

### Ranked by gain

| # | Strategy | Main numbers | Cost | Fits the decisions? |
| --- | --- | --- | --- | --- |
| 1 | **`append` rewritten** (`ap7`, or `ap6`): heap bit read once, growth in an out-of-line `append_growing`, terminator stored before `memcpy` (3.1) | clang `-O2`: 1.25 to 1.55x on short appends, 1.5x building a long string; gcc `-O2`: 1.5x on a long string, unchanged on short appends. `ap6` adds 1.4x for calls that are not inlined and costs gcc 20% on one row | +34 code lines over the file's 140; one more exported function | yes |
| 2 | **`append_byte` on its own fields** (`ab2`, part of 1) (3.2) | 1.8x on a long string with both compilers; 1.17x (clang) and 1.27x (gcc) on short ones; explains and removes most of gcc's 1.4x loss | +18 code lines | yes |
| 3 | **Interning, or views or offsets into one buffer, for many immutable strings** (7) | 89 bytes per 44-byte line as `String`; 60 as `Str` into a buffer; 52 as offsets; 4 plus the distinct strings when interned, with equality 20 to 100x and sorting 1.4 to 1.9x faster | new std modules, each its own design; `Str` + `Arena` works today | yes (additions) |
| 4 | **Three-word `String`** (`l24c`): 24 bytes, 22 inline, allocator stored only when given (5.1) | 25% less per string; traversal 1.25 to 1.33x; appends within about 10% of `ap6`; `clear`-and-reuse 1.12 to 1.19x slower, short `append_byte` 1.16 to 1.33x slower; arena strings 1.45 to 3.6x slower (14 inline) | +61 code lines over `ap6`; byte-order dependent; 56-bit capacity (24-bit on 32-bit targets) | **no**: size, word 0, 22 inline with an allocator |
| 5 | **Inline bytes kept zero, `equals`/`compare`/`hash` by words** (`zp6`) (3.3) | equal short strings 1.7x; `qsort` of 1 M identifiers 1.5x; hash of an inline string 3x; no measurable cost | +7 code lines and an invariant; new methods | yes (new API) |
| 6 | **Build in a scratch string, then copy exactly** (4.3) | 20% less memory and 1.15 to 1.2x faster than building each string in place | none: today's API | yes |
| 7 | **Growth by 1.5 instead of 2** (`gr15_6`) (4.2) | 13 to 14% less memory for built strings; 1.55 to 1.65 times the allocator calls; time within noise | one line | yes, with the page's "twice" changed |
| 8 | **Capacity rounded to fill the malloc chunk** (`gr6`) (4.1) | 4 to 9% less memory for built strings, 18% more capacity for the same memory; time within noise | one line, a glibc constant | yes |
| 9 | **A word-at-a-time hash for `Str`** (3.4) | 2x FNV-1a on identifiers, 6 to 11x on lines | a new function; the best form needs a 128-bit multiply Cove cannot parse today | yes (addition) |
| 10 | **`find`: compare the last byte before `memcmp`** (3.5) | 1.2 to 1.3x on short haystacks with a common first byte; SSE2 pair search 2 to 4x on long ones | one line; the SSE2 form is 30 lines and x86 only | yes |

### The heap default against an arena (section 8)

Five whole jobs, each as default heap strings, as the same code on an arena, and as heap strings with the usual fixes
(views, `clear()` and reuse, `reserve`); branch std, clang / gcc, ratios to the heap default:

| Job | Strings past 22 bytes | Allocator calls per 1000 strings | Arena | Tuned heap |
| --- | --- | --- | --- | --- |
| tokens (identifiers) | 0.85% | 8.5 | 0.97 / 0.98 | 0.75 / 0.75 |
| fields (paths split and joined) | 54% | 855 | 0.81 / 0.84 | 0.72 / 0.70 |
| format (log lines from pieces) | 100% | 2,202 | 0.47 / 0.46 | 0.32 / 0.30 |
| map with owned keys (identifiers; paths) | 2%; 99% | 22; 988, once per key | 1.02 / 1.01; 1.00 / 1.00 | 1.02 / 0.98; 0.96 / 0.98 |
| a million lines kept, then dropped | 91% | 1,346 | 0.76 / 0.76, peak RSS 0.88 | 0.93 / 0.87, peak RSS 0.81 |

The default is free while strings fit inline and for keys allocated once; it costs 1.2 to 2.1 times, silently, where
short-lived strings past 22 bytes are made fresh per item. The tuned heap form is at least as fast as the arena in
every job except the last, where each string must own a block. A context default (prototype `ctx`, hidden state, reference only) gives the arena's times to unchanged code:
format 0.47, fields 0.83 to 0.85.

### Recommendations

**Within the decisions as they stand**

1. Take `ap7` (`R/proto/ap7.cove`): `append`, `append_growing` and `append_byte`. It is the only change here that
   makes the reference compiler 1.25 to 1.8 times faster on the module's hot paths with no row slower at `-O2` with
   either compiler. It needs the file's line budget raised from 140 to about 175. If calls of `append` that are not
   inlined matter more than gcc's once1-21 row, take `ap6` instead.
2. Take `gr6`'s one-line rounding with it.
3. Say in `docs/std/string.md` that a string built from pieces is best built in a scratch `String` and copied with
   `reserve` and one `append`, and that many immutable strings belong in one buffer as `Str` views; both are measured
   here and need no code.
4. Add the last-byte test to `Str::find`.
5. When a hash or a `String`-to-`String` comparison is first needed: keep inline bytes zero and compare by words
   (`zp6`), and hash a word at a time.

**For the user to decide**

6. **24 bytes** (`l24c`): worth it if programs hold many `String`s and rarely give them an allocator; not if arena
   strings are the common case, where it is 1.45 to 3.6 times slower. It reverses three recorded decisions.
7. **Growth by 1.5**: 13 to 14% less memory for built strings at 1.6 times the allocator calls; the page says
   "twice".
8. **The line budget** for `ap7`, and whether `append_growing` may be public.
9. **Interning and string tables** as std modules (ROADMAP material, not a `String` change).

### Negative results

- **No terminator** (`nt6`): 0 to 9%, not the 1.5x it first seemed (5.3).
- **Direct `malloc` for the null allocator** (`dm6`): 3 to 10% at `-O2`, but 18 to 23% slower on two rows and faster
  on two others under clang LTO (6.3). LTO itself does not remove the indirect calls.
- **The length in its own word** (`l15`): slower on almost every row (5.2).
- **16-byte `String`** (`p16`): half the size, 1.3 to 3.7 times slower past 14 bytes, traversal no faster (5.2).
- **23 inline bytes**: impossible with a zero-initialized empty `String` (2).
- **Two `memcpy` paths** (`ap2`, `ap4`), **heap path out of line** (`ap5`), **no hints** (`ap3`): each loses with one
  compiler (3.1).
- **Inline copies of short pieces** (`fat`): 17% slower with clang; gcc needs `[[inline]]` at every call to gain 8%
  (6.1).
- **`memmem`** for `find`: 4 to 8 times slower on short haystacks (3.5).
- **`Error` instead of `bool`** costs nothing (6.2); **`[[inline]]`** adds nothing to an `append` the hint already
  inlines (6.1); **fortified `memcpy`** is not behind any difference (3.1).
- **Smaller structs do not sort faster**: `qsort` of a million strings is the same at 24 and 32 bytes (5.1).

### Not measured

- **Why** a value reloaded after `memcpy` costs 1.4 to 1.5x: `perf` has no build for this WSL2 kernel, so there are no
  hardware counters; the explanation in 3.1 (a late store address holding back later loads) is inferred from the
  disassembly and from the fix working with both compilers. It may be specific to this CPU (Zen 4).
- `ap7` with LTO, and with the final matrix's full row set (it ran the 11 rows of `R/results/confirm.json`).
- 32-bit and big-endian targets beyond struct sizes; allocators other than glibc's and std's arena; CPUs other than
  this one; threads.
- `l24c` as a finished design: big-endian field order, the 32-bit capacity limit, and its documentation.
- The allocator as a parameter of growing methods (only `l24n`, which ignores allocators).
- The capacity in a block header for a string that keeps the allocator word; `p16` and `l15` with `ap6`'s store order.
- A real Cove program: every row, and each job of section 8, is a loop around `String` work with nothing else in it.
- gcc's false `-Wstringop-overflow` in a project build (`cove build --release` in a project), which the branch
  documents; the benchmark programs raise none with `cur`, `ap6` or `ap7`.
- The first matrix ran while seven short fuzz runs of mine shared CPU 7 for a few seconds each; medians of 9 absorb
  it, and every figure quoted for a recommendation comes from the final matrix or later runs, which had CPU 7 to
  themselves apart from other agents' load.

## 1. Method

- **Baseline.** `feature/string-update` at `ff2d236` (`git archive` of `lib/std` into `R/homes/cur/`), called **cur**.
  The start point `4b0e233` (30 bytes inline, no allocator, `bool` results) is **start**, copied from the earlier
  layout study.
- **Prototypes are Cove.** Each `String` variant is a copy of the branch's `lib/std` with `string.cove` changed
  (`R/homes/<variant>/lib/std/`, the changed file also as `R/proto/<variant>.cove`), used through `COVE_HOME`, so every
  number is of the C that Cove emits: `static inline` copies in the module header, `reserve` and `vec::grow` out of
  line in their own `.c` files, the allocator behind its function table. `R/mkvariant.py` applies the exact
  replacements in `R/proto/<variant>.patch.py`; `R/mkfull.py` replaces `String`'s struct and impl from
  `R/proto/<variant>.struct` and `.impl`.
- **C benchmarks** are used only for what is not a `String` change: hashing, equality and ordering by words, search,
  and ways to hold many immutable strings (`R/cbench/`). Their `String` mirrors the branch's layout and its inline
  methods (`R/cbench/common.h`).
- **Compiler.** A copy of the worktree's `build/release/cove` (`R/bin/cove`; `src/` is unchanged on the branch).
  gcc 13.3.0 and clang 18.1.3 at `-O2`, and with `-flto` for the two matrices. glibc 2.39.
- **Timing.** `R/run.py`: every row's variants are run in turn, round after round (interleaved), pinned to CPU 7
  with `taskset`, bounded with `timeout` and `prlimit`; the figure is the median user time (`wait4`) or the median of
  a time the program prints (`timespec_get` around a phase). 9 rounds for the first matrix, 7 for the final one and
  the C benchmarks, 5 for the probes that only chose between drafts (marked as probes). The machine is WSL2 on a
  Ryzen 9 7900; other agents were working on it, and the load average was between 1.7 and 4.8 throughout
  (`R/results/*.load`). Spread, (max - min) / median, was typically 5 to 15% per cell; medians of variants whose hot
  code is identical (for example `ap3b`, `gr`, `gr15` and `dm` on rows that never grow) agree within 1 to 2%, which
  is the resolution of the medians. Differences under 5% are not claimed.
- **Correctness.** Every `String` variant runs the earlier study's fuzz program (`R/bench/fuzz_head.cove`: 2.4
  million random operations against a model buffer, on the heap, on an arena and with an explicit `mem::heap`) under
  ASan and UBSan with clang 18 and at `-O2` with gcc (`R/fuzz.sh`). All variants reported below print
  `mismatches 0` in both, except `nt6` and `l24n`, whose contract differs (see their sections).
- **Memory.** `mallinfo2()` (`uordblks + hblkhd`, so chunk overhead and mmap blocks count), `getrusage` peak RSS,
  and `malloc_usable_size`.
- **Data.** The earlier study's files: `words.txt` (73,865 identifiers, 3,647 distinct, mean 5.5 bytes, 99.7% at
  most 22 bytes), `lines.txt` (6,917 source lines of 20 to 80 bytes, mean 43.6, 8.7% at most 22 bytes) and
  `paths.txt` (10,071 paths of 20 to 80 bytes, mean 46.1). Synthetic rows use the earlier programs unchanged.

### The rows

| Row | Program | What it does |
| --- | --- | --- |
| once1-21 | `g o` | append of 1 to 21 bytes, `append_byte`, `as_str().equals`, free; 30 M times |
| bytes1-21 | `g b` | a fresh `String` filled with `append_byte`, 1 to 21 bytes; 6 M strings |
| three1-7, three1-12 | `sb p`, `b p` | three appends of 1 to 7 (1 to 12) bytes into a fresh `String`, free; 20 M times |
| reuse1-11 | `x r` | `clear`, then two appends of 1 to 11 bytes into one `String`; 20 M times |
| longbuild | `sb b` | 400,000 appends of 1 to 7 bytes into one growing `String`, 200 rounds |
| heapbytes | `x h` | a million `append_byte` into one `String`, 100 rounds |
| escaped | `x e` | two appends through a `[[gnu::noinline]]` function taking `String *`; 20 M times |
| uniform1-30 | `w u` | one append of 1 to 30 bytes into a fresh `String`, free; 20 M times |
| idents, lines20-80, paths20-80 | `w x` | the same with each line of the data file |
| qualified | `w xq` | three identifiers joined with `::` (five appends), free; 10 M times |
| vec1M-* | `c` | a million `String`s in an array: fill, 50 traversals through `as_str()`, `qsort` by bytes, free |
| arena1-30, arena3x1-12 | `a` | `String::make(&arena)`: one append of 1 to 30 bytes, or three of 1 to 12 |
| mem1, mem8, memr | `m` | a million `String`s of a file's lines: one append; 8-byte pieces; `reserve(len)` then one append |

`R/rows.sh` and `R/matrix.sh` run them; `R/quick.sh` runs the short ones for probes.

## 2. The prototypes

Code lines are non-blank, non-comment lines of `string.cove`; the branch has 140 (its plan's budget).

| Variant | What changes against the branch | Code lines | Fuzz | Fits the decisions? |
| --- | --- | --- | --- | --- |
| `start` | the start point `4b0e233`: 30 inline, no allocator, `bool` | 138 | (earlier study) | reference only |
| `cur` | the branch, `ff2d236` | 140 | pass | yes |
| `ab2` | `append_byte` written on each layout's own fields, one test of the heap bit | 158 | pass | yes |
| `ap2`, `ap4` | `append` as two paths, one per layout, each with its own `memcpy`; growth out of line | 174 | pass | yes (not recommended) |
| `ap5` | only the inline layout's path inline; a string on the heap calls out of line | 172 | pass | yes (not recommended) |
| `ap3`, `ap3b` | `append` with one `memcpy`: the heap bit read once into a local, growth as a call of a new `append_growing`; `ap3b` hints every use of the local | 174 | pass | yes |
| **`ap6`** | `ap3b` with the terminator and the length stored before `memcpy` | 174 | pass | yes |
| `gr6` | `ap6`, growth target rounded to fill a glibc chunk (`((want + 8) \| 15) - 8`) | 175 | pass | yes |
| `gr15_6` | `gr6` growing by 1.5 times instead of 2 | 175 | pass | yes (the page says "twice") |
| `dm6` | `ap6`, `malloc`, `realloc` and `free` called directly when the allocator is null | 191 | pass | yes |
| `zp6` | `ap6`, unused inline bytes kept zero (`set_len` clears them), with `String::equals` by words | 181 | pass, plus `R/bench/fuzz_zp.cove` | yes (new method, new invariant) |
| `fat` | `ap3b` with copies of up to 16 bytes done inline by overlapping loads and stores | 194 | pass | yes (not recommended) |
| `nt6` | `ap6` without the terminator: `data()` is not terminated, `c_str()` writes one | 174 | pass without the terminator check | **no**: "always null-terminated" |
| `l24c` | 24 bytes, 22 inline, no allocator word: an allocator, when given, takes 8 of the inline bytes (14 left) and a word before the heap block; the heap flag is in the tag byte, the top byte of `_cap` | 235 | pass | **no**: size, word 0, 22 inline with an allocator |
| `l24`, `l24b` | earlier drafts of `l24c` with the inline allocator in the first word | 230 | pass | no |
| `l24n` | `l24c` with no allocator at all: the speed of a `String` whose allocator is a parameter | 227 | pass (allocators ignored) | no |
| `l15` | 32 bytes, the length in a word of its own in both layouts, 15 inline | 154 | pass | **no**: 22 inline |
| `p16` | 16 bytes, 14 inline, the capacity (and any allocator) in words before the heap block | 229 | pass | **no** |
| `startbool` | `ap3b` returning `bool` | n/a | n/a | measurement only |

Not prototyped because it cannot meet a decision: **23 bytes inline in three words** (the folly technique, where the
last byte holds the *remaining* capacity and so doubles as the terminator of a full string). A zero-initialized
`String` must be empty, so a zero last byte must mean length 0; the technique needs it to mean length 23. The
allocator word's spare bits (1 and 2) could carry a "full" flag, at the price of a second test on every length.

## 3. Hot operations on the current layout

### 3.1 `append`: read the heap bit once, grow out of line, store before copying (`ap6`, `ap7`)

The branch's `append` is `len()`, `capacity()`, `data()` and `set_len()`, each testing bit 0 of `_alloc`. The bytes
that `memcpy` and the terminator store write are `char`, which may alias `_alloc`, so both compilers load and test the
word again after each of those stores (clang's code for three appends tests `(%rsp)` twice after every `memcpy`), and
the growth path is an inline call of `reserve` in the middle of the function.

Three changes, measured one after the other:

1. **`ap3b`**: the bit is read once into a local `bool`, every use of it is hinted (`__builtin_expect(heap, 0)`; without
   the hints, `ap3`, clang's reuse1-11 was 1.4 times slower in a probe, for a reason I did not find: its code has no
   conditional move), and growth is a tail call
   of a new out-of-line `append_growing(text)`, which reserves and copies.
2. **Stores before the copy.** In the heap path of `ap3b` clang spilled `_ptr` across the call of `memcpy` and reloaded
   it to store the terminator; gcc did the same with `text.len` in the two-path draft. A store whose address comes from
   such a reload delays the loads of the next `append`. Storing the terminator before `memcpy` removes it: longbuild is
   1.5 times faster with both compilers. `ap7` stores the terminator first and the length after the copy; `ap6` stores
   both first, so that nothing at all is live across `memcpy` (it becomes a tail call in a function that is not
   inlined).
3. `append_byte` on its own fields (3.2).

```cove
    inline Error append(Str text) {
        bool heap = (self._alloc & 1) != 0;
        size_t len = __builtin_expect(heap, 0) ? self._len : self._tag;
        size_t room = (__builtin_expect(heap, 0) ? self._cap : INLINE_CAPACITY) - len;

        if (text.len > room) {
            return self.append_growing(text);
        }

        char *p = __builtin_expect(heap, 0) ? self._ptr : self._small;
        size_t end = len + text.len;

        p[end] = '\0';                            // before memcpy: see above
        memcpy(p + len, text.data, text.len);

        if (__builtin_expect(heap, 0)) {          // ap7; ap6 has this before memcpy too
            self._len = end;
        } else {
            self._tag = (unsigned char)end;
        }

        return (Error){};
    }
```

Median user seconds, 9 interleaved rounds, `-O2` (`R/results/confirm.json`); the ratio to `cur` in parentheses, then
half the spread:

| row | metric | cur | ap3b | ap6 | ap7 |
|---|---|---|---|---|---|
| once1-21-clang-o2 | user | 0.114 ±11% | 0.101 (0.89) ±10% | 0.115 (1.01) ±7% | 0.103 (0.90) ±10% |
| bytes1-21-clang-o2 | user | 0.108 ±11% | 0.089 (0.83) ±10% | 0.089 (0.83) ±3% | 0.090 (0.84) ±9% |
| three1-7-clang-o2 | user | 0.225 ±6% | 0.149 (0.66) ±8% | 0.154 (0.68) ±9% | 0.145 (0.65) ±4% |
| three1-12-clang-o2 | user | 0.363 ±4% | 0.281 (0.77) ±5% | 0.291 (0.80) ±6% | 0.287 (0.79) ±5% |
| reuse1-11-clang-o2 | user | 0.114 ±3% | 0.103 (0.91) ±5% | 0.099 (0.87) ±9% | 0.101 (0.88) ±10% |
| longbuild-clang-o2 | user | 0.329 ±8% | 0.312 (0.95) ±7% | 0.216 (0.66) ±10% | 0.210 (0.64) ±5% |
| heapbytes-clang-o2 | user | 0.331 ±5% | 0.183 (0.55) ±6% | 0.184 (0.56) ±4% | 0.186 (0.56) ±8% |
| escaped-clang-o2 | user | 0.190 ±6% | 0.184 (0.97) ±6% | 0.131 (0.69) ±7% | 0.181 (0.95) ±7% |
| idents-clang-o2 | user | 0.153 ±5% | 0.113 (0.73) ±8% | 0.111 (0.73) ±9% | 0.111 (0.73) ±6% |
| qualified-clang-o2 | user | 0.332 ±5% | 0.258 (0.78) ±5% | 0.263 (0.79) ±5% | 0.261 (0.79) ±6% |
| lines20-80-clang-o2 | user | 0.406 ±6% | 0.428 (1.05) ±5% | 0.427 (1.05) ±3% | 0.429 (1.06) ±4% |
| once1-21-gcc-o2 | user | 0.096 ±8% | 0.102 (1.06) ±5% | 0.115 (1.20) ±8% | 0.099 (1.04) ±10% |
| bytes1-21-gcc-o2 | user | 0.106 ±10% | 0.080 (0.76) ±18% | 0.082 (0.77) ±4% | 0.082 (0.77) ±14% |
| three1-7-gcc-o2 | user | 0.149 ±11% | 0.145 (0.97) ±4% | 0.158 (1.06) ±3% | 0.147 (0.99) ±7% |
| three1-12-gcc-o2 | user | 0.298 ±8% | 0.295 (0.99) ±7% | 0.306 (1.03) ±6% | 0.294 (0.99) ±4% |
| reuse1-11-gcc-o2 | user | 0.106 ±8% | 0.101 (0.96) ±10% | 0.102 (0.96) ±6% | 0.103 (0.98) ±4% |
| longbuild-gcc-o2 | user | 0.325 ±8% | 0.335 (1.03) ±6% | 0.211 (0.65) ±7% | 0.211 (0.65) ±8% |
| heapbytes-gcc-o2 | user | 0.327 ±6% | 0.189 (0.58) ±5% | 0.186 (0.57) ±9% | 0.186 (0.57) ±9% |
| escaped-gcc-o2 | user | 0.187 ±4% | 0.184 (0.98) ±7% | 0.132 (0.71) ±8% | 0.162 (0.87) ±6% |
| idents-gcc-o2 | user | 0.120 ±8% | 0.113 (0.94) ±7% | 0.115 (0.96) ±7% | 0.111 (0.92) ±9% |
| qualified-gcc-o2 | user | 0.267 ±6% | 0.279 (1.04) ±6% | 0.273 (1.02) ±5% | 0.268 (1.00) ±6% |
| lines20-80-gcc-o2 | user | 0.444 ±6% | 0.447 (1.01) ±5% | 0.446 (1.00) ±7% | 0.447 (1.01) ±5% |

With LTO (`ap6` only; `ap7` was not run with LTO), from the final matrix, 7 rounds:

| row (user) | clang-o2: cur s, ap6 ratio | clang-lto: cur s, ap6 ratio | gcc-o2: cur s, ap6 ratio | gcc-lto: cur s, ap6 ratio |
|---|---|---|---|---|
| once1-21 | 0.111, **1.01** | 0.103, **1.10** | 0.094, **1.20** | 0.100, **1.11** |
| bytes1-21 | 0.108, **0.82** | 0.100, **0.88** | 0.105, **0.77** | 0.135, **0.73** |
| three1-7 | 0.222, **0.69** | 0.168, **0.87** | 0.147, **1.06** | 0.139, **0.97** |
| three1-12 | 0.360, **0.80** | 0.270, **0.99** | 0.294, **1.01** | 0.267, **0.94** |
| reuse1-11 | 0.113, **0.86** | 0.100, **1.02** | 0.104, **0.96** | 0.103, **0.97** |
| longbuild | 0.336, **0.64** | 0.336, **0.67** | 0.318, **0.67** | 0.332, **0.65** |
| heapbytes | 0.328, **0.55** | 0.328, **0.56** | 0.327, **0.57** | 0.327, **0.57** |
| escaped | 0.187, **0.70** | 0.198, **0.65** | 0.185, **0.72** | 0.186, **0.73** |
| uniform1-30 | 0.184, **0.85** | 0.174, **0.97** | 0.172, **0.98** | 0.169, **0.90** |
| idents | 0.152, **0.73** | 0.149, **0.97** | 0.119, **0.97** | 0.114, **1.02** |
| qualified | 0.334, **0.77** | 0.308, **1.09** | 0.265, **1.02** | 0.259, **0.98** |
| lines20-80 | 0.403, **1.04** | 0.345, **0.96** | 0.446, **1.01** | 0.426, **0.91** |
| paths20-80 | 0.472, **0.96** | 0.389, **0.95** | 0.479, **1.01** | 0.455, **0.92** |
| vec1M-uniform | 0.278, **1.01** | 0.302, **0.97** | 0.270, **1.07** | 0.302, **0.95** |
| vec1M-idents | 0.204, **0.97** | 0.217, **0.96** | 0.199, **0.99** | 0.206, **1.01** |
| arena1-30 | 0.132, **0.93** | 0.113, **1.04** | 0.150, **0.81** | 0.128, **0.91** |
| arena3x1-12 | 0.274, **0.91** | 0.266, **0.92** | 0.266, **0.94** | 0.242, **0.96** |

- **Gain.** clang `-O2`: 1.25 to 1.55 times faster on every row of short appends (three1-7, three1-12, idents,
  qualified), 1.5 times on longbuild, 1.8 times on heapbytes. gcc `-O2`: 1.5 times on longbuild, 1.75 on heapbytes, 1.3
  on bytes1-21, and no change on the short-append rows, where gcc's code for the branch was already good.
- **`ap6` or `ap7`.** `ap6` adds 1.4 times on `escaped` (an `append` that is called, not inlined) with both compilers, and
  costs gcc 20% on once1-21 and 6% on three1-7. `ap7` has no row slower than the branch beyond the noise with either
  compiler at `-O2`, and keeps 1.15 times on `escaped` with gcc only. `ap7` is the safer one.
- **LTO narrows clang's gain on short rows** (three1-7 from 0.69 to 0.87), because clang with LTO already does better
  on the branch (0.222 s to 0.168 s); longbuild, heapbytes, bytes and escaped keep theirs. Single-append rows under
  clang LTO move by up to 30% between variants whose hot path is the same (idents: `ap6` 0.97, `dm6` 0.70), which is
  inlining across the program, not the design; I did not chase it.
- **Cost.** 174 code lines against 140 (the plan's budget for the file was 140); one more exported function,
  `append_growing`, which must be public because an `inline` body may not call a `static` one (spec 7.5); `append` no
  longer reads as four method calls. Self-append after `reserve` still works (`R/bench/selfappend_head.cove`, ASan:
  0 mismatches at every length to 200), since the terminator's new place is never inside the source.
- **Fits the decisions:** yes. The plan's own choice "growth is a call of `reserve`" (a plan choice, not the user's)
  becomes "growth is a call of `append_growing`".

Drafts that lost, all fuzzed clean:

| Draft | Result |
| --- | --- |
| `ap2`, `ap4`: two paths, one `memcpy` per layout | clang as fast as `ap3b`; gcc 1.2 to 1.7 times **slower** than the branch on three1-7, reuse and qualified (probes, `R/results/ap2-*.txt`, `ap4probe-*.txt`). `ap2` also raised gcc's false `-Wstringop-overflow` in 17 places in the benchmark programs; `ap3b`, `ap6` and `ap7` raise none there |
| `ap5`: only the inline layout's path inline | longbuild 1.55 times slower with gcc (0.510 s against 0.327 s, probe): the heap path must stay inline |
| `ap3`: the local `bool` without hints | clang: reuse1-11 0.145 s against the branch's 0.115 s and `ap3b`'s 0.100 s (probe, `R/results/ap3bprobe-clang-o2.txt`); cause not found |
| `fat`: copies of up to 16 bytes inline, by overlapping loads and stores | see 6.1: 17% slower with clang, not inlined by gcc unless forced |

Not the cause: Ubuntu's gcc builds with `_FORTIFY_SOURCE` and calls `__memcpy_chk` in `ap2`; without it
(`-U_FORTIFY_SOURCE`) every time was the same within 3% (`R/results/fortify-probe.txt`).

### 3.2 `append_byte` (`ab2`), and why gcc's loop was 1.4 times slower

`append_byte(c)` is `append((Str){ &c, 1 })`. gcc's loop for it (disassembly of `g_head__bytes`, in
`R/out/g-cur-gcc-o2`) keeps the `String` in memory and, per byte, loads `_tag` back from the stack right after storing
it and tests bit 0 of `_alloc` from memory three times, once after each `char` store. The start point tested `_tag`
itself, in a register. Written on each layout's fields with one test of the bit, 18 more code lines:

| Row, `-O2`, seconds | clang `cur` | clang `ab2` | gcc `start` | gcc `cur` | gcc `ab2` |
| --- | --- | --- | --- | --- | --- |
| bytes1-21 | 0.106 | 0.091 (1.17x) | 0.070 | 0.105 | 0.083 (1.27x) |
| heapbytes | 0.325 | 0.181 (1.80x) | 0.325 | 0.326 | 0.180 (1.81x) |

(`R/results/errbool.json`, 9 rounds; the gcc `start` column is from the final matrix.) gcc is back within 1.15 to 1.2
times of the start point on bytes1-21 and both compilers are 1.8 times faster on a long string. Rows without
`append_byte` are unchanged within 2%; once1-21, which calls it once per string, is 7% faster with clang and 7% slower
with gcc (`R/results/tables/errbool.md`). **Fits the decisions:** yes.

### 3.3 Equality, ordering and hashing by words, with inline bytes kept zero (`zp6`)

If every unused inline byte is zero, two inline strings are equal exactly when their three words are, their order is
the order of their words read big-endian (the length byte comes last and breaks no tie wrongly, embedded zeros
included), and a hash can take the three words without a loop. `zp6` keeps the invariant: `set_len` clears the inline
bytes from the new length on (`clear` becomes three stores), and nothing else can break it. A dedicated test builds a
string by random operations, including bytes written past the length through `data()` and cut off again, and compares
it with a fresh copy: 598,000 steps, 0 mismatches, and 358,722 with the `memset` removed.

Cost of the invariant, final matrix: `zp6` against `ap6` is 0.94 to 1.08 over all rows and the four configurations,
with no row slower in more than one of them (`R/results/tables/zp6-vs-ap6.md`; reuse1-11, the row that calls `clear`,
is 1.01 to 1.04), so nothing measurable; 7 more code lines for the invariant and `equals`.

Gain, C benchmark `R/cbench/eq.c` on a million `String`s (7 rounds, clang / gcc):

| | through `as_str()` | by words | |
| --- | --- | --- | --- |
| equal pairs, identifiers | 2.20 / 2.13 ns | 1.31 / 1.26 ns | 1.7x |
| unequal pairs, identifiers | 1.64 / 1.44 ns | 1.35 / 1.31 ns | 1.1 to 1.2x |
| `qsort` of 1 M identifiers | 0.171 / 0.170 s | 0.113 / 0.114 s | 1.5x |
| equal pairs, source lines (91% on the heap) | 9.85 / 9.67 ns | 10.59 / 10.32 ns | 0.93x |
| `qsort` of 1 M source lines | 0.305 / 0.306 s | 0.300 / 0.309 s | none |
| hash, identifiers (`R/cbench/hash.c`) | 3.22 / 3.40 ns | 1.10 / 0.94 ns | 3x |

The order by words was checked against `memcmp`'s on a million pairs and by sorting with both: 0 mismatches.
**Fits the decisions:** yes, but it adds an invariant every future method must keep and new methods (`equals`,
`compare`, later `hash` on `String`), which the plan's non-goals leave "until a user asks".

### 3.4 Hashing a `Str`

There is no hash in std yet; whatever `std` containers come next will need one. `R/cbench/hash.c`, nanoseconds per
key over a million keys, clang / gcc, 7 rounds:

| | identifiers (5.5 bytes) | source lines (44) | paths (46) |
| --- | --- | --- | --- |
| FNV-1a, a byte at a time | 6.78 / 5.56 | 24.6 / 24.5 | 33.6 / 29.4 |
| `fx`: a word at a time, rotate-xor-multiply, 64-bit only | 3.22 / 2.96 | 4.19 / 3.79 | 5.70 / 5.04 |
| `fold`: a word pair at a time, 64x64 to 128-bit multiply folded | 3.16 / 3.12 | 2.46 / 3.34 | 2.92 / 3.84 |

All three give distinct 64-bit values for every distinct key of the three files and the same bucket occupancy.
A word at a time is 2 times faster than FNV-1a on identifiers and 6 to 11 times on lines. **Cove cannot write `fold`
today**: `(__uint128_t)a * b` is a parse error (the frontend does not model `__int128`,
`R/bench/h128_fails.cove.txt`); `fx` compiles as it is (`R/bench/h64_head.cove`).

### 3.5 `Str::find`

`R/cbench/find.c`: the module's `find` (`memchr` for the first byte, then `memcmp`), the same with the needle's last
byte compared before `memcmp` is called (`last`, one more line), glibc's `memmem`, and an SSE2 loop that compares the
first and last byte at 16 starts at once (`pair`, 30 lines, x86 only). clang, 7 rounds; gcc is within 10%:

| Needle | per line of 44 bytes, ns: std / last / memmem / pair | whole file (300 KB), ns per byte: std / last / memmem / pair |
| --- | --- | --- |
| `e` (in 95% of lines) | 4.25 / 4.31 / 3.33 / 3.10 | 0.315 / 0.345 / 0.335 / 0.316 |
| `::` (30%) | 4.15 / 4.18 / 18.8 / 5.15 | 0.092 / 0.083 / 0.440 / 0.063 |
| `return` (10%) | 10.2 / 7.90 / 24.8 / 6.01 | 0.212 / 0.182 / 0.139 / 0.058 |
| `const char *` (0.4%) | 7.67 / 5.86 / 34.7 / 5.70 | 0.135 / 0.118 / 0.063 / 0.051 |
| `zzzqqq` (absent) | 3.44 / 3.28 / 24.7 / 5.15 | 0.013 / 0.012 / 0.086 / 0.047 |
| `std::string_view name` (0.1%) | 8.18 / 6.42 / 50.4 / 5.60 | 0.200 / 0.175 / 0.038 / 0.056 |

- `last` is 1.2 to 1.3 times faster on short haystacks when the first byte is common, and never slower beyond 10%:
  one line, fits the decisions.
- `memmem` is 4 to 8 times slower on short haystacks (its setup) and only wins on a long haystack with a long needle.
- `pair` is 2 to 4 times faster than the module on a long haystack whose needle starts with a common byte, and up to
  4 times slower when the first byte is absent, where `memchr` alone is unbeatable. It needs intrinsics and a second
  path for other targets, which the zero-cost rule does not forbid but the code budget would notice.

### 3.6 Comparing with a literal costs nothing already

`s.equals("return")` and `s.starts_with("std::")` compile to a length test and two immediate compares with both
compilers, with no call of `memcmp` (`R/bench/lit_head.cove`, disassembly of `lit_head__is_return`): the literal's
length reaches the inline body as a constant (spec 7.7). Nothing to change.

## 4. Growth and memory of built strings

### 4.1 Capacities that fill the allocator's chunk (`gr6`)

A glibc chunk holds 8 bytes more than a multiple of 16. The branch asks for capacity + 1 bytes where the capacity is
44, 88, 176 and so on: 45 bytes get a chunk that holds 56, 89 bytes one that holds 104. `gr6` rounds the capacity that
`append` grows to up to 7 past a multiple of 16 (`((want + 8) | 15) - 8`), so the block with its terminator fills its
chunk; `reserve` stays exact. A million strings built from a file's lines (`m`, `mallinfo2`, megabytes including the
32 MB array):

| row | metric | start | cur | ap6 | gr6 | gr15_6 | l24c |
|---|---|---|---|---|---|---|---|
| mem1-words | used_mb | 32.0 (0.99) | 32.2 | 32.2 (1.00) | 32.2 (1.00) | 32.1 (1.00) | 24.2 (0.75) |
| mem1-words | heapcap_mb | 0.000 (0.00) | 0.130 | 0.130 (1.00) | 0.170 (1.31) | 0.120 (0.92) | 0.130 (1.00) |
| mem1-lines | used_mb | 91.0 (0.95) | 95.8 | 95.8 (1.00) | 95.8 (1.00) | 89.6 (0.94) | 87.8 (0.92) |
| mem1-lines | heapcap_mb | 45.2 (0.96) | 47.1 | 47.1 (1.00) | 55.5 (1.18) | 49.4 (1.05) | 47.1 (1.00) |
| mem8-lines | used_mb | 102.3 (0.92) | 111.2 | 111.2 (1.00) | 106.8 (0.96) | 96.4 (0.87) | 103.2 (0.93) |
| mem8-lines | heapcap_mb | 55.1 (0.93) | 59.2 | 59.2 (1.00) | 66.6 (1.13) | 56.2 (0.95) | 59.2 (1.00) |
| memr-lines | used_mb | 80.4 (0.90) | 89.2 | 89.2 (1.00) | 89.2 (1.00) | 89.2 (1.00) | 81.2 (0.91) |
| memr-lines | heapcap_mb | 36.7 (0.88) | 41.7 | 41.7 (1.00) | 41.7 (1.00) | 41.7 (1.00) | 41.7 (1.00) |
| mem1-paths | used_mb | 101.2 (1.01) | 99.8 | 99.8 (1.00) | 99.8 (1.00) | 94.8 (0.95) | 91.8 (0.92) |
| mem1-paths | heapcap_mb | 52.6 (1.05) | 50.0 | 50.0 (1.00) | 58.9 (1.18) | 53.9 (1.08) | 50.0 (1.00) |
| mem8-paths | used_mb | 109.9 (0.91) | 120.5 | 120.5 (1.00) | 110.2 (0.91) | 103.4 (0.86) | 112.5 (0.93) |
| mem8-paths | heapcap_mb | 60.2 (0.90) | 66.6 | 66.6 (1.00) | 69.3 (1.04) | 62.5 (0.94) | 66.6 (1.00) |

- One append per string (mem1): the same memory, 18% more capacity (55.5 MB against 47.1 MB): the slack malloc already
  gave becomes usable.
- Built from 8-byte pieces (mem8): 4% less memory for lines and 9% less for paths, because a string of 45 to 55 bytes
  no longer grows a second time.
- Time: `gr6` against `ap6` is 0.96 to 1.06 on every row in every configuration (`R/results/tables/gr6-vs-ap6.md`).
- Cost: one line. The constant is glibc's and 64-bit; with another allocator it is merely a different rounding
  (an arena rounds to 8 anyway). The `Allocator` interface has no way to ask for a block's usable size, which would be
  the general form. **Fits the decisions:** yes; the page's "the larger of the needed length and twice the capacity"
  gains "rounded up".

### 4.2 Growth factor 1.5 (`gr15_6`)

Same table: 13 to 14% less memory than the branch for strings built from pieces, 5 to 6% for one append (the first
block is 33 bytes rather than 44). Time is 0.95 to 1.08 of `ap6` on every row (`R/results/tables/gr15-vs-ap6.md`).
Counting through an allocator that counts (`R/bench/gro_head.cove`, strings grown by 8-byte appends to 311 final
lengths from 32 bytes to 16 MiB, `R/results/gro.txt`):

| | resize calls | held / used at the end | bytes copied by moves / final bytes, quiet heap | the same with a block allocated every 64 appends |
| --- | --- | --- | --- | --- |
| `cur`, 2x exact | 3,541 | 1.52 | 0.03 below 128 KiB | 0.25 |
| `gr6`, 2x rounded | 3,357 | 1.36 to 1.44 | 0.03 | 0.15 |
| `gr15_6`, 1.5x rounded | 5,501 | 1.21 to 1.26 | 0.01 | 0.34 |

A factor of 1.5 holds a fifth less at the end and calls the allocator 1.55 to 1.65 times as often; `realloc` extended the block
in place nearly always on a quiet heap (3% of the final bytes were ever copied) and moved it more with other
allocations in between. **Fits the decisions:** the growth factor is the page's wording ("twice"), not one of the
user's listed decisions; marked as a documentation change.

### 4.3 Build in a scratch string, then copy exactly

`R/bench/m2_head.cove`, a million strings of source lines built from 8-byte pieces, `ap6`, clang / gcc:

| | fill, seconds | memory |
| --- | --- | --- |
| built in place (mode 8) | 0.073 / 0.076 | 111.2 MB |
| built in one reused scratch `String`, then `reserve(len)` and one `append` (mode b) | 0.063 / 0.064 | 89.2 MB |
| `reserve(len)` first when the length is known (mode r) | 0.041 / 0.042 | 89.2 MB |

20% less memory and 1.15 to 1.2 times faster than building each string in place, with today's API. A
`String::from(Str)`-style constructor would only shorten it. All variants: `R/results/tables/builder.md`.

### 4.4 Arena-backed strings (already in the branch)

For strings that leave the inline bytes, an arena is the fastest allocator measured: with `ap6` and clang, one append
of 1 to 30 bytes costs 0.123 s on an arena (arena1-30) against 0.157 s on the heap (uniform1-30), and three appends of
1 to 12 bytes 0.251 s against 0.289 s; for the branch, 0.132 against 0.184 and 0.274 against 0.360.

## 5. Layout

### 5.1 Three words, 22 inline, the allocator only where one is used (`l24c`) — needs decisions changed

24 bytes: `_ptr`, `_len`, `_cap`, or 23 inline bytes and a tag byte. The tag is the last byte, so on a little-endian
target it is the top byte of `_cap`: bit 7 says heap, bit 6 says the string has its own allocator, the low five bits
are the inline length. A zero-initialized `String` is still empty and allocates from `mem::heap`, and the inline
capacity for it is still 22. `String::make(alloc)` with a non-null allocator stores the pointer in the last 8 inline
bytes (14 inline bytes left), and on the heap in a word before the block. So a program that never passes an allocator
pays 24 bytes per string and nothing else; one that does pays 8 inline bytes or 8 heap bytes per string.

Against `ap6` (same `append` shape), final matrix, 7 rounds:

| row (user) | clang-o2: ap6 s, l24c ratio | clang-lto: ap6 s, l24c ratio | gcc-o2: ap6 s, l24c ratio | gcc-lto: ap6 s, l24c ratio |
|---|---|---|---|---|
| once1-21 | 0.113, **1.04** | 0.114, **1.05** | 0.113, **1.07** | 0.112, **1.11** |
| bytes1-21 | 0.089, **1.17** | 0.087, **1.16** | 0.080, **1.21** | 0.099, **1.33** |
| three1-7 | 0.152, **0.99** | 0.147, **1.03** | 0.156, **0.98** | 0.136, **1.00** |
| three1-12 | 0.289, **1.05** | 0.266, **1.03** | 0.298, **0.96** | 0.250, **0.97** |
| reuse1-11 | 0.098, **1.19** | 0.102, **1.13** | 0.100, **1.12** | 0.100, **1.17** |
| longbuild | 0.215, **1.01** | 0.227, **0.96** | 0.213, **1.02** | 0.215, **1.02** |
| heapbytes | 0.181, **1.04** | 0.182, **1.02** | 0.186, **0.99** | 0.187, **0.99** |
| escaped | 0.131, **0.94** | 0.128, **1.06** | 0.133, **1.01** | 0.135, **1.00** |
| uniform1-30 | 0.157, **1.11** | 0.168, **0.96** | 0.168, **0.96** | 0.152, **1.03** |
| idents | 0.110, **0.96** | 0.145, **0.75** | 0.115, **0.99** | 0.117, **0.99** |
| qualified | 0.259, **1.02** | 0.337, **0.78** | 0.271, **1.00** | 0.254, **1.04** |
| lines20-80 | 0.420, **1.10** | 0.331, **1.26** | 0.451, **0.94** | 0.390, **1.00** |
| paths20-80 | 0.452, **1.09** | 0.369, **1.23** | 0.482, **0.95** | 0.417, **1.00** |
| vec1M-uniform | 0.279, **0.93** | 0.293, **1.00** | 0.290, **0.89** | 0.287, **0.98** |
| vec1M-idents | 0.198, **0.95** | 0.209, **0.98** | 0.196, **0.95** | 0.208, **0.95** |
| arena1-30 | 0.123, **1.51** | 0.117, **1.43** | 0.121, **2.80** | 0.116, **3.58** |
| arena3x1-12 | 0.251, **1.47** | 0.244, **1.49** | 0.250, **1.87** | 0.233, **2.59** |

| row (traverse) | clang-o2: ap6 s, l24c ratio | clang-lto: ap6 s, l24c ratio | gcc-o2: ap6 s, l24c ratio | gcc-lto: ap6 s, l24c ratio |
|---|---|---|---|---|
| vec1M-uniform | 0.051, **0.79** | 0.058, **0.80** | 0.053, **0.75** | 0.055, **0.81** |
| vec1M-idents | 0.029, **0.81** | 0.031, **0.77** | 0.029, **0.80** | 0.030, **0.79** |
| vec1M-lines | 0.114, **0.96** | 0.134, **0.93** | 0.129, **0.93** | 0.135, **0.96** |

| row (sort) | clang-o2: ap6 s, l24c ratio | clang-lto: ap6 s, l24c ratio | gcc-o2: ap6 s, l24c ratio | gcc-lto: ap6 s, l24c ratio |
|---|---|---|---|---|
| vec1M-uniform | 0.182, **0.96** | 0.186, **0.99** | 0.179, **0.98** | 0.180, **1.00** |
| vec1M-idents | 0.158, **0.97** | 0.160, **0.98** | 0.162, **0.99** | 0.169, **0.97** |
| vec1M-lines | 0.242, **1.02** | 0.257, **1.00** | 0.261, **0.99** | 0.270, **1.00** |

- **Memory:** 25% less for a million identifiers (24.2 MB against 32.2 MB), 7 to 8% less for lines and paths
  (table in 4.1).
- **Speed with the default allocator:** at `-O2`, 0.94 to 1.11 of `ap6` on appends, except `clear`-and-reuse (1.12
  to 1.19 times slower) and `append_byte` on short strings (1.16 to 1.33 times slower): every operation decodes the
  tag byte. Under clang LTO single appends swing both ways (idents 0.75, lines 1.26), as other variants do there.
  Traversing a million strings through `as_str()` is 1.25 to 1.33 times faster (1.04 to 1.08 for lines); sorting them
  is the same, since `qsort` is bound by the compares.
- **Speed with an allocator:** arena strings are 1.45 to 1.5 times slower with clang and 1.9 to 3.6 times with gcc: 14
  inline bytes instead of 22 send more strings to the arena, and each block carries a header.
- **Cost:** 235 code lines against 174 for `ap6`; the layout depends on byte order (a big-endian target needs the
  capacity shifted instead of masked); capacities are limited to 56 bits, and on a 32-bit target to 24 bits (16 MiB)
  unless that target uses another layout.
- **Decisions it changes:** 32 bytes; word 0 as the allocator; 22 inline bytes for strings with an allocator.
- `l24n`, the same without any allocator in the string, is what "the allocator is a parameter of every growing method"
  would cost: at `-O2`, 0.87 to 1.08 of `ap6` on every row that does not use an arena, without `l24c`'s loss on reuse
  (1.03) (`R/results/tables/l24n-vs-ap6.md`; its arena rows run on `malloc` and mean nothing). That design
  was not prototyped as an API; its numbers are `l24n`'s by inference.

In C (`R/cbench/store.c`, exact allocations, read-only), 24-byte strings traverse 1.2 to 1.4 times faster and take
25% less than 32-byte ones for identifiers, which agrees.

### 5.2 Layouts that lost

**`l15`: the length in its own word in both layouts** (32 bytes, 15 inline), so `len()` has no branch. First matrix,
against the branch:

| row (user) | clang-o2: cur s, l15 ratio | clang-lto: cur s, l15 ratio | gcc-o2: cur s, l15 ratio | gcc-lto: cur s, l15 ratio |
|---|---|---|---|---|
| once1-21 | 0.112, **2.52** | 0.103, **2.43** | 0.095, **3.20** | 0.102, **2.62** |
| bytes1-21 | 0.106, **1.22** | 0.100, **0.80** | 0.105, **1.19** | 0.135, **1.15** |
| three1-7 | 0.225, **1.00** | 0.168, **1.14** | 0.151, **1.64** | 0.142, **1.53** |
| three1-12 | 0.359, **1.32** | 0.271, **1.48** | 0.295, **1.68** | 0.261, **1.67** |
| reuse1-11 | 0.113, **1.14** | 0.101, **1.31** | 0.106, **1.57** | 0.101, **1.80** |
| longbuild | 0.329, **0.65** | 0.328, **0.69** | 0.326, **0.67** | 0.335, **0.63** |
| heapbytes | 0.328, **0.56** | 0.326, **0.61** | 0.325, **0.56** | 0.328, **0.56** |
| escaped | 0.190, **1.31** | 0.195, **1.25** | 0.188, **1.41** | 0.185, **1.27** |
| uniform1-30 | 0.190, **1.43** | 0.173, **1.30** | 0.173, **1.62** | 0.167, **1.51** |
| idents | 0.154, **0.73** | 0.150, **0.99** | 0.121, **1.02** | 0.115, **1.07** |
| qualified | 0.330, **1.28** | 0.308, **1.40** | 0.273, **1.57** | 0.259, **1.57** |
| lines20-80 | 0.425, **1.10** | 0.379, **1.06** | 0.452, **1.09** | 0.441, **1.00** |
| paths20-80 | 0.487, **0.96** | 0.424, **0.94** | 0.484, **1.00** | 0.461, **0.94** |
| vec1M-uniform | 0.306, **1.41** | 0.290, **1.36** | 0.284, **1.28** | 0.277, **1.31** |
| vec1M-idents | 0.197, **1.06** | 0.205, **1.03** | 0.212, **1.04** | 0.203, **1.02** |
| arena1-30 | 0.132, **1.32** | 0.118, **1.23** | 0.161, **1.20** | 0.123, **1.24** |
| arena3x1-12 | 0.296, **1.27** | 0.294, **1.09** | 0.278, **1.37** | 0.272, **1.16** |

Slower on almost every row with strings of 16 to 22 bytes, up to 3.2 times (once1-21), and no faster where everything
fits (idents 0.73 with clang is `ap3b`'s gain, which `l15` shares). The branch on the length is not what costs.

**`p16`: two words, 14 inline, capacity before the block.** Half the size (17.3 MB against 32.2 MB for a million
identifiers, 6 to 14% less for lines and paths), and:

| row (user) | clang-o2: cur s, p16 ratio | clang-lto: cur s, p16 ratio | gcc-o2: cur s, p16 ratio | gcc-lto: cur s, p16 ratio |
|---|---|---|---|---|
| once1-21 | 0.112, **3.34** | 0.103, **3.46** | 0.095, **3.66** | 0.102, **3.43** |
| bytes1-21 | 0.106, **1.50** | 0.100, **1.46** | 0.105, **1.39** | 0.135, **1.09** |
| three1-7 | 0.225, **1.30** | 0.168, **1.49** | 0.151, **2.11** | 0.142, **1.87** |
| three1-12 | 0.359, **1.50** | 0.271, **1.84** | 0.295, **1.77** | 0.261, **1.84** |
| reuse1-11 | 0.113, **1.57** | 0.101, **1.31** | 0.106, **2.02** | 0.101, **2.24** |
| longbuild | 0.329, **0.65** | 0.328, **0.65** | 0.326, **0.67** | 0.335, **0.64** |
| heapbytes | 0.328, **0.99** | 0.326, **0.59** | 0.325, **0.99** | 0.328, **0.98** |
| escaped | 0.190, **1.60** | 0.195, **1.41** | 0.188, **1.57** | 0.185, **1.64** |
| uniform1-30 | 0.190, **1.67** | 0.173, **1.88** | 0.173, **1.62** | 0.167, **1.72** |
| idents | 0.154, **0.78** | 0.150, **1.06** | 0.121, **1.06** | 0.115, **1.15** |
| qualified | 0.330, **1.26** | 0.308, **1.46** | 0.273, **1.62** | 0.259, **1.73** |
| lines20-80 | 0.425, **1.24** | 0.379, **1.30** | 0.452, **1.02** | 0.441, **1.09** |
| paths20-80 | 0.487, **1.09** | 0.424, **1.16** | 0.484, **0.94** | 0.461, **1.04** |
| vec1M-uniform | 0.306, **1.27** | 0.290, **1.31** | 0.284, **1.23** | 0.277, **1.25** |
| vec1M-idents | 0.197, **1.05** | 0.205, **1.01** | 0.212, **0.96** | 0.203, **1.04** |
| arena1-30 | 0.132, **1.94** | 0.118, **1.93** | 0.161, **2.52** | 0.123, **2.80** |
| arena3x1-12 | 0.296, **2.31** | 0.294, **1.90** | 0.278, **2.98** | 0.272, **2.21** |

1.3 to 3.7 times slower wherever strings pass 14 bytes, and traversal of a million identifiers is not faster than the
branch (0.93 to 1.14, `R/results/tables/p16-traverse.md`). `p16` was built on `ap3b`'s `append`, without `ap6`'s
store order, so its long-string rows could improve; its short-string rows cannot.

**23 inline bytes** (section 2): excluded by "a zero-initialized `String` is empty".

**The start point's 30 inline bytes** remain the fastest layout for strings of 23 to 30 bytes, as the earlier study
found; `R/results/tables/start-vs-cur.md` has it against the branch on these runs (uniform1-30 0.40 to 0.74,
lines20-80 0.78 to 0.86, and bytes1-21 2.2 times slower with clang).

### 5.3 Dropping the terminator (`nt6`) — would need a decision changed, and does not pay

`data()` not terminated, `c_str()` writing the terminator on demand. Against `ap6`, final matrix:

| row (user) | clang-o2: ap6 s, nt6 ratio | clang-lto: ap6 s, nt6 ratio | gcc-o2: ap6 s, nt6 ratio | gcc-lto: ap6 s, nt6 ratio |
|---|---|---|---|---|
| once1-21 | 0.113, **0.97** | 0.114, **1.00** | 0.113, **1.01** | 0.112, **1.02** |
| bytes1-21 | 0.089, **1.00** | 0.087, **1.01** | 0.080, **0.95** | 0.099, **1.01** |
| three1-7 | 0.152, **0.93** | 0.147, **0.99** | 0.156, **0.91** | 0.136, **1.01** |
| three1-12 | 0.289, **0.96** | 0.266, **0.93** | 0.298, **0.95** | 0.250, **0.95** |
| reuse1-11 | 0.098, **1.05** | 0.102, **0.94** | 0.100, **0.97** | 0.100, **0.95** |
| longbuild | 0.215, **0.99** | 0.227, **1.03** | 0.213, **0.98** | 0.215, **0.96** |
| heapbytes | 0.181, **0.94** | 0.182, **0.96** | 0.186, **0.92** | 0.187, **0.92** |
| escaped | 0.131, **1.03** | 0.128, **1.42** | 0.133, **0.96** | 0.135, **0.93** |
| uniform1-30 | 0.157, **0.95** | 0.168, **0.93** | 0.168, **0.93** | 0.152, **0.95** |
| idents | 0.110, **0.99** | 0.145, **0.98** | 0.115, **1.00** | 0.117, **1.01** |
| qualified | 0.259, **0.95** | 0.337, **0.95** | 0.271, **0.94** | 0.254, **1.01** |
| lines20-80 | 0.420, **0.95** | 0.331, **0.92** | 0.451, **0.94** | 0.390, **0.93** |
| paths20-80 | 0.452, **0.94** | 0.369, **0.96** | 0.482, **0.96** | 0.417, **0.94** |
| vec1M-uniform | 0.279, **1.02** | 0.293, **1.03** | 0.290, **0.92** | 0.287, **1.06** |
| vec1M-idents | 0.198, **0.99** | 0.209, **1.02** | 0.196, **1.04** | 0.208, **1.00** |
| arena1-30 | 0.123, **0.91** | 0.117, **0.90** | 0.121, **0.94** | 0.116, **0.88** |
| arena3x1-12 | 0.251, **0.97** | 0.244, **0.97** | 0.250, **0.96** | 0.233, **0.96** |

0 to 9% (three1-12, uniform1-30 and heapbytes gain 4 to 8% in every configuration; the rest nothing). In the first
matrix the same change looked like 1.5 times on longbuild; that was the reload described in 3.1, which `ap6` and `ap7`
remove while keeping the terminator. **Negative result**: "always null-terminated" costs about one store.

### 5.4 32-bit targets

Sizes only (`clang-18 -m32 -ffreestanding`, `R/cbench/size32.c`); this machine cannot run 32-bit programs.

| | 64-bit: size, inline | 32-bit: size, inline |
| --- | --- | --- |
| branch | 32, 22 | 16, 10 |
| `l24c` | 24, 22 (14 with an allocator) | 12, 10 (6 with an allocator) |
| `l15` | 32, 15 | 16, 7 |
| `p16` | 16, 14 | 8, 6 |

## 6. Cove's own levers

### 6.1 `inline` as a hint, and `[[inline]]` at the call

`R/bench/i_head.cove`, three appends of 1 to 12 bytes, with the hint and with `[[inline]]` on each call; `fat` is
`ap3b` with inline copies of up to 16 bytes. 9 rounds, seconds:

| row | metric | ap6-hint | ap6-forced | fat-hint | fat-forced |
|---|---|---|---|---|---|
| inline-clang-o2 | user | 0.294 ±2% | 0.293 (1.00) ±9% | 0.344 (1.17) ±2% | 0.346 (1.18) ±1% |
| inline-gcc-o2 | user | 0.300 ±2% | 0.296 (0.98) ±2% | 0.389 (1.29) ±2% | 0.275 (0.92) ±4% |

- Both compilers inline `ap6`'s `append` on the hint alone; `[[inline]]` changes nothing.
- gcc does not inline `fat`'s `append` on the hint (three calls of `append__inline__` in the loop) and is 1.3 times
  slower than `ap6`; forced, it is 8% faster than `ap6`. `[[inline]]` does what spec 7.5 says, and is the tool for a
  caller with a hot loop.
- Inline short copies are still not worth it: 17% slower with clang, and a gain with gcc only when every call site is
  marked. This repeats the plan's finding on the tuned `append`.

### 6.2 `Error` against `bool`

`startbool` is `ap3b` returning `bool`. Nine rows, both compilers, 9 rounds: ratios 0.92 to 1.04, seven of every nine
within 1% (`R/results/tables/errbool.md`). The 8-byte `Error` in a register costs nothing measurable.

### 6.3 The allocator's indirect calls, and what LTO does (`dm6`)

LTO does **not** turn the calls through `Allocator`'s function table into calls of `malloc`: the `w` program built
with `-flto` still has the indirect calls in its loops (clang and gcc; `objdump` of `R/out/w-cur-*-lto`), since
`alloc ?? &mem::heap` is a select between a known and an unknown table. `dm6` tests for the null allocator and calls
`malloc`, `realloc` and `free` directly (17 more code lines). Against `ap6`:

| row (user) | clang-o2: ap6 s, dm6 ratio | clang-lto: ap6 s, dm6 ratio | gcc-o2: ap6 s, dm6 ratio | gcc-lto: ap6 s, dm6 ratio |
|---|---|---|---|---|
| once1-21 | 0.113, **1.01** | 0.114, **1.00** | 0.113, **0.99** | 0.112, **1.04** |
| bytes1-21 | 0.089, **1.00** | 0.087, **1.01** | 0.080, **1.00** | 0.099, **0.99** |
| three1-7 | 0.152, **0.98** | 0.147, **1.00** | 0.156, **1.00** | 0.136, **1.01** |
| three1-12 | 0.289, **0.90** | 0.266, **1.03** | 0.298, **0.95** | 0.250, **0.92** |
| reuse1-11 | 0.098, **1.01** | 0.102, **1.04** | 0.100, **1.01** | 0.100, **1.03** |
| longbuild | 0.215, **1.01** | 0.227, **0.95** | 0.213, **1.01** | 0.215, **1.02** |
| heapbytes | 0.181, **1.00** | 0.182, **1.00** | 0.186, **1.00** | 0.187, **1.01** |
| escaped | 0.131, **1.02** | 0.128, **1.01** | 0.133, **1.01** | 0.135, **1.02** |
| uniform1-30 | 0.157, **0.94** | 0.168, **0.92** | 0.168, **0.97** | 0.152, **1.02** |
| idents | 0.110, **0.95** | 0.145, **0.72** | 0.115, **1.00** | 0.117, **1.00** |
| qualified | 0.259, **0.96** | 0.337, **0.79** | 0.271, **0.95** | 0.254, **0.99** |
| lines20-80 | 0.420, **0.91** | 0.331, **1.23** | 0.451, **0.93** | 0.390, **1.02** |
| paths20-80 | 0.452, **0.92** | 0.369, **1.18** | 0.482, **0.95** | 0.417, **1.03** |
| vec1M-uniform | 0.279, **1.03** | 0.293, **1.02** | 0.290, **0.99** | 0.287, **1.04** |
| vec1M-idents | 0.198, **1.02** | 0.209, **0.95** | 0.196, **1.03** | 0.208, **0.97** |
| arena1-30 | 0.123, **1.04** | 0.117, **1.01** | 0.121, **1.02** | 0.116, **0.90** |
| arena3x1-12 | 0.251, **1.01** | 0.244, **1.02** | 0.250, **0.99** | 0.233, **1.01** |

At `-O2`, 3 to 10% faster on the rows that allocate (three1-12, uniform1-30, lines, paths) with both compilers. With
clang LTO it is 18 to 23% slower on lines and paths and 21 to 28% faster on idents and qualified, the swings described
in 3.1; with gcc LTO it is within 8% everywhere but arena1-30. A mixed result: not recommended on these numbers.

### 6.4 Generics

Nothing to measure for `String` itself: its inline capacity cannot be a parameter (integer parameters are deferred),
and `SmallVec<char, C>` already gives a byte buffer with another inline size.

## 7. Many small immutable strings

`R/cbench/store.c`: a million strings, each a line drawn from the file, held seven ways. Bytes per string include the
array; times are clang's, gcc's are in the table file. The draws repeat each distinct line 100 to 270 times, so the
`id` column shows what interning gives at that much repetition and no more.

| row | metric | s32 | s24 | s16 | view | off | id | pre |
|---|---|---|---|---|---|---|---|---|
| store-words-clang-18 | per_string | 32.1 | 24.1 (0.75) | 17.2 (0.54) | 21.5 (0.67) | 13.5 (0.42) | 4.200 (0.13) | 21.5 (0.67) |
| store-words-clang-18 | fill | 0.016 | 0.015 (0.95) | 0.014 (0.87) | 0.014 (0.91) | 0.016 (1.01) | 0.019 (1.20) | 0.017 (1.06) |
| store-words-clang-18 | traverse | 0.012 | 0.008 (0.71) | 0.008 (0.68) | 0.010 (0.84) | 0.008 (0.65) | 0.011 (0.90) | 0.051 (4.40) |
| store-words-clang-18 | sort | 0.161 | 0.156 (0.97) | 0.153 (0.95) | 0.155 (0.96) | 0.151 (0.94) | 0.115 (0.71) | 0.120 (0.74) |
| store-words-clang-18 | dups | 0.002 | 0.002 (1.05) | 0.002 (1.10) | 0.003 (1.30) | 0.008 (3.85) | 0.000 (0.05) | 0.002 (0.75) |
| store-lines-clang-18 | per_string | 89.2 | 81.2 (0.91) | 83.9 (0.94) | 59.6 (0.67) | 51.6 (0.58) | 4.700 (0.05) | 59.6 (0.67) |
| store-lines-clang-18 | fill | 0.038 | 0.037 (0.96) | 0.043 (1.13) | 0.016 (0.42) | 0.017 (0.43) | 0.046 (1.20) | 0.016 (0.41) |
| store-lines-clang-18 | traverse | 0.055 | 0.050 (0.90) | 0.057 (1.03) | 0.026 (0.47) | 0.025 (0.45) | 0.011 (0.20) | 0.029 (0.53) |
| store-lines-clang-18 | sort | 0.261 | 0.259 (0.99) | 0.305 (1.17) | 0.237 (0.91) | 0.215 (0.82) | 0.145 (0.55) | 0.222 (0.85) |
| store-lines-clang-18 | dups | 0.012 | 0.013 (1.09) | 0.021 (1.74) | 0.011 (0.92) | 0.015 (1.22) | 0.000 (0.01) | 0.016 (1.32) |
| store-paths-clang-18 | per_string | 94.7 | 86.7 (0.92) | 86.2 (0.91) | 62.1 (0.66) | 54.1 (0.57) | 5.400 (0.06) | 62.1 (0.66) |
| store-paths-clang-18 | fill | 0.043 | 0.042 (0.99) | 0.044 (1.02) | 0.016 (0.37) | 0.018 (0.43) | 0.057 (1.31) | 0.017 (0.39) |
| store-paths-clang-18 | traverse | 0.060 | 0.056 (0.92) | 0.061 (1.02) | 0.029 (0.48) | 0.027 (0.45) | 0.011 (0.18) | 0.030 (0.50) |
| store-paths-clang-18 | sort | 0.297 | 0.290 (0.98) | 0.285 (0.96) | 0.254 (0.85) | 0.229 (0.77) | 0.153 (0.52) | 0.264 (0.89) |
| store-paths-clang-18 | dups | 0.014 | 0.017 (1.20) | 0.016 (1.12) | 0.013 (0.91) | 0.016 (1.13) | 0.000 (0.01) | 0.020 (1.38) |
| store-words-gcc | per_string | 32.1 | 24.1 (0.75) | 17.2 (0.54) | 21.5 (0.67) | 13.5 (0.42) | 4.200 (0.13) | 21.5 (0.67) |
| store-words-gcc | fill | 0.013 | 0.011 (0.83) | 0.017 (1.27) | 0.015 (1.09) | 0.016 (1.18) | 0.021 (1.54) | 0.012 (0.93) |
| store-words-gcc | traverse | 0.013 | 0.010 (0.82) | 0.009 (0.74) | 0.009 (0.73) | 0.009 (0.68) | 0.012 (0.95) | 0.044 (3.49) |
| store-words-gcc | sort | 0.161 | 0.159 (0.99) | 0.161 (1.00) | 0.158 (0.98) | 0.146 (0.90) | 0.113 (0.70) | 0.118 (0.73) |
| store-words-gcc | dups | 0.002 | 0.002 (0.95) | 0.002 (0.95) | 0.002 (1.20) | 0.006 (3.15) | 0.000 (0.20) | 0.002 (0.75) |
| store-lines-gcc | per_string | 89.2 | 81.2 (0.91) | 83.9 (0.94) | 59.6 (0.67) | 51.6 (0.58) | 4.700 (0.05) | 59.6 (0.67) |
| store-lines-gcc | fill | 0.037 | 0.037 (1.00) | 0.044 (1.17) | 0.015 (0.40) | 0.017 (0.44) | 0.051 (1.35) | 0.015 (0.39) |
| store-lines-gcc | traverse | 0.052 | 0.049 (0.92) | 0.055 (1.05) | 0.029 (0.55) | 0.026 (0.49) | 0.012 (0.23) | 0.028 (0.54) |
| store-lines-gcc | sort | 0.260 | 0.259 (0.99) | 0.298 (1.15) | 0.233 (0.90) | 0.212 (0.82) | 0.145 (0.56) | 0.224 (0.86) |
| store-lines-gcc | dups | 0.012 | 0.013 (1.10) | 0.020 (1.68) | 0.012 (0.99) | 0.014 (1.23) | 0.000 (0.03) | 0.015 (1.27) |
| store-paths-gcc | per_string | 94.7 | 86.7 (0.92) | 86.2 (0.91) | 62.1 (0.66) | 54.1 (0.57) | 5.400 (0.06) | 62.1 (0.66) |
| store-paths-gcc | fill | 0.042 | 0.042 (1.00) | 0.045 (1.06) | 0.016 (0.38) | 0.018 (0.43) | 0.060 (1.43) | 0.015 (0.35) |
| store-paths-gcc | traverse | 0.058 | 0.055 (0.96) | 0.059 (1.02) | 0.028 (0.49) | 0.026 (0.45) | 0.012 (0.20) | 0.029 (0.51) |
| store-paths-gcc | sort | 0.294 | 0.284 (0.97) | 0.281 (0.95) | 0.261 (0.89) | 0.241 (0.82) | 0.153 (0.52) | 0.267 (0.91) |
| store-paths-gcc | dups | 0.015 | 0.015 (1.02) | 0.015 (1.06) | 0.014 (0.97) | 0.016 (1.11) | 0.000 (0.03) | 0.017 (1.14) |

- **`String` in an array** is the most expensive form for strings that do not fit inline: 89 bytes per 44-byte line,
  with a malloc chunk each.
- **`Str` views into one buffer** (`view`): 2/3 of the memory, fill 2.5 times faster, traversal 2 times faster for
  lines. This is `Arena` plus `Str` today, with no new code.
- **32-bit offsets into one buffer** (`off`): 42 to 58% of the memory; sorting needs an index, compares are the same.
- **Interned ids** (`id`): 4 bytes per string plus the distinct strings once; equality is an integer compare
  (duplicates counted 20 to 100 times faster), sorting 1.4 to 1.9 times faster since equal ids need no `memcmp`;
  filling is 1.2 to 1.5 times slower (one hash and probe per string).
- **Length, 4-byte prefix, 8 bytes or a pointer** (`pre`, the layout analytic databases use): the memory of `view`,
  sorting 1.1 to 1.35 times faster because most compares end in the prefix; reading a string's last byte needs a
  three-way branch (4 times slower in my traversal of identifiers, which reads exactly that).

None of these is a change to `String`; they are candidates for std modules (an interner, a string table), each a
design of its own.

## 8. What the heap default costs against an arena, in whole jobs

The question: can `String s = {}` allocating from `mem::heap` slow a program down without its author noticing?
`R/bench/real.tmpl` (built as `real_head.cove`) has five jobs, each written three ways, on the branch's std (`cur`):

- **h**: default heap strings, `String s = {}; … s.free();`
- **a**: the same code with `String::make(alloc)` from an `Arena`, reset after each unit of work (a line, a batch),
  and no `free()`
- **t**: heap strings with the usual fixes: `Str` views where the bytes outlive the use, one `String` cleared and
  reused, `reserve` to the exact length

| Job | What it does |
| --- | --- |
| tokens | every identifier of a source line becomes a token `String` (a call gets `()` appended); a line's tokens are kept to its end; 600 passes over `lines.txt` |
| fields | a path is split at `/`, its parts joined with `::` into one `String`, its last part copied into another; 600 passes over `paths.txt` |
| format | a log line `[<number>] <path>: <text>` built from six pieces; 256 are kept, then flushed and dropped; 600 passes |
| map-idents, map-paths | an open-addressing table that owns its keys as `String`s, a count per key; every line looked up, 400 passes |
| keep-lines | a million strings built from 8-byte pieces, all alive at once, read once, dropped together |

9 interleaved rounds on CPU 7, load average 1.2 to 1.8; `work` is the job's own seconds, `rss_mb` the process's peak
RSS. The same jobs on `ap7`'s std are the `ap7-*` columns. Allocator calls were counted by running mode a (and t)
with an allocator over `malloc` that counts, in place of the arena (`R/results/real-counts.txt`); mode h makes the
same calls, plus one `free` per spilled string.

| row | metric | cur-h | cur-a | cur-t | ap7-h | ap7-a | ap7-t | ctx-h | ctx-s |
|---|---|---|---|---|---|---|---|---|---|
| tokens-clang-o2 | work | 0.453 ±2% | 0.442 (0.97) ±3% | 0.342 (0.75) ±2% | 0.441 (0.97) ±3% | 0.442 (0.98) ±3% | 0.347 (0.77) ±2% | 0.455 (1.00) ±3% | 0.459 (1.01) ±1% |
| tokens-clang-o2 | rss_mb | 2.200 ±46% | 2.190 (1.00) ±46% | 2.200 (1.00) ±43% | 3.350 (1.52) ±30% | 2.140 (0.97) ±47% | 2.210 (1.00) ±46% | 2.190 (1.00) ±44% | 2.150 (0.98) ±3% |
| fields-clang-o2 | work | 0.626 ±2% | 0.506 (0.81) ±5% | 0.452 (0.72) ±3% | 0.597 (0.95) ±3% | 0.470 (0.75) ±3% | 0.375 (0.60) ±3% | 0.630 (1.01) ±3% | 0.518 (0.83) ±4% |
| fields-clang-o2 | rss_mb | 2.690 ±33% | 2.310 (0.86) ±83% | 2.340 (0.87) ±91% | 2.720 (1.01) ±34% | 2.260 (0.84) ±4% | 2.310 (0.86) ±47% | 2.620 (0.97) ±33% | 2.270 (0.84) ±46% |
| format-clang-o2 | work | 0.373 ±3% | 0.175 (0.47) ±3% | 0.119 (0.32) ±3% | 0.370 (0.99) ±3% | 0.174 (0.47) ±4% | 0.076 (0.20) ±3% | 0.374 (1.00) ±7% | 0.174 (0.47) ±4% |
| format-clang-o2 | rss_mb | 3.050 ±33% | 4.560 (1.50) ±39% | 4.640 (1.52) ±41% | 3.080 (1.01) ±31% | 2.870 (0.94) ±102% | 2.920 (0.96) ±61% | 4.810 (1.58) ±63% | 6.400 (2.10) ±44% |
| map-idents-clang-o2 | work | 0.345 ±3% | 0.353 (1.02) ±4% | 0.353 (1.02) ±3% | 0.361 (1.05) ±3% | 0.344 (1.00) ±4% | 0.352 (1.02) ±2% | 0.346 (1.01) ±3% | 0.347 (1.01) ±4% |
| map-idents-clang-o2 | rss_mb | 6.370 ±15% | 6.360 (1.00) ±13% | 6.000 (0.94) ±16% | 6.080 (0.95) ±17% | 5.940 (0.93) ±15% | 5.690 (0.89) ±14% | 6.160 (0.97) ±15% | 6.100 (0.96) ±15% |
| map-paths-clang-o2 | work | 0.179 ±5% | 0.179 (1.00) ±4% | 0.172 (0.96) ±4% | 0.178 (1.00) ±4% | 0.176 (0.98) ±4% | 0.174 (0.97) ±3% | 0.176 (0.98) ±4% | 0.174 (0.97) ±3% |
| map-paths-clang-o2 | rss_mb | 4.240 ±2% | 4.320 (1.02) ±22% | 3.260 (0.77) ±31% | 4.320 (1.02) ±48% | 6.030 (1.42) ±32% | 3.200 (0.75) ±2% | 4.230 (1.00) ±25% | 5.800 (1.37) ±36% |
| keep-lines-clang-o2 | work | 0.099 ±6% | 0.075 (0.76) ±11% | 0.092 (0.93) ±4% | 0.087 (0.87) ±4% | 0.050 (0.50) ±20% | 0.076 (0.77) ±3% | 0.093 (0.94) ±3% | 0.061 (0.62) ±12% |
| keep-lines-clang-o2 | rss_mb | 110.7 ±0% | 97.7 (0.88) ±2% | 89.3 (0.81) ±1% | 110.7 (1.00) ±0% | 97.8 (0.88) ±1% | 89.3 (0.81) ±1% | 110.8 (1.00) ±1% | 96.9 (0.88) ±1% |
| tokens-gcc-o2 | work | 0.399 ±3% | 0.390 (0.98) ±3% | 0.301 (0.75) ±4% | 0.352 (0.88) ±4% | 0.357 (0.90) ±3% | 0.302 (0.76) ±4% | 0.398 (1.00) ±2% | 0.407 (1.02) ±2% |
| tokens-gcc-o2 | rss_mb | 2.200 ±38% | 2.200 (1.00) ±37% | 2.110 (0.96) ±5% | 2.160 (0.98) ±23% | 2.150 (0.98) ±25% | 2.160 (0.98) ±6% | 2.210 (1.00) ±38% | 2.210 (1.00) ±24% |
| fields-gcc-o2 | work | 0.643 ±2% | 0.540 (0.84) ±3% | 0.448 (0.70) ±2% | 0.616 (0.96) ±3% | 0.485 (0.75) ±2% | 0.371 (0.58) ±2% | 0.651 (1.01) ±7% | 0.547 (0.85) ±2% |
| fields-gcc-o2 | rss_mb | 2.360 ±37% | 2.200 (0.93) ±43% | 2.190 (0.93) ±43% | 2.340 (0.99) ±81% | 3.740 (1.58) ±27% | 2.140 (0.91) ±3% | 2.360 (1.00) ±81% | 2.200 (0.93) ±45% |
| format-gcc-o2 | work | 0.370 ±3% | 0.169 (0.46) ±4% | 0.110 (0.30) ±5% | 0.369 (1.00) ±3% | 0.178 (0.48) ±5% | 0.095 (0.26) ±2% | 0.370 (1.00) ±2% | 0.175 (0.47) ±2% |
| format-gcc-o2 | rss_mb | 2.780 ±73% | 4.240 (1.53) ±46% | 4.240 (1.53) ±43% | 2.710 (0.97) ±108% | 2.550 (0.92) ±42% | 2.550 (0.92) ±116% | 2.810 (1.01) ±66% | 2.500 (0.90) ±41% |
| map-idents-gcc-o2 | work | 0.270 ±2% | 0.272 (1.01) ±3% | 0.264 (0.98) ±3% | 0.267 (0.99) ±3% | 0.277 (1.03) ±4% | 0.262 (0.97) ±2% | 0.269 (1.00) ±3% | 0.272 (1.01) ±3% |
| map-idents-gcc-o2 | rss_mb | 6.060 ±6% | 5.580 (0.92) ±16% | 5.240 (0.86) ±19% | 5.970 (0.99) ±6% | 5.520 (0.91) ±16% | 4.040 (0.67) ±26% | 6.050 (1.00) ±16% | 6.220 (1.03) ±16% |
| map-paths-gcc-o2 | work | 0.171 ±4% | 0.170 (1.00) ±5% | 0.166 (0.98) ±3% | 0.170 (1.00) ±3% | 0.172 (1.01) ±5% | 0.167 (0.98) ±4% | 0.171 (1.00) ±4% | 0.170 (0.99) ±3% |
| map-paths-gcc-o2 | rss_mb | 3.950 ±2% | 5.960 (1.51) ±32% | 2.900 (0.73) ±68% | 3.970 (1.01) ±23% | 3.980 (1.01) ±28% | 2.870 (0.73) ±35% | 3.940 (1.00) ±28% | 3.990 (1.01) ±24% |
| keep-lines-gcc-o2 | work | 0.092 ±4% | 0.070 (0.76) ±11% | 0.080 (0.87) ±4% | 0.086 (0.94) ±6% | 0.051 (0.55) ±19% | 0.072 (0.78) ±5% | 0.089 (0.97) ±4% | 0.055 (0.59) ±15% |
| keep-lines-gcc-o2 | rss_mb | 110.4 ±1% | 97.5 (0.88) ±2% | 89.0 (0.81) ±1% | 110.4 (1.00) ±1% | 97.2 (0.88) ±2% | 89.0 (0.81) ±1% | 112.1 (1.02) ±1% | 97.4 (0.88) ±2% |

How often the allocator is reached, with 22 inline bytes:

| Job | Strings made | Left the inline bytes | Allocator calls per 1000 strings (h and a) | The same job tuned (t) |
| --- | --- | --- | --- | --- |
| tokens | 2.2 M per 60 passes | 0.85% | 8.5 | 0 calls: tokens are views |
| fields | 1.2 M per 60 passes | 53.7% | 855 | 3 calls in all: one reused `String` |
| format | 415,020 per 60 passes | 100% | 2,202 | 761 calls in all: 256 reused `String`s |
| map-idents | 3,646 (29.5 M lookups) | 2.25% | 22 | 0: keys are views |
| map-paths | 10,071 (4 M lookups) | 98.8% | 988 | 0: keys are views |
| keep-lines | 1 M | 91.3% | 1,346 | 913 per 1000: one exact block each |

**Measured**

- **Where every string fits inline, the default costs nothing.** tokens: the arena is 0.97 to 0.98 of the heap; the
  25% that the tuned form gains comes from not copying at all.
- **A map that owns its keys does not care.** Keys are allocated once each; with 10,071 heap keys and 4 million
  lookups, heap, arena and views are within 4%.
- **Short-lived strings that spill are where the heap default hurts.** format: the arena is 2.1 times faster (0.47)
  with both compilers, and reuse on the heap 3.1 to 3.3 times (3.9 to 5 times on `ap7`'s std); fields, where half the strings
  spill: 1.2 times (0.81 to 0.84) and 1.4 times. On `ap7`'s std the heap columns barely move (0.95 to 1.00): the time
  is `malloc`, `realloc` and `free`, not `append`.
- **Strings kept alive together:** the arena is 1.3 times faster on the branch (with `ap7`'s std, 0.50 to 0.55 of the branch's heap time), mostly by
  dropping a million `free` calls, and peaks at 12% less memory (97.7 MB against 110.7 MB); exact reservation on the
  heap peaks at 19% less (89.3 MB) and is 1.1 to 1.15 times faster than the default.
- **Peak RSS of the other jobs** is 2 to 6 MB in every mode and varies by 30 to 100% between runs; it says nothing.
- In every job but keep-lines the tuned heap form is as fast as the arena form or faster; in keep-lines, where
  every string must own a block, the arena wins (0.76 against 0.87 to 0.93). Elsewhere the cost is the usage pattern (a fresh
  `String` per item, grown piece by piece, freed at once); the arena hides that cost, the fixes remove it.

**Inference**

- Whether a developer "notices" depends on the share of strings past 22 bytes: identifiers, keys and short fields
  stay inline (0.3 to 2% spill in the identifier data), paths, log lines and joined names do not. A program that
  formats or joins medium strings in a loop pays 2 to 3 times for the natural code, silently; nothing in the API
  points at it. `docs/std/string.md` could say so beside `clear()` and `reserve`.
- These are loops around string work; in a program that also parses, hashes or does I/O the factors shrink in
  proportion.

### A context default, as a reference point only

`R/proto/ctx.cove` adds a module variable `string::context` and five lines in `reserve`: a `String` with no allocator
takes `context` when it first grows and keeps it. `ctx-s` is mode h's code unchanged, with `string::context` set to
the arena and the arena reset per unit. **This is hidden state, which the user rejected for an arena default:** what
`String s = {}` allocates from depends on what ran before, a `String` that outlives its scope's arena dangles, and
the prototype's variable is not thread-local. It passes the fuzz program (with no context set).

- `ctx-s` matches the explicit arena: format 0.47, fields 0.83 to 0.85, tokens 1.01 to 1.02, keep-lines 0.59 to 0.62.
- `ctx-h`, the same std with no context set, is 0.94 to 1.01 of the branch: the test is on the growth path only.

So a context default would give mode a's speed to mode h's code; the explicit `String::make(alloc)` already gives it
for one changed line per string.

## 9. Files

All under `R/`, which was not kept (see the top of this report).

| Path | What |
| --- | --- |
| `proto/<variant>.cove` | each variant's whole `string.cove` (`cur`, `start`, `ab`, `ab2`, `ap2` to `ap7`, `ap3b`, `gr`, `gr15`, `dm`, `nt`, `zp` on `ap3b`; `gr6`, `gr15_6`, `dm6`, `nt6`, `zp6` on `ap6`; `fat`, `l15`, `l24`, `l24b`, `l24c`, `l24n`, `p16`, `startbool`) |
| `proto/<variant>.patch.py`, `.struct`, `.impl`, `mk_p16.py`, `ap6.diff` | how each was made from the branch |
| `homes/<variant>/lib/std/` | the std each was built against |
| `mkvariant.py`, `mkfull.py`, `build.sh`, `fuzz.sh`, `rows.sh`, `matrix.sh`, `quick.sh`, `extra.sh`, `run.py`, `table.py`, `ratio.py`, `env.sh` | the harness |
| `bench/*_head.cove`, `*_base.cove` | the earlier study's programs (`g`, `b`, `sb`, `x`, `w`, `c`, `a`, `fuzz`) and this run's: `m`, `m2` (memory), `gro` (growth counts), `i` (`[[inline]]`), `fuzz_zp`, `fuzz_nt6`, `selfappend`, `lit`, `h64`, `warn`, `h128_fails.cove.txt` |
| `cbench/common.h`, `hash.c`, `eq.c`, `find.c`, `store.c`, `size32.c` | the C benchmarks |
| `data/` | `words.txt`, `lines.txt`, `paths.txt` |
| `results/final-<config>.json`, `.txt` | the final matrix (7 rounds; 11 variants) |
| `results/main-<config>.json`, `.txt` | the first matrix (9 rounds; `ap3b`-based variants, `l24`, `l15`, `p16`) |
| `results/confirm.json` | `cur`, `ap3b`, `ap6`, `ap7` at `-O2`, 9 rounds |
| `bench/real.tmpl` (`real_head.cove`, `realctx_head.cove`), `proto/ctx.cove`, `results/real.json`, `results/real-counts.txt`, `results/tables/real.md` | section 8: the heap default against an arena |
| `results/cbench.json`, `store.json`, `inline.json`, `errbool.json`, `builder.json`, `gro.txt` | the smaller experiments |
| `results/*probe*`, `ap2-*` | 5-round probes that chose between drafts (the `-cpu5` ones ran on CPU 5 while a matrix held CPU 7) |
| `results/tables/*.md` | every table of this report and the full matrices with spreads |
| `results/*.load` | load averages at the start and end of each run |
| `out/` | every executable, its generated C and its build log |

## 10. Appendix: the final matrix

Median seconds; in parentheses the ratio to `cur`; then half of (max - min) / median over the 7 rounds. `user` is the
whole program's user time; `fill`, `traverse`, `sort` and `free` are phases the program times itself.

### clang 18, `-O2`

| row | metric | start | cur | ap3b | ap6 | gr6 | gr15_6 | dm6 | nt6 | zp6 | l24c | l24n |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| once1-21 | user | 0.119 (1.07) ±8% | 0.111 ±6% | 0.101 (0.91) ±12% | 0.113 (1.01) ±8% | 0.114 (1.02) ±4% | 0.114 (1.02) ±5% | 0.113 (1.02) ±12% | 0.109 (0.98) ±7% | 0.117 (1.05) ±2% | 0.118 (1.06) ±5% | 0.116 (1.04) ±7% |
| bytes1-21 | user | 0.242 (2.24) ±4% | 0.108 ±2% | 0.089 (0.82) ±2% | 0.089 (0.82) ±7% | 0.090 (0.84) ±7% | 0.088 (0.82) ±6% | 0.089 (0.82) ±6% | 0.088 (0.82) ±8% | 0.090 (0.84) ±5% | 0.104 (0.96) ±3% | 0.090 (0.84) ±8% |
| three1-7 | user | 0.257 (1.16) ±1% | 0.222 ±3% | 0.144 (0.65) ±6% | 0.152 (0.69) ±2% | 0.152 (0.68) ±3% | 0.150 (0.68) ±2% | 0.150 (0.68) ±3% | 0.142 (0.64) ±2% | 0.148 (0.67) ±7% | 0.151 (0.68) ±7% | 0.154 (0.69) ±2% |
| three1-12 | user | 0.313 (0.87) ±3% | 0.360 ±2% | 0.275 (0.77) ±1% | 0.289 (0.80) ±3% | 0.295 (0.82) ±2% | 0.298 (0.83) ±2% | 0.262 (0.73) ±4% | 0.277 (0.77) ±13% | 0.290 (0.81) ±2% | 0.305 (0.85) ±4% | 0.279 (0.78) ±1% |
| reuse1-11 | user | 0.155 (1.37) ±6% | 0.113 ±7% | 0.101 (0.89) ±8% | 0.098 (0.86) ±4% | 0.097 (0.86) ±6% | 0.098 (0.86) ±2% | 0.098 (0.87) ±7% | 0.103 (0.91) ±5% | 0.100 (0.89) ±6% | 0.117 (1.03) ±2% | 0.101 (0.89) ±8% |
| longbuild | user | 0.345 (1.03) ±1% | 0.336 ±5% | 0.307 (0.91) ±1% | 0.215 (0.64) ±4% | 0.211 (0.63) ±2% | 0.215 (0.64) ±4% | 0.216 (0.64) ±4% | 0.213 (0.63) ±5% | 0.215 (0.64) ±3% | 0.217 (0.65) ±3% | 0.228 (0.68) ±5% |
| heapbytes | user | 0.366 (1.12) ±1% | 0.328 ±3% | 0.184 (0.56) ±5% | 0.181 (0.55) ±2% | 0.182 (0.55) ±1% | 0.181 (0.55) ±2% | 0.182 (0.55) ±3% | 0.171 (0.52) ±3% | 0.184 (0.56) ±2% | 0.188 (0.57) ±4% | 0.186 (0.57) ±2% |
| escaped | user | 0.186 (1.00) ±2% | 0.187 ±4% | 0.184 (0.99) ±5% | 0.131 (0.70) ±5% | 0.133 (0.71) ±5% | 0.132 (0.71) ±5% | 0.134 (0.72) ±4% | 0.135 (0.72) ±4% | 0.124 (0.66) ±8% | 0.123 (0.66) ±2% | 0.130 (0.70) ±4% |
| uniform1-30 | user | 0.119 (0.65) ±4% | 0.184 ±2% | 0.162 (0.88) ±4% | 0.157 (0.85) ±3% | 0.163 (0.88) ±3% | 0.161 (0.87) ±6% | 0.147 (0.80) ±9% | 0.149 (0.81) ±5% | 0.157 (0.86) ±7% | 0.175 (0.95) ±4% | 0.160 (0.87) ±1% |
| idents | user | 0.143 (0.94) ±4% | 0.152 ±2% | 0.113 (0.74) ±7% | 0.110 (0.73) ±5% | 0.110 (0.72) ±6% | 0.110 (0.72) ±2% | 0.104 (0.69) ±10% | 0.109 (0.72) ±7% | 0.104 (0.68) ±6% | 0.106 (0.70) ±3% | 0.109 (0.72) ±7% |
| qualified | user | 0.262 (0.78) ±2% | 0.334 ±2% | 0.261 (0.78) ±1% | 0.259 (0.77) ±3% | 0.257 (0.77) ±1% | 0.259 (0.78) ±1% | 0.248 (0.74) ±2% | 0.246 (0.74) ±3% | 0.253 (0.76) ±7% | 0.263 (0.79) ±3% | 0.251 (0.75) ±3% |
| lines20-80 | user | 0.314 (0.78) ±3% | 0.403 ±4% | 0.422 (1.05) ±3% | 0.420 (1.04) ±1% | 0.435 (1.08) ±3% | 0.430 (1.07) ±2% | 0.383 (0.95) ±2% | 0.399 (0.99) ±2% | 0.420 (1.04) ±3% | 0.462 (1.15) ±2% | 0.429 (1.06) ±2% |
| paths20-80 | user | 0.352 (0.74) ±2% | 0.472 ±2% | 0.454 (0.96) ±2% | 0.452 (0.96) ±3% | 0.465 (0.98) ±2% | 0.463 (0.98) ±2% | 0.415 (0.88) ±2% | 0.424 (0.90) ±2% | 0.453 (0.96) ±2% | 0.493 (1.04) ±2% | 0.465 (0.99) ±2% |
| vec1M-uniform | user | 0.183 (0.66) ±7% | 0.278 ±7% | 0.279 (1.01) ±9% | 0.279 (1.01) ±8% | 0.290 (1.05) ±6% | 0.272 (0.98) ±5% | 0.286 (1.03) ±7% | 0.285 (1.03) ±10% | 0.279 (1.00) ±7% | 0.259 (0.93) ±14% | 0.272 (0.98) ±6% |
| vec1M-uniform | fill | 0.016 (0.83) ±10% | 0.020 ±26% | 0.021 (1.06) ±3% | 0.021 (1.04) ±7% | 0.021 (1.06) ±10% | 0.020 (1.03) ±8% | 0.021 (1.04) ±8% | 0.020 (1.02) ±5% | 0.021 (1.06) ±13% | 0.020 (1.03) ±3% | 0.020 (1.00) ±9% |
| vec1M-uniform | traverse | 0.026 (0.51) ±10% | 0.051 ±9% | 0.051 (1.00) ±3% | 0.051 (1.00) ±7% | 0.052 (1.01) ±5% | 0.049 (0.96) ±6% | 0.051 (1.00) ±13% | 0.052 (1.01) ±3% | 0.052 (1.02) ±6% | 0.041 (0.79) ±6% | 0.043 (0.84) ±13% |
| vec1M-uniform | sort | 0.162 (0.87) ±2% | 0.187 ±4% | 0.180 (0.96) ±7% | 0.182 (0.97) ±6% | 0.182 (0.97) ±3% | 0.176 (0.94) ±6% | 0.179 (0.96) ±4% | 0.177 (0.95) ±5% | 0.182 (0.97) ±5% | 0.174 (0.93) ±7% | 0.173 (0.93) ±5% |
| vec1M-uniform | free | 0.002 (0.08) ±15% | 0.029 ±8% | 0.028 (0.96) ±4% | 0.030 (1.04) ±12% | 0.030 (1.03) ±7% | 0.026 (0.90) ±12% | 0.029 (1.02) ±10% | 0.031 (1.06) ±11% | 0.030 (1.05) ±8% | 0.032 (1.11) ±9% | 0.030 (1.05) ±14% |
| vec1M-idents | user | 0.206 (1.01) ±5% | 0.204 ±8% | 0.206 (1.01) ±7% | 0.198 (0.97) ±6% | 0.190 (0.93) ±10% | 0.192 (0.94) ±12% | 0.203 (0.99) ±9% | 0.195 (0.96) ±7% | 0.203 (0.99) ±7% | 0.188 (0.92) ±5% | 0.193 (0.94) ±7% |
| vec1M-idents | fill | 0.016 (0.94) ±3% | 0.017 ±7% | 0.017 (0.99) ±5% | 0.016 (0.93) ±4% | 0.016 (0.98) ±7% | 0.016 (0.96) ±5% | 0.016 (0.96) ±6% | 0.016 (0.94) ±6% | 0.016 (0.95) ±3% | 0.015 (0.90) ±5% | 0.014 (0.84) ±5% |
| vec1M-idents | traverse | 0.028 (0.98) ±6% | 0.029 ±28% | 0.029 (1.01) ±14% | 0.029 (1.01) ±17% | 0.029 (1.00) ±5% | 0.029 (1.01) ±9% | 0.030 (1.05) ±11% | 0.028 (0.97) ±5% | 0.029 (1.02) ±8% | 0.023 (0.82) ±5% | 0.023 (0.80) ±7% |
| vec1M-idents | sort | 0.161 (1.04) ±5% | 0.155 ±4% | 0.160 (1.03) ±12% | 0.158 (1.02) ±5% | 0.157 (1.01) ±5% | 0.158 (1.02) ±4% | 0.160 (1.03) ±3% | 0.156 (1.01) ±4% | 0.169 (1.09) ±9% | 0.154 (0.99) ±4% | 0.152 (0.98) ±6% |
| vec1M-idents | free | 0.002 (0.88) ±9% | 0.003 ±15% | 0.003 (1.00) ±13% | 0.003 (0.96) ±12% | 0.003 (1.00) ±15% | 0.002 (0.92) ±6% | 0.002 (0.92) ±10% | 0.003 (0.96) ±6% | 0.002 (0.92) ±6% | 0.006 (2.19) ±11% | 0.002 (0.65) ±12% |
| vec1M-lines | user | 0.414 (0.95) ±7% | 0.435 ±9% | 0.467 (1.07) ±8% | 0.466 (1.07) ±7% | 0.458 (1.05) ±7% | 0.449 (1.03) ±8% | 0.446 (1.02) ±6% | 0.451 (1.04) ±5% | 0.459 (1.05) ±6% | 0.449 (1.03) ±5% | 0.453 (1.04) ±8% |
| vec1M-lines | fill | 0.040 (0.87) ±10% | 0.046 ±9% | 0.046 (0.99) ±13% | 0.046 (0.99) ±3% | 0.047 (1.02) ±8% | 0.045 (0.96) ±4% | 0.044 (0.95) ±4% | 0.046 (1.00) ±6% | 0.046 (1.00) ±6% | 0.046 (1.00) ±6% | 0.044 (0.95) ±10% |
| vec1M-lines | traverse | 0.105 (0.94) ±10% | 0.112 ±12% | 0.117 (1.05) ±14% | 0.114 (1.02) ±12% | 0.115 (1.03) ±14% | 0.109 (0.97) ±10% | 0.110 (0.98) ±9% | 0.120 (1.08) ±7% | 0.117 (1.05) ±5% | 0.110 (0.98) ±6% | 0.110 (0.98) ±9% |
| vec1M-lines | sort | 0.240 (0.99) ±5% | 0.242 ±7% | 0.248 (1.02) ±7% | 0.242 (1.00) ±5% | 0.244 (1.01) ±7% | 0.256 (1.06) ±6% | 0.243 (1.00) ±5% | 0.250 (1.03) ±6% | 0.250 (1.03) ±5% | 0.248 (1.02) ±5% | 0.247 (1.02) ±5% |
| vec1M-lines | free | 0.021 (0.60) ±12% | 0.036 ±5% | 0.036 (1.02) ±4% | 0.037 (1.04) ±7% | 0.037 (1.03) ±1% | 0.036 (1.01) ±7% | 0.032 (0.91) ±8% | 0.036 (1.01) ±4% | 0.037 (1.04) ±6% | 0.034 (0.94) ±5% | 0.031 (0.87) ±10% |
| arena1-30 | user |  | 0.132 ±6% | 0.110 (0.83) ±8% | 0.123 (0.93) ±6% | 0.123 (0.93) ±8% | 0.124 (0.94) ±4% | 0.128 (0.97) ±3% | 0.112 (0.85) ±6% | 0.124 (0.94) ±3% | 0.186 (1.41) ±5% | 0.155 (1.18) ±2% |
| arena3x1-12 | user |  | 0.274 ±7% | 0.243 (0.89) ±3% | 0.251 (0.91) ±5% | 0.255 (0.93) ±5% | 0.247 (0.90) ±6% | 0.253 (0.92) ±7% | 0.243 (0.89) ±6% | 0.257 (0.94) ±5% | 0.368 (1.34) ±4% | 0.281 (1.03) ±3% |
| mem1-words | fill | 0.023 (1.50) ±14% | 0.015 ±6% | 0.015 (0.97) ±8% | 0.014 (0.93) ±7% | 0.014 (0.89) ±5% | 0.014 (0.88) ±8% | 0.014 (0.91) ±35% | 0.014 (0.92) ±6% | 0.014 (0.88) ±33% | 0.014 (0.90) ±9% | 0.012 (0.79) ±6% |
| mem1-lines | fill | 0.041 (0.93) ±5% | 0.044 ±3% | 0.044 (1.01) ±13% | 0.043 (0.99) ±4% | 0.043 (0.99) ±4% | 0.043 (0.98) ±9% | 0.042 (0.97) ±5% | 0.043 (0.97) ±4% | 0.043 (0.98) ±4% | 0.044 (1.00) ±8% | 0.043 (0.98) ±5% |
| mem8-lines | fill | 0.077 (0.99) ±4% | 0.078 ±9% | 0.077 (0.98) ±3% | 0.071 (0.91) ±6% | 0.070 (0.89) ±7% | 0.070 (0.89) ±3% | 0.069 (0.88) ±8% | 0.068 (0.87) ±5% | 0.071 (0.90) ±5% | 0.073 (0.94) ±5% | 0.069 (0.88) ±5% |
| memr-lines | fill | 0.036 (0.86) ±9% | 0.042 ±11% | 0.040 (0.95) ±5% | 0.040 (0.94) ±4% | 0.040 (0.95) ±5% | 0.039 (0.93) ±3% | 0.037 (0.87) ±3% | 0.040 (0.95) ±6% | 0.040 (0.95) ±6% | 0.039 (0.94) ±3% | 0.037 (0.89) ±4% |
| mem1-paths | fill | 0.044 (0.95) ±16% | 0.047 ±6% | 0.046 (0.99) ±3% | 0.047 (0.99) ±5% | 0.048 (1.03) ±9% | 0.048 (1.01) ±19% | 0.046 (0.98) ±5% | 0.046 (0.97) ±3% | 0.048 (1.02) ±13% | 0.048 (1.03) ±7% | 0.047 (1.01) ±9% |
| mem8-paths | fill | 0.090 (1.02) ±6% | 0.089 ±3% | 0.085 (0.95) ±2% | 0.080 (0.90) ±5% | 0.075 (0.85) ±4% | 0.078 (0.88) ±9% | 0.077 (0.86) ±2% | 0.077 (0.87) ±5% | 0.077 (0.87) ±6% | 0.080 (0.90) ±4% | 0.079 (0.89) ±7% |

### gcc 13, `-O2`

| row | metric | start | cur | ap3b | ap6 | gr6 | gr15_6 | dm6 | nt6 | zp6 | l24c | l24n |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| once1-21 | user | 0.107 (1.13) ±3% | 0.094 ±3% | 0.099 (1.05) ±7% | 0.113 (1.20) ±7% | 0.114 (1.21) ±6% | 0.114 (1.21) ±7% | 0.112 (1.19) ±7% | 0.114 (1.21) ±6% | 0.114 (1.21) ±7% | 0.121 (1.29) ±2% | 0.120 (1.27) ±6% |
| bytes1-21 | user | 0.070 (0.66) ±4% | 0.105 ±6% | 0.081 (0.77) ±3% | 0.080 (0.77) ±9% | 0.080 (0.77) ±4% | 0.081 (0.77) ±3% | 0.080 (0.76) ±3% | 0.076 (0.73) ±8% | 0.081 (0.77) ±8% | 0.097 (0.93) ±2% | 0.087 (0.83) ±2% |
| three1-7 | user | 0.151 (1.02) ±3% | 0.147 ±5% | 0.140 (0.95) ±5% | 0.156 (1.06) ±5% | 0.153 (1.04) ±5% | 0.156 (1.06) ±2% | 0.156 (1.06) ±2% | 0.143 (0.97) ±2% | 0.153 (1.04) ±3% | 0.154 (1.04) ±5% | 0.151 (1.02) ±5% |
| three1-12 | user | 0.171 (0.58) ±6% | 0.294 ±3% | 0.292 (0.99) ±3% | 0.298 (1.01) ±3% | 0.304 (1.04) ±2% | 0.303 (1.03) ±4% | 0.282 (0.96) ±1% | 0.283 (0.96) ±3% | 0.299 (1.02) ±4% | 0.285 (0.97) ±3% | 0.282 (0.96) ±7% |
| reuse1-11 | user | 0.104 (1.00) ±4% | 0.104 ±4% | 0.100 (0.96) ±8% | 0.100 (0.96) ±4% | 0.102 (0.98) ±2% | 0.102 (0.98) ±3% | 0.101 (0.97) ±2% | 0.097 (0.94) ±7% | 0.101 (0.97) ±3% | 0.112 (1.07) ±5% | 0.103 (0.99) ±8% |
| longbuild | user | 0.314 (0.99) ±1% | 0.318 ±2% | 0.329 (1.03) ±2% | 0.213 (0.67) ±6% | 0.212 (0.67) ±3% | 0.213 (0.67) ±3% | 0.215 (0.68) ±4% | 0.208 (0.65) ±6% | 0.217 (0.68) ±3% | 0.216 (0.68) ±4% | 0.210 (0.66) ±5% |
| heapbytes | user | 0.325 (0.99) ±1% | 0.327 ±3% | 0.187 (0.57) ±4% | 0.186 (0.57) ±3% | 0.185 (0.57) ±4% | 0.183 (0.56) ±3% | 0.185 (0.57) ±1% | 0.170 (0.52) ±1% | 0.186 (0.57) ±2% | 0.183 (0.56) ±3% | 0.184 (0.56) ±4% |
| escaped | user | 0.177 (0.96) ±2% | 0.185 ±5% | 0.182 (0.98) ±3% | 0.133 (0.72) ±2% | 0.129 (0.70) ±5% | 0.131 (0.71) ±11% | 0.135 (0.73) ±4% | 0.128 (0.69) ±3% | 0.135 (0.73) ±2% | 0.134 (0.73) ±4% | 0.135 (0.73) ±3% |
| uniform1-30 | user | 0.128 (0.74) ±5% | 0.172 ±2% | 0.165 (0.96) ±3% | 0.168 (0.98) ±3% | 0.173 (1.00) ±5% | 0.172 (1.00) ±4% | 0.163 (0.95) ±8% | 0.157 (0.91) ±4% | 0.169 (0.98) ±4% | 0.161 (0.93) ±5% | 0.163 (0.94) ±1% |
| idents | user | 0.158 (1.34) ±4% | 0.119 ±7% | 0.114 (0.96) ±1% | 0.115 (0.97) ±5% | 0.113 (0.96) ±6% | 0.115 (0.97) ±6% | 0.115 (0.97) ±7% | 0.115 (0.97) ±2% | 0.116 (0.98) ±5% | 0.113 (0.95) ±10% | 0.113 (0.96) ±5% |
| qualified | user | 0.216 (0.81) ±1% | 0.265 ±3% | 0.277 (1.05) ±2% | 0.271 (1.02) ±3% | 0.271 (1.02) ±2% | 0.273 (1.03) ±3% | 0.258 (0.97) ±3% | 0.256 (0.96) ±1% | 0.272 (1.03) ±2% | 0.271 (1.02) ±2% | 0.262 (0.99) ±3% |
| lines20-80 | user | 0.383 (0.86) ±2% | 0.446 ±3% | 0.444 (1.00) ±1% | 0.451 (1.01) ±2% | 0.455 (1.02) ±3% | 0.460 (1.03) ±2% | 0.421 (0.95) ±2% | 0.424 (0.95) ±2% | 0.451 (1.01) ±1% | 0.424 (0.95) ±2% | 0.419 (0.94) ±4% |
| paths20-80 | user | 0.429 (0.90) ±1% | 0.479 ±2% | 0.477 (1.00) ±1% | 0.482 (1.01) ±2% | 0.490 (1.02) ±2% | 0.493 (1.03) ±2% | 0.460 (0.96) ±1% | 0.461 (0.96) ±2% | 0.480 (1.00) ±2% | 0.458 (0.96) ±10% | 0.451 (0.94) ±2% |
| vec1M-uniform | user | 0.194 (0.72) ±14% | 0.270 ±9% | 0.289 (1.07) ±5% | 0.290 (1.07) ±8% | 0.282 (1.04) ±11% | 0.275 (1.02) ±9% | 0.287 (1.06) ±6% | 0.268 (0.99) ±9% | 0.283 (1.05) ±9% | 0.257 (0.95) ±8% | 0.252 (0.93) ±9% |
| vec1M-uniform | fill | 0.018 (0.89) ±6% | 0.021 ±4% | 0.021 (1.04) ±5% | 0.018 (0.89) ±5% | 0.019 (0.92) ±11% | 0.017 (0.84) ±5% | 0.018 (0.89) ±3% | 0.018 (0.87) ±4% | 0.019 (0.91) ±17% | 0.018 (0.87) ±14% | 0.018 (0.85) ±35% |
| vec1M-uniform | traverse | 0.035 (0.66) ±2% | 0.052 ±15% | 0.053 (1.01) ±21% | 0.053 (1.01) ±4% | 0.054 (1.04) ±7% | 0.052 (0.99) ±6% | 0.052 (0.99) ±4% | 0.052 (1.00) ±9% | 0.054 (1.03) ±10% | 0.040 (0.76) ±12% | 0.043 (0.83) ±12% |
| vec1M-uniform | sort | 0.160 (0.92) ±6% | 0.174 ±8% | 0.181 (1.04) ±4% | 0.179 (1.03) ±5% | 0.175 (1.00) ±5% | 0.177 (1.02) ±5% | 0.177 (1.01) ±4% | 0.171 (0.98) ±5% | 0.179 (1.03) ±5% | 0.175 (1.01) ±3% | 0.175 (1.01) ±5% |
| vec1M-uniform | free | 0.002 (0.08) ±8% | 0.030 ±15% | 0.030 (0.98) ±8% | 0.030 (0.99) ±20% | 0.029 (0.96) ±8% | 0.025 (0.84) ±12% | 0.031 (1.01) ±9% | 0.029 (0.94) ±9% | 0.030 (0.98) ±12% | 0.033 (1.08) ±9% | 0.028 (0.92) ±18% |
| vec1M-idents | user | 0.210 (1.06) ±15% | 0.199 ±8% | 0.210 (1.06) ±7% | 0.196 (0.99) ±6% | 0.208 (1.05) ±6% | 0.204 (1.02) ±7% | 0.203 (1.02) ±8% | 0.205 (1.03) ±9% | 0.213 (1.07) ±7% | 0.186 (0.93) ±6% | 0.192 (0.96) ±4% |
| vec1M-idents | fill | 0.017 (0.98) ±19% | 0.017 ±23% | 0.016 (0.95) ±11% | 0.012 (0.72) ±4% | 0.012 (0.72) ±26% | 0.012 (0.72) ±7% | 0.012 (0.72) ±6% | 0.012 (0.72) ±29% | 0.012 (0.72) ±6% | 0.011 (0.66) ±10% | 0.012 (0.68) ±9% |
| vec1M-idents | traverse | 0.035 (1.17) ±5% | 0.029 ±6% | 0.029 (0.99) ±17% | 0.029 (0.98) ±9% | 0.030 (1.01) ±4% | 0.029 (0.99) ±4% | 0.030 (1.03) ±17% | 0.030 (1.03) ±11% | 0.029 (0.99) ±14% | 0.023 (0.78) ±8% | 0.022 (0.75) ±14% |
| vec1M-idents | sort | 0.166 (1.03) ±9% | 0.161 ±5% | 0.161 (1.00) ±4% | 0.162 (1.01) ±3% | 0.170 (1.06) ±6% | 0.165 (1.03) ±5% | 0.167 (1.04) ±4% | 0.165 (1.03) ±4% | 0.167 (1.04) ±5% | 0.159 (0.99) ±3% | 0.159 (0.99) ±5% |
| vec1M-idents | free | 0.002 (0.92) ±8% | 0.003 ±6% | 0.003 (1.00) ±13% | 0.003 (1.08) ±14% | 0.003 (1.00) ±12% | 0.003 (0.96) ±8% | 0.003 (0.96) ±14% | 0.003 (0.96) ±8% | 0.003 (1.00) ±10% | 0.006 (2.15) ±15% | 0.002 (0.73) ±26% |
| vec1M-lines | user | 0.440 (0.93) ±7% | 0.471 ±7% | 0.467 (0.99) ±9% | 0.481 (1.02) ±8% | 0.483 (1.02) ±9% | 0.454 (0.96) ±6% | 0.472 (1.00) ±10% | 0.469 (1.00) ±11% | 0.476 (1.01) ±7% | 0.475 (1.01) ±8% | 0.469 (1.00) ±7% |
| vec1M-lines | fill | 0.039 (0.85) ±6% | 0.047 ±5% | 0.048 (1.02) ±5% | 0.046 (0.98) ±4% | 0.047 (1.00) ±5% | 0.044 (0.95) ±4% | 0.044 (0.95) ±9% | 0.045 (0.97) ±8% | 0.047 (1.00) ±9% | 0.045 (0.96) ±4% | 0.044 (0.95) ±4% |
| vec1M-lines | traverse | 0.118 (0.93) ±11% | 0.127 ±16% | 0.128 (1.01) ±16% | 0.129 (1.02) ±16% | 0.127 (1.00) ±10% | 0.114 (0.90) ±3% | 0.123 (0.97) ±5% | 0.127 (1.00) ±14% | 0.125 (0.98) ±6% | 0.120 (0.94) ±9% | 0.121 (0.95) ±7% |
| vec1M-lines | sort | 0.254 (0.98) ±6% | 0.260 ±8% | 0.266 (1.02) ±6% | 0.261 (1.00) ±9% | 0.257 (0.99) ±6% | 0.255 (0.98) ±12% | 0.255 (0.98) ±10% | 0.261 (1.01) ±10% | 0.249 (0.96) ±5% | 0.257 (0.99) ±5% | 0.244 (0.94) ±10% |
| vec1M-lines | free | 0.022 (0.64) ±13% | 0.034 ±13% | 0.034 (0.99) ±7% | 0.032 (0.94) ±18% | 0.031 (0.91) ±13% | 0.032 (0.93) ±6% | 0.030 (0.89) ±17% | 0.031 (0.90) ±10% | 0.031 (0.91) ±11% | 0.036 (1.06) ±9% | 0.031 (0.91) ±4% |
| arena1-30 | user |  | 0.150 ±3% | 0.135 (0.90) ±4% | 0.121 (0.81) ±6% | 0.121 (0.81) ±6% | 0.121 (0.81) ±3% | 0.123 (0.82) ±8% | 0.114 (0.76) ±4% | 0.120 (0.80) ±6% | 0.338 (2.26) ±4% | 0.156 (1.04) ±3% |
| arena3x1-12 | user |  | 0.266 ±5% | 0.258 (0.97) ±6% | 0.250 (0.94) ±4% | 0.252 (0.95) ±4% | 0.247 (0.93) ±4% | 0.249 (0.93) ±2% | 0.240 (0.90) ±3% | 0.242 (0.91) ±6% | 0.469 (1.76) ±2% | 0.271 (1.02) ±3% |
| mem1-words | fill | 0.021 (1.41) ±16% | 0.015 ±22% | 0.015 (0.99) ±31% | 0.014 (0.92) ±19% | 0.014 (0.95) ±17% | 0.014 (0.93) ±8% | 0.014 (0.93) ±9% | 0.014 (0.95) ±17% | 0.014 (0.91) ±5% | 0.013 (0.87) ±21% | 0.014 (0.90) ±28% |
| mem1-lines | fill | 0.040 (0.88) ±2% | 0.046 ±7% | 0.046 (1.02) ±12% | 0.046 (1.01) ±5% | 0.047 (1.03) ±6% | 0.046 (1.01) ±6% | 0.044 (0.95) ±4% | 0.045 (0.98) ±5% | 0.046 (1.01) ±9% | 0.044 (0.96) ±6% | 0.044 (0.96) ±4% |
| mem8-lines | fill | 0.062 (0.83) ±3% | 0.074 ±4% | 0.077 (1.03) ±9% | 0.074 (0.99) ±2% | 0.071 (0.96) ±5% | 0.075 (1.01) ±3% | 0.071 (0.96) ±3% | 0.071 (0.96) ±1% | 0.074 (1.00) ±4% | 0.071 (0.95) ±3% | 0.070 (0.94) ±1% |
| memr-lines | fill | 0.036 (0.86) ±2% | 0.042 ±2% | 0.042 (1.00) ±4% | 0.041 (0.99) ±4% | 0.042 (0.99) ±5% | 0.043 (1.04) ±3% | 0.040 (0.95) ±2% | 0.041 (0.98) ±4% | 0.041 (0.97) ±6% | 0.039 (0.92) ±6% | 0.038 (0.91) ±3% |
| mem1-paths | fill | 0.046 (0.92) ±2% | 0.050 ±16% | 0.050 (1.01) ±6% | 0.050 (0.99) ±3% | 0.050 (1.00) ±4% | 0.051 (1.02) ±4% | 0.047 (0.94) ±1% | 0.048 (0.96) ±4% | 0.049 (0.99) ±5% | 0.048 (0.96) ±7% | 0.047 (0.95) ±7% |
| mem8-paths | fill | 0.069 (0.81) ±9% | 0.084 ±11% | 0.084 (1.00) ±10% | 0.082 (0.97) ±2% | 0.076 (0.90) ±3% | 0.084 (1.00) ±3% | 0.079 (0.93) ±5% | 0.079 (0.94) ±2% | 0.083 (0.98) ±4% | 0.079 (0.93) ±6% | 0.076 (0.91) ±6% |

### clang 18, `-O2 -flto`

| row | metric | start | cur | ap3b | ap6 | gr6 | gr15_6 | dm6 | nt6 | zp6 | l24c | l24n |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| once1-21 | user | 0.113 (1.09) ±4% | 0.103 ±5% | 0.103 (0.99) ±9% | 0.114 (1.10) ±3% | 0.113 (1.10) ±4% | 0.113 (1.09) ±10% | 0.114 (1.10) ±5% | 0.114 (1.11) ±5% | 0.114 (1.11) ±7% | 0.120 (1.16) ±7% | 0.119 (1.15) ±2% |
| bytes1-21 | user | 0.229 (2.30) ±5% | 0.100 ±8% | 0.087 (0.87) ±11% | 0.087 (0.88) ±7% | 0.087 (0.88) ±3% | 0.088 (0.88) ±8% | 0.088 (0.89) ±8% | 0.089 (0.89) ±7% | 0.090 (0.91) ±4% | 0.102 (1.02) ±6% | 0.090 (0.90) ±8% |
| three1-7 | user | 0.210 (1.25) ±6% | 0.168 ±5% | 0.140 (0.83) ±7% | 0.147 (0.87) ±8% | 0.153 (0.91) ±8% | 0.153 (0.91) ±9% | 0.147 (0.88) ±7% | 0.145 (0.86) ±12% | 0.148 (0.88) ±3% | 0.152 (0.90) ±6% | 0.152 (0.91) ±8% |
| three1-12 | user | 0.273 (1.01) ±3% | 0.270 ±3% | 0.259 (0.96) ±7% | 0.266 (0.99) ±8% | 0.267 (0.99) ±2% | 0.275 (1.02) ±4% | 0.275 (1.02) ±5% | 0.247 (0.91) ±6% | 0.263 (0.97) ±3% | 0.275 (1.02) ±5% | 0.272 (1.01) ±3% |
| reuse1-11 | user | 0.145 (1.44) ±6% | 0.100 ±8% | 0.098 (0.97) ±8% | 0.102 (1.02) ±4% | 0.105 (1.05) ±9% | 0.104 (1.04) ±8% | 0.107 (1.06) ±4% | 0.096 (0.96) ±9% | 0.103 (1.03) ±3% | 0.116 (1.15) ±8% | 0.098 (0.98) ±5% |
| longbuild | user | 0.357 (1.06) ±5% | 0.336 ±9% | 0.238 (0.71) ±11% | 0.227 (0.67) ±7% | 0.221 (0.66) ±7% | 0.244 (0.73) ±11% | 0.215 (0.64) ±6% | 0.234 (0.70) ±8% | 0.219 (0.65) ±8% | 0.217 (0.65) ±9% | 0.211 (0.63) ±10% |
| heapbytes | user | 0.368 (1.12) ±5% | 0.328 ±5% | 0.182 (0.55) ±9% | 0.182 (0.56) ±9% | 0.183 (0.56) ±6% | 0.182 (0.55) ±6% | 0.182 (0.56) ±7% | 0.174 (0.53) ±5% | 0.182 (0.56) ±8% | 0.186 (0.57) ±10% | 0.190 (0.58) ±8% |
| escaped | user | 0.189 (0.95) ±10% | 0.198 ±7% | 0.183 (0.92) ±7% | 0.128 (0.65) ±8% | 0.132 (0.67) ±11% | 0.125 (0.63) ±8% | 0.129 (0.65) ±4% | 0.181 (0.91) ±6% | 0.129 (0.65) ±7% | 0.135 (0.68) ±6% | 0.127 (0.64) ±9% |
| uniform1-30 | user | 0.116 (0.67) ±3% | 0.174 ±4% | 0.164 (0.95) ±7% | 0.168 (0.97) ±6% | 0.170 (0.98) ±4% | 0.171 (0.98) ±4% | 0.154 (0.89) ±4% | 0.157 (0.90) ±9% | 0.170 (0.98) ±4% | 0.161 (0.92) ±7% | 0.150 (0.86) ±7% |
| idents | user | 0.147 (0.98) ±9% | 0.149 ±9% | 0.146 (0.98) ±7% | 0.145 (0.97) ±6% | 0.144 (0.97) ±8% | 0.145 (0.97) ±7% | 0.104 (0.70) ±3% | 0.142 (0.95) ±8% | 0.144 (0.96) ±5% | 0.108 (0.73) ±8% | 0.112 (0.75) ±6% |
| qualified | user | 0.287 (0.93) ±5% | 0.308 ±4% | 0.333 (1.08) ±5% | 0.337 (1.09) ±3% | 0.324 (1.05) ±5% | 0.331 (1.08) ±5% | 0.266 (0.87) ±5% | 0.320 (1.04) ±5% | 0.335 (1.09) ±5% | 0.261 (0.85) ±6% | 0.267 (0.87) ±5% |
| lines20-80 | user | 0.273 (0.79) ±4% | 0.345 ±7% | 0.324 (0.94) ±6% | 0.331 (0.96) ±8% | 0.335 (0.97) ±6% | 0.343 (0.99) ±8% | 0.407 (1.18) ±5% | 0.304 (0.88) ±8% | 0.334 (0.97) ±9% | 0.416 (1.20) ±5% | 0.389 (1.13) ±5% |
| paths20-80 | user | 0.296 (0.76) ±9% | 0.389 ±7% | 0.368 (0.95) ±7% | 0.369 (0.95) ±7% | 0.380 (0.98) ±7% | 0.372 (0.96) ±5% | 0.436 (1.12) ±4% | 0.356 (0.92) ±4% | 0.386 (0.99) ±7% | 0.454 (1.17) ±8% | 0.414 (1.06) ±4% |
| vec1M-uniform | user | 0.197 (0.65) ±12% | 0.302 ±13% | 0.306 (1.02) ±14% | 0.293 (0.97) ±10% | 0.301 (1.00) ±7% | 0.286 (0.95) ±5% | 0.299 (0.99) ±7% | 0.301 (1.00) ±6% | 0.302 (1.00) ±12% | 0.294 (0.98) ±9% | 0.292 (0.97) ±10% |
| vec1M-uniform | fill | 0.018 (0.94) ±3% | 0.020 ±10% | 0.019 (0.99) ±54% | 0.019 (0.95) ±13% | 0.019 (0.98) ±8% | 0.017 (0.89) ±5% | 0.021 (1.07) ±11% | 0.018 (0.93) ±7% | 0.018 (0.94) ±15% | 0.021 (1.06) ±5% | 0.020 (1.02) ±8% |
| vec1M-uniform | traverse | 0.029 (0.49) ±14% | 0.059 ±17% | 0.062 (1.04) ±24% | 0.058 (0.97) ±18% | 0.056 (0.95) ±11% | 0.054 (0.92) ±6% | 0.057 (0.97) ±9% | 0.056 (0.95) ±12% | 0.056 (0.95) ±11% | 0.046 (0.78) ±17% | 0.045 (0.76) ±11% |
| vec1M-uniform | sort | 0.165 (0.87) ±7% | 0.189 ±13% | 0.191 (1.01) ±10% | 0.186 (0.98) ±7% | 0.187 (0.99) ±4% | 0.183 (0.97) ±9% | 0.192 (1.01) ±3% | 0.185 (0.98) ±7% | 0.189 (1.00) ±4% | 0.183 (0.97) ±8% | 0.194 (1.02) ±6% |
| vec1M-uniform | free | 0.003 (0.09) ±6% | 0.033 ±13% | 0.033 (0.99) ±12% | 0.032 (0.97) ±7% | 0.031 (0.95) ±10% | 0.029 (0.88) ±11% | 0.031 (0.94) ±11% | 0.032 (0.96) ±8% | 0.032 (0.98) ±6% | 0.034 (1.05) ±4% | 0.030 (0.93) ±9% |
| vec1M-idents | user | 0.209 (0.96) ±7% | 0.217 ±7% | 0.211 (0.97) ±6% | 0.209 (0.96) ±7% | 0.207 (0.96) ±10% | 0.201 (0.93) ±5% | 0.200 (0.92) ±7% | 0.212 (0.98) ±9% | 0.210 (0.97) ±6% | 0.204 (0.94) ±10% | 0.198 (0.91) ±8% |
| vec1M-idents | fill | 0.018 (1.05) ±5% | 0.017 ±13% | 0.017 (1.01) ±35% | 0.016 (0.95) ±3% | 0.016 (0.95) ±37% | 0.016 (0.95) ±7% | 0.017 (0.98) ±5% | 0.017 (0.98) ±23% | 0.017 (0.99) ±7% | 0.016 (0.92) ±10% | 0.016 (0.93) ±40% |
| vec1M-idents | traverse | 0.031 (0.98) ±15% | 0.032 ±17% | 0.031 (0.98) ±12% | 0.031 (0.97) ±12% | 0.032 (1.00) ±8% | 0.031 (0.98) ±7% | 0.033 (1.04) ±11% | 0.032 (1.01) ±9% | 0.033 (1.02) ±9% | 0.024 (0.74) ±19% | 0.025 (0.79) ±5% |
| vec1M-idents | sort | 0.167 (1.00) ±6% | 0.166 ±7% | 0.165 (0.99) ±6% | 0.160 (0.96) ±7% | 0.166 (1.00) ±6% | 0.169 (1.01) ±2% | 0.164 (0.99) ±6% | 0.170 (1.02) ±7% | 0.167 (1.00) ±5% | 0.157 (0.94) ±9% | 0.160 (0.96) ±9% |
| vec1M-idents | free | 0.003 (1.19) ±11% | 0.003 ±7% | 0.003 (0.96) ±12% | 0.003 (1.00) ±13% | 0.003 (1.07) ±10% | 0.003 (1.00) ±17% | 0.003 (0.96) ±10% | 0.003 (1.04) ±13% | 0.003 (1.00) ±17% | 0.006 (2.07) ±11% | 0.002 (0.81) ±14% |
| vec1M-lines | user | 0.432 (0.88) ±7% | 0.491 ±5% | 0.482 (0.98) ±4% | 0.480 (0.98) ±10% | 0.492 (1.00) ±7% | 0.467 (0.95) ±7% | 0.483 (0.98) ±13% | 0.479 (0.98) ±5% | 0.490 (1.00) ±4% | 0.469 (0.96) ±6% | 0.466 (0.95) ±6% |
| vec1M-lines | fill | 0.041 (0.87) ±9% | 0.047 ±6% | 0.045 (0.96) ±6% | 0.045 (0.97) ±14% | 0.047 (1.00) ±5% | 0.044 (0.95) ±11% | 0.045 (0.97) ±6% | 0.044 (0.95) ±5% | 0.045 (0.95) ±6% | 0.047 (1.01) ±6% | 0.047 (1.01) ±3% |
| vec1M-lines | traverse | 0.122 (0.90) ±10% | 0.136 ±2% | 0.135 (0.99) ±7% | 0.134 (0.99) ±6% | 0.139 (1.02) ±6% | 0.126 (0.92) ±7% | 0.131 (0.96) ±11% | 0.138 (1.01) ±6% | 0.139 (1.02) ±5% | 0.125 (0.92) ±6% | 0.126 (0.93) ±8% |
| vec1M-lines | sort | 0.258 (1.01) ±5% | 0.256 ±2% | 0.259 (1.01) ±6% | 0.257 (1.00) ±5% | 0.258 (1.01) ±5% | 0.266 (1.04) ±6% | 0.252 (0.98) ±7% | 0.257 (1.00) ±6% | 0.256 (1.00) ±6% | 0.258 (1.01) ±6% | 0.249 (0.97) ±7% |
| vec1M-lines | free | 0.023 (0.70) ±13% | 0.033 ±6% | 0.033 (0.99) ±7% | 0.032 (0.98) ±7% | 0.032 (0.98) ±10% | 0.034 (1.04) ±7% | 0.032 (0.98) ±9% | 0.032 (0.97) ±4% | 0.032 (0.98) ±7% | 0.034 (1.04) ±4% | 0.031 (0.94) ±24% |
| arena1-30 | user |  | 0.113 ±2% | 0.115 (1.02) ±7% | 0.117 (1.04) ±5% | 0.114 (1.01) ±6% | 0.116 (1.02) ±6% | 0.119 (1.05) ±8% | 0.106 (0.94) ±3% | 0.115 (1.01) ±7% | 0.168 (1.48) ±6% | 0.162 (1.43) ±7% |
| arena3x1-12 | user |  | 0.266 ±5% | 0.245 (0.92) ±3% | 0.244 (0.92) ±7% | 0.250 (0.94) ±5% | 0.252 (0.94) ±5% | 0.249 (0.94) ±3% | 0.237 (0.89) ±5% | 0.251 (0.94) ±3% | 0.364 (1.36) ±3% | 0.291 (1.09) ±2% |
| mem1-words | fill | 0.023 (1.51) ±16% | 0.015 ±13% | 0.015 (0.98) ±45% | 0.015 (0.97) ±10% | 0.016 (1.03) ±19% | 0.016 (1.05) ±23% | 0.017 (1.11) ±43% | 0.015 (1.00) ±45% | 0.015 (1.01) ±11% | 0.013 (0.87) ±9% | 0.014 (0.93) ±29% |
| mem1-lines | fill | 0.039 (0.90) ±5% | 0.044 ±4% | 0.045 (1.02) ±19% | 0.045 (1.03) ±5% | 0.046 (1.05) ±28% | 0.044 (1.00) ±14% | 0.043 (0.98) ±6% | 0.042 (0.95) ±3% | 0.043 (0.98) ±3% | 0.044 (1.00) ±5% | 0.040 (0.91) ±4% |
| mem8-lines | fill | 0.080 (1.05) ±3% | 0.076 ±2% | 0.074 (0.98) ±5% | 0.069 (0.91) ±10% | 0.069 (0.91) ±3% | 0.070 (0.92) ±4% | 0.074 (0.97) ±2% | 0.066 (0.87) ±5% | 0.069 (0.91) ±9% | 0.072 (0.95) ±4% | 0.070 (0.93) ±3% |
| memr-lines | fill | 0.035 (0.87) ±5% | 0.041 ±3% | 0.041 (1.00) ±4% | 0.040 (0.99) ±6% | 0.042 (1.02) ±5% | 0.043 (1.06) ±12% | 0.041 (1.01) ±7% | 0.041 (1.01) ±6% | 0.041 (1.00) ±20% | 0.043 (1.07) ±8% | 0.037 (0.91) ±3% |
| mem1-paths | fill | 0.046 (0.96) ±6% | 0.048 ±11% | 0.049 (1.03) ±6% | 0.049 (1.03) ±6% | 0.048 (1.00) ±3% | 0.046 (0.98) ±10% | 0.047 (0.99) ±12% | 0.045 (0.95) ±21% | 0.048 (1.02) ±11% | 0.047 (0.98) ±10% | 0.044 (0.92) ±5% |
| mem8-paths | fill | 0.093 (1.10) ±13% | 0.085 ±15% | 0.084 (0.99) ±9% | 0.078 (0.92) ±8% | 0.077 (0.91) ±4% | 0.079 (0.93) ±6% | 0.082 (0.97) ±10% | 0.076 (0.90) ±9% | 0.078 (0.92) ±11% | 0.080 (0.94) ±8% | 0.079 (0.92) ±10% |

### gcc 13, `-O2 -flto`

| row | metric | start | cur | ap3b | ap6 | gr6 | gr15_6 | dm6 | nt6 | zp6 | l24c | l24n |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| once1-21 | user | 0.124 (1.23) ±9% | 0.100 ±12% | 0.101 (1.00) ±11% | 0.112 (1.11) ±6% | 0.115 (1.15) ±9% | 0.112 (1.12) ±5% | 0.116 (1.16) ±8% | 0.114 (1.13) ±2% | 0.113 (1.13) ±4% | 0.124 (1.24) ±4% | 0.116 (1.16) ±5% |
| bytes1-21 | user | 0.095 (0.70) ±13% | 0.135 ±5% | 0.099 (0.73) ±4% | 0.099 (0.73) ±13% | 0.097 (0.72) ±8% | 0.098 (0.72) ±6% | 0.098 (0.72) ±6% | 0.100 (0.74) ±9% | 0.099 (0.73) ±5% | 0.132 (0.98) ±5% | 0.121 (0.89) ±5% |
| three1-7 | user | 0.158 (1.13) ±11% | 0.139 ±8% | 0.164 (1.18) ±4% | 0.136 (0.97) ±6% | 0.139 (0.99) ±4% | 0.137 (0.99) ±5% | 0.137 (0.98) ±9% | 0.137 (0.98) ±5% | 0.136 (0.97) ±7% | 0.136 (0.97) ±9% | 0.135 (0.97) ±8% |
| three1-12 | user | 0.171 (0.64) ±7% | 0.267 ±10% | 0.277 (1.04) ±8% | 0.250 (0.94) ±7% | 0.253 (0.95) ±8% | 0.250 (0.94) ±6% | 0.229 (0.86) ±7% | 0.237 (0.89) ±3% | 0.247 (0.93) ±8% | 0.243 (0.91) ±5% | 0.237 (0.89) ±7% |
| reuse1-11 | user | 0.109 (1.06) ±5% | 0.103 ±5% | 0.109 (1.06) ±6% | 0.100 (0.97) ±8% | 0.100 (0.97) ±5% | 0.101 (0.98) ±7% | 0.103 (1.00) ±4% | 0.095 (0.92) ±9% | 0.104 (1.01) ±7% | 0.117 (1.14) ±2% | 0.101 (0.98) ±5% |
| longbuild | user | 0.322 (0.97) ±3% | 0.332 ±6% | 0.344 (1.04) ±6% | 0.215 (0.65) ±6% | 0.218 (0.66) ±8% | 0.217 (0.65) ±13% | 0.219 (0.66) ±5% | 0.207 (0.62) ±7% | 0.222 (0.67) ±7% | 0.220 (0.66) ±13% | 0.214 (0.64) ±6% |
| heapbytes | user | 0.332 (1.02) ±3% | 0.327 ±4% | 0.185 (0.57) ±5% | 0.187 (0.57) ±7% | 0.190 (0.58) ±4% | 0.185 (0.57) ±8% | 0.189 (0.58) ±7% | 0.171 (0.52) ±5% | 0.187 (0.57) ±6% | 0.184 (0.56) ±5% | 0.184 (0.56) ±6% |
| escaped | user | 0.183 (0.99) ±3% | 0.186 ±4% | 0.169 (0.91) ±2% | 0.135 (0.73) ±2% | 0.135 (0.73) ±3% | 0.136 (0.73) ±5% | 0.138 (0.74) ±10% | 0.126 (0.68) ±5% | 0.128 (0.69) ±3% | 0.135 (0.73) ±2% | 0.135 (0.73) ±2% |
| uniform1-30 | user | 0.068 (0.40) ±8% | 0.169 ±5% | 0.152 (0.89) ±5% | 0.152 (0.90) ±3% | 0.156 (0.92) ±4% | 0.154 (0.91) ±7% | 0.155 (0.91) ±4% | 0.144 (0.85) ±2% | 0.152 (0.89) ±5% | 0.156 (0.92) ±4% | 0.153 (0.90) ±4% |
| idents | user | 0.128 (1.12) ±7% | 0.114 ±6% | 0.115 (1.01) ±5% | 0.117 (1.02) ±5% | 0.116 (1.02) ±5% | 0.116 (1.01) ±4% | 0.117 (1.02) ±4% | 0.118 (1.03) ±5% | 0.117 (1.02) ±7% | 0.115 (1.01) ±5% | 0.114 (1.00) ±5% |
| qualified | user | 0.212 (0.82) ±1% | 0.259 ±2% | 0.268 (1.03) ±3% | 0.254 (0.98) ±3% | 0.257 (0.99) ±1% | 0.258 (1.00) ±1% | 0.252 (0.97) ±3% | 0.257 (0.99) ±2% | 0.255 (0.98) ±3% | 0.263 (1.02) ±1% | 0.250 (0.96) ±3% |
| lines20-80 | user | 0.348 (0.82) ±1% | 0.426 ±1% | 0.387 (0.91) ±4% | 0.390 (0.91) ±1% | 0.397 (0.93) ±3% | 0.396 (0.93) ±2% | 0.398 (0.94) ±2% | 0.364 (0.85) ±2% | 0.391 (0.92) ±1% | 0.390 (0.92) ±2% | 0.389 (0.91) ±2% |
| paths20-80 | user | 0.399 (0.88) ±2% | 0.455 ±1% | 0.418 (0.92) ±1% | 0.417 (0.92) ±2% | 0.428 (0.94) ±2% | 0.429 (0.94) ±1% | 0.430 (0.94) ±2% | 0.394 (0.87) ±1% | 0.421 (0.93) ±2% | 0.419 (0.92) ±2% | 0.419 (0.92) ±2% |
| vec1M-uniform | user | 0.182 (0.60) ±7% | 0.302 ±10% | 0.282 (0.93) ±6% | 0.287 (0.95) ±9% | 0.299 (0.99) ±10% | 0.285 (0.95) ±7% | 0.300 (0.99) ±10% | 0.303 (1.00) ±11% | 0.287 (0.95) ±8% | 0.280 (0.93) ±5% | 0.276 (0.91) ±11% |
| vec1M-uniform | fill | 0.017 (0.86) ±18% | 0.019 ±8% | 0.020 (1.04) ±17% | 0.018 (0.96) ±9% | 0.017 (0.91) ±7% | 0.016 (0.83) ±4% | 0.017 (0.90) ±24% | 0.018 (0.94) ±8% | 0.018 (0.96) ±8% | 0.016 (0.84) ±5% | 0.016 (0.83) ±6% |
| vec1M-uniform | traverse | 0.030 (0.50) ±5% | 0.060 ±9% | 0.053 (0.88) ±14% | 0.055 (0.91) ±10% | 0.059 (0.98) ±7% | 0.051 (0.85) ±14% | 0.055 (0.91) ±12% | 0.059 (0.97) ±10% | 0.056 (0.93) ±9% | 0.044 (0.73) ±11% | 0.045 (0.74) ±11% |
| vec1M-uniform | sort | 0.158 (0.86) ±7% | 0.184 ±4% | 0.181 (0.99) ±5% | 0.180 (0.98) ±7% | 0.179 (0.97) ±6% | 0.179 (0.97) ±4% | 0.186 (1.01) ±5% | 0.182 (0.99) ±5% | 0.189 (1.02) ±4% | 0.179 (0.97) ±4% | 0.177 (0.96) ±5% |
| vec1M-uniform | free | 0.002 (0.07) ±22% | 0.031 ±8% | 0.032 (1.02) ±5% | 0.031 (0.98) ±3% | 0.031 (1.01) ±12% | 0.026 (0.84) ±16% | 0.032 (1.03) ±11% | 0.032 (1.03) ±11% | 0.030 (0.97) ±6% | 0.032 (1.03) ±12% | 0.032 (1.03) ±5% |
| vec1M-idents | user | 0.212 (1.03) ±3% | 0.206 ±7% | 0.217 (1.05) ±11% | 0.208 (1.01) ±5% | 0.203 (0.99) ±9% | 0.205 (0.99) ±5% | 0.202 (0.98) ±7% | 0.208 (1.01) ±7% | 0.207 (1.00) ±6% | 0.198 (0.96) ±8% | 0.187 (0.91) ±12% |
| vec1M-idents | fill | 0.016 (0.93) ±11% | 0.017 ±5% | 0.017 (0.97) ±30% | 0.012 (0.71) ±9% | 0.013 (0.72) ±6% | 0.012 (0.71) ±6% | 0.012 (0.70) ±11% | 0.013 (0.72) ±11% | 0.013 (0.72) ±4% | 0.012 (0.68) ±15% | 0.011 (0.66) ±7% |
| vec1M-idents | traverse | 0.029 (0.90) ±9% | 0.032 ±13% | 0.031 (0.97) ±10% | 0.030 (0.94) ±13% | 0.030 (0.93) ±9% | 0.031 (0.95) ±10% | 0.033 (1.02) ±17% | 0.032 (0.98) ±18% | 0.031 (0.95) ±9% | 0.024 (0.74) ±76% | 0.023 (0.70) ±18% |
| vec1M-idents | sort | 0.164 (0.96) ±4% | 0.170 ±7% | 0.163 (0.96) ±6% | 0.169 (0.99) ±5% | 0.163 (0.95) ±4% | 0.167 (0.98) ±4% | 0.163 (0.95) ±5% | 0.167 (0.98) ±9% | 0.163 (0.96) ±5% | 0.164 (0.96) ±8% | 0.156 (0.92) ±6% |
| vec1M-idents | free | 0.002 (0.92) ±4% | 0.003 ±4% | 0.003 (1.00) ±6% | 0.003 (1.04) ±13% | 0.003 (1.00) ±12% | 0.003 (1.00) ±6% | 0.003 (1.00) ±8% | 0.003 (1.00) ±8% | 0.003 (1.00) ±17% | 0.006 (2.38) ±11% | 0.002 (0.88) ±26% |
| vec1M-lines | user | 0.440 (0.85) ±8% | 0.517 ±3% | 0.518 (1.00) ±7% | 0.499 (0.96) ±5% | 0.508 (0.98) ±9% | 0.507 (0.98) ±7% | 0.490 (0.95) ±5% | 0.501 (0.97) ±6% | 0.499 (0.97) ±8% | 0.501 (0.97) ±11% | 0.494 (0.96) ±5% |
| vec1M-lines | fill | 0.038 (0.86) ±36% | 0.045 ±11% | 0.043 (0.97) ±12% | 0.042 (0.94) ±22% | 0.043 (0.97) ±12% | 0.042 (0.94) ±7% | 0.044 (0.98) ±15% | 0.042 (0.95) ±20% | 0.043 (0.95) ±10% | 0.041 (0.91) ±14% | 0.040 (0.90) ±13% |
| vec1M-lines | traverse | 0.122 (0.90) ±6% | 0.135 ±8% | 0.142 (1.06) ±11% | 0.135 (1.00) ±7% | 0.135 (1.00) ±15% | 0.126 (0.94) ±7% | 0.132 (0.98) ±4% | 0.136 (1.01) ±10% | 0.134 (1.00) ±10% | 0.130 (0.96) ±4% | 0.126 (0.94) ±11% |
| vec1M-lines | sort | 0.257 (0.97) ±8% | 0.264 ±8% | 0.263 (1.00) ±7% | 0.270 (1.02) ±7% | 0.280 (1.06) ±9% | 0.285 (1.08) ±11% | 0.274 (1.04) ±6% | 0.271 (1.03) ±7% | 0.271 (1.03) ±10% | 0.271 (1.03) ±8% | 0.266 (1.01) ±6% |
| vec1M-lines | free | 0.024 (0.75) ±8% | 0.032 ±12% | 0.032 (1.01) ±12% | 0.032 (1.01) ±8% | 0.035 (1.10) ±10% | 0.035 (1.08) ±17% | 0.032 (0.99) ±7% | 0.033 (1.03) ±8% | 0.034 (1.05) ±8% | 0.032 (1.00) ±8% | 0.032 (0.99) ±4% |
| arena1-30 | user |  | 0.128 ±9% | 0.120 (0.94) ±9% | 0.116 (0.91) ±80% | 0.123 (0.96) ±14% | 0.125 (0.98) ±9% | 0.104 (0.82) ±11% | 0.102 (0.80) ±15% | 0.116 (0.90) ±9% | 0.415 (3.24) ±11% | 0.169 (1.32) ±6% |
| arena3x1-12 | user |  | 0.242 ±9% | 0.227 (0.94) ±11% | 0.233 (0.96) ±24% | 0.236 (0.98) ±14% | 0.232 (0.96) ±12% | 0.235 (0.97) ±10% | 0.223 (0.92) ±10% | 0.231 (0.96) ±13% | 0.602 (2.49) ±15% | 0.286 (1.18) ±5% |
| mem1-words | fill | 0.018 (1.13) ±39% | 0.016 ±25% | 0.015 (0.96) ±20% | 0.015 (0.99) ±15% | 0.016 (1.01) ±19% | 0.014 (0.91) ±29% | 0.015 (0.94) ±25% | 0.015 (0.93) ±36% | 0.014 (0.92) ±9% | 0.013 (0.85) ±10% | 0.014 (0.88) ±7% |
| mem1-lines | fill | 0.040 (0.88) ±9% | 0.045 ±14% | 0.047 (1.05) ±8% | 0.046 (1.04) ±8% | 0.049 (1.10) ±6% | 0.045 (1.00) ±5% | 0.046 (1.03) ±9% | 0.045 (1.01) ±9% | 0.047 (1.06) ±5% | 0.046 (1.03) ±9% | 0.044 (0.99) ±10% |
| mem8-lines | fill | 0.064 (0.84) ±6% | 0.076 ±8% | 0.076 (1.00) ±8% | 0.074 (0.97) ±3% | 0.070 (0.92) ±4% | 0.072 (0.95) ±5% | 0.074 (0.97) ±9% | 0.072 (0.95) ±10% | 0.074 (0.97) ±12% | 0.073 (0.97) ±9% | 0.071 (0.93) ±11% |
| memr-lines | fill | 0.039 (0.88) ±11% | 0.044 ±13% | 0.042 (0.95) ±10% | 0.042 (0.95) ±10% | 0.042 (0.95) ±11% | 0.042 (0.94) ±5% | 0.040 (0.91) ±9% | 0.042 (0.94) ±5% | 0.041 (0.92) ±19% | 0.040 (0.91) ±12% | 0.038 (0.86) ±17% |
| mem1-paths | fill | 0.047 (0.99) ±11% | 0.047 ±5% | 0.052 (1.10) ±6% | 0.050 (1.06) ±8% | 0.050 (1.07) ±5% | 0.051 (1.08) ±10% | 0.049 (1.04) ±3% | 0.050 (1.06) ±13% | 0.050 (1.07) ±43% | 0.048 (1.02) ±10% | 0.046 (0.99) ±9% |
| mem8-paths | fill | 0.072 (0.90) ±12% | 0.080 ±6% | 0.085 (1.06) ±6% | 0.081 (1.02) ±8% | 0.074 (0.93) ±18% | 0.080 (1.01) ±8% | 0.081 (1.02) ±5% | 0.085 (1.07) ±7% | 0.084 (1.05) ±10% | 0.080 (0.99) ±12% | 0.079 (0.99) ±6% |

The first matrix is in `R/results/tables/main-<config>.md`.

