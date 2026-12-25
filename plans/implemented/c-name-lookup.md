---
depends-on: [check-repeated-work, silent-wrong-results, types-before-static-calls, c-questions-one-path, checker-context]
---

# C Name Lookup — Implementation Plan

## Overview

A module's C file is the text of its own `import c` headers and those of the modules it imports. Two questions come up for every C name: what does it mean in that C file, and does the module see it. Today five tables per module hold copies of C names to answer them, two more functions search the C file, and about 25 places combine these by hand. They disagree, and some programs compile without a message and do the wrong thing.

They also disagree because the record of a C file is incomplete. It keeps a macro only for the header whose definition is in effect. That another header defined the name too is lost.

This plan completes the record and gives the questions one answer:

- **The record of a C file** says for each header line which names it declares and defines, also a definition that C no longer reads. It is gathered once, where libclang reads the C file.
- **`c_meaning(module, key)`** reads that record. It says what a C name or tag means in a module's C file, and whether the module sees it. It is computed when first asked and kept.
- **`meaning(module, m, name)`** says what `name` or `m::name` means in a module, Cove declarations included. The parser's oracle, the resolver, collection, the index, the fixes and the unused imports read it.

Four of the five tables go. The fifth, what a module passes on, becomes a map from each name to the headers it comes through.

Cove also warns where another module's private header replaces a C name that the module sees.

**Size budget (hard), `src/`:** at most **850** added lines, and at most **40** more lines added than removed. All lines count: code, comments, blank lines and lines with only a brace. If a limit is passed, stop and report.[^size]

---

## Wrong Results Today

Each row was run with `build/release/cove` of `feature/c-questions-one-path` at 3d140657, and rows 13 to 18 with that of `feature/checker-context` at eec344e0. The programs are in `## Expected Behaviour`.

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
| 13 | The module's own header has `#define SAME 4`, and so has a private header of another module, read later. The module gets "'SAME' is not visible here". | the record, which files `SAME` under the later header only |
| 14 | The same with `#define DIFF 4` and a later private `#define DIFF 5`: the message says that `DIFF` is not visible, and not that the module's own header defines it | as 13 |
| 15 | **The wrong method runs.** The header the module sees declares `limit` under `#ifndef limit`, and a private header read earlier has `#define limit 9L`. Cove calls the method for `int`, without a message. | as 4. The record also files the private macro under the seen header, so no reader could warn |
| 16 | The module's own `lib.h` has `#define CAP 8` under `#ifndef CAP`, and a private header read earlier has `#define CAP 64`. `CAP` is 64, without a message. | as 15 |
| 17 | The module's own header has `#define limit 5`, and a private one `#undef limit` and `enum { limit = 9 };`: "not visible", as in 14 | as 13 |
| 18 | `S w = 4;` is an error where the module sees only `#define S(x) …` and a private header has `typedef int S;`. C compiles it. | `c_visible` and the module's C file |

---

## Architecture Decisions

### The record says what each header line gives

`Context` keeps one entry, a `CDeclarations`, per header line. Declarations are complete in it: each is in the entry of every line that reaches its file. Macros are not. The entry of a line shall hold each macro that its files define, whether or not C still reads that definition:

| What the line's files do with the name | What the line's entry holds |
|---|---|
| define it, and C reads that definition | `macros`, as today |
| define it with the same tokens as the definition C reads | `macros` too, with this header's place and doc comment, and the type and value of the one C reads |
| define it, and C reads something else under the name | `replaced`: this definition, untyped |
| define or declare it when read alone, but skip that here, as under `#ifndef limit` | the same three cases, by what the header has alone |
| define it, and C reads nothing under the name | nothing, as today |

Two definitions are the same when their tokens are: glibc's `(__builtin_inff ())` and clang's `(__builtin_inff())` both define `INFINITY`. A name that starts with `__` is kept as today, for the line that first brought its file.

All of this is known where the C file is read. `read_macros` has every definition of the parse in order, the replaced and undefined ones too, and drops them today.[^libclang] No parse is added. The cache sections store the new map like the other three. Their key holds cove's build ID, so there is no version to change.

"What does the name mean", "does the module see it" and "what would it be without the private header" are then reads of the entries of one C file, the module's own.

### A name means what the module's own C file makes of it

`c_meaning` always answers from the C file of the module that uses the name. Visibility decides only whether the module may use it without a warning. It never decides what the name means.

The generated C includes that same C file, so this is the only answer that matches the program. The precedent is `macro_at` ([src/sema/c_headers.cpp:4884](../src/sema/c_headers.cpp#L4884)), which already works so for macros. This plan extends it to typedefs, functions, variables, constants and tags.

This changes a rule: "a visible C name is the record of the module that brings it". Today the rule is read through `c_visible`, `c_visible_hidden`, `c_exported` and `c_exported_hidden`. Those tables go, so no reader can ask the old way.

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

`find_in_c_file` stops at the first header line that has the name in any kind. `c_meaning` finds the first line for each kind, in this order: the lines that give the module the name, its own first, then its own that hide the name, then the others, then the command line, then clang's own typedefs. Each kind keeps its own line, so a warning names the header that brings the declaration in question.

### Visibility belongs to the record found, not to the name

A module may see one thing under a name while C reads another. So each `CFound` says whether the module sees that record (`seen`).

A header line gives a name to a module in two ways:

- **The line is the module's own** (`own_import`), and makes the name visible: the name is in `names[i]`.
- **A module it imports passes the name on through that header.** Then `hidden[i]` counts as well as `names[i]`. A strict module can so see a name that a library module's header hides from strict readers.

`Module::c_exposed` maps each key that a module passes on to the headers it comes through. It is what `c_exported` is today, without the copies of the declarations. What a module passes on is still computed by repeating until nothing changes.[^walk]

- `gives(import, line, key)`: the import's module passes the key on through that line's header. For a `__` name, which is filed under another line, the key alone decides.
- `owns(module, key)`: the module's own header lines bring the key (today `c_own`).
- `CMeaning::visible`: the module owns the key, or a module it imports exposes it, or it is a `-D` macro (today `c_visible`).

### Answers are kept per module

`Module::c_meanings` is a `mutable` map, as `ImplTable::answers` is ([src/sema/impls.h:180](../src/sema/impls.h#L180)). Two modules can share one C file and own different lines of it, so the answers belong to the module and not to `Context`.

`c_meaning` must not be called before `CReader::read` has filled every module's `c_exposed`. An answer kept earlier would have the wrong `visible`. Inside `read`, use `owns`.

### A private header that replaces a name

In rows 4 and 5 the name is bound to that macro, with a warning (user decision, 2026-12-25). The type, the value and hover are those of the program that runs. In row 8 the macro is of the wrong kind, a value where a type is wanted. That is an error, which names the macro and its file through `macro_collision_message`, in place of "is not a type".

The warning is given at a use of `name` or `m::name` when all of these hold:

- C reads a record that the module does not see. A function-like macro counts only where C expands it;
- the module sees another record that would stand there: `CMeaning::replaced_name`.

If the module sees nothing that would stand there, the use gets the "not visible here" warning. Row 18 is that case. Nothing is said at the import, or of a name the module does not use.

| C reads | The module sees | Warning |
|---|---|---|
| private `#define limit 9L` | `enum { limit = 5 };` | yes |
| private `#define WIDE 7L` | `#define WIDE 1` | yes |
| private `#define WIDE 0x1` | `#define WIDE 1` | yes: other tokens |
| private `enum { limit = 9 };`, after an `#undef` | `#define limit 5` | yes |
| private `#define limit 9L` | `limit` under `#ifndef limit` | yes |
| private `#define SELF SELF` | `enum { SELF = 3 };` | no: it expands to the name itself |
| private `#define F_OK 0` | `#define F_OK 0` in another header | no: the same definition, so both lines hold it |
| a macro on a line that gives the module the name | the same | no |
| a macro from a `-D` flag, or a predefined one | the same | no: every module has it |

The warning follows the "not visible here" warning: it is given at every use, in every module, library modules included, and does not depend on `warn_c_names`. It offers no edit in the editor.

```text
'limit' reads the macro in 'evil.h', which module 'a' brings, not the declaration in 'good.h'; '#undef limit' in a header this module imports itself, after its others, gives the declaration back (spec 2.4)
'WIDE' reads the macro in 'evil.h', which module 'a' brings, not the macro in 'good.h'; '#undef WIDE' and that '#define' again, in a header this module imports itself, after its others, give it back (spec 2.4)
'limit' reads the declaration in 'evil.h', which module 'a' brings, not the macro in 'good.h'; that '#define' again, in a header this module imports itself, after its others, gives it back (spec 2.4)
'limit' reads the macro in 'evil.h', which module 'a' brings, not the declaration in 'good.h' (spec 2.4)
```

The last one is for a declaration that the C file skips, as in row 15, which no `#undef` gives back. The suggested header works because a module's own headers come last in its C file.[^undef] The message does not suggest a rename, as Cove cannot tell whether the header is the user's to edit.

---

## Public API

In `src/sema/c_headers.h`, in place of `CFileDeclaration`, `find_in_c_file`, `macro_at` and `CDeclarations::names_type`:

```cpp
struct CDeclarations {
    // typedefs, values, macros and tags as today, then:

    /**
     * What these headers define, or read alone declare, under a name for which the C file reads something else: the
     * last such macro, untyped, or the kind and place of a declaration a conditional skips there (spec 2.4).
     */
    std::unordered_map<std::string, CName> replaced;

    bool has(const std::string &name) const;  // counts `replaced` too: the headers bring the name
};

/** One kind of what a module's C file has under a name (CMeaning). */
struct CFound {
    const CName *name = nullptr;        // null for none, and for a tag
    const CHeaderLine *line = nullptr;  // the header line that reaches it; null for the command line, clang's own
                                        // typedefs and a predefined macro
    bool hidden = false;                // that line brings the file but does not make it visible to the module
    bool seen = false;                  // a line that gives the module the name holds it, or every module has it
};

/** What a name, or a tag as `struct tm`, means in a module's C file (spec 2.4). */
struct CMeaning {
    CFound macro;             // the macro in effect after the headers, else a predefined one
    CFound type;              // a typedef
    CFound value;             // a function, variable or enumeration constant
    CFound tag;               // its line; the tag is tag_info
    TagInfo *tag_info = nullptr;
    bool in_file = false;     // the C file has it, or clang's own typedefs do; a predefined macro alone does not count
    const CName *replaced = nullptr;  // CDeclarations::replaced of the last line that gives the module the name
    bool visible = false;     // the module sees something under the key

    /** What C reads at a use, as a type if `as_type`, before a `(` if `called`; its `name` is null for nothing. */
    const CFound &reads(bool as_type, bool called) const;

    /** reads(...).name */
    const CName *used(bool as_type, bool called) const;

    /** What the module sees there instead, where C reads a record it does not see; null for none. */
    const CName *replaced_name(bool as_type, bool called) const;
};

const CMeaning &c_meaning(const Module &module, const std::string &key);
const CName *replacing_macro(const Module &module, const Ident &name, bool called);  // loses `program`
TagInfo *c_tag_in(const Module &module, TagKind kind, const std::string &name);      // unchanged, reads c_meaning

/** Whether `module`'s own headers bring `key`; a `__` name only when its import lines list it (spec 2.4). */
bool owns(const Module &module, const std::string &key);

/** Whether `import`'s module passes `key` on through the header of `line`. */
bool gives(const Import &import, const CHeaderLine &line, const std::string &key);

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

In `src/program.h`, `Module::c_exposed` is a `std::unordered_map<std::string_view, std::vector<std::string_view>>`, from each key to the headers it is passed on through, and `NameProblem` gains `Replaced`: a warning, C reads a record the module does not see in place of one it sees.

In `src/sema/index.h`, `c_declared` takes a `const CMeaning &` and returns the macro, else the typedef, else the value, with its index kind.

`TypeOracle::names_type` gains `bool called`: whether `(` follows the name.

---

## Internal Structure

**Filling the record.** `place_macros` walks all of `definitions`, not one per name. For each name it knows the definition in effect, or that there is none:

1. A definition with the tokens of the one in effect goes into `macros` of each entry of its file (`entries_of`). So does every definition of a `shape_unknown` macro, as Cove cannot tell which one C reads. The record has this definition's place, and the probes and the `definition` text of the one in effect. The one in effect is written last, so an entry that reaches both keeps the record it has today.
2. Any other definition goes into `replaced` of the entries of its file whose `macros` lack the name. A later one overwrites an earlier one.
3. If no definition is in effect, 2 applies only when some entry has a typedef or value of the name.
4. A `__` name is recorded only by its definition in effect.

The tokens to compare are `MacroShape::tokens`: the spellings with one space between, after a mark for a function-like macro. They are not stored in the cache.

`AloneRead` holds what a header has alone as a `CDeclarations` of kinds, places and `definition` texts, the tokens of its macros, and the set of keys that a private file declares. `give_alone_names` then gives a line that lacks the key:

- a macro with the tokens of the one C reads: a copy of that record, in `macros`;
- a declaration that the C file has through another line: a copy of it, as today;
- a tag: as today;
- else, where the C file reads anything under the name: the record from the alone reading, in `replaced`.

**`c_meaning`** makes one pass over the header lines. It looks in the tags for a tag key, else in the other maps. The lines are asked about only when a map has the key.

```cpp
bool own = own_import(module, line) != nullptr;
bool given = (own && !hidden) || std::ranges::any_of(module.imports.imports, [&](const Import &i) { return gives(i, line, key); });
// The lower rank wins: given by an own line, given by an import, own hidden, others' names, others' hidden.
int rank = given ? (own ? 0 : 1) : own ? 2 : hidden ? 4 : 3;
```

- A kind's `seen` is `given` of the line it was taken from. `replaced` is the one of the last given line.
- After the lines, the command line's entry and then clang's own fill the kinds still empty. `in_file` is then known. The command line gives its names to every module, so its records are `seen`, and its `replaced` counts where no given line has one.
- Then a predefined macro fills an empty `macro`, read through the new `Context::predefined`, a pointer to `Program::predefined_macros`.
- Where the key is visible but no given line holds it, every kind counts as `seen`. This covers a listed `__` name, and a name that a header passed on elsewhere does not have in this C file. Cove then says nothing, as today.
- A macro that expands to its own name, as `limit limit` or `twice(x) twice(x)`, counts as `seen` where a declaration is `seen` and `replaced` is null.

**`CMeaning::replaced_name`:** null when `reads(as_type, called)` has no name or is `seen`. Else `replaced`, unless that is a function-like macro and `called` is false. Else the `seen` declaration of the kind asked for, else of the other kind, else null.

**`owns`:**

```cpp
if (is_reserved_c_name(key)) {
    return lists_c_name(module, key);  // an `import c` line of the module lists it; false for a tag
}
// else: some own line i of c_file_lines has c_context->names[i].has(key)
```

**What a module exposes of its own** (`expose_own_names`, in place of `export_own_names`) is the sum of three parts, each key with the header of the own line it comes from:

1. The keys of each own line whose import has `passes_whole`, where `!is_reserved_c_name(key)` or a line lists the key.
2. The names listed on each `import c` line that has `passes_whole`.
3. Each export list entry with a null `import` that the module `owns`, with the header of every own line that has it. It also goes into `c_listed`, as today.

**How the resolver places a C name.** `bind_c_name` and `check_bound` become one function, `bind_c_name(path, as_type, expanded)`. It asks `meaning` and returns when `c` is null: the name is ambiguous, or `m` does not pass it on, and `lookup_module_level` has reported it. In the table, `other` is the kind not asked for. `wrong` is true for a macro whose `names_type` differs from `as_type`, or when `used` gives nothing and `other` has something. The first row that applies decides:

| Condition | `c_decl` | Result |
|---|---|---|
| visible, `wrong` | what `used` gives | `WrongKind` |
| visible, `reads` is `seen` | what `used` gives | bound |
| visible, `replaced_name` is not null | what `used` gives | `Replaced` |
| not visible, `in_file`, not a `__` name, `wrong` | null | `WrongKind` |
| `in_file`, not a `__` name, `used` gives a name | that name | `NotVisible` |
| `in_file`, visible or not a `__` name, a macro remains | null | `Unexpanded` |
| not `in_file`, a Cove `[[export]]` name | null | `bind_export_name` |
| not `in_file`, not a predefined `__` macro | null | `Unknown` |
| anything else | null | `left_to_c` |

`c_hidden` is the declaration of the kind asked for, when `used` gives a macro. `note_unseen_paste`, `warn_unknown_definition` and the `warn_c_names` warning run only for a visible name, as today. `reject_hidden_by_local` runs only for `m::name`, as today. Every name placed goes into `written_names`, and one written `m::name` to `note_deferred_use`, as today.

---

## Ordered Implementation Steps

Line numbers are those of 3d140657. The branch starts from `feature/checker-context` at eec344e0, which renames `_module` to `_at.module` in `src/sema/check*.cpp`; write the new calls with its names.

Before step 1, build the base and keep its compiler as `cove-old` for `## Verification`.

1. **The record, `src/sema/c_headers.h` and `c_headers.cpp`.** Do this first; everything after reads it.
   - Add `CDeclarations::replaced`, count it in `has`, and add `MacroShape::tokens`.
   - Change `place_macros`, `AloneRead`, `read_alone_keys`, `declared_keys` (it hands over the cursor) and `give_alone_names` as `## Internal Structure` gives them. `rely_where_needed` reads the alone names from the new `AloneRead`.
   - `context_section` writes, and `read_entries` reads, a `replaced` line with the fields of a `macro` line. No other reader of `macros` changes.
   - `same_definition` in `src/backend/emit_c.cpp` compares the `definition` texts only, as one definition now has a record per header.
   - Check with rows 13 to 17: `grep '^replaced ' <cache>/*.section` shows `DIFF` with the text `DIFF 4`, and `SAME` has a `macro` line for each of its two headers.

   Then **`src/modules/imports.{h,cpp}`:** `Import::passes_on` takes a `std::string_view`.

2. **`src/sema/c_headers.h` and `c_headers.cpp`, the lookup.** Add `CFound`, `CMeaning`, `c_meaning`, `owns`, `gives`, `c_keys`, `is_tag_key` and `Context::predefined`, which `read_exports` sets when it makes a context. Remove `CFileDeclaration`, `find_in_c_file`, `macro_at` and `CDeclarations::names_type`. `replacing_macro` and `c_tag_in` read `c_meaning`. `c_keys(module, true)` is the keys of the module's own lines without the unlisted `__` names, then the listed ones. `c_keys(module, false)` adds the `c_exposed` of each import's target and the command line's keys that are not `__` names.

3. **`src/program.h` and `c_headers.cpp`, the tables.**
   - Add `NameProblem::Replaced`.
   - Remove `Module::c_own`, `c_visible`, `c_visible_hidden`, `c_exported` and `c_exported_hidden`.
   - Add `c_exposed`, the map of `## Public API`, and `mutable std::unordered_map<std::string, CMeaning> c_meanings`.
   - `drop_unlisted` keeps only its error for a listed name that no entry and no predefined macro has. Rename it `check_listed`.
   - `export_own_names` becomes `expose_own_names`.
   - `merge_reexported` adds the headers of each key that `import.passes_on` accepts from the target's `c_exposed`, each header once. It has grown when a key or a header is new. `add_listed` reads `c_exposed`.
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

8. **`src/sema/names.cpp`.** `exposing_module` reads `c_exposed`, and leaves out the modules that this module imports: in row 18 the one that exposes the macro `S` is imported already. `where_to_find` takes the line and `hidden` of the kind the finding asks for, else of any kind found, and `owns` for the owner. `file_name` reads the `CMeaning`: value, else typedef, else macro. In `report_finding`, `WrongKind` with a macro in `c_decl` and a declaration in `c_hidden` reports `macro_collision_message("'" + key + "'", *path.c_decl, false)`.
   - `Replaced` gives the warning of `## Architecture Decisions`. Each of the two records is called a macro or a declaration by its `kind`, and its file is the last part of `CName::file`; for a macro of a `-D` flag, "not the macro a '-D' flag defines" stands. The module is that of `reads(...).line`. Where that line is the module's own and `hidden`, "which 'h.h' includes but does not make visible" stands in place of "which module 'a' brings". The part after `;` is left out for a declaration that `replaced` holds.
   - Where an own header does not compile alone (`unreadable_own_line`), the "Cove cannot tell whether" warning of `NotVisible` is given instead, with "what C reads as 'limit'" as its subject.
   - `report_names` skips a `Replaced` finding whose path has `printing_settles`: a function-like macro's name in another macro's argument. `settle_expansion` reports it when `added` has `Called` and `c_meaning(...).replaced_name(false, true)` is not null, so only where C expands it.

9. **`src/sema/unused_imports.cpp`.** `word` reads `meaning_in`. `exposed` reads `c_exposed`. `c_name_use(key, read)` marks what brings the record that the use reads. `last` passes `path.c_decl` as `read`. The other callers know only the word and pass null, which stands for every kind found. For each such record of `c_meaning`:
   - `seen`: each import that `gives` the key through a line whose entry holds the key in the same map, and the list entries naming it.
   - Not `seen`: each import that reaches the module of its line, as today for a name that is not visible. If the name is visible, also what `exposed` marks, as those imports give what the module sees.
   - A visible name of which no given line holds a record: what `exposed` marks, as today.

10. **`src/sema/index.cpp`.** The lambdas of `names`, `reached_names`, `private_c_names`, `shadowed_c_name`, `resolved`, `imports` and `exported_entry` read `meaning_in`, `owns` and `c_exposed`. `private_c_names` walks `c_keys(module, true)`. The tag lines walk the tag keys of `c_keys(module, false)`. `typedef_names` walks the `c_keys(module, true)` of every module and `c_keys(*_program.entry, false)`, and takes each name whose `used(true, false)` is a typedef. That is every visible typedef: each is some module's own or the command line's. `function_line` and `designates_line` read `c_meaning`.

11. **The other readers.** `src/sema/fixes.cpp` (lines 123, 238, 456, 735 and 894), `check_c_names.cpp` (106 to 127), `check_exact.cpp:247`, `check_expr.cpp` (157, 1940), `check_macros.cpp` (688, 689), `check_type.cpp` (660, 875), `src/backend/emit_c.cpp` (686 to 713, besides `same_definition` in step 1) and `c_printer.cpp:534`. `suggest_spelling` offers the keys of `c_keys(module, false)` that are no tags. `va_param_type` reads `c_meaning(module, "__builtin_va_list").type`.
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
| Modify | `tests/project/test_index.sh`, `tests/project/test_c_visibility.sh` |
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

The uses of `limit`, `Num` and `twice` now also give the `Replaced` warning. The test needs no change for it, as `tests/run` compares only what the program prints.

For all rows but the last, `main` imports `good` before `a`, or the macro would replace the name inside `good`'s header. The last row uses two modules of its own, `wide` and `w`, and `main` imports `wide` first, so that `WIDE` is defined when `w.h` is read.

Also here: `good` passes on `#define lim 5`, and `main`'s own header has `#undef lim` and `typedef int lim;`. Both `lim *p = &a;` and `m::lim *q = &a;` compile.

Row 15 is here too, in modules of its own: `a` has a private `#define limit 9L`, `good` passes on a header with `enum { limit = 5 };` under `#ifndef limit`, and `main` imports `a` first. `limit.show();` prints `int` today and must print `long`.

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

The rows below are for the `Replaced` warning. `good` passes on `enum { limit = 5 };`, `static inline int twice(int x) …`, `typedef int Num;`, `#define WIDE 1`, `#define SAME 4`, `#define ONE 1`, `#define INF (1+1)` and `enum { SELF = 3 };`. `a` has a private `evil.h` that defines each again as a macro, after an `#undef` where it was one. `Num` is in a pair of modules of its own, as this `evil.h` has it as `long`. Each module imports `good` first.

| The module writes | Definition in `evil.h` | Expected |
|---|---|---|
| `limit`, then `good::limit` | `#define limit 9L` | the warning at both uses, "not the declaration in 'good.h'" |
| `twice(2)` | `#define twice(x) (3L * (x))` | the warning |
| `int (*f)(int) = twice;` | the same | none: C does not expand it |
| `ID(twice)(2)`, with `#define ID(x) x` in an own header | the same | the warning, once |
| `Num n = 1;` | `#define Num long` | the warning |
| `WIDE` | `#define WIDE 7L` | the warning, "not the macro in 'good.h'" |
| `SAME` | `#define SAME 4` | none |
| `ONE` | `#define ONE 0x1` | the warning, "not the macro in 'good.h'": other tokens |
| `INF` | `#define INF (1 + 1)`, where `good.h` has `(1+1)` | none: the same tokens |
| `SELF` | `#define SELF SELF` | none |
| `limit`, with `#undef limit` in an own header | `#define limit 9L` | none |
| `limit`, with `#define limit 9L` in an own header after an `#undef` | the same | none |
| `limit`, and a module `b` it imports passes on `evil.h` | the same | none |
| nothing of these names | all | none |

These rows are for the record. In each, a module `b` imports `one.h`, `a` has the private `two.h`, and the module imports `b`, then `a`, then `one.h` itself. So its own header comes first in the C file. For rows 15 and 16 it imports `a` first.

| Row | `one.h` | `two.h` | The module writes | Expected |
|---|---|---|---|---|
| 13 | `#define SAME 4` | the same | `SAME` | no message |
| 14 | `#define DIFF 4` | `#undef DIFF`, `#define DIFF 5` | `DIFF` | the warning, "reads the macro in 'two.h'", "not the macro in 'one.h'" |
| 15 | `#ifndef limit`, `enum { limit = 5 };`, `#endif` | `#define limit 9L` | `limit` | the warning, "not the declaration in 'one.h'", without a suggestion |
| 16 | `#ifndef CAP`, `#define CAP 8`, `#endif` | `#define CAP 64` | `CAP` | the warning, "not the macro in 'one.h'" |
| 16, alike | the same | `#define CAP 8` | `CAP` | no message |
| 17 | `#define limit 5` | `#undef limit`, `enum { limit = 9 };` | `limit` | the warning, "reads the declaration in 'two.h'", "not the macro in 'one.h'" |
| 18 | `#define S(x) ((x) + 1)` | `typedef int S;` | `S w = 4;` | "'S' is not visible here; module 'a' imports "two.h" but does not export it", and it compiles |

### `tests/project/test_c_visibility.sh`: a name through a library module

A library module on `COVE_PATH` passes on `wrap.h`, which includes `sub.h`, a file strict visibility hides. `sub.h` has `#define X 1` under `#ifdef WIDE` and `#define X 2` under `#else`. The strict `main` first imports `a`, whose private header defines `WIDE`, then the library module. In `main`'s C file `X` is 1 and lies in `hidden`; in the library module's it is 2. `X` in `main` is 1, and there is no message.

### Unused imports and the index

- `tests/diagnostics/c_name_two_imports`, with `--warn-unused-imports` in `flags`, is a program without errors, as imports are judged only then: `a` passes on the macro `T`, `b` has the typedef `T` in a private header, and `main` uses both, `T w = 1;` and `T(w)`. No import is reported: `T(w)` reads the macro that `a` gives, and `T w` the typedef that `b` brings. `T w` also gets the "not visible here" warning of row 18. A second file, which only writes `T(1)`, gets `b` reported as unused.
- In `tests/project/test_index.sh`: the `use` line of `W` in the `WIDE` program goes to the line of `typedef long W;`.

---

## Verification

**Size**, against the commit the branch starts from:

```sh
git diff --numstat <base>...feature/c-name-lookup -- src |
    awk '{ a += $1; d += $2 } END { print "added", a, "net", a - d }'
```

Added is at most 850, net at most 40.

**Same output.** For each `tests/run/*/main.cove` and `tests/diagnostics/*/main.cove`, with the test's `flags` file, in the test's directory, with `cove-old` and the new `cove`, each with its own `XDG_CACHE_HOME`:

- `emit -d <out>`, then `diff -r` of the two directories and `diff` of the two stderr texts;
- `check --index`, then `diff`.

Do the same for a copy of `tests/std` with `cove check --tests --index`. Only these differences are intended:

1. The results of the eighteen rows above, with the new text of a `WrongKind` finding whose macro hides a declaration. No existing test is expected to show them.
2. In the index, the place of a C name that several headers declare, such as `off_t`, `pid_t`, `mode_t` or `lockf`. It is now the declaration that the using module's C file reads. A line may differ only in such a place, in the `span`, `cdecl`, `type`, `number` and `doc` lines of that place, or in an `export` line that appears or goes because it now differs from, or equals, the passed module's. In std's index, 66 names have more than one place. A macro that several headers define alike now has the place in the header that gives it to the module.

Check each differing index line against rule 2 with a small script: both places must declare the same name. Any other difference is a defect until it is explained. **The generated C has one intended difference:** a guard (`#pragma push_macro`) goes where the two C files define the macro by the same text in different headers.

**No new warning in std or the existing tests.** The stderr comparisons above cover `tests/run` and `tests/diagnostics`. For std, compare the stderr of the `cove check --tests --index` runs on the copy of `tests/std`. `grep -E "reads the (macro|declaration) in"` on the new stderr finds nothing in any of them. If one appears, either the program does read another module's macro, or the condition is wrong. Look at the generated C to decide, and report the first or fix the second. Never exempt a name, a header or a module. None is expected: in std's C files no macro has two definitions with different tokens, and no header read alone gives a macro other tokens than the C file.

**Time and memory.** On a copy of `tests/std`, with nothing else running, take the median of 7 warm runs of each compiler, with `/usr/bin/time -f '%U %S %M'`. Measure `cove check --tests` with and without `--index`. Build the old compiler from eec344e0. Neither the time nor the peak memory of either command may be higher. A warm run reads every section it needs, so this gate also covers what the longer record costs to load. Compare the sizes of the two cache directories too: the new one may be at most 0.5 % larger. Last, take the median of 3 runs with an empty cache, 13.6 s on the base, which may not grow by more than 3 %.[^cost]

**Targeted checks:**

```sh
make test ONLY='run/* diagnostics/* errors/* api/* project/test_index* project/test_c_* project/test_generic_* project/test_module_c_files project/test_reexports project/test_unseen_c project/test_mocks project/test_check project/test_query project/test_extract project/test_fmt project/test_api_docs project/test_vscode'
```

`make lint` for the changed sources.

---

## Documentation Impact

- **`docs/spec/2-modules.md`, 2.4:** the rule list for an unqualified name says that a visible C name "names it". Add that a name, also as `m::name`, means what the using module's C file makes of it after its headers. A macro left defined under the name replaces it, whichever header brings it, and a function-like one only where `(` follows. Give the `T` example and the `limit` example in one sentence each. Then add: "A use of a visible C name that reads a macro or declaration the module does not see, in place of what it sees, gets a warning, unless it is a macro with the same tokens, or one that expands to the name itself."
- **`docs/rationale/macros-by-place.md`:** the paragraph "Why" names `macro_at`; it is `c_meaning` now. Add to it that another module's private macro can so replace a name the module sees, that Cove takes the macro's meaning because the C does, and that it warns because the source does not show it. Add the `limit` example with its warning, and to "Not chosen": hiding the macro from the importing module's C, which its own headers may need.
- **`ARCHITECTURE.md`, items 2, 3, 6 and 7:** say what the record of a C file holds per header line, `replaced` included. Replace the descriptions of the tables, `macro_at`, `find_in_c_file`, `bind_c_name` with `check_bound`, `drop_macros` and `exported_declarations` by `c_meaning`, `owns`, `c_exposed` and `meaning`. `grep -oE 'c_own|c_visible|c_exported|macro_at|find_in_c_file|check_bound|drop_macros|drop_unlisted|names_type|export_own_names' ARCHITECTURE.md` lists what to visit.
- **`.agents/ssot/c-headers.md`, Plan choices:** correct "Private headers", "Macro collisions", "Shared sub-headers" and "Clang's own typedefs", which name the removed tables and functions. Correct also the entry on guarded declarations, by what `give_alone_names` gives now. Add the plan choice that a C name means what the user's C file makes of it, with rows 4 to 6 as the reason.
- **`.agents/ssot/c-headers.md`, Decisions:** add "Another module's private macro (user decision, 2026-12-25): Cove warns when another module's private macro replaces a C name the module sees. The name still takes the macro's type and value, and a macro of the wrong kind is an error." Add also: "What each header gives (user decision, 2026-12-25): the record of a C file holds what each header line defines, also what C no longer reads, gathered where the C file is read, so that no reader has to guess." The conditions and the text are plan choices, and go under Plan choices.
- **`.agents/ssot/checked-names.md`:** correct the entry on a callee's name in parentheses, which names `check_bound`. **`c-name-docs.md`:** `Module::c_own` is `owns`.
- **Known gaps:** no recorded gap is closed, as none of the rows was recorded. Add three:
    - `c-headers.md`: libclang lists no `#undef`. Where one own header of the module defines `X`, another own one undefines it, and a private header then defines it, the warning says that `X` is not the macro of the first header, although the module's own headers leave it undefined.
    - `c-headers.md`: where a header skips a name under a conditional and does not compile alone, the record has nothing for it, so a private macro that takes its place gets no warning. Where it compiles alone and the C file has a declaration of the name from another header, the two are taken for the same declaration.
    - `editor-completion.md`: a C name that is both a typedef and a macro is listed once, as the macro.

The tour, `docs/from-c.md` and the README do not change, as no feature does.

---

## Potential Challenges

- **An index full of place changes hides a real defect.** Compare the generated C first, where only the guards named above may go. Then filter the index with the script.
- **`std::string_view` keys must outlive the module.** They point into `Program::c_contexts`, a `std::map` whose contexts do not change after `HeaderReader::parse`, and into `Import::names`. Never insert a view of a local string.
- **A reference from `c_meaning` stays valid** when more names are asked, as `std::unordered_map` keeps its nodes in place.
- **A name in both maps.** A line's entry never has a name in both `macros` and `replaced`. A definition that C reads removes the name from `replaced`, as an entry may reach files with both.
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
- **`close_names`**, which walks every entry of a C file. It asks for every definition, not for a name's meaning.
- **Types and values of replaced macros.** C reads them nowhere in the file, so the probes after it cannot type them. The warning needs only the text and the place.
- **Fewer copies inside a C file**, where a name is kept once per header line that reaches it.

---

## Notes

[^size]: Estimated by file, added and removed: `c_headers.cpp` 315 and 288, `c_headers.h` 78 and 35, `program.h` 19 and 26, `lookup` 80 and 75, `resolve.cpp` 99 and 150, `collect` 55 and 75, `index` 60 and 70, `names.cpp` 54 and 25, `unused_imports.cpp` 20 and 15, `fixes.cpp` 8 and 8, `check*.cpp` 20 and 25, the parser 10 and 6, the backend 6 and 6: 824 added, 804 removed. No prototype was built. Of the added lines the record takes about 65: 25 to place every definition, 20 for what a header has alone, 6 for tokens, 6 for the cache, 8 for the field. Reading `seen` from it takes about 25, the warning's text 36, and the unused imports 8. The search through other modules' C files that the warning needed without the record, 48 lines, is gone. With the record `src/` no longer shrinks: it holds information that was missing before.

[^libclang]: Seen with clang 20's `c-index-test -test-load-source all`. A macro that is redefined or undefined keeps a definition cursor per `#define`. A `#define` that a conditional skips has none, nor has an `#undef`. An `#include` that `#pragma once` or an include guard skips still names its file, so `attribute_files` gives that file to every line that includes it; a header read earlier through another module gave no false message in a probe.

[^undef]: Run on the base with `limit`, `twice` and `WIDE` replaced by a private header, and an own header with the three `#undef` lines and `#define WIDE 1`: the program printed the values of `good.h`, where it had printed those of `evil.h`. `#undef Num` gave back the typedef in the same way.

[^walk]: Three representations were compared. The report proposes tables of pointers into the C files. They keep one entry per module and name, and still need the tables of hidden names or a macro-first rule in each. Storing nothing and walking the imports at each question, as `exported_declarations` does, needs the least code, but the index lists every name each module passes on, and a walk for each was judged too slow. A map from the exposed names to their headers gives the index its list, tells which line gives a name, and needs no copy of any declaration.

[^cost]: Counted with clang over the C files of std's modules and tests, 89 distinct ones: 230 macro records come on top of about 125,000, 0.2 %. 222 have the text of the definition in effect and 8 differ from it only in spaces (`NAN` and `INFINITY`). The caches of `cove check --tests` hold 188,000 macro lines of 211 bytes on average in 82 MB, so the sections grow by well under 0.1 MB. On eec344e0 a warm `cove check --tests` took about 0.75 s of user time and 580 MB. The headers in `c_exposed` cost about 64 bytes per key, 6 to 8 MB for some 120,000 keys, against the 47 MB of copies that go. From a sampling profiler loaded into the base's release binary, over 12 warm runs of `cove check --tests`: `merge` takes 5.6 % of the time, `macro_at` 3.9 % and `find_in_c_file` 1.2 %. From a count of allocations by size, about 486,000 records of a C name are alive at the end, 191 MB. The report counts 365,000 entries in the C files themselves, so about 120,000, or 47 MB, are the modules' copies, which go. `c_meaning` replaces the two searches by one that looks in three maps instead of one, but once per module and name.

---

## Implementation Notes

The choices below are the implementer's, pending the user's review.

- **`c_exposed` keeps the headers in a `std::set`.** `merge_reexported` repeats until nothing grows, so a header must count once.
- **`CMeaning::expands(called)` takes the place of `replacing_macro`.** Every caller asked it about a name it already looks up by `c_meaning`.
- **`gives(import, key, line)` takes the header line last, and it may be null,** for whether the import gives the key at all.
- **`CFound::given_by` lists every line that gives the record,** not only the first. Without it, unused imports reported the second of two imports that pass the same record on.
- **A question's references write a macro as `macro T`** (`MACRO_KEY`). They held the bare name, so `T(1)` marked the import of the typedef `T` as used too. The kind is now recorded where libclang gives it.
- **`c_name_replaced` is a test directory of its own.** The plan put its programs into `c_name_in_effect`; warnings and errors need separate programs, as a warning about a name in a macro's argument waits until the program has no error. It covers rows 13 to 18. Row 17 uses `rate`, as `limit` of row 5 is in the same C file.
- **A warning about `m::name` stands at the name, not at `m`,** where the other findings about C names stand.
- **An importer also sees what the module that passes a name on reads under it (audit rounds 1 and 2).** With a private `config.h` that configures the passed-on `lib.h`, every use of `MAX_CONN` in an importer warned, and the advice would have made the importer disagree with the library. The rule: a record is seen when a header line that gives the name holds it, or when the module of an import that gives the name reads and sees the same record. The first fix put the configuring headers into `c_exposed`; that decided by header, not by what is read, so it hid a warning and kept a false one behind a facade. `c_meaning` now asks the `c_meaning` of the imported module. The readers of `CFound::seen` are `bind_c_name`, `replaced_name` and `c_name_use`. `config/` in `c_name_replaced` tests all these cases. `same_definition` moved from the backend to `c_headers.h`, as both compare two C files' records.
- **A macro in place of a declaration that only its header alone has is a macro collision too:** the wrong-kind error asks `replaced_name`, not `c_hidden`, so it names the macro's file.
- **The spec's and the rationale's `limit` example named the module's own header (audit round 1).** Own headers come last, so the macro would change the header's text. The examples now pass the enum on from an import read first.
- **Rows 1, 2, 4, 5, 6, 8 and 13 to 18 were run on the base compiler** and gave the wrong results the plan lists.
- **Measured against the base compiler.** The C and the diagnostics of every program of `tests/run` and `tests/diagnostics` and of `tests/std` are the same but for this plan's tests. The index differs in which of several places of one C name comes first, and has a few more `type`, `alias` and `cprivate` lines for the further places. On a copy of `tests/std`, medians of 13 warm runs each, alternating: `cove check --tests` 0.90 s of processor time against 0.96, and 498 MB against 567; with `--index` 1.38 s against 1.38, and 553 MB against 612. The header cache is 0.02 % larger. A cold run (median of 3) takes about 2.5 % more processor time, 13.9 s against 13.6. Its elapsed time is no measure here: the two builds take turns at about 13.5 s and 16.5 s from one build of the compiler to the next, and with other `malloc` settings, though they make the same system calls.
