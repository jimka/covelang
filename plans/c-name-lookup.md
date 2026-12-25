---
depends-on: [check-repeated-work, silent-wrong-results, types-before-static-calls, c-questions-one-path, checker-context]
---

# C Name Lookup — Implementation Plan

## Overview

A module's C file is the text of its own `import c` headers and those of the modules it imports. Two questions come up for every C name: what does it mean in that C file, and does the module see it. Today five tables per module hold copies of C names to answer them, two more functions search the C file, and about 25 places combine these by hand. They disagree, and some programs compile without a message and do the wrong thing.

This plan gives the questions one answer:

- **`c_meaning(module, key)`** says what a C name or tag means in a module's C file, and whether the module sees it. It is computed when first asked and kept.
- **`meaning(module, m, name)`** says what `name` or `m::name` means in a module, Cove declarations included. The parser's oracle, the resolver, collection, the index, the fixes and the unused imports read it.

Four of the five tables go. The fifth, what a module passes on, becomes a set of names.

Cove also warns where another module's private macro replaces a C name that the module sees.

**Size budget (hard), `src/`:** at most **770** added lines, and at least **10** more lines removed than added. The warning for a macro the module does not see takes 90 of the added lines. All lines count: code, comments, blank lines and lines with only a brace. If a limit is passed, stop and report.[^size]

---

## Wrong Results Today

Each row was run with `build/release/cove` of `feature/c-questions-one-path` at 3d140657. The programs are in `## Expected Behaviour`.

| # | What goes wrong | The two readers that disagree |
|---|---|---|
| 1 | `T *p = &v;`, `sizeof(T)`, `alignof(T)` and `(T)e` are errors where a header has `typedef int T;` and `#define T(x) …` | parser and resolver |
| 2 | The same for `m::T` | parser and resolver |
| 3 | `impl Thing` is an error, `unknown struct 'Thing'`, and so is `Thing::make(3)`, for a typedef with a function-like macro of its name | impl heads and `T::f`, and the resolver |
| 4 | **The wrong method runs.** `limit` is an enumerator `5` in a header `main` sees. A module that `main` imports has a private header with `#define limit 9L`. The generated C reads `9L`, and Cove calls the method for `int`. | `c_visible` and the module's C file |
| 5 | **The wrong method runs**, as in 4, for a call `twice(2)` that such a macro takes | as 4 |
| 6 | **The wrong method runs**, with a warning from clang only. `w.h` declares `W` as `long` or `int` by a macro of another header. Cove takes the type from the C file of the module that exports `W`, not from the user's. | the exporting module's C file and the user's |
| 7 | The editor index sends a use of that `W` to the line that the user's C file skips | as 6 |
| 8 | `good::Num n = 1;` passes `cove check` and fails in clang, where a private header has `#define Num 5` | as 4 |
| 9 | `m::lim *q` is an error and `lim *p` is not, where a later header replaces the macro `lim` with a typedef | `m::name` and `name` |
| 10 | `T w = 4;` is an error or a warning depending on the order of two imports, where one brings the macro `T` and the other the typedef | the first entry of the C file that has the name, and the others |
| 11 | `int w = T;` says that nothing declares `T`, in the program of row 10 | as 10 |
| 12 | A misspelled `Thinng` gets no "did you mean 'Thing'", for the typedef of row 3 | suggestions and resolver |

---

## Architecture Decisions

### A name means what the module's own C file makes of it

`c_meaning` always answers from the C file of the module that uses the name. Visibility decides only whether the module may use it without a warning. It never decides what the name means.

The generated C includes that same C file, so this is the only answer that matches the program. The precedent is `macro_at` ([src/sema/c_headers.cpp:4884](../src/sema/c_headers.cpp#L4884)), which already works so for macros. This plan extends it to typedefs, functions, variables, constants and tags.

This changes a rule: "a visible C name is the record of the module that brings it". The rule is read through `c_visible`, `c_visible_hidden`, `c_exported` and `c_exported_hidden`. Those tables go, so no reader can ask the old way.

### A name keeps its macro and its declaration side by side

`CMeaning` holds what is found of each kind: macro, typedef, value and tag. `CMeaning::used(as_type, called)` picks one:

1. The macro, unless it is function-like and `(` does not follow.
2. Else the typedef where a type is wanted, or the value where a value is.

With `typedef int T;` and `#define T(x) ((x)+1)`:

| Written | `as_type`, `called` | Meaning |
|---|---|---|
| `T *p` | true, false | the typedef |
| `sizeof(T)` | true, false | the typedef |
| `T(2)` | false, true | the macro |
| `int k = T;` | false, false | none; the name is a type, an error |

The tables of hidden names existed only to keep the declaration beside its macro, so they are not needed.

### Each kind is searched on its own

`find_in_c_file` stops at the first header line that has the name in any kind. `c_meaning` finds the first line for each kind, in the same order: the module's own lines before others, names before hidden names, then the command line, then clang's own typedefs. Each kind keeps its own line, so a warning names the header that brings the declaration in question.

### Visibility is computed; only what a module passes on is stored

- `owns(module, key)`: the module's own header lines bring the key (today `c_own`).
- `Module::c_exposed`: the set of keys the module passes on (today `c_exported`). It holds views of strings that the C files and import lines own.
- `CMeaning::visible`: the module owns the key, or a module it imports exposes it, or it is a `-D` macro (today `c_visible`).

What a module passes on is still computed by repeating until nothing changes, as today, but on names alone.[^walk]

### Answers are kept per module

`Module::c_meanings` is a `mutable` map, as `ImplTable::answers` is ([src/sema/impls.h:180](../src/sema/impls.h#L180)). Two modules can share one C file and own different lines of it, so the answers belong to the module and not to `Context`.

`c_meaning` must not be called before `CReader::read` has filled every module's `c_exposed`. An answer kept earlier would have the wrong `visible`. Inside `read`, use `owns`.

### A macro from a header the user does not see

In rows 4 and 5 the name is bound to that macro, with a warning (user decision, 2026-12-25). The type, the value and hover are those of the program that runs. In row 8 the macro is of the wrong kind, a value where a type is wanted. That is an error, which names the macro and its file through `macro_collision_message`, in place of "is not a type".

The warning is given at a use of `name` or `m::name` when all of these hold:

- the module sees the name;
- C reads a macro there, so a function-like one only where C expands it;
- the module does not see that macro;
- the macro changes what the name means.

Nothing is said at the import, or of a name the module does not use.

`CMeaning::visible` is known per name, so it cannot tell whether the macro itself is seen. `replaced_name` can. It compares the macro with what the header lines that give the module this name hold. Those are the module's own lines, and the lines that other modules pass on to it. Both are in the C files already.[^seen]

| The macro C reads | Warning |
|---|---|
| `#define limit 9L`, private to `a`; the module sees `enum { limit = 5 };` | yes |
| `#define WIDE 7L`, private to `a`; the module sees `#define WIDE 1` | yes |
| `#define IPPROTO_TCP IPPROTO_TCP`: it expands to the name itself | no |
| `#define F_OK 0`, private to `a`; the module sees `#define F_OK 0` from another header | no: the same definition |
| `#define WIDE 0x1`, private to `a`; the module sees `#define WIDE 1` | no: the same type and value |
| a macro on a line of the module's own, or on one passed on to it | no: the module sees it |
| a macro from a `-D` flag, or a predefined one | no: every module has it |

The warning follows the "not visible here" warning: it is given at every use, in every module, library modules included, and does not depend on `warn_c_names`. It offers no edit in the editor.

```text
'limit' reads the macro in 'evil.h', which module 'a' brings, not the declaration in 'good.h'; '#undef limit' in a header this module imports itself, after its others, gives the declaration back (spec 2.4)
'WIDE' reads the macro in 'evil.h', which module 'a' brings, not the macro in 'good.h'; '#undef WIDE' and that '#define' again, in a header this module imports itself, after its others, give it back (spec 2.4)
```

The suggested header works because a module's own headers come last in its C file.[^undef] The message does not suggest a rename, as Cove cannot tell whether the header is the user's to edit.

---

## Public API

In `src/sema/c_headers.h`, in place of `CFileDeclaration`, `find_in_c_file`, `macro_at` and `CDeclarations::names_type`:

```cpp
/** One kind of what a module's C file has under a name (CMeaning). */
struct CFound {
    const CName *name = nullptr;        // null for none, and for a tag
    const CHeaderLine *line = nullptr;  // the header line that reaches it; null for the command line, clang's own
                                        // typedefs and a predefined macro
    bool hidden = false;                // that line brings the file but does not make it visible to the module
};

/** What a name, or a tag as `struct tm`, means in a module's C file (spec 2.4). */
struct CMeaning {
    CFound macro;             // the macro in effect after the headers, else a predefined one
    CFound type;              // a typedef
    CFound value;             // a function, variable or enumeration constant
    CFound tag;               // its line; the tag is tag_info
    TagInfo *tag_info = nullptr;
    bool in_file = false;     // the C file has it, or clang's own typedefs do; a predefined macro alone does not count
    bool visible = false;     // the module sees it

    const CName *used(bool as_type, bool called) const;
};

const CMeaning &c_meaning(const Module &module, const std::string &key);
const CName *replacing_macro(const Module &module, const Ident &name, bool called);  // loses `program`
TagInfo *c_tag_in(const Module &module, TagKind kind, const std::string &name);      // unchanged, reads c_meaning

/** Whether `module`'s own headers bring `key`; a `__` name only when its import lines list it (spec 2.4). */
bool owns(const Module &module, const std::string &key);

/**
 * Where C reads a macro under `key` that `module` does not see, the macro or declaration it sees instead (spec 2.4);
 * null where it sees that macro, or the macro changes nothing.
 */
const CName *replaced_name(const Module &module, const std::string &key);

/** The keys `module` sees, or with `own` those its own headers bring; one may come twice. */
std::vector<std::string_view> c_keys(const Module &module, bool own);

/** True for a key that is a tag, `struct tm`. */
bool is_tag_key(std::string_view key);
```

In `src/sema/lookup.h`. `exported_declarations` leaves the header and becomes local to `lookup.cpp`:

```cpp
/** What a name means in a module (spec 2.4, 2.5). */
struct NameMeaning {
    std::vector<Symbol *> cove;   // the Cove declaration; two or more make the name ambiguous
    const CMeaning *c = nullptr;  // set when `cove` is empty: for `name` always, for `m::name` when m passes it on

    Symbol *sym() const { return cove.size() == 1 ? cove[0] : nullptr; }
};

/** `name` in `module`, or `m::name` when `m` is not empty; nothing when the file binds no module `m`. */
NameMeaning meaning(const Module &module, std::string_view m, const std::string &name);

/** `m::name` in `module`, where `m` names `target`. The index asks it with `target` as `module` too. */
NameMeaning meaning_in(const Module &module, const Module &target, const std::string &name);
```

In `src/program.h`, `NameProblem` gains `UnseenMacro`: a warning, C reads a macro the module does not see in place of what it sees.

In `src/sema/index.h`, `c_declared` takes a `const CMeaning &` and returns the macro, else the typedef, else the value, with its index kind.

`TypeOracle::names_type` gains `bool called`: whether `(` follows the name.

---

## Internal Structure

**`c_meaning`** makes one pass over the header lines. It looks in the tags for a tag key, else in the other three maps. `own_import` is asked only when a map has the key.

```cpp
// The lower rank wins: own names, own hidden, others' names, others' hidden.
int rank = (own_import(module, line) != nullptr ? 0 : 2) + (hidden ? 1 : 0);
```

After the lines, the command line's entry and then clang's own fill the kinds still empty. `in_file` is then known. Last, a predefined macro fills an empty `macro`, read through the new `Context::predefined`, a pointer to `Program::predefined_macros`.

**`owns`:**

```cpp
if (is_reserved_c_name(key)) {
    return lists_c_name(module, key);  // an `import c` line of the module lists it; false for a tag
}
// else: some own line i of c_file_lines has c_context->names[i].has(key)
```

**`replaced_name`** reads `c_meaning(module, key).macro`, called the macro below. It returns null at once when any of these holds:

- there is no macro, or it has no header line;
- its line is the module's own and not `hidden`;
- the key starts with `__`;
- the macro is `shape_unknown`;
- its `definition` is one text twice with a space between, as `limit limit` or `twice(x) twice(x)`.

Else it visits the givers of the name. The first is the module. From each giver it goes on to the imports whose target has the key in `c_exposed`, each target once. Past the module itself, `Import::passes_on(key)` must hold too. A giver's lines are those with an `own_import(giver, line)`. For a giver other than the module, that import must have `passes_whole`, or `giver.c_listed` must have the key.

1. If a giver's line in the module's own C file has the key in `names[i].macros`, the module sees the macro: null.
2. A giver's line in the giver's C file gives what the module sees: the entry's macro, else its typedef, else its value. If that is a macro with the same `definition`, or anything with the same `type` and an equal `constant`, the macro changes nothing: null.
3. Else the result is the first one found in 2.

It is called only by `bind_c_name`, for a visible name that `used` binds to a macro, and by `names.cpp` for the names it reports. It is not kept.

**What a module exposes of its own** (`expose_own_names`, in place of `export_own_names`) is the sum of three parts:

1. The keys of each own line whose import has `passes_whole`, where `!is_reserved_c_name(key)` or a line lists the key.
2. The names listed on each `import c` line that has `passes_whole`.
3. Each export list entry with a null `import` that the module `owns`. It also goes into `c_listed`, as today.

**How the resolver places a C name.** `bind_c_name` and `check_bound` become one function, `bind_c_name(path, as_type, expanded)`. It asks `meaning` and returns when `c` is null: the name is ambiguous, or `m` does not pass it on, and `lookup_module_level` has reported it. In the table, `other` is the kind not asked for. `wrong` is true for a macro whose `names_type` differs from `as_type`, or when `used` gives nothing and `other` has something. The first row that applies decides:

| Condition | `c_decl` | Result |
|---|---|---|
| visible, `wrong` | what `used` gives | `WrongKind` |
| visible, `used` gives a macro, `replaced_name` is not null | that macro | `UnseenMacro` |
| visible, `used` gives a name | that name | bound |
| visible, a macro remains | null | `Unexpanded` |
| not visible, `in_file`, not a `__` name, `wrong` | null | `WrongKind` |
| the same, `used` gives a name | that name | `NotVisible` |
| the same, a macro remains | null | `Unexpanded` |
| not `in_file`, a Cove `[[export]]` name | null | `bind_export_name` |
| not `in_file`, not a predefined `__` macro | null | `Unknown` |
| anything else | null | `left_to_c` |

`c_hidden` is the declaration of the kind asked for, when `used` gives a macro. `note_unseen_paste`, `warn_unknown_definition` and the `warn_c_names` warning run only for a visible name, as today. `reject_hidden_by_local` runs only for `m::name`, as today. Every name placed goes into `written_names`, and one written `m::name` to `note_deferred_use`, as today.

---

## Ordered Implementation Steps

Line numbers are those of 3d140657. `checker-context` renames `_module` to `_at.module` in `src/sema/check*.cpp`; write the new calls with its names.

Before step 1, build the base and keep its compiler as `cove-old` for `## Verification`.

1. **`src/modules/imports.{h,cpp}`:** `Import::passes_on` takes a `std::string_view`.

2. **`src/sema/c_headers.h` and `c_headers.cpp`, the lookup.** Add `CFound`, `CMeaning`, `c_meaning`, `owns`, `replaced_name`, `c_keys`, `is_tag_key` and `Context::predefined`, which `read_exports` sets when it makes a context. Remove `CFileDeclaration`, `find_in_c_file`, `macro_at` and `CDeclarations::names_type`. `replacing_macro` and `c_tag_in` read `c_meaning`. `c_keys(module, true)` is the keys of the module's own lines without the unlisted `__` names, then the listed ones. `c_keys(module, false)` adds the `c_exposed` of each import's target and the command line's keys that are not `__` names.

3. **`src/program.h` and `c_headers.cpp`, the tables.**
   - Add `NameProblem::UnseenMacro`.
   - Remove `Module::c_own`, `c_visible`, `c_visible_hidden`, `c_exported` and `c_exported_hidden`.
   - Add `std::unordered_set<std::string_view> c_exposed` and `mutable std::unordered_map<std::string, CMeaning> c_meanings`.
   - `drop_unlisted` keeps only its error for a listed name that no entry and no predefined macro has. Rename it `check_listed`.
   - `export_own_names` becomes `expose_own_names`.
   - `merge_reexported` inserts the keys that `import.passes_on` accepts from the target's `c_exposed`. `add_listed` reads `c_exposed`.
   - Remove `merge`, `erase_names` and `drop_macros`. `copy_c_name` stays, for `give_alone_names`.
   - `CReader::read` ends after the loop that repeats until nothing grows.
   - `Program::c_identifiers` becomes a set of `std::string_view`, as the C files own the strings.
   - Check: `grep -rnE 'c_own|c_visible|c_exported|drop_macros|find_in_c_file|macro_at' src/sema/c_headers.*` finds nothing.

4. **`src/sema/lookup.{h,cpp}`:** add `NameMeaning`, `meaning` and `meaning_in`; make `exported_declarations` local. `lookup_exported` takes its candidates from `meaning_in`. `names_use` and `exports_use` read the meanings. `can_stand` takes a `const CMeaning &`: for `NameUse::Any` any kind will do; else it tries `used(true, …)` and `used(false, …)`, with `called` true only for `NameUse::Callee`, and keeps the test that a macro called is function-like and any other is not. `c_type_name` returns `used(true, false)` when that is a typedef or a macro naming a type.

5. **`src/parse/parser.h`, `parser.cpp`, `ast.h` and `src/sema/collect.{h,cpp}`, the oracle.** `path_names_type` passes `at("(", ahead + length)` as `called`. `PassOneAnswer` keeps it, and `parse_module_expressions` asks again with it. The four answers of `ModuleTypeOracle` read `meaning`:
   - `names_type`: some Cove candidate is a type, not `static` for `m::name`; else `used(true, called)` is a typedef or a macro naming a type.
   - `declares`: as today, with `c != nullptr` for `m::name`, and for `name` a meaning that is visible, in the C file or a macro. `__` names and `exported_c_symbol` stay.
   - `function_macro`: no Cove candidate, and a function-like `macro`.
   - `names_generic`: the candidates.

6. **`src/sema/collect.cpp`, the import and export lists.** `bind_selected_names`, `report_unexported_entry` and `check_exported_names` read `meaning_in` and `owns`. `add_wildcard_names` reads `meaning_in(...).cove`. `find_c_doc_entry` takes the C name and the tag found, in place of a `CDeclarations`: `check_c_doc_entry` passes those of `c_meaning` when the module `owns` the key, and `write_c_docs` those of the entry it is at, the macro first.

7. **`src/sema/resolve.cpp`.** Replace `bind_c_name` and `check_bound` by the one function of `## Internal Structure`, and their pairs of calls (lines 230, 405 and 1099) by one call. Remove `c_exports_naming`, `declaration_in` and `macro_here`.
   - `lookup_file_scope` stays, and returns null without an error for an `m::name` whose `meaning(...).c` is set.
   - `resolve_value_name` calls `note_hidden_by_module` when the path is still qualified after `bind_c_name`, which drops `m::` from every name it places.
   - The impl head at line 225 calls `bind_c_name` when `impl.head` is null and the path has one or two segments.
   - `check_c_tag` and `report_unknown_head` read `c_meaning(...).visible`.

8. **`src/sema/names.cpp`.** `exposing_module` reads `c_exposed`. `where_to_find` takes the line and `hidden` of the kind the finding asks for, else of any kind found, and `owns` for the owner. `file_name` reads the `CMeaning`: value, else typedef, else macro. In `report_finding`, `WrongKind` with a macro in `c_decl` and a declaration in `c_hidden` reports `macro_collision_message("'" + key + "'", *path.c_decl, false)`.
   - `UnseenMacro` gives the warning of `## Architecture Decisions`. The files are the last parts of `CName::file`, of the macro and of what `replaced_name` returns. The module is `macro.line->module`. Where the line is the module's own and `hidden`, "which 'h.h' includes but does not make visible" stands in place of "which module 'a' brings". The part after `;` is left out when `replaced_name` returns a declaration and the module's C file has none.
   - Where an own header does not compile alone (`unreadable_own_line`), the "Cove cannot tell whether" warning of `NotVisible` is given instead, with "the macro 'limit'" as its subject.
   - `report_names` skips an `UnseenMacro` finding whose path has `printing_settles`: a function-like macro's name in another macro's argument. `settle_expansion` reports it when `added` has `Called` and `replaced_name` is not null, so only where C expands it.

9. **`src/sema/unused_imports.cpp`.** `word` reads `meaning_in`. `exposed` reads `c_exposed`. `c_name_use` reads `c_meaning`: visible as today; else it marks the line of every kind found, so an import that brings only the typedef of a name counts too.

10. **`src/sema/index.cpp`.** The lambdas of `names`, `reached_names`, `private_c_names`, `shadowed_c_name`, `resolved`, `imports` and `exported_entry` read `meaning_in`, `owns` and `c_exposed`. `private_c_names` walks `c_keys(module, true)`. The tag lines walk the tag keys of `c_keys(module, false)`. `typedef_names` walks the `c_keys(module, true)` of every module and `c_keys(*_program.entry, false)`, and takes each name whose `used(true, false)` is a typedef. That is every visible typedef: each is some module's own or the command line's. `function_line` and `designates_line` read `c_meaning`.

11. **The other readers.** `src/sema/fixes.cpp` (lines 123, 238, 456, 735 and 894), `check_c_names.cpp` (106 to 127), `check_exact.cpp:247`, `check_expr.cpp` (157, 1940), `check_macros.cpp` (688, 689), `check_type.cpp` (660, 875), `src/backend/emit_c.cpp` (686 to 713) and `c_printer.cpp:534`. `suggest_spelling` offers the keys of `c_keys(module, false)` that are no tags. `va_param_type` reads `c_meaning(module, "__builtin_va_list").type`.
    - Check: `grep -rnE '\b(c_own|c_visible|c_exported|c_visible_hidden|c_exported_hidden|macro_at|find_in_c_file|CFileDeclaration|check_bound|c_exports_naming)\b' src` finds nothing.
    - Check: `grep -rn 'exported_declarations' src` finds only `lookup.cpp`.

12. **Tests**, as `## Expected Behaviour` gives them.

13. **Documents and decisions**, as `## Documentation Impact` gives them.

### Every reader, and what it reads afterwards

| File | Functions that combined the lookups by hand |
|---|---|
| `collect.cpp` | `bind_selected_names`, `add_wildcard_names`, `report_unexported_entry`, `check_exported_names`, `check_c_doc_entry`, `names_type`, `declares`, `function_macro`, `names_generic` |
| `lookup.cpp` | `names_use`, `exports_use`, `lookup_exported`, `c_type_name`, `can_stand` |
| `resolve.cpp` | `c_exports_naming`, `lookup_file_scope`, `bind_c_name`, `check_bound`, `macro_here`, `check_c_tag`, `report_unknown_head`, the impl head |
| `index.cpp` | `declares` and `submodule_brings` in `names`, `reached_names`, `private_c_names`, `shadowed_c_name`, `resolved`, `imports`, `exported_entry`, the tag lines, `typedef_names`, `function_line`, `designates_line` |
| `unused_imports.cpp` | `word`, `c_name_use`, `exposed`, `expansion` |
| `names.cpp` | `exposing_module`, `where_to_find`, `file_name`, `settle_expansion` |
| `fixes.cpp` | `note_imported_declaration`, `c_name`, `parameters`, `suggest_spelling`, `offer_declared_name` |
| `check*.cpp` | `check_c_name`, `untold_constant_type`, `check_expr`, `call_type`, `check_written_member`, `lookup_unpromoted`, `va_param_type` |
| `src/backend/` | `module_macros`, `undefined_macros`, `leaf_text` |

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/modules/imports.h`, `src/modules/imports.cpp`, `src/program.h` |
| Modify | `src/parse/ast.h`, `src/parse/parser.h`, `src/parse/parser.cpp`, `src/parse/parser_internal.h` |
| Modify | `src/sema/c_headers.h`, `src/sema/c_headers.cpp`, `src/sema/lookup.h`, `src/sema/lookup.cpp` |
| Modify | `src/sema/collect.h`, `src/sema/collect.cpp`, `src/sema/resolve.cpp`, `src/sema/names.cpp` |
| Modify | `src/sema/unused_imports.cpp`, `src/sema/index.h`, `src/sema/index.cpp`, `src/sema/fixes.cpp` |
| Modify | `src/sema/check_c_names.cpp`, `check_exact.cpp`, `check_expr.cpp`, `check_macros.cpp`, `check_type.cpp` |
| Modify | `src/backend/emit_c.cpp`, `src/backend/c_printer.cpp` |
| Create | `tests/run/c_name_kinds/`, `tests/run/c_name_in_effect/`, `tests/diagnostics/c_name_in_effect/`, `tests/diagnostics/c_name_two_imports/` |
| Modify | `tests/project/test_index.sh` |
| Modify | `ARCHITECTURE.md`, `docs/spec/2-modules.md`, `docs/rationale/macros-by-place.md` |
| Modify | `.agents/ssot/c-headers.md`, `checked-names.md`, `c-name-docs.md`, `editor-completion.md` |
| Modify if stale | `docs/api/`, by `make api-docs` |

---

## Expected Behaviour

All cases are testable by the suite. Write them before the code.

### `tests/run/c_name_kinds`: one name, a typedef and a function-like macro

`h.h`: `typedef int T;`, `#define T(x) ((x)+1)`, `struct P { int v; };`, `typedef struct P Thing;`, `#define Thing(x) ((struct P){ (x) })`. A module `m` has `import c "h.h"; export c "h.h";`. The test prints a value per row. Use each row with `T` in a file that imports the header, and with `m::T` in one that imports `m`.

| Written | `T` | `m::T` |
|---|---|---|
| `T a = 3;` | 3 | 3 |
| `T *p = &a;` then `*p` | 3 | 3 |
| `(int)sizeof(T)`, `(int)alignof(T)` | 4, 4 | 4, 4 |
| `(T)2.5` | 2 | 2 |
| `Box<T> b = { .v = 2 };` then `b.v` | 2 | 2 |
| `T(1)` | 2 | 2 |
| `impl Thing { … static Thing make(int v) … }`, `Thing::make(3).get()` | 3 | 3 |

### `tests/run/c_name_in_effect`: the user's C file decides

`Show` is a trait implemented for `int` and `long`, whose `show` prints the type. `a` imports the first header of each row and passes nothing on. `good` imports the second and passes it on.

| Private header of `a` | Header `good` passes on | `main` writes | Prints today | Must print |
|---|---|---|---|---|
| `#define limit 9L` | `enum { limit = 5 };` | `limit.show();` and `good::limit.show();` | int, int | long, long |
| the same | the same | `int arr[good::limit] = {};` then `sizeof(arr)` | 36 | 36 |
| `#define Num long` | `typedef int Num;` | `good::Num n = 1; n.show();` | int | long |
| `#define twice(x) ((x) * 3L)` | `static inline int twice(int x) { return x * 2; }` | `twice(2).show();` and `good::twice(2).show();` | int, int | long, long |
| `#define WIDE` | `#ifdef WIDE`, `typedef long W;`, `#else`, `typedef int W;`, `#endif` | `W w = 1; w.show();` | int | long |

The uses of `limit`, `Num` and `twice` now also give the `UnseenMacro` warning. The test needs no change for it, as `tests/run` compares only what the program prints.

For all rows but the last, `main` imports `good` before `a`, or the macro would replace the name inside `good`'s header. The last row uses two modules of its own, `wide` and `w`, and `main` imports `wide` first, so that `WIDE` is defined when `w.h` is read.

Also here: `good` passes on `#define lim 5`, and `main`'s own header has `#undef lim` and `typedef int lim;`. Both `lim *p = &a;` and `m::lim *q = &a;` compile.

### `tests/diagnostics/c_name_in_effect`

Each row is a module of its own, which `main` imports, as each needs its own C file.

| Program | Expected |
|---|---|
| `a` has a private `#define Num 5`, `good` passes on `typedef int Num;`, and the module, which imports `good` first, writes `good::Num n = 1;` | error: `'Num': 'evil.h' defines it as a macro, which replaces it in the generated C (spec 2.4)` |
| `a` has a private `sub1.h` with `#define S(x) …`, `b` a private `sub2.h` with `typedef int S;`, and the module writes `S w = 4;`, with `import a;` before `import b;` | the warning that `'S'` is not visible here, which names module `'b'` and `"sub2.h"` |
| the same, with `import b;` first | the same warning |
| the same, `int w = S;` | error: `'S' is a type, not a value` |
| `Thinng t;` for the `Thing` above | not a declared type, with `did you mean 'Thing'?` |
| `N`, passed on as a macro that the module's own header undefines | `'N' is not declared`, as today |

The rows below are for the `UnseenMacro` warning. `good` passes on `enum { limit = 5 };`, `static inline int twice(int x) …`, `typedef int Num;`, `#define WIDE 1`, `#define SAME 4`, `#define ONE 1` and `enum { SELF = 3 };`. `a` has a private `evil.h` that defines each again as a macro, after an `#undef` where it was one. `Num` is in a pair of modules of its own, as this `evil.h` has it as `long`. Each module imports `good` first.

| The module writes | Definition in `evil.h` | Expected |
|---|---|---|
| `limit`, then `good::limit` | `#define limit 9L` | the warning at both uses, "not the declaration in 'good.h'" |
| `twice(2)` | `#define twice(x) (3L * (x))` | the warning |
| `int (*f)(int) = twice;` | the same | none: C does not expand it |
| `ID(twice)(2)`, with `#define ID(x) x` in an own header | the same | the warning, once |
| `Num n = 1;` | `#define Num long` | the warning |
| `WIDE` | `#define WIDE 7L` | the warning, "not the macro in 'good.h'" |
| `SAME` | `#define SAME 4` | none |
| `ONE` | `#define ONE 0x1` | none |
| `SELF` | `#define SELF SELF` | none |
| `limit`, with `#undef limit` in an own header | `#define limit 9L` | none |
| `limit`, with `#define limit 9L` in an own header after an `#undef` | the same | none |
| `limit`, and a module `b` it imports passes on `evil.h` | the same | none |
| nothing of these names | all | none |

### Unused imports and the index

- `tests/diagnostics/c_name_two_imports`, with `--warn-unused-imports` in `flags`, is a program without errors, as imports are judged only then: `a` passes on the macro `T`, `b` has the typedef `T` in a private header, and `main` uses both. No import is reported.
- In `tests/project/test_index.sh`: the `use` line of `W` in the `WIDE` program goes to the line of `typedef long W;`.

---

## Verification

**Size**, against the commit the branch starts from:

```sh
git diff --numstat <base>...feature/c-name-lookup -- src |
    awk '{ a += $1; d += $2 } END { print "added", a, "net", a - d }'
```

Added is at most 770, net at most -10.

**Same output.** For each `tests/run/*/main.cove` and `tests/diagnostics/*/main.cove`, with the test's `flags` file, in the test's directory, with `cove-old` and the new `cove`, each with its own `XDG_CACHE_HOME`:

- `emit -d <out>`, then `diff -r` of the two directories and `diff` of the two stderr texts;
- `check --index`, then `diff`.

Do the same for a copy of `tests/std` with `cove check --tests --index`. Only these differences are intended:

1. The results of the twelve rows above, with the new text of a `WrongKind` finding whose macro hides a declaration. No existing test is expected to show them.
2. In the index, the place of a C name that several headers declare, such as `off_t`, `pid_t`, `mode_t` or `lockf`. It is now the declaration that the using module's C file reads. A line may differ only in such a place, in the `span`, `cdecl`, `type`, `number` and `doc` lines of that place, or in an `export` line that appears or goes because it now differs from, or equals, the passed module's. In std's index, 66 names have more than one place.

Check each differing index line against rule 2 with a small script: both places must declare the same name. Any other difference is a defect until it is explained. **The generated C has no intended difference.**

**No new warning in std or the existing tests.** The stderr comparisons above cover `tests/run` and `tests/diagnostics`. For std, compare the stderr of the `cove check --tests --index` runs on the copy of `tests/std`. `grep "reads the macro in"` on the new stderr finds nothing in any of them. If one appears, either the program does read another module's macro, or the condition is wrong. Look at the generated C to decide, and report the first or fix the second. Never exempt a name, a header or a module.

**Time and memory.** On a copy of `tests/std`, with nothing else running, take the median of 7 warm runs of each compiler, with `/usr/bin/time -f '%U %S %M'`. The base measured 0.98 s and 580 MB for `cove check --tests`, and 1.40 s and 627 MB with `--index`. Neither the time nor the peak memory of either command may be higher. About 6 % less time and 40 MB less memory are expected.[^cost]

**Targeted checks:**

```sh
make test ONLY='run/* diagnostics/* errors/* api/* project/test_index* project/test_c_* project/test_module_c_files project/test_reexports project/test_unseen_c project/test_mocks project/test_check project/test_query project/test_extract project/test_fmt project/test_api_docs project/test_vscode'
```

`make lint` for the changed sources.

---

## Documentation Impact

- **`docs/spec/2-modules.md`, 2.4:** the rule list for an unqualified name says that a visible C name "names it". Add that a name, also as `m::name`, means what the using module's C file makes of it after its headers. A macro left defined under the name replaces it, whichever header brings it, and a function-like one only where `(` follows. Give the `T` example and the `limit` example in one sentence each. Then add: "A use of a visible C name that reads a macro the module does not see, in place of what it sees, gets a warning, unless the macro has the same definition, or the same type and value, or expands to the name itself."
- **`docs/rationale/macros-by-place.md`:** the paragraph "Why" names `macro_at`; it is `c_meaning` now. Add to it that another module's private macro can so replace a name the module sees, that Cove takes the macro's meaning because the C does, and that it warns because the source does not show it. Add the `limit` example with its warning, and to "Not chosen": hiding the macro from the importing module's C, which its own headers may need.
- **`ARCHITECTURE.md`, items 2, 3, 6 and 7:** replace the descriptions of the tables, `macro_at`, `find_in_c_file`, `bind_c_name` with `check_bound`, `drop_macros` and `exported_declarations` by `c_meaning`, `owns`, `c_exposed` and `meaning`. `grep -oE 'c_own|c_visible|c_exported|macro_at|find_in_c_file|check_bound|drop_macros|drop_unlisted|names_type|export_own_names' ARCHITECTURE.md` lists what to visit.
- **`.agents/ssot/c-headers.md`, Plan choices:** correct "Private headers", "Macro collisions", "Shared sub-headers" and "Clang's own typedefs", which name the removed tables and functions. Add the plan choice that a C name means what the user's C file makes of it, with rows 4 to 6 as the reason.
- **`.agents/ssot/c-headers.md`, Decisions:** add "Another module's private macro (user decision, 2026-12-25): Cove warns when another module's private macro replaces a C name the module sees. The name still takes the macro's type and value, and a macro of the wrong kind is an error." The conditions and the text are plan choices, and go under Plan choices.
- **`.agents/ssot/checked-names.md`:** correct the entry on a callee's name in parentheses, which names `check_bound`. **`c-name-docs.md`:** `Module::c_own` is `owns`.
- **Known gaps:** no recorded gap is closed, as none of the twelve rows was recorded. Add three:
    - `c-headers.md`: a macro's record is kept only for the header whose definition is in effect. Where a module's own header, imported earlier by another module too, defines `SAME` and a private header of `a` defines it again, the module gets "'SAME' is not visible here", even when both definitions are the same.
    - `c-headers.md`: visibility is by spelling. Where a module sees only the macro `T` and its C file has a typedef `T` from another module's private header, `T w;` binds the typedef without the "not visible here" warning.
    - `editor-completion.md`: a C name that is both a typedef and a macro is listed once, as the macro.

The tour, `docs/from-c.md` and the README do not change, as no feature does.

---

## Potential Challenges

- **An index full of place changes hides a real defect.** Compare the generated C first, where nothing may change. Then filter the index with the script.
- **`std::string_view` keys must outlive the module.** They point into `Program::c_contexts`, a `std::map` whose contexts do not change after `HeaderReader::parse`, and into `Import::names`. Never insert a view of a local string.
- **A reference from `c_meaning` stays valid** when more names are asked, as `std::unordered_map` keeps its nodes in place.
- **A name asked before `CReader::read` ends** would keep a wrong `visible`. `decide_lines` and every question run after it. Check with `grep -n 'c_meaning\|c_tag_in\|replacing_macro' src/sema/c_headers.cpp` that nothing `read` calls reaches them.
- **A `T` that prints before `(`.** With a function-like macro `T`, the C text `T (*f)(int)` would expand it. Cove prints the types of a generic's copy by their meaning, `int (*f)(int)`, so `Box<T>` with a member `V (*f)(V)` compiles; put that member in the `Box` of `c_name_kinds`.

---

## Critical Files

- [src/sema/c_headers.cpp:4851](../src/sema/c_headers.cpp#L4851) — `find_in_c_file` and `macro_at`, the precedent; the tables are built from line 2969, 3190 and 5469
- [src/sema/c_headers.h:131](../src/sema/c_headers.h#L131) — `CDeclarations`, `Context` and `CFileDeclaration`
- [src/sema/lookup.cpp:448](../src/sema/lookup.cpp#L448) — `exported_declarations`; `can_stand` from 595; `c_type_name` at 729
- [src/sema/resolve.cpp:676](../src/sema/resolve.cpp#L676) — `lookup_file_scope`, `bind_c_name` and `check_bound`, to 984
- [src/sema/collect.cpp:864](../src/sema/collect.cpp#L864) — `ModuleTypeOracle`
- [src/sema/index.cpp:263](../src/sema/index.cpp#L263) — the readers of the index
- [src/sema/impls.h:180](../src/sema/impls.h#L180) — the precedent for answers kept in a `mutable` map
- `.agents/ssot/c-headers.md`, `docs/spec/2-modules.md` 2.4 and 2.5, `tests/CLAUDE.md`

---

## Non-Goals

- **Keeping `m::` and its import on the path** (`NamePath::c_module`, and what unused imports and the index look up again). It is a plan of its own, after this one.
- **`lookup_module_level` returning null both for "not found" and for "ambiguous, reported".** Its callers go on asking `ambiguous_imports`.
- **A warning where a private macro changes a header's text**, as `WIDE` decides the type of `W` in row 6. C reads a declaration there, not a macro in the name's place.
- **Keeping the macro definitions that a later header replaced.** See the first gap above.
- **Visibility per kind.** See the gap above.
- **`close_names`**, which walks every entry of a C file. It asks for every definition, not for a name's meaning.
- **Fewer copies inside a C file**, where a name is kept once per header line that reaches it.

---

## Notes

[^size]: Estimated by file, added and removed: `c_headers.cpp` 267 and 268, `c_headers.h` 69 and 35, `program.h` 19 and 26, `lookup` 80 and 75, `resolve.cpp` 99 and 150, `collect` 55 and 75, `index` 60 and 70, `names.cpp` 48 and 25, `unused_imports.cpp` 12 and 15, `fixes.cpp` 8 and 8, `check*.cpp` 20 and 25, the parser 10 and 6, the backend 6 and 6: 753 added, 784 removed. The warning is 90 of the added lines: 48 in `c_headers.cpp`, 7 in `c_headers.h`, 1 in `program.h`, 4 in `resolve.cpp` and 30 in `names.cpp`. No prototype was built. The report's estimate for this change, 80 added and 250 removed, left out the lines that change in place.

[^seen]: Recording in `c_exposed` which definition each key was passed on with would bring back a table of records per module, which this plan removes. The comparison needs both C files. The module's own shows a passed line that holds this very macro, also where a conditional gives it another value than in the giver's C file. The giver's shows a definition that the private macro has since replaced, which the module's C file no longer has.

[^undef]: Run on the base with `limit`, `twice` and `WIDE` replaced by a private header, and an own header with the three `#undef` lines and `#define WIDE 1`: the program printed the values of `good.h`, where it had printed those of `evil.h`. `#undef Num` gave back the typedef in the same way.

[^walk]: Three representations were compared. The report proposes tables of pointers into the C files. They keep one entry per module and name, and still need the tables of hidden names or a macro-first rule in each. Storing nothing and walking the imports at each question, as `exported_declarations` does, needs the least code, but the index lists every name each module passes on, and a walk for each was judged too slow. A set of the exposed names alone gives the index its list, and needs no copy of any declaration.

[^cost]: From a sampling profiler loaded into the base's release binary, over 12 warm runs of `cove check --tests`: `merge` takes 5.6 % of the time, `macro_at` 3.9 % and `find_in_c_file` 1.2 %. From a count of allocations by size, about 486,000 records of a C name are alive at the end, 191 MB. The report counts 365,000 entries in the C files themselves, so about 120,000, or 47 MB, are the modules' copies, which go. `c_meaning` replaces the two searches by one that looks in three maps instead of one, but once per module and name.
