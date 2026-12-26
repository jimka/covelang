---
depends-on: [c-name-lookup, shared-c-names, enumerator-values, call-targets]
---

# Import Bindings — Implementation Plan

## Overview

Name resolution finds which import gives a name, and then drops it. Unused imports, the index and the fixes look the segments up again by their text. For `m::cname`, resolution also drops which module `m` is. So Cove cannot tell that `y::MAX` reads a value that module `y` never had, and it says nothing.

This plan does two things:

1. **A path keeps its binding.** `NamePath::import` points to the import binding that gave the path's first segment. The segments stay as written, `m::` included, and `NamePath::c_module` goes. One lookup answers with the Cove symbol, the C meaning, the binding, and whether it reported an error.
2. **A C name is compared with what the import passes on.** Where the module's C reads another macro or declaration than the named module does, the use gets a warning. This closes the three gaps that `c-name-lookup` recorded.

The work is in `src/sema/`, mostly `lookup`, `resolve.cpp`, `unused_imports.cpp`, `index.cpp`, `c_headers` and `names.cpp`, with the fields in [src/parse/ast.h](../src/parse/ast.h) and [src/sema/symbols.h](../src/sema/symbols.h). Line numbers are those of `feature/c-name-lookup` at c17db205. Three branches lie between, so find each place by its symbol.

**Size budget (hard), `src/`:** at most **290** added lines, and at most **60** more lines added than removed. After step 5, which ends part 1, `src/` must not be larger than before. All lines count: code, comments, blank lines and lines with only a brace. If a limit is passed, stop and report.[^size]

---

## Wrong Results Today

Each row was run with the release build of the base. The headers have `#pragma once`. `lib.h` is `#ifdef CFG`, `#define MAX 2`, `#else`, `#define MAX 1`, `#endif`; `config.h` is `#define CFG 1`. Module `y` imports and exports `lib.h`. Module `net` does too, after a private `config.h`.

| # | Program | Result | Correct | Cove says |
|---|---|---|---|---|
| 1 | `import net; import y;`, `y::MAX` | 2, while `MAX` inside `y` is 1 | a warning | nothing |
| 2 | the same with `import y;` first, `net::MAX` | 1, while `net` has 2 | a warning | nothing |
| 3 | `import z; import y;`, where `z` only has a private `config.h`; `y::MAX` | 2 | a warning | nothing |
| 4 | as 1 with `typedef long W;` and `typedef int W;`; `sizeof(y::W)` | 8, in `y` 4 | a warning | nothing |
| 5 | `e` exports `LIM` of its own `b.h`; the using module has its own `a.h` with another `LIM`; `e::LIM` | `a.h`'s | a warning | nothing[^redefined] |
| 6 | `e` has `a.h` (`LIM 1`) and `b.h` (`LIM 2`) and `export { LIM };`; the using module imports first `k`, which has a private `b.h`; `e::LIM` | 1, in `e` 2 | a warning | nothing |
| 7 | `y` passes on `typedef int T;`, `m` passes on `#define T(x) ((x)+1)`; `m::T w` and `y::T(2)` in a module that imports both | `y`'s type; `m`'s macro | a warning for each | nothing |
| 8 | an import cycle `a`, `b`, where `a` passes on `t`, whose private header configures `LIM`; `LIM` in `b` | right | no warning | a warning, if `a` was asked before `b`; none when `b` is asked first |

Row 3 needs no unusual program: any private configuration header of any imported module does it.

Two other suspects were tried and are right today: a module and a trait of one name in `P::area::make` (an error), and an import's alias, whose uses the editor tells apart by their spelling.

---

## Architecture Decisions

### Rules that change

| Rule today | Rule after | Who reads it |
|---|---|---|
| A path bound to a C name has one segment; `c_module` has the rest | A path keeps every segment it was written with | table in step 3 |
| `lookup_module_level` returns null for "not found" and for "reported" | The result says which | 6 places that ask `ambiguous_imports` again |
| `module_bindings` gives a `Module *` | It gives an `ImportBinding`, as `imported` does | 12 places, all named in steps 1 to 4 |
| A module sees a C record when a header line that some import gives has it | A module sees it when an import's own module reads the same record | `c_meaning`, `bind_c_name`, `report_replaced`, `c_name_use` |

The last rule is what spec 2.4 says already: "a module sees a name from an import as the imported module's headers leave it".

### One binding record for modules and names

`ImportBinding` ([src/sema/symbols.h:137](../src/sema/symbols.h#L137)) already says what an unqualified name is bound to, by which list entry and through which imports. That is the precedent, and `module_bindings` takes the same type: `sym` is null, and `imports` holds the one import. The maps never move their nodes, so a pointer to a binding stays valid until the program ends.

### The path holds the pointer, and other segments use `Qualifier`

`NamePath::import` belongs to the first segment. Only `T::Tr::f` has a second reference that is looked up at file scope, the trait's. Its binding is in a new `Qualifier::import`, at the segment where that reference starts. `NamePath::import_at(i)` hides the difference.

| Written | `import_at(0)` | `import_at(1)` | `import_at(2)` |
|---|---|---|---|
| `x`, own or local | null | | |
| `x`, listed or by `*` | the binding of `x` | | |
| `m::x`, Cove or C | the binding of `m` | null | |
| `T::f`, `T` listed | the binding of `T` | null | |
| `m::T::f` | the binding of `m` | null | null |
| `P::Tr::f`, `Tr` listed | that of `P`, or null | the binding of `Tr` | null |
| `P::n::Tr::f` | as above | the binding of `n` | null |
| `MAX`, a bare C name | null: `c_meaning` knows its imports | | |

`import` is set also when the lookup of `m::x` fails, so the index still links `m`.

### A bare C name has no single import

Several imports may give a bare C name. Which of them do is a fact about the module and the name, not about the use. So it is not on the path; it is asked from `gives` and `c_meaning` where needed.

### One lookup, one result

`lookup_module_level` returns a `Reference` with the symbol, the C meaning, the binding and `reported`. `bind_c_name` and the readers of C types take it. The separate pre-check with `meaning` in `lookup_file_scope`, the second one in `bind_c_name`, `c_type_name`, and the questions to `ambiguous_imports` outside `lookup.cpp` and `collect.cpp` go.

`NamePath::reported` keeps the last part for `resolve_type_args`, which runs later.

### What `m::name` means when the C differs

One C file can hold one `MAX`. Cove keeps reading what C reads there, and warns.[^options] The rule, for a use of a C name that the module sees:

- **`m::name`:** what module `m` reads under the name must be the record that this module's C reads.
- **Bare `name`:** if one of the module's own headers gives the record, all is well. Otherwise every import that gives the name, and reads something for this kind of use, must read the same record.

| Imports of the using module | `y::MAX` | `net::MAX` | bare `MAX` |
|---|---|---|---|
| `net`, `y` (C reads 2) | warns | – | warns, naming `y` |
| `y`, `net` (C reads 1) | – | warns | warns, naming `net` |
| `z` (private `config.h`), `y` (C reads 2) | warns | | warns, naming `y` |
| `net` only | | – | – |
| `y`, and an own header with `MAX 1`, read last | – | | – |
| `net`, and an own header with `MAX 1`, read last | | warns | – |

**The same record** means: for two macros, the same text (`same_definition`). For two declarations, the same kind, the same type as messages spell it (`describe_type`), and the same constant. A macro that expands to its own name counts as the declaration it leaves. Names that start with `__` are not judged, as today.

### The text of the warning

```text
'y::MAX' reads 'MAX 2' in 'lib.h', not 'MAX 1' in 'lib.h' as module 'y' does: this module's C holds only one of them (spec 2.4)
'y::W' reads 'long' in 'lib.h', not 'int' in 'lib.h' as module 'y' does: this module's C holds only one of them (spec 2.4)
'm::T' reads 'int' in 'type.h', which module 'm' does not pass on: this module's C holds only one 'T' (spec 2.4)
```

A macro is shown by its definition and a declaration by its type. The first two forms are also used for a bare name. The text states only what is known. It does not name the header that made the difference, since libclang does not tell.

Today's text (`'limit' reads the macro in 'evil.h', which module 'a' brings, not …`) stays for the case it was written for: no import gives the header line of the record that C reads, and the module sees that record through none (neither `given` nor `seen` below). No existing message changes.

### Seeing is a search, not a recursion on unfinished answers

`c_meaning` today asks the importing module's `c_meaning`, which in a cycle meets an answer that is still being made, and keeps the wrong result. It is split into two phases:

1. **What the C file reads:** the kinds, their lines, `own` and `given`. This needs only the module's own C file, so there is no recursion.
2. **Whether the module sees each record:** a search through the imports that give the name. It uses only phase 1 of the other modules and visits each module once.

The result then does not depend on who asks first. Only the module that was asked keeps a phase 2 result.

### The size of `NamePath`

344 bytes become 272, so `Expr` loses 72 of its 928 bytes. `c_module` takes 56 and the pointer 8. The four `bool` fields stand apart today and take 8 bytes each; with `reported` they are moved together into one 8-byte slot. `Qualifier` grows from 72 to 80 bytes, but only impl forms have any.

---

## Internal API

[src/parse/ast.h](../src/parse/ast.h):

```cpp
struct ImportBinding;  // sema/symbols.h

struct Qualifier {
    // … as today, and:
    /** The import binding of this segment, where a trait's reference in `T::Tr::f` starts here; else null. */
    const ImportBinding *import = nullptr;
};

struct NamePath {
    // c_module is removed; and:
    /** Resolution: what an import binds the first segment to, a module or a declaration (spec 2.5); null for none. */
    const ImportBinding *import = nullptr;

    /** Resolution: the lookup of this name has reported an error. */
    bool reported = false;

    /** What an import binds segment `i` to, or null. */
    const ImportBinding *import_at(size_t i) const;
};
```

[src/sema/symbols.h](../src/sema/symbols.h):

```cpp
struct ImportBinding {
    Symbol *sym = nullptr;                // null for a module's name
    const ImportedName *entry = nullptr;
    std::vector<const Import *> imports;

    /** The module a module's name is bound to, or null for a declaration's. */
    Module *module() const;
};
std::unordered_map<std::string, ImportBinding> module_bindings;  // in ModuleScope
```

[src/sema/lookup.h](../src/sema/lookup.h):

```cpp
/** What a one- or two-segment reference names at file scope (spec 2.5). At most one of `sym` and `c` is set. */
struct Reference {
    Symbol *sym = nullptr;
    const CMeaning *c = nullptr;            // unqualified: always when `sym` is null and nothing was reported
    const ImportBinding *import = nullptr;  // of the first segment
    bool reported = false;                  // missing, static or ambiguous: the error is out

    /** The C typedef, or the macro whose expansion is a type, that the reference names, or null (spec 2.4). */
    const CName *c_type() const;
};
Reference lookup_module_level(const Module &module, std::span<const Ident> reference, NameUse use);

/** Binds `path.sym` and `path.import` to the trait it names; reports and leaves `sym` null if there is none. */
void bind_trait_path(const Program &program, const Module &module, NamePath &path);  // was lookup_trait_path
```

`NameMeaning` gets the same `import` field, and `lookup_trait` returns a `Reference`. `c_type_name` is removed.

[src/sema/c_headers.h](../src/sema/c_headers.h):

```cpp
struct CFound {
    const CName *name = nullptr;
    const CHeaderLine *line = nullptr;
    bool hidden = false;
    bool own = false;    // an own header line that is not hidden, or no header at all, gives it
    bool given = false;  // `own`, or a header line that an import gives has it
    bool seen = false;   // `own`, or an import's module reads the same record and sees it
};  // given_by is removed

/** What a module passes on under a name, where it is not the record this module's C reads (spec 2.4). */
struct PassedOther {
    const Module *module = nullptr;
    const CName *name = nullptr;  // null when it passes nothing on for this use
};

/**
 * The first import whose module reads something else under `key` than `module`'s C does, among `through`, or, for null,
 * all that give it when no own header does; none too where the record read is neither `given` nor `seen`.
 */
std::optional<PassedOther> passed_other(const Module &module, const std::string &key, const Import *through,
                                        bool as_type, bool called);
```

For a bare name, an import whose module reads nothing for this use is skipped. Only `through` can give a null `name`.

---

## Ordered Implementation Steps

Build with `make PROFILE=release`. Before step 1, keep a compiler built from the branch below and its outputs (Verification).

**Part 1: the binding. No output changes.**

1. **The records.** In `src/sema/symbols.h`, change `ImportBinding` and `module_bindings`. Fill it at [collect.cpp:733](../src/sema/collect.cpp#L733). Adapt the readers that need the module: `meaning` and `reference_length` (`lookup.cpp`), `collect.cpp:871`, `index.cpp:449`, `fixes.cpp:732` and `844`. In `src/parse/ast.h`, add the new fields and put all `bool` fields of `NamePath` side by side at its end.
   - Check: a temporary `static_assert(sizeof(NamePath) == 328)` compiles. That is 344, less 24 for the `bool` fields, plus 8 for `import`; `c_module` is still there.

2. **One lookup.** In `src/sema/lookup.cpp`:
   - `lookup_module_level` returns a `Reference`. It calls `meaning` once. It sets `import` before it reports anything. An unbound first segment of two gives an empty result, as today.
   - `lookup_exported` keeps its signature but takes the `NameMeaning` that was found, so it does not ask again.
   - Replace each pair of `c_type_name` and `lookup_module_level` by one call and `Reference::c_type()`: `named_head_type` (line 356), `is_callable_variable` (617), `read_head` ([resolve.cpp:1114](../src/sema/resolve.cpp#L1114)) and [collect_impls.cpp:286](../src/sema/collect_impls.cpp#L286).
   - Order matters: where the C type was asked first, a C type still wins, and no error is reported. `Reference` gives that, since `sym` and an error exist only where `c` is null.
   - Use `reported` instead of `ambiguous_imports.contains` in `named_head_type`, `lookup_trait`, `collect_impls.cpp:290` and `resolve.cpp:497`, `587` and `1087`.
   - Check: `grep -rn 'ambiguous_imports' src` shows only `symbols.h`, `collect.cpp` and `meaning` in `lookup.cpp`. `grep -rn 'c_type_name' src` shows nothing.

3. **Resolution fills the path and keeps the segments.** In `src/sema/resolve.cpp`:
   - `lookup_file_scope` takes `NamePath &`, returns the `Reference`, and sets `path.import` and `path.reported`. It no longer calls `meaning` itself.
   - `bind_c_name` takes the `Reference` and returns when `c` is null. Remove the lines that save `loc` and `spelling`, set `c_module` and erase segments. `through` becomes `path.import->module()` when the path is qualified. The C name is `path.segments.back()`.
   - `note_hidden_by_module` runs when `path.reported`, not when the path is qualified, since a bound `m::cname` is now qualified too.
   - `resolve_impl_path` and `record_unfinished_head` set `path.import` from the head's reference, also for `m::` with nothing after it. `resolve_trait_function_of_type` sets `import` of the qualifier where the trait's reference starts.
   - `qualifier_type` gets the head's position from its caller instead of calling `reference_length` (line 1182).
   - Bounds, `impl.trait` (`collect_impls.cpp:479`) and `impl.target` get their binding where they are looked up.
   - A name in an argument that is kept as text (`MacroRole::Other` and `Unknown`) is not resolved. Set its `import` from `meaning` so that `m` in `m::x` there still counts.
   - A name found by its C symbol (`by_c_name`) has no import.

   These places read `segments[0]`, `spelling()` or `loc()` of a path that may now be `m::cname`. Each must use `segments.back()`, so that the C name and the column in messages stay as they are:

   | File | Places (base lines) |
   |---|---|
   | `src/sema/names.cpp` | 22, 38, 136, 158 to 178, 206, 217, 236 to 283, 306, and each `path.loc()` in a report |
   | `src/sema/resolve.cpp` | `bind_c_name`, `reject_hidden_by_local`, `note_unseen_paste`, `warn_unknown_definition`, `record_unseen_paste`, `add_near` (1592), `note_expansion_locals` (1826), `RoleProbe` (1897) |
   | `src/sema/check_macros.cpp` | 316, 375 |
   | `src/sema/check_expr.cpp` | 965, 1074 |
   | `src/sema/check_constant.cpp` | 476, text for libclang |
   | `src/sema/index.cpp` | 566 |
   | `src/sema/tests.cpp` | 276, 363, 405; its messages at 366 and 390, and `check_compose.cpp:239`, too |
   | `src/backend/c_printer.cpp` | 994, the printed name |

   - Check: `grep -rnE 'segments\[0\]|\.spelling\(\)|is_qualified\(\)' src/sema src/backend`, and go through each hit that can see a bound C name.

4. **The readers.** Each reads `import_at` and looks nothing up:

   | Reader | Today | After |
   |---|---|---|
   | `ImportUses::name`, `last`, `impl_head`, the bounds in `walk` (`unused_imports.cpp`) | `module(text)`, `symbol(text, sym)`, `module_bindings.contains` | `binding(const ImportBinding &)`, which marks the binding's imports, and its entry or `*` |
   | `qualifiers`, `path`, `impl_head` (`index.cpp`) | `module_use(ident)` and the two calls for `c_module` | a `namespace` record where `import_at(i)` has a module |
   | `DeclarationWriter::write` (`fixes.cpp:164`) | `c_module.loc` or `loc()` | `loc()` |
   | `warn_c_names`, `is_quiet_c_name` (`resolve.cpp`) | `module_bindings.at` | `path.import` |

   Then remove `NamePath::c_module`, `ImportUses::module`, `ImportUses::symbol` and `module_use`.

   These keep a lookup by text, as nothing resolves the text: `ImportUses::word` and `c_text` (skipped lines, pragmas, attributes), `export_lines` (collection has set `ExportedName::import`), the parser's `ModuleTypeOracle` (it runs before resolution), and the spelling suggestions.
   - Check: `grep -rn 'c_module\b' src` finds nothing. `grep -rn 'module_bindings' src/sema` finds only `symbols.h`, `lookup.cpp`, `collect.cpp`, the `binding` lines of `index.cpp`, and the suggestions in `fixes.cpp`. `static_assert(sizeof(NamePath) == 272)` compiles; remove it.

5. **Compare part 1.** Run the comparison of Verification: no byte may differ. `git diff --shortstat` over `src/` shows no growth.

**Part 2: what the import passes on.**

6. **Two phases in `c_meaning`** ([c_headers.cpp:4864](../src/sema/c_headers.cpp#L4864)). After `shared-c-names` its loop goes over `Context::holders`; keep that loop and its ranks.
   - Phase 1, a private function `c_reading(module, key)`, fills all of `CMeaning` but `seen`. `own` is set by a holder of rank 0 or one without a line, and `given` by today's `given`. The kept entry gets a `bool settled`, and a `bool untold` for the value of that name in today's code, which phase 2 needs.
   - Phase 2, in `c_meaning`, sets `seen` for each kind by the search below, applies the two rules that are there (`untold`, a macro that names itself), and sets `settled`.
   - Remove `CFound::given_by` and the loop that asks `c_meaning` of the imports.

   ```cpp
   // Whether `module` sees `record`, which its C reads: it has it itself, or an import passes that very record on.
   bool sees(const Module &module, const std::string &key, CFound CMeaning::*kind, std::vector<const Module *> &visited) {
       const CFound &here = c_reading(module, key).*kind;
       if (here.own) return true;
       visited.push_back(&module);
       return std::ranges::any_of(module.imports.imports, [&](const Import &i) {
           return gives(i, key) && !contains(visited, i.target) && same_record(c_reading(*i.target, key).*kind, here) &&
                  sees(*i.target, key, kind, visited);
       });
   }
   ```

   - Two tags are the same record when both C files have the tag.
   - Check: row 8 gives no warning, whichever of `a` and `b` stands first in `main`.

7. **The comparison.** Write `same_record` and `passed_other` in `c_headers.cpp`. They use `c_reading` of the imported module and `CMeaning::used(as_type, called)`.

8. **The warning.**
   - In `bind_c_name`, before the test of `reads(…).seen`: where the name is visible and `passed_other` has an answer, add the `Replaced` finding. The wrong-kind error still comes first.
   - In `report_replaced`, ask `passed_other` with `finding.path->import`, and write the new text when it answers. Quote the whole path, at `path.loc()`. Else the text of today.
   - `settle_expansion` ([names.cpp:354](../src/sema/names.cpp#L354)) settles function-like macros at printing: its test becomes `replaced_name(…) != nullptr || passed_other(…)`.
   - The `WrongKind` text at `names.cpp:236` stays.
   - Check: rows 1 to 7 of the first table.

9. **Unused imports.** `c_name_use` marks an import of a seen name when its module's own C reads something of the same kind, and else every import that gives the name, as today. `exposed` takes the import instead of a header line. An import whose record differs is still marked, since the warning tells the user about it.

10. **Tests, documents, gaps.** As in the sections below. Update the paragraphs of `ARCHITECTURE.md` that name `c_module`, `ambiguous_imports`, `given_by` or `c_type_name`.

### Where the branches between meet these steps

| Branch | Meets | What to do |
|---|---|---|
| `shared-c-names` | steps 6 and 7: the loop of `c_meaning`, `first_c_tag`, `index.cpp` | records of one part are one object, so `same_record` starts with a pointer test |
| `enumerator-values` | step 3: `check_constant.cpp:476` | find it by `check_array_length` |
| `call-targets` | step 4: `walk` in `unused_imports.cpp`, which it shortens; `index.cpp`'s calls | no conflict in content |

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h`, `src/parse/ast.cpp` |
| Modify | `src/sema/symbols.h`, `src/sema/lookup.h`, `src/sema/lookup.cpp`, `src/sema/resolve.cpp` |
| Modify | `src/sema/collect.cpp`, `src/sema/collect_impls.cpp` |
| Modify | `src/sema/unused_imports.cpp`, `src/sema/index.cpp`, `src/sema/fixes.cpp`, `src/sema/names.cpp` |
| Modify | `src/sema/c_headers.h`, `src/sema/c_headers.cpp` |
| Modify | `src/sema/check_macros.cpp`, `src/sema/check_expr.cpp`, `src/sema/check_constant.cpp`, `src/sema/check_compose.cpp`, `src/sema/tests.cpp`, `src/backend/c_printer.cpp` |
| Create | `tests/diagnostics/c_name_passed_on/` |
| Modify | `docs/spec/2-modules.md`, `docs/rationale/macros-by-place.md`, `ARCHITECTURE.md`, `.agents/ssot/c-headers.md` |

---

## Expected Behaviour

One new program, `tests/diagnostics/c_name_passed_on/`, with `--warn-unused-imports` in `flags`. Each row is a small module that `main` imports. "–" is no warning.

| Using module | `m::name` | bare name |
|---|---|---|
| macro, `net` before `y` | `y::MAX` warns, `net::MAX` – | warns, naming `y` |
| macro, `y` before `net` | `net::MAX` warns, `y::MAX` – | warns, naming `net` |
| macro, private `config.h` in `z`, then `y` | `y::MAX` warns | warns |
| only `net` | – | – |
| `t`, whose private `config.h` has `#define LIM 9` before a `lib.h` with `#ifndef LIM`, and `y`, which passes on that `lib.h` alone | `y::LIM` warns with `LIM 9` in `config.h` and `LIM 1` in `lib.h`; `t::LIM` – | warns, naming `y` |
| type `W`, `net` before `y` | `y::W` warns with `long` and `int` | warns |
| own `a.h`, `e` passes on `b.h` | `e::LIM` warns | – |
| `k` with a private `b.h`, then `e` with a list and two own headers | `e::LIM` warns | warns |
| typedef from `y`, function-like macro from `m` | `m::T w` and `y::T(2)` warn; `y::T w` and `m::T(2)` – | `T w` and `T(2)` – |
| cycle `a`, `b` with `t` (row 8), once per import order | – | – |

No import of these modules is reported as unused, as each is used by name.

The existing expected outputs do not change. `c_name_replaced`, `c_name_two_imports`, `c_name_in_effect`, `unused_imports` and `test_index*.sh` cover the binding.

---

## Verification

1. **Before and after.** With the compiler of the branch below and the new one, over each program of `tests/run`, `tests/errors` and `tests/diagnostics`, and over a copy of `tests/std` (`--tests`): `cove emit`, `cove check --warn-unused-imports` and `cove check --index`. Compare C, stderr and index with `diff -r`.
   - After step 5: no difference.
   - At the end: only the new warnings of the new test. A new warning anywhere else is a finding. Either that program does read another record than its import, or `same_record` is wrong; stop and report which.
2. **Targeted checks:** `make test ONLY='diagnostics/c_name* diagnostics/c_header* diagnostics/unused* diagnostics/macro* errors/* run/c_* project/test_index* project/test_query project/test_vscode'`.
3. **Speed and memory:** `cove check --tests` on the copy of `tests/std`, with and without `--index`, warm, the median of 9 runs of each compiler with nothing else running. Neither time nor peak memory may be higher. If the index is slower, look first at how often phase 2 asks other modules.
4. `make lint` for the changed files.

---

## Documentation Impact

- **`docs/spec/2-modules.md`, 2.4 (line 137):** one C file holds one meaning of a name, so `m::name` warns where the module's C reads another record than `m` does. Give the rule for a bare name and one example. Take out nothing else.
- **`docs/rationale/macros-by-place.md`:** two sentences with row 1 as the example, and what the user can do: use the name in a module that imports only one of the two, or through a function of `y`.
- **`.agents/ssot/c-headers.md`:** remove the gaps at lines 56 (`y::MAX`), 57 (cycles) and 58 (an export list with two own headers). Add one: a module's **own** header that another module's private header configures gives no warning, as libclang reads each header only as the C file has it.

---

## Potential Challenges

- **A bound C name is now qualified.** A place that takes `segments[0]` as the C name would read `m`. The table in step 3 lists them; the comparison of step 5 finds the rest.
- **`NAN` and `INFINITY`** have definitions that differ only in spaces between some C files. If they give a warning in the comparison, make `same_definition` compare the tokens.
- **A type spelled the same but different**, such as two structs of one name, counts as the same record. Cove's messages could not show the difference either.
- **A binding pointer to a map that still grows.** `imported` and `module_bindings` are filled before anything is looked up through them. `unordered_map` keeps the address of an element when it grows.

---

## Critical Files

- [src/sema/lookup.cpp](../src/sema/lookup.cpp): `meaning`, `lookup_module_level`.
- [src/sema/symbols.h](../src/sema/symbols.h): `ImportBinding`, the precedent.
- [src/sema/resolve.cpp](../src/sema/resolve.cpp): `lookup_file_scope` to `reject_hidden_by_local`, and `resolve_impl_path` to `resolve_trait_function_of_type`.
- [src/sema/c_headers.cpp](../src/sema/c_headers.cpp): `c_meaning`, `gives`, `owns`.
- [src/sema/unused_imports.cpp](../src/sema/unused_imports.cpp), [src/sema/names.cpp](../src/sema/names.cpp).
- `plans/implemented/c-name-lookup.md`, `plans/shared-c-names.md`.

---

## Non-Goals

- **Two meanings of one C name in one module.** The C file holds one.[^options]
- **An own header that another module's private header configures.** The module sees the header it imports, and C reads it so. Telling needs each own header read without the other modules' headers, a second parse per module. It is recorded as a gap.
- **Bodies of structs that differ.** A tag counts as the same when both C files have it.
- **The other fields of `NamePath`** and the size of `Expr` beyond this. A later plan does that.
- **`exposing_module` and `offer_import`.** They propose an import for a name the module does not see. If the import then gives another record, the new warning says so.

---

## Notes

[^size]: Estimated by hand, no prototype was built. Part 1: `lookup` 60 added and 70 removed, `resolve.cpp` 45 and 60, `unused_imports.cpp` 25 and 45, `index.cpp` 8 and 15, `ast` 18 and 8, `symbols.h` 8 and 3, the rest 25 and 25: 189 added, 226 removed. Part 2: `c_headers` 60 added and 25 removed, `names.cpp` 25 and 3, `resolve.cpp` 5 and 2: 90 added, 30 removed. In all about 280 and 256; some lines of part 1 are changed again in part 2, so the limits are 290 added and 60 net. The Non-Goals of `c-name-lookup` hoped for 80 to 120 lines fewer. They did not count the three gaps, for which information that Cove does not have today must be compared and told.

[^redefined]: In rows 5 and 6 clang's `-Wmacro-redefined` warns when the program is built, at the headers and not at the use. `cove check` and the editor show nothing. In rows 1 to 4 and 7 clang is silent too.

[^options]: Two better answers were looked for. Printing the text of `y`'s macro in place of `y::MAX` gives the wrong value as soon as the text names another macro that differs (`#define MAX (BASE + 1)`), and cannot give back a type or a function. Reading the value in `y`'s own C file and printing a constant works only for constants, so `y::MAX` and `y::W` would follow different rules. Making it an error would reject programs that never notice, such as one where `z`'s `config.h` changes a macro in a way the user wants; the user decided on a warning for a replaced name (2026-12-25), and this is the same case.

---

## Implementation Notes

**Size.** `src/` adds 566 lines and removes 418, 148 net, past both limits (290 added, 60 net). Part 1 removes more than it adds, as step 5 asks. The excess over the plan is what decides whether two records read the same (`same_reading`, `expanded`, `difference`), which the plan took to be a comparison of the text. `c_tokens` was split out of `c_identifiers` for it. Trims taken: `lookup_exported` keeps its signature, no `Reference` struct, no list of the lines that give a name in `CFound`.

**Differences from the plan.**

- No `Reference` struct. `NameMeaning`, which `meaning` already returned, has the import and `reported` as well, so one type is the answer of every lookup. `bind_trait_path` replaces `lookup_trait_path`, and `NameMeaning::c_type` replaces `c_type_name`.
- `NamePath::from_c` says that C gives the name. `loc()` and `spelling()` read it and give the C name without its `m::`, so the messages, the generated C and the other readers of the spelling stay as they were. The plan's table edited each reader.
- Only `resolve_impl_path` sets `Qualifier::import`, for the trait of `T::Tr::f`. A name in a macro argument that only its text uses gets no binding; the comparison and a probe with `#x` find no difference in unused imports.
- `CName::tokens` holds a digest of a macro's tokens, written to the header cache, and `same_definition` compares that, as `NAN`, `INFINITY` and the like differ only in spaces between some C files.
- Two macros are compared by what clang makes of them (`difference`), not by their text, which the plan compared: `BUFFER` as `(4 * MAX)` has another value where `MAX` does. Two known constants decide by value and type. Else, if no name that the macro reaches (`names_through`) differs between the two C files, the two read the same, and nothing is asked; if one does, libclang expands the macro in each C file, a function-like one with marker arguments. Different expansions differ. In equal ones, a named declaration that differs counts where the macro's type probe refers to it (`CName::references`); without a probe, as for a function-like macro or a statement expression, the warning says that Cove cannot tell. `sees` and `passed_other` share the answer, kept per other module and pair of records in `Module::c_differing`. The warning shows both expansions, and names the declaration where the expansions are equal.
- `Context::program` leads to the C reader that answers. `ModuleNames::read_modules` clears its listed program's `c_reader`, which pointed to a reader already destroyed.
- `note_unseen_paste` and unused imports follow a macro's names by `names_through` and `close_names`, where each had a loop of its own.
- Declarations compare by `compatible`, not only by the spelled type, so `extern const int table[];` and `table[4]` are one record (audit round 1). The spelling still counts, as each C file has its own tags.
- `passed_other` takes the path, since the import is on it, and returns what C reads as well, for the message. An enumeration constant is shown as `STEP = 20`, as its type alone would not show the difference.
- The macro a name is replaced by is told where an import gives the record or the module sees it (`given || seen`), so the text of `c_name_replaced/config` stays.

**Output that changed.** Part 1 changes nothing: C, warnings, unused imports and index of all 572 programs of `tests/run`, `tests/errors` and `tests/diagnostics` are the same, as is the index of `tests/std`. Part 2 adds warnings, and removes one; four of the tests are not new, although the plan expected no change:

- `c_name_replaced/replaced.cove`: `ONE`, `1` in one header and `0x1` in the other, gets no warning any more, as the value is the same.
- `c_name_replaced/seen_macro.cove`: `limit` comes from two imports that read different records. The expected output has the new line.
- `run/c_name_in_effect`: `good::lim`, `W` and `w::W` are the case the warning is for.
- `project/test_c_visibility`: `X`, which a library module passes on and another module's private header configures; the script now expects the warning.

An impl head, a trait or an `m::x::f` head that names a C name of `m` now says that it is a C name, no struct or trait, where it said that the module has no such declaration.

**Time and memory** (`tests/std`, warm, median of 9, CPU): `check --tests` 0.542 s and 296.6 MB before, 0.535 s and 289.6 MB after; with `--index` 0.890 s and 351.4 MB before, 0.881 s and 340.5 MB after.

**Questions.** `tests/std` asks libclang nothing for this comparison.

**Audit.** Three rounds found that comparing a macro by its text misses what C reads through it, so the comparison was replaced by the expansions above. One more round on that model found three errors, fixed with rows in the test and not reviewed again: a constant that reaches `__LINE__` is the probe's own line and no value to compare; a macro that only one of the two C files has also decides what is read (`"build " STR(BUILD_TYPE)`), except where the other expansion still names it, as glibc's `TEMP_FAILURE_RETRY` does `errno` without `errno.h`, and so does not compile there; and expansions are compared by tokens, not by spaces.
