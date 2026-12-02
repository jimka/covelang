---
depends-on: [c-declaration-records]
---

# Macro Definitions — Implementation Plan

## Overview

The header reader keeps one `CName` per macro name, typed once after the whole C file ([src/sema/c_headers.cpp:903](src/sema/c_headers.cpp#L903), `record` at [763](src/sema/c_headers.cpp#L763)). C gives a name a definition per place: a `#define` takes effect from its line, an `#undef` ends it, a later header can redefine one an earlier header gave. Every consumer that needs the macro at a place rebuilds it from a different input:

- Name binding takes the one record and a per-name `#undef` list (`Module::macro_lines`, `undefining_line`), so an in-place `#undef SIZE` / `#define SIZE 3000` below a use of `SIZE` (16 there) gives the false `'SIZE' is used before the preprocessor line on line 8 that brings it` (post-cap 4 #5, group 4).
- `replacing_macro` searches the header lines in order and finds a.h's `#define X(a)` although b.h's `#undef X` / `#define X 1` follows, so `int X = 0;` passes and C reads `int 1 = 0;`.
- libclang's questions read the whole file, past an `#undef`, so a call above it gets the end-of-file type and no roles (`ModuleTypeOracle::macro_roles` returns Unknown for any name with an `#undef`, [src/sema/collect.cpp:614](src/sema/collect.cpp#L614)).
- The backend's guards can only undefine, since no definition text is kept, so a copy's prototype meets the using module's meaning of a macro its generic's module defines; and `emit_module_source` saves and restores macro states around copies with a machinery of its own ([src/backend/emit_c.cpp:1020](src/backend/emit_c.cpp#L1020)).
- A C struct's member macro is judged with line 0 and as if called ([src/sema/check_type.cpp:612](src/sema/check_type.cpp#L612)), so `p.foo` with a function-like `foo(x)` is accepted and an in-place `#undef st_mtime` is ignored.

This plan records every macro definition with the place it takes effect from, types it there, and gives every consumer one lookup, `macro_at`. With it go the two `#undef` mechanisms, the role rule, the backend's saved macro states and the member rule's fake line. It also closes the items that need the place or the definition: the definition a `#pragma pop_macro` restores, the names a copy reaches through `##`, a copy's type argument brought by an in-place `#include`, `DECLARE_INIT(n, sizeof n)`, and the C struct member macro's type.

**Size budget (hard):** `src/` may grow by at most **265 code lines** net, about **410** with comments and blank lines, by `## Verification`'s formula against `feature/c-declaration-records`. The estimate is about 400 added and 150 removed.[^budget] This is a restructuring: it deletes `Module::macro_lines`, `Module::undefining_line`, `undone_macro`, `bringing_line`, `foreign_macros`, `saved_macros` and the state machinery of `emit_module_source`.

---

## Architecture Decisions

### A macro has a record per definition and place

The precedent is the probe parse (`type_macros`), which already types each macro in C after the file, and the per-entry records of `Context`. This plan moves the probes to the places where a macro's meaning can change.[^precedent]

- `context_source` writes a marker `#define __cove_point_<p>__` after the headers (point 0) and after each of the module's own preprocessor lines (point `d + 1` after line `d`). The probe parse writes a batch of probes right after each marker.
- Each definition's record comes from the probe parse: the macro's tokens (shape, uses, its definition text in `CName::definition`), the probes at the point, and the defining cursor's file for its header line. A probe batch guards each name with `#ifdef`, so a name the point no longer defines gives `static int __cove_gone_<p>_<name>;`.
- A probe's `<p>` is in its name: `__cove_macro_3_SIZE`, `__cove_type_3_SIZE`, `__cove_addr_3_SIZE`. A role probe keeps one numbering across the batches, so `read_roles` reads them unchanged.
- An object-like macro whose replacement does not balance its brackets gets no probe, as a function-like one gets no role probe today; it is neither an expression nor a type, and its probes can no longer swallow the next batch.

Which names a batch probes:

| Own line `d` | Probed at point `d + 1` |
|---|---|
| `#define B 5`, with a header's `#define A (B + 1)` | `B`, and `A`, whose expansion reaches `B` |
| `#undef X` | `X`, and every macro whose expansion reaches `X` |
| `#include "more.h"` | every macro defined before point `d + 1` |
| `#pragma …` (as `push_macro`) | every macro defined before point `d + 1` |
| `#error`, `#warning`, `#line` | none |

"Reaches" is the closure of `CName::uses` over every definition read before the point. Point 0 probes every macro the command line and the headers define.

Where the records go:

- **Point 0** fills the header entries, as today, but only with the macros defined at the end of the headers: the live definition of each, in the entry of the line whose file holds it. A macro a later header undefines is in no entry, so the declaration it hid is visible again.
- **Point `d + 1`** fills `Context::own_macros[d]` (the records that change after line `d`, each typed there) and `Context::own_removed[d]` (the names line `d` removes). A header macro typed again at `d + 1` keeps directive 0.
- The `OWN_DEFINES` and `OWN_INCLUDES` entries keep each name's last own definition, for visibility and `has()` only.

### The definition in effect is the one the point's expansion references

- A name with one definition before a point has that definition in effect there when the point's `#ifdef` holds.
- A name with several definitions before the point (a redefinition, or `#pragma push_macro` and `pop_macro`) is expanded in the batch in the last definition's form. An object-like one is expanded by its value probe `(X)`. A function-like one is called as `X(<an empty argument per parameter>)` in a function body at the batch's end. The record is the definition that the probe unit's `MacroExpansion` cursor there references (`clang_getCursorReferenced`).
- When the parse records no such expansion, the definition in effect has the other form or another parameter count, which only a `pop_macro` restores. The record is then the last definition with `CName::shape_unknown` set.[^pop-macro]

`shape_unknown` decides two places:

- A call of the name skips its count and roles, with a warning: `Cove cannot tell which definition of 'X' a '#pragma pop_macro' restores here, so it does not check this call's arguments (spec 2.4)`.
- A local, parameter, label or field it may replace gets the same warning with `so it cannot tell whether 'X' replaces this name`.

| Lines before the use | Record |
|---|---|
| `#define X 1`, `#pragma push_macro("X")`, `#undef X`, `#define X 2`, `#pragma pop_macro("X")` | `X 1`: the value probe's expansion references it |
| `#define F(a) (a)`, `push_macro`, `#undef F`, `#define F(a, b) (a + b)`, `pop_macro` | `F(a)`: `F(,)` records no expansion, so `shape_unknown`, and `F(1)` warns |
| `#define G(a) (a)`, `push_macro`, `#undef G`, `#define G 3`, `pop_macro` | `G 3` with `shape_unknown`: the probe in the last definition's form, `(G)`, does not expand the function-like `G` in effect |

### Names a copy reaches through `##` are computed from the call

`macro_shape` records each `##` of a replacement list by its operands (`CName::pastes`): a parameter's index, or a token of the list. The operands of `##` are the call's arguments as written, never expanded (C23 6.10.5.3). So where the generated C spells a call of such a macro, the token each `##` forms is the last token of the left operand joined to the first of the right, left to right along a chain, an empty argument giving the other side. Where that token is an identifier, `note_written_text` adds it to the module's `written_names`, so the guards and `close_written_names` cover it.

| Definition | Call | Formed name |
|---|---|---|
| `#define CAT(a, b) a##b` | `CAT(BA, SE)` | `BASE` |
| `#define WIDE(c) c##UL` | `WIDE(1)` | none: `1UL` is a number |
| `#define IMPL(x) x##_impl` | `IMPL()` | `_impl` |

A macro with `##` that the text reaches only through another macro's expansion, as `CAT` in `#define BASE_OF CAT(BA, SE)`, gets its operands from that expansion. The checker keeps the first such macro of a generic or exported `inline` function's body on its `Decl` (`unseen_paste`, with the macro that reaches it). Each call that copies the function warns at the call: `Cove cannot tell which names 'CAT' forms with '##' in the expansion of 'BASE_OF', so a macro of this module's C file spelled so may reach the copy of 'lib::pick<int>' (spec 8.5)`. The same warning goes on a header declaration or type that spells such a macro, at the spelling.[^paste-route]

### `macro_at` is the one lookup of a macro at a place

```cpp
struct MacroAt {
    const CName *macro = nullptr;  // the definition in effect, null for none
    uint32_t removed_on = 0;       // the line of the own `#undef` (or `#include`) that removed it, when that is why
};
MacroAt macro_at(const Program &program, const Module &module, const std::string &name, MacroScope scope,
                 uint32_t line);
```

It takes the macro the headers leave (the `COMMAND_LINE` entry, the header entries, the hidden entries, then the predefined macros). In `MacroScope::Code` it then applies, in order, each own line `d` that is hoisted or stands above `line`: `own_macros[d]` sets the record and `own_removed[d]` clears it. Line 0 is the top of the `.c` after its hoisted lines.

```cove
import c "lim.h";            // #define LIM 8
#define SIZE 16              // d0, line 2, hoisted
int main() {
#define INSIDE 1             // d1, line 4, the first line in a body: stays in place, as every later line
    int a = SIZE;            // line 5
    return a + LIM + INSIDE;
}
#undef SIZE                  // d2, line 8
#define SIZE 3000            // d3, line 9
#undef LIM                   // d4, line 10
int g(void) { return SIZE; } // line 11
int h(void) { return LIM; }  // line 12
```

| Call | Result |
|---|---|
| `macro_at(SIZE, Code, 5)` | d0's `16` (today the false "used before line 8") |
| `macro_at(SIZE, Code, 11)` | d3's `3000` |
| `macro_at(SIZE, Code, 0)` | d0's `16` |
| `macro_at(SIZE, Types, 0)` | none |
| `macro_at(LIM, Code, 12)` | none, `removed_on` 10 |

The module's hoisting is decided once, from the tokens: `find_macro_lines` becomes `find_hoisted_lines` and sets `Module::directive_hoisted`, one flag per preprocessor line (file scope, before `kept_in_place`, a `#define`, `#undef`, `#include`, `#error` or `#warning`). `is_hoisted` reads it, and `find_hoisted_directives` hoists the groups it marks.

Every consumer goes through `macro_at`:

- `replacing_macro` is `macro_at(...).macro`, when object-like or `called`.
- `ModuleTypeOracle::function_macro`, `names_type` and `macro_roles` (whose Unknown rule goes) take the record at the parser's `c_line`; `names_type` gains that line.
- Name binding (next decision).
- The guards (below).
- `lookup_unpromoted` with the member's own Ident and `called`.

`constant_value` reads `path.c_decl->constant`, which binding now picks by place.

### Name binding picks the definition where the name prints

In `bind_c_name`, an unqualified name first asks `macro_at`. It asks in `Code` at its line, or at line 0 when printed `Ahead`. Where Cove prints it into a header (`ModuleHeader`, `TypesHeader`, `ImplSignature`), it asks in `Types`, and then in `Code` for an own definition, which `own_line_problem` reports as `OwnLineInHeader`. Then:

1. A live macro: `path.c_decl` is that record.
2. None: the declaration of that name in `c_visible` or `c_visible_hidden`, the one a macro hid.
3. None of those: `UndefinedMacro` when an own line removed it (`removed_on`), `TooEarly` when an own line below defines it, else the existing rows of `check_bound`.

`NameFinding` gains `uint32_t line`, the own line its message names, set by `check_bound`. `names.cpp` loses `bringing_line` and its `undefining_line` call. `undone_macro` and the `undone` branch go: row 2 is the same rule for a name above its `#define` and one below its `#undef`.

### Questions are asked at the call's place

`HeaderReader::ask`, `CReader::macro_call` and `macro_roles` take the place, `std::optional<uint32_t> line` as the parser's `c_line` gives it. A question's C is the module's C file as it stands there: the command line, the headers, then only the own lines that apply at `line` (none for `nullopt`). The answer's digest includes which lines applied. `question_unit` keys its unit by the header lines, so a question at another place reparses the kept unit.

Callers pass the place: the oracle its `line`, `macro_call_type` and the member question `expr->loc.line`, and the resolver's role question (resolve.cpp:1468) the call's line. A call above an in-place `#undef twice` then gets the macro's type and roles, and the warning "libclang does not expand" goes.

### Guards set each piece's own macros

`guarded(program, module, scope, line, text)` wraps the text as follows, for each name of `module.written_names` that `program.c_macros` holds:

- Before the text: `#pragma push_macro`, `#undef`, then `#define <CName::definition>` when `macro_at(program, module, name, scope, line)` has a definition.
- After the text: `#pragma pop_macro`.

A name whose definition there is a predefined macro, which has no text and is the same in every translation unit, is left alone. The `.c`'s block before its hoisted lines does the same with `MacroScope::Types` at line 0, without push and pop.

Each copy is already guarded with its generic's module and line, so it now gets exactly its generic's macros: an own copy those of its place, a foreign copy and its prototype those of its module. `foreign_macros`, `MacroSave`, `saved_macros`, the in-place state list, `place` and the own/foreign ordering in `emit_module_source` go, and `emit_top_level_group` loses its `place` parameter.[^guards]

### A generic call's type arguments print ahead

A copy's prototype is printed after the hoisted lines and before the code. So the resolver resolves the type arguments of a call of a generic function with `_printed = Printed::CopyPrototype`, which `own_line_problem` and `Parser::c_line` treat as `Ahead`. A type an in-place own line brings is then Cove's `OwnLineInPlace` error, saying `Cove prints the prototype of this call's copy before the module's code`, where today the C compiler reports the type.

### A declaring statement's arguments see the names it declares where C does

`read_answer` gives each `MacroAnswer::Declared` its `uses`: for each reference in the `__cove_stmt__` probe whose `clang_getCursorReferenced` is that declaration, the occurrence number of its identifier among the call text's identifiers of that spelling. The resolver creates a declaring statement's `c_locals` before resolving its call, and binds the matching occurrences to them.

| Call | `n`'s occurrences | Bound to the declared `n` |
|---|---|---|
| `DECLARE_INIT(n, sizeof n)`, `#define DECLARE_INIT(name, v) int name = (v)` | 0 (the declared name), 1 | 1 |
| `DECLARE_AFTER(n, n)`, `#define DECLARE_AFTER(v, name) int tmp = (v), name` | 0, 1 (the declared name) | none: 0 is the outer `n` |

### A C struct's member macro is typed by C at the use

`lookup_member` takes the member's `Ident` and `called`, and `lookup_unpromoted` asks `replacing_macro` with them. When a macro replaces the member of a C struct, the checker asks, at the use's line, for the following:

```c
__typeof__((((struct stat *)0)->st_mtime)) *__cove_result__;
```

A typed answer is the member's type: a `Field` the checker keeps in `_macro_members`, and the outcome is `Field`. An untyped one stays `Incomplete`. `p.foo` with a function-like `foo(x)`, not called, is then the struct's own member, or the existing "no member" error.

---

## Public API

```cpp
// src/sema/c_headers.h
struct CName {
    // ... as c-declaration-records leaves it
    std::string definition;  // a macro: its definition as `#define` takes it, `SIZE 16`, `PLUS(x) ((x)+BASE)`
    std::vector<std::pair<std::string, std::string>> pastes;  // each `##`: its operands, `#3` for parameter 3
    bool shape_unknown = false;  // a `pop_macro` may restore a definition of another form here
};

struct Context {
    std::vector<CDeclarations> names;
    std::vector<CDeclarations> hidden;
    std::vector<CDeclarations> own_macros;               // per own line: the macro records that change after it
    std::vector<std::vector<std::string>> own_removed;   // per own line: the macros it removes
    std::set<std::string> files;
    CDeclarations &entry(size_t index);                  // names, then hidden, then own_macros
};

struct MacroAt { const CName *macro = nullptr; uint32_t removed_on = 0; };
MacroAt macro_at(const Program &program, const Module &module, const std::string &name, MacroScope scope,
                 uint32_t line);
// replacing_macro stays, as a wrapper; foreign_macros is deleted.

struct MacroAnswer::Declared {
    std::string name;
    const SemType *type = nullptr;
    CKind kind = CKind::Variable;
    std::vector<uint16_t> uses;  // occurrences of `name` in the call text that C binds to this declaration
};

class CReader {
public:
    const MacroAnswer &ask(const Module &module, const std::string &snippet, const std::vector<TagInfo *> &cove_tags,
                           std::optional<uint32_t> line, const RoleProbe *probe = nullptr);
    const MacroAnswer &macro_call(const Module &module, const std::string &text, std::optional<uint32_t> line);
    const std::vector<MacroRole> &macro_roles(const Module &module, const RoleProbe &probe,
                                              std::optional<uint32_t> line);
};

// src/program.h
struct Module {
    std::vector<bool> directive_hoisted;  // per preprocessor line: printed at the top of the `.c`
    // macro_lines and undefining_line are deleted
};
struct NameFinding { /* ... */ uint32_t line = 0; };  // the own line its message names

// src/parse/ast.h
struct Decl { /* ... */ const CName *unseen_paste = nullptr; Ident unseen_paste_via{}; };  // body reaches `##` unseen

// src/parse/ast.h
enum class Printed : uint8_t { /* ... */ CopyPrototype };

// src/parse/parser.h
virtual bool names_type(std::string_view module, std::string_view name, std::optional<uint32_t> line) const = 0;

// src/lex/lexer.h
std::string macro_name(std::string_view directive);  // moved from resolve.cpp: the name a `#define`/`#undef` names

// src/sema/check_internal.h
MemberLookup lookup_member(TagInfo &tag, const Ident &name, bool called);
```

---

## Ordered Implementation Steps

1. **Markers and the probe parse.** In `context_source` ([src/sema/c_headers.cpp:1431](src/sema/c_headers.cpp#L1431)) write the point markers, counted in `_starts`. Replace `type_macros` with `read_macros(index, unit, source)`, which does the following:
    - Lists the main unit's `MacroDefinition` cursors in record order with the marker they follow.
    - Chooses each point's names by the table above, with `macro_name` for `#undef` lines.
    - Writes the probe source with a batch after each marker.
    - Parses it, then reads the probes by point and name, and the roles.
    - Builds the records from the probe unit's cursors, matching files to the main unit's with `clang_getFile`.

    `read_declaration` no longer records macros, except the predefined ones. `CName::definition` is the cursor extent's text from `clang_getFileContents`. Check: `grep -n 'type_macros\|_macro_types\b' src/sema/c_headers.cpp` finds nothing.
2. **Context and cache.** Add `own_macros` and `own_removed`; widen `Context::entry`. `write_entries` writes `context <names> <own>`, the own records as entry lines with their index, a `cremoved <d> <name>` line per removal, and `definition` on a line of its own after the entry's two lines; `read_entries` reads them back. ARCHITECTURE.md item 6.
3. **`macro_at`.** Add it beside `find_in_c_file`; rewrite `replacing_macro` on it; delete `foreign_macros`. `close_written_names` already walks `Context::entry`, now over the own records too.
4. **Hoisting from the tokens.** Rename `find_macro_lines` to `find_hoisted_lines`; set `Module::directive_hoisted`; make `is_hoisted` read it and `find_hoisted_directives` follow it; delete `macro_lines` and `undefining_line` ([src/program.h:139](src/program.h#L139)). Move `macro_name` to `lexer.h`. Check: `grep -rn 'macro_lines\|undefining_line' src/` finds nothing.
5. **Binding.** Rework `bind_c_name`, `check_bound` and `own_line_problem` ([src/sema/resolve.cpp:696](src/sema/resolve.cpp#L696)) as decided; delete `undone_macro`; fill `NameFinding::line`; in `names.cpp` read it and delete `bringing_line`.
6. **Oracle and parser.** `ModuleTypeOracle` gets the `Program`. `function_macro`, `names_type` and `macro_roles` use `macro_at`, and the Unknown rule goes. `Parser::path_names_type` passes `c_line`.
7. **Questions at the place.** Add the `line` parameters, the applying-lines source, the digest and the unit key, and pass the line from every caller.
8. **Guards.** Rewrite `guarded` ([src/backend/emit_c.cpp:444](src/backend/emit_c.cpp#L444)) and the `.c`'s block; delete the machinery listed above from `emit_module_source` and `place` from `emit_top_level_group`. Check: `grep -n 'saved_macros\|MacroSave\|state_at' src/backend/emit_c.cpp` finds nothing.
9. **Copy type arguments.** Add `Printed::CopyPrototype`; set it in the resolver around `resolve_type_args` of a generic function's call ([src/sema/resolve.cpp:1377](src/sema/resolve.cpp#L1377)); give `own_line_message` its wording.
10. **Declared names.** `read_answer` fills `Declared::kind` and `uses`; `encoded`/`decoded` write them on the `declared` line; the resolver ([src/sema/resolve.cpp:1564](src/sema/resolve.cpp#L1564)) creates the locals first and binds the occurrences by walking the call's tokens.
11. **Member macros.** Thread `Ident` and `called` through `lookup_member` (callers in `check_expr.cpp:1036`, `check_compose.cpp:347`, `check_macros.cpp:240`); add the question and `_macro_members`.
12. **Definitions in effect and `##`.** In `read_macros`, write the expansion probes for names with several definitions before a point and take the record from `clang_getCursorReferenced`, else set `shape_unknown`; warn on it in `check_macro_call` and in the collision check. In `macro_shape` record `pastes` (cached as an entry-line word). In `note_written_text` add the names a written call forms; in the checker keep `unseen_paste` on a copied body's `Decl` and warn at each call that copies it, and at a header-printed spelling.
13. **Tests and documents** of the sections below; `.agents/ssot/c-headers.md`, `macro-calls.md` and `generics.md`; ARCHITECTURE.md items 3, 5 and 6.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.h`, `src/sema/c_headers.cpp` |
| Modify | `src/program.h`, `src/main.cpp` |
| Modify | `src/lex/lexer.h`, `src/lex/lexer.cpp` |
| Modify | `src/parse/ast.h`, `src/parse/parser.h`, `src/parse/parser.cpp` |
| Modify | `src/sema/resolve.h`, `src/sema/resolve.cpp`, `src/sema/names.cpp`, `src/sema/collect.h`, `src/sema/collect.cpp` |
| Modify | `src/sema/check_internal.h`, `src/sema/check_type.cpp`, `src/sema/check_macros.cpp`, `src/sema/check_expr.cpp`, `src/sema/check_compose.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Create | `tests/run/macro_places/` (`main.cove`, `lim.h`, `a.h`, `b.h`, `expected.txt`) |
| Modify | `tests/run/macro_guards/`, `tests/run/macro_calls/`, `tests/diagnostics/macro_collisions/` (`late.cove`, `expected.txt`), `tests/diagnostics/checked_names/` |
| Create | `tests/errors/copy_type_in_place/` (`main.cove`, `cmp.cove`, `late.h`, `expect`) |
| Modify | `tests/project/test_c_header_cache.sh` |
| Modify | `docs/spec.md`, `docs/rationale.md`, `ARCHITECTURE.md`, `.agents/ssot/c-headers.md`, `.agents/ssot/macro-calls.md`, `.agents/ssot/generics.md` |

---

## Expected Behaviour

| # | Input | Result | Test |
|---|---|---|---|
| 1 | the example file of `macro_at`, `main` printing `a` | no error; prints `16`; `g()` returns 3000 | run (`macro_places`) |
| 2 | the same file, `h` | `'LIM' is a macro that the '#undef' on line 10 removes, and no declaration of it is visible here` | diagnostics |
| 3 | a.h `#define X(a) (a)`, b.h `#undef X` and `#define X 1`, `int X = 0;` | error: `'b.h' defines it as a macro, which replaces it` | diagnostics (`macro_collisions`) |
| 4 | a.h `#define limit 4`, b.h `#undef limit`, `int limit = 0;` | passes | run |
| 5 | a.h `#define A (B + 1)`; in place below a body's line: `#define B 5`; `take_long(A)` below it, `void take_long([[exact]] long x)` | the [[exact]] error naming `int` | diagnostics |
| 6 | 5's `take_long(A)` above `#define B 5` | the existing "cannot tell" error, since `B` is not defined there | diagnostics |
| 7 | `twice(3)` above an in-place `#undef twice`, header `#define twice(x) ((x) * 2)` | typed `int`, no warning (late.cove's warning row goes) | diagnostics (`macro_collisions`) |
| 8 | a local `twice` below that `#undef` | passes, as today | diagnostics |
| 9 | lib's generic `T pick<T>(T (*a)[CAP])`, `CAP` from lib's header; main's hoisted `#undef CAP` and `#define CAP 1`; main calls `lib::pick<int>` | compiles; the copy's prototype and definition use lib's `CAP` | run (`macro_guards`) |
| 10 | `cmp::biggest<struct late>(a, b)` below an in-place `#include "late.h"` | `OwnLineInPlace`'s error, saying `Cove prints the prototype of this call's copy before the module's code` before its usual advice | errors |
| 11 | `DECLARE_INIT(m, sizeof m); return (int)m;` | passes; prints `4` | run (`macro_calls`) |
| 12 | `int n = 7; { DECLARE_AFTER(n, n); }`, `#define DECLARE_AFTER(v, name) int tmp = (v), name` | the first `n` is the outer one: rename and refs see it | run |
| 13 | `s.st_mtime` on glibc's `struct stat`, passed to `[[exact]] long` | passes | run |
| 14 | `p.foo` with `#define foo(x) (x)` and `struct P { int bar; }` from a header | `'struct P' has no member named 'foo'` | diagnostics |
| 15 | `#define OPEN (` then `#define LATER 3` in a header, `[[exact]] int` call with `LATER` | passes: `LATER` is typed | diagnostics |
| 16 | rows 1, 5, 7 and 11 again from the caches | same | project (`test_c_header_cache.sh`) |
| 17 | lib's header `#define X 1`, `push_macro`, `#undef X`, `#define X 2`, `pop_macro`; lib's generic spells `X`; main calls it | `cove emit`: the copy's guard in main's `.c` defines `X 1` | run (`macro_guards`) |
| 18 | the `F` row of the pop_macro table, `F(1)` | the "cannot tell which definition" warning; no count error | diagnostics |
| 19 | lib's generic body calls `CAT(BA, SE)`; lib's header `#define BASE 1`; main's in-place `#define BASE 2` above the call of `lib::pick<int>` | the copy computes with `1` | run (`macro_guards`) |
| 20 | lib's generic body uses `BASE_OF`, `#define BASE_OF CAT(BA, SE)`, called from main | the `'CAT' forms with '##'` warning at main's call | diagnostics |
| 21 | `WIDE(1)` in a generic body | no warning, no added name | diagnostics |

---

## Verification

- `make` builds with clang-tidy as the gate; `make test` through the guarded wrapper passes with the rows above.
- `grep -rn 'macro_lines\|undefining_line\|undone_macro\|foreign_macros\|saved_macros\|bringing_line' src/` finds nothing.
- `cove emit` of row 9: `gcc -E cove-out/main.c` shows lib's `CAP` in the copy's prototype.
- Size: `git diff -U0 feature/c-declaration-records -- src/ | grep -E '^[+-]' | grep -vE '^(\+\+\+|---)' | grep -vE '^[+-]\s*($|//|/\*|\*)'` lists the counted lines. The `+` lines minus the `-` lines must stay at or below 265, and all `+` lines minus all `-` lines, comments and blank lines included, near 410.

---

## Documentation Impact

- `docs/spec.md`:
    - 2.4, the preprocessor bullet: a macro has the definition in effect where Cove prints the name. A header's macro is the one the headers leave, a later header's redefinition or `#undef` included. An own `#define` applies from its line, or everywhere when printed at the top. Each definition is typed where it takes effect, and again where an own line changes what its expansion reaches.
    - 2.4, the macro-call bullet: a call is read at its place, with the own lines above it.
    - 2.4, the declaring-statement sentence: a value argument sees a name the call declares where C does: in `DECLARE_INIT(n, sizeof n)` the second `n` is the declared one.
    - 2.4, the collision bullet: a C struct's member macro is typed by C at the use.
    - 2.4, rule 1: a type argument of a generic call is printed with the copy's prototype, before the code.
    - 8.5: each piece other translation units read gets its own module's macros at its place, each defined again where it differs.
- `docs/rationale.md`: the macro section gains "macros per definition and place": what, the example file with its C, why (C's meaning is per place), cost (a probe batch per own line that changes a macro, a question per distinct place), not chosen (the footnotes).
- `ARCHITECTURE.md` items 3, 5 and 6: `macro_at`, the binding rows, the guards, the probe points and the cache lines.
- `.agents/ssot/c-headers.md`: delete the "Copies and their macros" gaps of plan D, the `##` one included, the unbalanced-brackets gap, and the end-of-file sentence of the `#undef` plan choice; rewrite the macro-collision and `#undef` plan choices on `macro_at`; add the probe points, the definition by the point's expansion with the `shape_unknown` warning, the names formed by `##` and the warning where the operands come from another expansion, and the guards' definitions.
- `.agents/ssot/macro-calls.md`: delete the gap of a macro the file's `#undef` removes; the declared-name plan choice says the arguments see the declared names as C does.
- `.agents/ssot/generics.md`: the sentence on what another module's copy meets.

---

## Potential Challenges

- An own `#include` or `#pragma` probes every macro again: a module with several in-place `#include` lines of a large header grows its probe parse by that many batches. Mitigation: only the module's own lines do this, and `std` has none.
- A question at a new place is a new answer: the cache keeps answers by digest, so a check of unchanged code asks nothing.
- Guards now define macros: a definition that spans lines keeps its backslash-newlines from the file's text, and `#line` follows each guard as today.
- `macro_at` walks the own lines per lookup: a module has tens of them; no index is needed.

---

## Critical Files

- [src/sema/c_headers.cpp](src/sema/c_headers.cpp): `type_macros` (903), `macro_shape` (300), `read_roles`, `read_declaration` (698), `context_source` (1431), `replacing_macro` (2284), `foreign_macros` (2319), `close_written_names` (2334), the cache (1622, 1858), `ask` (2103), `read_answer` (2035).
- [src/sema/resolve.cpp](src/sema/resolve.cpp): `find_macro_lines` (95), `bind_c_name` (696), `check_bound` (756), `own_line_problem` (798), the declaring statement (1564).
- [src/sema/collect.cpp:556](src/sema/collect.cpp#L556): the oracle.
- [src/backend/emit_c.cpp](src/backend/emit_c.cpp): `guarded` (444), `emit_generic_copies` (811), `emit_top_level_group` (930), `emit_module_source` (1020).
- [src/sema/names.cpp](src/sema/names.cpp): the finding messages.
- [plans/c-declaration-records.md](plans/c-declaration-records.md): `CKind`, the `COMMAND_LINE` entry and the probe this plan moves.

---

## Non-Goals

- A name a declaring statement declares whose declaration libclang finds invalid stays unknown with no warning at its uses: plan G gives unknowns their reasons, and the answer's `problem` is that reason.
- A called function-like member macro of a C struct (`p.foo(x)`) stays `Incomplete`, printed as written: its reason is plan G's.
- Binding by place inside a macro's own expansion, as where a local shadows a name it uses (c-headers.md's gap), is unchanged.

---

## Notes

[^budget]: Estimate by step: markers and `read_macros` +110 −55; context and cache +25; `macro_at` +25 −22; hoisting from the tokens +8 −25; binding +30 −30; oracle and parser +15 −10; questions at the place +25; guards +12 −55; copy type arguments +8; declared names +35; member macros +25 −5; definitions in effect after `pop_macro` +35; names formed by `##` and the warning +35. Total about +400 −150.

[^precedent]: `type_macros` already parses the C file a second time with a probe per macro, and `read_roles` reads one numbering of role probes. The new pattern is only the marker per point, needed because libclang reports no `#undef`: the probe at a point is the only way to know what the point defines. Rejected: probing a macro only at its own `#define` (header macros could not see an own line that defines what they use), and asking a question per use of an object-like macro (a parse per place for every use).

[^pop-macro]: libclang records no `#pragma` and no `#undef`, so after a `pop_macro` only an expansion says which definition is in effect. An object-like macro is always expanded by its value probe, so its record is exact. A function-like one is exact when the restored definition has the last one's form and parameter count, and otherwise, with no expansion to read, Cove says it cannot tell. A probe per parameter count of every earlier definition would make that case exact too, at more probes for a pattern rare in headers.

[^paste-route]: The route through the configured compiler's `-E` cannot list these names: its output is the text fully expanded, so a formed name that is itself a macro is replaced by its expansion there, and the names an expansion meets on the way are not printed. The call-text computation is what C23 defines `##` to do with a call's arguments, so it is exact wherever the generated C spells the call; where the operands come from another expansion, the warning names the macro.

[^guards]: With each piece's definitions written back, every piece means what its module's check saw, whatever the translation unit that reads it defined before. That is the rule the saved states approximated for copies only: the prototype of another module's copy met the using module's hoisted lines because only undefining was possible. A name defined only by a predefined macro is left alone, as today, since a guard cannot define it again (`__ATOMIC_SEQ_CST` in std::bench).

---

## Implementation Notes

- **Stop-and-report finding: the definition a `#pragma pop_macro` restores.** The plan takes the definition in effect after a `pop_macro` from the expansion the probe there references. libclang 18 records no expansion at all of a definition that `pop_macro` restores after an `#undef` (checked with a small libclang program: `#define X 1`, `push_macro`, `#undef X`, `#define X 2`, `pop_macro`, then `(X)` gives no `MacroExpansion` cursor, while without the `#undef` and redefinition, and with a plain redefinition, it gives one that references the right definition). The `#undef` drops the preprocessing record's link of that definition, which `pop_macro` does not restore, and an `#undef` is how `push_macro`/`pop_macro` are always used, so the case the decision is for is the one it cannot tell. Implemented, as the honest fallback the plan already has: the last definition stands in with `CName::shape_unknown`; a call warns and is not counted or read by role (row 18), a local, parameter, label or field of its name warns that Cove cannot tell whether it replaces it, and, beyond the plan, a use of it in text other modules read (a header, or the body of a generic or exported `inline` function) warns that the other modules' C gets its last definition (`warn_unknown_definition`), since the guard writes that one. The type of an object-like one is exact: its value probe expands the definition in effect. Row 17 (`cove emit` defines `X 1`) cannot hold; its test is the diagnostics row for `V` in `tests/diagnostics/macro_places`. Restructuring recommended: compare, at the point, the fully expanded text of the name (a probe `__cove_xstr(X)`, read with `clang_Cursor_Evaluate`) with that of each earlier definition's replacement list there, which identifies the definition in effect up to definitions that mean the same there, or read the `#pragma` lines of the headers from their tokens.
- **Records from the main parse's cursors.** The plan builds each record from the probe parse's cursors and maps their files to the main parse's with `clang_getFile`. The probe parse adds no `#define`, so it lists the same definitions in the same order; the records are built from the main parse's cursors, whose files are the main parse's already, and the probe parse's list is read only to map an expansion's referenced definition to its index.
- **Which own lines probe.** The plan's table probes every macro after any `#pragma`. Only `#pragma pop_macro` changes a definition (`push_macro` and every other pragma change none), so a `pop_macro("X")` line probes `X` and the macros that reach it, as a `#define` or `#undef` of `X` does, and other pragmas probe nothing.
- **Only changed records.** `own_macros[d]` holds a record only where it differs from the one in effect before line `d` (definition, type, value, address, type name, roles), so an own `#include` re-types every macro but stores only those it changed.
- **Definitions on one line.** The plan's Potential Challenges keeps a definition's backslash-newlines. `CName::definition` joins them instead, as C's translation phase 2 does, and turns a newline left inside a comment into a space, so the definition is one cache line and one guard line, with the same meaning.
- **`CName::pastes`.** A `##` that continues a chain (`a ## b ## c`) has `##` as its left operand; the cache writes each operand after its length (`pastes_word`), as an operand may be any token.
- **`Decl::unseen_paste`.** The plan has `const CName *unseen_paste` and `Ident unseen_paste_via`; a `CName` holds no name, so it is `Ident unseen_paste` (the pasting macro's name, at the spelling that reaches it) and `std::string unseen_paste_via`. The resolver records it, as it records `Decl::own_c_name` (the precedent for copy blockers), and the checker warns at each use of a generic function or another module's exported `inline` function whose body has one (`warn_unseen_paste`); the resolver warns at a spelling in a header.
- **`m::name` by place.** The plan's binding rows are for unqualified names. A qualified `m::NAME` prints bare too, so the module's own `#undef` removes it as it did before (`undone_macro` applied to both); bind_c_name and the oracle's `function_macro` take the macro in effect for a name `m` exports as a macro, and bind_c_name records the `UndefinedMacro` finding for it, as `check_bound` does not see qualified names.
- **Other small changes.** `CReader::returns` takes the mocked name's line, as `ask` now does. `TypeOracle::macro_roles` takes the line, for its question. The parser sets `Printed::CopyPrototype` for a call's type arguments too (`parse_call_type_args`), as `Parser::c_line` reads it. The `UndefinedMacro` message names the directive that removed the macro (`#undef`, or an `#include` or `#pragma pop_macro`). `check_bound`'s `WrongKind` reads the bound record's kind, since `c_visible.names_type` gives a macro's kind where the macro is not in effect. A question's own lines follow the prelude, which ends the precompiled preamble, so a question at another place of the same file reparses with the headers' preamble kept.
- **Tests.** Rows 5 and 6 use `#define B five` with `extern int five;`: with `B` a constant, `A` is the constant 6, which an `[[exact]] long` takes (spec 7.13). Row 13 uses a header that defines `st_mtime` as glibc does, `#define st_mtime st_mtim.tv_sec`, since under `-std=c23` glibc declares `st_mtime` as a plain member. Rows 2, 5, 6, 14, 15, 18, 20 and 21 are the new `tests/diagnostics/macro_places` rather than additions to `checked_names`; row 3 is `redef.cove` in `macro_collisions`, row 4 is in `tests/run/macro_places`, and rows 9 and 19 are `caps.cove` in `macro_guards`. Row 12 passes the first argument to an `[[exact]] short` parameter, so binding it to the call's declared `int` would be an error; the editor's references come from the same binding. Row 7 removed `late.cove`'s warning, and `above.cove`'s warning that Cove cannot tell how `hidden_len` uses `shown` went too: in the module header, which sees the macro, libclang now reads the call without the file's `#undef`, and `#v` stringizes the argument.
- **A reported hoisted `#undef`.** `Module::macro_lines` left out a hoisted `#undef` of a name a hoisted `#define` defines, which `report_redefined_macro` reports, so that the error does not cascade into the name's uses. `Module::directive_reported` keeps that, and `Module::directive_applies`, which `macro_at` and the questions read, leaves such a line out (`module_c_visibility`).
- **An own line's macro where the text is printed ahead.** Printed at the top, as a `static` declaration's types, a name has no macro of an own line in place there; `macro_here` then takes the definition of an own line above the name, as it does in a header, so `own_line_problem` reports `OwnLineInPlace`, as before.
- **Several definitions of one text.** A macro defined again with the same text (glibc's `NULL`, a header without a guard read twice) means the same whichever definition is in effect, so only definitions of different texts are told apart by an expansion probe; the last one stands for identical ones. This keeps the probe parse without the preprocessing record in the common case.
- **Performance.** Measured cold with the debug_checked compilers, under the heavy lock, on the ten-module project of the C declaration records notes (`cove check --release`): the start point took 955–996 ms, this branch 1030–1048 ms, about 60 ms or 7% more; `cove build --release` 1150–1155 ms against 1213–1229 ms. A first version took 1480 ms: it resolved the reference of every macro expansion of every header before matching its line, read each macro's shape twice and copied each record twice; those were removed. The rest is the batches' text and the `#ifdef` lines, about 10 ms per context with `std::libc`, and the records' definitions. The address probe was left as it is: its cost is unchanged by the batches, which probe at point 0 what the old parse probed, and the per-place probes after own lines are few.
- **Size.** By `## Verification`'s formula, `src/` grows by 1071 − 453 = 618 counted lines, 353 over the budget of 265, and 1591 − 626 = 965 in all, against about 410. The plan's estimate of +400 −150 left out the machinery each step needs once written: the point batches (`probed_macros`, `probe_text`, `read_probes`, `place_macros`), the cache's own records, removals, pastes and definitions, the question source at a place, the binding rows (`macro_here`, `declaration_in`, `defining_line_below`), the declared names' uses on both sides, the member question, the computation of `##` names and their warnings, and the `pop_macro` warnings; every line serves a row of the plan. My choice pending the user's review.
- **Audit round 1, guards that define.** The auditor found that a guard writes libclang's reading of a macro into C the configured compiler compiles, where libclang reads its own compiler headers: `atomic_load` of clang's `stdatomic.h` is `__c11_atomic_load(…)`, which gcc does not know, and the `.c`'s top block wrote it for every name the module spells. The rule the fix restores: a guard changes a name only where the translation unit's definition there differs from the piece's module's, so text the configured compiler already reads as its module does keeps that compiler's definition. A copy in a `.c` compares its module's record at the generic's place with the reading module's at the copy's place, after the hoisted lines for the prototype and after every own line for the definition (`MacroPlace`, `same_definition`: one text from one place); a header's piece, whose readers are not known, and the `.c`'s top block compare with every module whose C file has headers, after them (audit round 2: a reader's own headers come after its imports' and may define the name again, `#undef N` / `#define N 2` in `app.h` beside `lib.h`'s `N 1`). Readers: every `guarded` and `module_macros` call, in `emit_c.cpp` only. What stays: where the reading module defines the name otherwise, the copy gets libclang's text, which a compiler header that defines it per compiler makes the wrong one; recorded in c-headers.md with the restructuring that closes it (header macros' definitions from the configured compiler's `-E -dM`). My choice pending the user's review.
- **Audit round 1, a `shape_unknown` record in the module's own C.** The top block only undefines, so the module's own code reads the definition the compiler has, which its value probe typed; the stand-in text reaches only text read where a module that reads it defines the name otherwise, as the warning says.
- **Audit round 1, the warning's cause.** `shape_unknown` is set wherever no expansion tells the definition in effect: after a `pop_macro`, for a replacement list that does not balance, after a failed probe parse. The warning no longer names `#pragma pop_macro`: `Cove cannot tell which of the definitions of 'F' is in effect here, so …`; the spec names the causes.
- **Audit rounds 2 and 3, header pieces.** Round 1's fix let a header's piece keep the including file's definition of a name its module defines, on the claim that the including file reads the same headers; it reads its own after its imports', which may define the name again, so `lib`'s instance `struct Box<int> { int items[BOX_N]; }` took `app.h`'s `BOX_N 2`. Round 2's fix compared with every module of the program, which set nearly every macro a piece spells, since a module whose C file lacks the header has no definition of it, wrote libclang's text into the `.c`'s top block and a `shape_unknown` stand-in into the module's own code. The rule now: a header's piece is set where one of its readers, the modules whose C files hold its module's headers after their imports' (`header_readers`: its module and those whose components reach its component through `Program::dependencies`), has another definition after its headers; a copy in a `.c` where its reading module has another at the copy's place; the `.c`'s top block only undefines the names its headers do not define (`undefined_macros`), as before this branch, since its translation unit reads its own headers. `macro_guards` pins it with `boxes.cove` and `rebox.h` (an importer's own header defines the name again) and `popped.cove` (a `pop_macro` header beside modules whose C files lack it, its own code and its `inline` copy reading C's `V 1`). What stays: a module whose `.c` includes another's header only for a copy's impl (`copy_includes`' `impl_modules`), outside its dependencies, is not among the readers, so a definition of the name there that differs is not set; my choice pending the user's review, as is the cap of three rounds this reached.
