# What the C side answers: one oracle or the current split

Date: 2026-12-03. Scope: research on whether a compiler written today would ask the C side (libclang and the
configured C compiler) through one "C oracle", with one question interface and one cache key, in place of the
mechanisms that grew one plan at a time. Section 1 lists every place the compiler asks the C side, with its stage,
key and cost. Section 2 reports what probes on small projects measured: launches, parses, timings and invalidation.
Section 3 asks whether the mechanisms are duplicated or inconsistent, and shows three programs on which libclang's
answers and gcc's disagree. Section 4 tests whether libclang can be made to read headers as gcc does. Section 5 goes
through the known gaps of the five area files and says, for each, whether an oracle would close it. Section 6
sketches what a rewrite would build and how today's code could get there, with rough line counts. Section 7 makes
the case against the idea. Section 8 gives the verdict, and section 9 the questions the user would need to decide.
Sections 1, 3 and 5 cite main as of `cf9f3ce2`. The probes ran the debug compiler of the `supported-c` worktree
(main plus that in-progress plan's five commits, built 2026-12-03), because `build/debug_checked/cove` (2026-11-30) and
`build/release/cove` (2026-11-28) are older than the enum probes and macro-definitions. The probe projects were in the
session's scratchpad and were not kept; the code they ran is quoted.

## Summary

- **The single-oracle shape already exists on the libclang side.** Every question asked after the headers are read,
  from the parser, the resolver, the checker, the clash check and the mocks, goes through one function,
  `HeaderReader::ask` (`src/sema/c_headers.cpp:3224`), with one key (the context key, the scope and the snippet),
  one in-memory table and one cache file. The compiler side is one file, `src/backend/c_probe.cpp`, whose four runs
  share the helpers that launch the compiler, read its errors and keep caches in one format. A rewrite would not
  find eleven mechanisms to merge. It would find two, and those two exist for a reason.
- **The split is principled, and it cannot be removed.** libclang gives structure and open-ended answers: cursors,
  tags with members, places, doc comments, preprocessing records, and the type of any expression. The configured
  compiler gives closed answers, yes or no, only through its error lines, but they are the build's: which lines
  `#if` keeps, whether a name exists, which of 14 integer types an enum has. clang 18 cannot be made to read headers
  as gcc does: with gcc's predefined macros, glibc's `stdio.h` and `math.h` fail, and gcc's `immintrin.h` fails with
  any macros (section 4).
- **The real problem is that there are two C implementations, and libclang's answer wins silently.** With gcc as
  the C compiler, `cove check` accepts three programs that go wrong in the build (section 3.3): a header typedef that
  is `int` for clang and `long` for gcc makes Cove call `impl int`'s method on a `long`, so the program prints 4
  where C says 8, with only a C warning; `BITINT_MAXWIDTH`, which libclang's `limits.h` defines and gcc 13's does not,
  passes the check and fails the C compile; an `[[export("FLT_SNAN")]]` variable, a macro only gcc's `float.h`
  defines, passes the clash check and fails in the generated header. All three pass with `--cc clang`.
- **What would actually be duplicated is the module's C file.** It is written out five ways, by `context_source`,
  `question_source`, `kept_probe`, `c_file_prefix` with `directive_chunks`, and `enum_context`, with the prelude
  before the headers, after them or absent, and `-D` flags as flags or as `#define` lines. The in-progress
  `supported-c` plan already removes a module's own lines from libclang's C file, which makes one function enough.
- **Invalidation is global.** All the caches except the conditionals' and the target's are keyed on the header
  cache's digest, which covers every context. Adding a comment to a one-line header that only `main` imports made
  `cove check` read all 12 contexts again: 29 libclang parses (about 380 ms of libclang) and both compiler runs.
  This overlaps idea 3.
- **Of the 30 known gaps in the five area files (plus preprocessor.md's 2), a unified oracle as such closes none.**
  The changes in the next bullet close 3 or 4 and make about 6 easier. The other 20 or so are about C itself
  (markers, include guards, stand-ins), visibility policy, messages or the backend.
- **Recommendation: no oracle class. Build three smaller things instead.** First, one staging function for the
  module's C file. Second, macros (their presence and definitions) from the configured compiler, by `-E -dM` or
  `-dD`, as c-headers.md already recommends. Third, an authority rule: an answer that depends on the implementation,
  which libclang gives (a C name's existence, a typedef's or object's type, a macro's value), is confirmed in the
  compiler run the names probe already makes, and a disagreement becomes "cannot tell" or an error. Rough cost:
  +250 to +400 lines, −70, mostly in `c_probe.cpp`. Per-context cache keys are idea 3's to build.

## 1. Inventory

Each row is one kind of question. "Stage" uses CLAUDE.md's numbering. Times were measured as section 2 describes.

| # | Question | Asked of | Asked by (file:line) | When | Cache and key | Cost |
|---|---|---|---|---|---|---|
| 1 | target triple, `-dumpmachine` | compiler | `c_target`, `c_probe.cpp:988`; called at `main.cpp:1128`, again at `main.cpp:624` when packages add flags | before the import pre-pass (stage 1), which picks target files | `<cache home>/cove/target/<command_key>`, shared by every project | 1 launch, once per compiler and flags on the machine |
| 2 | which lines `#if` keeps, and which files the run included | compiler, `-E` | `decide_conditionals`, `c_probe.cpp:848`; `main.cpp:689`, and `main.cpp:1004` for `cove test`'s unloaded files | after lexing, before libclang (stage 2) | `cove-c-kept.cache`: `command_key`; per module, the digest of the probe text without `#line`; the digest of the files the run included | 1 launch for every module with a conditional; none without one |
| 3 | each module's C file: declarations, tags, members, places, doc comments, inclusions, reliance | libclang | `HeaderReader::parse`, `c_headers.cpp:2305`, from `CReader::read` (`main.cpp:689`) | stage 6, before the parser | `cove-c-headers.cache`: libclang's version, a digest of the cove executable, libclang's arguments, and every context key (`cache_key`, `c_headers.cpp:2369`); valid while every file read has its digest | 1 parse per distinct C file |
| 4 | each macro by place: value, address, typedef and gone probes, roles, expansions | libclang | `read_macros`, `c_headers.cpp:1704` | same | same file | 1 more parse per C file with macros |
| 5 | which file defines `assert` | libclang | `assert_file`, `c_headers.cpp:2858` | same | same file (`assert_file` line) | 1 parse |
| 6 | a function-like macro call: type, declaration or expression | libclang | `CReader::macro_call` via `ModuleTypeOracle::macro_call`, `collect.cpp:703`; parser `parser.cpp:840` | stage 2, both passes | `cove-c-macros.cache`: the header digest; per answer, a digest of the context key, scope and snippet (`ask`, `c_headers.cpp:3224`) | 1 parse with a precompiled preamble per context, then 1 reparse per new question |
| 7 | does a call declare at file scope | libclang | `collect.cpp:709` | stage 2 | same | same |
| 8 | the roles of a call's arguments, any other shape | libclang | `collect.cpp:689`; `resolve.cpp:1676` | stages 2 and 3 | same | same |
| 9 | the type, value, address and effects of a macro call with Cove stand-ins | libclang | `check_macros.cpp:163`, `:204` | stage 4 | same | same |
| 10 | an object-like macro's value at its use; string literal pieces; a prefixed character constant's type; a member a macro replaces | libclang | `check_macros.cpp:514`, `:293`; `check_expr.cpp:589`; `check_type.cpp:711` | stage 4 | same | same |
| 11 | does a Cove declaration's C name clash with the module's C file | libclang | `check_c_name`, `check_c_names.cpp:145` | stage 4 | same | same |
| 12 | can a mocked C function return (`noreturn`) | libclang, with `-Wreturn-type` | `CReader::returns`, `c_headers.cpp:3620`, from `tests.cpp:295` | stage 8 | same; a unit of its own (`question_unit`'s `warnings`) | same |
| 13 | names nothing the frontend reads declares | compiler, `-fsyntax-only` | `probe_c_names`, `c_probe.cpp:767`; `main.cpp:734` | after resolution, before type checking | `cove-c-probe.cache`: the header digest plus `command_key`; per name, the digest of the module's probe C and the slot | 1 launch, only when there is a name to ask |
| 14 | each enum's underlying type and its constants' types | compiler, `-fsyntax-only` | `probe_enum_types`, `c_probe.cpp:895`; `main.cpp:740`, in rounds from `ask_in_rounds`, `check_constant.cpp:663` | during type checking | `cove-c-enums.cache`: the header digest plus `command_key`; per question, the digest of its context and first piece | 1 launch per round that asks something |
| 15 | pkg-config flags | `pkg-config` | `pkg_config`, `cc.cpp:571` | before stage 6 | none, unless `[pkg.<name>]` gives the flags | 2 launches per package |
| 16 | the build itself | compiler | `cc.cpp` | stage 5 | object files and `.d` files | 1 launch per changed `.c` |

Rows 6 to 12 are one mechanism. Each is a snippet passed to `ask` (the convenience functions `macro_call`,
`macro_roles` and `returns`, `c_headers.cpp:3611-3630`, only build snippets), parsed after the module's C file in
the reader's last unit (`question_unit`, `c_headers.cpp:2893`) and read by one function, `read_answer`. Rows 13 and
14 share `syntax_errors` (one launch, `c_probe.cpp:222`), `probe_line_at` (errors read by `#line` names),
`command_key`, `cache_key`, `read_cache`, `write_cache` and `c_digest`; row 2 shares the last four. Rows 3 to 5 are one
parse model, `HeaderReader`, whose `Context` holds what rows 6 to 12 then read.

## 2. Measurements

Libclang parses were counted with an `LD_PRELOAD` shim that wraps `clang_parseTranslationUnit2` and
`clang_reparseTranslationUnit` and prints each call's options and time; compiler launches with
`strace -f -e trace=execve`. The times are libclang's own, inside a debug cove. libclang is not built with ASan, so
they are close to a release build's; the totals of the debug cove are not.

Project `p`: two modules, each importing `stdio.h` and a header `vec.h` with `#define VEC(T) struct { T *items;
size_t len; }`, one `#if defined(__x86_64__)`, one Cove enum, one header enum, a `VEC(int)` declaration and a
`SQUARE(x)` call.

Project `q`: one module importing `std::io`, `std::string`, `std::vec` and `std::libc`, which bring 12 distinct C
files.

| Run | Compiler launches | libclang parses | libclang time |
|---|---|---|---|
| `p`, cold | 3 (`-E`; names; enums, two files in one run) | 1 context, 1 macro probe, 1 question unit, 1 reparse | about 30 ms |
| `p`, warm | 0 | 1 question unit | about 8 ms |
| `q`, cold | 2 (names: `__builtin_expect`, `__builtin_unreachable`; enums) | 12 contexts, 12 macro probes, 1 `assert.h`, 2 question units, 2 reparses | about 380 ms |
| `q`, warm | 0 | 0 | 0 |
| `q`, after a comment is added to a one-line header only `main` imports | 2 | all 29 again | 360 to 410 ms in three runs |

Three findings:

- The warm cache works. A check with nothing changed asks nothing, except for an answer the cache cannot keep: `p`'s
  `VEC(int)` defines a struct without a tag, which macro-calls.md says is not cached across runs, and it costs one
  question unit on every warm run.
- A compiler launch costs about 10 ms (20 runs of `cc -fsyntax-only` or `cc -E` over four libc headers took
  0.19 s). The compiler side is cheap. Most of the cost of a cold check is libclang: two parses per distinct C file.
- Invalidation is all or nothing. `c_headers_digest`, the header cache's first line, keys the macro answers
  (`load_answers`, `c_headers.cpp:3364`), the names cache and the enum cache (`cache_key`, `c_probe.cpp:90`). One
  edited header therefore invalidates every context and every answer of every module.

## 3. Duplicated, inconsistent, or one mechanism?

### 3.1 Already one mechanism

The hypothesis was that a probe was added for each new need, each with its own staging, cache and key. That is true
of the history, but it no longer describes the code. On the libclang side, the 12 call sites of rows 6 to 12 pass a
snippet to one `ask`, and the answer they get back, `MacroAnswer`, has grown fields (`value`, `addressable`, `roles`,
`accesses`, `effects`, `falls_off`, `references`) rather than siblings. On the compiler side, the names and enum
probes are two encodings of one technique: write C after the module's C file, give each question its own `#line`
name, run `-fsyntax-only -w -fmax-errors=0` once, and read which lines failed. The target and conditionals runs use
the same cache format. The four cache files differ in key, not in format, and each key is close to the question's real
dependency set (section 7).

### 3.2 Real duplication: five stagings of the module's C file

| Writer | Used for | Order | `-D` and `-U` |
|---|---|---|---|
| `context_source`, `c_headers.cpp:2227` | libclang's read (rows 3, 4) | command-line lines, headers with `#line`, point markers, own lines; no prelude | as `#define` lines |
| `question_source`, `c_headers.cpp:2250` | libclang's questions (rows 6 to 12) | command-line lines, headers, prelude, own lines (`Code`) | as lines |
| `kept_probe`, `c_probe.cpp:337` | `-E` (row 2) | prelude, headers with `#line`, own lines with markers | as flags |
| `c_file_prefix`, `emit_c.cpp:1161`, then `directive_chunks` | names probe (row 13), header enums (row 14) | prelude, headers without `#line` (`c_includes`, `emit_c.cpp:416`), own lines | as flags |
| `enum_context`, `c_probe.cpp:635` | Cove enums (row 14) | the prelude alone | as flags |

The generated C, which is what is actually compiled, includes `cove_types.h` (the prelude) first and the headers
after it (`<module>.types.cove.h`). So libclang's read is the one staging that has no prelude, and its questions put
the prelude after the headers. That choice is deliberate: there it ends the precompiled preamble, which questions in
both scopes share. The differences matter only where a header looks at what the prelude defines (`int128_t`,
`COVE_VECTOR_TEST`, or `nullptr` and `static_assert` before C23), which is rare. The structural point is that five
functions decide what "the module's C file" is, so a sixth question, or idea 2's Cove prototypes, has five places to
change. The `supported-c` branch (in progress, 2026-12-03) makes a module's own lines no part of the C file libclang
reads ("own lines are no part of the C file libclang reads, so a module's `.c` and the headers Cove prints read the
same macros"), which leaves prelude, command line and headers: little enough for one function.

### 3.3 Real inconsistency: two C implementations

libclang is called with `--target=<the compiler's triple>` and the build's flags (`main.cpp:668-672`), but it is
still clang 18. It has clang's predefined macros (`__clang__`, `__GNUC__` 4) and clang's resource headers. The
header cache of `p` lists `/usr/include/clang/18.1.3/include/stddef.h` and `stdarg.h`. The conditionals cache of the
same check lists `/usr/lib/gcc/x86_64-linux-gnu/13/include/stddef.h` and `stdarg.h`. These are two different
implementations of the same headers, and each answer is taken from one of them:

- From the compiler: kept lines, whether an undeclared name exists, enum types (spec 7.4: "Cove asks the C compiler
  that the build uses, the only exact source").
- From libclang: every declaration, typedef, macro and its value (`clang_Cursor_Evaluate`), macro call types, the
  type of `u'a'` and `L'a'`, string-literal concatenation, member macros, `noreturn`, and the clash check (spec 2.4:
  a macro call "is what libclang reads it as after that C file").

For `std::libc`'s 14 headers, `gcc -dM -E` and `clang --target=x86_64-linux-gnu -dM -E` agree on 1,254 of the 1,379
macro names both define. 125 definitions differ, 25 of them public. Most of those differ only in spelling
(`INT_MIN`), but `FLT_ROUNDS` is the constant `1` for gcc and `(__builtin_flt_rounds())` for clang. 261 names are
gcc's only (the `DEC*` and `*_SNAN` macros among them) and 179 are clang's only (`BITINT_MAXWIDTH` among them).

Three probes show the consequence. The default compiler is gcc 13. Each `cove check` printed nothing.

```c
// include/cc.h
#ifdef __clang__
typedef int which_t;
#else
typedef long which_t;
#endif
```

```cove
import std::io;
import c "../include/cc.h";

impl int {
    int width() const {
        return 4;
    }
}

impl long {
    int width() const {
        return 8;
    }
}

int main(void) {
    which_t w = 0;
    io::printf("Cove says %d, C says %zu\n", w.width(), sizeof(w));
    return 0;
}
```

```console
$ cove run
source/main.cove:18:68: warning: passing argument 1 of 'main__int__width' from incompatible pointer type [-Wincompatible-pointer-types]
Cove says 4, C says 8
$ cove run --cc clang
Cove says 4, C says 4
```

```cove
import std::io;
import c "limits.h";

int main(void) {
    io::printf("%d\n", (int)BITINT_MAXWIDTH);   // check: silent; build: 'BITINT_MAXWIDTH' undeclared
    return 0;
}
```

```cove
import std::io;
import c "float.h";

[[export("FLT_SNAN")]] double my_snan = 0;     // check: silent; build: error in main.cove.h

int main(void) {
    io::printf("%g\n", my_snan);
    return 0;
}
```

The first shows a silent wrong answer: Cove chose a method from libclang's type, and the program runs with a
different result. Only a C warning shows it, and gcc 14 makes that warning an error. The other two are false "no
error" results that the build then contradicts. All three break the cornerstone that Cove's answers are exact or say
plainly that they cannot tell. checked-names.md records the second kind ("libclang is not gcc, so a declaration
libclang sees and the compiler does not binds or is left to C, and only the build reports it"), and c-headers.md
records a related one for guards. Neither records the first kind, a type that differs. Neither the spec nor the
ssot files state which of the two implementations is the authority when they disagree.

## 4. Can libclang read as the compiler does?

If libclang could be made to read headers as gcc does, one oracle could ask it everything. clangd's
`--query-driver` takes the system include directories and the target from gcc, and EDG-based tools such as Coverity
go further and configure their front end with the native compiler's predefined macros. Both were tested with
clang 18, standing in for libclang 18, over gcc 13's search list:

```sh
GCCINC="-nostdinc -isystem /usr/lib/gcc/x86_64-linux-gnu/13/include -isystem /usr/local/include \
        -isystem /usr/include/x86_64-linux-gnu -isystem /usr/include"
echo | cc -std=c2x -dM -E -xc - > gcc_macros.h
clang -std=c2x -fsyntax-only $GCCINC t.c                                # gcc's directories, clang's macros
clang -std=c2x -fsyntax-only -undef $GCCINC -include gcc_macros.h t.c   # gcc's directories and macros
```

| Header | gcc's directories | gcc's directories and macros |
|---|---|---|
| `stdlib.h`, `string.h`, `stdint.h`, `stddef.h`, `stdarg.h`, `stdatomic.h`, `complex.h`, `float.h`, `limits.h`, `threads.h`, `pthread.h` | 0 errors | 0 errors |
| `stdio.h` | 0 | 2: `'__malloc__' attribute takes no arguments` (glibc's gcc 11 form) |
| `math.h` | 0 | 8: `unknown type name '_Float128'` |
| `immintrin.h` | 20 (the limit): `__builtin_ia32_bsrsi` undeclared, `__rdtsc` redefined | 20 |

The directories alone work for the plain C headers, but the headers still take their `__clang__` branches, so the
disagreement in section 3.3 stays. Adding gcc's macros breaks `stdio.h` and `math.h`, and gcc's own intrinsic
headers do not parse in clang at all. libclang therefore cannot be made into gcc. It can at most be told where its
reading and gcc's differ, and only the compiler can tell it.

## 5. The known gaps

"Closes" means the gap goes away. "Easier" means one place to change instead of several. "Irrelevant" means the
gap is about C itself, about policy, or about another stage. Changes A, B and C are those of section 6.

### c-headers.md (12 on main)

| Gap | Verdict | Why |
|---|---|---|
| A Cove name spelled like a macro of `stdarg.h` or the prelude's `COVE_` macros, left to C; guards and unknown-typed members | easier (A) | the prelude and `stdarg.h` become part of the one staged C file, so their macros join the table; the member part is irrelevant |
| A guard writes libclang's definition, which the compiler reads differently (clang's `stdatomic.h`) | closes (B) | definitions from the configured compiler, as the gap's own note recommends |
| `#pragma pop_macro` leaves no record in libclang 18, so `shape_unknown` | closes for definitions (B) | `-dM` prints the definition in effect after the headers, which with `supported-c` is the only place there is; typing still uses libclang's expansion |
| A `static` reached by a test file, with a name of the module's own `#include` | irrelevant | removed by `supported-c` |
| Transitive visibility: a shared guarded sub-header's name belongs to the module below | irrelevant | include guards and the first-brought rule |
| Strict visibility's private files are a naming convention | irrelevant | policy |
| Without the cache, every context is read again; any change reads every context | easier, but idea 3's | per-context keys; measured in section 2 |
| The cache does not notice a header now found earlier, `__has_include` or `CPATH` | easier (A) | the same blind spot is in four caches; one key function would fix it once; seeing a header found earlier still needs the directories searched before each file, which neither tool reports directly |
| A macro typed with parentheses but printed bare (`CUR->x`) | irrelevant | printing; idea 4's |
| A file-scope `#include` relying on Cove declarations | irrelevant | removed by `supported-c`; otherwise idea 2's |
| Costs: the address probe, `-DNDEBUG`'s extra context, header bodies | easier | a lazy question for macros used as receivers needs no oracle; idea 3 for the rest |
| The incomplete-tag message names headers by their last component | irrelevant | message text |

### macro-calls.md (9)

| Gap | Verdict | Why |
|---|---|---|
| `CAT(SEL_, a)(b)`: a marker's role may not be the real call's | irrelevant | markers; libclang gives no expanded tokens |
| An argument behind a syntax error that hides its marker | irrelevant | same |
| `.` where `->` is needed, a macro naming its own object, a designated initializer | irrelevant | check logic |
| A spanned argument the macro uses apart | irrelevant | C's grammar |
| Editor features for member names in arguments | irrelevant | editor-accuracy's |
| A macro type with an untagged struct is one type per call text, not cached | irrelevant | answer encoding; measured as one question parse per warm run |
| A call C cannot type with stand-ins | irrelevant | inherent to stand-ins |
| Declarations a call expands to outside a body | irrelevant | idea 2's |
| An expansion that names a Cove function by its C name | easier (A) | the Cove declarations idea 2 prints would go into the one staging function; the gap's 15 lines, otherwise |

### checked-names.md (1, in three parts)

| Gap | Verdict | Why |
|---|---|---|
| libclang is not gcc: a declaration libclang sees and the compiler does not | closes (B for macros, C for declarations) | presence from the compiler's macro list; existence of each bound declaration confirmed in the names run |
| An unguarded header that a `.cove` file includes is included twice | irrelevant | removed by `supported-c` |
| Names inside a macro's replacement text are C's | irrelevant | C's rule |

### enum-types.md (1)

| Gap | Verdict | Why |
|---|---|---|
| An error inside a `typeof` reported with a round's types | irrelevant | diagnostics are not held during rounds |

### generated-c.md (5)

| Gap | Verdict | Why |
|---|---|---|
| Renaming a module only by case on a case-insensitive file system | irrelevant | file handling |
| clang 18 rejects C23 `constexpr` objects | irrelevant | the compiler's version |
| Clashes left to the C compiler (copies, `copy_includes`, unspellable types, two Cove declarations of one C name) | easier for one part (B) | a macro only gcc defines (`FLT_SNAN`, section 3.3) is in the compiler's macro list; the rest is idea 4's |
| Copies and instances claim names only while printing | irrelevant | idea 4's |
| A compatible declaration left out only for the own C file's headers; attributes not compared | irrelevant | backend |

### preprocessor.md (2 on main)

| Gap | Verdict | Why |
|---|---|---|
| Own lines other than conditionals reach libclang, their macro meaning not applied | irrelevant | removed by `supported-c` |
| The conditionals cache does not notice a header now found earlier | easier (A) | same as c-headers' |

Count: of 30 gaps, none closes because of a unified oracle as such. B and C close 3 or 4 (the two guard gaps, the
existence half of checked-names, and the gcc-only macro clash), A and idea 3 make about 6 easier, and about 20 are
irrelevant. Gaps that are inherent to C, or to probing C through markers and stand-ins, make up most of
macro-calls.md and do not move.

## 6. What a rewrite would build

A compiler written today would keep the two mechanisms and make three things explicit that are implicit now.

**A. One C file per module, staged once.** A function that writes the module's C file for every consumer:

```cpp
/** The C every question about `module` is asked after: the prelude, the command line's lines, its headers. */
struct CFile {
    std::string key;   // what the text depends on: header lines, visibility, command-line lines
    std::string text;  // as the generated C sees it, the prelude first
};

CFile c_file(const Program &program, const Module &module, CFileUse use);  // use: Read, Question, Preprocess, Probe
```

`use` keeps the differences that are justified: point markers for the read, the end of the preamble for questions,
`#line` names for the compiler's runs. `context_source`, `question_source`, `kept_probe`, `c_file_prefix` together
with `directive_chunks`, and `enum_context` call it. After `supported-c` merges this is about +40 and −70 lines, and
idea 2's Cove prototypes then have one place to go.

**B. Macros from the configured compiler.** One `-E -dD` run over each distinct C file prints every `#define` and
`#undef` in order, from which the definitions in effect after the headers follow. It could be the run that
`decide_conditionals` already makes, extended to every context. `CName::definition` and the presence of each macro
come from it, so a guard writes gcc's definition, a name only libclang's headers define is not declared, and a
macro only gcc's define is known (and asked of libclang for its type, which libclang cannot give: "cannot tell").
About +60 to +100 lines, and one launch that already exists.

**C. An authority rule for answers that depend on the implementation.** libclang proposes and the compiler confirms.
The names run (row 13) would ask, besides the names nothing declares, each C name the program uses that libclang
binds. A declaration is confirmed by existence, with the probe the names run already writes. A typedef, variable or
function is confirmed by its type, with the pointer-compatibility test the enum probe already uses:

```c
#line 1 "cove-confirm-0-3"
_Static_assert(_Generic((which_t *)0, int *: 1, default: 0), "");   /* libclang: which_t is int */
#line 1 "cove-confirm-0-4"
_Static_assert((CC_MAJOR) == 4, "");                                 /* libclang: the value 4 */
```

A failed line becomes the reason "libclang and the C compiler 'cc' disagree about the type of 'which_t'", given as
an unknown type with that reason (machinery that exists since `unknown-reasons`). For existence it becomes the
"not declared" error. A type Cove cannot spell cannot be confirmed. It keeps libclang's answer, which would need its
own ssot line, or becomes "cannot tell", which is the user's call (question 3). The run happens on every cold check
instead of only when an unknown name exists. That adds about 10 to 20 ms cold and nothing warm, cached under the
names cache's key. About +150 to +250 lines in `c_probe.cpp`, +30 in the checker. When the compiler is clang 18
itself, every line passes.

**Not built: one `COracle` class over both sides.** It would move `ask` and the four runs behind one interface
(+250, −200), and close no gap. Section 7 says why one interface and one key would be worse.

**Order.** A after `supported-c`, then B (which closes two c-headers gaps on its own), then C. Idea 3's per-context
keys can come in any order: B and C add keys only per C file.

## 7. The case against one oracle

- **The questions are asked where their inputs first exist.** The target picks target files before any module is
  read. The kept lines decide what libclang reads, so they come before it. Unknown names exist only after
  resolution, and enum questions only once constants evaluate, sometimes over several rounds. An oracle "consulted by
  every stage" is what `Program::c_reader` already is for libclang. The compiler side is batched at stage boundaries
  because it has to be.
- **Lazy in process against batched out of process.** A libclang question costs a reparse of a kept unit with a
  precompiled preamble, a few milliseconds, so it can be asked lazily from anywhere. A compiler question costs a
  process launch of about 10 ms, so the questions of a stage have to be batched into one run, and the
  closed form (`_Static_assert`, `#ifdef`, error lines) is the only way gcc reports anything. One interface would
  either make libclang batch, losing laziness, or make the compiler lazy, multiplying launches.
- **One key would invalidate more.** Each cache's key today is close to its dependency set. The target depends on
  the compiler and the flags only, and is shared across projects. Keyed on header contents, it would run
  `-dumpmachine` after every header edit. The conditionals cannot depend on the header digest, which does not exist
  yet when they are decided. The one key that is too wide is the shared `c_headers_digest`, which is the opposite of
  unification: it is the reason one edited header invalidates everything (section 2).
- **The answers are different in kind.** libclang returns trees (types with tags and members, places, references,
  roles). The compiler returns a bit per line. A common `Answer` type would be a union of the two, and the call sites
  would branch on it.
- **libclang cannot be replaced, and gcc cannot be emulated** (section 4).

What holds of the hypothesis: the C file is staged five ways, the authority between the two implementations is
nowhere stated, and the caches are chained to one global digest. These are what A, B and C fix. None of them needs
the oracle.

## 8. Verdict

Not worth it as stated. The libclang side is already one oracle, the compiler side is already one module, and the
split between them follows a real difference: structure and open-ended types against the build's own closed answers.
A rewrite would come out with the same two mechanisms. What it would do differently is smaller and more useful:
one staging of the module's C file, macros taken from the compiler that builds, and a stated rule that libclang's
implementation-dependent answers are confirmed by that compiler. Section 3.3's probes show that, without the third,
`cove check` can be silently wrong with gcc. That is a correctness issue under the 2026-11-30 decision, whatever
happens to the architecture.

## 9. Questions for the user

1. **Authority.** When libclang and the configured compiler disagree, is the configured compiler the authority for
   every answer, as for enums and unknown names (checked-names.md, 2026-11-30)? Or does the spec's "as libclang
   reads it" (2.4) stand for macro calls and header declarations, with the disagreement recorded as a known gap?
2. **Confirmation (C).** If the compiler is the authority: confirm each C name the program uses, for existence only
   (closes `BITINT_MAXWIDTH`), also for types (closes `which_t`), or also for macro values (`FLT_ROUNDS`, `CC_MAJOR`)?
   Each adds lines to the names run, none adds a launch, and the run then happens on every cold check.
3. **What cannot be confirmed.** A type Cove cannot spell in C (an untagged struct, a type it does not model) cannot
   be confirmed. Keep libclang's answer with an ssot gap line, or make it "cannot tell"?
4. **Macros from the compiler (B).** Take header macros' presence and definitions from the configured compiler
   (`-E -dD` per C file), as c-headers.md's guard gap already recommends, and with it close the gcc-only macro clash?
5. **Order.** Wait for `supported-c` to merge before staging the C file once (A), since it removes a module's own
   lines from libclang's C file?
6. **The class itself.** Is a single `COracle` interface over libclang and the compiler wanted for its own sake?
   The recommendation is no, as it closes no gap and section 7 counts against it.
