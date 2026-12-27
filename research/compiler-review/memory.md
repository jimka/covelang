# Memory of the Cove compiler

Measured 2026-12-26 on the tree at `5020acce`, release build, 24 threads, WSL2, LLVM 20 as shared libraries.

**How.** Process trees were sampled every 10 ms from `/proc/*/smaps_rollup` (PSS, so shared pages count once). Cove's own heap was recorded by an `LD_PRELOAD` malloc recorder: exact live bytes, stacks sampled every 8 to 16 KB. Stage marks, a counter of every AST and header record, and the prototypes below were added to a private copy with symbols. Times are `perf stat` task-clock under the exclusive lock. "MB" is MiB.

**Programs.** `hello`: 7 lines, imports `std::io`. `mid`: five of std's test files (3,800 lines) with what they import. `std`: all of `tests/std`, 118 modules, 102,080 lines (about 30,000 of them code), 300,342 tokens.

## 1. What the peak is

Highest RSS of one process; for builds, highest PSS of the whole tree.

| Case | Cold cache | Warm cache |
|---|---|---|
| 3-line file without imports, `check` | 85 | 80 |
| hello, `check` | 120 | 96 |
| hello, `check --index` | not measured | 105 |
| hello, `build` (tree) | not measured | 215 (cove 48, 9 clangs 167) |
| hello with an unknown name, `check` (tree) | 203 (check 60, forked reader of std's names 143) | 64 |
| mid, `check --index --tests` | 150 (std's headers partly cached) | 128 |
| std, `check --tests` | not measured | 234 |
| std, `check --index --tests` | 361 | 286 |
| std, `check --release --tests` | 309 | not measured |
| std, `query def` (tree) | not measured | 322 (child 305, parent 17) |
| std, `test`, all C files compiled (tree) | not measured | 605 to 687 (cove 175 to 186, 18 to 22 clangs 418 to 512) |
| std, `test --release` (tree) | 828 | 728 (cove 174, 22 clangs 554) |
| the same at the end of the LTO link (tree) | | 606 (`ld` alone up to 394 RSS, cove about 175) |
| std, `test`, nothing to compile (tree) | | 192 |

### Stages: `std`, `check --index --tests`, warm

| After | Cove heap live | RSS | What the stage added |
|---|---|---|---|
| loading, C command | 7.5 | 84 | 66 of file pages and about 10 of relocations: libclang and libLLVM. Source text 4.9 |
| lexing | 27 | 99 | tokens 19.4 (13.7 used, the rest vector growth) |
| C headers | 62 | 134 | 35: names, tags, contexts |
| declarations, collection | 76 | 147 | 14 |
| bodies | 147 | 218 | **71: the AST** |
| resolution, checks | 153 | 226 | 6 |
| C printed | 163 | 234 | 10; 7 freed at once |
| index, each module | 218, peak 225 | 281, peak 288 | **62: lines held to be sorted** |
| index written | 164 | 278 | |
| `generate_c` returns | 152 | 278 | the reader frees 11.5 |

Nothing but the reader and the index is freed before the process ends. `run_program` leaks the Program on purpose (`src/main.cpp:1396`), which is right for `check`.

Cold, the same run peaks 75 higher. About 24 is the last question's libclang unit with its preamble, kept until the reader is destroyed after the index. The rest is mostly free heap that libclang's parses left (48 at the end of the checks).

### libclang

It is not a heap problem. A cold std run makes 357 parses, never more than two units alive at once: the C file and its macro probes, or the header read alone. The largest unit takes 18 MB. 99 header parses average 4.5 MB, 141 probe parses 5.1, 112 questions 2.4. A warm run makes 2 parses of 0.8 MB each. What libclang costs a warm run is being loaded: finding 2.

## 2. Cove's records in `std`

| Record | Count | Size | MB |
|---|---|---|---|
| `Expr` | 109,539 | 384 | 40.1, plus 6.6 behind it |
| `Token` | 300,342 | 48 | 13.7 used, 19.4 allocated |
| `Type` | 24,579 | 360 | 8.4 |
| `CName` with its map node | 20,251 | 336 / 400 | 7.7, plus 4.5 of strings |
| `Stmt` | 22,178 | 344 | 7.3 |
| source text | 118 | | 4.9 |
| `Decl` | 9,490 | 488 | 4.4 |
| `Context::by_key` | 98 | | 3.6 |
| `DeclGroup` | 9,925 | 192 | 1.8 |
| `c_meanings` | 10,820 | 120 | 1.8, and about 8 once the index has asked |
| `c_differing` | 2,064 | 848 | 1.7 |
| `Initializer` | 19,507 | 80 | 1.5 |
| `Context::files` | 20,358 | | 1.4 |
| `debug_names` | 4,225 | | 1.5 |
| `Symbol` | 2,916 | 264 | 0.8 |
| `TagInfo`, fields | 794, 1,698 | 248, 200 | 0.6 |

Cost: about 1.5 KB of heap per source line, 5 KB per line of code; the AST alone is 236 bytes per token.

**Layout.** Padding is small (`Token` 7 bytes, `CName` about 40, `Decl` about 40). The waste is fields that are nearly always empty:

- `Expr` (384): `name` 168 bytes, used by 36.5%; `op` 32, 21%; `text` 32, 21%; `args` 24, 10%; `cond` 0.4%, `init` 1.1%, `type` 2.6%, 8 bytes each. `sem` is used by 99.6%.
- `NamePath` (168): `local` is six pointers of which at most one is set (48); two type-argument vectors (48) are used by 1.5% of expressions; its one segment is a separate heap block of 75 bytes.
- `Stmt` (344): `attrs`, `label`, `declared`, `elements`, `defers`, `temporaries`, `macro_answer` and `results_function` take 192 bytes. The most used of the seven counted, `elements`, is used by 3.5% (`results_function` was not counted).
- `Decl` (488): `static_local`, `static_name`, `unseen_paste` with its `via`, `cpu_sets`, `type_params` and `attrs` take 272 bytes. The most used, the static names, by 8%.

## 3. Findings, by value

### 1. Page faults of the heap are a sixth to a fifth of a check's time
- **Today:** 44,500 faults in `check --tests` of std, 60,800 with the index. The kernel gives the heap in 4 KB pages, at about 2.4 µs a fault here (WSL2).
- **Measured.** At start-up my prototype grows the heap once by `M_TOP_PAD` (512 MB, virtual only) and calls `madvise(MADV_HUGEPAGE)` on it. Same instructions:

| | Before | After |
|---|---|---|
| std `check --index --tests` | 959 to 969 ms | 808 to 812 ms (-16%) |
| std `check --tests` | 510 ms | 412 to 423 ms (-18%) |
| hello `check` | 54 to 56 ms | 47 ms (-14%) |

  The tunable `glibc.malloc.hugetlb=1`, with no code change, took the first from 996 to 743 ms in another session.
- **Memory:** 288 becomes 293 to 323 MB on std, depending on the pad; about the same on hello and mid. This trades memory for speed, which the user's order of goals allows.
- **Proposal:** a function of about 15 lines called first in `main`, left out under AddressSanitizer. It does nothing where huge pages are off.
- **Risk:** low to medium. The gain on native Linux is probably smaller, as faults cost less there: measure before deciding. The error rows' cap of 1 GiB of virtual memory still held with a 512 MB pad (one program tried). A cgroup with a tight limit sees the larger RSS.
- **Effort** small. **Confidence:** verified on this machine.

### 2. Every run loads libclang and libLLVM, also when the caches answer everything
- **Places:** `Makefile` (`LDLIBS … -lclang`), `reader_identity` (`src/sema/c_headers.cpp:5607`), `c_target` (`:5720`), `number_limits` (`:5695`).
- **Today:** loading costs 12 ms and 76 MB, even for `cove help` (66 of shared file pages, about 10 private). A warm check needs libclang for only three things: its version string, the target triple, and with `--index` the number limits.
- **Measured** with a stub libclang and the triple given: hello `check` 53.7 to 40.8 ms (-24%) and 82 to 24.5 MB RSS; std `check` 507 to 494 ms and 220 to 162 MB. No other libclang function was called.
- **Proposal:** load the library with `dlopen` at the first call that needs it. All uses are in `c_headers.cpp` and `c_headers.h`, 110 functions, so either a table of pointers or a shared object of that file. Keep the triple and limits in the header cache under the flags and `reader_identity`, and build that identity from the library file rather than from its version call.
- **Lines:** about +120 (estimate). **Risk** medium: the cache key must still change when the library does. **Effort** medium.
- **Decisions:** none broken; libclang still answers every C question.
- **Confidence:** the gain is verified, the design likely. With several checks at once the file pages are shared, so the saving per extra process is about 10 MB plus the time.

### 3. The whole program is kept while clang, the linker and the tests run
- **Places:** `test_project`, `build_project`, `build`, `build_and_run` (`src/main.cpp`), which call `compile_incrementally` with the Program alive.
- **Today:** cove holds 166 to 174 MB of private memory through the build: 25% of the peak of a debug build, 24 to 30% of a release build, and 29% at the end of the LTO link. After `generate_c`, only `debug_names`, `cpu_copies`, the tests' names and places, the link items (already in the command) and the watch list are read.
- **Measured:** freeing the AST, types, header records and impls, then `malloc_trim`, takes cove from 235 to 118 MB RSS (private 167 to 50) in 32 + 15 ms.

| std `test` | Before | After |
|---|---|---|
| `-j 12`, debug (tree) | 517 | 382 |
| default jobs, release (tree) | 728, 828 | 633 |
| end of the LTO link (tree) | 606 | 542 |

  My prototype left about 20 MB of token vectors, so a full release gives a little more. With default jobs the debug figure is noisy (605 to 687 before, 561 after).
- **Proposal:** `generate_c` returns a small `BuildOutput` with those facts, and the Program is destroyed before the compile, only when something is to be compiled, so a build with nothing to do pays nothing. This also states in a type what the later stages may read.
- **Lines** about +50 / -20 (estimate). **Risk** low. **Effort** small. The 47 ms are spent before the clangs start; starting them first would hide it.
- **Confidence:** verified.

### 4. The index makes the lines of a C declaration at every use of it
- **Place:** `Indexer::c_target` (`src/sema/index.cpp:2457`), called by `name_target` per use and by `private_c_names` per module.
- **Today:** each call adds `cdecl`, `doc`, `span`, `type` and `number` lines to `_sorted`. Of 271,600 lines 105,445 are duplicates, which `members` sorts and drops.
- **Measured** with a set of the `CName`s already written (4 lines): byte-identical index, 965 to 859 ms (-11%), 288 to 274 MB.
- **Risk** low, **effort** small, **confidence** verified. `c_place_target`'s other callers (tags, members) still repeat a few lines (4,037 duplicates left).
- **Further step (estimate):** the lines average 121 bytes, much of it absolute paths, each in a string with its own block. One text and a vector of offsets would save about 15 MB more.

### 5. `cove query` carries the index as whole strings, several times
- **Places:** `send_check`, `take_results`, `run_query` (`src/main.cpp:1499-1660`), `parse_index` (`src/sema/query.cpp:180`).
- **Today, std:** the child writes the 35 MB index to a string stream, copies it with `str()`, joins it to the results and writes a file, with the program still in memory: 338 MB against 286 for the same check. The parent peaks at 203 MB of heap for a one-line answer: a stream of 64, a copy of 35, `parse_index`'s own stream of 35, and records of about 60. `index.str().empty()` also copies all 35 MB in a loop over the builds.
- **Proposal:** the child streams the index to its file, with the counts and held diagnostics in a second one. The parent reads the file once, and `parse_index` and `Place::file` hold views of it.
- **Effect (estimate):** child about -50 MB, parent about -120. A project with both a program and tests runs two children side by side, so it saves twice.
- **Lines** about even. **Risk** low, **effort** small. **Confidence:** today's figures verified, the effect likely.

### 6. `Expr`, `Stmt` and `Decl` carry fields that nearly all nodes leave empty
- **Place:** `src/parse/ast.h`; the `static_assert` at line 1120 guards the size of `Expr` and `Type`.
- **What a byte costs, measured:** adding 128 bytes to `Expr` cost 13.6 MB of RSS and 3 to 5% of the time of `check` (495 to 515 ms), half of it page faults. Finding 1 would shrink that share.
- **Proposal,** with the existing `Rare<T>`:
    - `Expr::name` behind a pointer: about -9.7 MB after the cost of the names that exist;
    - `op` as a one-byte enum, `text` as a view of the source: about -4.9 (made nodes need a place for their text). The enum also replaces some of the 77 places that compare operator strings;
    - `cond`, `init` and `type` into `Rare`: about -1.8;
    - `LocalRef` as a kind and one pointer, 48 to 16 bytes: about -1.7;
    - the rare fields of `Stmt` and `Decl`: about -6.
- **Sum (estimate):** about 24 MB, 8% of the index's peak and 10% of the check's, and perhaps 5% of the time.
- **Risk** medium: 143 places read a `NamePath`'s fields directly, 124 read `op`. **Effort** medium to large. Do the `Stmt` and `Decl` part and `LocalRef` first; the `Expr` part pays best with the operator enum, for simplicity as much as for memory.
- **Confidence:** counts and slope verified, savings estimated.

### 7. Smaller ones
- **Every object's inputs are read and joined anew** (`input_digest`, `src/backend/cc.cpp:195`; `files_digest`, `src/support/source.cpp:253`). In a build of std's tests, 84 objects make cove read 114 MB from 652 files that hold 9.9. A digest per file, kept for the run, would do. It must be dropped after the compile, as it is read before and after. Likely a good part of the 166 ms that a `test` with nothing to compile takes beyond the check; I did not separate it from running the tests.
- **The question unit outlives its last question** (`HeaderReader::_question`). Disposing it once printing is done saves about 24 MB at the peak of a cold index (estimate). A question asked after that would only parse again.
- **`Token`** could be 20 to 24 bytes: a `Loc` holds the file pointer each token of a module shares, and the text is an offset and a length. About -10 MB (estimate), small effort, but every reader of `token.loc` changes.

## 4. Where a saving in Cove's records does not matter

- **hello and other small programs:** Cove's own heap is 13 to 28 MB of 96 to 105. Only finding 2 helps.
- **Builds:** clang takes 70 to 75% of the peak: about 23 MB of PSS per process, 126 to 134 MB RSS at most. Only finding 3, or fewer jobs, changes the total. `-j 12` in place of 24 took the tree from 655 to 517 MB and the CPU time from 15.5 to 12.5 s; wall time was a little longer.
- **The LTO link:** `ld` with clang's plugin is one process of 394 MB. No Cove record matters there.

## 5. Tried or judged, and not worth it

- **An arena for the AST in place of `std::deque`.** libstdc++ gives each `Expr`, `Type`, `Stmt` and `Decl` a block of its own, as they are larger than half of the deque's 512-byte chunk. Chunks of 64 KB with the same interface gave the same RSS and page faults, -1.2% instructions and a time within the noise. No reason to change it for memory.
- **Clearing `c_meanings` after the index of a module:** -7 MB of heap, +3% instructions.
- **Shrinking `CName`:** at most 4 MB, 1.4%.

## 6. Leave alone

- The Program not destroyed at exit of a check.
- One libclang unit per C file, disposed at once; two alive at most.
- Header records shared by digest (`c_parts`): 98 contexts share 452 parts.
- `Rare<T>` on `Expr` and `Type`: `CallDetails`, `MemberDetails` and `ExprDetails` are used by 14%, 8% and 3%.
- Types and symbols: under 3 MB together.
- The names reader in a forked child: its 143 MB go when it ends, and its answer is cached.

## Bugs found

None.

## Not looked at

- The sanitized build, `cove fmt`, `--watch`, `--extract`, scripts through `cove run`, and other architectures.
- Large C headers such as GTK, where the header records would weigh far more than here.
- Thread stacks (libclang's parse threads were seen in the traces only as mapped, not resident, memory).
- Whether huge pages gain as much on native Linux.
- The prototypes were checked by comparing the index of std's tests (findings 4 and the arena) and by the runs above, not by `make test`.
