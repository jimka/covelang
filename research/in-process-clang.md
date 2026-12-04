# Compiling in-process with clang, and a clang-only Cove

Date: 2026-12-04. Scope: research on two related changes. The first (A) keeps emitting C but compiles it inside cove
through clang's C++ library instead of launching the C compiler. The second (B) makes clang the only C compiler, so
that the compiler that builds is the same implementation as the libclang that reads the headers. Section 1 measures
where build time goes today. Section 2 covers what A must link and what that does to the build of cove, the
Dockerfile, `make install` and CI. Section 3 reports a prototype that compiles Cove's generated C in-process, and
tests a precompiled header and libclang's own parse as one. Section 4 goes through `cc.cpp` and says how A fits each
part. Section 5 lists what B removes or simplifies, with line counts. Section 6 goes through the known gaps of the
area files. Section 7 lists what users lose. Section 8 says how A and B depend on each other. Section 9 gives the line
counts and risks together. Section 10 gives the verdict, and section 11 the questions the user would need to decide.
This report builds on [research/c-oracle.md](c-oracle.md), cited as "the oracle report", and does not repeat its
inventory. Code is cited at main as of `5af0a99e`. The measurements used `build/release/cove`, built 2026-12-03 20:00,
after the last commit to `src/` (`b69c708b`, 19:27), so it is current. The machine has 24 cores and 15 GB, gcc 13.3 as
`cc`, and clang 18.1.3. The probe projects and the prototype were in the session's scratchpad and were not kept; the
code they ran is quoted.

## Summary

- **The C compiler is about a third of a cold build and less on an edit, and its launches are part of that.** On a
  project of 30 modules (37 C files with std's), a cold debug `cove build` took 384 ms with gcc, of which the
  compiler's runs covered 122 ms of wall time. With clang it took 488 ms, of which 211 ms. An edit to one module took
  132 ms with gcc and 154 ms with clang, of which one compile (21 ms, 30 ms) and the link (21 ms, 35 ms). A release
  edit is dominated by the link with link-time optimization, about 180 ms with either compiler. A build with nothing
  changed runs no compiler at all.
- **In-process compiling works, and saves the launches.** A 100-line C++ program, linked against `libclang-cpp`, compiles
  one of Cove's generated files in 16 ms in a fresh process, where `clang -c` takes 38 ms and `gcc -c` 21 ms. On 24
  threads it compiles all 37 files in 66 ms, against 81 ms for cove's parallel gcc runs and 112 ms for its parallel
  clang runs today. On 4 threads the numbers are 105 ms against 190 ms. On the 30-module project that saves 15 to
  45 ms of a cold build and 5 to 14 ms of an edit: 4 to 9%.
- **Everything A needs is already installed and nearly all of it already loaded.** `libclang-cpp18` (63 MB, a
  dependency of `clang-18`) and the headers in `libclang-18-dev` are on this machine. cove already loads `libLLVM.so.18`
  (120 MB) through libclang. Linking `libclang-cpp` adds about 2 ms to cove's start and nothing to its 3 MB executable.
  Under ASan, LLVM's signal handlers need `ASAN_OPTIONS=use_sigaltstack=0`, and both `FrontendOptions::DisableFree`
  and `CodeGenOptions::DisableFree` must be turned off, or a long-lived process leaks about 400 kB per compile.
- **Precompiled headers do not pay for Cove's own C, but would for heavy headers.** The generated files preprocess to
  2,000 to 4,600 lines, and a PCH of their system headers saved nothing. A file that includes `immintrin.h` took
  145 ms, and 21 ms with a PCH. libclang's own parse of a header, saved with `clang_saveTranslationUnit`, works as that
  PCH (19 ms), so the parse Cove already makes could feed compilation. That depends on the one staging of the C file
  that the oracle report recommends (its change A).
- **Clang only is what closes gaps; in-process is what makes it fast and free of a clang binary.** With one
  implementation, the three programs of the oracle report's section 3.3 cannot pass the check and fail the build.
  The oracle report's changes B and C (+250 to +400 lines) are then unnecessary. The compiler's four kinds of
  question (target, `#if` lines, unknown names, enum types) become libclang questions, and most of
  `c_probe.cpp` (984 lines) goes. Of the gaps in the nine area files read, B closes 7 and makes 4 easier.
- **B does not need A.** cove can run the `clang` of the LLVM installation its libclang comes from (`<libdir>/../bin/clang`).
  That is the same build of clang, with no C++ API. The new package is `clang-18` (375 kB), whose one large
  dependency not already needed is `libclang-cpp18`, the library A would link. A then adds speed (4 to 9% here,
  more on fewer cores) and removes the clang binary. A without B is not worth it: two compile paths for the speed of one compiler.
- **What B costs users.** gcc, its warnings and analyzer, its code generation, wrappers such as ccache, and the "Keep
  your build" path of `docs/from-c.md`, where users compile `cove emit`'s output with their own compiler. The C23 Cove
  accepts would be clang's: clang 18 rejects C23 `constexpr` objects (5 of the 80 `tests/run` programs fail with clang
  18, 2 of them for `constexpr`), so B wants LLVM 19 or later. LLVM 20 is in Ubuntu 24.04's updates
  (`libclang-20-dev`, 20.1.2), and fixes the enum constant types that clang 18 gets wrong as well.
- **Line counts.** B alone: about +200 to +300 and −750 to −900 in `src/`. A on top: +250 to +350 and −120. Both
  together: a net reduction of about 300 to 600 lines.
- **Verdict.** Do not do A for speed alone: the gain is real but small, and it ties cove to clang's unstable C++ API.
  B is worth doing if the user accepts a clang-only Cove. It removes a class of silent wrong answers by construction,
  and the code gets smaller. Do it on LLVM 20, and leave A for later.

## 1. Where build time goes today

Each compiler launch was timed by a wrapper given as `--cc`. The wrapper records start, end and kind, and the
script sums each kind's time and takes the union of the intervals as its wall time (parallel compiles overlap):

```sh
#!/bin/bash
# Logs each C compiler call: start and end (ns), kind, then runs the real compiler.
real=${REALCC:-cc}
start=$(date +%s%N)
"$real" "$@"
status=$?
end=$(date +%s%N)
kind=other
for a in "$@"; do case "$a" in -dumpmachine) kind=target;; -E) kind=preprocess;; -fsyntax-only) kind=syntax;; -c) kind=compile;; esac; done
if [ $kind = other ]; then kind=link; fi
echo "$start $end $kind" >> "${CCLOG:-/dev/null}"
exit $status
```

The wrapper adds a bash start, about 2 ms, to each call. "Cold" removes `build/` and the target cache; "warm" runs
again with nothing changed; "edit" changes a string literal in one module. Each row is the median of three runs.

The project `app` is generated: 30 modules in a chain, each importing `std::io`, `std::error`, `std::vec` and
`std::string`, with a struct and two functions over a `Vec` of it, and a `main`. With std's modules that is 37 C
files of 4,743 lines.

| Project, profile, compiler | Cold total | Compiler wall (calls) | Warm | Edit total | Edit compile + link |
|---|---|---|---|---|---|
| `app`, debug, gcc | 384 ms | 122 ms (41) | 76 ms | 132 ms | 21 + 21 ms |
| `app`, debug, clang | 488 ms | 211 ms (41) | 81 ms | 154 ms | 30 + 35 ms |
| `app`, release, gcc | 549 ms | 276 ms (40) | 78 ms | 286 ms | 20 + 176 ms |
| `app`, release, clang | 610 ms | 334 ms (40) | 78 ms | 269 ms | 35 + 144 ms |
| `tests/project/fixture`, debug, gcc | 90 ms | 37 ms (5) | 24 ms | | |
| `tests/project/fixture`, debug, clang | 139 ms | 85 ms (5) | 23 ms | | |
| `tests/std`, `cove test`, gcc | 1,754 ms | 184 ms (29) | 971 ms | | |
| `tests/std`, `cove test`, clang | 1,792 ms | 293 ms (29) | 642 ms | | |

`tests/std`'s totals include running its 101 tests, which no compiler change touches. The cold `app` runs broke down
as follows:

| Kind | gcc, debug | clang, debug | gcc, release | clang, release |
|---|---|---|---|---|
| target (`-dumpmachine`) | 2 ms | 18 ms | 2 ms | 15 ms |
| names and enums (`-fsyntax-only`, 2 runs) | 18 ms | 45 ms | 20 ms | 42 ms |
| 37 compiles: sum, wall | 1,000 ms, 81 ms | 1,637 ms, 113 ms | 949 ms, 77 ms | 1,828 ms, 126 ms |
| link | 21 ms | 35 ms | 178 ms | 151 ms |

`tests/std` also runs the `-E` probe for its conditionals: 17 ms with gcc, 50 ms with clang.

Four findings:

- **A clang launch costs about 17 ms before it does anything, gcc's about 6 ms.** Twenty runs of `clang -c` on a file
  with one declaration took 0.34 s, and of `gcc -c` 0.13 s. `/usr/lib/llvm-18/bin/clang` links `libclang-cpp.so` and
  `libLLVM.so` dynamically, and resolving their relocations is most of that. clang compiles one of `app`'s files in
  about 38 ms, gcc in 21 ms. At `-O0`, clang's launch is close to half of a compile.
- **The 24 cores hide most of it.** Compiles run in parallel (`run_parallel`, `src/backend/cc.cpp:266`), one per core
  by default, so 1.6 s of clang compiles fit in 113 ms of wall time. On a machine with fewer cores the launches
  count for more (section 3).
- **On an edit, the link is as large as the compile in debug and dominates in release.** With link-time optimization
  (`lto = true`, the release default), the link optimizes the whole program again: 144 to 178 ms of a 270 to 290 ms
  release edit. Compiling in-process does not change that.
- **The front end's share is cold libclang, which neither change touches.** About 260 ms of the cold gcc build is
  cove itself, mostly reading the C headers through libclang (the oracle report, section 2). That leaves 76 ms on a
  warm build.

One observation outside this report's scope: `cove build` on a single file compiles every C file in one compiler
call (`compile_and_link`, `cc.cpp:594`), and the clang driver then runs each `cc1` as a process of its own and in
sequence. For `tests/run/generics` (9 C files) that took 245 ms. Compiled in parallel, as `cove run` and a
project's build already do, the same files take about 40 ms plus a 33 ms link. The documents' tests in `tests/run.sh`
use that path. The gain needs neither A nor B.

## 2. What must be linked

| Package | Gives | Installed size | Today |
|---|---|---|---|
| `libclang1-18` | `libclang-18.so.18`, the C API | 34 MB | linked by cove |
| `libllvm18` | `libLLVM.so.18.1` | 120 MB | loaded by libclang, so by cove |
| `libclang-common-18-dev` | clang's resource headers (`stddef.h`, `immintrin.h`) | 13 MB | needed by libclang at run time |
| `libclang-cpp18` | `libclang-cpp.so.18.1`, clang's C++ library | 63 MB | installed here, as a dependency of `clang-18`; not linked |
| `libclang-18-dev` | the headers of both APIs, and static `libclang*.a` (200 MB) | | installed; the Makefile uses its C headers |
| `llvm-18-dev` | `llvm-config-18`, LLVM's headers, static `libLLVM*.a` | | installed |

`libclang-18-dev` has no unversioned `libclang-cpp.so` link, so the Makefile would name the file
(`$(LLVM_LIBDIR)/libclang-cpp.so.18.1`) and add `-lLLVM-18`, which libclang already pulls in but which cove's own
calls (`llvm::errs`, `InitializeNativeTarget`) need directly. Static linking is possible but adds the clang and LLVM
archives, roughly 100 MB to the executable. Shared linking adds nothing to cove's 3 MB.

**Two copies of clang.** `libclang-18.so` contains clang's code itself and exports only `clang_*` symbols.
`libclang-cpp.so` is a second copy of the same code. Both are loaded but do not clash. Moving the header reading to
the C++ API would let cove drop the first, but that is a rewrite of `c_headers.cpp` (3,509 lines) for no gap closed
here (section 6 names the two it would help).

**Start-up.** Fifty starts of a program that only links libclang took 11.0 ms each; of the prototype, which links
`libclang-cpp` and LLVM, 13.2 ms; of `cove help`, 11.7 ms. About 2 ms more per start, also for `cove check`, which
the editor runs as you type. Loading `libclang-cpp` with `dlopen` only when compiling would avoid that, for about 20
lines.

**The Makefile's gates.** clang's headers come in through `-isystem $(llvm-config --includedir)`, which `INCS`
already has, so `-Wall -Wextra` and the error flags do not reach them. clang-tidy over the prototype took 8 s, and
its one finding was `clang-analyzer-cplusplus.NewDeleteLeaks` on a `TextDiagnosticPrinter` whose ownership
`createDiagnostics` takes. A `std::unique_ptr` and `ShouldOwnClient = false` avoid it. The ASan and UBSan build of
the prototype ran into two problems:

- At a worker thread's exit, ASan reported `failed to deallocate … (error code: 22)` and aborted. LLVM installs its
  own alternate signal stack, allocated with `malloc`, when a file is registered for removal on a signal, and every
  output file is registered (`RemoveFileOnSignal`). ASan then tries to unmap its own and fails. With
  `ASAN_OPTIONS=use_sigaltstack=0` the run passes. cove can set that itself through `__asan_default_options` in the
  `debug_checked` build.
- LeakSanitizer reported about 400 kB per compile, held by a `TargetMachine`. The driver adds `-disable-free`, which
  sets `DisableFree` in both `FrontendOptions` and `CodeGenOptions`, so that a short-lived `cc1` skips freeing.
  Clearing both stops the leaks.

**Dockerfile and CI.** The runtime image installs `gcc`, `libc6-dev`, `libclang1-18` and `libclang-common-18-dev`; the
`cove-clang` target adds `clang` and `llvm-18-linker-tools`. With A it would install `libclang-cpp18` instead of a
compiler. Linking still needs `binutils`, `libc6-dev` and `libgcc-13-dev`, since clang on Linux takes `crtbegin.o` and
`libgcc` from gcc's installation, and `llvm-18-linker-tools` (`LLVMgold.so`) for link-time optimization. With B, the
two images become one, and CI's `-clang` tags go. `make install` is unchanged with shared linking.

## 3. The prototype

The program below compiles C files to objects with clang's C++ API. It builds each invocation the way the driver
does (`createInvocation`), from the same flags cove passes to `cc`. It can read the file from a buffer, as cove holds
the C it prints, and it compiles on a number of threads with one `CompilerInstance` per file:

```cpp
// Compiles C files to objects in-process with clang's C++ API, timed.
// usage: ipc <reps> <threads> <in-memory 0|1> <out dir> <c files...> -- <clang flags...>
#include <clang/Basic/DiagnosticOptions.h>
#include <clang/CodeGen/CodeGenAction.h>
#include <clang/Frontend/CompilerInstance.h>
#include <clang/Frontend/CompilerInvocation.h>
#include <clang/Frontend/TextDiagnosticPrinter.h>
#include <clang/Frontend/Utils.h>
#include <clang/Lex/PreprocessorOptions.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>
// … <atomic>, <chrono>, <thread> and the like

using namespace clang;

/** Compile `file` to `out` with `flags`, as `clang <flags> -c file -o out` would; returns success. */
static bool compile(const std::string &file, const std::string &out, const std::vector<std::string> &flags, bool in_memory) {
    std::vector<const char *> args{"/usr/lib/llvm-18/bin/clang"};
    for (const std::string &f : flags) args.push_back(f.c_str());
    args.insert(args.end(), {"-c", file.c_str(), "-o", out.c_str()});

    IntrusiveRefCntPtr<DiagnosticOptions> diag_opts = new DiagnosticOptions();
    auto *printer = new TextDiagnosticPrinter(llvm::errs(), diag_opts.get());
    IntrusiveRefCntPtr<DiagnosticsEngine> diags = CompilerInstance::createDiagnostics(diag_opts.get(), printer);

    CreateInvocationOptions options;
    options.Diags = diags;
    std::shared_ptr<CompilerInvocation> invocation = createInvocation(args, options);
    if (!invocation) return false;
    invocation->getFrontendOpts().DisableFree = false;  // a long-lived process frees each unit
    invocation->getCodeGenOpts().DisableFree = false;   // and its target machine

    if (in_memory) {  // the generated C as a buffer, as cove holds it before writing it
        auto buffer = llvm::MemoryBuffer::getFile(file);
        invocation->getPreprocessorOpts().addRemappedFile(file, buffer->release());
    }

    CompilerInstance instance;
    instance.setInvocation(invocation);
    instance.createDiagnostics(printer, false);
    EmitObjAction action;
    bool ok = instance.ExecuteAction(action);
    return ok && !instance.getDiagnostics().hasErrorOccurred();
}

int main(int argc, char **argv) {
    llvm::InitializeNativeTarget();
    llvm::InitializeNativeTargetAsmPrinter();
    llvm::InitializeNativeTargetAsmParser();
    // … parse the arguments, then per rep: `threads` workers take files from an atomic index and call compile(),
    // and the rep's wall time is printed
}
```

```sh
clang++ -std=c++20 -O2 -I/usr/lib/llvm-18/include ipc.cpp -o ipc /usr/lib/llvm-18/lib/libclang-cpp.so.18.1 \
    -L/usr/lib/llvm-18/lib -lLLVM-18 -Wl,-rpath,/usr/lib/llvm-18/lib
```

The flags were those of `app`'s `build/debug/obj/command` (`-std=c2x -Wno-psabi -I build/debug/c -I source -I <lib> -g
-gdwarf-4 -gno-column-info -O0`). Every row is a fresh process, as each cove build is, unless it says otherwise:

| Work | In-process | Launched |
|---|---|---|
| 1 file (`mods__m15.c`), `-O0` | 16 ms | `clang -c` 38 ms, `gcc -c` 21 ms |
| 1 file, `-O2` | 28 ms | `clang -c` 50 ms |
| 37 files, 1 thread | 385 ms (warm process) | `clang -c` in sequence 1,268 ms |
| 37 files, 4 threads | 105 ms | `xargs -P4 clang -c` 190 ms |
| 37 files, 8 threads | 108 ms (88 ms warm) | `xargs -P8` 110 ms |
| 37 files, 24 threads | 66 ms (42 ms warm), 140 MB peak | `xargs -P24` 87 ms; cove today: gcc 81 ms, clang 113 ms |
| 37 files, 24 threads, from buffers | 68 ms (warm process) | |
| 9 files of `tests/run/generics`, 24 threads | 30 ms | one `clang -c` call, 245 ms |

The objects were the same size as `clang -c`'s. Reading the C from buffers saved nothing measurable, since the files
are in the page cache. A fresh process pays about 25 ms on its first round of parallel compiles (66 against 42 ms),
for page faults in the two libraries.

**A precompiled header of the common headers.** Cove's generated files include few system headers (`stdio.h`,
`stdlib.h`, `stdarg.h`, `stdbool.h`, `stdalign.h`) and preprocess to 2,239 lines (`app`'s modules) to 4,577 lines
(`tests/std`'s `vec_test.c`). For `vec_test.c`, `-E` takes 24 ms, `-fsyntax-only` 35 ms and `-c -O0` 70 ms, so the
headers cost about 7 ms after the 17 ms launch. A PCH of those five headers (`-include-pch`) left `-fsyntax-only` at
36 ms. For a heavy header the picture changes:

```c
// heavy.h
#include <immintrin.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
```

A file that includes it (35,473 lines preprocessed) took 145 ms with `clang -c`, 175 ms with `gcc -c`, and 21 ms
with `-include-pch heavy.h.pch`. Projects that import `immintrin.h`, GTK or similar through `import c` would gain from
a PCH per C file. A PCH is not tied to A, since `clang -include-pch` does it out of process too, but it is tied to
clang: gcc's `.gch` files serve the same purpose with another format.

**libclang's parse as the PCH.** cove already parses each module's C file through libclang. A unit parsed as a header
with `CXTranslationUnit_ForSerialization` and saved with `clang_saveTranslationUnit` is a PCH file:

```c
/* Parses a header with libclang's C API, as cove reads a module's C file, and saves the unit to an AST file. */
#include <clang-c/Index.h>
#include <stdio.h>
int main(int argc, char **argv) {
    const char *args[] = {"-x", "c-header", "-std=c2x"};
    CXIndex index = clang_createIndex(0, 1);
    CXTranslationUnit unit;
    enum CXErrorCode e = clang_parseTranslationUnit2(index, argv[1], args, 3, NULL, 0,
        CXTranslationUnit_DetailedPreprocessingRecord | CXTranslationUnit_ForSerialization | CXTranslationUnit_Incomplete, &unit);
    if (e) { printf("parse failed %d\n", e); return 1; }
    int s = clang_saveTranslationUnit(unit, argv[2], clang_defaultSaveOptions(unit));
    printf("save: %d\n", s);
    return 0;
}
```

`clang -std=c2x -include-pch heavy.ast -c heavy.c` accepted it and took 19 ms. Two conditions apply. clang checks a PCH
against its own version and the language options, so the compiling clang must be libclang's own build, which only B
guarantees. And the unit must be the C file the generated C includes, in the same order: the prelude first, then the
headers. libclang's read today has no prelude, and its questions put the prelude after the headers (the oracle
report's section 3.2, `context_source`, `c_headers.cpp:2227`). The oracle report's change A, one staging of the C
file, comes first.

## 4. How it fits `cc.cpp`

| Part of today's build | With A |
|---|---|
| Per-module objects, `.d` and `.sum` files, staleness (`stale_compiles`, `cc.cpp:321`; `depfile_inputs`, `:157`) | unchanged: the driver's `-MD -MF` reach the invocation's `DependencyOutputOptions`, and the `.d` file has the same form |
| `-j N`, one process per core (`run_parallel`, `:266`) | a pool of N threads, one `CompilerInstance` per compile; a failure stops new compiles as now |
| A compile's output, in `<base>.log` until it ends (`take_log`) | a `TextDiagnosticPrinter` per compile into a `raw_string_ostream`, printed in the same order; `#line` is honoured the same way, so the C compiler's errors still name `.cove` lines |
| `obj/command`, with the compiler's words and the digest of the file it runs (`compiler_identity`, `:415`) | the clang version (`getClangFullVersion()`) and cove's own digest, which the header cache already uses |
| The link (`compile_incrementally` ends with one compiler call) | still an external `ld`: the driver library (`Driver::BuildCompilation` on the objects) gives the link job, which cove runs as now. In-process linking would need `liblld-18-dev` (not installed) and calling lld as a library, which LLVM 18 supports for one call per process. Not worth it for 21 to 35 ms |
| `-flto=auto` | the compile writes bitcode as `clang -c` does; the link needs `LLVMgold.so` with `ld.bfd`/`ld.gold`, or `ld.lld`, as it does with clang today |
| `-g -gdwarf-4 -gno-column-info`, `-Wl,--compress-debug-sections=zlib` | unchanged; the debug information is clang's |
| `cove-assert.c`, `-DNDEBUG`, `asserts` | unchanged: one more C file |
| Profiles' `cflags`, `--cflag`, `[pkg.<name>]` and pkg-config flags | unchanged: the whole argument list goes through the driver, so `-I`, `-D`, `-O2`, `-fsanitize=…` and `--target=` work. `-fsanitize=` also needs its runtime at link, which the driver's link job adds |
| A single file's `compile_and_link` (`:594`) | the same pool, then the link |
| `--cc`, `[build] cc`, `$CC` | not used for compiling. With A but not B, a gcc configuration keeps today's path |

Four parts need care:

- **Process-wide state.** `-mllvm <option>` sets LLVM's global `cl::opt` variables, which threads would share and
  race on. `-fplugin=` loads a library into cove. A build with either must compile one file at a time, or reject them.
- **A crash in clang is a crash in cove.** clang's driver runs `cc1` in-process under `llvm::CrashRecoveryContext`
  and reports a crash as an error. cove can do the same, about 10 lines, but the process's state after a crash is
  not to be trusted, so it should stop after reporting it.
- **Wrappers.** `cc = "ccache clang"` and distcc run a process, which A no longer starts. ccache's gain on a cold
  build would have to come from cove's own incremental objects, which it already keeps per module.
- **`report_fatal_error`.** A few backend failures in LLVM (an unwritable output, some inline assembly errors) call
  `exit` rather than reporting a diagnostic. In-process, cove would exit with them. clang's own `cc1` has the same
  behaviour today, inside its own process.

## 5. Clang only: what it removes

Today, two implementations answer: libclang for structure, types and macros, and the configured compiler for what
the build will do. The oracle report found that the split is principled, and that libclang cannot be made to read as
gcc does (its section 4). With clang as the only compiler, the split stays in form but not in substance: when the
compiler is libclang's own build, its answers to the four kinds of question are libclang's answers, and cove can ask
libclang.

| Question today (oracle report, section 1, rows) | With B |
|---|---|
| Target triple, `-dumpmachine` (row 1; `c_target`, `c_probe.cpp:953`), cached in `<cache home>/cove/target` | the triple libclang computes for the flags (`clang_getTranslationUnitTargetInfo`, `clang_TargetInfo_getTriple`) or LLVM's default triple with `--target`; no launch, no cache |
| `#if` lines kept, `-E` (row 2; `decide_conditionals`, `:821`, with `kept_probe`, `run_kept_probe`, `read_kept`, `write_kept`) | libclang's skipped ranges (`clang_getAllSkippedRanges`) over the same probe text; the staging and the cache stay, the launch and the parsing of `-E` output go |
| Names nothing the frontend declares, `-fsyntax-only` (row 13; `probe_c_names`, `:749`) | a question through `ask` (`c_headers.cpp:3224`), which already parses snippets after the module's C file; libclang knows clang's builtins, so a builtin and a macro can be told apart |
| Enum types, `-fsyntax-only` in rounds (row 14; `probe_enum_types`, `:860`; `enum_piece_text`, `asked_verdict`, `read_enum_errors`) | the enum's integer type from libclang (`clang_getEnumDeclIntegerType`) for a header enum, and for a Cove enum printed into a question unit; no candidate list of `_Static_assert`s |

What goes with them:

- The shared launch and error-line machinery of `c_probe.cpp` (`syntax_errors`, `run_probe`, `probe_line_at`,
  `command_key`, part of `report_located_error`), about 265 lines, and the four cache files, which become answers in
  the `ask` cache (`cove-c-macros.cache`).
- The warning and unknown reason for "the C compiler cannot be asked" (enum-types.md), since libclang always can be.
  Its test cases in `tests/project/test_enum_types.sh` (`--cc /nonexistent/cc`) go too.
- Possibly the enum rounds (`ask_in_rounds`, `check_constant.cpp:803`). The oracle report (section 7) explains that
  the compiler's questions are batched per stage because each launch costs about 10 ms. A libclang question costs a
  reparse of a kept unit, a few milliseconds, so it can be asked when the checker first needs an enum's type. Whether
  that removes the rounds needs a closer look at `decide_enum_types`.
- `--cc`, `[build] cc` and `$CC` (`compiler_words`, `main.cpp:514`; `build.cc`, `project.cpp:167`). With B and not A,
  cove finds the clang binary beside its libclang (`llvm-config --bindir` at build time, or the directory of the
  loaded library at run time), so the user names no compiler.
- `COVE_VECTOR_TEST`'s gcc branch in `cove_types.h`, and the gcc loop in `tests/project/test_vector_types.sh`.
- The oracle report's changes B (macros from `gcc -E -dD`, +60 to +100 lines) and C (confirming libclang's answers in
  a compiler run, +150 to +250 lines) are no longer needed. Its change A, one staging of the C file, is still worth
  doing, and the PCH of section 3 depends on it.

Line counts in `src/`, estimated from the functions above:

| Part | Added | Removed |
|---|---|---|
| `c_probe.cpp`: launches, error lines, four caches, target, enum candidates | | 650 to 700 |
| Answers from libclang: skipped ranges, names and enums through `ask`, triple | 150 to 250 | |
| `main.cpp`, `project.cpp`: `--cc`, `cc`, `$CC`, the target cache directory | 20 (finding the clang beside libclang, without A) | 50 to 80 |
| The unknown reason for an unaskable compiler, and its call sites | | 30 to 50 |
| `cove_types.h`'s gcc branch | | 5 |
| Enum rounds, if lazy questions remove them | | 0 to 100, not counted |
| **B alone** | **about 200 to 300** | **about 750 to 900** |

Tests, documents and images change as well: 19 of the `tests/project/test_*.sh` scripts pass `--cc` (23 times in
`test_cove_test.sh`, 9 each in `test_incremental.sh` and `test_enum_types.sh`), and `test_c_probe.sh` and
`test_enum_types.sh` count launches through a `counting-cc` wrapper, which would count libclang questions instead or
go. `gcc` appears 21 times in `docs/rationale.md`, 14 in the spec, 8 in `docs/build.md`, 5 in `docs/from-c.md`, and in
the README's opening ("readable C that gcc 13 or clang 18 builds"). The spec's mentions are mostly "the GCC and Clang
extension", which stays true. The Dockerfile's two images become one, and CI's two `-clang` tags go.

## 6. The known gaps

"Closes" means the gap goes away. "Easier" means a smaller change than today. "No change" means the gap is about C
itself, policy or another stage. The column says which change does it.

### checked-names.md (1)

| Gap | Verdict | Why |
|---|---|---|
| libclang is not gcc: a declaration libclang sees and the compiler does not | closes (B) | one implementation; the oracle report's `BITINT_MAXWIDTH` program fails in the check |
| Names inside a macro's replacement text are C's | no change | C's rule |

### c-headers.md (10)

| Gap | Verdict | Why |
|---|---|---|
| A guard writes libclang's definition, which the compiler reads differently (clang's `stdatomic.h`) | closes (B) | the compiler reads it as libclang does |
| `#pragma pop_macro` leaves no record in libclang 18 | no change, or easier with the C++ API | the same libclang; reading macros through `PPCallbacks` (`PragmaPopMacro`, `MacroDefined`) would see it, but that moves the header read to the C++ API |
| The cache does not notice a header now found earlier, `__has_include`, `CPATH` | no change, or easier with the C++ API | `HeaderSearch` and the file manager know which paths were looked up and missed; the C API does not say |
| Macro collisions with `stdarg.h` and the prelude; members of unknown types | no change | the oracle report's change A |
| Transitive visibility through a shared guarded sub-header; private files as a convention; the header cache's cost; macros printed bare; the costs of exact records; the incomplete-tag message | no change | include guards, policy, caching, printing, messages |

### generated-c.md (5)

| Gap | Verdict | Why |
|---|---|---|
| Clashes left to the C compiler | closes one part (B) | a macro only gcc defines (`FLT_SNAN`, the oracle report's third program) no longer exists; the rest is the backend's |
| clang 18 rejects C23 `constexpr` objects | becomes a rule, unless LLVM 19 or later | under B a program with a `constexpr` object cannot be built at all with LLVM 18 (section 7) |
| Case-insensitive renames; copies claiming names while printing; compatible declarations and attributes | no change | file handling, backend |

### enum-types.md (1, and the cannot-ask path)

| Gap | Verdict | Why |
|---|---|---|
| An error inside a `typeof` reported with a round's types | easier (B) | closes if lazy libclang questions remove the rounds |
| "A C compiler that cannot be asked gives one warning" (a decision, not a gap) | goes (B) | libclang can always be asked |

### line-mapping.md (6)

| Gap | Verdict | Why |
|---|---|---|
| With gcc, a method chain's calls all take the outer call's line | closes (B) | clang gives each call its callee's line |
| The macro-call rule wider than the preprocessor: a builtin counts as a macro, as the names probe records both as one answer | easier (B) | libclang's answer tells a builtin from a macro; the macros each unit sees at each place are still needed |
| `#line` inside a macro's arguments; lines without code; `#` and line breaks; code after the last mapped item | no change | C's rules and the backend |

### debug-information.md (1, in two parts)

| Gap | Verdict | Why |
|---|---|---|
| `-g0` in `cflags` and gcc's link with `lto` still writing debug information | closes (B) | clang writes it at compile time |
| A C compiler other than gcc and clang gets the same flags | closes (B) | there is no other |

### inlining.md (4)

| Gap | Verdict | Why |
|---|---|---|
| `[[inline]]` with `gnu::noinline`: gcc warns, clang makes a call at `-O0` | half closes (B) | no gcc warning; clang's behaviour stays |
| Misplaced `[[inline]]` ignored; `static` locals of unseen type; a copy per module at `-O0` | no change | checker and backend |

### preprocessor.md (1) and macro-calls.md (9)

| Gap | Verdict | Why |
|---|---|---|
| The conditionals cache does not notice a header found earlier | no change | as for c-headers.md's |
| macro-calls.md's nine gaps (markers, stand-ins, untagged struct types, declarations outside bodies, Cove names in expansions) | no change | inherent to probing C through markers and stand-ins; the Cove declarations of the last gap would go into the one staging of the oracle report's change A |

Count: of the gaps in these nine files, B closes 7 (checked-names' first, c-headers' guard, generated-c's
gcc-only macro, line-mapping's gcc chain, both of debug-information's parts, inlining's gcc warning) and makes 4
easier (the enum round error, line-mapping's builtin, and two of c-headers' if the header read ever moves to the C++
API). A alone closes none. A's own contribution is speed, plus the PCH of section 3 once the staging is one.

## 7. What users lose with clang only

- **gcc itself.** Users who want gcc's code generation, its warnings (`-Wformat-nonliteral` differs: three
  `tests/run` programs fail clang's `-Wformat=2` where gcc is silent), `-fanalyzer`, or its LTO lose them. The
  memory of 2026-11-22 already makes clang the reference compiler for performance, with gcc "supported".
- **"Keep your build".** `docs/from-c.md`'s first path generates C with `cove emit` and compiles it in the user's own
  build. That still works when the build uses clang. With gcc, Cove's answers would be clang's, and the oracle
  report's `which_t` program shows that a program can then run differently, with only a C warning. The documents
  would have to say that `cove emit`'s output is for clang. The rationale's "no new toolchain to trust: gcc 13 or
  clang 18 builds the output" and the README's "readable C that gcc 13 or clang 18 builds" change accordingly.
- **The C23 Cove accepts.** clang 18 rejects C23 `constexpr` objects, which spec 7.1 lists. With clang 18 as the only
  compiler, 5 of the 80 `tests/run` programs fail under the strict flags of `tests/run.sh`: `exact_parameters` and
  `exported_variables` with `unknown type name 'constexpr'`, and `attribute_spellings`, `std_libc` and
  `std_libc_topics` on `-Wformat-nonliteral`. All 5 pass with gcc. clang 19 implements C23 `constexpr`, and clang 20
  gives enumeration constants C23's types (enum-types.md's note on clang before 20). `libclang-20-dev` and
  `libclang-cpp20` (20.1.2) are in Ubuntu 24.04's updates, so B fits LLVM 20.
- **Cross compilers.** `--cc aarch64-linux-gnu-gcc` stops working. clang's `--target=aarch64-linux-gnu` with a sysroot
  replaces it: Ubuntu's `libLLVM` has every target, and the cross C library and `libgcc-13-dev-arm64-cross` provide the
  rest. Cove targets 64-bit platforms only, where clang is available.
- **Wrappers** (ccache, distcc), with A (section 4).
- **gcc's own headers.** gcc's `immintrin.h` and friends are not read, but clang's are, and both the read and the build
  use them. A header that requires gcc (`#error "requires GCC"`, nested functions) cannot be imported. That was
  already true for libclang's read.

What users gain: `cove check` and the build agree, by construction, on every name, type, macro and enum, and the
container image has one compiler. Without A, about 92 MB of gcc's compiler packages (`gcc-13-x86-64-linux-gnu`
61 MB, `cpp-13-x86-64-linux-gnu` 31 MB) give way to the `clang-18` package and its dependencies, most of which
cove already needs.

## 8. How A and B depend on each other

- **B without A works.** cove runs `<LLVM bindir>/clang`, the binary of the LLVM installation its libclang comes from
  (`llvm-config-18 --bindir` is `/usr/lib/llvm-18/bin`). That is the same build of clang, so its answers are
  libclang's, the four probes can become libclang questions, and the oracle report's section 3.3 class closes. A
  check at start-up that `clang --version` matches `clang_getClangVersion()` costs one launch, cached like the target
  is today, and catches a broken installation. The clang C++ API is not used, so the LLVM version stays as easy to
  change as today.
- **A without B is two compile paths.** The in-process path would serve clang configurations and today's launched path
  gcc's, with their tests. The gain is 4 to 9% of a cold build on 24 cores. That is not minimal.
- **A with B** replaces the clang binary by the library it is made of, so the same-build guarantee no longer needs a
  version check. It adds the C++ API's version lock (section 9) and the process-wide hazards of section 4, for speed
  (15 to 45 ms cold, 5 to 14 ms on an edit here, about 85 ms cold on 4 cores) and a PCH of libclang's parse.

So B is the precondition for A, not the other way round, and B delivers the accuracy on its own.

## 9. Line counts and risks

| Change | Added | Removed | Net |
|---|---|---|---|
| B alone (section 5) | 200 to 300 | 750 to 900 | −450 to −700 |
| A on top of B: in-process compile, link job through the driver library, thread pool, diagnostics per compile, crash recovery, ASan options | 250 to 350 | 120 (`run_parallel`'s processes, `compile_and_link`, `compiler_identity`, finding the binary) | +130 to +230 |
| A without B (gcc path kept) | 250 to 350 | 0 | +250 to +350 |
| Not built under B: the oracle report's changes B and C | | | avoids +210 to +350 |

Risks:

- **The C++ API breaks with every LLVM release.** libclang's C API is stable; `libclang-cpp`'s is not. In LLVM 20,
  `CompilerInstance::createDiagnostics` takes a virtual file system first, and later releases change how
  `DiagnosticOptions` is passed; this is from LLVM's release notes as I recall them, not checked here, since only
  LLVM 18's headers are installed. A would keep the C++ calls in one file with version guards
  (`CLANG_VERSION_MAJOR`), and `LLVM_CONFIG=…` would choose only among the versions the guards cover. B alone has
  none of this.
- **The LLVM version becomes the language's.** Under B, which C23 Cove accepts follows the one clang: `constexpr` needs
  19, C23's enum constant types 20. Upgrading LLVM changes answers (enum types, warnings), which the caches already
  key on through libclang's version.
- **Size.** With A, cove depends on `libclang-cpp18` (63 MB) besides what it loads today; with B alone, on the
  `clang-18` package, which depends on the same library. Either way gcc's 92 MB can go from the image.
- **Building cove.** A adds one translation unit that includes clang's large headers: about 5 s to compile and 8 s
  through clang-tidy, and the ASan options of section 2. B alone changes nothing in the build.
- **Accuracy if B is done halfway.** A clang-only Cove that still accepts any `clang` on the PATH keeps two
  implementations whenever that clang is another version (Apple's, apt.llvm.org's 20 beside Ubuntu's 18). The clang
  must be found beside libclang, not named by the user.

## 10. Verdict

A is not worth doing for speed. In-process compiling works and removes the launches: about 25 ms of each clang
compile, half of a one-file edit's compile time and a third of a cold build's compiler time on 24 cores. But the
compiler is only part of a build, the link dominates release edits, and nothing changes when nothing changed. On the
30-module project, the gain is 15 to 45 ms of a 380 to 490 ms cold build. Against that stand clang's unstable C++ API,
process-wide hazards (`-mllvm`, plugins, crashes) and a second compile path as long as gcc stays.

B is worth doing if the user accepts a clang-only Cove. It is the accurate-information rule's answer to the oracle
report's finding, closing that class of silent wrong answers by construction rather than by confirming libclang's
answers in another compiler's run. It removes more code than it adds (about −450 to −700 lines in `src/`). It makes
the oracle report's changes B and C unnecessary, and it closes 7 known gaps. Its cost is gcc: users who build
`cove emit`'s output with gcc, and the documents' promise that either compiler works. It needs LLVM 19 or later for
spec 7.1's `constexpr`, and LLVM 20 is the natural choice on Ubuntu 24.04.

Order, if B is chosen: first the oracle report's change A (one staging of the C file), then B on LLVM 20 with the
clang beside libclang, moving the four probes into libclang questions. A can follow if builds on smaller machines or
heavy headers show the need. A PCH of libclang's parse per C file is then its strongest argument.

## 11. Questions for the user

1. **Clang only.** Drop gcc as a C compiler, so that the compiler that builds is libclang's own build and every answer
   comes from one implementation? This changes the README's and the rationale's promise that gcc 13 or clang 18 builds
   the output, and makes `cove emit`'s output clang's C.
2. **The LLVM version.** If clang only: move from LLVM 18 to LLVM 20 (in Ubuntu 24.04's updates), which builds C23
   `constexpr` objects and gives enumeration constants C23's types? Or stay on 18, and make `constexpr` objects an
   error naming the clang version?
3. **Which clang.** Run the clang binary beside libclang, with no `cc`, `--cc` or `$CC` (recommended)? Or keep a
   `cc` setting that must name a clang of libclang's version, checked at start-up?
4. **In-process compiling (A).** Leave it for later, as recommended? Or do it with B, accepting clang's C++ API and its
   version lock for 4 to 9% of a cold build here and more on machines with few cores?
5. **The enum rounds.** With enum types asked lazily of libclang, should the rounds of `decide_enum_types` go, which
   would also close enum-types.md's one gap? This needs a closer look before it can be promised.
6. **Outside this report:** compile a single file's C files in parallel in `cove build`, as `cove run` already does.
   That takes `tests/run/generics` from 245 ms to about 75 ms of compiler time, whatever is decided above.
