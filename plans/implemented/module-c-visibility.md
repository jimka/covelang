---
depends-on: [checked-names-and-calls]
---

# Module C Visibility — Implementation Plan

## Overview

Each module's generated C will contain exactly the C that the frontend read for it, and every C name and tag the module uses will be placed by where that C declares it. Today one shared `cove_types.h` ([src/backend/emit_c.cpp:494](../src/backend/emit_c.cpp#L494)) includes every `import c` header of the program, and every file-scope `#include` of every `.cove` file (`hoisted_includes`, [src/backend/emit_c.cpp:459](../src/backend/emit_c.cpp#L459)), in front of every module's code. Four things follow from that:

- A C name a module cannot see still compiles.
- C tags and their members are known program-wide: `struct tm`, `impl struct tm` and `compose struct tm` work in a module whose C has no header declaring the tag. The lookups are `TypeTable::find_c_tag` in [src/sema/collect_impls.cpp:182](../src/sema/collect_impls.cpp#L182) and `c_tag` in `Checker::lower_tag`, [src/sema/check_type.cpp:302](../src/sema/check_type.cpp#L302).
- A header's macros apply in every module's C.
- A header that only a test file imports changes the C of the code under test.

This plan restructures the backend and the C model together:

- **Backend.** A module's C includes the headers of its own C file and nothing else. The C file of a module, defined by `checked-names-and-calls`, is the `import c` headers of every module it imports, directly or not, and its own, then its own preprocessor lines. Type definitions move from `cove_types.h` into one types header per import cycle. Each struct instance is defined in the files that spell it. `cove_types.h` keeps the prelude and the mock hooks.
- **Frontend.** Every module whose C file is not empty gets its own parse. Name resolution then places each C name and each tag by what that parse says:
    - visible: bound;
    - in the module's C but not visible: bound, with a warning that names the import or header to add;
    - not in the module's C: an error, or a question for the C compiler (plan 1's probe);
    - declared by no header: a tag keeps C's meaning.
- **Own preprocessor lines.** A module's file-scope `#define`, `#undef` and `#include` lines no longer go into a header other modules read. They move to the top of the module's own `.c`, in source order, before the static forward declarations. So a static's type and a non-exported prototype can use what they bring, as bodies and initializers already can; today the C compiler rejects the first two. Row 2 rejects such a name only where Cove prints it into C that other modules read, or ahead of the code from a line that has to stay in place.
- **Unused imports.** The pass marks exactly the imports that bring each C name and tag. Its "keep every import" workarounds are deleted.

**Size budget (hard).** `src/` may grow by at most **340 code lines** net: about 495 added and 160 removed. With doc comments and blank lines that is about 550 lines net. Code lines are counted as `## Verification`'s formula counts them: a line holding only a closing brace counts, blank lines and comments do not. The removed lines are the workarounds and the duplicated machinery this plan replaces.[^budget] Tests and documents are not counted.

---

## Decisions Made by the User

1. Close per-module C visibility at the root (2026-11-30). In scope:
    - C tags and their members;
    - a C name a module cannot see still compiling;
    - a header's macros applying in every module's C;
    - test-only headers changing the code under test.

    The backend is to be restructured so that each module's generated C includes only its own C file's headers, and `.cove` `#include`s are no longer hoisted. This plan decides what `cove_types.h` keeps.
2. The unused-imports pass becomes exact for tags, and for whatever else the new model makes exact. The workarounds it obsoletes are deleted.
3. The cornerstones: accurate information first; missing information is a design problem; simple, holistic code. The user's words: "If any information is missing where we're trying to make a decision, don't just try to patch it, take a step back, look at what we need to add so that the required information is available when we need it, and plan an implementation and possible restructuring given the new knowledge about the problem at hand. Simple, holistic code is very important."
4. Kept from the unused-imports plan: an import stays used when it brings a trait impl that a bound needs. It also stays used when, in a file with `import c`, it brings a header the file's own headers may rely on.
5. No further questions in this series: each open point is decided below by the cornerstones and recorded as this plan's choice. Spec section 9 is untouched.

Every other choice below is this plan's and may be changed.

---

## Architecture Decisions

### A module's generated C is its C file

The C before a module's own code, in its generated `.c`, is exactly its C file's headers in the order the frontend read them. `Program::c_headers(component)` is the one function that decides that order. `HeaderReader::context` reads it, and the generated types headers include it.

- It replaces `Program::c_headers()`, the program-wide list ([src/modules/module_graph.cpp:405](../src/modules/module_graph.cpp#L405)).
- It replaces `file_headers` in [src/sema/c_headers.cpp:688](../src/sema/c_headers.cpp#L688).

The precedent is the current pairing: `file_headers` and `cove_types.h` both walk build order, so the frontend's context and the C agree on order. This plan keeps that agreement and narrows both to the module's closure. This is a restructuring of the backend's file layout, not of its printing.[^why-backend]

**The closure order.** A component is a strongly connected component of `Program::build_order`, a single module unless modules import each other in a cycle. `Program::c_headers(k)` is a depth-first walk:

1. For each dependency component of `k`, in `Program::dependencies(k)` order, add its headers first, recursively, each component once.
2. Then add the `import c` lines of `k`'s own modules, in component order and import order.

Each header text appears once, at its first occurrence. `dependencies(k)` lists the components that the import targets of `k`'s modules belong to, other than `k`, each once, in the order the modules and their imports come. With this program:

| Module | Imports | `import c` |
|---|---|---|
| `shapes` | | `stddef.h` |
| `geo` | `shapes` | `math.h` |
| `log` | | `syslog.h` |
| `main` | `geo`, `log` | `stdio.h` |

| Component | `c_headers` | Not in its C |
|---|---|---|
| `shapes` | `stddef.h` | everything else |
| `geo` | `stddef.h`, `math.h` | `syslog.h`, `stdio.h` |
| `main` | `stddef.h`, `math.h`, `syslog.h`, `stdio.h` | — |

So `syslog.h`'s macros no longer reach `geo.c`. All modules of one cycle share their header list.

### One types header per component; `cove_types.h` keeps the prelude

Each component `k` gets a types header `<prefix>.types.cove.h`, where `<prefix>` is the mangling prefix of the component's first module, which is the first by name. Its include guard is `<prefix>__types__`. Its parts, in order:

1. `#include "cove_types.h"`.
2. `#include` of each dependency component's types header, in `dependencies(k)` order.
3. `#include` of each header of `c_headers(k)` whose line belongs to one of `k`'s modules.
4. Forward declarations of `k`'s Cove tags.
5. `k`'s type groups and the instances they spell, in `TypeOrder`'s global order.

Includes nest the way C headers do, so the headers a translation unit reaches come in `c_headers(k)` order. `cove_types.h` keeps only the parts that need no header: the banner and guard, `PRELUDE` ([src/backend/emit_c.cpp:53](../src/backend/emit_c.cpp#L53)) and the mock hook declarations. Each module header includes its component's types header in place of `cove_types.h`.[^types-header]

A Cove type that holds a C type by value, such as `struct Event { struct tm when; }`, has `struct tm` defined before it, because its component's types header includes that component's closure first. The frontend guarantees the tag is in that C (the tag table below).

### Every module with a non-empty C file has a parse of its own

`read_c_headers` reads a context for every module whose C file has a header or an own preprocessor line, not only for modules with an `import c` line. Modules with the same key still share one parse. The contexts move from `HeaderReader::_parsed` into `Program::c_contexts`, and `Module::c_context` points at the module's own. `Module::c_file_lines` records which module each header line of the C file belongs to.[^parse-cost]

A context records, per header line, two sets of names:

- `Context::names[i]`: the names that line makes visible.
- `Context::hidden[i]`: the names of the files the line's `#include` brought first, but that no line makes visible. That happens only with strict visibility, through non-private files.

`hidden` replaces plan 1's single `HIDDEN` entry, so that every name of the C file is tied to the header line that brought it. Each `CDeclarations` also records tags (`CDeclarations::tags`, keyed as `TagInfo::name` spells them: `struct tm`). A tag that a header declares inside a struct body has file scope in C, and plan 1's `read_declaration` already visits those children.

`find_in_c_file(module, key)` is the one lookup of the module's C file. It searches the own entries (`OWN_DEFINES`, `OWN_INCLUDES`), then each line's `names`, then each line's `hidden`. It returns the entry and the header line (null for the own lines). It answers for names and for tags.

### One table places every unqualified C name

`Resolver::check_bound` (added by checked-names-and-calls) keeps plan 1's rows. Plan 1's row 7, which leaves a name in `Program::c_names` to C, is replaced by rows 8 and 9 below, which use the module's own C file. Row 2 is new. The first row that applies wins:

| # | The name | Outcome | Example |
|---|---|---|---|
| 1 | an own preprocessor line brings it on a later line | error (plan 1) | `LIMIT` on line 3, `#define LIMIT 3` on line 5 |
| 2 | an own preprocessor line brings it, and it is written where Cove prints C that other modules read: a type definition, an exported declaration's type, an impl's or trait's signature. Or the line stays in place (below) and the name is written where Cove prints before the module's code: a static declaration's type | error | `struct Buf { char data[SIZE]; }` or an exported `int total(int v[SIZE]);` with `#define SIZE 4` |
| 3 | a visible C name of the other kind | error (plan 1) | `int k = size_t;` |
| 4 | a visible C name | bound | `printf` with `import c "stdio.h"` |
| 5–7 | on a skipped line, a macro argument, or a possible declaration | unchecked (plan 1) | `b` in `offsetof(struct Pair, b)` |
| 8 | declared by the module's C file, not visible, starts with `__` | left to C, unbound and untyped, as spec 2.4 says for `__` names | `__off_t` |
| 9 | declared by the module's C file, not visible | rows 3 and 4 applied to that declaration, so bound and typed; and a warning | `size_t` in a strict module that imports only `stdio.h`; `low_value()` two imports away from `low.h` |
| 10 | anything else | the C compiler is asked (plan 1's probe). If it does not know the name, the "not declared" error gets a note naming a module that exposes it | `twise`; `printf` in a module whose C has no `stdio.h` |

A hidden name is bound and typed, so the checker, the index and the generated C all agree on what it is. The warning tells the developer that it is outside the module's imports and how to bring it in.[^hidden-warning]

### One table places every C tag

`struct X`, `union X` or `enum X`, unqualified, with no Cove declaration and no local, is placed by `Resolver::check_c_tag`. That function is called from `resolve_tag_reference` ([src/sema/resolve.cpp:320](../src/sema/resolve.cpp#L320)) and, for an `impl struct X` head, from `resolve_impl` ([src/sema/resolve.cpp:109](../src/sema/resolve.cpp#L109)):

| The tag | Outcome | Example |
|---|---|---|
| visible (`c_visible.tags`) | the header's tag | `struct tm` with `import c "time.h"` |
| declared by the module's C file, name starts with `__` | the header's tag, no diagnostic | `struct __locale_struct` |
| declared by the module's C file, not visible | the header's tag, warning | `struct low_pt` two imports away |
| declared only by other modules' C files | error | `struct tm` in a module whose C has no `time.h` |
| declared by no header of the program | C's meaning: an incomplete tag, shared by name, as today | `struct node *next;` |

The fourth row is an error because that module's C would name a different, incomplete struct. Accepting it would leave the frontend's view (the header's complete tag) wrong. The type checker keeps lowering a tag through `c_tag` ([src/sema/check_type.cpp:315](../src/sema/check_type.cpp#L315)). The table only decides whether the name is allowed.

`compose struct X`, `sizeof(struct X)`, casts and type arguments all reach `resolve_tag_reference`. A tag is passed on by a whole `export import` only: a list names no tag.[^tag-lists]

### Messages name the import, else the header that brings the declaration

A warning or error about a hidden or missing name or tag names, in this order:

1. The first module of the C file's header lines (in `Module::c_file_lines` order) whose `c_exported` holds it, then any other module of the program that does: "import 'std::libc::stddef', which exposes it".
2. Else the file that declares it, by its last path component, and the header line that brings that file.

| Case | Message |
|---|---|
| row 9, a module exposes it | `warning: 'low_value' is not visible here; module 'low' exposes it: import it (spec 2.2)` |
| row 9, only a file declares it | `warning: 'deep_value' is not visible here: 'deep.h' declares it, which 'outer.h' includes but does not make visible (spec 2.4)` |
| tag, not visible | `warning: 'struct low_pt' is not visible here; module 'low' exposes it: import it (spec 2.2)` |
| tag, not in this module's C | `error: 'struct low_pt' is not declared in this module's C; module 'low' exposes it: import it (spec 2.4)` |
| tag, not in this C, no module exposes it | `error: 'struct part_s' is not declared in this module's C: 'low_part.h' declares it, which no header of this module's C includes (spec 2.4)` |
| row 2, a type definition | `error: 'SIZE' comes from this file's preprocessor line on line 3, which the modules that import this one do not see, but Cove prints this type into the header they include; take 'SIZE' from an 'import c' header (spec 2.4)` |
| row 2, an exported declaration | `error: 'SIZE' comes from this file's preprocessor line on line 3, which the modules that import this one do not see, but Cove prints this declaration into the header they include; make it 'static', or take 'SIZE' from an 'import c' header (spec 2.4)` |
| row 2, a line kept in place | `error: 'LATE' comes from this file's preprocessor line on line 40, which stays in place below the '#if' on line 30 that holds Cove code, but Cove prints this declaration before the module's code; move the line above that '#if' (spec 2.4)` |
| a second definition | `error: 'SIZE' is defined again on line 9, but Cove prints a file's preprocessor lines at file scope before its code, so each macro of the file has one meaning in it; give one of them another name (spec 2.4)`, and `is undefined on line 9` for an `#undef` |
| a name a macro replaces | `error: 'SIZE' cannot be a local, a parameter or a member name in this file: its '#define' on line 3 replaces it in the generated C (spec 2.4)` |
| row 10's note | `note: 'printf' is a C name that module 'std::libc::io' exposes: import it (spec 2.2)` |

`exposing_module` and `file_name` in `src/sema/names.cpp` build these messages, and plan 1's `report_names` prints them. Two are reported where they are found: the second-definition error by `find_hoisted_directives`, and a member name a macro replaces by the checker.[^file-name]

### A module's file-scope preprocessor lines move to the top of its `.c`

Today a module's own preprocessor line stays where it is written in its `.c`. Cove prints the static forward declarations, results structs and copy prototypes at the top of that `.c` ([src/backend/emit_c.cpp:924](../src/backend/emit_c.cpp#L924)), the exported declarations in the module header, and the types in `cove_types.h`. So today an own macro compiles only in function bodies, initializers and `static_assert`s. Each case, with `#define N 16` on line 1:

| Use | Printed in | Today | This plan |
|---|---|---|---|
| `int f() { return N; }` | `.c`, in place | compiles | accepted |
| `static int t[] = { N };` | `.c`, in place (no forward declaration for an unsized array) | compiles | accepted |
| `static int buf[N];` | `.c`: forward declaration at the top, definition in place | C error: `N` undeclared at the top | accepted |
| `static int sum(int v[N]) { … }` | `.c`: prototype at the top | C error | accepted |
| `int total(int v[N]);`, exported | module header, read by importers | C error, in every importer too | error (row 2) |
| `enum Counts { COUNT = N };`, `struct Buf { char d[N]; }` | types header, read by importers | C error | error (row 2) |
| `inline int isize() { return N; }`, exported | module header, as its inline copy | C error | error (`copy_blocker`) |

`find_hoisted_directives(module)` fills `Module::hoisted`, the file-scope lines the backend prints at the top of the module's `.c`. They come after the include lines and the instance block and before the static declarations, each after its `#line`, and are left out where they stand. It walks the file-scope groups in order and moves:

- each `#define`, `#undef`, `#include`, `#error` and `#warning` outside any conditional;
- each conditional block, from `#if`, `#ifdef` or `#ifndef` to its `#endif`, whose lines are all of those kinds or conditionals.

It stops at the first conditional block that holds a Cove declaration. That block and every file-scope line after it stay in place, so the order of all preprocessor lines is kept. `#pragma` and `#line` lines stay in place without stopping it.

| File | Moved to the top | In place |
|---|---|---|
| `#define N 16`, `#include "local.h"`, `static int buf[N];` | both lines | — |
| `#ifdef BIG` `#define M 64` `#else` `#define M 16` `#endif`, then `static int big[M];` | the whole block | — |
| `#if FAST` `int fast() { … }` `#endif`, then `#define LATE 2` and `static int late[LATE];` | — | the block and `#define LATE 2`, so `late`'s type is an error (row 2, line kept in place) |

The precedent is `hoisted_includes` ([src/backend/emit_c.cpp:459](../src/backend/emit_c.cpp#L459)), which moves file-scope `#include`s that are outside any `#if`, counting depth the same way. It now moves into the module's own `.c` instead of a header every module reads, and takes `#define`s and whole preprocessor-only blocks too.[^hoist]

**Where a name is printed.** The resolver keeps `Resolver::_printed`, the place Cove prints what it is resolving:

- `InPlace`: a function body, a file-scope initializer, a `static_assert`.
- `Ahead`: the types of a `static` declaration, printed at the top of the `.c`.
- `ModuleHeader`: the types of an exported declaration and of an impl's or trait's signature.
- `TypesHeader`: a type group.

Row 2 is an error for a name of an own line in `ModuleHeader` or `TypesHeader`, and in `Ahead` when its line is not in `Module::hoisted`. A body that Cove copies into other translation units cannot use one either. That covers an exported `inline` function, an exported generic function, and a generic impl's function. The resolver records the first such use in `Decl::own_c_name`, and `copy_blocker` ([src/sema/check_inline.cpp:33](../src/sema/check_inline.cpp#L33)) reports it as it reports a static name today (spec 7.5, 8.4).

**Ordering cases**, each with its cheapest correct answer:

| Case | Answer |
|---|---|
| a name used above the own line that brings it | plan 1's row 1 stays: an error, as in C |
| a local, a parameter, or a member name in an access or designator, spelled like a macro the file's own `#define` defines, anywhere in the file | error (`MacroReplacesName`): moved to the top, the macro replaces that spelling in the whole `.c`. The resolver checks in `declare_local`; the checker checks in `find_member` and for designators |
| a second `#define`, or an `#undef`, of a name the file already `#define`s at file scope, on a line the preprocessor does not skip (`Module::is_skipped`) | error at the later line: moved to the top, a macro of the file has one meaning in it |
| a file-scope `#undef` of a header's macro | allowed; it now applies to the whole `.c`. The frontend still binds the header's macro there, which is plan 1's `#undef` gap; the C compiler reports a use that breaks |
| a conditional block of preprocessor lines only | moved whole, so `#ifdef BIG` choosing a size works |
| a conditional block that holds Cove code | stays in place with everything after it. Cove code inside it is `unseen-c-types`' subject; a name of a line kept in place, written where Cove prints ahead, is row 2's error naming that block |

This also closes `preprocessor.md`'s gap, a type definition that uses a file's own macro. It becomes a Cove error at the right line instead of a C error in a generated header.

### Struct instances are defined in each file that spells them

An instance `Box<int>` is defined in every generated file whose text spells it: a types header, a module header or a `.c`. The instances that definition itself spells are defined with it, all in `TypeOrder`'s global order, and each definition is guarded by `#ifndef <instance name>__instance__`. Each such file also forward-declares the instances it spells.

`Instances` already registers an instance whenever printing spells one ([src/backend/instances.cpp:109](../src/backend/instances.cpp#L109)). It now also keeps the list for the file being printed (`Instances::file_structs`, cleared by `start_file`). A translation unit that uses an instance's members has it complete, because some file it includes spelled it:

- its own declaration;
- the prototype that returns it;
- the struct that holds it.[^instances]

### A C struct's `Self` prints as its header names it

Today the C struct symbol is spelled by the first impl collected (`c_struct_symbol`, [src/sema/collect_impls.cpp:25](../src/sema/collect_impls.cpp#L25)). That spelling may be a Cove typedef of another module (`a__Tm`), which a module's C no longer holds. It becomes `TagInfo::name` (`struct tm`, or `div_t` for a struct named only by a typedef). That name is valid in every module whose C declares the struct, which the tag table now guarantees.

### Unused imports follow the C file

`ImportUses` marks C names and tags through one function, `c_name_use(key)`:

| Use | Marks |
|---|---|
| a visible C name or tag | each import whose module exposes it: `word`, which now also reads `c_exported.tags` |
| a C name or tag that the module's C file declares but that is not visible (rows 5 to 9, `__` names included) | each import whose module reaches the module owning the header line that brought it (`find_in_c_file`, `reaches`) |
| a name the module's C file does not declare | nothing |

`all()` ([src/sema/unused_imports.cpp:215](../src/sema/unused_imports.cpp#L215)) and the `is_c_struct()` rule in `name` (line 155) are deleted. Three things are kept: `relied_on`'s two kept rules (the user's), the spelling rule for preprocessor and attribute words, and the existing gap that one import made redundant by another is not reported.[^unused]

### A copy's call into a module outside the closure keeps its include

A module's generic copies may call a function of a module its C file does not reach: a trait impl that a bound finds program-wide, or an instance's impl that replaces a generic's function. `copy_includes` ([src/backend/emit_c.cpp:693](../src/backend/emit_c.cpp#L693)) keeps including that module's header, as spec 8.5 says. This is the one place where a module's C holds more than its C file. It is recorded in `c-headers.md` beside the macro-collision gap (`## Non-Goals`), as part of it.[^foreign]

---

## Public API

```cpp
// src/program.h
/** One `import c` line of a module's C file, and the module whose line it is (spec 2.4). */
struct CHeaderLine {
    const Import *import = nullptr;
    const Module *module = nullptr;
};

// struct Module, after `tokens`:
/** Its index in Program::build_order: the import cycle it belongs to, or itself; set by finish_graph. */
size_t component = 0;

/** The `import c` lines of its C file in the order its generated C includes them (Program::c_headers). */
std::vector<CHeaderLine> c_file_lines;

/** The parse of its C file, in Program::c_contexts; null when that file is empty. Set by read_c_headers. */
const Context *c_context = nullptr;

/**
 * Its file-scope preprocessor lines that its `.c` prints at the top, in source order (find_hoisted_directives), and
 * the conditional block that stops them, null if none; set by name resolution (spec 2.4).
 */
std::vector<const DeclGroup *> hoisted;
const DeclGroup *kept_in_place = nullptr;

// struct Program:
/** Every parse of a module's C file, by its key (HeaderReader::context); filled by read_c_headers. */
std::map<std::string, Context> c_contexts;

/**
 * The components the modules of `component` import, other than itself, each once, in the order the modules and their
 * imports come: whose types headers its own includes (spec 2.4).
 */
std::vector<size_t> dependencies(size_t component) const;

/**
 * The `import c` lines of the C file of each module of `component`: depth first through `dependencies`, a component's
 * dependencies before its own lines, each header once, at its first line (spec 2.4). Replaces `c_headers()`.
 */
std::vector<CHeaderLine> c_headers(size_t component) const;
```

Removed: `Program::c_headers()`, and `Program::c_names` and `Program::c_type_names` (added by checked-names-and-calls).

```cpp
// src/sema/c_headers.h
struct CDeclarations {
    // … existing members, then:
    /** The tags with a name of their own these headers declare, as TagInfo::name spells them: `struct tm` (spec 2.4). */
    std::unordered_set<std::string> tags;
};

/** What one parse of a module's C file gave (HeaderReader::parse). Moved here from c_headers.cpp. */
struct Context {
    std::vector<CDeclarations> names;   // one per header line, then OWN_DEFINES and OWN_INCLUDES
    std::vector<CDeclarations> hidden;  // one per header line: what the files it brought first declare, which no
                                        // line makes visible (strict visibility only)
    std::vector<std::pair<size_t, size_t>> skipped;  // as Module::skipped

    /** The entry a cache line's index names: `names`, then `hidden` from names.size() on. */
    CDeclarations &entry(size_t index);
};

/** The entries a context has after its header lines, as offsets from their number; HIDDEN is gone. */
enum ExtraEntry : uint8_t { OWN_DEFINES, OWN_INCLUDES, EXTRA_ENTRIES };

/** Where a module's C file declares a name or a tag (find_in_c_file). */
struct CFileDeclaration {
    const CDeclarations *entry = nullptr;  // null when its C file does not declare it
    const CHeaderLine *line = nullptr;     // the header line that brought the declaring file; null for own lines
};

/**
 * `key`, a name or a tag as `struct tm`, in `module`'s C file: its own preprocessor lines' entries, then each header
 * line's names, then each line's hidden names (spec 2.4).
 */
CFileDeclaration find_in_c_file(const Module &module, const std::string &key);

/** True for a name C reserves (C23 7.1.3): one starting with `__`, or a tag whose name does, `struct __locale_struct`. */
bool is_reserved_c_name(const std::string &key);
```

```cpp
// src/program.h, NameProblem (added by checked-names-and-calls), three more values:
NotVisible,             // warning: the module's C file declares it, but it is not visible (rows 9, tags)
NotInCFile,             // error: a tag only other modules' C files declare
OwnLineInHeader,        // error: an own preprocessor line's name printed into C other modules read (row 2)
OwnLineInPlace,         // error: a name of an own line kept in place, printed before the module's code (row 2)
MacroReplacesName,      // error: a local, parameter or member spelled like a macro of the file's own `#define`

// NameFinding (added by checked-names-and-calls), after `problem`:
bool is_tag = false;                // the finding is about `struct X`, `union X` or `enum X`
TagKind tag_kind = TagKind::Struct;
bool in_type = false;               // OwnLineInHeader: in a type definition, not an exported declaration
```

```cpp
// src/parse/ast.h, Decl, after static_name:
/** Name resolution, for a function definition: its first use of a name its module's own preprocessor lines bring. */
Ident own_c_name;

// src/sema/collect.h: back to its form before checked-names-and-calls
explicit ModuleTypeOracle(const Module &module);

// src/sema/resolve.cpp: the Resolver takes the program, for its contexts and modules
Resolver(Module &module, Program &program, bool warn_c_names);

// src/backend/instances.h
/** Start a new generated file: forget the instances the previous one spelled. start_module calls it. */
void start_file();
/** The instances spelled since start_file, each once, in the order first spelled. */
const std::vector<TagInfo *> &file_structs() const;
```

---

## Internal Structure

**Generated files for the example above** (`geo` and `main` shown):

```c
// geo.types.cove.h
#ifndef geo__types__
#define geo__types__
#include "cove_types.h"
#include "shapes.types.cove.h"   // stddef.h, then shapes' types
#include "math.h"
struct geo__Circle;
… geo's type groups and the instances they spell, guarded, in TypeOrder's order …
#endif

// geo.cove.h
#ifndef geo__h__
#define geo__h__
#include "geo.types.cove.h"
… forward declarations and guarded definitions of the instances this header spells …
… declarations, copies (as today) …
#endif

// geo.c
#include "geo.cove.h"
#include "shapes.cove.h"          // copy_includes, as today
… the instances geo.c spells …
#line 3 "geo.cove"
#define SEGMENTS 32                 // Module::hoisted, in source order
… static declarations (which may use SEGMENTS), copy prototypes, code with the lines kept in place, copy definitions …
```

`main.types.cove.h` includes `geo.types.cove.h`, `log.types.cove.h` and `stdio.h`, in that order.

**`emit_program` in two phases.** Instances are found while printing, so files are printed first and completed after `TypeOrder` runs:

1. Print each module's header and `.c` into a `PendingFile`. That holds the text before the instance block, `file_structs()` at the end of printing the file, and the text after the block. In a header the block goes after its `#include` of the types header. In a `.c` it goes after the include lines, before the static declarations.
2. `TypeOrder(instances, types).compute(program)`, as today. `TypeDefinition` gains `const Module *module` (null for an instance).
3. Print each instance's definition once, in order: `start_file()`, `emit_instance_definition`, then keep the text and `file_structs()` as its own spelled list. That gives `InstanceDefinitions { order, text, spells }`.
4. Print each component's types header. Print its groups (`group_text`) in order into strings after `start_file()`. Take the needed set from `file_structs()`. Write the parts listed in `## Architecture Decisions`, emitting a group of the component or a needed instance at its place in the global order.
5. `cove_types.h`: banner, guard, `PRELUDE`, the hooks.
6. Complete each `PendingFile` with `InstanceDefinitions::block(spelled)`.

```cpp
/** A generated file whose instance definitions are known only once every module is printed. */
struct PendingFile {
    std::string head;                  // up to where the instance block goes
    std::vector<TagInfo *> spelled;    // Instances::file_structs() after printing the file
    std::string body;                  // the rest
};

/** Every instance's definition, printed once, and what each spells. */
struct InstanceDefinitions {
    std::vector<TagInfo *> order;                                  // TypeOrder's instances, in its order
    std::unordered_map<const TagInfo *, std::string> text;         // guarded definition
    std::unordered_map<const TagInfo *, std::vector<TagInfo *>> spells;

    /** `struct <name>;` for each instance `spelled` reaches through `spells`, then their definitions in order. */
    std::string block(const std::vector<TagInfo *> &spelled) const;
};
```

**Where `read_declaration` puts a cursor** (plan 1's table, with `HIDDEN` split per line and tags recorded):

| Cursor's file | Entry |
|---|---|
| a file that header lines reach (strict: through private files; else the first) | each such line's `names`; a tag with a name of its own also into its `tags` |
| a file no line makes visible, first brought by line `i` | `hidden[i]`, tags included; a macro no longer goes into `Program::c_macros` |
| own lines, an own `#include` (plan 1) | `OWN_DEFINES`, `OWN_INCLUDES`, tags included |
| none (built-in or command-line macro) | `Program::c_macros`, as today |

`Program::c_macros` keeps its meaning for `mock_refusal` and the checker's member rule ([src/sema/check_type.cpp:583](../src/sema/check_type.cpp#L583)): every macro of every context, built-in ones too. `read_c_headers` now fills it from every context's entries, `hidden` included. Today it fills it from the exports only (the loop at [src/sema/c_headers.cpp:1126](../src/sema/c_headers.cpp#L1126)), and that loop is replaced.

**The cache.** A name in `hidden[i]` is written with the entry index `names.size() + i`, and `Context::entry` reads it back. A tag is written as a line `ctag <entry> <TagInfo::name>`, the name read with `getline`. The cache key already digests the cove executable, so the new format invalidates old caches.

---

## Ordered Implementation Steps

1. **Components and the closure order.** In [src/modules/module_graph.cpp:395](../src/modules/module_graph.cpp#L395), `finish_graph` sets `Module::component` from `build_order`. Then:
    - Add `Program::dependencies` and `Program::c_headers(size_t)` beside `c_headers()` (line 405), and delete `c_headers()`.
    - Add `CHeaderLine` and the `Module` and `Program` members of `## Public API` to [src/program.h](../src/program.h).

    Check: `grep -n 'c_headers()' src/` finds nothing.

2. **Contexts per module C file** in [src/sema/c_headers.cpp](../src/sema/c_headers.cpp):
    - `HeaderReader::context` (line 757) takes its header lines from `_program.c_headers(module.component)`. `file_headers` (line 688) and `add_imported_modules` (line 573) are deleted. The key is empty only when that list is empty and the module has no preprocessor line.
    - `read_exports` (line 720) reads every module with a key, sets `module.c_file_lines` and `module.c_context` to the entry of `_program.c_contexts`, which replaces `_parsed`.
    - `Context` moves to `c_headers.h` with `hidden` and `entry`. `ExtraEntry` loses `HIDDEN`.

    Check: `grep -n 'HIDDEN\|_parsed\|file_headers' src/` finds nothing.

3. **Tags and hidden names per line.**
    - `read_declaration` (line 269) follows `## Internal Structure`'s table. For a struct, union or enum cursor, it adds `tag.name` to the entry's `tags` when `&tag == _types.find_c_tag(tag.kind, name)`.
    - `merge` (line 582) merges `tags`. `merge_reexported` (line 601) passes each tag for which `import.passes_on(tag)` holds, which only a whole re-export does.
    - The erase lambda of `drop_unlisted` (line 655) also erases from `tags`, so only the module's own lines' tags stay in `file`.
    - Add `find_in_c_file` and `is_reserved_c_name`.
    - `read_c_headers` fills `Program::c_macros` from every context and drops the loop at line 1126. The cache gets the `ctag` lines and the `hidden` entry indexes.

    Check: `cove check` twice on a scratch strict file with `import c "time.h"; struct tm t;` gives the same diagnostics from the cache (delete `cove-c-headers.cache` to compare).

4. **The type oracle and C typedef lookups.**
    - `ModuleTypeOracle::names_type` ([src/sema/collect.cpp:555](../src/sema/collect.cpp#L555)) uses `find_in_c_file(module, name).entry->names_type(name)` where plan 1 used `c_type_names`.
    - Plan 1's `add_program_names`, `Program::c_names` and `Program::c_type_names` are deleted.
    - `c_typedef_name` ([src/sema/lookup.cpp:335](../src/sema/lookup.cpp#L335)) falls back, for an unqualified name, to the entry `find_in_c_file` gives, so a hidden C typedef can head an impl, as a hidden name binds elsewhere.

    - Both `ModuleTypeOracle` constructions in `generate_c` ([src/main.cpp](../src/main.cpp)) pass only the module.

    Check: `grep -n 'c_type_names\|c_names' src/` finds only `c_macros` lines.

5. **The resolver.** In [src/sema/resolve.cpp](../src/sema/resolve.cpp):
    - The constructor (line 28) takes the program. `resolve_names` (line 1123) passes it.
    - Add `find_hoisted_directives(Module &)`, which `resolve_names` calls for each module before its `Resolver` runs. It fills `Module::hoisted` and `kept_in_place` by the rule above, telling the kinds of line apart with `directive_name`, which moves from `emit_c.cpp`. In the same walk it reports a second `#define` or an `#undef` of a name an earlier file-scope `#define` of the file defines, skipping lines `Module::is_skipped` gives.
    - Add `_printed`, set by `resolve_group` (line 57) from the group: `TypesHeader` for a type group, `Ahead` for the types of a `static` declaration, `ModuleHeader` for any other file-scope declaration and in `resolve_impl` and `resolve_trait`, `InPlace` around `resolve_initializer`, the `static_assert` condition, and in `resolve_function_body` (line 144).
    - In `check_bound` (added by checked-names-and-calls), add row 2 by `_printed` and `Module::hoisted`.
    - In `declare_local` (line 908), record `MacroReplacesName` for a local or parameter named like a macro of the module's `OWN_DEFINES`. Replace plan 1's row 7 by rows 8 and 9, as the table says, recording `NotVisible` for row 9.
    - When a name binds to an own-lines `CName` (`directive != 0`) inside a function body, set the function's `Decl::own_c_name` if it is empty (`resolve_function_body`, line 144, keeps the `Decl`).
    - Add `check_c_tag(const NamePath &, TagKind)`. Call it in `resolve_tag_reference` when `lookup_file_scope` gives no symbol for an unqualified name that `_scope.ambiguous_imports` does not hold. Call it in `resolve_impl` for `impl.target_is_tag` with a C struct symbol. "Declared by another module's C" means some entry of some `program.c_contexts` holds the tag.

    Check: `make`; the scratch file of step 3, with the `import c` line removed and `import std::libc::time;` moved into a second module that the first imports, warns about `struct tm`.

6. **Messages.** In `src/sema/names.cpp` (added by checked-names-and-calls), add `exposing_module(program, module, key)`, `file_name(path)`, and the new `NameProblem` messages and row 10's note, worded as `## Architecture Decisions` gives them. `NotVisible` is a warning, the others errors. Check: the diagnostics test of step 11.

7. **Copied bodies.** Add `Decl::own_c_name` ([src/parse/ast.h:368](../src/parse/ast.h#L368)). In `copy_blocker` ([src/sema/check_inline.cpp:33](../src/sema/check_inline.cpp#L33)), after the static name and under the same `exported`, return `{&function.own_c_name, "it uses '<name>', which this file's own preprocessor line brings"}`. In `Checker::find_member` ([src/sema/check_expr.cpp:817](../src/sema/check_expr.cpp#L817)) and the designator lookup ([src/sema/check_compose.cpp:398](../src/sema/check_compose.cpp#L398)), report a member name the module's `OWN_DEFINES` defines as a macro, with the `MacroReplacesName` message. Check: an exported `inline int size() { return SIZE; }` with `#define SIZE 4` reports `'inline' function 'size' is copied into the modules that call it, but it uses 'SIZE', which this file's own preprocessor line brings (spec 7.5)`.

8. **`Self` of a C struct.** In `resolve_impl_struct` ([src/sema/collect_impls.cpp:189](../src/sema/collect_impls.cpp#L189)), pass `c_struct->name` to `c_struct_symbol` in place of the first impl's spelling. Check: `grep -n 'sym->c_name : spelling' src/sema/collect_impls.cpp` finds nothing.

9. **Unused imports.** In [src/sema/unused_imports.cpp](../src/sema/unused_imports.cpp):
    - Add `c_name_use(key)` and `brought(key)` as `## Architecture Decisions` says. `word` (line 98) also reads `import.target->c_exported.tags`.
    - In `name` (line 134), a bare path with no symbol and no local is a C name and goes to `c_name_use(last)`. A Cove import's name keeps `word(last)`. The `is_c_struct()` branch and `all()` go.
    - In `walk`, a `TagDecl` with no symbol, no local and an unqualified name calls `c_name_use("<keyword> <name>")` (line 296). An impl head with `target_is_tag` does too (line 307).

    Check: `grep -n 'all()\|is_c_struct' src/sema/unused_imports.cpp` finds nothing.

10. **The backend.** In [src/backend/instances.h](../src/backend/instances.h) and `instances.cpp`, add `start_file` and `file_structs`. `register_instance` (line 109) appends a registered instance to the file's list once. `start_module` (line 63) calls `start_file`.

    In [src/backend/emit_c.cpp](../src/backend/emit_c.cpp):
    - Delete `hoisted_includes` (line 459); `directive_name` (line 444) moves to `src/sema/resolve.cpp` for `find_hoisted_directives`.
    - In `emit_module_source` (line 895), print `module.hoisted` after the instance block and before the static declarations, each after `sync` to its line and followed by `forget()`, as `emit_top_level_group` prints a directive (line 843). `emit_top_level_group` skips a group that `module.hoisted` holds.
    - Replace `emit_types_header` (line 494) by `emit_prelude_header` and `emit_component_header`.
    - Add `PendingFile`, `InstanceDefinitions`, `TypeDefinition::module` and the `emit_program` phases of `## Internal Structure`.
    - `emit_module_header` (line 751) includes its component's types header.
    - Plan 1's `c_file_prefix` takes its headers from `module.c_file_lines`.
    - Update `emit_program`'s doc comment in `emit_c.h`.

    Check: `cove emit` of `tests/run/generics/main.cove` into a scratch directory writes one `*.types.cove.h` per component, and `grep -c '#include "' cove_types.h` prints 0: the prelude's own includes use `<…>`, and no `import c` header is there.

11. **New tests.**
    - `tests/diagnostics/module_c_visibility/` holds the modules and headers of `## Expected Behaviour` and an `expected.txt` with every diagnostic row there. Write it by reading cove's output line by line against the rows, in the order cove prints them: name findings after resolution, then the checker's.
    - `tests/run/module_c_files/` holds the run rows.
    - `tests/project/test_module_c_files.sh` holds the project rows.
    - Add `import std::libc::time;` as the fourth line of `tests/diagnostics/unused_imports/main.cove` and `struct tm *t = nullptr;` in its `main`, keeping its `expected.txt`'s three findings (`## Expected Behaviour`).

12. **Existing tests whose expectations change**, each for the reason given:
    - `tests/diagnostics/c_header_visibility/main.cove:5`: `low_pt().nope` is now bound, so it gets the `NotVisible` warning and the member error. Update its comment and `expected.txt`.
    - `tests/diagnostics/c_header_strict/mid.cove` lines 8, 9 and 13, and `main.cove` lines 12–13: the names that were "no diagnostic" now warn and are typed. `size_t`'s warning names a system file, so replace `main.cove`'s `size_t` lines by a use of `deep_value()`, which the test's own `deep.h` declares, keeping the test machine-independent.
    - `tests/project/test_c_visibility.sh`: strict mode now warns that `inner_make` is not visible and types it. Rewrite each "no Cove type" step to call `inner_make();` without `.nope` and to check for the warning in strict mode and its absence in transitive mode.
    - `tests/project/test_generics.sh` lines 16–17, 40 and 58, `test_builtin_impls.sh:31` and `test_vector_types.sh:22` grep `cove_types.h` for definitions. Make them grep the file that now holds each:
        - instances: the `.c` or module header that spells them (`main.c`, `other.c`, `names.cove.h`), with `grep -c` counting one definition per file;
        - Cove typedefs: `main.types.cove.h`;
        - `COVE_VECTOR_TEST`: still `cove_types.h`.
13. **lib/std, the documents and the rest of the suite.** Run `make test` through the guarded wrapper, once. Every new `is not visible here` warning and every new error is one of two kinds:
    - A file that uses a name its imports do not bring, which this plan exists to find. Fix that file by adding the import the warning names: in `lib/std`, the direct `std::libc::<topic>` import, or a pass-on in the style of `memory.md`. List the file in `## Implementation Notes`.
    - A case this plan's rows get wrong. Stop and report it, without adding a rule.

    Then search the output of the run tests and `tests/std` for `is not visible here`, which does not fail them, and fix those too. `docs`' whole-file examples build with `-Werror`, so a warning there fails the suite.
14. **Documents**, as `## Documentation Impact` lists them.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/program.h`, `src/modules/module_graph.cpp` |
| Modify | `src/sema/c_headers.h`, `src/sema/c_headers.cpp` |
| Modify | `src/sema/collect.h`, `src/sema/collect.cpp`, `src/sema/lookup.cpp`, `src/sema/collect_impls.cpp` |
| Modify | `src/sema/resolve.cpp`, `src/sema/names.cpp`, `src/parse/ast.h`, `src/sema/check_inline.cpp`, `src/sema/check_expr.cpp`, `src/sema/check_compose.cpp` |
| Modify | `src/sema/unused_imports.cpp` |
| Modify | `src/backend/instances.h`, `src/backend/instances.cpp`, `src/backend/emit_c.h`, `src/backend/emit_c.cpp` |
| Modify | `src/main.cpp` (the two `ModuleTypeOracle` constructions) |
| Create | `tests/diagnostics/module_c_visibility/` (`main.cove`, `low.cove`, `mid.cove`, `far.cove`, `pass.cove`, `list.cove`, `lister.cove`, `own.cove`, `alone.cove`, `low.h`, `low_part.h`, `expected.txt`) |
| Create | `tests/run/module_c_files/` (`main.cove`, `a.cove`, `a.h`, `b.cove`, `x.cove`, `w.cove`, `expected.txt`) |
| Create | `tests/project/test_module_c_files.sh` |
| Modify | `tests/diagnostics/unused_imports/main.cove` (its `expected.txt` keeps its lines, columns rechecked) |
| Modify | `tests/diagnostics/c_header_visibility/main.cove`, `expected.txt`; `tests/diagnostics/c_header_strict/main.cove`, `mid.cove`, `expected.txt` |
| Modify | `tests/project/test_c_visibility.sh`, `test_generics.sh`, `test_builtin_impls.sh`, `test_vector_types.sh` |
| Modify | files of `lib/std`, `tests/` and `docs/` that step 13 finds |
| Modify | `docs/spec.md`, `docs/rationale.md`, `docs/from-c.md`, `docs/tour.md`, `docs/build.md`, `docs/editors.md`, `docs/std/libc.md` |
| Modify | `ARCHITECTURE.md`, `CLAUDE.md` |
| Modify | `.agents/ssot/README.md`, `c-headers.md`, `unused-imports.md`, `impls-and-traits.md`, `generics.md`, `tests.md`, `preprocessor.md`, `line-mapping.md`, `checked-names.md` |

---

## Expected Behaviour

The diagnostics test is a strict source-root program:

- `low.h`, guarded, includes `low_part.h` (a public name, so not private) and declares the following:
    - `struct low_pt { int x; };` and `typedef struct low_pt low_pt_t;`;
    - `struct low_box { struct low_inner { int y; } inner; };`;
    - `struct low_opaque;`, `union low_u { int a; };`, `enum low_e { LOW_A };` and `struct __low_reserved { int z; };`;
    - `int low_value(void);` and `#define LOW_LIMIT 3`.
- `low_part.h` declares `struct part_s { int p; };` and `int part_value(void);`.
- The modules:
    - `low.cove`: `import c "low.h";`
    - `mid.cove`: `import low;`
    - `far.cove`: `import mid;`
    - `pass.cove`: `export import low;`
    - `list.cove`: `export import low { low_pt_t };`
    - `lister.cove`: `import list;`
    - `own.cove`: `import c "low.h";`, `#define OWN_SIZE 4`, and further down `#ifdef OWN_BIG` `#define OWN_LEN 64` `#else` `#define OWN_LEN 16` `#endif`; near its end `#if 1` `int extra() { return 1; }` `#endif`, then `#define OWN_LATE 2` and `#undef OWN_SIZE`
    - `alone.cove`: imports nothing
    - `main.cove` imports all of them.

| Code | Where | Result | Test |
|---|---|---|---|
| `struct low_pt *p; int v = low_value();` | `mid` | no diagnostic: visible through the direct import | diagnostics |
| `low_value().nope;` | `far` | warning `'low_value' is not visible here; module 'low' exposes it: import it (spec 2.2)`, then the error that `.nope` needs a struct, on `int` | diagnostics |
| `struct low_pt *p;` | `far` | warning `'struct low_pt' is not visible here; module 'low' exposes it: import it (spec 2.2)` | diagnostics |
| `impl struct low_pt { int get() const { return self.x; } }` | `far` | the same warning, at the head; the impl works | diagnostics |
| `struct Holder { compose struct low_pt base; }` | `far` | the same warning | diagnostics |
| `struct low_pt *p; struct low_inner i;` | `main` (through `pass`) | no diagnostic | diagnostics |
| `low_pt_t *t;` | `lister` | no diagnostic: the list passes the typedef | diagnostics |
| `struct low_pt *q;` | `lister` | warning `'struct low_pt' is not visible here; module 'low' exposes it: import it (spec 2.2)`: a list passes no tag | diagnostics |
| `struct low_inner i; union low_u u; enum low_e e; struct low_opaque *o;` | `own` | no diagnostic: nested, union, enum and incomplete tags are visible | diagnostics |
| `struct __low_reserved *r;` | `own` | no diagnostic: a reserved tag passes to C | diagnostics |
| `part_value().nope;` | `own` | warning `'part_value' is not visible here: 'low_part.h' declares it, which 'low.h' includes but does not make visible (spec 2.4)`, then the member error on `int` | diagnostics |
| `struct part_s *s;` | `own` | warning `'struct part_s' is not visible here: 'low_part.h' declares it, which 'low.h' includes but does not make visible (spec 2.4)` | diagnostics |
| `static int buf[OWN_SIZE];`, `static int sum(int v[OWN_SIZE]) { return v[0]; }`, `static int table[] = { OWN_SIZE };`, `int size() { return OWN_SIZE; }` | `own` | no diagnostic: the `#define` moves to the top of `own.c` | diagnostics |
| `static int len_buf[OWN_LEN];` | `own` | no diagnostic: the preprocessor-only `#ifdef` block moves whole | diagnostics |
| `struct Buf { char data[OWN_SIZE]; }`, `enum Counts { OWN_COUNT = OWN_SIZE };` | `own` | error, once each: `'OWN_SIZE' comes from this file's preprocessor line on line <n>, which the modules that import this one do not see, but Cove prints this type into the header they include; take 'OWN_SIZE' from an 'import c' header (spec 2.4)` | diagnostics |
| `int total(int v[OWN_SIZE]);` | `own` | error `'OWN_SIZE' comes from this file's preprocessor line on line <n>, which the modules that import this one do not see, but Cove prints this declaration into the header they include; make it 'static', or take 'OWN_SIZE' from an 'import c' header (spec 2.4)` | diagnostics |
| `inline int isize() { return OWN_SIZE; }` | `own` | error `'inline' function 'isize' is copied into the modules that call it, but it uses 'OWN_SIZE', which this file's own preprocessor line brings (spec 7.5)` | diagnostics |
| `void clash() { int OWN_SIZE = 1; (void)OWN_SIZE; }` | `own` | error `'OWN_SIZE' cannot be a local, a parameter or a member name in this file: its '#define' on line <n> replaces it in the generated C (spec 2.4)` | diagnostics |
| `static int late[OWN_LATE];`, below the `#if 1` block | `own` | error `'OWN_LATE' comes from this file's preprocessor line on line <n>, which stays in place below the '#if' on line <m> that holds Cove code, but Cove prints this declaration before the module's code; move the line above that '#if' (spec 2.4)` | diagnostics |
| `#undef OWN_SIZE` | `own` | error `'OWN_SIZE' is undefined on line <n>, but Cove prints a file's preprocessor lines at file scope before its code, so each macro of the file has one meaning in it; give one of them another name (spec 2.4)` | diagnostics |
| `struct low_pt *q;` | `alone` | error `'struct low_pt' is not declared in this module's C; module 'low' exposes it: import it (spec 2.4)` | diagnostics |
| `struct nowhere *n;` | `alone` | no diagnostic: no header declares it | diagnostics |
| `int k = low_value();` | `alone` | error `'low_value' is not declared (spec 2.4)` with note `'low_value' is a C name that module 'low' exposes: import it (spec 2.2)` (the probe answers "unknown") | diagnostics |
| `a.h` defines `VALUE 1`; `a.cove` returns `VALUE`, and holds `#define LEN 3`, `static int buf[LEN] = { 1, 2, 3 };`, `static int sum(const int v[LEN]) { return v[0] + v[1] + v[2]; }` and `int total() { return sum(buf); }`; `b.cove` declares a local `int VALUE = 2;` and returns it; `main` prints `a::value()`, `b::value()` and `a::total()` | run | prints `1 2 6` with the strict C flags: `a.h`'s macro is not in `b`'s C, and `LEN` is defined above `buf`'s and `sum`'s forward declarations | run |
| `x.cove`: `import c "time.h"; typedef struct tm Tm; impl Tm { int year() const { return self.tm_year + 1900; } }`; `w.cove`: `import c "time.h"; impl struct tm { Self copy() const { return *self; } int month() const { return self.tm_mon; } }`; `main` imports `x` before `w` and calls both | run | builds with the strict C flags: `Self` in `w` prints `struct tm`, not `x__Tm` | run |
| a code-under-test module with a local `int quiet = 0; return quiet;`, and a test file that imports `c "testcfg.h"`, which defines `quiet` as `1` | project | `cove test` passes: the test header is not in the code under test's C | project |
| the fixture plus `solo.cove`, which only `main` imports and which holds a struct; edit the struct | project | `rebuilt` gives `main.o` only, not `net__greet.o` | project |
| `import std::libc::time;` and `struct tm *t = nullptr;` added to `tests/diagnostics/unused_imports/main.cove` | unused imports | the three existing findings stay (`math` is still unused, where a C tag used to keep every import), and `time` is not reported | diagnostics (`unused_imports`) |
| a strict module importing only `stdio.h` that uses `size_t` | | warning naming the file that declares `size_t`, and `size_t` is typed | manual |
| `cove emit` of a multi-module program | | each module's `.c` reaches only its C file's headers (`gcc -E -H` lists them) | manual |

---

## Verification

- `make` builds, with clang-tidy as the gate. `make test` through the guarded wrapper passes with the tests above, and with step 13's fixes.
- `grep -n 'hoisted_includes\|c_type_names\|c_names\b\|file_headers\|HIDDEN' src/` finds nothing. `grep -n 'all()' src/sema/unused_imports.cpp` finds nothing.
- `grep -c '#include "' build/debug/c/cove_types.h` after a project build prints 0.
- In VS Code, a name from a module two imports away shows the warning, and its hover shows its type (manual).
- Size: `git diff -U0 main -- src/ | grep -E '^[+-]' | grep -vE '^(\+\+\+|---)' | grep -vE '^[+-]\s*($|//|/\*|\*)'` lists the counted lines. The `+` lines minus the `-` lines must stay at or below 340, measured against plan 1's merged tree.

---

## Documentation Impact

- `docs/spec.md`:
    - 2.4, first bullet, after plan 1's rule for names nothing declares: a module's generated C includes the headers of the modules it imports, directly or not, and its own, and no other module's.
    - 2.4: a C name or tag that this C declares but the module cannot see is used as declared, typed, with a warning naming the module to import or the header that brings it. A name or tag starting with `__` gets none.
    - 2.4: `struct X` naming a tag that only other modules' C declares is an error. A tag no header declares is a new incomplete type, as in C. A re-export with a list passes on no tag.
    - 2.4, the `#include` bullet: a file's preprocessor lines at file scope, up to the first `#if` block that holds Cove code, are printed in source order at the top of the module's `.c`, before its declarations. So a name they bring may be used in the module's static declarations, initializers and bodies, from its line on. It is an error in a type definition, an exported declaration or an impl's or trait's signature, which the module's importers read, and in an exported `inline` or generic body (7.5, 8.4). A name of a line below that `#if` block is an error in a static declaration's type too. A file may not `#define` a name again or `#undef` it at file scope after its own `#define`, nor use the name as a local, a parameter or a member name.
    - 3.7: "`impl struct tm` names it by its tag, which a header of the module's C file must declare (2.4)"; `Self` prints as the header names the struct.
    - 5.1: the same for `compose struct X`.
    - 7.4: line 661's last sentence becomes the per-cycle types header and `cove_types.h`'s prelude; line 676 names where instances are defined.
    - 7.9 (line 865), 7.10 (line 889) and 7.11 (line 974): "the types header" becomes `cove_types.h`.
    - 8.5 (line 1097): an instance is defined, guarded, in each generated file that spells it, so a new instance compiles only the modules that use it.
- `docs/rationale.md`:
    - The C headers section (lines 395–417): Why gains "each module's C holds its own headers only, so a header's macros reach the modules that import it"; Cost gains one parse per distinct module C file when the cache is cold, and fewer recompiles; Not chosen gains the single shared header.
    - The generics Cost (line 747), the 128-bit (line 587) and vector (line 637) comments, and the instance example (line 695).
- `docs/from-c.md`: line 64 (a name two imports away now warns), line 74 (each module header includes its cycle's types header, so a C file can include one module header alone), line 105 (where instances are).
- `docs/tour.md`, line 437: the warning for a name a module cannot see.
- `docs/build.md`:
    - Line 100 (`c_visibility`): with strict, a name the header does not make visible warns.
    - Line 112 (unused imports): the "C struct tag keeps every import" sentence becomes the exact rule.
    - Line 620 (incremental): a type change recompiles the modules whose C includes its types header.
    - Line 628 (the cache): a parse per distinct module C file.
- `docs/editors.md`, line 262: drop "a file that names a C struct tag … shows no unused import".
- `docs/std/libc.md`, lines 13–15: "included through `cove_types.h`" becomes "through the module's types header".
- `ARCHITECTURE.md`:
    - Item 1: `Module::component`, `dependencies`, `c_headers(k)`.
    - Item 3: rows 2, 8, 9, `check_c_tag`, `find_hoisted_directives` and `Module::hoisted`, `_printed`, `MacroReplacesName`, `own_c_name`, `Self` as `TagInfo::name`.
    - Item 4: the unused-imports paragraph and `copy_blocker`.
    - Item 5: the file layout, `PendingFile`, `InstanceDefinitions`, `cove_types.h`'s prelude, the hoisted lines at the top of a `.c`.
    - Item 6: per-module contexts in `Program::c_contexts`, `hidden`, `tags`, `find_in_c_file`, `c_macros`.
- `CLAUDE.md`, stage 5: "plus a types header per import cycle and the shared prelude `cove_types.h`".
- `.agents/ssot`:
    - `c-headers.md`: this plan's user decision and plan choices. In its gaps, the first bullet becomes the macro-collision gap of `## Non-Goals`; the transitive and private-file gaps now warn instead of staying silent; the cache gap adds one context per module C file.
    - `unused-imports.md`: the C-tag and `__func__` gap clauses go.
    - `impls-and-traits.md`, line 25: `Self` spelling.
    - `generics.md` and the README line: instances in the files that spell them; the recompile gap goes.
    - `tests.md`: the header-reach clause goes.
    - `preprocessor.md`: the type-definition half becomes the Cove error; the plan's choices for file-scope lines (moved to the top up to the first `#if` block with Cove code, one meaning per macro, no local named like one) are recorded there.
    - `line-mapping.md`: the hooks at the end of `cove_types.h`.
    - `checked-names.md`: row 7's replacement.

---

## Potential Challenges

- **Cold-cache cost.** More contexts are parsed when the cache misses: about one small libclang parse per std module that has none today. `build.md`'s cache section says so; the cache keeps warm runs as they are.
- **Diagnostic order.** Name findings print before the checker's errors (plan 1). Expected files follow cove's order, never a sorted one.
- **Unguarded headers** such as `assert.h` appear once per closure, as libclang read them. Never `#include` a header in a types header that a dependency already holds.
- **`-Wredundant-decls`** does not apply to tag forward declarations, so repeated `struct X;` lines in one translation unit stay clean under `tests/run.sh`'s flags.
- **Plan 1's tests** (`tests/run/preprocessor_names`, `tests/diagnostics/checked_names`) may use an own macro in a file-scope declaration's type. In a `static` declaration it now compiles. In an exported declaration or a type, row 2 rejects it by design: make that declaration `static`, or move the use into a body. A test that names a local like one of its own `#define`s now gets `MacroReplacesName`.
- **`tests/project/test_generics.sh:19`** checks that `#define SEVEN 7` follows its `#line 4`. The hoisted line still prints after its `sync`, so the check holds at its new place.
- **A hidden name now typed** may produce new must-use warnings or auto-deref in existing code. Each is information the developer lacked. Step 13 treats it as a finding, not as a rule to add.

---

## Critical Files

- [src/backend/emit_c.cpp](../src/backend/emit_c.cpp): `emit_types_header`, `TypeOrder`, `emit_module_header`, `emit_module_source`, `copy_includes`, `emit_program`. The precedent for the types header's order is `emit_types_header` with `Program::c_headers()`.
- [src/backend/instances.cpp](../src/backend/instances.cpp): `register_instance`, `start_module`.
- [src/sema/c_headers.cpp](../src/sema/c_headers.cpp): `context`, `file_headers`, `read_declaration`, `read_exports`, `merge_reexported`, `drop_unlisted`, the cache, `read_c_headers`.
- [src/sema/resolve.cpp](../src/sema/resolve.cpp): `resolve_group`, `resolve_impl`, `resolve_function_body`, `resolve_tag_reference`; and plan 1's `check_bound`.
- [src/sema/unused_imports.cpp](../src/sema/unused_imports.cpp): `word`, `name`, `walk`, `reaches`.
- [src/sema/check_inline.cpp](../src/sema/check_inline.cpp): `copy_blocker`, the precedent for copied bodies.
- [src/modules/module_graph.cpp](../src/modules/module_graph.cpp): `BuildOrder`, `finish_graph`, `Program::c_headers`.
- `plans/checked-names-and-calls.md`, whose model this plan builds on: `Context`, `check_bound`, `report_names`, `probe_c_names`, `c_file_prefix`.

---

## Non-Goals

- **Macro collisions.** A Cove identifier that the module's C file defines as a macro, visible or not, is still replaced by the C preprocessor. Examples are a local, a parameter, a label, or a Cove struct's field where an importer's C defines it. So is one in a copy's body, whose C is the using module's and, for a call into a module outside its closure, that module's too. Most such cases fail in the C compiler, and the rest are silent. Reporting them needs, for every printed identifier, the macros of every translation unit that includes it. That is a plan of its own, recommended next. It is recorded in `c-headers.md` as the one remaining gap of per-module C.
- **Declarations libclang sees but the configured C compiler does not**, for names that bind (plan 1's challenge). The build's C compiler reports them.
- **`#if` around Cove declarations, types of function-like macros, `_Complex` and `_BitInt`**: `unseen-c-types`.
- **Editor work**: a hover that says a name is not visible, completion of tags after `struct`, and a quick fix that adds the import a warning names: `editor-accuracy`. The index already gets hidden names' targets from their binding.
- **Strict visibility's private-file convention** (glibc's `ENOENT` in `asm-generic/errno-base.h`) stays as the spec defines it. Such a name now warns, naming the file, instead of staying silent.
- **A per-module member-macro rule** in the checker: `Program::c_macros` stays program-wide. That leaves a C struct member that only another module's C defines as a macro unchecked, and the C compiler checks it.

---

## Notes

[^budget]: Estimate in code lines, added and removed:
    - `module_graph.cpp`: components, `dependencies`, `c_headers(k)`, +35 −14;
    - `program.h`: +10 −3;
    - `c_headers.h`: +8;
    - `c_headers.cpp`: +63 −42. Added: the context from `c_headers(k)` 4, tags and hidden per line 10, `merge`/`merge_reexported`/`drop_unlisted` 7, the cache 10, contexts in `Program` and the module pointers 10, `find_in_c_file` and `is_reserved_c_name` 22. Removed: `file_headers`, `add_imported_modules`, plan 1's `add_program_names` and the macro loop;
    - the oracle and `c_typedef_name`: +7 −3;
    - `resolve.cpp`: +96 −5. Added: `_printed` 10, rows 2, 8 and 9 21, `own_c_name` 3, `check_c_tag` 16, calls and constructor 8, `find_hoisted_directives` with the redefinition check and `directive_name` 34, `declare_local`'s check 4;
    - the checker's member and designator checks: +6;
    - `names.cpp`: +66. Added: messages 42, `exposing_module` 14, `file_name` 3, the note 7;
    - `check_inline.cpp` and `ast.h`: +4; `collect_impls.cpp`: +1 −1;
    - `unused_imports.cpp`: +26 −8;
    - `instances`: +12;
    - `emit_c.cpp`: +154 −87. Added: prelude header 14, component header 40, `PendingFile` and `InstanceDefinitions` 45, `TypeOrder` 6, module files 13, the hoisted lines 6, `emit_program` 30. Removed: `hoisted_includes` and `directive_name` 32 (`directive_name` moves to `resolve.cpp`), `emit_types_header` 40, `emit_program`'s single header 10, plan 1's `c_file_prefix` lines 5.

    About 488 added and 163 removed, 325 net. Each piece is information a decision needs, or a file it must write. Without per-module contexts, hidden names and tags could not be told from missing ones. Without the per-line `hidden` entries, the unused-imports pass could not tell which import brings a name. Without per-file instances, a module's C would need headers outside its C file.

[^why-backend]: The four symptoms in `## Overview` share one cause: the generated C of every module includes every header, while the frontend reads each module's headers apart. Checking each symptom in the frontend alone would leave the C compiler seeing declarations and macros the frontend did not, so a rule per symptom would never be exact. Making the generated C equal to what was read lets one lookup, `find_in_c_file`, answer all of them. Rejected alternative: one shared `cove_types.h` whose definitions are wrapped in `#if` per component, selected by macros each `.c` defines. It keeps one file but still needs the per-module header list before it, and it makes every translation unit read every definition.

[^types-header]: Import cycles are why the types were in one header: definitions of two modules that use each other's types by value need one order. A component holds exactly such a cycle, so one header per component keeps that guarantee, and `TypeOrder`'s global order stays valid inside each, since a group can only use by value a type of its own component or of one below it. `cove_types.h` keeps its name, so the header cache's place, the mocks and the documents that name it keep working; what it holds needs no header. Rejected alternative: per-module headers that include each other, which cannot order types across a cycle (the reason given in `emit_c.h` today).

[^parse-cost]: The names in a module's C file can only be known exactly from a parse of that file. Taking the union of the contexts of its imports would miss what a header declares only after a macro of another branch defines a condition, and would mistake an include-guard collision. Most modules share a key (a source-root module that imports only std modules shares its closure with any other that imports the same ones), and the header cache keeps every parse, so the cost is paid when headers change. About 10 to 40 ms per new context when it is.

[^hidden-warning]: Rejected alternatives:
    - An error: strict visibility's private-file rule is a naming convention, so names such as glibc's `ENOENT` after `import c "errno.h"` would become false errors on code that compiles.
    - Leaving hidden names unbound with a warning: the checker would then type them unknown, so `.` and must-use would give wrong answers on a name whose declaration Cove has read.

    `__` names are left out because spec 2.4 already makes them pass to C on purpose (user decision, 2026-11-14).

[^tag-lists]: Lists name identifiers, and `{ struct tm }` would need new syntax for the rare re-export of a tag alone. A module re-exporting with a list leaves its importers the warning, which names the module to import. Tags starting with `__` follow `__` names: never visible, used without a diagnostic where the module's C declares them.

[^file-name]: The file is named by its last path component, `deep.h` or `errno-base.h`, because libclang names system files by absolute paths that differ between machines, and messages that tests compare must not. The header line beside it says where it comes from. Rejected alternative: suggesting `import c "<file>"`, which is wrong when the file is a private part of a header, such as `struct_tm.h`.

[^hoist]: A file-scope `#define` is C compatibility, and C programmers write `static int buf[N];` and `static int sum(int v[N])` constantly. They fail today only because Cove prints forward declarations at the top of the `.c`, above the line. Moving the lines up gives every use the `.c` alone needs C's meaning. Uses in what importers read stay errors, since a macro never crosses module boundaries (spec 2.4).
    Rejected alternatives:
    - printing each static forward declaration at its source position between the lines: Cove declarations are order-free (spec 2.3), so a body may call a function declared below it, and every forward declaration must come before all the code;
    - copying the lines to the top and keeping them in place too: a second `#define` with another value is a C diagnostic, and an unguarded `#include` would be read twice;
    - rejecting an own macro in every declaration's type: it rejects valid C for no reason the `.c` has.

    Stopping at the first `#if` block that holds Cove code keeps every preprocessor line in its source order relative to the others. So an `#ifdef` below it still sees the macros it saw in C. The two new errors exist because moving the lines up removes the positions a macro had: one meaning per macro, and no Cove name the macro would now also replace above its line. Both are rare in C-compatible code and exact to report.

[^instances]: An instance's definition needs its arguments' types and the generic's own types complete. Any file that spells it names those types, so its module reaches their modules. No single existing header reaches both, for example when `std::vec` and `geo` are unrelated. Repeated identical definitions of one tag in several translation units are one C type across them (C23 6.2.7). Printing each definition once and reusing the text keeps them identical. `Instances::spelled_type`, `name_text` and `copy_name` already register every spelling, so per-file tracking adds no new place where printing must report.

[^unused]: Today a C tag, a name left to C and an impl on a C struct each keep every import (`all()`), because the pass cannot tell which import brings the declaration. The per-line `hidden` entries and `find_in_c_file` record exactly that, so each use marks only the imports whose module reaches the header line that brought it. Removing every one of those imports would remove the declaration from the module's C. A visible name keeps `word`'s rule, by the import whose module exposes it.

[^foreign]: These modules are found only while the backend prints copies, after the headers are read, so the module's parse cannot include them. Printing their functions' prototypes from semantic types would avoid the include for non-generic callees, but not for a replaced generic function, whose copy body needs that module's declarations, nor for results structs. The include stays, as today. The only inaccuracy it can cause is a macro of that module's headers replacing a Cove identifier, which is the macro-collision gap.

## Implementation Notes

1. **Hoisting also stops at a preprocessor line inside a body** (deviation, my choice pending the user's review). The plan stops `find_hoisted_directives` at the first conditional block that holds Cove code and claims that keeps every preprocessor line in its order, but a line inside a function, struct, impl or trait body is no file-scope group: moving `#define X` above a body's `#ifdef X`, or above a body's `#define`/`#undef`, would change what that line sees, silently. The walk now also stops at the first line inside a body that is not a `#pragma` or `#line` (found from `Module::tokens`, since no file-scope group holds it). So `Module::kept_in_place` is a `const Token *`, not a `DeclGroup *`, and the OwnLineInPlace message says `below the '#ifdef' on line N inside Cove code` for such a line and `that holds Cove code` for a file-scope block. A file whose body has a conditional above a file-scope `#define` that a `static` type uses gets the row-2 error with the fix "move the line above", rather than reordered C. So does a `static` whose type uses a name of a file-scope `#include` written after such a body, which compiled before this branch, when the include went into `cove_types.h`.
2. **The second-definition error only among hoisted lines** (deviation, my choice pending the user's review). The plan makes any later file-scope `#define` or `#undef` of a name an earlier one defines an error. When the later line stays in place (after the stop), C's order is kept and the program means what it says, so the error would be false on valid code. It now applies when the later line is hoisted (the earlier one then is too). The diagnostics test's `#undef OWN_SIZE` moved above the `#if 1` block accordingly.
3. **`MacroReplacesName` for a local is a finding with its `Ident`** (`NameFinding::local`, as a local has no `NamePath`), reported by `report_names`; the checker reports a member name directly (`report_replaced_name`). The rule is exact for an in-place `#define`: it applies only after its line (`replacing_define`); the plan said "anywhere in the file".
4. **Preprocessor-line errors do not stop type checking**: `resolve_names` runs `find_hoisted_directives` for every module before it counts errors, so the redefinition error does not hide the rest of the module's diagnostics (needed for the diagnostics test to hold every row, as the plan's Expected Behaviour assumes).
5. **Tags carry their directive** (`CDeclarations::tags` is a map to `CName::directive`, cached as `ctag <entry> <directive> <name>`), so plan 1's row 1 and this plan's row 2 apply to a tag an own `#include` brings exactly as to a name (`own_line_problem` serves both). The plan's `std::unordered_set` could not tell an own-line tag from a header's.
6. **An unqualified impl head that names a C typedef** goes through `bind_c_name` and `check_bound` (`resolve_impl`), so `impl low_pt_t` two imports away warns like any hidden name, and unused imports mark it through `c_name_use` (a path bound to a C name goes there). The plan let `c_typedef_name` find a hidden typedef but gave the head no warning. Covered by far.cove's last impl.
7. **`Instances::type_parameter_text` registers the argument's instances**: a generic struct's member of type `T`, printed for `Pair<int, Pair<int, double>>`, spells `Pair<int, double>` through it, which `file_structs` must hold for the instance's definition to define it first (tests/project/test_generics.sh). The plan expected no new registration point.
8. **`exposing_module`'s fallback walks build order**, not `Program::modules`, so a module low in the graph is named before one that imports this module (the entry module came first, so `mid` was told to import `main`).
9. **Smaller choices**: `directive_name` moved to the lexer, beside `is_include_directive`, since `names.cpp` uses it too; `c_struct_symbol` lost its spelling parameter, the spelling being `TagInfo::name`; `report_redefined_macro` and `replacing_define` live in `names.cpp` with the other messages; `InstanceDefinitions` prints itself in its constructor.
10. **Tests the plan did not list whose expectations changed**, each because a hidden name is now typed with a warning or an import is judged exactly: tests/diagnostics/c_header_macros and reexport_unlisted_c (the warning, and the member error or must-use warning a typed name now gets), checked_names (`size_t` in geo warns), tests/project/test_c_header_cache.sh (strict vs transitive told apart by the warning, as both now type `other_get`), test_index.sh (`import more` beside a C tag is now reported), test_mocks.sh (`strlen` in a test file whose C holds it through `std::test` is typed and mockable, with the warning, instead of "Cove sees no C function"). The project test's edit of `solo` rebuilds `main.o` and `solo.o` (solo has code), not `net__greet.o`.
11. **The gap of checked-names-and-calls** (a file-scope `#include` inside `#if` that relies on earlier Cove declarations stops the build) is not closed: libclang reads the module's own lines without any Cove declaration, which exist only once the C is printed, and hoisting moves such a block only to the top of the `.c`, after the module header, which libclang does not read either. Recorded beside it in c-headers.md.
12. **New gaps recorded**: in c-headers.md, the macro-collision gap of `## Non-Goals` with the foreign copy includes, and a reached `static` (test builds) whose type uses an own macro, which its module header declares; in line-mapping.md, a module header's declarations after its instance block map to the instance's line.
13. **Step 13's findings**: the suite's run tests used three names their imports do not bring, now imported: tests/run/defer/lib.cove and named_varargs/lib.cove call `vprintf` (`import std::libc::io as stdio;`), unknown_types uses `NULL` (`import c "stddef.h";`). `lib/std`, `tests/std` (`cove check --tests`) and the documents' examples gave no warning, and no case the rows get wrong turned up.
14. **Size** (overrun, pending the user's decision): `src/` grows by 513 code lines net (809 added, 296 removed, after the audit's fixes and item 18, by `## Verification`'s formula, against the start point 34ed54f) against the budget of 340. The excess is in the resolver, `resolve.cpp` +187 net against about 91 (`find_hoisted_directives` with the body-line stop and its own `hoist`, `own_line_problem` shared by names and tags, `check_c_tag` with `declared_in_some_c_file`, the impl heads), and in the messages, `names.cpp` +124 net against about 66 (`where_to_find`, `own_line_message` with its two kinds of kept line, `replacing_define`); the backend is on its estimate (`emit_c.cpp` +65 net) and `c_headers.cpp` shrinks by 5. Every line serves the plan's design or a deviation recorded here.
15. **Manual checks**: `gcc -E -H` over the `cove emit` of tests/run/module_c_files shows `a.c` reaching `a.types.cove.h`, `cove_types.h` and `a.h`, and `b.c` reaching no `a.h`; `cove_types.h` holds no `#include "`. The VS Code hover on a hidden name was not checked here (no editor in this run); the index takes the name's target from its binding, which `check_bound` now sets.
16. **Audit round 1 fixes**, each with the rule it changes and who reads it:
    - A hoisted `#undef` is an error only when an earlier hoisted `#define` of the file defines its name, and only a `#define` enters that set (`hoist`). Invariant: the redefinition error marks exactly a hoisted line that changes a meaning a hoisted `#define` of the file gave; `#undef NDEBUG` or `#undef MIN` then `#define MIN` are valid. Reader: `report_redefined_macro`, only from `hoist`. accept.cove pins it.
    - `replacing_define` skips a function-like macro, which replaces only a name followed by `(`. Readers: `declare_local`'s finding and the checker's member and designator checks; accept.cove's local `twice` pins the skip at a declaration; own.cove's `Named` rows, with an object-like macro, pin the member and designator checks.
    - `check_destructuring_assignment` erases only the finding of a `_` target; it erased every finding with a null path, the `MacroReplacesName` ones (Note 3). Invariant: a finding goes only with the `_` it is about. own.cove's `unpack` keeps line 43's error.
    - `check_c_tag` records a tag of the file's own line in `Decl::own_c_name`, as `check_bound` does for a name, so `copy_blocker` refuses an exported `inline` or generic body that names it; the name recorded is the tag's key, `struct own_s`. Reader: `copy_blocker`. own.cove's `own_size` pins it.
    - Where Cove prints is now `Printed` in program.h with two more places: `Nowhere` for a trait's declarations, which print no C, so an own macro there is no error, and `ImplSignature` for an impl's head and signatures, which go to the module header but which `static` does not move, so the message gives no "make it 'static'" advice; `NameFinding::printed` replaces `in_type`. Readers: `own_line_problem` (header places), `own_line_message` (wording). The impl head is now resolved under `ImplSignature` from its first type argument on.
    - Smaller: `c_tag_key` builds the tag key in its three places; `where_to_find` no longer walks other modules' C files, as a tag's file is its TagInfo's and a name's is in this module's entry; `Context::entry` has a const overload; `c_typedef_name` returns early.
    - Not changed: `declared_in_some_c_file` keeps its scan rather than `find_c_tag`, since a tag libclang met only by a type, as a prototype-scope `struct q`, has a TagInfo but no file scope in any C file, and the error would then be false. `exposing_module` may still name a module that imports this one when it is the only one exposing the name, as for `size_t` in checked_names' `geo`; that advice is true, and importing it makes a cycle, which Cove allows.
17. **Audit round 2 fixes**:
    - A function-like own macro replaces a call of a local, a parameter or a member of its name, which round 1's skip let through silently: `replacing_define` takes `called`, true at the checker's call of a bare local callee (`call_type`) and at `find_member`'s `called` member, with its own wording. Invariant: a name the macro replaces where Cove prints it is reported, and only there. Readers: `declare_local` (not called), the checker's member, designator and call checks. own.cove's `apply` and `call_ops` pin it.
    - A hoisted `#undef` of a header's macro undefines it in the whole `.c`, also above its line, which hoisting made new: round 2 added an `UndefinedAtTop` finding for each use. Round 3 showed it false on valid code (`#undef isalpha` to reach the function, the macro hiding a declaration that `drop_macros` erased) and silent for `m::NAME` and wrong in a type definition, so it is removed again after the audit's cap (item 18).
    - The spec, preprocessor.md and ARCHITECTURE.md name the six `Printed` places and the rules above; Note 14's figures are measured again after these fixes.
    - Advisory taken: alone.cove pins the NotInCFile message for a tag no module exposes.
18. **After the audit's cap** (round 3 was the last; these two changes are unreviewed, my choice pending the user's review):
    - A member that turns out to be a method prints mangled, so the macro check of `find_member` now runs after `lookup_member` and skips a method (round 3's E1, a false error on `r.clamp(5)` beside `#define clamp(…)`); accept.cove's `p.scaled(2)` pins it. The called-name message now reads "a local, a parameter or a field named 'x' cannot be called".
    - The `UndefinedAtTop` check of round 2 is removed (round 3's E2), back to the plan's own row: a file-scope `#undef` of a header's macro is allowed, applies to the whole `.c`, and the C compiler reports a use that breaks, now also one above the `#undef`, recorded in c-headers.md's gap. accept.cove's `#undef low_scaled` pins the idiom of uncovering the function a macro hides. The exact fix the reviewer recommends, and which I recommend: keep the declarations a macro hides for each module instead of erasing them in `drop_macros`, have `bind_c_name` skip a macro that a hoisted `#undef` of the file removes, so the name binds to that declaration or becomes a finding naming the `#undef`, decided by `_printed` (a type definition prints into a header the `.c` includes first), for `m::name` too; about 15 lines.
    - Not taken: a parameter declared with function type, `int apply(int own_twice(int))`, is not reported (round 3's advisory, a C syntax error); a hoisted `#undef` also reaches another module's generic copy printed in this `.c` (spec 8.5's rule, before this branch).
19. **Post-cap review fixes (2026-12-01)**:
    - Rebased onto checked-names-and-calls' fix-ups, after the user's ruling that an `#include` inside a body is an error: `check_bound` loses its `_after_scoped_include` row, and spec 2.4, ARCHITECTURE.md and the gaps of c-headers.md and checked-names.md lose the sentences on such an include; nothing else of this branch served one.
    - E1's outcome condition (finding 1): the checker reports a member name a `#define` of the file replaces only where it prints as written, a field or a member of a type whose members are unknown (`MemberLookup::prints_as_written`), in `find_member` and `designated_field`, so an ambiguous or missing method, or a missing field, gets only its own error; and a member after a type that is unknown, as of an untyped macro call, which printed as written but went unreported, now is, in `find_member` and for the rest of a designator chain (`designated_type`). After the fix-up review, `find_member` reports on an unknown target only a member that is not called: an unknown an earlier error left may hide a method, which prints mangled, and the checker cannot tell the two unknowns apart (plan G, unknowns with reasons, finishes it; recorded in c-headers.md). own.cove's `pick` pins the six cases, the called one silent.
    - The fix-up review's finding on c-headers.md: the gap of a header macro used where the file's `#undef` applies now says what happens, a C error naming no cause or an untyped call, rather than that the C compiler reports it.
    - A header macro used above a hoisted `#undef` (finding 2) is left to checked-macro-calls, whose notes 6 and 7 close it with the declarations a macro hides kept per module (`c_visible_hidden`, `c_exported_hidden`) and `Module::macro_lines`; moving that here would duplicate it, and the gap stays recorded in c-headers.md until then.
