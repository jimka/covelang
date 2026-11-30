---
depends-on: [agent-queries]
---

# Checked Names and Calls — Implementation Plan

## Overview

`cove check` reports a name that nothing declares and a call with the wrong number of arguments, before the C compiler sees either. Today both reach the C compiler. A name the frontend cannot resolve is taken to be C: [src/sema/resolve.cpp:531](../src/sema/resolve.cpp#L531), `bind_c_name`, leaves `NamePath::c_decl` null, and the backend prints the name as written. No call's argument count is checked: [src/sema/check_expr.cpp:209](../src/sema/check_expr.cpp#L209), `check_argument_conversions`, only checks conversions. So VS Code, whose diagnostics come from `cove check`, shows nothing for `twise(3)` or `twice(1, 2)`, and `cove build` prints gcc's `implicit declaration of function 'twise'` and `too many arguments to function 'a__twice'`.

The frontend resolves names to C because it cannot see everything C sees. It reads the `import c` headers through libclang, but not a `.cove` file's own preprocessor lines: its `#define`s, the headers its `#include`s bring, and the lines its `#if`s skip. It has no record of the names a header declares that the module may not see. And it cannot know what only the C compiler knows: its builtins (`__builtin_expect`), its predefined names (`__func__`), and declarations a header gives that compiler but not libclang. This plan makes that information available, then decides each name and call once:

- Each module's preprocessor lines join the C file libclang reads for it (`src/sema/c_headers.cpp`). That needs lexing to move before the headers are read (`src/main.cpp`, `src/parse/parser.cpp`).
- Name resolution binds each name or records a finding, in one function (`Resolver::check_bound`). A name it cannot place is a question for the configured C compiler. One `-fsyntax-only` run per check asks all of them (`src/backend/c_probe.cpp`), and its answers are cached. Then the findings are reported (`src/sema/names.cpp`).
- The type checker checks each call's argument count, in one function (`Checker::check_call_arguments`).
- The unused-imports pass loses a workaround the new data makes obsolete (`src/sema/unused_imports.cpp`).

Spec 2.4, 3.4 and 7.6, the rationale, `from-c.md`, the tour, `build.md`, `editors.md`, `ARCHITECTURE.md` items 2 to 6, `CLAUDE.md`'s stage list and eight decision files change with it. A new decision file records this plan's choices.

**Size budget (hard).** `src/` may grow by at most **500 code lines** net, about **780** in all with the doc comments and blank lines the conventions add. Code lines are counted as the size formula in `## Verification` counts them: lines holding only a closing brace count, blank lines and comments do not. The estimate is 491 code lines added and 12 removed.[^budget] Tests and documents are not counted.

---

## Decisions Made by the User

1. This is the first plan of a series of accuracy plans; accurate information for the developer is essential (2026-11-30): "If we can't give the developer accurate information, we might as well stop building Cove."
2. The approach (2026-11-30): where information is missing for a decision, find what is needed and restructure so that it is available, rather than patching; simple, holistic code; no heuristics that guess.
3. The series that follows: `module-c-visibility` (per-module C visibility in the generated C) and `unseen-c-types` (types the frontend cannot see). This plan defines the model they build on (`## What Later Plans Build On`).
4. Rulings on the first draft's questions (2026-11-30):
    - A C name some header of the program declares but the module cannot see is left to `module-c-visibility`, as today.
    - Checking macro arguments, and function-like macro argument counts, are a later plan, `checked-macro-calls`.
    - The C compiler is the authority. A name the frontend is about to report as undeclared, a reserved name included, is first confirmed by one `-fsyntax-only` probe of the configured compiler, with the build's flags. There is one probe per check, run only when there are candidates.
    - This plan takes these parts of `unseen-c-types`: typed `.cove` macros, macros naming types through a typedef probe, the names of `#include`d headers, and program-wide type names for the parser.
    - No false "not declared" error on valid code. A declaration whose type comes from a function-like macro (`VEC(int) *p = …;`) keeps today's behaviour, compiling and unchecked, and is documented as such until `unseen-c-types` lands.

Every other choice below is this plan's and may be changed. Spec section 9's open questions are untouched.

---

## Architecture Decisions

### A module's C file includes its own preprocessor lines

The **C file of a module** is the text libclang reads for it. It holds the `import c` headers of every module the module imports, directly or not, and its own, in `cove_types.h` order (as `file_headers` builds them today, [src/sema/c_headers.cpp:688](../src/sema/c_headers.cpp#L688)). Then come the module's own preprocessor lines, in order. It is the C a module's generated `.c` sees around its Cove code. `HeaderReader::parse` reads that text once per distinct text, as it reads the header list today. This follows the precedent of `headers_source` ([src/sema/c_headers.cpp:532](../src/sema/c_headers.cpp#L532)): an in-memory C file, written with a `#line` before each piece so that libclang's errors point at the `.cove` line.[^c-file]

A module is read when it has an `import c` line or a preprocessor line of its own. A program with neither never calls libclang, as one without headers does today.

### Lexing moves before the headers are read

`read_c_headers` needs each module's preprocessor lines, which only the lexer finds. The lexer runs inside `parse_module_declarations` today ([src/parse/parser.cpp:79](../src/parse/parser.cpp#L79)), after the headers are read ([src/main.cpp:516](../src/main.cpp#L516)). A new `lex_module` fills `Module::tokens` for every module first. `generate_c` calls it before `read_c_headers`, and `parse_module_declarations` parses the tokens it finds. This restructures the pipeline's order, not either stage.[^lex-first]

### What a context records

One parse is a **context**. It gives one `CDeclarations` per header line, as today, and three more entries after them:

| Entry | Holds | Visible in |
|---|---|---|
| `OWN_DEFINES` | the macros the module's own `#define` lines define | the module only |
| `OWN_INCLUDES` | the names declared by files that the module's own `#include` lines bring in first | the module only |
| `HIDDEN` | the names of files that no header line makes visible (strict visibility's non-private files) | nobody; they feed `Program::c_names` |

A context also records the **skipped runs**. Each is a place where the preprocessor skips Cove lines, recorded as the pair of preprocessor lines that open and close it (`#if 0` … `#endif`, `#ifdef X` … `#else`).

What a module's own lines bring is visible in that module with C's meaning, every file its `#include` brings, and is never passed on to importers.[^own-lines] A name starting with `__` is left out of them, as from any header. An own entry records which of the module's preprocessor lines brings it (`CName::directive`). A use on an earlier line is an error, as in C.

### Positions of the module's preprocessor lines are indexes, not line numbers

The cache key and the cached entries name a module's preprocessor lines by their index among the file's preprocessor lines, never by line number. So an edit that only moves them keeps the cache. `Module::directive_lines`, filled by `lex_module`, turns an index back into lines for each module.[^indexes]

### Macros that name a type are type names

Each object-like macro gets a second probe in `type_macros`: `typedef NAME __cove_type_NAME;`. When that probe is a valid typedef, the macro names a type (`CName::names_type`), with the probe's type as `CName::type`, and the parser reads it as a type name. So `#define u8 unsigned char` makes `u8 *p = buf;` a declaration.[^type-macros]

### Type names any header of the program declares parse as types

`ModuleTypeOracle::names_type` reads a name as a type when no Cove declaration, local or visible C name gives it, and some C file of the program declares it as a typedef or defines it as a macro naming a type (`Program::c_type_names`). With strict visibility and only `import c "stdio.h";`, `size_t *sizes = …;` is then a declaration, as the generated C reads it, and `size_t` stays untyped there.[^program-types]

### One function places every unqualified name

After an unqualified name finds no local and no Cove declaration, `Resolver::check_bound` places it, in this order. The first row that applies wins:

| # | The name | Outcome | Example |
|---|---|---|---|
| 1 | binds to a C name that the module's own preprocessor line brings on a later line | error; the name is left unbound | `LIMIT` on line 3, `#define LIMIT 3` on line 5 |
| 2 | is a visible C name of the other kind: a type used as a value, or a value used as a type | error | `int k = size_t;`, `int k = u8;`, `printf x;` |
| 3 | binds to a C name | bound | `printf`, `stdout`, `local_get` from an own `#include` |
| 4 | is on a line the preprocessor skips | unchecked: the C compiler never sees it | `nope();` inside `#if 0` |
| 5 | is a whole argument of a call of a function-like macro or of a name not bound, or starts that argument's `.` or `[]` chain | unchecked until `checked-macro-calls` | `b` in `offsetof(struct Pair, b)`, `base` in `offsetof(Circle, base.x)` |
| 6 | may be declared by an earlier statement of its block that reads as `X * name …` with `X` untyped | unchecked until `unseen-c-types` | `p` after `VEC(int) *p = make();` |
| 7 | is declared by some C file of the program (`Program::c_names`) | left to C, unbound and untyped, as today | `size_t` in a module that sees only `stdio.h` |
| 8 | anything else | asked of the C compiler | `twise`, `__builtin_expect`, `__func__` |

Rows 1, 2 and 8 record a **name finding** in `Module::name_findings`, which `report_names` reports after resolution. The C compiler's answer settles row 8:

| The compiler | Outcome | Example |
|---|---|---|
| knows the name, as a macro, a builtin, a value or a type | left to C, unbound and untyped | `__builtin_expect`, `__func__`, a declaration a header gives gcc but not libclang |
| does not know it | error: not declared, with a note when an imported module declares it | `twise`, `__builtin_expct` |
| cannot be asked (it does not start, or reports an error outside the probe's lines) | warning: Cove cannot tell, with the reason | `twise` with `--cc nosuch` |

A qualified `m::name` keeps its current errors. Rows 4 to 7 keep today's behaviour for cases the user ruled on, each documented with the plan that closes it.[^rows]

### The C compiler decides what the frontend cannot see

For each module with row-8 names, `probe_c_names` writes one probe file per 19 names. A probe file holds the module's C prefix, then one function that asks about each name in a guarded declaration:

```c
// cove_types.h's prelude, every `import c` header in cove_types.h order, the hoisted `#include`s,
// then the module's own preprocessor lines, each after a #line naming its place
#line 1 "cove-probe-0"
void cove_probe__(void) {
#if !defined(twise) && !__has_builtin(twise)
__typeof__(twise) *cove_probe_0__;
#endif
#if !defined(__builtin_expect) && !__has_builtin(__builtin_expect)
__typeof__(__builtin_expect) *cove_probe_1__;
#endif
}
```

One run of the configured compiler checks every probe file of the check: `<cc words> <cflags> -fsyntax-only -w -Wno-fatal-errors -fmax-errors=0 -fdiagnostics-color=never cove-probe-0.c cove-probe-1.c …`. An error the compiler places at `cove-probe-<k>:<3i+3>` means name `i` of probe file `k` is unknown. A name with no error is known. Any other error, or a compiler that does not start, means the run cannot tell, and its first error line or the start failure becomes the reason.[^probe]

The answers are cached in `cove-c-probe.cache` beside `cove-c-headers.cache`. A line is kept per prefix and name, and a run asks the compiler only about names the cache lacks. The cache holds while the header cache's digest, the compiler's command words, the digest of each word's file on `PATH`, and the flags are the same.[^probe-cache]

### Findings are reported after resolution

The resolver records findings and reports none of them. `resolve_names` keeps its meaning (true when resolution reported no error), so type checking runs and `cove check --index` still writes the index while a name is unknown. A name of a finding stays unbound, so the checker gives it the unknown type, as it gives a C name today. `generate_c` then calls `unknown_names`, `probe_c_names` when that list is not empty, and `report_names`, between resolution and type checking. A program with any error emits no C.[^soft-errors]

### One function checks every call's arguments

`check_argument_conversions` becomes `Checker::check_call_arguments(call, function, skipped)`. Every call form already reaches it with the callee's function type ([check_expr.cpp:680](../src/sema/check_expr.cpp#L680), [check_impl.cpp:361](../src/sema/check_impl.cpp#L361), [check_impl.cpp:506](../src/sema/check_impl.cpp#L506), [check_impl.cpp:568](../src/sema/check_impl.cpp#L568)). A call through a struct field gains the call. It checks the arguments after the `skipped` parameters (`self`):

| Callee | Arguments needed | Example |
|---|---|---|
| prototype without `...` | exactly the parameters | `twice(1, 2)`: error at `2` |
| prototype with `...` | at least the parameters | `printf()`: error |
| forwarding call `f(…, ...e)` | exactly the parameters before `...`, `e` aside | `say(fmt, ...args)` with `say(tag, fmt, ...args)`: error |
| unknown type (a function-like macro, a name left to C) | not checked | `assert(x)` |

It also reports a type argument passed to a function; spec 2.4 leaves that to the C compiler today. Neither check runs on a line the preprocessor skips. A C function type without a prototype, which libclang gives only under a pre-C23 `-std` flag, takes any number of arguments.[^no-proto]

### Unused imports use the program's C names

A name left to C marks every import used only when some C file of the program declares it (`Program::c_names`, row 7). A name no header declares marks none: `__func__`, `__builtin_expect`, `b` in `offsetof`. `Program::c_names` holds no built-in or command-line macro, since no file defines one. The `_defines` set of `ImportUses` goes, as a file's `#define`d names now resolve.[^unused]

---

## Public API

```cpp
// src/sema/c_headers.h
struct CName {
    // … existing fields, then:
    /** A function-like macro, whose arguments need not be expressions (spec 2.4). */
    bool function_like = false;
    /** An object-like macro whose expansion is a type, `#define u8 unsigned char`; `type` is that type (spec 2.4). */
    bool names_type = false;
    /**
     * For a name the module's own preprocessor lines bring: 1 + the index into Module::directive_lines of the `#define`
     * or `#include` that brings it, which a use must follow (spec 2.4); 0 for a name of an `import c` header.
     */
    uint32_t directive = 0;
};

struct CDeclarations {
    // … existing members, then:
    /** True if `name` is a type name here: a typedef, or a macro naming a type; a macro hides a typedef. */
    bool names_type(const std::string &name) const;
};

/**
 * The module's own preprocessor lines as C, for libclang and the C names probe: per line a `#line` naming its place,
 * then its text, or an empty line for a `#include` of a `.cove` file. `starts`, when not null, gets the line of the
 * output where each preprocessor line's text starts, counted from `first_line`.
 */
std::string directives_source(const Module &module, unsigned first_line, std::vector<unsigned> *starts);
```

```cpp
// src/program.h
/** What name resolution leaves for report_names to report (spec 2.4). */
enum class NameProblem : uint8_t {
    Unknown,    // nothing the frontend sees declares it: the C compiler decides
    TooEarly,   // used before the module's own preprocessor line that brings it
    WrongKind,  // a C type used as a value, or a C value used as a type
};

/** One name resolution could not place, in source order within its module. */
struct NameFinding {
    const NamePath *path = nullptr;
    bool as_type = false;
    NameProblem problem = NameProblem::Unknown;
};

// struct Module
/** Each preprocessor line of the file, in order: the first and last line it spans; set by lex_module. */
std::vector<std::pair<uint32_t, uint32_t>> directive_lines;

/**
 * The runs of lines the preprocessor skips (spec 2.4): per run, the indexes into directive_lines of the preprocessor
 * line that starts it and the one that ends it; set by read_c_headers.
 */
std::vector<std::pair<size_t, size_t>> skipped;

/** True if the preprocessor skips `line`: it lies strictly between the two preprocessor lines of a skipped run. */
bool is_skipped(uint32_t line) const;

/** The names name resolution could not place; report_names reports them. */
std::vector<NameFinding> name_findings;

// struct Program
/**
 * Every name a C file of the program declares or defines: what the generated C may use, since cove_types.h includes
 * every header in every module's C (spec 2.4). A module's own `#define`s and built-in macros are left out.
 */
std::unordered_set<std::string> c_names;

/** The names in c_names that a typedef declares or a macro naming a type defines, which parse as type names. */
std::unordered_set<std::string> c_type_names;

/**
 * The first line of `cove-c-headers.cache` as this run read or wrote it, which the C names probe's cache depends on;
 * `none` when no module has a C file to read, empty when the header cache is off.
 */
std::string c_headers_digest;
```

```cpp
// src/sema/names.h
/** What the C compiler says of a name the frontend could not find (probe_c_names). */
enum class CAnswer : uint8_t { Known, Unknown, CannotTell };

/** Per module, by Module::index, the distinct names of its Unknown findings, in source order. */
std::vector<std::vector<std::string>> unknown_names(const Program &program);

/**
 * Report every module's name findings (spec 2.4): TooEarly and WrongKind as errors; an Unknown one by `answers`, an
 * error when the compiler does not know the name, nothing when it does, a warning with `problem` when it cannot tell.
 *
 * @param answers - per module, the answer for each name unknown_names gave; empty when none was asked.
 */
void report_names(const Program &program, const std::vector<std::unordered_map<std::string, CAnswer>> &answers,
                  const std::string &problem);
```

```cpp
// src/backend/c_probe.h
/**
 * Ask the C compiler of `cmd`, in one `-fsyntax-only` run over probe files in `c_dir`, whether each module's C file
 * knows each of its `names`, through the answers `cove-c-probe.cache` keeps; set `problem` when it cannot tell.
 *
 * @returns per module, the answer for each of its names.
 */
std::vector<std::unordered_map<std::string, CAnswer>> probe_c_names(const Program &program, const CcCommand &cmd,
                                                                   const std::string &c_dir,
                                                                   const std::vector<std::vector<std::string>> &names,
                                                                   std::string &problem);

// src/backend/emit_c.h
/**
 * The C a module's generated file sees before its Cove code, for the C names probe: cove_types.h's prelude, every
 * `import c` header in its order and the hoisted `#include`s, then the module's own preprocessor lines (directives_source).
 */
std::string c_file_prefix(const Program &program, const Module &module);
```

```cpp
// src/parse/parser.h
/**
 * Lex the module's file after its import section into Module::tokens and record its preprocessor lines in
 * Module::directive_lines; false after a lexing error, already reported.
 */
bool lex_module(Module &module);

// src/sema/collect.h
explicit ModuleTypeOracle(const Module &module, const std::unordered_set<std::string> &c_type_names);

// src/sema/check_internal.h (replaces check_argument_conversions)
void check_call_arguments(const Expr *call, const SemType *function, size_t skipped);

// src/main.cpp
bool generate_c(cove::Program &program, const cove::CcCommand &cmd, const std::string &c_dir, …);  // was cflags
```

---

## Internal Structure

**The context source.** `HeaderReader::parse` reads `headers_source(imports) + directives_source(module, first_line, &_starts)`, where `first_line` is `imports.size() * LINES_PER_HEADER + 1`. `directive_at(line)` maps a line of the in-memory file back to an index: the last `k` whose `_starts[k]` is at or before it, or 0 before the first. A `#line` line therefore belongs to the preprocessor line before it.

```text
in-memory line   text                              directive_at
 1               #line 1 "main.cove"               (header part)
 2               #include "stdio.h"
 3               #line 4 "main.cove"               0 (before the first text: the first)
 4               #ifdef FAST                       0
 5               #line 9 "main.cove"               0
 6               #else                             1
 7               #line 12 "main.cove"              1
 8               #endif                            2
```

With `FAST` undefined, libclang skips from line 4 to line 6 or 7. Both ends map to (0, 1), so Cove lines 5 to 8 of `main.cove` are skipped.

**The context's key.** `context()` returns the header list as today, and a key: `"\n"` for strict visibility, then each header and `"\n"`, then each preprocessor line's text and `"\n"`. The key is empty when the module has neither an `import c` line nor a preprocessor line. `read_exports` and `cache_key` test the key rather than the list.

**The parsed context.** `_parsed` maps a key to a struct:

```cpp
/** What one parse gave (HeaderReader::parse): names per header line, then the extra entries, and the skipped runs. */
struct Context {
    std::vector<CDeclarations> names;                  // one per header line, then OWN_DEFINES, OWN_INCLUDES, HIDDEN
    std::vector<std::pair<size_t, size_t>> skipped;   // directive indexes, as Module::skipped
};

/** The entries a context has after its header lines, as offsets from the number of header lines. */
enum ExtraEntry : uint8_t { OWN_DEFINES, OWN_INCLUDES, HIDDEN, EXTRA_ENTRIES };
```

**Where a cursor goes** (`read_declaration`). A struct or union records its tag and now also visits its children, since C gives a nested enum's constants and a nested tag file scope.

| Cursor's file | Entry |
|---|---|
| the in-memory file (a macro only) | `OWN_DEFINES`, `directive` from its line, place left empty |
| a file whose first `#include` is one of the module's own lines | `OWN_INCLUDES`, `directive` from that line, place kept |
| a file that a header line reaches (strict: through private files; else first) | each such line, as today |
| any other file | `HIDDEN`; a macro also into `Program::c_macros`, as today |
| none (a built-in or command-line macro) | `Program::c_macros`, as today |

`visit_inclusion` becomes a call of `HeaderReader::note_inclusion(file, line)`. A line of the header part gives the header's index, as today. A later line gives `OWN_INCLUDES` and keeps `directive_at(line)` for the file.

**`check_bound`'s macro arguments (row 5).** In `resolve_expr`, the callee of a call is resolved before its arguments. When the callee is a name bound to a C macro with `function_like`, or a name not bound at all, each argument's head is found by `designator_head`. The head is kept in `_macro_argument` while that argument resolves, and restored after:

```cpp
/** The name an argument is, or starts its `.` and `[]` chain with, as a member designator does: `b`, `base.x`, `a[2]`. */
static const NamePath *designator_head(const Expr *arg);
```

**Possible declarations (row 6).** After `resolve_stmt` resolves an expression statement, it looks at the statement's shape. The statement must be `X * name` or `X * name = value`, with `name` possibly behind more `*`. `X` must be untyped: an unbound name, a name bound to a C macro that does not name a type, or a call of either. Then `name` joins `BlockScope::c_declared` of the current block, and the Unknown finding recorded for that same `NamePath` is dropped. `check_bound` reads `c_declared` in every enclosing block.

| Statement | `p` afterwards |
|---|---|
| `VEC(int) *p = make();` (`VEC` a function-like macro) | unchecked |
| `gcc_t *p = 0;` (`gcc_t` known to no header libclang reads) | unchecked; `gcc_t` is asked of the C compiler |
| `twice(2) * p;` (`twice` a Cove function) | checked: the statement is a product |

**The probe's answer.** `probe_c_names` writes probe file `cove-probe-<k>.c` for the `k`th group of at most `MAX_PROBED_NAMES` (19) names of one module. It runs the compiler once with `run_process`, output into `cove-probe.log`, and reads every line matching `cove-probe-<k>:<line>:<col>: error:`. A line `3i + 3` makes name `i` of file `k` `Unknown`. Any other line with `error:` makes the whole run `CannotTell`, with that line as `problem`. So does a start failure (status -1 or `EXEC_FAILED_STATUS`), whose problem is `the C compiler '<cc>' could not be started`. It deletes the probe files and the log after the run.

**The probe's cache.** `cove-c-probe.cache` has the digest of the rest on its first line and the key on its second. After them comes one line `<known|unknown> <prefix digest> <name>` per answer. The key is the digest of `Program::c_headers_digest`, the command words, `files_digest` of each word found on `PATH` (as `execvp` looks it up) and the flags. The prefix digest is `text_digest` of `c_file_prefix` without its `#line` lines. A run reads the cache when its key matches and `c_headers_digest` is not empty. It asks only names without a line, then rewrites the file with the lines of this run's prefixes. A `CannotTell` answer is never cached.

---

## Ordered Implementation Steps

1. **Lexing before the headers.** In [src/parse/parser.cpp:77](../src/parse/parser.cpp#L77) add `lex_module`, declared in `src/parse/parser.h` beside `parse_module_declarations`. It calls `tokenize` into `module.tokens`, catching `FatalError` as `parse_module_declarations` does. It appends one `directive_lines` pair per `TokenKind::Directive` token: first line `loc.line`, last line that plus the count of `'\n'` in its text. `parse_module_declarations` stops calling `tokenize`. In `generate_c` ([src/main.cpp:514](../src/main.cpp#L514)), lex every module first and return false if any failed, then call `read_c_headers`. Check: `make`; `cove check` on a scratch file with a lexing error still reports it once.

2. **Data.** Add the `CName` fields and `CDeclarations::names_type` ([src/sema/c_headers.h](../src/sema/c_headers.h)). Add `NameProblem`, `NameFinding`, `Module::directive_lines`, `Module::skipped`, `Module::is_skipped`, `Module::name_findings`, `Program::c_names`, `Program::c_type_names` and `Program::c_headers_digest` ([src/program.h](../src/program.h)), as `## Public API` gives them. Append the `CName` fields after `col`, so that the positional initializers of `record` and `read_entries` keep working. Check: `make`.

3. **The context source and key** in [src/sema/c_headers.cpp](../src/sema/c_headers.cpp):
    - Add `directives_source` (declared in `c_headers.h`) and `directive_at` beside `headers_source` (line 532).
    - Make `HeaderReader::context` (line 757) build the key of `## Internal Structure`, empty for a module with neither an `import c` line nor a preprocessor line. Make `read_exports` (line 720) and `cache_key` (line 827) test the key.
    - Change `_parsed` to the `Context` struct, sized `imports.size() + EXTRA_ENTRIES`. `parse` (line 773) takes the module and a `Context &`, and reads both parts.
    - In `attribute_files_strictly` (line 326), walk only the first `imports.size()` includes of the in-memory file; the rest are the module's own.

    Check: `make`; a scratch file with `#define LIMIT 3` and no `import c` line builds.

4. **Where cursors go.**
    - Replace `visit_inclusion` (line 235) by `note_inclusion`. Change `read_declaration` (line 269) and `record` (line 299) as the table in `## Internal Structure` says. `record` sets `function_like` from `clang_Cursor_isMacroFunctionLike` and takes the `directive` to store.
    - In `parse`, after the inclusions, read `clang_getSkippedRanges` for the in-memory file into `Context::skipped`, through `directive_at` of each range's first and last line (`clang_getFileLocation`). Then call `clang_disposeSourceRangeList`.
    - In `convert_function` (line 464), a count of -1 (no prototype) makes the type variadic.

    Check: `cove check --index` on a scratch file that uses its own `#define LIMIT 3` gives `LIMIT` a `use` record of kind `macro`.

5. **Type macros.** In `type_macros` (line 362), append `typedef NAME __cove_type_NAME;` after each value probe. Collect the valid `TypedefDecl` probes of that prefix (`visit_probe`, line 190) into `_macro_type_names`, through `clang_getTypedefDeclUnderlyingType`. `record` sets `names_type` and that type for such a macro. Check: a scratch file with `#define u8 unsigned char` and `u8 *p = buf; p.x;` reports that `.x` needs a struct, on `unsigned char *`.

6. **The module's names.**
    - In `read_exports`, set `module.skipped` from the context. Fill `module.c_visible` with `OWN_DEFINES`, then `OWN_INCLUDES`, without the names starting with `__`, before anything else is merged into it. Build `drop_unlisted`'s `file` from the header lines only. The final loop of `read_c_headers` (line 1117) then merges the exports after them, as today.
    - Add `HeaderReader::add_program_names`. It puts every entry of every context but `OWN_DEFINES` into `Program::c_names`, and the typedefs and the macros with `names_type` also into `c_type_names`. `read_c_headers` calls it after every module is read, cached or not.
    - Set `Program::c_headers_digest` from the first line `load_cache` read or `save_cache` wrote: `none` when no module has a key, empty when `_key` is empty.

    Check: `make`.

7. **The header cache.** In `write_entries` (line 1066) and `read_entries` (line 897), write and read `function_like`, `names_type` and `directive` after `noreturn` on each `typedef`, `value` and `macro` line. Add a `skip <start> <end>` line per skipped run after a context's names. Check: a second `cove check` of the step-5 file reports the same diagnostics from the cache (delete `cove-c-headers.cache` to compare).

8. **The type oracle.** `ModuleTypeOracle` ([src/sema/collect.h:29](../src/sema/collect.h#L29)) takes `program.c_type_names`; both constructions in `generate_c` ([src/main.cpp:523](../src/main.cpp#L523), 532) pass it. In `names_type` ([src/sema/collect.cpp:555](../src/sema/collect.cpp#L555)), after the Cove checks:
    - a name for which the module's `c_visible.has` is true is a type when `c_visible.names_type`;
    - any other name is a type when `c_type_names` holds it;
    - `m::name` uses `c_exported.names_type`.

    Check: step 5's file, and a strict scratch file with only `import c "stdio.h";` and `size_t *sizes = 0;`, give no parse error.

9. **Binding C macros in either position.** In `bind_c_name` ([src/sema/resolve.cpp:531](../src/sema/resolve.cpp#L531)), a macro hides a declaration in both positions: the map is `macros` when it holds the name, else `typedefs` or `values`. In `lower_named` ([src/sema/check_type.cpp:90](../src/sema/check_type.cpp#L90)), a macro that does not name a type lowers to the unknown type. Check: a scratch file with `#define REAL double` and `REAL x = 1.0; x.y;` reports that `.y` needs a struct, on `double`.

10. **`check_bound`.** In the `Resolver` ([src/sema/resolve.cpp:28](../src/sema/resolve.cpp#L28)):
    - Take `program.c_names` in the constructor.
    - Add `check_bound`, `designator_head`, `_macro_argument` and `BlockScope::c_declared`.
    - Call `check_bound(path, true)` and `check_bound(path, false)` after `bind_c_name` for an unqualified name, in `resolve_type_name` (line 231) and `resolve_value_name` (line 586). Skip a name that `_scope.ambiguous_imports` holds.
    - Set `_macro_argument` in `resolve_expr`'s argument loop (line 975). Add the row-6 shape test to `resolve_stmt` for `StmtKind::Expr`.
    - Rows 1, 2 and 8 append a `NameFinding` to `_module.name_findings`. Row 1 also clears `path.c_decl`.
    - `resolve_names` (line 1117) is unchanged.

    Check: `make`; the problem's file still gives no error, as nothing reports findings before step 12.

11. **The probe.**
    - Add `c_file_prefix` to `src/backend/emit_c.cpp`, beside `hoisted_includes` (line 459), declared in `emit_c.h`.
    - Add `src/backend/c_probe.h` and `c_probe.cpp` with `probe_c_names` and its cache, as `## Internal Structure` says. Its PATH lookup is a small `find_on_path` there.
    - `generate_c` takes the `CcCommand` instead of its flags; its four calls ([src/main.cpp:572](../src/main.cpp#L572), 657, 687, 728) pass `cmd`.

    Check: `make`; step 12 checks the answers.

12. **`report_names`.** Add `src/sema/names.h` and `names.cpp` with `unknown_names` and `report_names`. The messages are those of `## Expected Behaviour`. The note for an unknown name searches each import's target with `exported_declarations` and names the import's binding. Call them from `generate_c` right after `resolve_names` when `resolved`: `report_names(program, names.empty() ? {} : probe_c_names(…), problem)`. Check: the problem's two-function file gives the `twise` error from `cove check`, exit status 1, and `cove check --index` still prints the index; `__builtin_expect(n, 1)` gives none; a second check runs no compiler (`strace -f -e trace=execve` shows none).

13. **`check_call_arguments`.** Rename `check_argument_conversions` ([src/sema/check_expr.cpp:209](../src/sema/check_expr.cpp#L209), `src/sema/check_internal.h:214`) and pass the call at its four call sites. In `member_call_type`'s field branch ([src/sema/check_impl.cpp:366](../src/sema/check_impl.cpp#L366)), call it with the field's type and 0. Count as the table in `## Architecture Decisions` says. Skip a forwarding call to a callee without `...`, which `check_forwarding` reports, and a line for which `_module->is_skipped` is true. Report too many arguments at the first extra one, and too few at `callee_ident(call)`. Check: `twice(1, 2)` gives the error at `2`.

14. **Unused imports.** In `ImportUses::name` ([src/sema/unused_imports.cpp:134](../src/sema/unused_imports.cpp#L134)), a bare unresolved name calls `all()` only when `program.c_names` holds it; `ImportUses` takes the set. Remove `_defines` (line 277) and its filling in `directive_words` (line 242). Check: `grep -n _defines src/sema/unused_imports.cpp` finds nothing.

15. **Tests.**
    - Add `tests/diagnostics/checked_names/`: `main.cove`, `geo.cove` (which imports only `stdio.h`), a `local.h` with an include guard, and `expected.txt`. It covers every row of `## Expected Behaviour` marked *diagnostics*, the rows with no diagnostic included.
    - Add `tests/run/preprocessor_names/` (`main.cove`, a guarded `local.h`, `expected.txt`): a C-interop program that calls `local.h`'s function through an `#include`, uses `LIMIT`, `u8`, `__builtin_expect` and an `#if`/`#else` pair, and prints the results.
    - Add `tests/errors/include_missing/`, which has `#include "nope.h"` and expects `'nope.h' file not found`.
    - Add `tests/errors/error_directive/`, which has an active `#error "needs a newer cove"` and expects `needs a newer cove`.
    - Add `tests/diagnostics/probe_unavailable/`, with `flags` `--cc cove-no-such-compiler` and a `twise(3)`: the warning row.
    - In `tests/diagnostics/c_header_macros/low.cove:16`, `C_TYPE.nope;` no longer parses, as `C_TYPE` now names a type. Make it `((C_TYPE)0).nope;`, with the comment `a macro naming a type is a type`. Add its line to `expected.txt`: `'.nope' needs a struct or union, but the operand has type 'unsigned long' (spec 4.1)`.
    - In `tests/diagnostics/unused_imports/`, add an unused import beside an `offsetof(struct …, member)`, and its finding to `expected.txt`.

16. **Documents**, as `## Documentation Impact` lists them.

17. **The suite.** Run `make test` through the guarded wrapper, one heavy run at a time. A new failure is one of two kinds. It may be a test, document or std file that uses a name nothing declares, or calls with a wrong count, which this plan exists to find: fix that file and list it in `## Implementation Notes`. Or it is a case this plan's rows get wrong: stop and report it, without adding a rule for it.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/parser.h`, `src/parse/parser.cpp` |
| Modify | `src/main.cpp` |
| Modify | `src/program.h` |
| Modify | `src/sema/c_headers.h`, `src/sema/c_headers.cpp` |
| Modify | `src/sema/collect.h`, `src/sema/collect.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Create | `src/sema/names.h`, `src/sema/names.cpp` |
| Create | `src/backend/c_probe.h`, `src/backend/c_probe.cpp` |
| Modify | `src/backend/emit_c.h`, `src/backend/emit_c.cpp` |
| Modify | `src/sema/check_internal.h`, `src/sema/check_expr.cpp`, `src/sema/check_impl.cpp`, `src/sema/check_type.cpp` |
| Modify | `src/sema/unused_imports.cpp` |
| Create | `tests/diagnostics/checked_names/main.cove`, `geo.cove`, `local.h`, `expected.txt` |
| Create | `tests/diagnostics/probe_unavailable/main.cove`, `flags`, `expected.txt` |
| Create | `tests/run/preprocessor_names/main.cove`, `local.h`, `expected.txt` |
| Create | `tests/errors/include_missing/main.cove`, `expect` |
| Create | `tests/errors/error_directive/main.cove`, `expect` |
| Modify | `tests/diagnostics/c_header_macros/low.cove`, `expected.txt` |
| Modify | `tests/diagnostics/unused_imports/main.cove`, `expected.txt` |
| Modify | `docs/spec.md`, `docs/rationale.md`, `docs/from-c.md`, `docs/tour.md`, `docs/build.md`, `docs/editors.md` |
| Modify | `ARCHITECTURE.md`, `CLAUDE.md` |
| Create | `.agents/ssot/checked-names.md` |
| Modify | `.agents/ssot/README.md`, `c-headers.md`, `parsing.md`, `preprocessor.md`, `c-name-warnings.md`, `named-variadic-parameters.md`, `unused-imports.md`, `editor-refactoring.md` |

---

## Expected Behaviour

The examples share one program in a source-root module with strict visibility:

- `geo.cove` imports only `stdio.h`. It holds `int twice(int x)`, `int area(int w, int h)`, `struct Rect { int w; int h; }` with `impl Rect { int len() const { return self.w; } }`, and `int say(const char *tag, const char *fmt, ...args)`.
- `main.cove` holds:

```cove
import geo;
import c "stdio.h";
import c "stddef.h";
#include "local.h"               // typedef struct { int n; } local_t; int local_get(const local_t *l);
#define u8 unsigned char
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define VEC(T) struct vec_##T
```

| Code in `main.cove` | Result | Test |
|---|---|---|
| `int n = twise(3);` | error `'twise' is not declared (spec 2.4)` | diagnostics |
| `int n = twice(3);` | the same error, and note `'twice' is declared in module 'geo': write 'geo::twice', or list it, as in 'import geo { twice };' (spec 2.5)` | diagnostics |
| `__builtin_expct(n, 1)` | error `'__builtin_expct' is not declared (spec 2.4)` | diagnostics |
| `__builtin_expect(n, 1)`, `__func__`, `__LINE__` | no diagnostic: the C compiler knows them | diagnostics |
| `geo::twice(1, 2)` | error at `2`: `'geo::twice' takes 1 argument, but 2 were given` | diagnostics |
| `geo::area(1)` | error at `geo::area`: `'geo::area' takes 2 arguments, but 1 was given` | diagnostics |
| `printf()` | error `'printf' takes at least 1 argument, but 0 were given` | diagnostics |
| `r.len(1)`, `geo::Rect r` | error at `1`: `'len' takes no arguments, but 1 was given` | diagnostics |
| `geo::say(fmt, ...args)` in a function with `...args` | error `'geo::say' takes 2 arguments before the forwarded va_list, but 1 was given (spec 7.6)` | diagnostics |
| `geo::twice(int)` | error `a type cannot be an argument of 'geo::twice', which is a function; only a function-like macro takes one (spec 2.4)` | diagnostics |
| `my_t x;` | error `'my_t' is not a declared type (spec 2.4)` | diagnostics |
| `int k = size_t;` | error `'size_t' is a type, not a value (spec 2.4)` | diagnostics |
| `int k = u8;` | error `'u8' is a type, not a value (spec 2.4)` | diagnostics |
| `int m = LIMIT;` on line 9, `#define LIMIT 3` on line 12 | error `'LIMIT' is used before the preprocessor line on line 12 that brings it (spec 2.4)` | diagnostics |
| `u8 *p = buf; p.x;` | error that `.x` needs a struct or union, on `unsigned char *`: `p` is declared | diagnostics |
| `local_t l = { 1 }; local_get(&l, 2);` | error at `2`: `'local_get' takes 1 argument, but 2 were given` | diagnostics |
| `local_get(&l).x;` | error that `.x` needs a struct or union, on `int`: the `#include`d function is typed | diagnostics |
| `#if 0`, `nope(1, 2, 3);`, `#endif` | no diagnostic | diagnostics |
| `offsetof(struct Pair, b)`, `offsetof(Circle, base.x)` | no diagnostic | diagnostics |
| `assert(lenght > 0)` with `import c "assert.h"` | error `'lenght' is not declared (spec 2.4)` | diagnostics |
| `MAX(lenght, 0)` | no diagnostic: a whole macro argument is unchecked until `checked-macro-calls` | diagnostics |
| `VEC(int) *v = 0;` then `(void)v;` | no diagnostic: `v` is unchecked until `unseen-c-types` | diagnostics |
| `size_t *sizes = 0;` in `geo.cove` | no diagnostic: `size_t` parses as a type and stays untyped | diagnostics |
| `twise(3)` with `--cc cove-no-such-compiler` | warning `Cove cannot tell whether 'twise' is declared: the C compiler 'cove-no-such-compiler' could not be started (spec 2.4)` | diagnostics (`probe_unavailable`) |
| `#include "nope.h"` | the build stops: `main.cove:<line>:10: error: 'nope.h' file not found` | errors |
| an active `#error "needs a newer cove"` | the build stops with that message at its line | errors |
| the program of `tests/run/preprocessor_names` | builds with the strict C flags and prints its `expected.txt` | run |
| a name only the C compiler declares (a header `#ifndef __clang__` declaration, with gcc as `cc`) | no diagnostic | manual |
| `cove check --index` of a file with `twise(3)` | prints the error, exits 1 and still prints the index | manual |
| a second `cove check` of the same file | the same diagnostics, and no compiler run | manual (`strace`) |
| a file whose only unresolved name is `b` in `offsetof(struct P, b)`, with an unused `import geo;` | `'geo' is imported but never used` with `--warn-unused-imports` | diagnostics (`unused_imports`) |
| `#define LIMIT 3` used with `--warn-c-names` in a source-root module | `'LIMIT' is a C name, not a Cove declaration (warn_c_names)` | manual |

---

## Verification

- `make` builds, with clang-tidy as the gate. `make test` through the guarded wrapper passes, with the new tests above.
- `grep -n "check_argument_conversions\|_defines" src/` finds nothing.
- The scratch reproduction of the problem (`twise(3)` and `twice(1, 2)` in one file) gives both errors from `cove check`, and a red underline on each in VS Code (manual).
- In VS Code, a `#if 0` block holding an undeclared name shows no diagnostic, and the same name after `#endif` shows one (manual).
- A typo in a file that already compiles shows its error within one check; a second check of the unchanged file runs no compiler (`strace -f -e trace=execve`, manual).
- Size: `git diff -U0 feature/agent-queries -- src/ | grep -E '^[+-]' | grep -vE '^(\+\+\+|---)' | grep -vE '^[+-]\s*($|//|/\*|\*)'` lists the counted lines. The `+` lines minus the `-` lines must stay at or below 500, and all `+` lines minus all `-` lines, comments and blank lines included, near 780.

---

## Documentation Impact

- `docs/spec.md`:
    - In 2.4, replace "A name that nothing visible declares is passed to the C compiler as written, with no Cove type." by the rule of `check_bound`'s table, with one example per row. Rows 1, 2 and the C compiler's "does not know" are errors; rows 4 to 7 and "knows" are left to the C compiler, untyped. A name nothing the frontend reads declares is confirmed with the C compiler the build uses, so a builtin such as `__builtin_expect` and a declaration only that compiler's headers give are accepted.
    - Also in 2.4, state that a `.cove` file's `#define`s, and the headers its `#include`s bring, are visible in that file from their line on, typed like an `import c` header's names and not passed on. State that the lines `#if` and friends skip are not checked, and that an object-like macro whose expansion is a type is a type name.
    - Change "Passing a type to a function is an error, which the C compiler reports." to say that it is an error.
    - In 3.4: a call passes as many arguments as the prototype has parameters after `self`, at least as many with `...`.
    - In 7.6: a forwarding call passes exactly the parameters before `...`.
- `docs/rationale.md`: a section "Checked names and calls" after "C headers": what, Cove beside its generated C, why, cost, not chosen (the footnotes' alternatives). Its cost covers one more libclang parse per module with preprocessor lines when the header cache is not used, and one `-fsyntax-only` run when a check meets a name no cached answer covers. The C headers section's "Cost" gains the preprocessor lines.
- `docs/from-c.md`, line 67 (macros): `#define`d macros and `#include`d headers are typed and checked like `import c` ones. A C-patterns row: an undeclared name or a wrong argument count is found by `cove check` rather than by the C compiler. Name the cases left to C: rows 5 and 6.
- `docs/tour.md`, line 32: `#include` still works, with its names checked like an `import c` header's, in its file only.
- `docs/build.md`:
    - Line 102: "Names Cove leaves to the C compiler without a declaration" becomes the names of rows 4 to 7 and those the C compiler confirms; a file's own macros are C names too.
    - The Checking section: `cove check` runs the configured C compiler once with `-fsyntax-only` when it meets a name no header it reads declares, and keeps the answer in `cove-c-probe.cache`.
- `docs/editors.md`, lines 372 and 374: an unknown name in a new parameter's value, or in moved code, is now reported by the check; a wrong argument count is reported.
- `ARCHITECTURE.md`:
    - Item 2: lexing happens first, in `lex_module`, which records `Module::directive_lines`.
    - Item 3: `check_bound` and its rows, `_macro_argument`, `BlockScope::c_declared` and `Module::name_findings`. The sentence "Unresolved unqualified names are assumed to come from C" goes.
    - Item 4: `check_call_arguments`. In the unused-imports paragraph, "every import for … an unresolved name the file does not `#define`" becomes the `c_names` rule.
    - Item 5: `c_file_prefix` and the probe (`c_probe.cpp`, its files, its cache).
    - Item 6: the C file of a module, `directives_source`, `Context` and its three extra entries, skipped runs, `CName::directive`, `function_like`, `names_type` and the type probe, `Program::c_names`, `c_type_names` and `c_headers_digest`, and the header cache's new fields.
    - The pipeline in `generate_c`: lex, headers, parse, resolve, `report_names`, check.
- `CLAUDE.md`: stage 3 becomes "each name bound to a module-level symbol, a local or a C declaration, or reported after the C compiler is asked"; stage 6 becomes "…with visibility, typed macros, each module's own preprocessor lines and a cache".
- `.agents/ssot/checked-names.md` (new): the user's rulings of 2026-11-30, this plan's choices as plan choices, and its known gaps (`## Non-Goals`), with its line in `.agents/ssot/README.md`.
- `.agents/ssot/c-headers.md`: the last gap loses `.cove` macros and `#include` headers; the cache gap adds that editing any preprocessor line reads every context again; the transitive gap loses its parse error.
- `parsing.md`: the `va_arg(ap, my_t *)` gap goes.
- `preprocessor.md`: names in skipped lines are known and unchecked; Cove declarations there still count.
- `c-name-warnings.md`: the gap names the names left to C by rows 4 to 7 and the C compiler.
- `named-variadic-parameters.md`: a forwarding call's argument count is checked.
- `unused-imports.md`: the gap's "a name nothing resolves (`__func__`, a member name in `offsetof`)" becomes "a name a C header of the program declares that the file cannot see".
- `editor-refactoring.md`: the change-signature and extract-function gaps that say an unknown name passes `cove check` and that counts are left to the C compiler.

---

## What Later Plans Build On

- **The model.** A module's C file is its imports' and its own `import c` headers, then its own preprocessor lines. It is read once per distinct text into a `Context`: one entry per header line, then `OWN_DEFINES`, `OWN_INCLUDES` and `HIDDEN`, and the skipped runs.
    - `Module::c_visible` starts with the own entries.
    - `Module::skipped` and `Module::directive_lines` say what the preprocessor drops.
    - `Program::c_names` and `Program::c_type_names` stand for "what the generated C can use". That is the whole program's C names, because `cove_types.h` includes every header, and every file-scope `#include` of a `.cove` file, in every module's C ([src/backend/emit_c.cpp:459](../src/backend/emit_c.cpp#L459)).
    - What libclang cannot know, the configured C compiler answers through `probe_c_names` and `c_file_prefix`, whose prefix is the C the module's generated file sees.
- **One decision point each.** `Resolver::check_bound` for every unqualified name, `report_names` for every finding, and `Checker::check_call_arguments` for every call.
- **`module-c-visibility`** makes each module's generated C include only its own C file's headers, and hoists no `#include` of a `.cove` file. With that, it replaces `Program::c_names` and `c_type_names` by the module's own context, its header lines and `HIDDEN`, and `c_file_prefix` by that module's headers. Row 7 then becomes an Unknown finding or a note naming the hidden name's header from its `HIDDEN` place, as it decides. Tags stay its subject, following the tag findings' design.
- **`checked-macro-calls`** removes row 5. It works out which macro parameters are expressions, so that `MAX(lenght, 0)` is checked without breaking `offsetof`'s members, and checks function-like macro argument counts.
- **`unseen-c-types`** removes row 6 and `BlockScope::c_declared`, making `VEC(int) *p = …;` a declaration. It also keeps types Cove does not model (`_Complex`, `_BitInt`), Cove declarations inside skipped lines (`Module::skipped` tells which), and the result types of function-like macros. This plan took from its list `.cove` macros (typed, and as type names), names from `#include` headers, and the transitive `size_t` parse error.

---

## Potential Challenges

- **clang stops after 20 errors** and ignores gcc's `-fmax-errors=0`. A probe file therefore asks at most 19 names, so that its errors stay below clang's limit whatever the compiler.
- **A `-Wfatal-errors` in the flags** would stop gcc at the first unknown name; `-Wno-fatal-errors`, after the flags, undoes it, and clang ignores it under `-w`.
- **An unguarded header that a `.cove` file `#include`s** is included twice in the probe, by the hoisted line and in place, as in the generated C. The probe then cannot tell, and says so with gcc's first error, which the build would report too.
- **libclang is not gcc** the other way round as well: a declaration libclang sees but gcc does not binds the name (row 3) or leaves it to C (row 7), and only the build reports it. This is recorded as a gap of `module-c-visibility`, which re-reads visibility.
- **A pre-C23 `-std` flag in `cflags`** gives functions without prototypes; step 4 makes them variadic for counting, so no false count error follows.
- **The macro probes double** for object-like macros. libclang reads both in the one probe parse, a few milliseconds for `std::libc`, and only when the header cache is not used.
- **An own `#include` inside a function body** is read at file scope by libclang, while C declares its names in the block. This is accepted and recorded as a gap.
- **`HeaderReader::parse` reports a libclang error with a location and stops the build.** It now also does so for a `.cove` file's `#error`, an `#include` of a missing header, and an unbalanced `#if`. The message points at the `.cove` line through the `#line` lines.

---

## Critical Files

- [src/sema/c_headers.cpp](../src/sema/c_headers.cpp): `headers_source`, `parse`, `read_declaration`, `record`, `type_macros`, `read_exports`, `context`, the cache. The precedent for the context source is `headers_source` and `LINES_PER_HEADER`.
- [src/sema/resolve.cpp](../src/sema/resolve.cpp): `resolve_type_name`, `resolve_value_name`, `bind_c_name`, `resolve_expr`, `resolve_stmt`, `BlockScope`, `resolve_names`.
- [src/backend/cc.cpp](../src/backend/cc.cpp): `run_process` (line 266), `EXEC_FAILED_STATUS`, and `object_is_stale`'s digests, the precedent for the probe's run and cache; [src/support/source.cpp](../src/support/source.cpp) for `files_digest`, `text_digest`, `read_file` and `write_file`.
- [src/backend/emit_c.cpp](../src/backend/emit_c.cpp): `PRELUDE`, `hoisted_includes` and `emit_types_header`, the order `c_file_prefix` repeats.
- [src/sema/check_expr.cpp](../src/sema/check_expr.cpp) and [src/sema/check_impl.cpp](../src/sema/check_impl.cpp): the call forms and `check_argument_conversions`, `callee_ident` (`src/sema/check_results.cpp:258`) and `check_forwarding`.
- [src/sema/collect.cpp:555](../src/sema/collect.cpp#L555): `ModuleTypeOracle::names_type`.
- [src/sema/unused_imports.cpp](../src/sema/unused_imports.cpp): `ImportUses::name`, `directive_words`.
- [src/main.cpp:514](../src/main.cpp#L514): `generate_c`.
- `.agents/ssot/c-headers.md`, `parsing.md`, `preprocessor.md`, `unused-imports.md`.
- `/tmp/claude-1000/-home-jika-cpp-covelang/4a6f9a04-1367-4d99-af86-a5366e3fcfd8/scratchpad/plans/tag-findings.md`, for how headers are read. These are another agent's notes; verify what is used.

---

## Non-Goals

- **Per-module C visibility in the generated C**, hidden C names as errors, and C tags: `module-c-visibility`.
- **Checking macro arguments and function-like macro argument counts**: `checked-macro-calls`. Until then, row 5 leaves a whole argument unchecked, and the C preprocessor reports a wrong count at the build.
- **Declarations whose type comes from a function-like macro, `_Complex` and `_BitInt`, and `#if` around Cove declarations**: `unseen-c-types`. Until then, row 6 leaves the names such a declaration declares unchecked, as today.
- **Names inside a macro's replacement text**, which C resolves where the macro expands.
- **`#undef`**: a name used after an `#undef` of the file still binds, and the C compiler reports it.
- **Argument types**, other than the type-parameter and vector conversions checked today.
- **A "did you mean" suggestion** for an undeclared name, beyond the note for a name an imported module declares.
- **Go to definition of a `.cove` file's own macro**: its index record has the kind `macro` and no target.

---

## Notes

[^budget]: Estimate by file, in code lines added:
    - lexing first: 16 (`lex_module`, the loop in `generate_c`, the removed call);
    - `program.h`: 22;
    - `c_headers.h`: 8;
    - `c_headers.cpp`: 145 (context source and key 30, `parse` with skipped runs 25, `note_inclusion` and `read_declaration` 22, `record` and type probes 20, `read_exports` 15, program names and the digest 11, the cache 15, small edits 7);
    - the oracle: 8;
    - `resolve.cpp`: 69 (`check_bound` 28, macro arguments 15, possible declarations 16, constructor and calls 10);
    - `names.cpp`: 50 (`unknown_names` 12, `report_names` with its note 30, header 8);
    - `c_probe.cpp`: 104 (probe files 20, the run and its output 28, the cache 32, `find_on_path` 12, groups of 19 6, header 6);
    - `emit_c.cpp`: 10 (`c_file_prefix`);
    - `main.cpp`: 14 (`CcCommand` through `generate_c`, the probe sequence);
    - the checker: 42 (`check_call_arguments` and its message 32, call sites 6, `lower_named` 2, header 2);
    - unused imports: 3.

    Removed: `_defines` and its filling (6), the old `visit_inclusion` body (4), and the comment-free lines of `resolve_names`' C fallback that the findings replace (2). Each piece is information a decision needs. Without the preprocessor lines, `#define`d names and `#include`d headers would be false errors, and without skipped runs, names in `#if 0` would be too. Without type macros and the program's type names, the declarations `u8 *p` and `size_t *p`, which parse as expressions today, would make `p` a false error. Without the probe, a builtin or a declaration only the C compiler sees would be either a false error or unchecked. The first draft's `-D` flag parsing and its rule for reserved names are gone, as the probe answers both.

[^c-file]: The generated `.c` of a module includes `cove_types.h`. That header includes every `import c` header of the program, and every file-scope `#include` of a `.cove` file outside `#if` (`hoisted_includes`, [src/backend/emit_c.cpp:459](../src/backend/emit_c.cpp#L459)). The `.c` then prints the module's preprocessor lines where they stand. A module's own `#define` therefore comes after every header in C, as it does in the context source, so a `#define _GNU_SOURCE` in a `.cove` file changes nothing in either. `#if` conditions depend only on macros, so libclang decides each one as the C compiler does, for the headers the context holds. The difference from the generated C, which holds more headers, is `module-c-visibility`'s.

[^lex-first]: Lexing a file depends on nothing but its text, and the import pre-pass already lexes its import section on its own, so moving the rest before the headers changes no result. Reading the preprocessor lines by scanning the raw text, to keep lexing where it is, was rejected: it would repeat the lexer's rules for comments, strings and continuation lines.

[^own-lines]: A `.cove` file's `#include` is C compatibility (spec 2.4), so it gets C's meaning: every name the header brings, also in a source-root module with strict visibility. A file that one of the module's `import c` headers brought in first stays that header's. So with `import c "stdio.h";` and `#include <stddef.h>`, `size_t` is not an own name; it is still left to C by row 7 and parses as a type. Neither kind of own name is exported: macros never cross module boundaries (spec 2.4), and `cove_types.h` hoists file-scope `#include` lines for C's sake, not to pass their names on.

[^indexes]: The cache key holds every context's text. With line numbers in it, typing a line above any `#define` would make the next check read every header again, about 37 ms per context with `std::libc`. The `#line` lines carry line numbers for libclang's error messages only. A run that uses the cache reports no libclang error, since the cache is written only after a parse without one.

[^type-macros]: The parser reads `u8 *p = buf;` today as the expression `u8 * p = buf`, which compiles only because the backend prints it unchanged. Once `p` must be declared, the frontend needs to know that `u8` is a type. The typedef probe is valid exactly when the expansion is a type (`unsigned char`, `struct node *`). An expression (`(1)`), a qualifier (`const`), an attribute or an empty expansion makes it invalid, so those macros keep today's meaning.

[^program-types]: The generated C includes every header in every module, so `size_t` is a type in every module's C. Strict visibility hides it from a module that imports only `stdio.h`, so today the parser reads `size_t *sizes = 0;` as an expression, which compiles by the same accident as `u8 *p`. Locals and Cove declarations still come first, and a visible C value of the name wins over a type elsewhere in the program. `module-c-visibility` narrows this to the module's own C file when the generated C is narrowed too.

[^rows]: Row 4: the C compiler never sees those lines, so it has nothing to check. Row 5: a macro may use an argument as a member name (`offsetof`), or paste or stringize it, and only the macro's expansion at the call tells which; a macro argument that is not a name or a chain, as in `assert(lenght > 0)`, is checked. Row 6: `X * name …` with an untyped `X` is a declaration the parser read as an expression, when `X` expands to a type. Telling that needs the macro's expansion, which is `unseen-c-types`' work. Asking the C compiler about `name` here would give a false error, as the probe cannot see the block the name is declared in. Row 7: the spec makes such a name C's today, and `module-c-visibility` decides it.

[^probe]: Why each part of the probe is shaped as it is:
    - `defined(N)` answers for a macro, and `__has_builtin(N)` for a builtin function, which C would only accept called. Both are in gcc 10 and clang 10; cove's generated C already needs gcc 13 or clang 16 (spec 7.4).
    - `__typeof__(N)` accepts a type and an expression alike, so one line answers whether `N` names anything. Its `*` makes even a `void` typedef or a function a valid declaration, without the pedantic diagnostic that `sizeof` of a function gives.
    - Inside a function, `__func__` is defined.
    - An unknown name gives exactly one error on its own line, `'twise' undeclared` from gcc and `use of undeclared identifier 'twise'` from clang, both at `cove-probe-0:3:12`. Both compilers were checked by hand on 2026-11-30, with the test suite's strict flags.
    - `-w` keeps warnings, also those `-Werror` would turn into errors, out of the answer.
    - Gcc reads several input files in one run, each as its own translation unit, so one process serves every module. Each file costs about 15 ms with `stdio.h` and `math.h`.
    - Asking a C compiler is the only way to learn its builtins: gcc publishes no list, and gcc and clang differ (clang has no `_Float128` on x86-64).

[^probe-cache]: Without the cache, every check of a program using std would run the compiler, since std uses `__builtin_expect`, `__builtin_unreachable` and `__atomic_signal_fence`. The header cache's digest changes whenever any header or context changes, as that cache is then rewritten. The compiler's files change with an upgrade, which may add builtins. The flags may define macros. Unknown answers are cached too, so that a typo the editor checks again 300 ms later costs no second run. The incremental build compares only command words (`src/backend/cc.cpp`); the probe also compares the files, because a stale answer here is wrong information rather than a missed rebuild.

[^soft-errors]: Other resolution errors leave the AST in a state the checker cannot use (a wrong symbol kind, a missing type argument), which is why `resolve_names` stops the pipeline today. A finding leaves the AST exactly as a C name left to the compiler does now, which the checker already handles. Stopping would only hide the index and every later error while the developer types. Reporting the findings after the probe, rather than in the resolver, also lets one run answer every module's names.

[^no-proto]: C23 reads `int f()` as `int f(void)`, and cove compiles with `-std=c2x`, so `FunctionNoProto` appears only when a project's `cflags` choose an older standard. There a call may pass any number of arguments.

[^unused]: The unused-imports pass marks every import for a bare unresolved name, because any header of the program might declare it ([src/sema/unused_imports.cpp:156](../src/sema/unused_imports.cpp#L156)). With `Program::c_names`, the pass knows whether one does. Its `_defines` set existed because a file's `#define`d names were unresolved; they now bind to the file's own entries.

---

## Implementation Notes

1. **The probe's layout** (deviation, my choice pending the user's review). The plan's single guard `#if !defined(N) && !__has_builtin(N)` fails for a macro name: the preprocessor expands the whole line before it evaluates `&&`, so `__has_builtin(__LINE__)` becomes `__has_builtin(11)`, an error that made the run unable to tell. The guards are nested instead, `#ifndef N` then `#if !__has_builtin(N)`. And gcc 13's `__has_builtin(__builtin_va_arg)` is false, while `__typeof__(__builtin_va_arg)` is an error, since gcc reads that builtin as a keyword: the probe gave a false "not declared" (tests/diagnostics/vector_types). Each name is therefore also declared on the line after its use, `{ int N; }`, which is valid for every identifier but an error for a keyword: a name whose use and declaration are both errors is a keyword, so known; one whose use alone is an error is unknown. This is exact for gcc and clang, not a guess. A name takes 6 lines (use at `6i+4`), and since clang gives up to two errors for an unknown name (a suggested correction and its follow-up) and stops at 20, a probe file asks at most 9 names, not 19; a run that still reaches the limit reports clang's fatal error, so it cannot tell. A compiler that exits non-zero without any error line, as by a signal, cannot tell either.
2. **Findings are reported after type checking** (deviation, my choice pending the user's review). `_, e = parse("4x");` gave `'_' is not declared` (std's tests and five others): whether `_` is a discard depends on the call returning several values, which only the checker knows. `generate_c` now runs `check_types` before `unknown_names`, `probe_c_names` and `report_names`, and `check_destructuring_assignment` drops the finding of each `_` it discards. Type errors are printed before name errors as a result.
3. **`[[export]]` names are left to C** (deviation, my choice pending the user's review). tests/run/methods calls `vec2_length(&v)`, the `[[export]]` name of `geo`'s method, which the generated C declares through geo's header. The probe's prefix holds no Cove module header, so it answered "unknown". Row 7 now also holds the `[[export]]` name of each function or variable of the module itself, static or not, and of each that is not static of a module the file imports or that one re-exports (`declares_export_name` in lookup.cpp, the modules `add_imports` includes in the generated C); unused imports mark the import whose module declares such a name. The alternative, binding the name to the Cove symbol, would make a C spelling a Cove name, a language change.
4. **Unused imports keep marking every import for a C tag** (deviation). The plan's `c_names` rule would have dropped it, since tags are not in `Program::c_names`, so `struct tm` with an unused import reported the import (tests/project/test_index.sh). Tags are module-c-visibility's subject, so `ImportUses::name` takes a `tag` flag and keeps today's behaviour for them.
5. **Messages the plan does not give**: a value used as a type is `'X' is not a type (spec 2.4)`, as for a local; the count messages carry no spec reference, as the plan's table gives them, except the forwarding one.
6. **Small helpers**: `includes_cove_file` (lexer) is shared by `parse_directive` and `directives_source`, and `c_includes` (emit_c) by `emit_types_header` and `c_file_prefix`, instead of repeating either.
7. **Files the suite's new checks found** (step 17): tests/diagnostics/generics_bodies used `size_t` with no header (now `unsigned long`); tests/project/test_index.sh called `other_fn()` without listing it (now `other::other_fn()`); tests/project/test_vscode.sh's change-signature fixture called `third(1, 2)` for `int third(int a)` to exercise the extension's own count refusal, which is now cove's error, so the call is `third(1)` and that refusal row is gone (the extension's check stays, for a program that has the error); tests/project/test_incremental.sh used `#error` for a failing C compile, which libclang now reports first, so it calls a `[[gnu::error("…")]]` function instead; tests/project/test_empty_modules.sh expects the `#error` at its line from cove; tests/project/test_check.sh allows `cove-c-probe.cache`; tests/project/test_index.sh's `__func__` with an unused import now reports the import, as the plan says.
8. **Size** (overrun, pending the user's decision): `src/` grows by 728 code lines net (835 added, 107 removed) against the budget of 500, and 1,188 in all against about 780. Most of the excess is the probe (about 220 code lines against 104: the keyword line, positional questions, error counting, cache retention and the PATH lookup), the export-name rule (about 30) and the post-check reporting; the audit's fixes (items 9 and 10) added about 70. Every line serves the plan's design or the deviations above.
9. **Audit round 1 fixes**, each with the rule it changes and who reads it:
    - `load_cache` stored the start of the last header's text as `Program::c_headers_digest`, as the file loop reused `text`; it now keeps the first line in a local. Invariant restored: `c_headers_digest` is the header cache's first line, read or written, the only input of the probe cache key besides the command and flags (`cache_key` in c_probe.cpp, its one reader). tests/project/test_c_probe.sh now counts compiler runs through a wrapper and asserts that a second check runs none, that moving preprocessor lines keeps both caches, and that a header edit asks again.
    - Probe files and the log now take the process id (`cove-probe-<pid>-<k>.c`), since `cove check` takes no lock and the editor may run two at once in one directory. The `#line` names inside them, which the answer parsing reads, do not depend on the file names.
    - **Redesign: names are asked at their place.** libclang's `#if` decisions are not the configured compiler's where an `#if` tests the compiler (`#ifdef __clang__`, `__has_builtin`), so rule 4 (a name on a line libclang skips is unchecked) gave a false "not declared" with gcc for a clang-only builtin in a clang branch, and checked nothing in the branch gcc compiles. Rule 4 is gone for names: a query is now `<slot> <name>` (`c_query`, the slot being how many preprocessor lines precede the use), and each probe file holds the program-wide prefix, then the module's own preprocessor lines with each query's probe function in its slot, so the compiler's own preprocessor decides. Readers: `unknown_names` and `report_names` key answers by the query; the cache lines carry it; `Module::skipped` is now read only by `check_call_arguments`, whose remaining divergence is recorded as a gap. The probe function is at file scope between the directives, so `__func__` still works and a header of definitions included there does not nest. The file layout changed from one function with 6 lines per name to a `#line` per query, use on line 4, declaration on line 5.
    - An `#include` inside braces (an X-macro in a `switch`) is left out of libclang's C file and of the probe (`directive_chunks`), since read at file scope it broke valid code; the names after it in its block are unchecked (`BlockScope::includes`), as C gives its names that place alone. Readers: `directives_source` (libclang, with `directive_at`, unchanged as the chunk count stays one per preprocessor line) and `probe_text`.
    - A nameless callee, `(*fp)(1, 2)`, is "the function" in the argument messages instead of `''`. tests/diagnostics/checked_names covers it, `'X' is not a type`, the `#else` branch and the line after `#endif`, the module's own `[[export]]` name and the block-level `#include`.
    - Not changed: the reviewer's item 8 (commit structure). Commit SKILL.md puts architecture docs, `CLAUDE.md` and governance files in the tooling bucket, so `ARCHITECTURE.md`, `CLAUDE.md` and `.agents/ssot` keep their own tooling commit, as the agent-queries branch did.
10. **Audit round 2 fixes**:
    - "In a C scope" is no longer the token brace depth: `directive_chunks` does not count the brace of an impl's or trait's body, whose items the generated C puts at file scope (`emit_top_level_group`), so an `#include` among an impl's items is read again, as round 1's tip and the base did. Invariant: a directive libclang leaves out is exactly one inside a C function or struct body, which is where the resolver's `BlockScope::includes` applies for functions. Readers: `directives_source` (libclang) and `probe_text`.
    - Such an `#include`'s macros outlive its block in C. A first attempt read it in the probe inside `switch (0) { … }` in a function of its own; round 3's review showed that no such stand-in can be its block (a `return` with a value, a local its macro uses), so a valid program got a "cannot tell" quoting a false C error. That wrapper is gone, after the audit's cap and so unreviewed: instead, no name after an `#include` in a function or struct body is checked, to the end of the file (`note_scoped_include`, `_after_scoped_include`, replacing `BlockScope::includes`). Invariant: a name the C compiler may know only through such an include is never asked; the cost is that the rest of that file goes unchecked, a recorded gap. tests/diagnostics/checked_names covers an impl-level `#include`, a block-level one and a use of its macro after the block.
    - tests/project/test_c_probe.sh now exercises the cached own-line fields (a counted call in `#if 0`, a function-like macro's member argument, a typedef and a type macro as values), a change of flags, and asserts gcc's check of a clang-only branch prints nothing.
    - Pending the user (round 1, item 5's second case): a file-scope `#include` inside `#if` that relies on Cove declarations before it now stops the build, as libclang reads it without them; the base compiled it. Recorded as a gap in c-headers.md.
11. **Post-cap review fixes (2026-12-01)**, after the user's ruling that an `#include` inside a body is an error (.agents/ssot/checked-names.md), which supersedes the scoped-include handling of items 9 and 10 and the Potential Challenges entry on an own `#include` inside a function body:
    - The review's findings 1 to 3 (names after a scoped include unchecked, a false TooEarly or WrongKind after one, and the AST and the tokens deciding "scoped" apart) are gone by construction: `lex_module` decides once, from the tokens, which `#include`s stand inside a declaration or a body (`Module::misplaced_includes`), libclang reads them as written, and `report_misplaced_includes` reports each that no skipped run holds, before libclang's errors (`HeaderReader::parse`) or from a cached or shared parse's runs (`read_exports`); `note_scoped_include`, `_after_scoped_include` and the scoped handling of `directive_chunks` are deleted, so the context key, libclang's text and the probe's are one text.
    - An `#include` in a group an `#if` skips is not reported, decided by libclang's skipped runs (`Module::is_skipped`), as `check_call_arguments` decides, so the report waits for them rather than sitting in `lex_module`. Where an `#if` tests the compiler, libclang and the compiler can disagree: `#ifdef __clang__` around one gives an error gcc would not need, `#ifndef __clang__` lets gcc read one unreported; recorded as a gap until phase 3's preprocessor answer (plan A).
    - "Inside" counts any declaration begun at file scope, not only bodies and initializers (my choice pending the user's review), as the parser rejects a preprocessor line there anyway, and libclang would read such an include at file scope; a typedef, like a declaration with an `=`, ends at its `;`, so `typedef struct { … } T;` counts whole.
    - The review's finding 4 (tests): tests/diagnostics/misplaced_include covers a function body, an X-macro in a `switch`, a struct body, an enum body, a brace initializer and one without braces, an allowed one among an impl's items and at file scope, one after a typedef's struct body, one among a generic impl's and a trait's items, and one in a function body's `#if 0` group; checked_names keeps its impl-level case.
    - The fix-up review's findings: the skipped-run divergence from the compiler is recorded as a gap (above); the "C that Cove rejects" table of docs/from-c.md has a row too; the include is no longer left out of libclang's text, so a later `#error` or `#if` that relies on it cannot hide Cove's error, and the context key is the text libclang reads.
