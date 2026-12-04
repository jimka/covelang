# Incremental checks: session state and per-module result caching

Date: 2026-12-03. Scope: research on whether a compiler written today should keep its state in a session object and
cache each module's parse, collection and check results on disk by content hash, so that an edit re-does only that
module and its dependents, with no language server. Section 1 corrects what the two checks of a query and of a save
are. Section 2 measures where a check's time goes today, with the commands that produced each number. Section 3
lists the global and process-wide mutable state and what it blocks. Section 4 asks whether a module's results can be
separated from the program's, what a cache key and an interface hash would be, and sets out two designs. Section 5
asks what the two builds could share. Section 6 estimates gain and cost, Section 7 tries to refute the idea and gives
the verdict, Section 8 names the overlaps with the three other ideas, and Section 9 lists the questions the user would
need to decide. The probe projects were in the session's scratchpad and were not kept; the generator is described in
section 2.1.

## Summary

- **The two checks are the program and the test build, not debug and release.** `cove query` (`query_builds`,
  `src/main.cpp`) and the extension (`targetsOf`, `editors/vscode/check.js`) run `cove check --index` and
  `cove check --tests --index`, both in the debug profile. NDEBUG only matters for `cove check --release`, which
  neither runs. Typing checks one build; a save of a file both builds hold checks both, one after the other.
- **At today's sizes a check is not slow in a release build.** With the release compiler of 2026-11-28,
  `cove check --index` takes 0.10 s at 9,000 generated lines, 0.31 s at 36,000 and 0.82 s at 108,000, about 7.5 µs
  per line. The current compiler could not be built in release here; from the debug builds' ratio it is about 1.5 to
  1.8 times slower per line (section 2.3). The largest Cove code that exists, `lib/std` and its tests, is about 5,000
  lines.
- **Most of a warm check is work a per-module cache would skip, but not all of it.** In the release profile at
  108,000 lines: writing the index 30 %, printing C that `cove check` discards 16 %, pass-2 parsing 13 %, type
  checking 12 %, resolution 10 %, pass-1 parsing and lexing 9 %, freeing the program 7 %. In the current debug build
  on std's tests, loading the C header cache is 25 % of a warm check, and in a GTK program it is nearly all of it
  (1.1 s debug for an 8-line program, a 7.5 MB cache file and about 940 header files read and digested on every
  check). Per-module caching of Cove's stages does nothing for that part.
- **Module results are not separable without restructuring.** Every module's AST is annotated in place with pointers
  into program-wide tables (`TypeTable`, `ImplTable`, symbols of other modules, `CName`s of header contexts), tag
  fields and generic instances are made lazily by whichever module first needs them, and the outputs of a module embed
  the line and column of declarations in other modules (index targets, notes). The test build adds reverse
  dependencies: a mock in a test file changes the printed C of the program module that defines the mocked function.
- **An interface hash would have to include positions.** Dependents' index records and notes point at line and column
  in the module they use, so any edit that adds or removes a line above a declaration changes the interface. Without
  a change of the index format to symbolic targets, only edits inside one line keep the dependents' results.
- **Cost.** A session object alone: 150 to 300 lines, no measured gain today. Output caching keyed by a module's
  dependency closure: an estimated 800 to 1,500 lines in `src/`, an index-format change in the extension, and a
  cold-versus-warm differential mode in `make test` to keep it exact. Full serialization with interface hashing:
  3,000 lines or more, and a permanent cost on every feature that adds an AST field.
- **Verdict: not worth it now.** The accuracy rule makes every missed dependency a silent wrong answer, the measured
  latency is under the extension's 300 ms typing delay up to about 25,000 to 40,000 lines, and cheaper measured fixes
  exist (section 6.3). Revisit when a real Cove project passes about 30,000 lines, or when the release-profile
  `cove check --index` of a real project exceeds 0.4 s.

## 1. What the two checks are

The brief assumed that a query runs a debug and a release check because NDEBUG changes the lines the C compiler
keeps. It does not. `query_builds` returns the program's check when `source/main.cove` exists and the test build's
when a test file exists:

```cpp
// src/main.cpp, query_builds
if (project == nullptr || !walked || test_files.empty() || cove::source_exists("source/main.cove")) {
    builds.push_back(false);
}

if (project != nullptr && (!walked || !test_files.empty())) {
    builds.push_back(true);
}
```

The extension does the same: `checkTarget` picks `check --index` or `check --tests --index` for the edited file, and
`targetsOf` adds the other one. `-DNDEBUG` is added only by the release profile (`make_cc_command`, `NDEBUG_FLAG`),
which neither runs. So the work the two checks could share is the program's modules, read once by each build, and
the C side they both ask about (section 5).

## 2. Where a check's time goes

### 2.1 Setup

Three compilers were at hand; none is current main in the release profile, and this session did not build one
(`make` was out of scope, and a hand-built release binary was refused by the permission system):

| Binary | Built | Profile | Note |
|---|---|---|---|
| `build/release/cove` | 2026-11-28 | release | before `float<4>`, so it cannot read `tests/std`; 19,498 lines of `src/` changed since |
| `build/debug_checked/cove` | 2026-11-30 | debug, ASan and UBSan | before the C name and enum probes |
| `.worktrees/supported-c/build/debug_checked/cove` | 2026-12-03 | debug, ASan and UBSan | main plus the supported-c branch: the current pipeline |

Inputs, copied into the scratchpad: `tests/std` (12 test files, 2,634 lines, importing all 34 modules of `lib/std`,
2,363 lines), the GTK 3 program below, and generated projects `g40`, `g160` and `g480`: a chain of 40, 160 and 480
modules, each with a struct, an impl of three functions, twelve functions with a loop, a method call, `io::printf`
and a call into the previous module, plus `source/main.cove` and one test file, so that both builds exist (9,027,
36,147 and 108,447 lines). Each time is the wall clock of `/usr/bin/time`, after one warm-up run, three runs
reported; perf could sample user space only (`perf_event_paranoid` is 2).

```sh
cd g480 && COVE_HOME=~/cpp/covelang/lib /usr/bin/time -f '%e/%MKB' build/release/cove check --index >/dev/null
perf record -e task-clock:u -c 250000 --call-graph dwarf --user-callchains -o g480.perf cove check --index
perf script -i g480.perf -F ip,sym | python3 stages.py   # each sample to the outermost stage function on its stack
```

### 2.2 Wall clock

Release compiler of 2026-11-28, warm caches:

| Project | Lines | `check` | `check --index` | `check --tests --index` | Peak memory |
|---|---|---|---|---|---|
| g40 | 9,027 | 0.07-0.08 s | 0.09-0.10 s | 0.10-0.11 s | 78 MB |
| g160 | 36,147 | 0.22 s | 0.30-0.33 s | 0.29 s | 143 MB |
| g480 | 108,447 | 0.63-0.65 s | 0.80-0.84 s | 0.79-0.82 s | 313 MB |
| GTK 3, 8 lines | 8 | | 0.04 s (cold 0.62 s) | | 60 MB |

These agree with the editor-unsaved-buffers plan's measurement (0.31 s at 40,439 lines), and the time grows
linearly. A query of g160 would take two such checks plus `answer_query`.

Debug builds, warm caches:

| Project | Command | 2026-11-30 debug | 2026-12-03 debug |
|---|---|---|---|
| tests/std | `check --tests` | 0.87-0.91 s | 2.29-2.57 s |
| tests/std | `check --tests --index` | 1.05-1.10 s | 2.64-2.68 s |
| tests/std | `query refs Vec` (one build) | 1.28-1.32 s | 2.98-3.00 s |
| g40 | `check` | 0.99-1.14 s | 1.95-2.03 s |
| g40 | `check --index` | 1.52-1.59 s | 2.29-2.32 s |
| g40 | `check --tests --index` | 1.49-1.64 s | 2.78-2.91 s |
| g40 | `query refs f0` (both builds) | 3.34-3.78 s | 5.85-5.97 s |
| g160 | `check --index` | 4.64-4.75 s | |
| GTK 3, 8 lines | `check --index` | | 1.10-1.14 s (cold 7.48 s) |

This repository's `.mcp.json` runs `build/debug_checked/cove`, so its own agents wait about 3 s for each query on
std and about 6 s on a 9,000-line project.

### 2.3 What the current release compiler would take

The release and debug builds of November give the debug build's slowdown: 13 times on g40's `check`, 15 on its
`check --index`, 16 on g160's `check`. Libclang is not instrumented, but a warm check does not call it (`strace -f`
shows no child process and libclang under 0.2 % of samples). Dividing the current debug times by 13 to 16 puts the
current release compiler at about 0.15 to 0.18 s for g40's `check --index` (0.10 s in November) and 0.17 to 0.2 s for
std's tests, so 1.5 to 1.8 times the November cost per line: roughly 0.5 s at 36,000 lines and 1.2 to 1.5 s at
108,000. These are estimates; a `make PROFILE=release` build would replace them with measurements.

### 2.4 Stages

Share of samples by the outermost stage function on each stack (`generate_c`'s order, `src/main.cpp`):

| Stage | Release 2026-11-28, g480 `check --index` | Debug 2026-12-03, g40 `check --index` | Debug 2026-12-03, tests/std `check --tests --index` |
|---|---|---|---|
| Lexing (`lex_module`) | inside pass 1 | 11.2 % | 7.7 % |
| `#if` decision, C name and enum probes | 0 % (absent then) | 0.2 % | 0.2 % |
| C headers (`CReader::read`, a cache hit) | under 0.3 % | 15.2 % | 25.2 % |
| Parse pass 1 (declarations) | 8.8 % (lexing 7.7 of it) | 1.7 % | 1.1 % |
| Collect | 1.2 % | 0.4 % | 0.4 % |
| Parse pass 2 (bodies) | 12.8 % | 12.7 % | 8.9 % |
| Resolve | 10.3 % | 3.5 % | 2.4 % |
| Type check | 11.9 % | 13.3 % | 13.3 % |
| Unused imports | | 0.8 % | 0.6 % |
| Print C (`emit_program`, discarded by `check`) | 16.0 % | 17.3 % | 19.6 % |
| Write index | 29.7 % | 16.0 % | 12.7 % |
| Free the program (`Program::~Program`) | 7.2 % | 1.5 % | 2.2 % |
| Other (start, module loading, options) | 2.1 % | 6.0 % | 5.5 % |

What the answers to the brief's breakdown are:

- **Import pre-pass**: under 1.5 % everywhere.
- **Preprocessor probes**: cached per module by the digest of its probe C (`c_digest`, `read_kept`,
  `read_answers`, `src/backend/c_probe.cpp`); a warm check starts no C compiler. A cold check of std's tests starts
  12 C compiler processes and takes 2.6 to 5.5 s in the debug build.
- **Libclang**: a hit costs no libclang call, but loading the cache is not free. `CReader::read` checks one key for
  the whole program (`HeaderReader::cache_key`: libclang's version, the executable's digest, the flags and every
  module's context), then reads the whole file and digests every header it lists (`load_cache`), then rebuilds every
  C type, tag and name (`read_entries`). The cache is 4.7 MB for std and 7.5 MB for GTK 3 (0.67 MB with the
  November compiler), and a warm GTK check makes 1,268 `openat` and 12,630 `read` calls. A miss re-reads every
  context: adding `import c "stdint.h";` to a second, unrelated module of the GTK program took the check from 1.09 s
  to 6.81 s in the current debug build and from 0.04 s to 0.44 s in the November release build.
- **Parse, collect, resolve, check**: 26 to 45 % together; this is what per-module caching of Cove's own stages
  targets directly.
- **Index writing and C printing**: 30 to 46 % together. Both are per-module output, cacheable only if the outputs
  are cached, not the intermediate results.
- **The editor's side**: the extension parses the whole index after each check. `parseIndex` took 61 to 78 ms on the
  current compiler's 2.4 MB index of g40 and 157 to 170 ms on the November compiler's 18 MB index of g480, measured
  with node and a stub for the `vscode` module. A per-module cache in the compiler does not shorten it, as the
  extension still receives and parses the whole index.

So the bottleneck at today's sizes is neither libclang nor the C compiler, which the existing caches already keep
out, and not the second build (typing runs one). It is the linear cost of Cove's own stages and of writing and
reading the whole index, plus, in header-heavy projects, the fixed cost of loading the header cache.

## 3. Global and process-wide mutable state

The whole of it, found by searching `src/` for file-scope and function-local variables that are not `const`:

```cpp
// src/support/diag.cpp, in an anonymous namespace
int g_error_count = 0;
bool g_warnings_as_errors = false;
bool g_quiet = false;            // cove query holds diagnostics back
std::string g_held;
std::set<std::tuple<std::string, uint32_t, std::string>> g_reported;                       // dedup by path, offset, message
std::set<std::tuple<std::string, uint32_t, uint32_t, std::string>> g_reported_at_paths;
bool g_repeated = false;
std::string g_stopping;          // the error that stopped its stage (stopping_error)
std::vector<std::string> g_counted;
size_t g_stopping_at = 0;

// src/support/source.cpp
std::unordered_map<std::string, std::string> g_unsaved;   // --unsaved texts, by canonical path

// src/backend/cc.cpp
std::string g_start_failure;                               // why run_process could not start a program
```

Process-wide besides these: the current directory, which a project command changes to the project's (`main`,
`fs::current_path(dir)`), so every path in the program is relative to it; `COVE_WATCH_LIST`, which `main` removes
from the environment; `UBSAN_OPTIONS`, which the test runner sets. Libclang's `CXIndex` lives in the reader, not in a
global. The static member functions of `Indexer` and `Resolver` hold no state. There are no C++ unit tests, so no
test is blocked by the globals.

What the state blocks:

- **Two checks in one process**: `cove query` already runs two, one after the other, and needs
  `forget_reported_errors` and a comparison with `errors_before` so that the second check reports what the first
  did. It works; the globals cost those few lines.
- **Two checks at once, in threads**: blocked by `diag.cpp`'s ten variables and the current directory. The two
  builds of a query could run in parallel otherwise, halving its wall clock on a machine with free cores; a
  second process does the same today without any change.
- **A long-running cove**: blocked by everything above and by `Program` owning everything until exit, but ruled out by
  the editor-index decision.
- **`--watch`**: starts a new cove per run by design (watch.md), which makes the globals irrelevant to it.

A session object in a new compiler would be good hygiene and cheap: one struct with these fields, the diagnostic
functions keeping their signatures over a pointer to the current session. In the present compiler that is about 150
to 300 changed lines (371 call sites of the diagnostic functions keep their form; `diag.cpp` is 235 lines). It buys
nothing measurable until something runs two programs in one process at the same time.

## 4. Can a module's results be cached?

### 4.1 What ties modules together

- **Annotations in place.** Resolution and checking write into the AST: `NamePath::sym` points to another module's
  `Symbol`, `c_decl` to a `CName` in a header `Context`, `Expr::sem` and `Decl::sem` into `Program::types`, `Expr::method`
  and `bound_trait` to impl and trait symbols. A cached module would need every such pointer stored as a stable
  identity and relinked on load.
- **Shared, lazily built tables.** `TypeTable` interns every type in one map keyed by pointers; `TagInfo::fields` is
  built on first use (`FieldsState`), as is a tag's `type`; an instance's `TagInfo` is made by whichever module
  first spells it (`instance_tag`); `SemType::reported` is a mutable flag that stops a second report. The state after
  checking module B depends on which modules were checked before it.
- **Program-wide checks.** `PrintedNames` holds every printed C name to find clashes; trait impls are one per trait
  and type across the program; `bound_impls` feeds unused imports; the index's `scope` lines are a pass over every
  pair of modules (2,898 lines and 230,400 `impl_in_scope` calls at 480 modules); `importable`, `header` and `skip`
  lines cover the whole program; diagnostics are reported once per path, offset and message across modules.
- **Generics and inlining.** Bodies are checked once, in the generic's module, but each instance and each static
  copy is printed in the module that spells it (generics.md), and an `[[inline]]` call needs the callee's body.
  A module's output therefore depends on other modules' bodies, not only their declarations.
- **Reverse dependencies in the test build.** A test file's `test::mock` makes the printer put a hook at the start of
  the mocked Cove function's definition (`hook_prologue`), in the program module that defines it, which does not
  import the test file; every static becomes reachable from test files; `main` is renamed.
- **Positions in outputs.** An index record of module B carries the file, line and column of its target in module A;
  a note says where A declares a name; `type`, `span`, `doc` and `callable` lines name A's places; `dot` and `member`
  lines use type numbers counted across the whole index (`Indexer::type_number`).

None of these is a flaw: they are what a whole-program check does simply. They are what a cache would have to
reconstruct exactly.

### 4.2 The cache key

For a module's results to be reused exactly, the key would have to cover: the module's text (its unsaved text when
given); for each module it can see, directly, through re-exports or through `impl_in_scope`, whatever of that module
its results read; its C context's key and the digests of the headers that context read (the header cache's own
inputs); the profile's flags and the target triple; the build (program or tests) and, for the test build, the mock
targets and test files; the compiler's executable digest (the header cache already keys on it); `cove.project`'s
settings that change checking (`c_visibility`, `warn_c_names`, `warn_unused_imports`).

The simplest key that is sound is the closure key: the module's text plus the full text of every module it can reach,
plus the C, profile, build and executable parts. It needs no interface. It also means that an edit to a module
invalidates every module that imports it, directly or not.

### 4.3 An interface hash

An interface hash would let an edit inside a body leave dependents alone. It would hash what dependents read: exported
declarations and their types, impls and their functions, traits, generic and `[[inline]]` bodies, re-exports, the C
names the module exposes. It is derivable in principle from the collected declarations. Two things undo most of its
gain:

- dependents' outputs carry positions in the module (section 4.1), so the hash would have to include each
  declaration's line and column, and an Enter key above a declaration changes it;
- the test build's mocks and reachability run the other way, so the interface of a program module would include
  what the test files do to it.

Making the index name targets symbolically (a module and a declaration number) and letting the extension resolve them
to places would remove the first point, at the cost of a new index format and of resolving every record in
`parseIndex` and `answer_query`.

### 4.4 Two designs

- **A. Serialized intermediate results with interface hashes.** Store each module's AST, symbols, types and
  annotations; reload unchanged modules and re-check only modules whose own text or whose dependencies' interfaces
  changed. The header cache is the precedent: its serializer (`cache_key` to `write_entries`, about 490 lines of
  `src/sema/c_headers.cpp`) covers C types, tags, names, macros and places, a flat data set. Cove's AST is 67
  structs in 1,008 lines of `ast.h`, plus symbols, impls and annotations. Estimate: 3,000 lines or more, and every new
  AST field must be added to the format, where forgetting one gives a cached result that is silently different.
- **B. Cached outputs keyed by the closure.** Keep the pipeline whole, but for a module whose closure key hits, skip
  its pass-2 parse, resolution, checking, printing and index writing, and replay its stored diagnostics, index lines
  and printed names. Bodies of a hit module are still parsed and checked when an invalidated module instantiates its
  generics or inlines its functions. Lexing, pass 1, collection, the header cache and the whole-program checks run as
  today. The index's type numbers would become per module. Estimate: 800 to 1,500 lines in `src/` and 50 to 100 in
  the extension, plus a mode of `make test` that runs every check cold and warm and compares the outputs byte for
  byte. Each future cross-module dependency must be added to the key by hand; the differential mode is what catches
  a missed one, and only on inputs the tests contain.

## 5. Can the two builds share work?

The program and the test build read the same program modules with the same flags. What is the same in both:

- each module's tokens, its `#if` decisions and its C context's answers (the probes already key by the module's
  probe C, `c_digest`, so the answers are the same; but each build keeps its caches in its own directory,
  `build/debug/c` and `build/debug-test/c`, and loads them separately);
- the pass-1 and pass-2 parse of each program module, given the same type names.

What differs: resolution and checking (statics reachable, mocks), printing (`main` renamed, hooks), the index of every
module that a mock or a test changes. Sharing the parse in one process would need the annotations moved out of the AST
or the AST copied, as resolution writes into it. By the stage table, lexing, pass 1 and the header read are 9 to 34 %
of a check, so a query that shared them would save 5 to 17 % of its time. Running the two checks as two processes
in parallel would save nearly half the wall clock of a query and of a save's two checks, with no sharing and no new
state; a shared C cache directory for both builds of a profile would save the second load of the header cache, 15
to 25 % of the second check in the debug build.

## 6. Gain and cost

### 6.1 Is the latency a problem today?

The extension checks 300 ms after a pause, and every provider waits for a check of the current text
(editor-index.md). The answer arrives after pause + check + `parseIndex`. With the November release compiler that is
300 + 100 + 70 ms at 9,000 lines and 300 + 310 + 135 ms at 36,000 (the editor-unsaved-buffers measurements, consistent
with section 2.2); with the current compiler, by the estimate of section 2.3, the check part is 1.5 to 1.8 times
longer. A save of a file both builds hold runs two checks in sequence. Below about 25,000 to 40,000 lines the check
is shorter than the typing delay, and no Cove project of that size exists: `lib/std` with its tests is about 5,000
lines.

Where it is a problem today is the debug build. This repository's agents query through `build/debug_checked/cove`
and wait 3 s per query on std's tests and 6 s on a 9,000-line project; and a GTK program under the debug build waits
1.1 s for each check of 8 lines, almost all of it the header cache's load.

### 6.2 What design B would gain

For an edit to one leaf module of a project of many similar modules, B skips about 80 % of the work of every other
module (the November release profile's pass 2, resolution, checking, printing and index writing) and keeps the
rest: lexing, pass 1, collection, the header cache, the whole-program lines, reading the cached index chunks and
writing them out. At g480 that is roughly 0.8 s down to 0.15 to 0.2 s in the November release build, and the
extension's parse of the whole index (170 ms or more) stays. An edit to a module near the root of the import graph
invalidates its dependents and gains nothing; in g480's chain, an edit to `m0` invalidates all 480. An edit in std
is not a case: std does not change while a project is edited, so caching std's results alone gains at most std's
share, about 30 ms in a release build.

### 6.3 Cheaper steps, each measured

1. **Run the MCP server on a release build.** About 3 s to about 0.2 s per query on std's tests (estimate from the
   debug slowdown). A configuration change.
2. **Skip freeing the program at exit.** 7.2 % of the November release check at 108,000 lines, 1.5 to 2.2 % in the
   current debug build. A few lines (flush, then `_exit`), as long as the sanitizers' leak check is told why.
3. **Make the header cache cheaper to load and finer to miss.** 15 to 25 % of a warm debug check of std, nearly all
   of a GTK check; one `import c` added anywhere misses the whole cache (0.04 to 0.44 s release, 1.09 to 6.81 s
   debug). A cache per context key, each with its own file list, would make the miss cost only the changed context,
   and a load would read only the contexts the program has. This is idea 1's territory (section 8).
4. **Write the index faster.** 16 to 30 % of a check; the flat profile shows `memcmp`, `malloc` and `ostream` calls
   in `Indexer::module` and `Indexer::record`, and the `scope` lines are quadratic in the module count.
5. **Do not print C in `cove check` only to find printing's errors.** 16 to 20 % of a check. That needs the errors
   that only printing finds to be found before it, which is idea 4's territory.
6. **Run a query's two checks in parallel processes.** Close to half of a query's wall clock, no shared state.

The stages steps 2 to 5 work on make up 50 to 60 % of a warm check at every project size and every edit position,
and none of the steps has a cache to invalidate. A per-module cache would multiply on top of them later if projects grow.

### 6.4 Incremental path, should it be wanted later

1. Session object for diagnostics and unsaved text (150 to 300 lines), with the current directory left as it is.
2. Per-context header cache files (idea 1).
3. Per-module index type numbers, so that index chunks are self-contained.
4. A closure key per module, computed and printed by a hidden option, with no caching yet, to see on real projects
   how many modules an edit invalidates.
5. Design B for program builds only, behind the differential test mode; the test build last, with mocks and
   reachability in its key.

## 7. Refutation and verdict

The case against:

- The measured check is fast enough. At 36,000 lines the November release build checks in 0.31 s, and the current
  one in an estimated 0.5 s, against a 300 ms typing pause; the largest Cove code is 5,000 lines.
- The large fixed costs are not Cove's stages: the header cache's load (up to nearly all of a GTK check) and the
  extension's whole-index parse are untouched by a per-module cache of Cove's results.
- A per-module cache trades a linear cost for a correctness obligation. Section 4.1 lists seven kinds of
  cross-module dependence, two of them running backwards from test files. Under the accuracy rule a stale cached
  result is a wrong answer given confidently, the worst outcome the rule names; the only guard is a differential
  test that doubles `make test`'s checks and covers only what the tests contain.
- The minimal-feature-design rule (a hard line budget, simplest design) weighs against 800 to 1,500 lines for a
  gain no current project feels.
- In a rewrite, the session object is worth having from the start, because it costs nothing then; the per-module
  cache is not, because its cost is not the first implementation but every later feature that adds a dependency.

The case for, which stands only at larger sizes: the check grows linearly, and at about 100,000 lines a release check
takes about a second today and an estimated 1.2 to 1.5 s with the current compiler, beyond what typing tolerates.

Verdict: not worth it now. Take the cheaper steps of section 6.3, keep the globals small (they are, and nothing needs
them gone), and revisit per-module caching when a real project's release-profile `cove check --index` exceeds about
0.4 s, which by the slope measured here is about 30,000 lines of Cove with the current compiler. If it comes, design
B, not A, and step 4 of section 6.4 first, to measure how much an edit really invalidates.

## 8. Overlaps with the other ideas

- **Idea 1, one C oracle.** The header cache's whole-program key and full reload (section 2.4) are the C-side
  version of this idea's problem, and the larger one in header-heavy projects. A per-context cache belongs to the
  oracle; a per-module Cove cache would key on the oracle's per-context digests.
- **Idea 2, per-module phases.** If each module's C context and Cove prototypes were read in a phase of its own, the
  per-module unit of work and of invalidation would exist in the pipeline, and design B's key would follow from it.
- **Idea 4, a lowered C tree.** If printing's errors were found when the tree is built, `cove check` could stop
  before printing and save 16 to 20 % (step 5); a lowered tree per module would also be a natural cached output.

## 9. Questions for the user

1. Should this repository's `.mcp.json` run a release build of `cove` (for example `build/release/cove`, kept current
   by `make PROFILE=release`), trading the sanitizers' checks on agent queries for about fifteen times faster answers?
2. Is "revisit per-module caching when a real project's release-profile `cove check --index` passes about 0.4 s,
   about 30,000 lines" an acceptable threshold, or should a size be fixed now as a design target?
3. Should the cheap steps of section 6.3 (skip freeing at exit, faster index writing, two query checks in parallel
   processes) become a plan now, with the header cache's format (step 3) and printing (step 5) left to ideas 1 and 4?
4. If caching comes later: is a closure key (an edit invalidates every importer) acceptable, or should the index move
   to symbolic targets first, so that an interface hash can leave importers alone after edits that move lines?
5. Would a cold-versus-warm differential mode in `make test`, roughly doubling its checks, be an acceptable price for
   keeping a cache exact?
