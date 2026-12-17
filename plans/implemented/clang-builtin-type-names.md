---
depends-on: [clang-own-records]
---

# Type Names Clang Declares Itself — Implementation Plan

## Overview

clang declares a set of typedefs itself in every C file. These are `__builtin_va_list` and `__NSConstantString` on every target, `__builtin_ms_va_list` on x86-64 and AArch64, 57 SVE types and `__mfp8` on AArch64, 323 RISC-V vector types on RISC-V 64, and a few on PowerPC and WebAssembly. Cove does not know them today. So `__NSConstantString *p = nullptr;` reads as a multiplication and gives the misleading error `'p' is not declared`. `__builtin_va_list ap;`, which the `name name` rule does read as a declaration, gives `ap` a type Cove cannot tell. And `import c "stdarg.h" { __builtin_va_list };` is the error `C header 'stdarg.h' has no declaration named '__builtin_va_list'`.

After this plan, these names follow the rule for every C name that starts with `__` (spec 2.4): a module makes one visible by listing it in one of its `import c` lines, and a listed one is a type name with the type the header reader gives it. The header reader's probe parse, which already types each macro with `typedef NAME __cove_type_NAME;`, also probes every name of a new list, `CLANG_TYPEDEFS`, built from clang 20's own lists of these types. A valid probe means the target has the name, and its underlying type is the name's type. The names go into a new entry of each C file's parse, `CLANG_OWN`, beside `COMMAND_LINE`. They are never merged into a module's `c_visible` as a whole. `drop_unlisted` takes a listed one from that entry, as it takes a header's listed `__` name. Line numbers are those of `feature/clang-own-records` at 3cf2ea75, which this plan builds on.

**Budget:** at most 50 added lines of code under `src/` (85 with comments and blank lines), counted by the formula in `## Verification`; about 10 lines are deleted. At most 140 added test lines. The two decisions below are the user's. Everything else is a proposal of this plan.

---

## Decisions made by the user (2026-12-17)

- **"Make them types."** The typedefs clang declares itself become type names wherever C allows them, with the types the header reader gives them, on x86-64, AArch64 and RISC-V 64.
- **"Listed by an import."** They keep the rule of 2026-11-14 for C names that start with `__` (spec 2.4, `.agents/ssot/c-headers.md`). They are not visible everywhere. A module makes one visible by listing it in an `import c` line's list, as in `import c "stdarg.h" { __builtin_va_list };`, although that header does not declare it: clang predeclares it in every C file. A module with no `import c` line cannot make them visible.
- **"Read it as a type."** An unlisted clang name is read as a type, as the parser reads a header's unlisted `__` names, and left to the C compiler, so `__NSConstantString *p = nullptr;` declares `p` instead of reporting `'p' is not declared`.
- **"For every `__` name."** The shared message for an unlisted `__` name gains "unless an 'import c' line of the module lists it", for header names and clang's alike; the four expected lines it changes are updated.
- **"Allow it."** An import list may name any `__` name of the module's C context, so a `__` macro a `-D` flag defines may be listed too.

---

## Architecture Decisions

### clang's typedefs are an entry of each C file's parse, like the command line's

Each C file's parse (`Context`) gets one more entry after its header lines, `CLANG_OWN`, which holds the typedefs clang declares itself that the build's target has. This follows the precedent of `COMMAND_LINE` ([src/sema/c_headers.h:164](src/sema/c_headers.h#L164)): names that every C file of the build has from no header. Because the entry is part of the context, the header cache keeps it with its types, and the cache's format does not change.[^entry] Unlike `COMMAND_LINE`, the entry is not merged into `c_visible` in `CReader::read`: every name in it starts with `__`, so a module sees one only by listing it.

### A list names one on any `import c` line

`HeaderReader::read_exports` gives `drop_unlisted` every entry of the context, header lines, `COMMAND_LINE` and `CLANG_OWN`, as `file`, where it gave only the header lines' entries ([src/sema/c_headers.cpp:2679](src/sema/c_headers.cpp#L2679)). `drop_unlisted` already accepts a listed name that `file` holds, whichever line of the module's C file brought it. So a clang name joins `c_own` from any of the module's `import c` lines, and the existing code does the rest:

- `c_own` is merged into `c_visible`, so the oracle reads a listed name as a type name in both parser passes, `bind_c_name` binds it to its `CName`, and the checker gives it its type.
- `export_own_names` passes it on when an `export c` line names the header of the line that lists it. An importer then sees it unqualified, and as `m::__builtin_va_list` (spec 2.5). An export list still cannot list it.
- Rule 1 of spec 2.4 reports a listed one used as a value: `(void)__builtin_va_list;` is `'__builtin_va_list' is a type, not a value (spec 2.4)`.
- A header macro of the same name hides it, as in C (`drop_macros` runs after the merges).

The same change lets a list name a `__` macro that a `-D` flag defines, which today is the error that the header has no such name.[^any-line]

| The module writes | x86-64 result |
|---|---|
| `import c "stdarg.h" { __builtin_va_list };` and `__builtin_va_list ap;` | `ap` is a `struct __va_list_tag[1]` |
| `import c "stdio.h" { __NSConstantString };` and `__NSConstantString *p;` | `p` is a `__NSConstantString *`: any header line may list it |
| no `import c` line, and `__NSConstantString *p = nullptr; (void)p.x;` | `p` is declared, `.x` warns that Cove leaves the name to C unless an `import c` line lists it |
| `import lib;`, where `lib` lists `__builtin_va_list` and has `export c "stdarg.h";` | `lib::__builtin_va_list` and `__builtin_va_list` are both typed |
| `import c "stdarg.h" { __builtin_ms_va_list };` on RISC-V 64 | an error that the header has no such declaration and clang does not declare it for this target |

### An unlisted one is a type name to the parser and is left to C

`find_in_c_file` searches the `CLANG_OWN` entry last, after `COMMAND_LINE`. An unlisted clang name is then a name the module's C file declares but does not make visible, as an unlisted header `__` name is today, and the code that handles those needs no change:

- `ModuleTypeOracle::names_type` ([src/sema/collect.cpp:763](src/sema/collect.cpp#L763)) reads it as a type name, so `__NSConstantString *p = nullptr;` declares `p` in every module, also one with no `import c` line.[^unlisted-parse]
- `check_bound` ([src/sema/resolve.cpp:794](src/sema/resolve.cpp#L794)) leaves it to C (`NamePath::left_to_c`), with a type Cove cannot tell.

### The reason for a `__` name left to C says how to list it

The reason the checker gives a `__` name left to C ([src/sema/check_expr.cpp:778](src/sema/check_expr.cpp#L778)) gains the way to make it visible. It changes for every such name, a header's included, from `'__off_t' starts with '__', a name C reserves, which Cove leaves to the C compiler (C23 7.1.3)` to `'__off_t' starts with '__', a name C reserves, which Cove leaves to the C compiler unless an 'import c' line of the module lists it (C23 7.1.3)`. The warning shows it where `.`, `?.`, a method call or `??` needs the type, as today.[^hint]

### Two list errors name their cause

- A listed name of `CLANG_TYPEDEFS` that the build's target lacks keeps the error `drop_unlisted` gives, followed by `, and clang does not declare it for this build's target and flags`.
- A word that the supported C leaves out, as `__int128_t`, is an error in a C header's list as it is in code, with the lexer's text: `'__int128_t' is GCC's spelling, which Cove does not take: write 'int128_t' (spec 7.1)`. The import pre-pass calls the lexer's `word_error`, which becomes `unsupported_word_error` in [src/lex/lexer.h](src/lex/lexer.h).[^int128]

### The list of names comes from clang's own `.def` files

`CLANG_TYPEDEFS`, beside `CLANG_RECORDS` in `src/sema/c_headers.cpp`, lists the five typedefs clang 20's `Sema` declares by hand, then includes the `.def` lists it reads for C. These are `AArch64SVEACLETypes.def`, `PPCTypes.def`, `RISCVVTypes.def` and `WebAssemblyReferenceTypes.def`, from the same LLVM 20 installation whose libclang Cove links. Each `.def` file is an X-macro list: Cove defines its base macro to give the name, then includes it. The resulting 388 names are exactly clang 20's predeclared typedefs on x86-64, AArch64, RISC-V 64, ppc64le and wasm64.[^def-files]

This is the first use of clang's C++ headers in `src/`; libclang has no call that lists these names.[^why-def] `CLANG_RECORDS` stays a table of its own.[^two-tables]

### A probe tells which names the target has, and their types

`probe_text` appends `typedef N __cove_clang_type_N;` for every name of `CLANG_TYPEDEFS` after the macro probes. libclang, with the build's flags, marks the probe invalid where the target lacks `N`. A valid probe's underlying type, read by `convert`, is `N`'s type. This is the same path that gives a header's `typedef __builtin_va_list va_t;` its type, so `N` and a header's typedef of it have the same type.[^probe]

| Name | x86-64 | AArch64 | RISC-V 64 |
|---|---|---|---|
| `__builtin_va_list` | `struct __va_list_tag[1]` | `__builtin_va_list` (clang's `struct __va_list`) | `void *` |
| `__NSConstantString` | `__NSConstantString` | the same | the same |
| `__builtin_ms_va_list` | `char *` | `char *` | not declared |
| `__SVInt8_t` | not declared | the C type `__SVInt8_t`, one Cove does not model | not declared |
| `__rvv_int8m1_t` | not declared | not declared | the C type `__rvv_int8m1_t`, one Cove does not model |

### `...args` reads clang's typedef instead of asking

`Checker::va_param_type` ([src/sema/check_type.cpp:515](src/sema/check_type.cpp#L515)) takes `__builtin_va_list` from the module's `CLANG_OWN` entry in place of its libclang question `typedef __builtin_va_list __cove_type__;`. The entry is there whatever the module lists or imports, so this keeps the user's decision of 2026-12-16 that `args` has the type of `__builtin_va_list` whatever the module imports. The type is the same, and one libclang question per C file goes away.[^va-param]

---

## Internal Structure

The list, after `CLANG_RECORDS` ([src/sema/c_headers.cpp:431](src/sema/c_headers.cpp#L431)). Each `.def` file `#undef`s the macros it uses at its end, so none leaks:

```cpp
/**
 * The typedefs clang 20 declares itself in C on some target (spec 2.4): the five its Sema declares by hand, then the
 * lists it reads, AArch64's SVE types, PowerPC's MMA types, RISC-V's vector types and WebAssembly's reference types.
 * read_macros probes which the build's target has (probe_text).
 */
#define SVE_TYPE(Name, Id, SingletonId) Name,
#define PPC_VECTOR_TYPE(Name, Id, Size) #Name,
#define RVV_TYPE(Name, Id, SingletonId) Name,
#define WASM_TYPE(Name, Id, SingletonId) Name,
constexpr auto CLANG_TYPEDEFS = std::to_array<std::string_view>({
    "__builtin_va_list", "__builtin_ms_va_list", "__NSConstantString", "__int128_t", "__uint128_t",
#include <clang/Basic/AArch64SVEACLETypes.def>
#include <clang/Basic/PPCTypes.def>
#include <clang/Basic/RISCVVTypes.def>
#include <clang/Basic/WebAssemblyReferenceTypes.def>
});
```

The probes, at the end of `probe_text`, after the loop over `calls` ([src/sema/c_headers.cpp:1898](src/sema/c_headers.cpp#L1898)), where the text stands in `BATCH_FILE`, so `read_roles` reads none of their errors:

```cpp
    // Which typedefs clang declares itself the target has: a probe is valid exactly for those (CLANG_TYPEDEFS).
    for (std::string_view name : CLANG_TYPEDEFS) {
        append("typedef " + std::string(name) + " " + std::string(CLANG_TYPE_PROBE_PREFIX) + std::string(name) + ";\n");
    }
```

The new branch in `read_probes`, placed before the `CXCursor_TypedefDecl` branch at [src/sema/c_headers.cpp:1940](src/sema/c_headers.cpp#L1940), which tests no prefix and would otherwise take these probes. An invalid probe falls through every branch and records nothing:

```cpp
        } else if (name.starts_with(CLANG_TYPE_PROBE_PREFIX) && valid) {
            std::string typedef_name = name.substr(CLANG_TYPE_PROBE_PREFIX.size());
            out.clang_typedefs[typedef_name] = convert(clang_getTypedefDeclUnderlyingType(probe));
```

The record, in `read_macros` after `place_macros` ([src/sema/c_headers.cpp:2048](src/sema/c_headers.cpp#L2048)):

```cpp
    // The typedefs clang declares itself that the target has, in every C file, visible where a list names them.
    for (const auto &[name, type] : probes.clang_typedefs) {
        _out->names.at(_headers + CLANG_OWN).typedefs[name] = CName{.type = type, .kind = CKind::Typedef};
    }
```

The end of `find_in_c_file` ([src/sema/c_headers.cpp:4153](src/sema/c_headers.cpp#L4153)):

```cpp
    // The command line's macros come before the headers, so a header's definition of the name is the one C reads;
    // then clang's own typedefs, which a module sees only by listing them (spec 2.4).
    const CDeclarations &command_line = context->names[headers + COMMAND_LINE];
    const CDeclarations &clang_own = context->names[headers + CLANG_OWN];

    return command_line.has(key) ? CFileDeclaration{&command_line, nullptr}
           : clang_own.has(key)  ? CFileDeclaration{&clang_own, nullptr}
                                 : CFileDeclaration{};
```

The list check in the import pre-pass ([src/modules/imports.cpp:303](src/modules/imports.cpp#L303)), a third branch after `check_declared_name`:

```cpp
            } else if (std::string unsupported = unsupported_word_error(text); !unsupported.empty()) {
                error(loc, unsupported);  // as in code, `__int128_t` and its kin (spec 7.1)
            }
```

---

## Ordered Implementation Steps

1. **The entry.** In [src/sema/c_headers.h:164](src/sema/c_headers.h#L164), add `CLANG_OWN` after `COMMAND_LINE` in `ExtraEntry`, with the comment: the typedefs clang declares itself that the build's target has (CLANG_TYPEDEFS), every one starting with `__`, visible only where a list names it. In `CFileDeclaration` (line 203), the comment "null for the command line" becomes "null for the command line and clang's own typedefs". Check: `grep -rn "EXTRA_ENTRIES\|COMMAND_LINE" src` shows no code that assumes one extra entry (`names.resize(lines.size() + EXTRA_ENTRIES)` at [src/sema/c_headers.cpp:2648](src/sema/c_headers.cpp#L2648) sizes it).

2. **The prefix and the list.** In `src/sema/c_headers.cpp`, after `TYPE_PROBE_PREFIX` (line 61), add `constexpr std::string_view CLANG_TYPE_PROBE_PREFIX = "__cove_clang_type_";` with the comment: prefix of the probe typedef read_macros declares for each name of CLANG_TYPEDEFS, `__cove_clang_type___builtin_va_list`. After `CLANG_RECORDS` (line 435), add `CLANG_TYPEDEFS` as in Internal Structure. Check: `make PROFILE=release` builds with no warning, and a temporary `static_assert(CLANG_TYPEDEFS.size() == 388);` compiles (delete it after).

3. **`FileProbes`.** At [src/sema/c_headers.cpp:248](src/sema/c_headers.cpp#L248), add `std::map<std::string, const SemType *> clang_typedefs;  // each typedef clang declares itself that the target has, typed`. Add to the struct's doc comment: and the typedefs clang declares itself that the target has.

4. **`visit_probe`.** At [src/sema/c_headers.cpp:752](src/sema/c_headers.cpp#L752), collect a `CXCursor_TypedefDecl` whose name starts with `TYPE_PROBE_PREFIX` or `CLANG_TYPE_PROBE_PREFIX` (a local `bool type_probe` keeps the line under 120 columns). Its doc comment (lines 748–751) says "each probe typedef, a macro's or a name's of CLANG_TYPEDEFS".

5. **`probe_text`.** At its end ([src/sema/c_headers.cpp:1903](src/sema/c_headers.cpp#L1903), before `return probe;`), append the loop of Internal Structure. Its doc comment (lines 1837–1847) gains a last sentence: last, `typedef __builtin_va_list __cove_clang_type___builtin_va_list;` for each name of CLANG_TYPEDEFS, valid where the target has it.

6. **`read_probes`.** Add the branch of Internal Structure before the `CXCursor_TypedefDecl` branch (line 1940). Its doc comment (lines 1908–1912) adds: the type of each valid CLANG_TYPEDEFS probe, into `clang_typedefs`. Check: `grep -n "CLANG_TYPE_PROBE_PREFIX" src/sema/c_headers.cpp` shows the definition, `visit_probe`, `probe_text` and `read_probes`.

7. **`read_macros`.** After `place_macros(definitions, batch, probes);` (line 2048), add the loop of Internal Structure. Its doc comment (lines 2012–2016) adds: and puts the typedefs clang declares itself that the target has in the `CLANG_OWN` entry.

8. **`read_exports`.** At [src/sema/c_headers.cpp:2679](src/sema/c_headers.cpp#L2679), the loop that fills `file` runs over every entry of `names`, `i < names.size()` in place of `i < lines.size()`, so `file` also holds the `-D` flags' macros and clang's own typedefs. In `drop_unlisted`'s doc comment (lines 2518–2524), the `@param file` line becomes: every declaration of the module's C file: what its headers bring, whichever header brought it, the `-D` flags' macros and the typedefs clang declares itself. Check: `grep -n "CReader::read\b" -A75 src/sema/c_headers.cpp | grep CLANG_OWN` finds nothing; no module's `c_visible` gets the entry whole.

9. **`drop_unlisted`'s error.** At [src/sema/c_headers.cpp:2534](src/sema/c_headers.cpp#L2534), append `", and clang does not declare it for this build's target and flags"` to the message when `std::ranges::find(CLANG_TYPEDEFS, name.name) != CLANG_TYPEDEFS.end()`. The doc comment's `@returns` line adds: naming clang for a name of CLANG_TYPEDEFS.

10. **`find_in_c_file`.** Replace its last two statements ([src/sema/c_headers.cpp:4153](src/sema/c_headers.cpp#L4153)–4156) with the snippet of Internal Structure. Its doc comment in [src/sema/c_headers.h:207](src/sema/c_headers.h#L207) ends: then the `-D` flags' macros, then the typedefs clang declares itself (spec 2.4).

11. **The reason.** At [src/sema/check_expr.cpp:778](src/sema/check_expr.cpp#L778), the text after "which Cove leaves to the C compiler" becomes `" unless an 'import c' line of the module lists it (C23 7.1.3)"`. Update the four lines that hold the old text: `grep -rn "a name C reserves" tests` finds them in `tests/diagnostics/c_header_name_list/expected.txt` (2), `c_header_visibility/expected.txt` (1) and `unknown_reasons/expected.txt` (1). Check: those three tests pass.

12. **`va_param_type`.** At [src/sema/check_type.cpp:515](src/sema/check_type.cpp#L515), replace the question with:

    ```cpp
    const CDeclarations &clang_own = _module->c_context->names[_module->c_file_lines.size() + CLANG_OWN];
    auto found = clang_own.typedefs.find("__builtin_va_list");
    const SemType *type = found != clang_own.typedefs.end() ? found->second.type : _types.unknown();
    param.sem = _param_types[&param] = _types.decayed(type);
    ```

    Its doc comment (lines 510–514) becomes: Record the type of `param`, a named variadic parameter, the va_list variant's parameter: the target's `va_list`, clang's own `__builtin_va_list`, which the module's C file declares (CLANG_OWN) whatever the module lists or imports, adjusted as a parameter (spec 7.6); unknown where libclang could not read the C file. Check: `tests/run/named_varargs` and `tests/diagnostics/named_varargs` pass unchanged.

13. **The lexer's word error.** In [src/lex/lexer.cpp](src/lex/lexer.cpp), move the `} // namespace` at line 778 to before `word_error`'s doc comment (line 760), so the function leaves the anonymous namespace, and rename it `unsupported_word_error`, also at its call in `report_unsupported_tokens` (line 797). Declare it in [src/lex/lexer.h](src/lex/lexer.h) after `report_unsupported_tokens`, with the doc comment: The error for `word` when the supported C leaves it out (UNSUPPORTED_WORDS), as `'__thread' is GCC's spelling, …`, else "". Check: `grep -rn "word_error" src` shows only `unsupported_word_error`.

14. **The import list.** In [src/modules/imports.cpp:303](src/modules/imports.cpp#L303), add the branch of Internal Structure after `check_declared_name(text, loc);`. Check: the errors test of step 18 passes.

15. **The diagnostics tests of the three targets.** Create three directories under `tests/diagnostics/`, each with a `flags` file, `main.cove` and `expected.txt` as in `## Expected Behaviour`, cases 1–3. `flags` holds `--cflag --target=x86_64-linux-gnu`, `--cflag --target=aarch64-linux-gnu` and `--cflag --target=riscv64-linux-gnu`, as [tests/diagnostics/clang_records_aarch64/flags](tests/diagnostics/clang_records_aarch64/flags) does. Check: each prints its `expected.txt` with `cove emit $(cat flags) main.cove`, run twice in the same directory (the second run reads the header cache).

16. **The unlisted and target-lacks tests.** Create `tests/diagnostics/clang_type_names_unlisted/` (no `flags`) and `tests/diagnostics/clang_type_names_target_lacks/` (`flags` as RISC-V 64's) as in cases 4 and 5.

17. **The run test.** Create `tests/run/clang_type_names/va.cove`, `main.cove` and `expected.txt` as in case 6. Check: `cove run` of `main.cove` with the `STRICT_C` flags of [tests/run.sh](tests/run.sh) prints `9 3 1 1`.

18. **The errors test.** Create `tests/errors/import_list_unsupported_word/main.cove` and `expect` as in case 7.

19. **Documentation.** Make the edits of `## Documentation Impact`.

20. **Size.** Run the formula of `## Verification` and stay within the budget.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.h` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/lex/lexer.h` |
| Modify | `src/lex/lexer.cpp` |
| Modify | `src/modules/imports.cpp` |
| Create | `tests/diagnostics/clang_type_names_x86_64/flags` |
| Create | `tests/diagnostics/clang_type_names_x86_64/main.cove` |
| Create | `tests/diagnostics/clang_type_names_x86_64/expected.txt` |
| Create | `tests/diagnostics/clang_type_names_aarch64/flags` |
| Create | `tests/diagnostics/clang_type_names_aarch64/main.cove` |
| Create | `tests/diagnostics/clang_type_names_aarch64/expected.txt` |
| Create | `tests/diagnostics/clang_type_names_riscv64/flags` |
| Create | `tests/diagnostics/clang_type_names_riscv64/main.cove` |
| Create | `tests/diagnostics/clang_type_names_riscv64/expected.txt` |
| Create | `tests/diagnostics/clang_type_names_unlisted/main.cove` |
| Create | `tests/diagnostics/clang_type_names_unlisted/expected.txt` |
| Create | `tests/diagnostics/clang_type_names_target_lacks/flags` |
| Create | `tests/diagnostics/clang_type_names_target_lacks/main.cove` |
| Create | `tests/diagnostics/clang_type_names_target_lacks/expected.txt` |
| Modify | `tests/diagnostics/c_header_name_list/expected.txt` |
| Modify | `tests/diagnostics/c_header_visibility/expected.txt` |
| Modify | `tests/diagnostics/unknown_reasons/expected.txt` |
| Create | `tests/run/clang_type_names/va.cove` |
| Create | `tests/run/clang_type_names/main.cove` |
| Create | `tests/run/clang_type_names/expected.txt` |
| Create | `tests/errors/import_list_unsupported_word/main.cove` |
| Create | `tests/errors/import_list_unsupported_word/expect` |
| Modify | `docs/spec/2-modules.md` |
| Modify | `docs/from-c.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/c-headers.md` |
| Modify | `.agents/ssot/import-lists.md` |
| Modify | `.agents/ssot/parsing.md` |
| Modify | `.agents/ssot/named-variadic-parameters.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

Each message below for a listed name is the one Cove gives today for a header's typedef of the same type (`typedef __builtin_va_list va_t;` and so on), checked with the base's build on all three targets.

**Case 1, x86-64** (`clang_type_names_x86_64/main.cove`). Lines 1–2 are the comment `// The typedefs clang declares itself are type names where an 'import c' line lists them, any line (spec 2.4):` / `// x86-64's, typed as a header's typedef of them is; an unlisted one is left to C.` Then:

```cove
import c "stdarg.h" { __builtin_va_list, __NSConstantString };

int main(void) {
    __NSConstantString *p = nullptr;
    (void)p.nothing;
    __builtin_va_list ap;
    (void)ap.nothing;
    __builtin_ms_va_list m = nullptr;
    (void)m.nothing;
    (void)__builtin_va_list;

    return 0;
}
```

| Line | Today | After |
|---|---|---|
| 3 | `C header 'stdarg.h' has no declaration named '__builtin_va_list'`, and the same for `__NSConstantString`; nothing else | nothing |
| 6–7 | — | `main.cove:7:13: error: '__NSConstantString' has no member named 'nothing'` |
| 8–9 | — | `main.cove:9:14: error: '.nothing' needs a struct or union, but the operand has type 'struct __va_list_tag[1]' (spec 4.1)` |
| 10–11 | — | `main.cove:11:13: warning: Cove cannot tell the type of this operand, so '.nothing' is printed as written: '__builtin_ms_va_list' starts with '__', a name C reserves, which Cove leaves to the C compiler unless an 'import c' line of the module lists it (C23 7.1.3) (spec 2.4)` |
| 12 | — | `main.cove:12:11: error: '__builtin_va_list' is a type, not a value (spec 2.4)` |

**Case 2, AArch64** (`clang_type_names_aarch64/main.cove`; lines 1–2 a comment as in case 1, naming AArch64):

```cove
import c "stdarg.h" { __builtin_va_list, __SVInt8_t, __builtin_ms_va_list };

int main(void) {
    __builtin_va_list *ap = nullptr;
    (void)ap.nothing;
    __SVInt8_t *v = nullptr;
    (void)v.nothing;
    __builtin_ms_va_list m = nullptr;
    (void)m.nothing;

    return 0;
}
```

```text
main.cove:7:14: error: '__builtin_va_list' has no member named 'nothing'
main.cove:9:13: warning: Cove cannot tell the type of this operand, so '.nothing' is printed as written: the C type '__SVInt8_t' is one Cove does not model (spec 2.4)
main.cove:11:13: error: '.nothing' needs a struct or union, but the operand has type 'char *' (spec 4.1)
```

**Case 3, RISC-V 64** (`clang_type_names_riscv64/main.cove`; lines 1–2 a comment as in case 1, naming RISC-V 64). The last diagnostic pins that a name the target lacks stays undeclared, listed or not:

```cove
import c "stdarg.h" { __builtin_va_list, __rvv_int8m1_t };

int main(void) {
    __builtin_va_list ap = nullptr;
    (void)ap.nothing;
    __rvv_int8m1_t *v = nullptr;
    (void)v.nothing;
    __builtin_ms_va_list m = nullptr;
    (void)m;

    return 0;
}
```

```text
main.cove:7:14: error: '.nothing' needs a struct or union, but the operand has type 'void *' (spec 4.1)
main.cove:9:13: warning: Cove cannot tell the type of this operand, so '.nothing' is printed as written: the C type '__rvv_int8m1_t' is one Cove does not model (spec 2.4)
main.cove:10:5: error: '__builtin_ms_va_list' is not a declared type (spec 2.4)
```

**Case 4, no `import c` line** (`clang_type_names_unlisted/main.cove`, any host). Today: `'p' is not declared` at 4:25 and 5:11.

```cove
// A module with no 'import c' line cannot make clang's own typedefs visible, but reads them as type names and leaves
// them to C (spec 2.4).
int main(void) {
    __NSConstantString *p = nullptr;
    (void)p.nothing;

    return 0;
}
```

```text
main.cove:5:13: warning: Cove cannot tell the type of this operand, so '.nothing' is printed as written: '__NSConstantString' starts with '__', a name C reserves, which Cove leaves to the C compiler unless an 'import c' line of the module lists it (C23 7.1.3) (spec 2.4)
```

**Case 5, a name the target lacks, listed** (`clang_type_names_target_lacks/main.cove`, RISC-V 64):

```cove
// A typedef clang declares only on other targets cannot be listed (spec 2.4): RISC-V 64 has no __builtin_ms_va_list.
import c "stdarg.h" { __builtin_ms_va_list };

int main(void) {
    return 0;
}
```

```text
main.cove:2:23: error: C header 'stdarg.h' has no declaration named '__builtin_ms_va_list', and clang does not declare it for this build's target and flags
```

**Case 6, run test** (`tests/run/clang_type_names/`), on whatever host runs `make test`, x86-64 or AArch64. `va.cove` lists two names and passes them on; `main.cove` uses them unqualified and as `va::name`. It prints `9 3 1 1`, and its generated C compiles under the strict flags.

```cove
// Lists two typedefs clang declares itself, which stdarg.h does not declare, and passes them on with the header
// (spec 2.4).
import c "stdarg.h" { __builtin_va_list, __NSConstantString };

export c "stdarg.h";
```

```cove
// The typedefs clang declares itself, listed and passed on by module va: as a parameter's type, a local's, a
// pointer's, a cast's and sizeof's operand, unqualified and as va::name (spec 2.4).
import std::io;
import va;

/** The sum of the `count` ints that `args` holds, read through clang's own `__builtin_va_list`. */
int sum_of(int count, __builtin_va_list args) {
    int total = 0;

    for (int i = 0; i < count; i++) {
        total += va_arg(args, int);
    }

    return total;
}

/** The sum of the `count` ints after `count`. */
int sum(int count, ...args) {
    return sum_of(count, args);
}

int main(void) {
    va::__NSConstantString text = {};
    __NSConstantString *p = &text;
    p.length = 3;
    __builtin_va_list *none = (__builtin_va_list *)nullptr;
    io::printf("%d %ld %d %d\n", sum(2, 4, 5), text.length, none == nullptr,
               sizeof(__builtin_va_list) == sizeof(va_list));

    return 0;
}
```

The same program with header typedefs `va_t` and `ns_t` in place of the two names prints `9 3 1 1` under the strict flags with the base's build.

**Case 7, errors test** (`tests/errors/import_list_unsupported_word/`): `main.cove` is `import c "stdarg.h" { __int128_t };` followed by an empty `int main(void)` returning 0; `expect` is `main.cove:1:23: error: '__int128_t' is GCC's spelling, which Cove does not take: write 'int128_t' (spec 7.1)`. Today: `C header 'stdarg.h' has no declaration named '__int128_t'`.

**Cases checked by hand:**

| # | Input | After |
|---|---|---|
| 8 | Cases 1–5 run twice in one directory | the second run, from the header cache, prints the same |
| 9 | `cove check --index` of case 6 | `p` has the type `__NSConstantString *`, `none` the type `__builtin_va_list` gives on the host, behind a pointer |
| 10 | case 6 built with `--target=aarch64-linux-gnu` and then `riscv64-linux-gnu` in `cflags` and `ldflags`, run under QEMU (`QEMU_LD_PREFIX=/usr/<triple>`, `QEMU_CPU=max`) | prints `9 3 1 1` |
| 11 | `import c "stddef.h" { __vector_quad };` and `int main(void) { __vector_quad *q = nullptr; (void)q; return 0; }` under `--cflag --target=powerpc64le-linux-gnu` | no diagnostic (today the list error, and without the list `'q' is not declared` twice) |
| 12 | `__int128_t x = 1;` | unchanged: `'__int128_t' is GCC's spelling, which Cove does not take: write 'int128_t' (spec 7.1)` |
| 13 | `import c "stdarg.h" { __nonesuch };` | unchanged: `C header 'stdarg.h' has no declaration named '__nonesuch'` |
| 14 | `--cflag -D__LIMIT=4`, `import c "stddef.h" { __LIMIT };` and `(void)__LIMIT.x;` in `main` | `'.x' needs a struct or union, but the operand has type 'int' (spec 4.1)` (today the list error) |
| 15 | a module `lib` that lists `__builtin_va_list` with no `export c` line, and an importer that writes `lib::__builtin_va_list` | unchanged rule: `module 'lib' has no declaration named '__builtin_va_list'` |
| 16 | `tests/run/named_varargs`, `tests/diagnostics/named_varargs`, `tests/diagnostics/clang_records_aarch64`, `tests/run/clang_records`, `tests/run/c_header_name_list`, `tests/run/c_header_name_list_below` | unchanged |

---

## Verification

Run every build and test under the guarded-run rules: one heavy job at a time, under `flock` on the coordinator's lock.

- `make` builds `build/debug_checked/cove`; `make lint` passes.
- The five new diagnostics tests pass as `check_diagnostic` in `tests/run.sh` runs them: `cove emit` with their `flags` prints exactly `expected.txt`. Run each a second time in the same directory, which reads the header cache: same output (case 8).
- The three updated diagnostics tests pass with their new reason text.
- `tests/run/clang_type_names` prints `9 3 1 1` with the `STRICT_C` flags; `tests/errors/import_list_unsupported_word` fails with its `expect` text.
- Cases 9–16 by hand. For case 10, use a scratch project whose `cove.project` adds `--target=<triple>` to `[build]`'s `cflags` and `ldflags`.
- `grep -n "__cove_type__" src/sema/check_type.cpp` finds nothing: `va_param_type`'s question is gone.
- `make test` passes.
- Size, against the commit the branch starts from: `git diff <start> -- src | grep '^+' | grep -v '^+++' | grep -cvE '^\+\s*(//|/\*|\*|$)'` is at most 50, and `git diff <start> -- src | grep '^+' | grep -vc '^+++'` at most 85. With the new test files staged (`git add -N tests`), `git diff <start> -- tests | grep '^+' | grep -vc '^+++'` is at most 140.

---

## Documentation Impact

Every prose edit follows [WRITING.md](WRITING.md). The spec and `from-c.md` text uses fragments only, so `make test` compiles nothing new from them.

- [docs/spec/2-modules.md:112](docs/spec/2-modules.md#L112), the bullet on `import c "header.h" { __a, __b };`: after "anything else is an error.", add: "The C file's other names may be listed too, from any of the module's `import c` lines: a macro a `-D` flag defines, and a typedef clang declares itself (below)."
- The same section, after the bullet on the structs clang declares itself (line 116), one new bullet of one paragraph, whose sentences are, in order (the sub-items below are not bullets of the spec):
    - clang also declares typedefs itself, in every C file: `__builtin_va_list` and `__NSConstantString` on every target, `__builtin_ms_va_list` on x86-64 and AArch64, the SVE types such as `__SVInt8_t` and `__mfp8` on AArch64, and the vector types such as `__rvv_int8m1_t` on RISC-V 64. Other targets have their own, as PowerPC's `__vector_quad`.
    - Like a header's names that start with `__`, such a name is visible only where one of the module's `import c` lines lists it, whichever header that line names: `import c "stdarg.h" { __builtin_va_list };`. An `export c` line for that header passes it on, and importers reach it as `m::__builtin_va_list` (2.5).
    - A listed one has the type a header's typedef of it has. `__builtin_va_list` is `struct __va_list_tag[1]` on x86-64, the struct `__builtin_va_list` on AArch64 and `void *` on RISC-V 64.
    - An unlisted one is still read as a type name, so `__NSConstantString *p = nullptr;` declares `p`, and it is passed to the C compiler as written (rule 3 below).
    - A name the target lacks is not declared. On RISC-V 64, listing `__builtin_ms_va_list` is the error `C header 'stdarg.h' has no declaration named '__builtin_ms_va_list', and clang does not declare it for this build's target and flags`, and `__builtin_ms_va_list m;` is the error `'__builtin_ms_va_list' is not a declared type`.
    - `__int128_t` and `__uint128_t`, which clang declares too, are errors in a list as in code, which name `int128_t` and `uint128_t` (7.1).
- [docs/spec/2-modules.md:130](docs/spec/2-modules.md#L130), rule 3: after "is passed to the C compiler as written, with a type Cove cannot tell (above)", add ", whose reason says that an `import c` line of the module can list it".
- [docs/from-c.md:78](docs/from-c.md#L78), the bullet on names starting with `__`: add the sentence "Any `import c` line may also list a type name that clang declares itself, which no header declares: `import c "stdarg.h" { __builtin_va_list };`."
- [ARCHITECTURE.md](ARCHITECTURE.md):
    - Item 1, after the sentence that names `parse_export` (`grep -n "parse_export" ARCHITECTURE.md`): a C header's list entry that the supported C leaves out, as `__int128_t`, gets the lexer's error (`unsupported_word_error`, which `report_unsupported_tokens` uses too).
    - Item 2: the phrase "libclang's `__builtin_va_list` adjusted as a parameter" (`grep -n "va_param_type" ARCHITECTURE.md`) becomes "clang's own `__builtin_va_list`, from the `CLANG_OWN` entry of the module's C file (item 6), adjusted as a parameter".
    - Item 6, after the sentence on `COMMAND_LINE` (`grep -n "then \`COMMAND_LINE\`" ARCHITECTURE.md`): then `CLANG_OWN`, the typedefs clang declares itself that the target has. `CLANG_TYPEDEFS` lists clang 20's five and the names of its `.def` lists of SVE, PowerPC, RISC-V vector and WebAssembly types. `probe_text` ends with `typedef N __cove_clang_type_N;` per name, `read_probes` keeps each valid probe's type in `FileProbes::clang_typedefs`, and `read_macros` puts them in the entry. No module's `c_visible` gets the entry whole: a module sees such a name only where it lists it.
    - Item 6, the sentence ending "stops the build (`drop_unlisted`)": "counting what the headers of the modules below brought first" becomes "counting every entry of its context: what the headers of the modules below brought first, the `-D` flags' macros and clang's own typedefs (`read_exports`)", and the sentence adds: for a name of `CLANG_TYPEDEFS`, the error says that clang does not declare it for the target.
    - Item 6, the sentence on `find_in_c_file`: after "with the `CHeaderLine` whose header reaches the declaring file", add "then `COMMAND_LINE` and `CLANG_OWN`, with no line".
- [.agents/ssot/c-headers.md](.agents/ssot/c-headers.md):
    - Under Decisions, add: clang's own type names (user decisions, 2026-12-17, `plans/clang-builtin-type-names.md`): "Make them types": the typedefs clang declares itself in every C file are type names wherever C allows them, with the types the header reader gives them, on x86-64, AArch64 and RISC-V 64. "Listed by an import": they keep the rule of 2026-11-14 for `__` names, visible only where one of the module's `import c` lines lists them, any line, as no header declares them; a module with no `import c` line cannot make them visible.
    - Under Plan choices, add: clang's own typedefs (same plan): `CLANG_TYPEDEFS` lists clang's five and includes LLVM 20's `.def` lists; the probe parse finds which the target has and types them; a context's `CLANG_OWN` entry holds them and the header cache keeps it; `drop_unlisted` reads every entry of the context, so a `-D` flag's `__` macro can be listed too; `find_in_c_file` searches the entry last, so an unlisted one is a type name to the parser and left to C like a header's `__` name; the reason for every `__` name left to C says that an `import c` line can list it; listing one the target lacks names clang in the error; a word the supported C leaves out is the lexer's error in a C header's list; AMDGPU's types and the `size_t` of `-fms-compatibility` are not listed.
- [.agents/ssot/import-lists.md](.agents/ssot/import-lists.md), Decisions: add the sentence: A C header's list may also name a typedef clang declares itself, from any `import c` line, as no header declares it (user decision, 2026-12-17, [c-headers.md](c-headers.md)).
- [.agents/ssot/parsing.md](.agents/ssot/parsing.md): delete the last Known gaps line, on type names clang declares itself.
- [.agents/ssot/named-variadic-parameters.md](.agents/ssot/named-variadic-parameters.md): add a `## Plan choices` section before Known gaps with one bullet: since `plans/clang-builtin-type-names.md`, `Checker::va_param_type` reads `__builtin_va_list` from the `CLANG_OWN` entry of the module's C file, which the probe parse fills whatever the module lists or imports, in place of a libclang question; the type is the same.
- [.agents/ssot/README.md](.agents/ssot/README.md): the C headers line ends with "; clang's own typedefs listed like a header's `__` names, on any `import c` line".

---

## Potential Challenges

- **The `.def` files must exist where cove is built.** They are in `libclang-20-dev`, which the Makefile already requires and the Dockerfile's build stage installs. `-isystem $(llvm-config --includedir)` finds them, so the lists always match the libclang that `LLVM_CONFIG` names.
- **`read_probes`' branch order.** The `CXCursor_TypedefDecl` branch tests no prefix; the new branch must come before it, or the names would land in `out.probes` as macros.
- **Header cache size on RISC-V 64.** Each context section gains about 323 `typedef` lines there, five on x86-64. The cache stays valid: the cove executable's digest is part of its key.
- **`warn_c_names`.** With it on, a listed `__builtin_va_list` warns at its uses that it is a C name, as every visible C name does.
- **Run test's pointer to an array type.** On x86-64, `__builtin_va_list *` is a pointer to `struct __va_list_tag[1]`. The same declaration through a header typedef compiles under the strict flags today. If the listed name fails, compare the generated C of the two before changing anything.
- **Two modules export `stdarg.h`'s names.** The run test's `main` takes `va_arg` and `va_list` from `va` alone and does not import `std::libc::varargs`, so no name reaches it twice.

---

## Critical Files

- [src/sema/c_headers.h:164](src/sema/c_headers.h#L164): `ExtraEntry`, the precedent `COMMAND_LINE`.
- [src/sema/c_headers.cpp:2525](src/sema/c_headers.cpp#L2525) (`drop_unlisted`), [2641](src/sema/c_headers.cpp#L2641) (`read_exports`), [2602](src/sema/c_headers.cpp#L2602) (`export_own_names`): the precedent for listed `__` names.
- [src/sema/c_headers.cpp:431](src/sema/c_headers.cpp#L431) (`CLANG_RECORDS`), [61](src/sema/c_headers.cpp#L61) (`TYPE_PROBE_PREFIX`), [248](src/sema/c_headers.cpp#L248) (`FileProbes`), [752](src/sema/c_headers.cpp#L752) (`visit_probe`), [1848](src/sema/c_headers.cpp#L1848) (`probe_text`), [1913](src/sema/c_headers.cpp#L1913) (`read_probes`), [2017](src/sema/c_headers.cpp#L2017) (`read_macros`), [4137](src/sema/c_headers.cpp#L4137) (`find_in_c_file`), [4383](src/sema/c_headers.cpp#L4383) (`CReader::read`, which this plan leaves alone).
- [src/sema/collect.cpp:763](src/sema/collect.cpp#L763): `ModuleTypeOracle::names_type`, which reads `c_visible` and `find_in_c_file` and needs no change.
- [src/sema/resolve.cpp:794](src/sema/resolve.cpp#L794): `check_bound`, which leaves an unlisted `__` name to C.
- [src/sema/check_expr.cpp:777](src/sema/check_expr.cpp#L777): the reason for a name left to C.
- [src/sema/check_type.cpp:515](src/sema/check_type.cpp#L515): `va_param_type`.
- [src/lex/lexer.cpp:760](src/lex/lexer.cpp#L760) (`word_error`) and [src/modules/imports.cpp:292](src/modules/imports.cpp#L292) (the loop over an import list's entries).
- `/usr/lib/llvm-20/include/clang/Basic/AArch64SVEACLETypes.def` and `RISCVVTypes.def`: the macros each defines by default and `#undef`s at its end.
- [plans/implemented/clang-own-records.md](plans/implemented/clang-own-records.md) on `feature/clang-own-records`: `CLANG_RECORDS` and its tests.

---

## Non-Goals

- **An export list naming one.** An export list cannot list a `__` name (spec 2.2); `export c "h";` for the listing line's header passes it on, as for a header's `__` names.
- **Completion, hover docs and doc statements.** The index lists no item for these names, and their use has no target, as for a command-line macro.
- **AMDGPU's types and `-fms-compatibility`'s `size_t`.** Cove runs on no GPU target, and `size_t` is predeclared only in MSVC mode. Such a name keeps today's handling: libclang knows it, so it passes to C with a type Cove cannot tell. Adding a family later is one `#define` and one `#include`.
- **`__int128_t` and `__uint128_t`.** They stay lexer errors in code (spec 7.10), and become the same error in a list.
- **An undeclared name before `*`.** On x86-64, `__SVInt8_t *v = nullptr;` reports `'__SVInt8_t' is not declared` and then `'v' is not declared`, as for any undeclared name. The first error names the cause.

---

## Notes

[^entry]: Clang's typedefs cannot go beside the predefined macros in `Program::predefined_macros`: the header cache writes those as untyped `pmacro` lines, while a context's entries are written with their types (`context_section`). A per-context entry also matches where the information comes from, the parse of that C file with the build's flags. A program-wide set would need a typed cache section of its own.

[^any-line]: No header declares these names, so the user's example lists `__builtin_va_list` on a `stdarg.h` line that does not declare it. `drop_unlisted` already checks a listed name against the whole C file, whichever line brought it, not against the line's own header; giving it every entry of the context is the one-line change that lets clang's names through. Taking only the header entries and `CLANG_OWN` would cost a line more and leave a `__` macro of a `-D` flag the one name of the C file that a list cannot name, while the reason of step 11 tells the user to list it. A list check per line, that this line's header or clang declares the name, was not chosen: it would reject lists that work today, where a module's own header reaches a `__` name through a header of a module below.

[^unlisted-parse]: The oracle already reads an unlisted header `__` typedef as a type, through `find_in_c_file`: checked with the base's build, `import c "sys/types.h";` and `__off_t *p = nullptr; (void)p.nothing;` declare `p` and warn at `.nothing` that Cove leaves `__off_t` to C. Treating clang's names the same way keeps one rule for every `__` name. Reading only listed ones as type names would keep today's misleading `'p' is not declared` for an unlisted `__NSConstantString *p = nullptr;`, the error this plan set out to remove, and would need a rule of its own for clang's names.

[^hint]: Today the reason for a `__` name left to C says only that Cove leaves it to the C compiler, for a header's name as for any other. The user's rule is that listing makes such a name visible, so the reason says so for all of them, in one string. The four expected lines that hold the old text change with it. The reason shows only where Cove needs the type, so code that uses such names without `.` on them gets no new warning.

[^int128]: `CLANG_TYPEDEFS` holds `__int128_t` and `__uint128_t`, as clang declares them by hand on every 64-bit target. Without this check, `import c "h" { __int128_t };` would make one visible, since the lexer rejects the word only in the tokens after the import section, and `m::__int128_t` would then reach it, as the lexer accepts a word next to `::`. The import pre-pass reports the lexer's own error for it, which also covers the other rejected `__` words, as `__thread`, that a list could name. Leaving the two names out of `CLANG_TYPEDEFS` was not chosen: a list would then report that the header has no such declaration, which does not name the cause.

[^def-files]: Checked on this machine: a C++ file that includes the four `.def` files with these macros compiles under `-std=c++20 -Wall -Wextra -pedantic -Wundef` and lists 388 names. That list equals the union of the implicit `TypedefDecl`s that `clang-20 -Xclang -ast-dump` prints for an empty C file on `x86_64-linux-gnu` (5), `aarch64-linux-gnu` (62), `riscv64-linux-gnu` (327), `powerpc64le-linux-gnu` (6) and `wasm64-unknown-unknown -mreference-types` (5). clang's `Sema::Initialize` reads the same `.def` files with the same base macros.

[^why-def]: libclang's `clang_visitChildren` skips implicit declarations, as the clang-own-records plan found. Its code completion drops reserved names of compiler-provided declarations. A hand-written table would be 388 lines that drift from the pinned clang. An on-demand question per name from the parser's oracle was also considered and rejected: it needs mutable state in the oracle, a question during parsing per unknown `__` name, and a new place to keep each answer's type for name resolution. The `.def` files are the source clang itself uses.

[^two-tables]: The user asked whether one table could serve both. `CLANG_RECORDS` answers how a record clang declares is named and written; `register_tag` looks it up by the record's own name, and it has three rows. `CLANG_TYPEDEFS` answers which names the probe parse types, and it has 388 names from clang's lists. Merged, 385 rows would carry empty record columns, and `__builtin_va_list` would appear twice, once per target's record. The two meet only through the probe: `convert` reaches `register_tag` when it types `__builtin_va_list`, so the records keep their names whichever list is read first.

[^probe]: Restating clang's target conditions, such as SVE types on AArch64 only, would be a second copy of clang's rules that could be wrong. Checked with a libclang 20 program on x86-64, AArch64 and RISC-V 64: `typedef __SVInt8_t P;` is invalid on x86-64 and RISC-V; `typedef __builtin_va_list P;` is valid on all three, with `struct __va_list_tag[1]`, `struct __va_list` and `void *`. The probe parse already runs with `-ferror-limit=0` and `-fno-spell-checking` (`ROLE_FLAGS`), so the 380 errors on x86-64 neither stop it nor search for spellings. A parse of the 388 probe lines alone took 3.2 ms against 2.8 ms for one line, so the cost is under a millisecond per C file parse, and only when the header cache misses.

[^va-param]: The question and the probe both type `__builtin_va_list` after the module's C file with the build's flags, through `convert`. `register_tag` keeps one `TagInfo` per record key across parses (`_tags`), so both give the same type object. Where libclang cannot read the C file, neither has an answer, and `args` stays unknown as before. The checker already reads `c_context` without a null test elsewhere (`find_in_c_file` from `check_c_names.cpp` and `check_exact.cpp`), as every module has a C file (user decision, 2026-12-15).

---

## Implementation Notes

- **Base drift.** The plan was written on `feature/clang-own-records` at 3cf2ea75; the branch starts on `feature/incomplete-tag-access` (8d4f5ffb), above `enum-underlying-from-libclang` and `self-referential-tagless-types`. Their changes move the line numbers but none of the code the plan touches, except the import list's loop in `src/modules/imports.cpp`: `parse_name_list` now runs `check_declared_name` only for a module's list, and a C header's list has its own `else if` chain (`only names starting with '__' can be listed after 'import c'`). So the `unsupported_word_error` branch ends that chain rather than following `check_declared_name`; it is reached exactly for a C header's `__` entry, as the plan intends.
- **Comment lines.** The prefix's doc comment is written in the two-line `/** … */` form `FileProbes` uses, and `FileProbes`' doc comment says "and clang's own typedefs the target has", to keep the added lines at 85.
- **Size.** `src/` adds 44 code lines (budget 50) and 85 in all (budget 85); 27 lines are removed, as a changed line counts as removed. The tests add 143 lines (budget 140): 120 for the plan's tests and 23 for audit round 1's two (below). The temporary `static_assert(CLANG_TYPEDEFS.size() == 388);` compiled and was deleted.
- **The ssot's decisions.** The plan's documentation text names two user decisions; the user made three more the same day ("Read it as a type", "For every `__` name", "Allow it"), so `.agents/ssot/c-headers.md` records all five under Decisions, and its plan-choice line keeps only the plan's own choices.
- **Verification.** The five diagnostics tests, the errors test and the run test failed on the base as the plan says and pass; `c_header_name_list`, `c_header_visibility`, `unknown_reasons`, `named_varargs` (run and diagnostics), `clang_records_aarch64`, `clang_records`, `c_header_name_list` and `c_header_name_list_below` pass. Case 8: each diagnostics test run twice with one output directory prints the same, the second from the header cache (`clang_type_names_target_lacks` stops before the cache is written, so both runs parse). Case 9: `cove check --index` gives `p` the type `__NSConstantString *` and `none` `struct __va_list_tag[1] *` on x86-64. Case 10: the run test prints `9 3 1 1` built for AArch64 and RISC-V 64 under QEMU. Cases 11–15 give the plan's results. `make lint` passes.
- **Audit round 1, cases 8 and 14 automated.** The reviewer found two cases the harness can run checked only by hand: listing a `-D` flag's `__` macro (the user's "Allow it") and the header cache's round trip of the `CLANG_OWN` entry, which no test read back, as each diagnostics run gets a fresh output directory. Invariant: `read_exports` gives `drop_unlisted` every entry of the context, and the cache writes and reads every entry by index (`Context::entry`), so a listed clang typedef and `...args` are typed alike from a parse and from the cache. `tests/diagnostics/c_header_list_command_line` pins the first, and `tests/project/test_c_header_cache.sh` now emits a program that lists `__builtin_va_list` and has a named variadic parameter twice with `--target=x86_64-linux-gnu`, both runs giving both types. Tests only; no code changed.
- **Audit rounds 2 and 3** found no BLOCKING item. Their advisories are left as they are: the cache block of `test_c_header_cache.sh` checks the types of both runs but not, by `stamp`, that the second run read the cache (checked by hand on x86-64, AArch64 and RISC-V 64); cases 9 and 11 stay hand checks, as the plan has them. User decision 2026-12-17: the tests' 3 lines over budget are accepted.
- **Predefined macros.** `import c "stddef.h" { __x86_64__ };` was the error `C header 'stddef.h' has no declaration named '__x86_64__'`: the built-in and predefined macros live in `Program::predefined_macros`, not in a context entry, and the plan scoped "Allow it" to the `-D` flags' macros. User decision 2026-12-17: allow predefined macros in an import list, as "any `__` name of the module's C context" covers the macros clang predefines for the build's target and flags. `read_exports` starts the C file's names that `drop_unlisted` checks a list against from `Program::predefined_macros`, so a listed one is visible and typed at its use, as a listed `-D` macro is (`__STDC_VERSION__` is a `long`, `__x86_64__` an `int`), from a parse and from the header cache alike, which records the predefined macros itself (`pmacro`; checked by hand, two runs on one output directory); one the target does not predefine, `__x86_64__` on RISC-V 64, stays the error. The fold's audit found two BLOCKING items, fixed: a predefined macro a `-U` flag removes was still recorded and so listable (`read_declaration` now skips a macro the command-line lines `#undef`, which also keeps `macro_at` from finding it), and an unlisted predefined `__` macro still got `only the C compiler knows '__SIZE_WIDTH__'`, where the reason for a `__` name left to C must say that a list can name it (`Resolver::check_bound` leaves it to C, as a header's). `c_header_list_undefined` pins the first (without the fix it printed nothing), `c_header_list_predefined`'s unlisted use the second. Left as advisories: a listed predefined macro is typed but not evaluated, as no probe asks of it (`int a[__CHAR_BIT__];` says Cove does not evaluate the macro), and no test reads a listed one back from the header cache. Tests: `tests/diagnostics/c_header_list_predefined` lists two macros every target predefines on the host, `clang_type_names_x86_64` lists and uses `__x86_64__`, and `clang_type_names_target_lacks` lists it on RISC-V 64; the first two failed with the list error without the change, the third pins the error. Spec 2.4, ARCHITECTURE.md item 6 and `.agents/ssot/c-headers.md` say so. Size: `src/` now adds 48 code lines (budget 50) and 91 in all (budget 85); the tests add 170 lines (budget 140), 27 of them for this decision. The total passes its budget by 6 lines and the tests by 30, for the exact fixes of the audit's two findings and tests on the host and two targets, as the decision asks, over leaving a removed macro listable and the old reason. User decision 2026-12-17: this overrun is accepted at these counts.
