# Clang Only — Implementation Plan

## Overview

Cove stops supporting gcc and any other C compiler. It builds the generated C with one compiler: the `clang` binary of the LLVM installation that its libclang comes from, LLVM 20. The path is fixed when `cove` itself is built. The `cc` key, the `--cc` option and `$CC` go.

With one C implementation, the questions Cove now asks a separate compiler process become libclang questions, asked through the `CReader` that already answers macro calls ([src/sema/c_headers.h:334](src/sema/c_headers.h#L334)):

- the target triple;
- which lines each `#if` keeps;
- whether a name no header declares exists;
- each enum's underlying type and the types of its constants.

Five process probes and three caches go. Most of [src/backend/c_probe.cpp](src/backend/c_probe.cpp) goes with them, as do the enum rounds of [src/sema/check_constant.cpp:744](src/sema/check_constant.cpp#L744). The gcc-only code goes too: the pre-C23 prelude block and the vector "whole mask" test. The build files, the container images, CI, the tests that wrap or swap the compiler, and every document that promises gcc change with it.

Every path and line number below is as on `main` at 72ab62d0.

**Size budget (hard), in `src/`, counted by `## Verification`'s size formula; tests, documents, the Makefile, the Dockerfile and CI are not counted:**[^budget]

- **added: at most 300 code lines** (neither blank nor comment);
- **added: at most 480 lines** in all, comments and blank lines included;
- **net: at most −400 code lines, and at most −550 lines in all.**

---

## Decisions Made by the User

All of 2026-12-04. Step 13 records them in `.agents/ssot/`.

1. Clang only. gcc is dropped, and the promise in the README and the rationale that "gcc 13 or clang 18" builds the output changes.
2. LLVM 18 is replaced by LLVM 20 (`llvm-config-20`, `clang-20`, `libclang-20-dev`).
3. The C compiler is always the `clang` binary of libclang's own LLVM installation. There is no `cc` key, no `--cc` and no `$CC`.
4. In-process compiling is not part of this plan.
5. Enum types are asked of libclang when they are needed, and `decide_enum_types`' rounds go if a closer look shows that is sound. The closer look is in [Addendum: Lazy enums](#addendum-lazy-enums), and it holds.

Everything under `## Architecture Decisions` that the list above does not state is a plan choice, open to change.

---

## Architecture Decisions

### Every C question goes to libclang, and clang only compiles and links

After this change, Cove starts a compiler process only to compile and to link. Every other question about C goes to libclang, in the same parses and caches that already read the headers and answer macro calls.[^one-implementation]

The precedent is `CReader::ask` ([src/sema/c_headers.cpp:3448](src/sema/c_headers.cpp#L3448)). It parses a module's C file with a question snippet after it, and its answers are cached in `cove-c-macros.cache`. The checker already calls it for macro calls ([src/sema/check_macros.cpp:163](src/sema/check_macros.cpp#L163)) and for member macros ([src/sema/check_type.cpp:711](src/sema/check_type.cpp#L711)). The names question and the Cove enum question become two more snippets of the same kind. The header enums and the target are read from libclang's own data: the cursor of each enum, and the target info of a translation unit (a parsed C file). The kept lines come from libclang's skipped ranges.

| Question | Today | After |
|---|---|---|
| target triple | `cc -dumpmachine`, cached in `<cache home>/cove/target/` | `clang_getTranslationUnitTargetInfo` on an empty file; no cache |
| kept `#if` lines | one `cc -E` run, markers read from the output | `clang_getSkippedRanges` per module, still cached in `cove-c-kept.cache` |
| unknown names | one `cc -fsyntax-only` run, `cove-c-probe.cache` | `CReader::ask` per module and name, in `cove-c-macros.cache` |
| header enum types | a round of `cc -fsyntax-only`, `cove-c-enums.cache` | `clang_getEnumDeclIntegerType` while the headers are read, in `cove-c-headers.cache` |
| Cove enum types | rounds of `cc -fsyntax-only`, `cove-c-enums.cache` | `CReader::ask` when the type is first needed, in `cove-c-macros.cache` |
| enum constant types | asked in the same rounds | C23's rule, from libclang's cursor type and whether the enum is fixed |

### The clang path is fixed when cove is built; no start-up check

The Makefile passes `-DCOVE_CLANG='"<llvm-config --bindir>/clang"'`, and `main.cpp` uses that string as the compiler.[^bindir] Cove does not check at start-up that the file exists. A missing clang is reported when a build first runs it, by the existing message of `report_cc_failure` ([src/backend/cc.cpp:75](src/backend/cc.cpp#L75)): `C compiler '/usr/lib/llvm-20/bin/clang' could not be started: No such file or directory`. `cove check`, `cove emit` and the editor never start clang, so they keep working without it.[^no-startup-check]

### `CcCommand` stays, with `cc = {COVE_CLANG}`

`CcCommand` ([src/backend/cc.h:96](src/backend/cc.h#L96)) keeps its three fields. `cc` always holds the one word `COVE_CLANG`. `compile_and_link`, `report_cc_failure`, `obj/command` and `compiler_identity` keep reading it unchanged. `split_command` stays, as `$PKG_CONFIG` still uses it.[^keep-cccommand]

### The target comes from libclang, without a cache or a `--target` flag

A free function `c_target(cflags, problem)` in `c_headers.cpp` parses an empty unsaved file with the build's flags and returns `clang_TargetInfo_getTriple`. It takes 1 to 6 ms, so it has no cache.[^target-probe] When libclang cannot parse with those flags, the triple is empty and `problem` is `libclang cannot parse C with the build's C flags`. The import pre-pass then reports a target file as it does today: "the target is unknown, as libclang cannot parse C with the build's C flags".

| Flags | Triple | Architecture |
|---|---|---|
| none (on this machine) | `x86_64-pc-linux-gnu` | `x86_64` |
| `--target=aarch64-linux-gnu` | `aarch64-unknown-linux-gnu` | `aarch64` |
| `--target=arm64-apple-macos14` | `arm64-apple-macosx14.0.0` | `aarch64` |
| `--target=nonsense` | empty, with the problem | unknown |

`generate_c` no longer puts `--target=<triple>` before libclang's flags ([src/main.cpp:666](src/main.cpp#L666)). libclang and clang read the same flags and are the same LLVM, so they choose the same target.

### Kept lines come from libclang's skipped ranges

`decide_conditionals` keeps its probe text, its cache and its contract. It now asks a new method, `CReader::kept_lines`, in place of a `-E` run. The probe text is today's `kept_probe` with one change: each marker line `__cove_kept_<i>__` becomes an empty line, whose line number in the text is recorded. Directive `i` keeps the lines after it exactly when no range that `clang_getSkippedRanges` gives for the main file holds that empty line.[^skipped-ranges]

`kept_lines` parses the text as `ask` parses a question, after the command line's lines and with the unsaved texts. It passes `CXTranslationUnit_SkipFunctionBodies`, because only the preprocessor's decisions matter. Its errors are reported at their places by `report_header_errors` ([src/sema/c_headers.cpp:1866](src/sema/c_headers.cpp#L1866)), an active `#error` included. The included files, which `--watch` and the cache follow, come from `clang_getInclusions` at depth one or more.

### Names are asked through `CReader::ask`, with `__is_identifier`

`probe_c_names` asks one snippet per module and name:

```c
#if !defined(N) && !__has_builtin(N) && __is_identifier(N)
void __cove_name__(void) { __typeof__(N) *__cove_use__; }
#endif
```

| `N` | Answer | Why |
|---|---|---|
| `printf` in a module with `stdio.h` | Known | `__typeof__(printf)` is valid |
| `__builtin_expect`, `__LINE__` | Known | the `#if` skips the function |
| `__builtin_va_arg`, `__real__` | Known | a builtin, or a keyword, which is no identifier |
| `twise` | Unknown | "use of undeclared identifier" |
| any, when the module's C file cannot be parsed | CannotTell | the problem is `UNREAD_HEADERS` |

The answer is Known when `MacroAnswer::problem` is empty. It is CannotTell when the problem is `UNREAD_HEADERS`, the text `ask` already gives to an unreadable unit ([src/sema/c_headers.cpp:3106](src/sema/c_headers.cpp#L3106)), now a named constant. In that case `program.c_names_problem` is set to it. Any other problem means Unknown.[^is-identifier] The answers are cached in `cove-c-macros.cache` with every other question, so `cove-c-probe.cache`, the nine-names-per-file limit and the probe files go.

### Header enums are decided while the headers are read

`HeaderReader::tag_of` ([src/sema/c_headers.cpp:1742](src/sema/c_headers.cpp#L1742)) sets a new enum tag's `underlying` to `convert(clang_getEnumDeclIntegerType(definition))` when that is an integer builtin. Otherwise, for an enum that is declared but not defined, it sets the silent unknown, as using such an enum is a C error anyway. A declared-only `enum X : int;` is complete in C23 and gets `int`. The header cache keeps the type on a new `underlying` line, so a cache hit gives the same answer.

An enumeration constant's type follows C23 6.7.2.2. In `HeaderReader::record` ([src/sema/c_headers.cpp:1018](src/sema/c_headers.cpp#L1018)), a constant gets the enum's type (`c->enum_type`) when its enum has a fixed type or libclang's cursor type is not `int`. Otherwise it gets `int`.[^constant-types] Whether an enum is fixed is told by its tokens: a `:` token before the first `{`.

| Header | Constant's type |
|---|---|
| `enum c_mode { C_ON = 1u << 31, C_F24 = 1 << 24 }` | `enum c_mode`, also for `C_F24` |
| `enum c_small { C_A = 1 }` | `int` |
| `enum c_fixed : int { C_FIXED = 1 }` | `enum c_fixed` |
| `enum c_byte : unsigned char { C_B = 1 }` | `enum c_byte` |

`TagInfo::constant_types` ([src/sema/types.h:100](src/sema/types.h#L100)) goes. `Checker::c_value_type` returns the constant's `CName::type`, viewed in the spelling module.

### Cove enums are decided when their type is first needed

The rounds go. A Cove enum without a fixed type is decided the first time the checker makes its type, and an enum with a fixed type too, since its `typeof` may need another enum.[^lazy]

- `TypeTable` gets a member `std::function<void(TagInfo &)> decide_enum`. `TypeTable::tag_type` ([src/sema/types.cpp:577](src/sema/types.cpp#L577)) calls it first for an enum tag with a Cove definition (`tag.def != nullptr`) while it is set.
- `Checker::decide_enum_types` fills `_open_enums`, a map from each Cove enum's `TagInfo` with a body to its module. It sets the hook, calls `lower_tag` on every such enum in module order, then clears the hook.
- `Checker::decide_enum(TagInfo &)` does nothing for a tag that is not in `_open_enums`. Otherwise it first erases the tag, so a cycle cannot decide it twice. It switches `_module` to the enum's module and restores it afterwards. Then:
    - a fixed type gets `lower_type(enum_base)` when that is an integer builtin that is not bit-precise, and the silent unknown otherwise, as today;
    - any other enum gets its values from `enum_values`. If one value is not Known, the enum gets today's reason ("C leaves the value of 'X' undefined, so it cannot ask libclang the underlying type of 'E'"). If every value is Known, it gets the answer of the `EnumTypeAnswers` callback.
- The callback, `enum_underlying` in `c_probe.cpp`, asks in the enum's module:

    ```c
    typedef enum <attributes> { __cove_e0__ = <v0>, __cove_e1__ = <v1> } __cove_enum__;
    void __cove_value__(void) { __typeof__((_Generic((__cove_enum__ *)0, bool *: (bool)0, char *: (char)0, …,
        uint128_t *: (uint128_t)0))) *__cove_result__; }
    ```

    The candidates are the `BuiltinKind`s from `Bool` to `UnsignedInt128`, spelled by `builtin_spelling`. A pointer to an enum is compatible only with a pointer to its underlying type, so exactly one candidate matches. `MacroAnswer::value` is the type.
- When the type libclang gives does not hold every value, the enum's type is one Cove cannot tell: "clang has no integer type that holds every value of 'E'". When libclang gives no type, it is "libclang reports \"<problem>\" for the underlying type of 'E'".[^too-large]

`_round_exprs` and the per-round clearing of `_enum_values` and `_decl_types` go. So do `ask_in_rounds`, `enum_question`, `member_spelling`, `header_constants`, `OpenEnums`, `FixedEnums`, `HeaderConstants`, `NamedConstants` and `EnumAnswer`.

### Caches: three go, the others follow the unsaved texts

| Cache | After |
|---|---|
| `cove-c-probe.cache` (names) | gone; the answers are in `cove-c-macros.cache` |
| `cove-c-enums.cache` | gone; header enums are in `cove-c-headers.cache`, Cove enums in `cove-c-macros.cache` |
| `<cache home>/cove/target/` | gone |
| `cove-c-kept.cache` | stays; key from `reader_identity()` and the flags |
| `cove-c-headers.cache`, `cove-c-macros.cache` | stay |

`command_key` ([src/backend/c_probe.cpp:76](src/backend/c_probe.cpp#L76)) keys the kept cache with `reader_identity()` in place of `compiler_identity(cmd.cc)`, as libclang now gives the answer.[^reader-identity] `reader_identity()`, new in `c_headers.cpp`, returns libclang's version and the digest of the cove executable. `HeaderReader::cache_key` uses it for the first two parts of its own key.

`read_kept` treats a file that has an unsaved text as changed, and `write_kept` writes nothing when an included file has an unsaved text. So a later check of the saved files never reuses an answer from an unsaved text.

### The unsaved-header warning goes

`warn_unsaved_headers` and its message `UNSAVED_HEADER` ([src/backend/c_probe.cpp:33](src/backend/c_probe.cpp#L33)) go. Every answer now comes from libclang, which reads the unsaved texts, so no answer follows the saved file any more.

### gcc's special cases go from the generated C

- `C_PRELUDE` ([src/sema/types.cpp:1259](src/sema/types.cpp#L1259)) loses the `COVE_PRE_C23` block and `COVE_VECTOR_TEST`. It keeps the `__extension__` 128-bit typedefs and their `__SIZEOF_INT128__` guard.
- `vector_equality_text` ([src/backend/c_printer.cpp:479](src/backend/c_printer.cpp#L479)) prints the lane test alone. `WHOLE_TEST_MIN_LANES`, `WHOLE_TEST_MAX_BYTES` and `whole_mask_type` go.[^whole-test]
- `make_cc_command` no longer puts `-g -gdwarf-4 -gno-column-info` in the link flags ([src/main.cpp:590](src/main.cpp#L590)). The link keeps `-Wl,--compress-debug-sections=zlib`.[^debug-link]

### A stale `cc` setting or `--cc` option is an error that says why

| Input | Result |
|---|---|
| `[build]` `cc = "gcc"` in `cove.project` | `cove.project:3: 'cc' is no longer a setting: Cove builds with the clang of the LLVM installation its libclang comes from (docs/build.md)` |
| `cove build --cc gcc` | `cove: error: the option '--cc' is gone: Cove builds with '/usr/lib/llvm-20/bin/clang', the clang of the LLVM installation its libclang comes from (docs/build.md)`, exit status 2 |
| `CC=gcc cove build` | builds with clang; `$CC` is not read |

`apply_key` ([src/project/project.cpp:165](src/project/project.cpp#L165)) checks `path == "build.cc"` before it looks up the maps. `parse_options` ([src/main.cpp:223](src/main.cpp#L223)) still takes `--cc`'s value, so the error names the option and not the value.[^stale-errors]

### The two-implementation disagreements of research/c-oracle.md §3.3 disappear

The report found that the header reader (libclang, clang 18) and the configured compiler (gcc 13) disagree, and proposed fixes in its section 6. With one LLVM and one set of flags, none of them is needed.[^oracle]

- `#ifdef __clang__` in a header reads the same for every answer and for the build, so the `which_t` example types `w` as the build does.
- `BITINT_MAXWIDTH` is declared by `limits.h` for both, and `FLT_SNAN` for neither, so a check and a build agree.
- Change B ("macros from the configured compiler") and change C ("an authority rule") are not needed. Change A (one C file staged once) is independent of this plan and stays open.

### One container image

The Dockerfile builds one image, with `clang-20` as Cove's compiler. The `cove-clang` stage and the `-clang` and `clang` tags go, and `test` is built `FROM runtime`.[^image-packages]

---

## Public API

```cpp
// src/sema/c_headers.h

/** The problem `CReader::ask` gives every question of a C file libclang cannot parse. */
inline constexpr const char *UNREAD_HEADERS = "libclang cannot read the C headers";

/** libclang's version and the digest of the cove executable: what any of libclang's answers depends on besides its input. */
std::string reader_identity();

/**
 * The target triple libclang parses C for with `cflags`; "" with `problem` set when it cannot parse with them.
 */
std::string c_target(const std::vector<std::string> &cflags, std::string &problem);

class CReader {
public:
    // … as today, plus:

    /**
     * Parse `text`, a module's kept probe, as a question is parsed, and set `kept[i]` for each of `lines`, the line of
     * the text after directive `i`, when no range libclang skips holds it; add every file the parse includes to
     * `files`. False after reporting libclang's located errors, or why it cannot tell at `first`.
     */
    bool kept_lines(const std::string &text, const std::vector<unsigned> &lines, const Loc &first,
                    std::vector<bool> &kept, std::set<std::string> &files);
};
```

```cpp
// src/backend/c_probe.h

std::vector<std::unordered_map<std::string, CAnswer>> probe_c_names(Program &program,
                                                                   const std::vector<std::vector<std::string>> &names);

bool decide_conditionals(Program &program, CReader &reader, const CcCommand &cmd, const std::string &c_dir);

/** The underlying type of the Cove enum `question.tag`, asked of libclang in `question.module` (spec 7.4). */
const SemType *enum_underlying(Program &program, const EnumQuestion &question);
```

`c_target(const CcCommand &, const std::string &, std::string &)` and `probe_enum_types` go from `c_probe.h`.

```cpp
// src/sema/check.h

/** A Cove enum whose every value is known, asked once its type is first needed (spec 7.4). */
struct EnumQuestion {
    TagInfo *tag = nullptr;
    const Module *module = nullptr;  // the enum's own module, in whose C file it is asked
    std::vector<WideInt> values;     // its enumerators' values, in order
};

/** The underlying type of a question's enum: an integer builtin, or an unknown type with the reason. */
using EnumTypeAnswers = std::function<const SemType *(const EnumQuestion &)>;

bool check_types(Program &program, const EnumTypeAnswers &underlying_type);
```

```cpp
// src/sema/types.h, in TypeTable

/** While set, called by tag_type first for an enum with a Cove definition (Checker::decide_enum_types). */
std::function<void(TagInfo &)> decide_enum;
```

---

## Internal Structure

`decide_conditionals` after the change. `kept_probe` returns the line of each empty line it writes.

```cpp
bool decide_conditionals(Program &program, CReader &reader, const CcCommand &cmd, const std::string &c_dir) {
    // modules, texts, lines (one vector per module) and kept, as today
    // …
    if (!modules.empty() && !read_kept(cache, key, texts, kept, files)) {
        for (size_t k = 0; k < modules.size(); k++) {
            if (!reader.kept_lines(texts[k], lines[k], first_decided(*modules[k])->loc, kept[k], files)) {
                return false;
            }
        }

        write_kept(cache, key, texts, kept, files);
    }
    // drop_skipped_lines per module, as today; no warn_unsaved_headers
}
```

`kept_lines` reads each skipped range by its file location (`clang_getFileLocation`), not its presumed location, because the chunks hold `#line` directives. It subtracts the number of lines that come before the text (the command line's lines). When the parse gives no unit, it reports at `first`: `Cove needs libclang to tell which lines '#if' keeps, and libclang cannot parse C with the build's C flags (spec 2.4)`.

`Checker::decide_enum`:

```cpp
void Checker::decide_enum(TagInfo &tag) {
    auto open = _open_enums.find(&tag);

    if (open == _open_enums.end()) {
        return;
    }

    const Module *module = open->second;
    _open_enums.erase(open);                    // first: a cycle through `typeof` finds it decided
    const Module *outer = std::exchange(_module, module);
    // fixed: lower_type(tag.def->enum_base); else enum_values, the untold reason or _answers({&tag, module, values})
    // and the check that the answer holds every value
    _module = outer;
}
```

`decide_enum_types(answers)` stores `answers` in a member `_answers`. It fills `_open_enums` from every module's `ast.all<TagDecl>()` enums with a body. Then it sets `_types.decide_enum = [this](TagInfo &tag) { decide_enum(tag); }`, calls `lower_tag(&decl)` for each, and resets the hook to `nullptr`.

---

## Ordered Implementation Steps

Steps 1 to 3 build and pass `make test` (through the guard) on their own. Steps 4 to 12 must ship together, as removing `--cc` breaks the wrapper tests that steps 10 and 11 rewrite. Steps 13 and 14 are documents.

### 1. LLVM 20 and the clang path in the Makefile

- [Makefile:37](Makefile#L37): `LLVM_CONFIG ?= llvm-config-20`. The error at line 40 reads `install libclang 20 with its headers (libclang-20-dev), or set LLVM_CONFIG`.
- After `LLVM_LIBDIR` (line 43), add `LLVM_BINDIR := $(shell $(LLVM_CONFIG) --bindir)`. After `INCS` (line 48), add `INCS += -DCOVE_CLANG='"$(LLVM_BINDIR)/clang"'`, with a comment that the C compiler is that clang (docs/build.md). INCS reaches the compile (line 91) and both clang-tidy lines (89, 114).
- Check: `make` builds with no warning, and `make -n` shows `-DCOVE_CLANG='"/usr/lib/llvm-20/bin/clang"'` on the compile lines.

### 2. The format attribute on three tests/run programs

clang 20's `-Wformat-nonliteral` rejects a `printf` wrapper that forwards its format without saying so.

- [tests/run/attribute_spellings/main.cove](tests/run/attribute_spellings/main.cove): `[[__deprecated__, gnu::format(printf, 1, 2)]] void old(const char *fmt, ...args)`.
- [tests/run/std_libc/main.cove](tests/run/std_libc/main.cove) and [tests/run/std_libc_topics/main.cove](tests/run/std_libc_topics/main.cove): `[[gnu::format(printf, 1, 2)]] void say(const char *format, ...)`.
- Check: each, built with `--cc /usr/lib/llvm-20/bin/clang` and `STRICT_C` before step 4, prints its `expected.txt`.

### 3. libclang's own answers in `c_headers.cpp`

- Export `UNREAD_HEADERS` and use it at [src/sema/c_headers.cpp:3106](src/sema/c_headers.cpp#L3106) and 2195.
- Add `reader_identity()`, and use it in `HeaderReader::cache_key` ([src/sema/c_headers.cpp:2243](src/sema/c_headers.cpp#L2243)) for the version and executable parts.
- Add `c_target(cflags, problem)`. Parse the unsaved file `cove-target.c` with an empty text and `cflags`. Read `clang_getTranslationUnitTargetInfo`, then `clang_TargetInfo_getTriple`, and dispose of both.
- Add `CReader::kept_lines` (Internal Structure).
- `tag_of`: set `underlying` for a new enum tag. Add `enum_is_fixed(CXCursor)`, a token scan of the cursor's extent for a `:` token before the first `{`. `read_entries` ([src/sema/c_headers.cpp:2326](src/sema/c_headers.cpp#L2326)) and `write_entries` ([src/sema/c_headers.cpp:2606](src/sema/c_headers.cpp#L2606)) carry a line `underlying <tag key> <type>` per enum tag, with the type encoding the cache already uses for a name's type.
- `record`: a constant's type is `c->enum_type` when its enum is fixed or the cursor type's kind is not `CXType_Int`, else `int`.
- Check: `make`; `make test` through the guard passes. The enum rounds still ask header enums and simply get the same answers. A header enum constant's type now follows C23, which clang 20 and gcc both give.

### 4. The driver: one compiler, libclang's target

In [src/main.cpp](src/main.cpp):

- Add `constexpr const char *CLANG = COVE_CLANG;` beside the flag constants (line 104 on).
- Remove `compiler_words` (lines 508–523), `target_cache_dir` (541–557), `TARGET_FLAG` (134) and its use in `generate_c` (666–669), `Options::cc`, and `--cc` in `takes_value` (276).
- `parse_options` (line 223): `--cc` reports the gone-option error of Architecture Decisions and returns exit status 2.
- `OPTION_USES`: the entry `"--cc --cflag"` becomes `"--cflag"`. Remove `--cc` from the help text (lines 49 and 71).
- `make_cc_command` (line 575): `.cc = {CLANG}`, and `cove::c_target(cmd.cflags, problem)` for the package check at line 623. Remove `DEBUG_FLAGS` from `ldflags` (line 590). Update its comment and the comments on `PSABI_FLAG`, `LTO_FLAG`, `DEBUG_FLAGS` and `AARCH64` that name gcc.
- `run_loaded` (line 1110), at line 1129: `program.target_triple = cove::c_target(cflags, program.target_problem)`, with `cflags` the user flags line 1131 computes. The `compiler` command goes.
- `generate_c`: `CReader reader(program, cmd.cflags, c_dir)`.
- Check: `grep -n 'compiler_words\|target_cache_dir\|TARGET_FLAG\|getenv("CC")' src/main.cpp` finds nothing.

### 5. `cove.project` loses `cc`

- [src/project/project.cpp:167](src/project/project.cpp#L167): remove `{"build.cc", &project.cc}`. At the top of `apply_key`, after the section check, return the stale-key message for `path == "build.cc"`.
- [src/project/project.h:46](src/project/project.h#L46): remove `Project::cc`.
- Check: `grep -rn 'project.cc\|\.cc\b' src/project` finds nothing.

### 6. `c_probe.cpp`: the kept lines through libclang

- `kept_probe` returns the text and fills a vector of empty-line numbers, one per directive.
- `decide_conditionals` takes the reader (Internal Structure). Its callers pass one: `generate_c` its `reader` ([src/main.cpp:688](src/main.cpp#L688)), and `check_unloaded_files` ([src/main.cpp:1009](src/main.cpp#L1009)) a `cove::CReader reader(scan, cmd.cflags, scan_dir)` made after `make_cc_command`. Remove `run_kept_probe`, `report_located_error`, `DUMP_MACHINE_FLAG`, `KEPT_NAME` and `KEPT_MARKER`.
- `command_key` uses `reader_identity()` and the flags.
- `read_kept` and `write_kept` handle unsaved files (the Caches decision), asking `unsaved_text(path) != nullptr` ([src/support/source.h:102](src/support/source.h#L102)) for each listed file.
- Remove `warn_unsaved_headers` and `UNSAVED_HEADER`.
- Check: `grep -n 'run_captured\|getpid' src/backend/c_probe.cpp` finds nothing.

### 7. `c_probe.cpp`: names through `ask`

- Rewrite `probe_c_names(program, names)`. Per module and name, call `program.c_reader->ask(module, snippet, {})` with the snippet of Architecture Decisions, and map the answer.
- Remove `CACHE_FILE`, `PROBE_NAME`, `MAX_PROBED_NAMES`, `USE_LINE`, `DECLARATION_LINE`, `ProbeFile`, `cache_key`, `read_answers`, `probe_function`, `probe_text`, `probe_line_at`, `syntax_errors` and `run_probe`.
- `main.cpp` line 733: `program.c_name_answers = cove::probe_c_names(program, names)`.
- Check: `grep -n 'cove-c-probe' -r src` finds nothing.

### 8. The checker: lazy enums

- [src/sema/check.h:17](src/sema/check.h#L17): the new `EnumQuestion` and `EnumTypeAnswers`; remove `EnumAnswer`.
- [src/sema/types.h](src/sema/types.h): add `TypeTable::decide_enum`; remove `TagInfo::constant_types` (lines 100–104). [src/sema/types.cpp:577](src/sema/types.cpp#L577): `tag_type` calls the hook first. Update the comment at line 417.
- [src/sema/check_internal.h](src/sema/check_internal.h): remove `NamedConstants`, `HeaderConstants`, `OpenEnums`, `FixedEnums` (lines 230–241), `member_spelling` (253), `ask_in_rounds`, `enum_question` and `header_constants` (411–414) and `_round_exprs` (568–571). Add `decide_enum`, `_open_enums` and `_answers`.
- [src/sema/check_constant.cpp](src/sema/check_constant.cpp): rewrite `decide_enum_types` (line 744), add `decide_enum`, remove lines 797–950. `constant_type` (691) becomes a call of `enum_constants_type`, so `enumerator_type` and `enumerator_value` call that directly and `constant_type` goes. `c_value_type` (702) returns `view_in(spelling_module(path), c.type)`.
- [src/sema/check_expr.cpp:125](src/sema/check_expr.cpp#L125): remove the `_round_exprs` lines.
- [src/sema/check.cpp:460](src/sema/check.cpp#L460): the parameter is `underlying_type`.
- Check: `grep -rn '_round_exprs\|constant_types\|ask_in_rounds\|EnumAnswer\b' src` finds nothing.

### 9. `c_probe.cpp`: the Cove enum question

- Add `enum_underlying(program, question)` (Architecture Decisions). Keep `c_integer_text`. Remove `ENUM_CACHE_FILE`, `ENUM_PROBE_NAME`, `MAX_ENUM_SLOTS`, `FIRST_CANDIDATE`, `LAST_CANDIDATE`, `FIRST_CONSTANT_LINE`, `EnumPiece`, `EnumFile`, `enum_piece_text`, `enum_context`, `place_enum_question`, `untold_answer`, `REJECTED`, `verdict_answer`, `asked_verdict`, `read_enum_errors`, `probe_enum_types` and the old `c_target`.
- `main.cpp` lines 736–741: `auto enum_type = [&](const cove::EnumQuestion &q) { return cove::enum_underlying(program, q); };`. The `enum_answers` set goes.
- Check: `grep -n 'run_captured\|write_file' src/backend/c_probe.cpp` finds nothing; `wc -l src/backend/c_probe.cpp` is below 360.

### 10. The generated C

- [src/sema/types.cpp:1259](src/sema/types.cpp#L1259): the prelude keeps only the 128-bit typedefs. Shorten its doc comment (lines 1243–1258) to them.
- [src/backend/c_printer.cpp:448](src/backend/c_printer.cpp#L448): remove the whole test (lines 448–470). `vector_equality_text` returns `((t = (a == b)), (bool)((t[0] & … ) != 0))`.
- [src/backend/cc.h:97](src/backend/cc.h#L97): `CcCommand::cc`'s comment says it is `{COVE_CLANG}`.
- Check: `grep -rn 'COVE_VECTOR_TEST\|COVE_PRE_C23\|whole_mask' src` finds nothing.

### 11. Tests that swapped or wrapped the compiler

Each `tests/project/test_*.sh` named here runs with the compiler fixed. A loop `for cc in gcc clang` becomes one run without `--cc`.

- [tests/project/test_enum_types.sh](tests/project/test_enum_types.sh): rewrite on one fixture (Expected Behaviour, Enums). No counting compiler, no cache asserts, no `/nonexistent/cc`, gcc or clang-18 branches.
- [tests/project/test_c_probe.sh](tests/project/test_c_probe.sh): keep the expected diagnostics and the `#error boom` case. Drop `counting-cc` and the gcc branch. The cache case checks that a second check leaves `cove-c-macros.cache` and `cove-c-kept.cache` unchanged (`stamps`).
- [tests/project/test_target.sh](tests/project/test_target.sh): no fake compiler, no target cache. Use `--cflag --target=aarch64-linux-gnu`, `--cflag --target=arm64-apple-macos14` and `--cflag --target=nonsense` (Expected Behaviour, Target). Keep the package-flags case.
- [tests/project/test_target_files.sh](tests/project/test_target_files.sh): remove the `target-cc` wrapper; `foreign=(--cflag "--target=$other-linux-gnu")`.
- [tests/project/test_incremental.sh](tests/project/test_incremental.sh):
    - line 53: `fails "/clang' failed (exit status 1)" "$COVE" build`, which holds wherever the LLVM is installed;
    - drop the `cove-no-such-cc`, `kill-cc`, `wrap-cc` and `rm-cc` cases;
    - the unwritable-log case (line 77) matches `could not be started: cannot write 'build/debug/obj/net__greet.log'`;
    - replace `half-cc` with `-j 2 --cflag -fno-such-flag`, and check that clang's `unknown argument` message appears once.
- [tests/project/test_unseen_c.sh](tests/project/test_unseen_c.sh): its compiler loop becomes one run; drop the `nomarks` block.
- [tests/project/test_settings.sh:28](tests/project/test_settings.sh#L28): `cc = "nosuchcc"` expects the stale-key error; remove line 31.
- [tests/project/test_project_file.sh:67](tests/project/test_project_file.sh#L67): remove `cc = "cc"`.
- [tests/project/test_options.sh:36](tests/project/test_options.sh#L36): expect the gone-option error for `cove init --cc gcc fresh`, exit status 2.
- [tests/project/test_index.sh:1307](tests/project/test_index.sh#L1307): `--cc cove-no-such-compiler` becomes `--cflag --target=nonsense`.
- [tests/project/test_c_headers.sh:30](tests/project/test_c_headers.sh#L30): the three warning checks become: `cove check --unsaved` prints nothing, `__builtin_popcount` and `#ifdef NEVER` follow the unsaved text, and a following `cove check` of the saved files reports what the saved header gives (Expected Behaviour, Unsaved headers).
- [tests/project/test_check.sh](tests/project/test_check.sh) lines 12–22, 188–189 and 198–199: drop `cove-c-probe.cache`, `cove-c-enums.cache` and the `cove/target` asserts.
- One run in place of a loop: [test_vector_types.sh](tests/project/test_vector_types.sh) (and its `COVE_VECTOR_TEST` greps at lines 35–40 expect the lane test), [test_generic_bounds.sh](tests/project/test_generic_bounds.sh), [test_generic_impls.sh](tests/project/test_generic_impls.sh), [test_named_varargs.sh](tests/project/test_named_varargs.sh), [test_inlining.sh](tests/project/test_inlining.sh) (lines 29–47), [test_bench.sh:115](tests/project/test_bench.sh#L115), [test_mocks.sh](tests/project/test_mocks.sh) (lines 538–550, 832, 934–939), [test_cove_test.sh](tests/project/test_cove_test.sh) (its 23 uses of `--cc`) and [test_vscode.sh](tests/project/test_vscode.sh) (lines 2725–2729: the gcc copies go).
- The `cc -c` lines of `test_link.sh`, `test_pkg_config.sh`, `test_empty_modules.sh` and `test_mocks.sh:38` stay. They build test libraries with the system's compiler, not Cove's.
- Check: `grep -rn -- '--cc\|gcc' tests/project/*.sh` finds only those `cc -c` lines, comments about measurements, and the two `--cc` error cases.

### 12. Container images and CI

- [Dockerfile](Dockerfile):
    - the build stage installs `clang clang-tidy g++ libclang-20-dev libclang-common-20-dev llvm-20-dev make`;
    - the runtime installs `ca-certificates clang-20 git pkg-config`;
    - remove the `cove-clang` stage, and build `test` `FROM runtime`;
    - the header comment lists two targets, and line 12 says Ubuntu 24.04 ships clang 20 and libclang 20;
    - the description label ends `with clang 20, for building Cove projects`.
- [.github/workflows/ci.yml:55](.github/workflows/ci.yml#L55): remove the second `build-push-action` step (the `-clang` and `clang` tags).
- `make install` is unchanged. The installed `cove` names the clang of the LLVM it was linked with, as its rpath already names that LLVM's libclang.
- Check: `grep -n 'gcc\|cove-clang\|-18' Dockerfile .github/workflows/ci.yml` finds nothing.

### 13. Decisions and gaps in `.agents/ssot/`

Each line below is the change to make. New decision lines are dated 2026-12-04.

- New file `.agents/ssot/c-compiler.md`, "C compiler". Decisions (the user's, 2026-12-04): clang only; LLVM 20; the compiler is the `clang` of libclang's own installation, its path fixed when cove is built (`COVE_CLANG`); no `cc` key, `--cc` or `$CC`, and a stale one is an error naming the change; in-process compiling is later. Plan choices: no start-up check; `CcCommand` kept; libclang answers every question but compiling and linking. Known gaps: a header enum whose values exceed every integer type has the type clang gives it, which the build warns about (`-Wenum-too-large`) and the check does not.
- `README.md` (ssot index): a line for the new file. Line 25 (Target files): "by the first part of the triple libclang gives for the build's flags". Line 57 (Enum types): "fixed or libclang's, a Cove enum's asked when first needed". Line 71 (Checked names): "a name no header declares asked of libclang after the module's C file".
- `enum-types.md`: the first two decisions stay as history, each with a line "Since clang-only (2026-12-04): libclang is the C compiler's own implementation, so it answers". The plan choices are replaced: header enums are read with `clang_getEnumDeclIntegerType`; Cove enums are asked through `CReader::ask` when `tag_type` first makes their type; constants follow C23, by libclang's cursor type and a `:` token before `{`. The gap about errors in a round's `typeof` goes.
- `checked-names.md`: the probe lines 31–32 become one line on the `ask` snippet with `__is_identifier`, cached in `cove-c-macros.cache`. The gap "libclang is not gcc" (line 37) loses its first half; names inside a macro's replacement text stay.
- `preprocessor.md`: lines 17–19 become: libclang's skipped ranges after the module's headers, with its located errors; a parse libclang cannot make is the cannot-tell error; the cache keyed by `reader_identity()`, never kept from an unsaved text.
- `target-files.md` line 11: the triple libclang gives for the build's flags, with no cache and no `--target` given to libclang.
- `generated-c.md`: line 9 loses the target cache; line 16 (clang 18 rejects `constexpr`) goes.
- `c-headers.md`: line 37 (a guard's definition read differently by the configured compiler) goes. Line 39 says libclang 20 in place of libclang 18; the `pop_macro` case of `tests/project/test_c_headers.sh` shows whether the gap still holds, and the line goes when that case passes without it.
- `debug-information.md` line 15: both halves go (the link takes no `-g`, and there is no other compiler).
- `inlining.md` line 11: the gcc warning half goes.
- `line-mapping.md` lines 9–10: the gcc lines go.
- `macro-calls.md` line 24: libclang 20.
- `string-literals-as-str.md` line 20, `multiple-return-values.md` line 11, `null-safe-access.md` line 11, `bit-precise-and-complex-types.md` line 21 and `supported-c.md` line 26: name clang 20 only.
- `vector-types.md` line 11: the clause "a mask of at least 4 lanes and at most 16 bytes also gets a whole test … keep the lane test" goes, with a dated line that the lane test is the only one since clang-only.
- Check: `grep -rn 'gcc\|clang 18\|libclang 18\|dumpmachine\|cove-c-probe\|cove-c-enums' .agents/ssot` finds only dated history.

### 14. Documents, architecture and CLAUDE.md

Documentation Impact lists each change. Check: `make docs` passes, and the docs check of `make test` passes.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `Makefile` |
| Modify | `Dockerfile` |
| Modify | `.github/workflows/ci.yml` |
| Modify | `src/main.cpp` |
| Modify | `src/project/project.cpp` |
| Modify | `src/project/project.h` |
| Modify | `src/backend/c_probe.cpp` |
| Modify | `src/backend/c_probe.h` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/cc.h` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/c_headers.h` |
| Modify | `src/sema/check.h` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_constant.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `tests/run/attribute_spellings/main.cove` |
| Modify | `tests/run/std_libc/main.cove` |
| Modify | `tests/run/std_libc_topics/main.cove` |
| Modify | `tests/project/test_enum_types.sh`, `test_c_probe.sh`, `test_target.sh`, `test_target_files.sh`, `test_incremental.sh`, `test_unseen_c.sh`, `test_settings.sh`, `test_project_file.sh`, `test_options.sh`, `test_index.sh`, `test_c_headers.sh`, `test_check.sh`, `test_vector_types.sh`, `test_generic_bounds.sh`, `test_generic_impls.sh`, `test_named_varargs.sh`, `test_inlining.sh`, `test_bench.sh`, `test_mocks.sh`, `test_cove_test.sh`, `test_vscode.sh` |
| Create | `.agents/ssot/c-compiler.md` |
| Modify | `.agents/ssot/README.md`, `enum-types.md`, `checked-names.md`, `preprocessor.md`, `target-files.md`, `generated-c.md`, `c-headers.md`, `debug-information.md`, `inlining.md`, `line-mapping.md`, `macro-calls.md`, `string-literals-as-str.md`, `multiple-return-values.md`, `null-safe-access.md`, `bit-precise-and-complex-types.md`, `supported-c.md`, `vector-types.md` |
| Modify | `README.md`, `docs/rationale.md`, `docs/build.md`, `docs/from-c.md`, `docs/spec.md`, `docs/std/vec.md`, `docs/std/string.md` |
| Modify | `ARCHITECTURE.md`, `CLAUDE.md`, `NOTES.md` |

---

## Expected Behaviour

All cases run in `tests/project/` scripts unless marked otherwise, so each can be written before the code.

### Enums (`test_enum_types.sh`, one fixture)

The fixture is today's `source/modes.h` and `source/main.cove` (lines 27–55 of the current test), with `take_int([[exact]] int v)` showing each type by its error. `source/modes.h` gains `enum c_fixed : int { C_FIXED = 1 };`, and `main` gains `auto h = C_FIXED; take_int(h);`. After `main`, the file gains:

```cove
constexpr long L = 1;
enum Big2 { S2 = 1, H2 = (typeof(L))3000000000 }
enum Nx { NX = (typeof(S2))-1 }
static int wide([[exact]] int v) { return v; }
enum Fx : typeof(wide(H2) + 0) { FX = 1 }
struct Box<T> { T v; }
enum Gx : typeof(((Box<Late> *)nullptr).v + 0) { GX = 1 }
enum Late { LATE = 3000000000 }
```

`main` uses `enum Nx nx = NX; (nx + 0).x;`, `enum Fx fx = FX; take_int(fx + 0);` and `enum Gx gx = GX; take_int(gx + 0);`.

| Case | Expected |
|---|---|
| `take_int(k + 0)`, `enum Color { RED, GREEN }` | error: type `unsigned int` |
| `take_int(m + 0)`, header `c_mode` with `1u << 31` | error: `unsigned int` |
| `take_int(x + 0)`, `enum Next { NEXT = HUGE + 1 }` | error: `unsigned int` (Next decided through Big) |
| `take_int(f)`, `auto f = C_F24` | error: `enum c_mode` |
| `take_int(h)`, `auto h = C_FIXED` | error: `enum c_fixed` |
| `(nx + 0).x`, Nx declared after `main`, decided through Big2 | error: operand has type `unsigned int` |
| `wide(H2)` inside Fx's `typeof` | one error, at that call: type `enum Big2` |
| `take_int(fx + 0)` | no error (`int`) |
| `take_int(gx + 0)`, Gx's base through `Box<Late>` | error: `unsigned int` (Late decided before Gx reads it) |
| second check | the same output |
| `--cflag -fshort-enums` | the `k + 0` error goes (Color is `unsigned char`, which promotes); the others stay |
| `enum Wide { W = (int128_t)1 << 70 }`, `take_int(w + 0)` | the cannot-tell error of `[[exact]]`, whose reason says "clang has no integer type that holds every value of 'Wide'" |

### Names (`test_c_probe.sh`)

| Case | Expected |
|---|---|
| `twise(2)` | `'twise' is not declared (spec 2.4)` |
| `__builtin_expect(1, 1)` | no error |
| `local_get(1, 2)` | the argument-count error, as today |
| `#error boom` in an active branch | `source/main.cove:<line>:<col>: error: boom` |
| a second check | no new answer is asked: `cove-c-macros.cache` and `cove-c-kept.cache` keep their stamps |

### Target (`test_target.sh`)

| Command | Expected |
|---|---|
| `cove check --cflag --target=aarch64-linux-gnu` | takes `group.aarch64.cove` |
| `cove check --cflag --target=arm64-apple-macos14` | takes `group.aarch64.cove` |
| `cove check --cflag --target=nonsense` with a target file | `'…' is a target file, and the target is unknown, as libclang cannot parse C with the build's C flags` |
| a package whose `cflags` give another target | today's error, the triple from `c_target` |

### Removed settings (`test_settings.sh`, `test_options.sh`)

The three rows of the stale-setting table under Architecture Decisions, each with its exact text. `cove init --cc gcc fresh` fails with the gone-option error, exit status 2, and creates nothing.

### Unsaved headers (`test_c_headers.sh`)

With `calc.h` unsaved holding `int thrice(int)` and saved without it:

| Command | Expected |
|---|---|
| `cove check --unsaved`, `main` calls `thrice` and `__builtin_popcount` | no output |
| the same with `#ifdef NEVER` around a `return 1;` | no output |
| `cove check` (saved text) after it | `'thrice' is not declared`, not an answer kept from the unsaved text |

### Builds (`test_incremental.sh`)

| Case | Expected |
|---|---|
| a call of a `gnu::error` function | `C compiler '<clang>' failed (exit status 1)`, with `broken` in its output |
| `-j 2 --cflag -fno-such-flag` | clang's `unknown argument` message once, then the failure |
| no clang at the recorded path | manual: `C compiler '<clang>' could not be started: No such file or directory`; `cove check` still works |

### Vectors (`test_vector_types.sh`)

`bool m = v == x;` on `int<4>` prints `bool m = ((t0 = (v == x)), (bool)((t0[0] & t0[1] & t0[2] & t0[3]) != 0));`.

### tests/run

All 81 programs pass under `make test`, the three of step 2 with their attribute. `exact_parameters` and `exported_variables`, whose `constexpr` objects clang 18 rejected, pass.

---

## Verification

- `make` (clang-tidy gate) after each of steps 1, 3 and 12. `make test` through the memory guard after steps 3 and 12, never two at once. `make docs`, and `make vscode`.
- `tests/std` passes `cove test` in debug, `--release` and `--release --cflag -UNDEBUG` under clang 20. This is part of `make test`, and it has not been run with clang 20 yet.
- `docker build --target test .`, once, when the machine has the memory. Otherwise CI runs it on the push.
- Greps:
    - `grep -rn -- '--cc\b' src docs README.md CLAUDE.md` finds only the gone-option error and docs/build.md's line saying it is gone;
    - `grep -rn 'gcc' src` finds only comments about measurements, and none in code;
    - `grep -rn 'COVE_VECTOR_TEST\|COVE_PRE_C23\|cove-c-probe\|cove-c-enums\|dumpmachine' src docs tests` finds nothing;
    - `grep -n 'llvm-config-18\|libclang-18\|clang 18' Makefile Dockerfile README.md CLAUDE.md docs/build.md` finds nothing.
- **Size formula**, against the budget, on the branch's commits:

    ```sh
    git diff --numstat main...feature/clang-only -- src | awk '{a+=$1; d+=$2} END {print "added", a, "removed", d, "net", a-d}'
    git diff -U0 main...feature/clang-only -- src | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)'   # added code lines
    git diff -U0 main...feature/clang-only -- src | grep '^-[^-]' | grep -cvE '^-\s*($|//|/\*|\*)'   # removed code lines
    ```

- Manual: rename `/usr/lib/llvm-20/bin/clang` away in a container (not on the host), and check that `cove build` gives the could-not-start error while `cove check` passes.

---

## Documentation Impact

### `docs/spec.md`

- 2.4, line 126: the conditionals are decided by libclang, the C implementation the build compiles with, with the build's flags and after the module's headers. Its failure cases are libclang's located errors, or that libclang cannot parse with the flags.
- 2.4, rule 4 (line 138): any other name is asked of libclang after the module's C file. It is known when it is a macro, a builtin, a keyword, or a value or type that C declares there. Cove cannot tell only when libclang cannot read the module's C file.
- 2.7, line 236: the architecture is the first part of the triple libclang gives with the build's C flags, so `--target=aarch64-linux-gnu` in `cflags` counts. "a cross compiler such as `aarch64-linux-gnu-gcc`" goes.
- 7.4, line 864: the type is the fixed one, else the one clang chooses with the build's flags, which Cove asks libclang when the enum's type is first needed. A header enum's is read with its declaration. The constants follow C23 6.7.2.2. "gcc and clang make" becomes "clang makes", and the rounds sentence goes.
- 7.10, line 1073: `__extension__` stays, without "gcc's".
- 7.11, lines 1141–1149: the two rows print the lane test alone, and the `COVE_VECTOR_TEST` paragraph goes.
- "GCC and Clang extension" wording stays, as it names the extension.

### `docs/build.md`

- Lines 55 and 79: remove the `cc` key from the example and the table.
- Line 156: remove the `--cc` row.
- Line 179: the C compiler is `<llvm bindir>/clang` of the LLVM that cove was built with (`/usr/lib/llvm-20/bin/clang` on Ubuntu). `$CC` is not read. A `cc` key is an error, and so is `--cc`. Keep the `$PKG_CONFIG` sentence.
- Line 244 (Checking): libclang gives the target with the build's flags, with no cache. libclang decides the conditionals, with `cove-c-kept.cache`. Names and enum types are libclang questions, kept in `cove-c-macros.cache`.
- Line 250: "the caches of the C compiler's answers" becomes "the caches of libclang's answers".
- Line 268: remove the unsaved-header warning example and its paragraph.
- Line 791: the `obj/command` example shows `/usr/lib/llvm-20/bin/clang`.
- Lines 815–880 (Container images): one image, `ghcr.io/jimka/cove:<version>` and `latest`, with clang 20 and libclang 20; one `docker build` line.
- Line 98: Cove adds `-g -gdwarf-4 -gno-column-info` to the compile command and `-Wl,--compress-debug-sections=zlib` to the link. Line 779: `<ldflags>` lose `-g -gdwarf-4 -gno-column-info`.

### `README.md`

- Line 7: "readable C that clang builds", without versions.
- Line 115: building needs clang++, clang-tidy, libclang 20 with its headers (`libclang-20-dev`) and `clang-20`. `make LLVM_CONFIG=llvm-config-NN` uses another LLVM, whose clang then builds the output.

### `docs/rationale.md`

- Line 13: "no new toolchain to trust: clang".
- Lines 258, 363 and 425: "clang 20" in place of "gcc 13 or clang 18" for what the generated C needs.
- Line 495: the names cost is one libclang question per name, cached.
- Lines 499, 528 and 722 (not chosen): drop the gcc-versus-clang reasons, which no longer apply. Add one not-chosen line under the C headers section: "Supporting gcc as well: two C implementations answer differently (research/c-oracle.md, §3.3), and every answer would need the build's compiler to confirm it."
- Lines 931–948 (vectors): the generated C shows the lane test only; remove the whole-test cost and the two not-chosen lines about it.
- Lines 1337–1352 (enums and `[[exact]]`): enums asked of libclang; the line about clang 18's `constexpr` (1348) and the line about clang before 20 (1352) go.
- Measurements made with gcc 13 stay as written, with their compiler named.

### `docs/from-c.md`

- Line 37 (keep your build): compile the generated C with clang 20, `clang -std=c2x …`, since Cove's C is written for clang's reading of the headers.
- Lines 156 and 237: "clang" in place of "gcc and clang" and "gcc".

### `docs/std/`

- `vec.md` line 159 and `string.md` line 147: the gcc-warning gap bullets go.
- `bench.md:62`, `io.md:146` and `string.md` lines 128, 137 and 162 are measurements and stay.

### Other files

- `docs/editors.md` and `docs/profiling.md`: no change; neither names gcc or `--cc`.
- `CLAUDE.md` line 15: libclang 20, through `llvm-config-20`, and the C compiler is that LLVM's clang. Line 20: one image, built with clang 20; `--target test`; a tag publishes `X.Y.Z` and `latest`.
- `ARCHITECTURE.md`:
    - paragraph 3: `probe_c_names` through `CReader::ask`;
    - paragraph 4: lazy enums through `TypeTable::decide_enum`;
    - paragraph 5: `c_probe.cpp`'s three functions, and the vector test without `whole_mask_type`;
    - paragraph 6: `kept_lines`, `c_target`, `reader_identity`, header enum types;
    - paragraph 7: `COVE_CLANG`, no `compiler_words`, `--target` or target cache;
    - paragraph 8: the unloaded files' reader.
- `NOTES.md`: the `COVE_VECTOR_TEST` mention says it is gone.
- `research/`: unchanged, as research reports are kept as written.

---

## Potential Challenges

- **Skipped ranges and `#line`.** `clang_getSkippedRanges` gives physical lines, and a presumed location would follow the chunks' `#line` directives. Mitigation: read ranges with `clang_getFileLocation`, and compare against the empty lines' physical numbers.
- **An enum type made before the hook is set.** `lookup.cpp` makes tag types during name resolution. Mitigation: the hook runs on each `tag_type` call during the sweep, not only the first, and a test with a generic instance over an enum in a `typeof` base pins the order (Addendum: Lazy enums).
- **libclang 20's diagnostic texts.** `read_roles` and `falls_off` match clang's texts. Mitigation: the four texts were checked under clang 20 and are unchanged. `make test` covers them.
- **clang's configuration files.** A `clang.cfg` beside the binary, or `$CLANG_CONFIG_FILE_*`, changes the compile but not libclang. Mitigation: Ubuntu ships none. Record it in `c-compiler.md` as a gap if a test shows libclang ignores them.
- **Packages on Ubuntu 24.04.** `clang-20` and `libclang-20-dev` come from `noble-updates` (universe). Mitigation: the Docker base image enables both, and `docker build` shows it.
- **clang-tidy 18 over LLVM 20's headers.** The headers are included with `-isystem`, so their code is not checked. Mitigation: step 1's `make` shows any problem first.
- **A cache from before the change.** An old `cove-c-kept.cache` has another key and is ignored. Old `cove-c-probe.cache` and `cove-c-enums.cache` files stay in `build/` until `cove clean`. Mitigation: none needed; nothing reads them.

---

## Critical Files

- [src/sema/c_headers.cpp](src/sema/c_headers.cpp): `HeaderReader::ask` (3082), `question_unit` (2751), `read_answer` (2983), `tag_of` (1742), `record` (1002), `report_header_errors` (1866), `cache_key` (2243). This is the precedent every new question follows.
- [src/sema/check_macros.cpp:163](src/sema/check_macros.cpp#L163) and [src/sema/check_type.cpp:706](src/sema/check_type.cpp#L706): the checker asking libclang, the shape `decide_enum` and `probe_c_names` copy.
- [src/backend/c_probe.cpp](src/backend/c_probe.cpp): what stays (`command_key`, `read_cache`, `write_cache`, `c_digest`, `first_decided`, `kept_probe`, `read_kept`, `write_kept`, `decide_conditionals`, `c_integer_text`) and what goes.
- [src/sema/check_constant.cpp:630](src/sema/check_constant.cpp#L630) to 950: `enum_values`, `enum_constants_type`, `enumerator_value`, `decide_enum_types`.
- [src/sema/types.cpp:577](src/sema/types.cpp#L577): `TypeTable::tag_type`.
- [src/main.cpp:575](src/main.cpp#L575) (`make_cc_command`), 661 (`generate_c`), 1110 (`run_loaded`).
- `.agents/ssot/enum-types.md`, `checked-names.md`, `preprocessor.md`, `target-files.md`.
- `research/c-oracle.md` §3.3 and §6, and `research/in-process-clang.md` for the libclang calls.

---

## Non-Goals

- In-process compiling through libclang's own clang, by the user's decision. `CcCommand` and the process paths of `cc.cpp` stay for it.
- Change A of research/c-oracle.md (one C file staged once for every consumer): independent of the compiler choice.
- A precompiled header of the prelude and headers.
- A test-only hook to swap the compiler. The wrapper tests' coverage of `cc.cpp`'s process paths (a compiler killed by a signal, one that cannot start, a half-failed parallel build) goes. The `-fno-such-flag` case keeps a failing parallel build covered.[^lost-coverage]
- A start-up check that clang exists (Architecture Decisions).
- `-std=c23` in place of `-std=c2x`. clang 20 accepts both, and the change touches nothing else.

---

## Addendum: Lazy enums

**The question.** Can each enum be decided when its type is first needed, with no rounds and no forgetting, and give the same types as the rounds?

**The rounds today.** `decide_enum_types` asks all enums whose values are known, then again for enums whose values needed an answer, until nothing is left. It forgets every expression typed in a round, so that a type computed from an undecided enum is not kept. Errors reported in a round use that round's types, which is the gap in `enum-types.md`.

**What a lazy decision needs.**

1. Every read of an enum's underlying type happens after the enum is decided.
2. Deciding an enum only needs things that can be decided first, with no cycle that C allows.
3. Nothing computed while an enum is undecided is kept with a wrong type.

**Why it holds.**

1. The checker makes a Cove enum's `SemType` only through `TypeTable::tag_type`. That covers `lower_tag` ([src/sema/check_type.cpp:341](src/sema/check_type.cpp#L341)), a tag symbol's type ([src/sema/check_type.cpp:141](src/sema/check_type.cpp#L141)), a local tag (157) and `lookup.cpp`'s three calls. The hook runs on every such call during the sweep. So any expression that reads an enum's `underlying` first obtains its type through `tag_type`, and so decides it. Header enums are decided before the checker starts, while the headers are read. After the sweep every Cove enum is decided, so `check_impls` and `check_module` never see an open one.
2. A Cove enum's question needs only its values. A value may use another enum's constant or a `typeof` of one, which decides that enum first through the hook. Within its own definition, an enumerator's type is C23's in-definition type (`int`, or the fixed type), which `enumerator_value` already gives without the underlying type. A cycle such as `enum A : typeof(B_X) { … }` with `enum B : typeof(A_X) { … }` is invalid C. The erase-first rule makes the inner reference see the silent unknown, and the outer enum is then reported where it is used. Today's rounds end the same way.
3. The memo tables `_decl_types` and `_enum_values`, and each expression's `sem`, are filled while enums are decided. Every type they hold was computed after the enums it reads were decided, by point 1. So none needs forgetting. An error reported during the sweep, such as an `[[exact]]` argument inside a `typeof`, uses final types and is reported once.

**What changes for users.** The types are the same as the rounds give, except where a round's error used a partial type, which is now exact. The gap goes.

**One risk.** A `SemType` of a Cove enum made during name resolution is cached in `TagInfo::type`. It is only read through a new `tag_type` call during checking, but a generic instance's `type_args`, set in `resolve.cpp:1075`, hold such a pointer directly. Reading a type argument's underlying type during the sweep, before any `tag_type` call on it, would see the undecided enum. This needs an enum inside a `typeof` that names a generic instance over another enum declared later. The Expected Behaviour fixture adds that case: `struct Box<T> { T v; }` and `enum Gx : typeof(((Box<Late> *)0)->v + 0) { GX }` with `enum Late { LATE = 3000000000 }` after it must make `Gx` an `unsigned int`, so that `gx + 0` is one. If it fails, `Checker::lower_type`'s instance path calls `tag_type` on each type argument, about 3 lines.

---

## Notes

[^budget]: Estimate of the code lines in `src/`, by part.
    Removed: `c_probe.cpp` about 476 of its 638 code lines (the names probe, the `-E` run, the enum probe, `c_target`, the unsaved warning); `check_constant.cpp` about 150 (lines 797–950 and `constant_type`); `check_internal.h`, `check.h`, `check_expr.cpp`, `types.h` about 20; `main.cpp` about 30 (`compiler_words`, `target_cache_dir`, the `--target` prepend, `--cc`, the link's debug flags); the prelude about 20; the vector whole test about 12. Total about 710.
    Added: `c_headers.cpp` about 100 (`kept_lines` 40, `c_target` 25, `enum_is_fixed` 10, the underlying line in the cache 10, `tag_of` and `record` 7, `reader_identity` and the constant 8); `c_probe.cpp` about 70 (`probe_c_names` 25, `enum_underlying` 30, the kept changes 15); the checker about 70 (`decide_enum_types` 30, `decide_enum` 35, the hook 5); `main.cpp` and `project.cpp` about 15. Total about 255.
    Net about −455 code lines. In all, with comments and blank lines: about −730 removed from `c_probe.cpp`, −270 from the checker and −120 elsewhere, against about 420 added, so about −700.

[^one-implementation]: research/c-oracle.md §3.3 shows that the current split gives wrong answers when the compiler is not clang: libclang read headers as clang while gcc built them. With the compiler fixed to libclang's own clang, libclang is the compiler's front end, with the same predefined macros, resource headers, target and flags. So asking it is no longer a guess about the compiler, and a separate process run gives no extra information. Keeping process runs would keep cost: research/in-process-clang.md measured 20 to 60 ms per process probe, against 1 to 6 ms per libclang parse on a warm cache.

[^bindir]: `llvm-config-20 --bindir` gives `/usr/lib/llvm-20/bin`, and `/usr/lib/llvm-20/bin/clang` is "Ubuntu clang version 20.1.2". The same `llvm-config` already gives the libclang that cove links (`LLVM_LIBDIR`), so both come from one installation by construction. A path found at run time, through `clang_getClangVersion` or `PATH`, could name another LLVM.

[^no-startup-check]: The brief proposed a start-up check. It was replaced with the existing failure message, which already names the path and the reason, at the one place clang is used. A start-up check would cost a `stat` on every run, `cove check` included, which does not need clang, and would add a second message for the same fact.

[^keep-cccommand]: The brief proposed keeping `CcCommand`, and this plan keeps it. Replacing `cc` with a constant everywhere would touch `cc.cpp`, `mocks.cpp`, `test_runner.cpp` and `obj/command` for no gain, and in-process compiling, the next step, needs the same flags struct.

[^target-probe]: Measured on this machine with libclang 20: an empty unsaved file parses in 1 to 6 ms. Bad flags such as `--target=nonsense` or `-march=nosuch` give a null unit with no diagnostics, which is why the problem text is fixed rather than taken from a diagnostic. `-fno-such-flag` parses, with a diagnostic that has no location, so the target is still known and the build reports the flag.

[^skipped-ranges]: Probe with libclang 20: `clang_getSkippedRanges(unit, file)` works without `CXTranslationUnit_DetailedPreprocessingRecord`. A range runs from the line of the directive that starts skipping to the line of its closing directive; for `#if defined(NOPE)` at line 10 and `#endif` at 13 it covers lines 10–13. An empty line after a directive is therefore inside a range exactly when the lines after the directive are skipped. An active `#error` is a located diagnostic.

[^is-identifier]: The old probe declared the name on a second line, because gcc's `__builtin_va_arg` is a keyword that `__has_builtin` does not report, and `__typeof__` of a keyword is an error. In clang 20, `__has_builtin` is true for `__builtin_va_arg`, `__builtin_offsetof` and `__builtin_expect`, and `__is_identifier(X)` is false for every keyword (checked for `__real__`, `__builtin_types_compatible_p`, `__auto_type` and `typeof`). So one `#if` line answers every keyword, and only clang has `__is_identifier`, which is now the only compiler.

[^constant-types]: C23 6.7.2.2: for an enum without a fixed type, every constant has type `int` when all values fit `int`, else the enumerated type; for an enum with a fixed type, every constant has the enumerated type. libclang 20's `clang_getCursorType` of a constant gives `int` in the first case and the underlying type otherwise (`unsigned long` for `{1, 0x100000000}`, `unsigned char` for `: unsigned char`). C cannot tell an enum's type from its compatible underlying type through a cursor, so "not `int`" maps to the enum's type. The one case libclang's type cannot tell is a fixed `: int`, which is why the `:` token decides it. libclang has no C API for whether an enum is fixed.

[^lazy]: The rounds exist because a Cove enum's question needs its values, and a value may need another enum's type. Deciding on first need orders the questions by that dependency directly. Addendum: Lazy enums gives the closer look that decision 5 asked for.

[^too-large]: Probe with clang 20: `enum Wide { W = (__int128)1 << 70 }` warns "enumeration values exceed range of largest integer" and gives an underlying type that is not `unsigned __int128`. The generated program would truncate the value, so the type is reported as one Cove cannot tell, which makes `[[exact]]` and other checks say so where it is used.

[^reader-identity]: The kept answer now comes from libclang. A new libclang can change it without changing the clang binary's digest, if only the shared library is upgraded, while the cove executable's digest changes with a rebuild of cove. The header cache already keys on both, so one function serves both caches.

[^whole-test]: The whole test (`(int128_t)t != 0`) existed because gcc 13 stores a lane mask to memory once per lane. `docs/rationale.md` lines 947–948 record that clang already turns the lane test into one mask move and that the whole test costs clang up to three instructions more. With clang only, the lane test is the better code everywhere.

[^debug-link]: Probe with clang 20 and `-flto`: debug information comes from the compile; a link with or without `-g` gives the same executable, and `-g0` at compile with `-g` at link gives none. The flags on the link were for gcc's LTO, which writes debug information at link time. This also closes the `debug-information.md` gap that `-g0` in the user's flags reaches only the compile.

[^stale-errors]: A stale key could be ignored with a warning, but a project that sets `cc = "gcc"` expects gcc's output, and a build with clang would silently differ. An error that says what changed and where to read about it is exact. `$CC` is an environment variable many tools read, often set for other reasons, so it is not read and not reported.

[^oracle]: research/c-oracle.md §3.3 lists three probes that misbehave because libclang is clang 18 and the build is gcc 13: `#ifdef __clang__` typing `which_t` differently, `BITINT_MAXWIDTH` declared only for clang, and `FLT_SNAN` only for gcc. Its section 6 proposes change B (macro definitions read from the configured compiler with `-E -dD`) and change C (libclang proposes and the compiler confirms each binding). Both exist only to reconcile two implementations. The `c-headers.md` gap about a guard's definition read "differently" by the configured compiler and the `checked-names.md` gap "libclang is not gcc" close for the same reason.

[^image-packages]: `apt-cache depends clang-20` lists `libclang1-20`, `libclang-common-20-dev` (the resource headers libclang reads), `llvm-20-linker-tools` (the LTO plugin), `libc6-dev`, `binutils` and the gcc 13 runtime libraries. So the runtime needs only `ca-certificates clang-20 git pkg-config`; gcc, `libc6-dev`, `libclang1-18` and `libclang-common-18-dev` are no longer listed. The `gcc` and `clang` tags existed only to offer a choice that is gone.

[^lost-coverage]: Those cases needed a wrapper script in place of the compiler. Their code paths in `cc.cpp` (`report_cc_failure` with a signal, a start failure, the parallel queue's stop) are unchanged by this plan and are shared with the link step. A hook to swap the compiler only for tests would bring `--cc` back in another form, so the plan drops the cases instead.

## Implementation Notes

1. `clang_getSkippedRanges` gives no ranges without `CXTranslationUnit_DetailedPreprocessingRecord` in libclang 20 (a probe program showed it; footnote skipped-ranges said otherwise), so `HeaderReader::kept_lines` parses with that option beside `SkipFunctionBodies`.
2. `clang_getEnumDeclIntegerType` of a declared-only header enum (`enum c_fwd;`) is `CXType_Invalid`, and converting it crashed in `clang_getUnqualifiedType` under ASan; `tag_of` converts only a valid type, and such an enum keeps the silent unknown its tag starts with.
3. `--cc` stays in `takes_value`, so `cove build --cc gcc` reports the gone option by name, with exit status 2 and the usage, rather than taking `gcc` for the file.
4. Messages name the tag as `TagInfo::name` spells it (`'enum Wide'`), as the other enum messages do. A Cove enum whose libclang question fails says `libclang gives no underlying type of 'enum Color': <problem>`.
5. Expected Behaviour gave `wide(H2)` an error naming `type 'enum Big2'`; `[[exact]]` judges a constant by its value (spec 7.13), so the error is the constant's, `is the constant 3000000000, which its [[exact]] parameter of type 'int' does not hold exactly`, and `test_enum_types.sh` expects that. `take_int(gx + 0)` is at column 17.
6. `test_target.sh`'s package case: a user `--target` comes after the package's flags and wins, so the case gives the target only through the package (riscv64) and matches the message in part, which keeps it independent of the host.
7. `test_incremental.sh` lost the compiler-swapping cases, as footnote lost-coverage says; the case that removed a header the compiler had read (`rm-cc`) gives clang `-fdepfile-entry=source/gone.h` through `--cflag` instead, so a listed dependency is missing without a wrapper. `test_cove_test.sh`'s UBSan probe builds through cove rather than `cc`.
8. Not in the plan's list: `tests/diagnostics/conditionals_unavailable` and `probe_unavailable` used `--cc cove-no-such-compiler`; they now pass `--cflag --target=nonsense`, flags libclang cannot parse, and expect the libclang messages. `exact_parameters` and `unknown_reasons` expect `ask libclang` in the enum reason, and `unknown_reasons`' anonymous header enum `lone` now has the type libclang reads, `unsigned int`, so its `.x` is the error a scalar gets. `test_debug_info.sh` and `test_lto.sh` expect the link without `-g` flags, and `test_debug_info.sh` adds that `--cflag -g0` leaves no debug sections under `lto` (the closed `debug-information.md` gap). `test_cove_test.sh` counts clang's `error: shared` for an `#error shared`.
9. The Docker `test` stage links `/usr/local/bin/cc` to `clang-20`, since `test_*.sh` build their C test libraries with `cc -c`, and the runtime image installs no gcc.
10. The plan's vector example `int<4>` is covered by the existing `c4` case of `test_vector_types.sh`.
11. `c_file_prefix` (`emit_c.cpp`) lost its last caller with the names probe and went.
12. The step-3 checkpoint run of `make test` was stopped when test scripts changed under it, so step 3 was verified only by the targeted tests and the full run of the code commit.
13. `.agents/ssot/string-literals-as-str.md`'s gap about a header macro's `u8` literal went: clang 20, and so libclang 20, give it C23's `unsigned char` elements (checked with `_Generic`).
14. Audit round 1, a function body's `#pragma` in the `#if` question: `kept_probe` placed every own preprocessor line at file scope after the headers, and the old `-E` run only preprocessed them, while libclang parses them, so `#pragma clang loop` or, under `-fopenmp`, `#pragma omp` stopped the check. Invariant: the `#if` question holds exactly the lines that can decide which lines are kept, each at its line. `directive_chunks` now writes a `#pragma`'s `#line` and an empty line in place of its text; its only reader is `kept_probe`, whose slot per directive, and so `Module::directive_lines`' indexes, stay as they were, and a `#pragma` decides no line, as `push_macro` and `pop_macro` are rejected. `test_unseen_c.sh` checks both pragmas beside an `#ifdef`.
15. Audit round 1, the cause libclang's failed parse gives: `UNREAD_HEADERS` said "libclang cannot read the C headers", also for a module with no header, where the cause is the flags (`clang_parseTranslationUnit2` fails only on arguments; a missing header still gives a unit). Invariant: one text names that cause wherever a parse makes no unit. It is now `UNPARSED_FLAGS`, "libclang cannot parse C with the build's C flags", which `c_target` and `kept_lines` use too; its readers are the header parse's error, `CReader::ask`'s problem and `probe_c_names`' CannotTell test, which compares the constant, not a text.
16. Audit round 1, stale clang 18 reasons: the `u8` literal's error said "as C23 and clang 18 give it different types", false with clang 20 only. The message, spec 2.4 and the rationale no longer give that reason; the rejection itself, the user's decision of 2026-12-03, stands and goes to the user as a question. The "libclang 18" comments of `c_headers.cpp`, ARCHITECTURE.md's `read_roles` line and the decimal floating types' message name libclang 20 or clang.
17. Audit round 1, coverage: `test_c_headers.sh` checks that an unsaved header's `#define` decides the kept lines and that neither the unsaved nor the saved answer is taken for the other's; `test_settings.sh` checks that `$CC` is not read. NOTES.md's entries on `COVE_PRE_C23`, gcc's `SmallVec` warning and `CC=clang make test` follow the change, and its known bug that an exported `constexpr` object does not build went: the base already reports a use of one as a static of its module (C23 6.2.2), and clang 18, which had no `constexpr`, is gone (audit round 2). ARCHITECTURE.md's item 5 names `UNPARSED_FLAGS` and the `#pragma`'s empty line (audit round 2).
18. Wide header enums, the user's decision of 2026-12-04 (in place of the plan's known gap): a header enum whose values exceed every integer type has a type Cove cannot tell, `TypeTable::too_large_enum`'s, the same reason as a Cove enum's. `tag_of` finds the enum among the `-Wenum-too-large` warnings of the header parse, which `report_header_errors` collects into `_too_large`, by location (`clang_equalLocations`), as a `#line` in the header gives the warning a presumed place of its own. The header parse takes `-Wsystem-headers -Wenum-too-large` in place of `-w`, as clang hides the warning in a system header otherwise, and acts on no other warning; `report_header_errors` skips an error that a warning makes in a system header, one with an option such as `-Wint-conversion`, since the build hides it too. The header reader leaves out the build's flags that make warnings errors or hide them (`-Werror…`, `-pedantic-errors`, `-w`): `-w` was there (2cab623b, 2026-11-14) so that those flags would not make a header's warnings errors of the header parse, which is not the generated C; the build reports what applies to the generated C. A header that makes one of its own warnings an error (`#pragma clang diagnostic error`) now stops the header read, as it stops the build. Without `-w` the parse costs the same: `clang -fsyntax-only` on std::libc's fourteen headers takes 31 to 32 ms either way, and on `gtk/gtk.h` 200 to 205 ms, 20 runs each. A first design, a second parse without bodies under `-Wno-everything -Wenum-too-large`, cost 73 lines, and the user chose this one (2026-12-04). The header cache keeps the type as a `too_large` line. The enum's constants keep its type and the values clang truncates them to, the values the C program has (an audit of 2026-12-04 found that dropping their values left a macro that names one and a Cove enum's constants with theirs), which `[[exact]]` does not judge by value (note 21). Invariant: a header enum and a Cove enum of the same values get the same type, which Cove cannot tell. `test_enum_types.sh` checks it with and without `-w`, under flags that make warnings errors, through the cache, and in a system header after a `#line`, with a constant and a macro that names one.
19. `u8` literals, the user's decision of 2026-12-04 ("let's change trajectory here"), a functionality of its own after the plan: the lexer no longer rejects a `u8` string literal or character constant, which libclang types as it types the other prefixed literals, `unsigned char` elements and value (clang 20 follows C23), so a `u8` literal is no `Str`; a `u8` character constant counts its characters by bytes, as a plain one does (`ONE_CHARACTER`, `several_characters`). It holds one UTF-8 code unit (C23 6.4.4.5), so one of several, `u8'é'`, or with a universal character name beyond ASCII, `u8'\u00e9'`, is an error that says so (`BEYOND_ASCII`, audit of 2026-12-04), which clang would give the generated C, while `u8'\u0041'` and `u8'\xE9'` stay. `tests/run/u8_literals` checks their types, through `auto` and an `[[exact]]` parameter, and bytes, and `tests/diagnostics/unsupported_lexical` the errors; `tests/diagnostics/u8_literals` went, and the lexical and index tests take `'ab'` as their lexer error. Cove does not report `Str s = u8"x";` itself, as it leaves any struct initialized from a value of another type to the C compiler, which reports it (that is so before this branch too).
20. The Docker `test` stage's `cc` link to clang 20 stays: `test_link.sh`, `test_pkg_config.sh`, `test_empty_modules.sh`, `test_mocks.sh` and `test_vscode.sh` build their C libraries and programs with `cc` (user question 3, 2026-12-04).
21. The `[[exact]]` error for a constant outside its parameter's type (note 5, user question 5, 2026-12-04) was checked: it names the argument by position at the constant's place, its value as Cove computes it, the parameter's type and the reason, that the type does not hold the value, which spec 7.13 states. A header enum clang truncates gives its constants libclang's truncated values, the values the C program has (note 18). The user chose (2026-12-04) that `[[exact]]` cannot tell such a constant, with the enum's reason, as for the rest of an enum whose type Cove cannot tell: a Cove enum's constant, a header's, and a macro alias of one. `fits_as_constant`, which judges values for rule 2 only, first asks `Checker::untold_constant_type` for the constant's type, or a macro's referenced enum constants' (`CName::references`), and gives cannot-tell for one Cove cannot tell, so a pointer or another enum's parameter keeps its no-conversion error and the enum's own parameter takes the constant; any macro that references such a constant counts, an ssot plan choice, and a Cove enum's constant whose value Cove does not evaluate now gives its enum's reason (`tests/diagnostics/exact_parameters`). It cost 17 code lines and 26 in all, after a read-only audit moved it into rule 2 and added a cast macro. `test_enum_types.sh` checks a Cove constant, a header constant, an alias, an alias of an alias, a cast macro, the enum's own parameter and a pointer parameter.
22. Size: with notes 18, 19 and 21 the branch's `src/` adds 503 lines and removes 1280, net −777; code lines alone add 310 and remove 783, net −473, so the net limits hold and the added ones are passed by 23 and 10 lines, which the user accepted for note 21's choice (2026-12-04). Before the user's decisions of 2026-12-04 the branch added 438 lines, 261 of them code; the first design of note 18, a second parse, took it to 514 and 313; reading the warning from the header parse brought it back to 480 and 286; the audit's fixes, with shorter doc comments elsewhere in the branch's code, gave 477 and 293, and note 21's choice 503 and 310.
