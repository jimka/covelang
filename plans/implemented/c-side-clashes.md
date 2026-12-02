---
depends-on: [c-declaration-records, macro-definitions]
---

# C-Side Clashes — Implementation Plan

## Overview

Cove prints C names (mangled symbols, `[[export]]` names, results structs, generic copies and instances) and C declarations of them in headers, then leaves to the C compiler errors it could find in its own tables. Each was confirmed with `cove emit` and gcc at the tip (3ad0fc7):

- `[[export("puts")]] double f(double x)` beside `stdio.h`, `[[export("twice")]]` after a `twice(x)` macro, and `struct [[export("tm")]]` beside `time.h` pass Cove; C fails, partly at a header line ([src/sema/collect.cpp:504](src/sema/collect.cpp#L504) compares Cove names only with each other).
- `Box<int *>` and `Box<struct int_ptr>` (a C tag) both print `struct main__Box__int_ptr`; the second definition is dropped by its guard and takes the first's layout, silently ([src/backend/instances.cpp:119](src/backend/instances.cpp#L119), [180](src/backend/instances.cpp#L180)). A function `f` of module `a` with several results and a struct `ret` of module `a::f` both print `struct a__f__ret`.
- An exported `int table[] = {1, 2, 3};` and an exported `struct { int x; } anon;` get no header declaration, so importers fail with "undeclared" ([src/backend/emit_c.cpp:709](src/backend/emit_c.cpp#L709)). An exported `constexpr` is `extern const` in the header and `constexpr` in the `.c`, which gcc rejects in the module itself ([emit_c.cpp:646](src/backend/emit_c.cpp#L646)). An exported `int t[sizeof(s)]` with a `static` `s` names `s` in the header, where it is undeclared.
- An own `#define TWICE (PAGE * 2)` beside a Cove `int PAGE` prints `PAGE` in the expansion, while the generated C calls the variable `main__PAGE` (found by plan G's planner).
- A single-result mock's fake is checked only by `_Generic` in C ([src/backend/mocks.cpp:101](src/backend/mocks.cpp#L101)), so the error names `_Generic` and `cove check` never reports it.
- Mutually recursive `[[inline]]` calls pass Cove; gcc fails with "function not inlinable" and clang silently compiles ordinary calls ([src/sema/check_inline.cpp:150](src/sema/check_inline.cpp#L150)).

This plan adds one table of the C names the generated C defines, which reports two owners of one name, and one check of each Cove declaration against the C of every module whose generated C holds it, asked of libclang as the macro questions are. The header items become rules of what a header can declare, and the mock and inlining items become checks in the checker. It touches `src/sema/` (collect, lookup, the checker, the header reader's fill loop), `src/backend/` (instances, emit_c) and `src/modules/module_graph.cpp`.

**Size budget (hard):** `src/` may grow by at most **230 code lines** net, about **360** with comments and blank lines, counted by `## Verification`'s formula against `feature/macro-definitions`. The estimate is about 227 added and 12 removed.[^budget] Tests and documents are not counted.

---

## Architecture Decisions

### One table of printed C names, extending the whole-program check

`check_mangled_collisions` ([src/sema/collect.cpp:504](src/sema/collect.cpp#L504)) is the precedent: it maps each symbol's C name to the first symbol that prints it and reports a second. It becomes `claim_symbol_names`, which records each name in `Program::printed_names` (a `PrintedNames`), and the backend records into the same table the names it finds while printing.[^table-precedent]

| Printed name | Recorded by | Owner |
|---|---|---|
| a symbol's C name (function, variable, typedef, enumerator, tag) | `claim_symbol_names` | the `Symbol` |
| `<C name>__ret` of a function with several results, not generic | `claim_symbol_names` | the `Symbol`, as a tag |
| a copy's name, and its `<copy>__ret` | `Instances::copy_name`, on a new copy | the generic `Symbol` and the type arguments |
| an instance's name | `Instances::register_instance`, on a new instance | the instance's `TagInfo` |

Tags are kept apart from other names, as C keeps them apart: `struct [[export("thing")]] T` beside `[[export("thing")]] int count;` is valid. A second owner of one name gets the existing message, `the C symbol name '<name>' of <what> collides with <what> in module '<m>'`, and the note `other declaration is here` when the two places differ.

| Names | Result |
|---|---|
| `Box<int *>` then `Box<struct int_ptr>`, `int_ptr` a C tag | error at `Box`: `the C symbol name 'main__Box__int_ptr' of the instance 'Box<struct int_ptr>' collides with the instance 'Box<int *>' in module 'main'` |
| `get<int *>` then `get<struct int_ptr>` | the same for `the copy 'get<struct int_ptr>'` |
| `(int, int) f()` in `a`, `struct ret` in `a::f` | error: `the C symbol name 'a__f__ret' of …` |
| `Box<int>` printed in two modules | one owner, no error |

### Each Cove declaration is checked against the C of each module that prints it, by libclang

C decides whether two declarations of one name fit: compatible types, kinds, linkage, tag definitions. Cove does not re-implement those rules. For each declaration whose C name some C file of the program declares or defines as a macro, the checker asks libclang to read, after the C file of a module, a declaration that stands for the one Cove prints. An error there is Cove's error, with libclang's text.[^question-precedent]

Which modules a declaration's check reads:

- **Printing modules.** Those whose generated C holds the declaration: its own module; for an exported function or variable (or a static a test file names), each module whose `.c` includes its module's header (`add_imports`); for a type, typedef or enumerator, each module whose types header includes its module's (`Program::includes_types_of`). There a macro of the name is an error, and so is any declaration libclang rejects beside Cove's.
- **Every other module**, for a function or variable with external linkage, when its C file declares the name as a function or variable. C requires one type for such a name across the program (C23 6.2.7), and the linker joins them.

| Cove declaration | C of a module | Result |
|---|---|---|
| `[[export("puts")]] double shout(double x)` | its own module has `stdio.h` | `the C name 'puts' of function 'shout' clashes with the C of module 'main': libclang reports "conflicting types for 'puts'" (spec 3.6)` |
| `[[export("on_event")]] void handle(int code)` | `events.h`: `void on_event(int);` | passes |
| `struct [[export("tm")]] Moment { int a; }` | `time.h` | `… of struct 'Moment' clashes with …: libclang reports "redefinition of 'tm'"` |
| `struct [[export("handle_s")]] Handle { int fd; }` | `struct handle_s;` only | passes |
| lib's `[[export("labs")]] int my_abs(int x)` | module `reader`, not importing lib, has `stdlib.h` | the clash, naming module `reader` |
| lib's `[[export("twice")]] int g(int x)` | main imports lib and has `#define twice(x) ((x) * 2)` | `function 'g' cannot have the C name 'twice' in module 'main': its '#define' on line 6 defines it as a function-like macro, which replaces it in the generated C (spec 2.4)` |

The macro rule is the one locals already follow (`macro_collision_message`): an object-like macro, or a function-like one for a function or a pointer to a function, in the module's headers or anywhere in its own lines.[^macro-anywhere]

The declaration a question writes, after `#undef <name>` so that only declarations are compared:

| Cove symbol | Question text |
|---|---|
| function, external | `double puts(double);` (`c_declaration` of `Decl::sem`) |
| function, internal | `static int lib__helper(void);` |
| variable | `extern int lib__n;` or `static int lib__n;`, with `thread_local` when the group has it |
| typedef | `typedef int main__Count;` |
| enumerator | `enum { main__RED };` |
| tag with a body | `struct tm { char cove_probe__; };`, `enum c { cove_probe__ };` |
| tag without one | `struct main__node;` |

Cove tags the type names are declared before it by `add_cove_tags` with `by_value` false, as macro questions do. A declaration whose type holds an array, a return type list or an unknown type without a spelling is not asked: Cove's types keep no array size, and C compares those where both are declared.[^unasked]

### An own macro may not spell a Cove declaration's name

An own `#define` whose replacement list (`CName::uses`, which `macro-definitions` records per definition) spells a name that the module sees unqualified as a Cove declaration, whose C name is another spelling, is an error at its line. The expansion is C, which looks the spelling up where the macro expands, and the generated C has no declaration of that spelling.[^macro-spelling]

| Own line | Cove declaration | Result |
|---|---|---|
| `#define TWICE (PAGE * 2)` | `int PAGE = 4;` | `'#define TWICE' spells 'PAGE', but the generated C names the Cove declaration 'PAGE' 'main__PAGE', so the expansion does not reach it; pass it as an argument of a function-like macro (spec 2.4)` |
| `#define TWICE(p) ((p) * 2)`, called `TWICE(PAGE)` | `int PAGE = 4;` | passes: the argument is a value, printed `main__PAGE` |
| `#define SHOUT(s) puts(s)` | `[[export("puts")]] …` | passes: the C name is `puts` |
| `#define MAKE (struct Pair){1, 2}` | `struct Pair { int a; int b; }` | error: `'Pair' … 'main__Pair'` |

### What a header can declare

A module's header declares each exported variable and function, and each static a test file names (spec 7.9).

- **Unsized arrays.** The header branch of `emit_declarations` always writes the declaration: `extern int lib__table[];` is valid C, and the checker rejects the only other type a second declaration cannot repeat.
- **A type that defines a struct, union or enum.** A function with a definition (declared again by its prototype) or a variable its header declares, whose type defines a tag at any depth of its declarator, is an error: `struct { int x; } origin;`, `enum { A, B } *mode;`. C would read each declaration as a new type.
- **Statics.** A declaration the header prints, and a reached `constexpr`'s initializer, which the header defines, may not name a static of its module that the header does not declare (one no test file names): `int sized[sizeof(scratch)];` with `static int scratch[4];` is an error at `scratch`.
- **`constexpr`.** A file-scope `constexpr` object is static, as its internal linkage in C makes it (C23 6.2.2). An importer naming one gets `'LIMIT' is static in module 'lib', as a file-scope 'constexpr' object is in C (C23 6.2.2)`; a module gives other modules a constant with an `enum`.[^constexpr]

### A single-result fake is checked by Cove

`check_mock` compares the fake with `f`'s type for one result as it already does for several: the fake's type, or its pointee for a pointer, must be a function type that `matches_trait_type` accepts. An unknown fake is left to the `_Generic`, which stays in the printed C for the types Cove cannot compare. `trait_types_match` compares tags with `same_type`, so `c-declaration-records`' declared-only C tag counts as the same type as a definition of its kind and name, as C counts it.

### `[[inline]]` refuses a call whose callee leads back to the caller

`check_inline_calls` first finds each call's other reasons. The calls with none form a graph from caller to callee. A call is then refused when its callee reaches its caller in that graph, the callee itself included. That one rule replaces the self-call branch of `inline_refusal`, whose message stays for the self case.[^inline-graph]

| Calls | Result |
|---|---|
| `[[inline]]` call of `fact` inside `fact` | `a function cannot inline a call to itself`, as today |
| `ping` forces `pong`, `pong` forces `ping` | both calls: `cannot inline 'pong()': its '[[inline]]' calls lead back to 'ping', so the inlining would never end (spec 7.5)`, and the same for `ping()` |
| `f` forces `g`, `g` forces `h` | passes |
| `g` forces `f`, refused because `f` takes `...`; `f` forces `g` | `f`'s call passes: the refused call is no edge |

---

## Public API

```cpp
// src/sema/symbols.h
/** What a C name the generated C defines at file scope belongs to (spec 3.6). */
struct PrintedName {
    const void *owner = nullptr;          // the Symbol (its results struct too), a copy's generic Symbol, an instance's TagInfo
    std::vector<const SemType *> args;    // a copy's type arguments; empty otherwise
    std::string what;                     // as messages name it: `function 'f'`, `the instance 'Box<int *>'`
    const Module *module = nullptr;       // the module messages name
    Loc loc;                              // where a clash is reported
};

/** The C names the generated C defines at file scope, tags apart from other names, as C keeps them (spec 3.6). */
class PrintedNames {
public:
    /** Record `c_name` for `name`; when another owner holds it, report the clash at `name.loc` and return false. */
    bool claim(const std::string &c_name, bool tag, PrintedName name);

private:
    std::unordered_map<std::string, PrintedName> _names;  // by `c_name`, a tag's after `tag `
};

// src/program.h
struct Program {
    PrintedNames printed_names;                    // filled by claim_symbol_names and the backend
    std::unordered_set<std::string> c_identifiers; // every name a C file declares, defines as a macro or tags, and the predefined macros; set by CReader::read
    /** Whether the types header of `component` includes that of `other`, at any depth, or is it. */
    bool includes_types_of(size_t component, size_t other) const;
};
/** Add to `included` the modules `module` imports directly, then those they re-export, each once (moved from emit_c.cpp). */
void add_imports(std::vector<const Module *> &included, const Module &module);

// src/sema/collect.h
/** Every symbol with a C name, traits left out, by module and then source order. */
std::vector<const Symbol *> printed_symbols(const Program &program);

// src/sema/check_internal.h (Checker)
void check_c_names();
void check_c_name(const Module &module, const Symbol &sym, bool printed);
std::string standing_declaration(const Symbol &sym, MacroQuestion &question);
void check_own_macro_spellings(const Module &module);
void report_repeated_tag(const Decl &decl);
const Decl *_in_header = nullptr;   // the declaration whose text the module's header prints, while its expressions are checked

// src/backend/instances.h
Instances(TypeTable &types, const ImplTable &impls, Mocks &mocks, PrintedNames &printed);
```

---

## Internal Structure

`check_c_name`, for module `module` and symbol `sym`, `printed` as `## Architecture Decisions` defines it:

```cpp
// 1. printed: replacing_macro at Types line 0, else at Code after every own line (AFTER_OWN_LINES)
//    -> error macro_collision_message(module, "<describe_symbol> cannot have the C name '<c>' in module '<m>'", *macro, false)
// 2. declared: printed ? find_in_c_file(module, key) for the name, or for c_tag_key(kind, name) of each tag kind
//              : external(sym) && the entry's values hold the name with kind Function or Variable
// 3. text = standing_declaration(sym, question); empty -> return
// 4. answer = c_reader->ask(module, question.declarations + "#undef <c>\n" + text, question.tags, AFTER_OWN_LINES)
//    answer.problem -> error "the C name '<c>' of <describe_symbol> clashes with the C of module '<m>': libclang reports \"<problem>\" (spec 3.6)"
```

`AFTER_OWN_LINES` is `std::numeric_limits<uint32_t>::max()`, the place after every own line: a declaration conflicts with C's wherever either stands, unlike a macro, so the question reads the whole C file.

`check_c_names` takes `printed_symbols`, skips generic symbols, those with an empty C name and those `Program::c_identifiers` does not hold, and calls `check_c_name` for each module of the program. It then calls `check_own_macro_spellings` for each module.

`check_own_macro_spellings` walks the module's own macro definitions (`Context::own_macros` entries, `CName::directive` not 0, each name and directive once). For each name of a definition's `uses`, `find_unqualified(module.scope, name)` gives the Cove symbol it names; one whose C name differs from the spelling is the error, at `Loc{file, directive_lines[directive - 1].first, 1}`.

---

## Ordered Implementation Steps

1. **The table.** Add `PrintedName` and `PrintedNames` to [src/sema/symbols.h](src/sema/symbols.h) and `Program::printed_names` to [src/program.h:244](src/program.h#L244). Define `PrintedNames::claim` in [src/sema/collect.cpp](src/sema/collect.cpp) beside `Symbol::is_type`, with the message and note of `check_mangled_collisions`, the note only when `loc` differs. Check: `grep -n 'class PrintedNames' src/sema/symbols.h`.
2. **Symbol claims.** Split the sorted list out of `check_mangled_collisions` ([collect.cpp:504](src/sema/collect.cpp#L504)) into `printed_symbols`, declared in `collect.h`; rename the rest `claim_symbol_names(Program &)`: claim each symbol (`tag` for `SymbolKind::Tag`) and, for a non-generic function whose `decl->group->base->kind == TypeKind::Results`, `<C name>__ret` as a tag, `what` `the results struct of <describe_symbol>`. Check: `tests/errors/mangled_collision` still passes; `grep -n 'check_mangled_collisions' src/` finds nothing.
3. **Backend claims.** Give `Instances` a `PrintedNames &_printed` ([src/backend/instances.h:41](src/backend/instances.h#L41)), passed `program.printed_names` at [emit_c.cpp:1178](src/backend/emit_c.cpp#L1178). In `copy_name`'s new-copy branch ([instances.cpp:208](src/backend/instances.cpp#L208)) claim the name, owner `{&generic, args}`, `what` `the copy '<name><<args by describe_type, joined by ", ">>'`, place `generic.loc`, and `<name>__ret` as a tag when the generic's group base is `TypeKind::Results`. In `register_instance`'s new branch ([instances.cpp:122](src/backend/instances.cpp#L122)) claim `struct_name(instance)` as a tag, owner `&instance`, `what` `the instance '<describe_type(tag_type)>'`, place `instance.sym->loc`.
4. **Reach helpers.** Move `add_imports` from [emit_c.cpp:722](src/backend/emit_c.cpp#L722) to [src/modules/module_graph.cpp](src/modules/module_graph.cpp), declared in `program.h`. Add `Program::includes_types_of` beside `Program::dependencies` ([module_graph.cpp:412](src/modules/module_graph.cpp#L412)): a depth-first walk of `dependencies` with a seen list. Check: `grep -n 'void add_imports' src/` lists one definition.
5. **C identifiers.** In `CReader::read`'s loop over every context entry ([src/sema/c_headers.cpp:2406](src/sema/c_headers.cpp#L2406), the loop that fills `c_macros`), also insert each entry's typedef and value names and each tag key's name after its keyword into `Program::c_identifiers`, then every name of `program.predefined_macros.macros`.
6. **The C check.** Create `src/sema/check_c_names.cpp` (license header) with `check_c_names`, `check_c_name` and `standing_declaration` as above, and three helpers in an anonymous namespace: `prints(program, module, sym)`, `external(sym)` (a function, or a variable not `constexpr`, that is not static or a test file names) and `spellable(type)` (false for a null type, an array, a return type list or an unknown without a spelling, through `type_parts`). Call `checker.check_c_names()` after `check_inline_calls()` in `check_types` ([src/sema/check.cpp:410](src/sema/check.cpp#L410)). Questions need `_program.c_reader`, as `macro_call_type` does.
7. **Own macro spellings.** Add `check_own_macro_spellings` to the same file, called from `check_c_names`.
8. **Header declarations.**
    - In `emit_declarations`' variable branch ([emit_c.cpp:704](src/backend/emit_c.cpp#L704)) write the declaration when `!statics`, else when `!has_unrepeatable_type(decl->type) && !constexpr_static`; delete `unsized`. Delete `const_text` from `variable_declaration_text` ([emit_c.cpp:648](src/backend/emit_c.cpp#L648)), which only an exported `constexpr` reached.
    - Add `report_repeated_tag` in `check.cpp`, called for each decl of a group in `check_definitions` after `check_group`: for a symbol of kind Function with a definition, or Variable that is not static or that a test file names, walk `decl->type` through its derived layers; a `TypeKind::Tag` whose tag has a body is the error `'<name>' is declared twice in the generated C, but its type defines a <struct|union|enum>, which each declaration would define anew; give it a tag or a typedef (spec 7.4)`.
    - In `check_group` ([check.cpp:68](src/sema/check.cpp#L68)), at file scope, set `_in_header` to the group's first decl when it is its symbol's primary declaration (`definition`, else `decl`) and the symbol is a function or variable that is not static or that a test file names; keep it set for the base and declarator expressions, and for the initializer only of a `constexpr` the header defines (a static a test file names; an exported variable's initializer is printed in its `.c`); reset it after the decls. `note_static_use` ([check_inline.cpp:113](src/sema/check_inline.cpp#L113)) reports a static object of the module that no test file names while `_in_header` is set: `'<s>' is static in its module, but the module's header prints it in the declaration of '<d>' (spec 7.4)`.
    - In collect ([collect.cpp:270](src/sema/collect.cpp#L270), [325](src/sema/collect.cpp#L325)) a variable is static when its group's storage has `STORAGE_STATIC` or `STORAGE_CONSTEXPR`. In `lookup_exported`'s static error ([src/sema/lookup.cpp:286](src/sema/lookup.cpp#L286)) add `, as a file-scope 'constexpr' object is in C (C23 6.2.2)` when the symbol's group is `constexpr`.
    - Check: `cove emit` of the overview's lib/main pair declares `extern int lib__table[];`.
9. **Mocks.** In `check_mock` ([src/sema/tests.cpp:354](src/sema/tests.cpp#L354)) add the one-result branch after the several-results one: the error `the fake must have the type of '<f>', '<describe_type(type)>', but it has '<describe_type(fake)>' (spec 7.9)` at the fake. In `trait_types_match`'s Tag case ([src/sema/types.cpp:170](src/sema/types.cpp#L170)) return `same_type(a, b)`. Rewrite the comment above the `_Generic` in `mock_text` ([mocks.cpp:98](src/backend/mocks.cpp#L98)): it keeps C's check of the types Cove cannot compare.
10. **Inline cycles.** In [src/sema/check_inline.cpp](src/sema/check_inline.cpp) drop the self-call line from `inline_refusal`; add `leads_back(forced, from, target)` (a walk with a seen set; `from == target` holds); restructure `check_inline_calls` into the reasons pass, the graph, the cycle pass and the existing report loop.
11. **Tests and documents** of the sections below; ARCHITECTURE.md items 3 (`claim_symbol_names`, the table), 4 (`check_c_names`, the header rules, the cycle rule) and 5 (the backend's claims), and the `.agents/ssot` lines of `## Documentation Impact`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/symbols.h`, `src/program.h` |
| Modify | `src/sema/collect.cpp`, `src/sema/collect.h`, `src/sema/lookup.cpp` |
| Modify | `src/modules/module_graph.cpp` |
| Modify | `src/sema/c_headers.cpp` |
| Create | `src/sema/check_c_names.cpp` |
| Modify | `src/sema/check_internal.h`, `src/sema/check.cpp`, `src/sema/check_inline.cpp`, `src/sema/tests.cpp`, `src/sema/types.cpp` |
| Modify | `src/backend/instances.h`, `src/backend/instances.cpp`, `src/backend/emit_c.cpp`, `src/backend/mocks.cpp` |
| Create | `tests/diagnostics/c_name_clashes/` (`main.cove`, `lib.cove`, `reader.cove`, `events.h`, `expected.txt`) |
| Create | `tests/diagnostics/printed_name_clashes/` (`main.cove`, `tags.h`, `expected.txt`) |
| Create | `tests/diagnostics/header_declarations/` (`main.cove`, `lib.cove`, `expected.txt`) |
| Create | `tests/errors/results_struct_clash/` (`main.cove`, `a.cove`, `a/f.cove`, `expect`) |
| Create | `tests/errors/constexpr_static/` (`main.cove`, `lib.cove`, `expect`) |
| Create | `tests/run/exported_variables/` (`main.cove`, `lib.cove`, `expected.txt`) |
| Modify | `tests/diagnostics/inlining/` (`main.cove`, `expected.txt`), `tests/project/test_mocks.sh` |
| Modify | `docs/spec.md`, `docs/rationale.md`, `ARCHITECTURE.md` |
| Modify | `.agents/ssot/generics.md`, `multiple-return-values.md`, `generated-c.md`, `inlining.md`, `tests.md`, `mangling.md`, `lowering.md` |

---

## Expected Behaviour

The texts after `libclang reports` are libclang 18's.

| # | Input | Result | Test |
|---|---|---|---|
| 1 | main: `import c "stdio.h";`, `[[export("puts")]] double shout(double x) { return x; }` | `the C name 'puts' of function 'shout' clashes with the C of module 'main': libclang reports "conflicting types for 'puts'" (spec 3.6)` | diagnostics `c_name_clashes` |
| 2 | `events.h` `void on_event(int code);`, `[[export("on_event")]] void handle(int code) {…}` | no diagnostic | same |
| 3 | `import c "time.h";`, `struct [[export("tm")]] Moment { int a; }` | `the C name 'tm' of struct 'Moment' clashes …: libclang reports "redefinition of 'tm'"` | same |
| 4 | `events.h` `struct handle_s;`, `struct [[export("handle_s")]] Handle { int fd; }` | no diagnostic | same |
| 5 | lib `[[export("twice")]] int g(int x)`; main imports lib, line 6 `#define twice(x) ((x) * 2)` | at lib's `g`: `function 'g' cannot have the C name 'twice' in module 'main': its '#define' on line 6 defines it as a function-like macro, which replaces it in the generated C (spec 2.4)` | same |
| 6 | lib `[[export("labs")]] int my_abs(int x)`; `reader.cove` `import c "stdlib.h"; long h(void) { return labs(-1); }`; main imports lib and reader | at `my_abs`, one clash naming module `main` (it prints lib's header and its C has `stdlib.h` through reader), one naming module `reader`, each `"conflicting types for 'labs'"` | same |
| 7 | `Box<int *> a` then `Box<struct int_ptr> b`, `tags.h` `struct int_ptr { double a; double b; };` | at `Box`: `the C symbol name 'main__Box__int_ptr' of the instance 'Box<struct int_ptr>' collides with the instance 'Box<int *>' in module 'main'`, no note | diagnostics `printed_name_clashes` |
| 8 | `get<int *>(nullptr)` then `get<struct int_ptr>(…)` | the same for `the copy 'get<struct int_ptr>'` and `the copy 'get<int *>'` | same |
| 9 | `a.cove` `(int, int) f()`, `a/f.cove` `struct ret { double x; }` | error containing `the C symbol name 'a__f__ret'` | errors `results_struct_clash` |
| 10 | lib `int table[] = {1, 2, 3};`, `struct [[export("thing")]] Thing { int n; }`, `[[export("thing")]] int thing = 4;`; main prints `lib::table[1] + lib::thing` | prints `6` | run `exported_variables` |
| 11 | lib `struct { int x; } origin;` | `'origin' is declared twice in the generated C, but its type defines a struct, …` | diagnostics `header_declarations` |
| 12 | lib `static struct { int y; } hidden;` | no diagnostic | same |
| 13 | lib `static int scratch[4];` `int sized[sizeof(scratch)];` | at `scratch` in `sized`: `'scratch' is static in its module, but the module's header prints it in the declaration of 'sized' (spec 7.4)` | same |
| 14 | lib `#define TWICE (PAGE * 2)` with `int PAGE = 4;` | at the `#define`'s line: `'#define TWICE' spells 'PAGE', but the generated C names the Cove declaration 'PAGE' 'main__PAGE'…` with the module's prefix | same |
| 15 | lib `#define TWICE(p) ((p) * 2)`, `int y = TWICE(PAGE);` | no diagnostic | same |
| 16 | lib `constexpr int LIMIT = 4;`, main `return lib::LIMIT;` | `'LIMIT' is static in module 'lib', as a file-scope 'constexpr' object is in C (C23 6.2.2)` | errors `constexpr_static` |
| 17 | `test::mock(lib::f, g)`, `int f(int x)`, `static long g(long x)` | `the fake must have the type of 'lib::f', …` (the row that expected `_Generic`) | project `test_mocks.sh` |
| 18 | a test `fake_pointer` mocking `dep::plain` with `static int (*const nine_ptr)(int) = nine;` | passes, `dep::via_plain()` is 9 | project `test_mocks.sh` (mocks_test.cove) |
| 19 | `int ping(int n) { [[inline]] return n <= 0 ? 0 : pong(n - 1); }` and `pong` forcing `ping` | the two cycle errors of the inlining table | diagnostics `inlining` |
| 20 | the existing `fact` and `count` rows | unchanged | same |
| 21 | the existing `mangled_collision`, `impl_mangled_collision`, `c_struct_mangled_collision` | unchanged | errors |

---

## Verification

- `make` builds with clang-tidy as the gate; `make test` through the guarded wrapper passes with the rows above.
- `grep -rn 'check_mangled_collisions' src/` and `grep -n 'unsized' src/backend/emit_c.cpp` find nothing.
- `cove emit` of row 10's lib shows `extern int lib__table[];` in `lib.cove.h`.
- Size: `git diff -U0 feature/macro-definitions -- src/ | grep -E '^[+-]' | grep -vE '^(\+\+\+|---)' | grep -vE '^[+-]\s*($|//|/\*|\*)'` lists the counted lines. The `+` lines minus the `-` lines must stay at or below 230, and all `+` lines minus all `-` lines, comments and blank lines included, near 360.

---

## Documentation Impact

- `docs/spec.md`:
    - 2.2: a file-scope `constexpr` object is static, as its internal linkage in C makes it (C23 6.2.2); an `enum` gives other modules a constant.
    - 2.4, the macro-collision bullet: nor may a macro of the C file of a module whose generated C declares a Cove declaration replace its C name (3.6), in its headers or any of its own lines. An own `#define` may not spell the name of a Cove declaration whose C name is another spelling, with row 14's example and its fix.
    - 3.6: the whole-program check covers results structs, copies and instances, tags apart from other names, with rows 7 and 9. A new paragraph: each declaration's C name against the C of the modules that print it and, with external linkage, every module's declarations of it, read by libclang, with rows 1, 2, 5 and 6; the cases Cove cannot compare.
    - 7.4, the header bullet: unsized arrays declared incomplete; a function or header-declared variable whose type defines a tag is an error; a header's declaration may not name a static the header does not declare.
    - 7.5: the cycle rule replaces "or is the function the call is in, whatever its type arguments".
    - 7.9: Targets: the fake's type is checked, a function or a pointer to one; Lowering: the `_Generic` keeps C's check where Cove cannot compare.
- `docs/rationale.md`: the Modules section's mangling paragraph gains the C-side check (what: rows 1, 5 and 7 beside their C; why: the C compiler reported these at header lines; cost: one libclang question per declaration whose C name a C file declares, none in a program without `[[export]]` clashes; not chosen: the footnotes [^question-precedent] and [^constexpr]). The Inlining section gains the cycle rule, the Mocks section the fake's type.
- `ARCHITECTURE.md` items 3, 4 and 5.
- `.agents/ssot/generics.md`: delete "two instances or copies whose names clash (…) are reported by the C compiler, two impl heads by Cove".
- `.agents/ssot/multiple-return-values.md`: delete the `__ret` gap.
- `.agents/ssot/generated-c.md`: delete the `constexpr` gap; add the plan choices (the libclang check, the macro rule anywhere in the file, own macros spelling Cove names) and the gaps of `## Non-Goals` that leave a comparison to the C compiler.
- `.agents/ssot/inlining.md`: delete the cycle clause of the gap line.
- `.agents/ssot/tests.md`: the reached-static gap keeps only "a reached static whose declaration names a macro its `.cove` file defines does not compile in the header"; the mocks plan choice gains the fake's type check.
- `.agents/ssot/mangling.md`: the whole-program check's coverage, tags apart.
- `.agents/ssot/lowering.md`: the plan choice that a file-scope `constexpr` is static.

---

## Potential Challenges

- `prints` walks imports for each prefiltered symbol and module: only names some C file declares reach it, so a program without `[[export]]` clashes asks nothing.
- `macro_collision_message` ends in `(spec 2.4)`, where the macro rule is stated; the question's error cites 3.6.
- The order of diagnostics follows `printed_symbols` and then `program.modules`, both fixed, so `expected.txt` is stable.
- `macro-definitions` changes `replacing_macro` into a wrapper of `macro_at` and gives `ask` its `line`; this plan uses both as that plan leaves them.

---

## Critical Files

- [src/sema/collect.cpp:504](src/sema/collect.cpp#L504): `check_mangled_collisions`, the precedent of the table.
- [src/sema/check_macros.cpp:18](src/sema/check_macros.cpp#L18): `add_cove_tags` and `macro_call_type`, the precedent of the question.
- [src/sema/c_headers.cpp](src/sema/c_headers.cpp): `find_in_c_file` (2259), `replacing_macro` (2284), `CReader::ask` (2375), the `c_macros` loop (2406).
- [src/sema/names.cpp](src/sema/names.cpp): `macro_collision_message`.
- [src/backend/emit_c.cpp](src/backend/emit_c.cpp): `has_unrepeatable_type` (629), `emit_declarations` (662), `add_imports` (722), `emit_top_level_group`'s `in_header` (979).
- [src/backend/instances.cpp](src/backend/instances.cpp): `register_instance` (119), `copy_name` (180).
- [src/sema/check_inline.cpp](src/sema/check_inline.cpp): `inline_refusal`, `note_static_use`, `check_inline_calls`.
- [src/sema/tests.cpp:322](src/sema/tests.cpp#L322): `check_mock`.
- [plans/c-declaration-records.md](plans/c-declaration-records.md) (`CKind`, `c_tag_in`, `SemType::spelling`) and [plans/macro-definitions.md](plans/macro-definitions.md) (`macro_at`, `ask`'s place, `Context::own_macros`).

---

## Non-Goals

- Copy and instance names against C declarations: they are Cove's `__` forms of a Cove name, so only C written against Cove's output declares them, and C reports such a clash at the copy's or instance's line. Asking libclang from the backend would need the checker's question machinery there.
- The headers a module includes only for copies or impl functions (`copy_includes`): those translation units are not among the printing modules, and C reports a clash there at the header declaration's mapped line.
- A declaration whose type holds an array, a return type list or an unspelled unknown: not compared, as Cove's types keep no array size; the C compiler compares it where both declarations meet, and the gap is recorded in generated-c.md. The fix is array sizes in `SemType`, beyond this plan.
- In a module that does not print the name, a function declaration that a macro of the same header hides (CDeclarations leaves it out) is not compared.
- `sizeof` of another module's unsized array: the header declares it incomplete, as C does, and C reports the `sizeof`.
- Exported compile-time constants as `constexpr`: see [^constexpr]; std keeps its `enum`s.
- A `static` variable whose type defines a struct, used above its definition: it has no forward declaration, as today, and C reports the use.

---

## Notes

[^budget]: Estimate by step: the table +30; symbol claims +6 −1; backend claims +12; reach helpers +16; C identifiers +6; the C check file +80; own macro spellings +16; header declarations +28 −8; mocks +9; inline cycles +24 −3. Total about +227 −12.

[^table-precedent]: `check_mangled_collisions` already holds the rule and its message; widening its map to every name the generated C defines keeps one decision point. Copies and instances are found only while printing (`Instances` registers them), so the backend claims them there, into the table the collection stage filled. `collect_impls`' `type_symbol` check (`'X' has the C name form 'f' of 'Y'`) stays: it is about impl function names before printing, and its message says which impl.

[^question-precedent]: Macro calls, roles and `noreturn` (c-declaration-records) are already asked of libclang after the module's C file, with Cove tags declared by `add_cove_tags`. Rejected: comparing with `matches_trait_type`, which treats an unknown type as matching, compares tags by identity, ignores array sizes and does not know that an enum is compatible with its underlying type, each a false answer one way or the other; and a table of C names with their types alone, which would need the same compatibility rules. Cost: a question is asked only for a declaration whose C name a C file of the program declares or defines as a macro (`Program::c_identifiers`), which a program without clashes or matching `[[export]]` declarations never has.

[^macro-anywhere]: A macro is checked in the module's headers (the header declaration, before the `.c`'s own lines, meets them) and after all its own lines (the module's code below an own `#define` prints the name). An own `#define` below every use would not break the C; the rule still reports it, as the spec states the rule for the whole file, which is simpler than checking each use's place and keeps a later use from breaking silently.

[^unasked]: `spelled` writes every array as `[1]`, so a question for `int m[3][4]` would report a conflict C does not have. A return type list has no C spelling of its own in a question.

[^macro-spelling]: Rejected: printing such macros with the C name (rewriting `PAGE` to `main__PAGE` in the replacement list), which changes the macro's meaning where a local `PAGE` is in scope at its expansion, as C looks the spelling up there, and changes the text the developer wrote; and reporting at each expansion, which needs binding inside macro expansions, a recorded gap of c-headers.md. A function-like macro's parameter is the exact way to pass a Cove name, as its argument is resolved and printed as Cove's.

[^constexpr]: Rejected: defining every exported `constexpr` in its module's header, as the report proposed and as a reached static is. The header holds no includes of its module's imports and prints declarations in source order, so an initializer that names another module's constant, or one of its own declared below it, would not compile, and making those exact needs header includes and ordering of their own. A non-static file-scope `constexpr` never compiled (gcc rejects the `.c` itself), so making it static breaks no working program, and it is what C23 says.

[^inline-graph]: A refused call makes no always-inline copy, so it cannot make a cycle; counting only the calls with no other reason keeps a call that is fine from being reported. The graph is by symbol, so a generic that forces itself with other type arguments is a cycle, as the self rule already said "whatever its type arguments".

## Implementation Notes

- **Start point and budget base.** The branch starts at `feature/checker-c-rules` (930adf6b), which stacks c-declaration-records, macro-definitions, ast-structure and checker-c-rules, so the budget is counted against 930adf6b with `## Verification`'s formula.
- **`trait_types_match` unchanged.** Step 9 made its Tag case `same_type(a, b)`, so that a declared-only C tag would match a definition. c-declaration-records' restructuring (`Checker::view`) maps every such tag to the definition the module's C file reads before any comparison, so pointer identity is type identity there and the change is not needed.
- **Array lengths in the questions.** The plan left a declaration whose type holds an array to C, since `spelled` wrote every array as `[1]`. checker-c-rules added `SemType::length`, so `c_declaration(type, name, true)` spells an array with its length, and with `[]` where Cove does not compute one, which C reads as compatible with any length: a declaration is no longer refused for holding an array, and only a length Cove does not compute is left to the C compiler (recorded in generated-c.md). `spellable` keeps refusing a return type list and an unknown type without a spelling.
- **An instance's name in the message.** `describe_type` spells an instance with its keyword, so the table's `what` is `the instance 'struct Box<struct int_ptr>'`, not `'Box<struct int_ptr>'` as row 7 wrote.
- **Own macro spellings: what a replacement list spells.** The plan reads `CName::uses`, every identifier of the replacement list but the parameters. That would report `#define COUNT_OF(p) ((p)->count)` beside a module-level `int count;`, a member name C never looks up as a declaration, and `a ## PAGE`, whose `PAGE` is no name of the expansion. `uses` stays as it is, since `close_written_names` needs exactly those names (a macro of a member's spelling still expands there); `macro_shape` records beside it, from the same libclang tokens, `CName::lookups`, the identifiers that are no member after `.` or `->` and no operand of `##`, which the header cache keeps as it keeps `uses`. (A first version scanned `CName::definition`'s text, which keeps comments, so `/* PAGE */` was a false error and an apostrophe in a comment hid the names after it; audit round 1, B3.) Rows 14 and 15 are in a test of their own, `tests/diagnostics/own_macro_spellings`, with the member, paste, literal and `[[export]]` rows, rather than in `header_declarations`.
- **Coordinator item 1, a compatible C declaration.** A function or variable with external linkage whose C name its own module's C file declares as a function or variable, compatibly by libclang's question, sets `Symbol::c_declared`, and `emit_declarations` leaves its header declaration to C's, so `-Wredundant-decls -Werror` passes: `tests/run/c_declared_exports` (a callback `events.h` declares and a Cove binding of `abs`, under run.sh's strict flags), and by hand `[[export("fileno")]] int fileno(FILE *stream);` beside `stdio.h` builds with and without `-D_GNU_SOURCE`, while `long fileno(FILE *)` is the clash. Only a declaration of an `import c` header counts (audit round 1, B1), as importers read the module's headers (spec 2.4) but not its own preprocessor lines; `tests/project/test_module_c_files.sh` pins a declaration from an own `#include`, which the header still declares. What stays: an importer whose own headers, not the module's, declare the name, and the module's own `.c` when an own `#include` declares it, get the header's declaration again, which `-Wredundant-decls` reports; recorded in generated-c.md.
- **Coordinator item 2, two Cove declarations of one C name.** A user's `[[export("fileno")]]` beside a module that declares the same C name, as `std::posix::io` will in every test build, is the whole-program check's error at collection, which names both declarations, `the C symbol name 'fileno' of function 'fileno' collides with function 'my_fileno' in module 'main'` with the note at the other; checked by hand with two modules. It stays an error when the two would be one compatible C function: two Cove names for one C function would also be two targets of one mock hook. My choice pending the user's review.
- **Coordinator item 3, an own `#define` spelling a module-level name.** Covered by step 7's rule: `#define TWICE (PAGE * 2)` beside `int PAGE = 4;` is the error at the `#define`'s line (`tests/diagnostics/own_macro_spellings`), and so is a spelling of an `[[export]]` declaration by its Cove name (`SHOUT`), while its C name passes (`CALL`).
- **`_in_header` around member groups.** `check_group` runs again for the member groups of a tag body inside a declaration, so it saves the enclosing `_in_header` and restores it after, rather than resetting it to null.
- **`cove check` and copies.** Copies and instances are claimed while printing, as the plan has it, so `cove check` and the editor do not report a clash between two of them; `cove build` and `cove emit` do.
- **Owners of copies and instances.** The plan's owner of an instance is its `TagInfo`, of a copy the generic and its argument types. c-declaration-records gives a C tag that one module's C file only declares and another's defines two TagInfos for one C type, so `c::Hold<struct node *>` in module c and in main were two instances of one name (`tests/run/c_tag_definitions`). An owner is now the generic and its arguments as C spells them (`spelled_arguments`), which is what tells two of them apart for C.
- **`constexpr` functions.** Step 8 made a variable static when its group is `constexpr`; a `constexpr` function, which C rejects and the C compiler reports (`test_inlining.sh`), keeps its linkage, so the rule is for objects only (`is_constexpr_object`).
- **One table for the whole program.** Copies are `static` in each module and instances defined in each file that spells them, so two of one name in modules that never share a translation unit would compile in C; the table still reports them, as the plan's whole-program rule does: one C name has one meaning in the program, as the debugger's names file (`<executable>.cove-names`) also needs.
- **A fixture the rule found.** `tests/project/test_vscode.sh`'s change-signature project had `#define MIX1(x) mix(x, 0, 0)` beside an imported `mix`, whose C name is `geo__mix`, so its C never compiled; `cove check` now reports it. Its `mix` takes `[[export("mix")]]`, so the expansion reaches it and the preprocessor-line note stays tested; the tool then also notes the `[[export]]`, which the row expects, and the columns of `mix` move from 5 to 23.
- **Finishing round, 2026-12-03.** Three items left at the audit cap: a `static` C declaration (`CName::internal`) of a name whose Cove declaration the module prints, with external linkage, is an error, as Cove's declaration after it takes internal linkage there, in its own module and in an importer (`tests/diagnostics/c_name_internal`); `c_declared` keeps a function's prototype that carries an attribute or `_Noreturn`, read from the declaration the header prints (`primary_decl`'s), as C's may lack it (`test_module_c_files.sh`, with a variable, whose declaration carries none); `macro_shape` asks libclang each token's kind, so a prefixed literal such as `L"a b"` is no use (folded into checked-macro-calls, `test_c_header_cache.sh`). Cove does not compare the attributes, so a C declaration with the same ones gets the header's again, which `-Wredundant-decls` reports (generated-c.md). Item (c) is dropped, as own `#define`s go. Together 11 counted `src/` lines added and 1 removed here, 4 and 4 in checked-macro-calls.
- **Size.** By `## Verification`'s formula, `src/` grows by 399 − 73 = 326 counted lines against 930adf6b, 96 over the budget of 230, and 616 − 99 = 517 lines in all, against about 360 (after audit round 1, which replaced the text scan by `CName::lookups` and added `CName::internal`). Beyond the estimate: `CName::lookups` and `CName::internal` with their cache fields, the `c_declared` skip of coordinator item 1, the array lengths of `spelled`, `spelled_arguments`, `is_constexpr_object`, the `_in_header` save, and the conventions' split of `check_inline_calls` and `check_c_name` into named helpers with their brace lines. Every line serves a row of the plan or of the coordinator's items; my choice pending the user's review.
- **Audit round 1.** B1, own lines: the rule that sets `Symbol::c_declared` (a module's header leaves a declaration to C's) now holds only for a declaration its importers read, an `import c` header's (`CFileDeclaration::line`); its one reader is `emit_declarations`. B2, linkage: C joins two declarations of a name across translation units only with external linkage (C23 6.2.2, 6.2.7), and `CName` recorded none, so lib's `[[export("min_of")]]` clashed with a `static inline` function of a module that never meets lib's declaration; `HeaderReader::record` now sets `CName::internal` from `clang_getCursorLinkage`, the cache keeps it, and `declares_function_or_variable`, which decides both the check of other modules and `c_declared`, requires external linkage (`tests/diagnostics/c_name_linkage`). B3, see the macro spellings note: the rule's input is now libclang's tokens, as for `uses` and `pastes`, which deletes the text scan. B4: `docs/std/test.md` described a wrong fake as a C error and reached statics' declarations as compiling only when a test names their statics; both are Cove errors now. B5: `test_mocks.sh` pins the three test-build errors of the header rules (a reached anonymous struct, a reached static's type and a reached `constexpr`'s initializer naming an unnamed static). B6, the size, stays the user's review. ADVISORY items not made: the own-macro error's place has no offset, so two `#define`s of one name with the same error on different lines are reported once; copy and instance clashes are reported at the generic, not at the use; `offsetof(S, count)` counts `count` as a name.
- **Audit rounds 2 and 3, open at the round cap.** Round 2 closed B1 to B5 and found later, in base code, that `macro_shape`'s `identifier` test reads a prefixed literal (`L"a b"`) as an identifier, which `uses_word` writes into the header cache as it is. Round 3, the final one, found three `original` findings, not fixed, as the audit's cap of three rounds was reached: a `static` C prototype of a printed `[[export]]` function passes the question, since C gives Cove's later declaration internal linkage, and only the link fails (the fix: report it from `CName::internal` where the module prints the declaration); `Symbol::c_declared` drops Cove's prototype even where it carries `[[noreturn]]` or other attributes C's declaration lacks, so importers lose them (the fix: set it only when the prototype prints no attribute and no `_Noreturn`, with a test of that and of the variable path); and `docs/from-c.md` does not say that an own `#define` cannot spell a module-level Cove name. My choice pending the user's review.
