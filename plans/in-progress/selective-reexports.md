# Selective Re-exports — Implementation Plan

## Overview

A brace list on `export import` now restricts what a module passes on. With `export import std::libc::io { FILE, stdin, stdout, stderr, EOF };` in `std::io`, an importer of `std::io` reaches those five names and no other name of `std::libc::io`. A listed Cove declaration is reached as `io::name`. A listed C name or macro is reached unqualified and as `io::name`. The listed names are also bound in the re-exporting file, as a plain brace list binds them. `export import a::b;` without a list still passes everything. The user decided this on 2026-11-19. It reverses the 2026-11-18 meaning, where the list bound names in the re-exporting file only.

Every brace list on a module import, plain or `export`, now also accepts C names and macros that the module exposes: `import std::libc::io { FILE };` works. The importing file already sees such a name unqualified, so the list only checks it (user decision, 2026-11-19).

The work touches four places. The scanner rejects `as` inside a re-export's list and an empty list ([src/modules/imports.cpp:117](src/modules/imports.cpp#L117)). The `m::name` depth search skips a listed re-export for a name it does not list ([src/sema/lookup.cpp:111](src/sema/lookup.cpp#L111)). The C fold in `read_c_headers` passes on only listed C names ([src/sema/c_headers.cpp:977](src/sema/c_headers.cpp#L977)). `bind_selected_names` accepts a listed C name in any list and rejects `as` on one ([src/sema/collect.cpp:362](src/sema/collect.cpp#L362)). Impl scope, backend includes and `Module::reexports` do not change. Spec 2, 2.2, 2.4, 2.5 and 3.5, the tour, CLAUDE.md and NOTES.md change with it, and two existing tests that used the old meaning are rewritten.

**Budget: 50 lines of source code under `src/` (net, no blanks or comments), about 80 with this repo's doc comments and blank lines.** The estimate is 44 code lines: scanner 8, `Import::passes_on` 5, `CDeclarations::has` 3 (minus 1 where it replaces a test), `bind_selected_names` 6, the C fold 23 net (helper 14, loop 12, drop loop 3, minus the old loop's 6), lookup 0 net. Tests and docs are outside the budget.

---

## Decisions Made by the User

1. **A brace list on `export import` restricts what is passed on** (2026-11-19). The listed names also bind in the re-exporting file, as a plain brace list does. `export import a::b;` without a list passes everything, as today.
2. **`as` inside the list of an `export import` is an error** (2026-11-19). Renaming on re-export was not chosen.
3. **Both kinds of list accept C names** (2026-11-19). `import std::libc::io { FILE };` works, and the listed C name is usable unqualified in the importing file. (Step 4.)
4. **`export import a {};` is an error** (2026-11-19). (Step 1.)
5. **A listed C name that a Cove declaration hides is not reported** (2026-11-19): `m::name` names the Cove declaration, as spec 2.5 already says for any C name. (No step.)
6. **`cove deps` does not show the list** (2026-11-19). It prints `export import a::b` with or without one. (No step.)
7. **`as` on a listed C name is an error, for now** (2026-11-19), in either kind of list: `import lib { FILE as F };` reports that a C name cannot be renamed.
8. **A listed C name takes part in no clash check** (2026-11-19), in plain lists too: a Cove declaration of the same name hides it without an error.

---

## Architecture Decisions

### A list filters the re-export edge, name by name

`Import::passes_on(name)` is true for an `export import` with no list, or with a list that names `name`. Each place that follows a re-export asks it.[^filter]

- **Cove declarations.** In `exported_declarations`, an edge that does not pass `name` on is skipped, as a plain import is today. An edge that does pass it is searched exactly like a whole re-export: the target's own declaration at that depth, else the target's own re-exports one depth further, each with its own list. This follows the existing depth search ([src/sema/lookup.cpp:96](src/sema/lookup.cpp#L96)), which is the precedent; only the edge test changes.
- **C names.** The C fold merges from each re-exported module only the names that the edge passes on.

So `m::n` through `export import a { n };` reaches whatever `a::n` reaches, at the depth a whole re-export would give it. Ties at the same depth are errors where `m::n` is used, as today, also between a listed edge and a whole one.

Worked example. `mid` holds `export import a { y, z, w }; export import b;`. `a` holds `export import c; int x; int y; int w;`. `b` holds `int x; int w;`. `c` holds `int y; int z; int v;`. In a file with `import mid;`:

| Use | Names | Why |
|---|---|---|
| `mid::y` | `a`'s `y` | listed; `a` declares it at depth 1, so `c`'s `y` at depth 2 loses |
| `mid::z` | `c`'s `z` | listed; `a` does not declare it, so the search goes on into `a`'s re-export of `c` (depth 2) |
| `mid::x` | `b`'s `x` | `a`'s list does not name `x`, so only `b` passes one on |
| `mid::w` | error: ambiguous | `a` (listed) and `b` (whole) both declare it at depth 1 |
| `mid::v` | error: no declaration | not listed, and no whole re-export of `mid` reaches `c` |

### The C fold repeats until no module gains a name

`read_c_headers` today merges into each module's `c_exported` the `c_exported` of every module in its transitive `Module::reexports`, in one pass. That closure follows every `export import`, with or without a list, so it cannot filter names. The fold changes to direct edges: each module merges, for each of its own `export import` lines, the names that line passes on from its target's `c_exported`. A target may still gain names in the same pass, so the pass repeats until no module's `c_exported` grows. `drop_macros` then runs once per module, after the loop.[^fixpoint]

A whole re-export gives the same result as today: after the loop, a module holds what its whole closure exports.

### Listed C names are checked at the list and need no binding, in either kind of list

`bind_selected_names` binds the listed Cove declarations of every module import, plain or `export`, as today, and reports a missing one with today's `module 'a::b' has no declaration named 'n'`. A listed name with no Cove declaration that the target's `c_exported` holds is accepted without a binding. The importing file already sees every C name its direct imports export (spec 2.2), so the name is usable unqualified there without one. Any other name gets the same error.[^c-binding]

`as` on a listed C name, `import lib { FILE as F };`, is an error at the alias: `'FILE' is a C name, which cannot be renamed with 'as' (spec 2.5)`. `FILE as FILE` is the same as `FILE` and is accepted. On an `export import`, the scanner has already rejected any `as` (below).[^c-alias]

A listed C name takes part in no clash check. As anywhere, a Cove declaration of the same name hides it without an error, whether the file declares it or another list binds it (user decision 5).

| File | Result |
|---|---|
| `import std::libc::io { FILE };` then `FILE *f;` | works: `FILE` is checked, and visible anyway |
| `import std::libc::io { FILEX };` | error: `module 'std::libc::io' has no declaration named 'FILEX'` |
| `import std::libc::io { FILE as F };` | error: `'FILE' is a C name, which cannot be renamed with 'as' (spec 2.5)` |
| `import std::libc::io { stdout };` and `int stdout = 1;` in the file | no error; `stdout` is the file's variable, `io::stdout` the macro |

### Impls and headers are still passed on through a list

A listed re-export still brings the impls of the re-exported module, and of the modules it re-exports, into scope for importers (spec 3.5). `Module::reexports` keeps following every `export import` edge, with or without a list. `impl_in_scope` and the backend's `import_includes` both read it, so neither changes.[^impls]

### `as` in a re-export list and an empty list are scanner errors

`export import a { n as z };` reports `'export import' cannot rename a listed name with 'as'; importers reach it by its own name (spec 2.2)` at the `as`. `export import a {};` reports `'export import' with an empty list passes nothing on; list names, or drop the list (spec 2.2)` at the `{` (user decision 4).[^empty] Both use `error`, not `fatal`, as the existing `as` check on the module does ([src/modules/imports.cpp:101](src/modules/imports.cpp#L101)), so scanning goes on.

### Unlisted names and mixing forms

- An unlisted name through `m::` is an error with today's message, `module 'm' has no declaration named 'n'`, for Cove and C names alike. Unqualified, an unlisted C name is not visible, so it reaches the C compiler as written (spec 2.4).
- One file cannot re-export a module both wholly and with a list: importing a module twice in one file is already an error (`module 'a' is imported more than once`, [src/modules/module_graph.cpp:172](src/modules/module_graph.cpp#L172)). Two different paths to one module combine: a name passes if any path passes it, and the module still counts once.

---

## Public API

```cpp
// src/modules/imports.h, struct Import
/**
 * Names made usable unqualified by a selective import; on `export import`, also the only names it passes on (spec
 * 2.2). For `import c "h" { … };`, the names starting with `__` it makes visible (spec 2.4).
 */
std::vector<ImportedName> names;

/** True if this is an `export import` that passes `name` on: any name without a list, else a listed one (spec 2.2). */
bool passes_on(const std::string &name) const;

// src/sema/c_headers.h, struct CDeclarations
/** True if `name` is one of these typedefs, values or macros. */
bool has(const std::string &name) const;
```

---

## Implementation

`Import::passes_on`, beside `Import::module_name` in [src/modules/imports.cpp:211](src/modules/imports.cpp#L211):

```cpp
bool Import::passes_on(const std::string &name) const {
    auto is_name = [&name](const ImportedName &listed) { return listed.name == name; };

    return is_export && (names.empty() || std::ranges::any_of(names, is_name));
}
```

The C fold helper, after `drop_macros` in [src/sema/c_headers.cpp:526](src/sema/c_headers.cpp#L526). The pair loop follows `save_cache` ([src/sema/c_headers.cpp:944](src/sema/c_headers.cpp#L944)):

```cpp
/** Add to `into` the C names `import` passes on from its target (spec 2.2); none for a plain import. */
void merge_reexported(CDeclarations &into, const Import &import) {
    if (!import.is_export || import.target == nullptr) {
        return;
    }

    const CDeclarations &from = import.target->c_exported;

    for (auto [to, source] : {std::pair{&into.typedefs, &from.typedefs}, {&into.values, &from.values},
                              {&into.macros, &from.macros}}) {
        for (const auto &entry : *source) {
            if (import.passes_on(entry.first)) {
                to->insert(entry);
            }
        }
    }
}
```

The fold in `read_c_headers`, replacing lines 977–985:

```cpp
// A module also exports what its re-exports pass on: all of a module's exports, or the names a list gives (spec
// 2.2). A re-exported module may still gain names from its own re-exports, so repeat until no module gains any.
auto count = [](const CDeclarations &c) { return c.typedefs.size() + c.values.size() + c.macros.size(); };

for (bool grew = true; grew;) {
    grew = false;

    for (const auto &module : program.modules) {
        size_t before = count(module->c_exported);

        for (const Import &import : module->imports.imports) {
            merge_reexported(module->c_exported, import);
        }

        grew = grew || count(module->c_exported) != before;
    }
}

for (const auto &module : program.modules) {
    drop_macros(module->c_exported);
}
```

`drop_macros` stays out of the loop, so each `c_exported` only grows inside it and the size test is enough to stop.[^fixpoint]

---

## Ordered Implementation Steps

1. **Scanner** — [src/modules/imports.h](src/modules/imports.h), [src/modules/imports.cpp](src/modules/imports.cpp).
   - Replace the doc comment of `Import::names` (lines 50–53) and add `passes_on` after `module_name` (line 69), both as in Public API. Define `passes_on` after `Import::module_name` (line 211) as in Implementation, and add `#include <algorithm>` to `imports.cpp`.
   - In `parse_name_list` (line 117), save `Loc open = _tok.loc;` before the first `advance()`. Right after that `advance()`, when `import.is_export && _tok.is("}")`, report `error(open, "'export import' with an empty list passes nothing on; list names, or drop the list (spec 2.2)")`.
   - In the same function, in the `!is_c_header` branch, before `parse_alias(name.binding, name.binding_loc)` (line 127), when `import.is_export && _tok.kind == TokenKind::Identifier && _tok.text == "as"`, report `error(_tok.loc, "'export import' cannot rename a listed name with 'as'; importers reach it by its own name (spec 2.2)")`. The alias is still parsed.
   - Grammar comment (line 17): "`export` re-exports the module (spec 2.2), or with a list only the listed names; it takes no `as` alias, on the module or in the list, and is not allowed before `import c`."
   - Check: `grep -n 'passes_on' src/modules/imports.h src/modules/imports.cpp` shows the declaration and the definition.
2. **`CDeclarations::has`** — [src/sema/c_headers.h](src/sema/c_headers.h) (struct at line 28), [src/sema/resolve.cpp](src/sema/resolve.cpp), [src/sema/c_headers.cpp](src/sema/c_headers.cpp).
   - Add `has` after `macros`, defined in the struct body: `return typedefs.contains(name) || values.contains(name) || macros.contains(name);`.
   - `Resolver::c_exports_naming` (resolve.cpp line 351): `bool names_c = c.has(name);`.
   - `drop_unlisted` (c_headers.cpp lines 549–550): `if (!line.header.empty() && !file.has(name.name)) {`.
3. **Depth search** — [src/sema/lookup.cpp](src/sema/lookup.cpp) line 111, [src/sema/lookup.h](src/sema/lookup.h) lines 22–27.
   - `const Module *reexported = import.passes_on(name) ? import.target : nullptr;`.
   - Doc comment of `exported_declarations`: after "of target's re-exports that has any, each once", add "; a re-export with a list is searched only for the names it lists (spec 2.2)".
4. **Listed C names** — [src/sema/collect.cpp](src/sema/collect.cpp) `bind_selected_names` (line 362).
   - At the top of the loop, before `lookup_exported`, for any module import:

     ```cpp
     // A C name the module exposes is visible here already, and an `export import` passes it on (spec 2.2, 2.5).
     if (exported_declarations(target, name.name).empty() && target.c_exported.has(name.name)) {
         if (name.binding != name.name) {
             error(name.binding_loc, "'" + name.name + "' is a C name, which cannot be renamed with 'as' (spec 2.5)");
         }

         continue;
     }
     ```
   - Doc comment (lines 357–361): add "A listed C name or macro the module exposes is checked but not bound, since the file already sees it, and cannot be renamed."
5. **C fold** — [src/sema/c_headers.cpp](src/sema/c_headers.cpp).
   - Add `merge_reexported` after `drop_macros` (line 526), as in Implementation.
   - Replace the fold in `read_c_headers` (lines 977–985) with the loop in Implementation. The `c_visible` loop after it does not change.
   - Doc comments: `Module::c_exported` ([src/program.h:45](src/program.h#L45)): "The C names its own `import c` headers bring, and what the modules it re-exports pass on (all their exports, or the names a list gives), which importers see and `m::name` reaches (spec 2.2, 2.5)". `Module::reexports` ([src/program.h:30](src/program.h#L30)): "The modules this module re-exports with `export import`, with or without a list, …"; keep the rest, and add "Impl scope and the backend's includes use it; the C fold follows each line's list instead." In `read_c_headers`'s doc ([src/sema/c_headers.h:44](src/sema/c_headers.h#L44)): "A module's `c_exported` also holds what the modules it re-exports pass on."
   - Check: `grep -n 'reexports' src/sema/c_headers.cpp` prints nothing.
6. **Tests** — the files in the table below, with the content in Expected Behaviour.
7. **Docs** — as in Documentation Impact.
8. Check: `make && make test` passes; the source diff is within the budget (count added and removed lines under `src/` that are neither blank nor comments).

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/modules/imports.h` |
| Modify | `src/modules/imports.cpp` |
| Modify | `src/sema/c_headers.h` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/lookup.h` |
| Modify | `src/sema/lookup.cpp` |
| Modify | `src/sema/collect.cpp` |
| Modify | `src/program.h` |
| Create | `tests/run/selective_reexports/main.cove`, `top.cove`, `mid.cove`, `base.cove`, `side.cove`, `deep.cove`, `expected.txt` |
| Modify | `tests/run/reexports/mid.cove` |
| Modify | `tests/diagnostics/reexport_boundary/main.cove`, `mid.cove`, `a.cove`, `expected.txt` |
| Modify | `tests/diagnostics/reexport_lookup/main.cove`, `mid.cove`, `a.cove`, `expected.txt` |
| Create | `tests/diagnostics/reexport_lookup/d.cove` |
| Modify | `tests/diagnostics/reexport_imports/main.cove`, `expected.txt` |
| Create | `tests/diagnostics/reexport_imports/other.cove`, `more.cove` |
| Create | `tests/errors/reexport_list_missing/main.cove`, `mid.cove`, `lib.cove`, `expect` |
| Create | `tests/errors/c_name_list_alias/main.cove`, `lib.cove`, `expect` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

All cases are covered by `make test`; none needs manual checking.

**`tests/run/selective_reexports`** passes on Cove names, C names and impls through a list, and through `top`, which re-exports `mid` whole:

```
// deep.cove — mid's list reaches deep_value through base's whole re-export (spec 2.5).
int deep_value = 3;
```

```
// base.cove — mid passes on only the names its list gives.
export import deep;
import c "stdio.h";

struct Pair { int a; int b; }
impl Pair { int sum() { return self.a + self.b; } }
int answer = 42;
int unlisted = 9;    // not in mid's list, so mid::unlisted is side's (spec 2.2)
```

```
// side.cove — re-exported whole by mid, beside base's list.
int unlisted = 5;
```

```
// mid.cove — passes on only what its list gives (spec 2.2); the listed Cove names are bound here too (spec 2.5).
export import base { FILE, stdout, EOF, Pair, answer, deep_value };
export import side;

int twice_answer() { return 2 * answer; }

impl FILE {
    void line(const char *text) { fputs(text, self); fputc('\n', self); }
    void number(int n) { fprintf(self, "%d\n", n); }
}
```

```
// top.cove — re-exports mid whole, so what mid's list passes on passes on further.
export import mid;
```

```
// main.cove — what mid's list passes on: Cove names, C names and base's impls, also through top (spec 2.2, 2.5, 3.5).
import top { EOF };    // a plain list may name a C name (spec 2.5); first, so the C fold sees top before mid has it
import mid;

int main() {
    FILE *out = stdout;                // FILE and stdout are listed, so they are visible here
    mid::stdout.line("listed");        // a listed macro as mid::name, with mid's method
    out.number(mid::answer);           // 42: listed, declared in base
    mid::Pair p = { 3, 4 };
    out.number(p.sum());               // 7: base's impl is in scope through the list
    out.number(mid::deep_value);       // 3: listed, found in deep through base
    out.number(mid::unlisted);         // 5: side's; base's is not listed
    out.number(mid::twice_answer());   // 84: answer is bound unqualified in mid
    out.number(top::answer);           // 42: through top's whole re-export of mid
    out.number(EOF == top::EOF);       // 1

    return 0;
}
```

`expected.txt` is `listed`, `42`, `7`, `3`, `5`, `84`, `42`, `1`, one per line. The lines check:

| Line | Checks |
|---|---|
| `listed`, `42` | a listed C macro and a listed Cove name reach importers; `FILE` is a type name in `main` |
| `7` | impls of a module re-exported with a list are in scope (spec 3.5) |
| `3` | a listed name is searched through the target's own whole re-exports (worked example, `mid::z`) |
| `5` | an unlisted name of `base` does not compete with `side`'s (worked example, `mid::x`) |
| `84` | the list binds `answer` in `mid` |
| `42`, `1` | a whole re-export of a module that re-exports with a list passes the listed names on, Cove and C; the C fold repeats; a plain list accepts the C name `EOF` that `top` exposes |

**`tests/run/reexports/mid.cove`** used the old meaning (`export import base { twice as dbl };`), which is now an error. Lines 1–2 become `// mid.cove — re-exports base and other whole (spec 2.2, 2.5).` and `export import base;`, and the local in `quad` becomes `int export = base::twice(base::twice(v));`. `expected.txt` and every other file stay; `main.cove`'s plain `import mid { twice as tw };` keeps working.

**`tests/diagnostics/reexport_boundary`** used `export import a { an as q };` and its `mid::q` case, which no longer apply. New files: `a.cove` is `import b;`, `import c "stdio.h";`, a blank line, `int an = 1;`, `int am = 3;`. `b.cove` stays `int bn = 2;`. `mid.cove` is `export import a { an, EOF };`. `main.cove`:

```
// What a re-export does not pass on (spec 2.2): a plain import of the re-exported module, and the names a list
// leaves out, Cove or C; the listed ones pass.
import mid;

int main() {
    int x = mid::bn;
    int y = mid::am;
    int z = mid::puts("x");
    return x + y + z + mid::an + mid::EOF;
}
```

`expected.txt`:

```
main.cove:6:18: error: module 'mid' has no declaration named 'bn'
main.cove:7:18: error: module 'mid' has no declaration named 'am'
main.cove:8:18: error: module 'mid' has no declaration named 'puts'
```

**`tests/diagnostics/reexport_lookup`** gains a tie between a listed edge and a whole one. `d.cove` is `int tie = 1;`. `a.cove` gets `int tie = 2;` as its last line. `mid.cove` gets `export import d { tie };` as line 3, after `export import b;`. In `main.cove`, the two comment lines become `// m::name through re-exports (spec 2.5): same-depth clashes, of a value and a type and of a listed name, a static` and `// declaration that is not passed on, and an own static declaration that hides a re-exported one.`; add `    int t = mid::tie;` as line 10, after the `Kind` line, and the return becomes `return x + y + z + k + t;`. `expected.txt` gets a fifth line:

```
main.cove:10:18: error: 'tie' is ambiguous in module 'mid': modules 'a' and 'd', which it re-exports, both declare it (spec 2.5)
```

**`tests/diagnostics/reexport_imports`** gains the two scanner errors. `other.cove` is `int z = 1;` and `more.cove` is `int m = 1;`; the loader reads them, since scanner errors do not stop it. `main.cove`:

```
// 'export' (spec 2.2): not before a C header, no 'as' on the module or in a list, and no empty list.
export import c "stdio.h";
export import lib as l;
export import other { z as w };
export import more {};

int main() { return 0; }
```

`expected.txt`:

```
main.cove:2:1: error: 'export' applies only to module imports, not to 'import c' (spec 2.2)
main.cove:3:19: error: 'export import' cannot rename the module with 'as'; importers reach it through this module's name (spec 2.2)
main.cove:4:25: error: 'export import' cannot rename a listed name with 'as'; importers reach it by its own name (spec 2.2)
main.cove:5:20: error: 'export import' with an empty list passes nothing on; list names, or drop the list (spec 2.2)
```

**`tests/errors/reexport_list_missing`** checks that a listed name the module neither declares nor exposes is an error at the list. `lib.cove` is `int yes = 1;`. `mid.cove` is `export import lib { yes, nope };`. `main.cove` is `import mid;`, a blank line, `int main() { return mid::yes - 1; }`. `expect` is `module 'lib' has no declaration named 'nope'`.

**`tests/errors/c_name_list_alias`** checks that a listed C name cannot be renamed. `lib.cove` is `import c "stdio.h";`. `main.cove` is `import lib { FILE as F };`, a blank line, `int main() { return 0; }`. `expect` is `'FILE' is a C name, which cannot be renamed with 'as' (spec 2.5)`.

Existing behaviour that must not change: `tests/run/reexports`, `tests/deps/reexports.expected`, `tests/project/test_reexports.sh`, `tests/errors/selective_missing`, `tests/errors/c_name_not_reexported`, `tests/run/std_io` (whole re-export) and every other test.

---

## Verification

- `make` builds with clang-tidy clean.
- `make test` passes, including the new and rewritten tests above.
- `grep -rn 'export import[^;]*{[^}]* as ' tests/ docs/ lib/` prints nothing.
- `grep -n 'reexports' src/sema/c_headers.cpp` prints nothing.
- Budget: the net count of code lines added under `src/` (neither blank nor comments) is at most 50.

---

## Documentation Impact

**docs/spec.md**

- Section 2's example block (line 31): after the `export import text::format;` line, add `export import text::style { Color };   // re-export of listed names only, see 2.2`.
- 2.2, the `export` bullet (line 52) becomes: "`export` is a keyword only directly before `import`. Importers reach what a re-export passes on through the re-exporting module's name, `m::`, so `export import a::b as x;` is an error, and so is `export` before `import c`."
- 2.2, a new bullet after it: "`export import a::b { n, k };` re-exports only the listed names. Each must be a Cove declaration that `b::n` names (2.5), or a C name or macro that `a::b` makes visible to its importers (2.4); anything else is an error at the list. Importers of `m` reach a listed Cove declaration as `m::n`, and a listed C name unqualified and as `m::n`; `m::` reaches no other name of `a::b`, and an unlisted C name is not visible unqualified. In the re-exporting file, the list binds the listed Cove declarations unqualified, as a plain import's list does (2.5); a listed C name is visible there already. The impls of `a::b` and of the modules it re-exports are passed on as by a whole re-export (3.5). A listed name cannot be renamed with `as`, and an empty list is an error. A module cannot be imported twice in one file, so a file re-exports a module either whole or with one list."
- 2.2, after the `shapes` example, a second example:

  ```
  // streams.cove
  export import std::libc::io { FILE, stdout, EOF };   // passes on these three names only

  // main.cove
  import streams;

  int main() {
      FILE *out = stdout;                  // visible unqualified, and as streams::stdout
      streams::printf("hi\n");             // error: module 'streams' has no declaration named 'printf'
      return streams::EOF < 0 ? 0 : 1;
  }
  ```
- 2.4, first bullet (line 75) and the `{ __a, __b }` bullet (line 79): "the modules that import it directly or through a re-export (2.2)" becomes "the modules that import it directly or through a re-export (2.2; through one with a list, only the listed names)".
- 2.5, the depth bullet (line 111): after "a module reached by two paths counts once.", add "A re-export with a list takes part only for the names it lists, and for those it is searched as a whole re-export is." After the existing table, add "With lists:" and the five-row worked example from Architecture Decisions, introduced by its `mid`, `a`, `b`, `c` sentence.
- 2.5, after the bullet `import a::b { n1, n2 as z };` (line 105), a new bullet: "A listed name may also be a C name or macro that `a::b` makes visible to its importers (2.4): `import std::libc::io { FILE };`. The file sees it unqualified anyway, so the list checks that `a::b` exposes it and binds nothing; a C name cannot be renamed with `as`. As anywhere, a Cove declaration of the same name hides it, without an error."
- 2.5, the depth bullet (line 111): "A brace list `import m { name };` lists whatever Cove declaration `m::name` names." becomes "A brace list `import m { name };` lists whatever `m::name` names, a Cove declaration or a C name."
- 2.5, the C-name bullet (line 121): "or those of a module `m` re-exports, declare or define as a macro" becomes "or those of a module `m` re-exports, declare or define as a macro (through a re-export with a list, only a listed name)".
- 3.5, Scope (line 217): "or is re-exported (2.2) by a module imported directly" becomes "or is re-exported (2.2), with or without a list, by a module imported directly".

**docs/tour.md**

- Line 94, append: "With a list, `export import util::mathx { area, PI };` passes on only those names, which `geo` can also use unqualified."

**CLAUDE.md**

- Item 3, the sentence on `m::name`: after "searches m's re-exports by depth", add "(a re-export with a list only for the names it lists, `Import::passes_on`)".
- Item 6, the sentence "`Module::c_exported` also holds what the modules it re-exports export, so importers see those C names and `m::name` reaches them." becomes "`Module::c_exported` also holds what the modules it re-exports pass on, all of their exports or the names a list gives, folded until nothing grows, so importers see those C names and `m::name` reaches them."
- Decisions, the renaming bullet ("Renaming an imported name uses the brace list", line 41): append "A list may also name a C name or macro the module exposes, which it checks but does not bind, since the file sees it already, and which cannot be renamed (user decision, 2026-11-19)."
- Decisions, the re-exports bullet (line 45): replace "`export import a::b { n };` re-exports the whole module and its list binds names in the re-exporting file only, while `as` on the module and `export import c` are errors (user decisions, 2026-11-18)." with "`export import a::b { n };` re-exports only the listed names, Cove declarations or C names `a::b` exposes, which also bind in the re-exporting file as a plain list's do; impls still pass on whole; `as` on the module or in the list, an empty list and `export import c` are errors (user decisions, 2026-11-18 and 2026-11-19)."

**NOTES.md**

- Feature table: after the re-exports row, add `| Selective re-exports: `export import a::b { n };` | [selective-reexports.md](plans/implemented/selective-reexports.md) | not yet (`feature/selective-reexports`) |`.

`lib/std/README.md` does not change: `std::io` keeps its whole re-export until the `std-io-api` plan changes it.

---

## Potential Challenges

- **Module order in the run test.** `main.cove` imports `top` before `mid`, so `top` comes first in `Program::modules` and a single-pass fold would miss `top`'s `EOF`, and the list `{ EOF }` would fail. Keep that order.
- **`passes_on` includes `is_export`.** `exported_declarations` and `merge_reexported` rely on it being false for a plain import.
- **`drop_macros` outside the loop.** Inside it, a typedef dropped and merged again on every pass keeps the size from settling; outside it, each `c_exported` only grows, so the loop ends.
- **Header cache.** The cache stores each context's parse, not the folded exports, so its key and format do not change.

---

## Critical Files

- [src/sema/lookup.cpp:96](src/sema/lookup.cpp#L96): `exported_declarations`, the depth-search precedent.
- [src/sema/c_headers.cpp:961](src/sema/c_headers.cpp#L961): `read_c_headers`, `merge`, `drop_macros`, `drop_unlisted`.
- [src/sema/collect.cpp:357](src/sema/collect.cpp#L357): `bind_selected_names`.
- [src/modules/imports.cpp:89](src/modules/imports.cpp#L89): `parse_module_import`, `parse_name_list`.
- [src/modules/module_graph.cpp:307](src/modules/module_graph.cpp#L307): `add_reexports`, which stays unchanged.
- [plans/implemented/reexports.md](plans/implemented/reexports.md): the original design and its tests.
- [docs/spec.md](docs/spec.md) sections 2.2, 2.4, 2.5 and 3.5.

---

## Non-Goals

- **Renaming on re-export** (`as` in the list): the user did not choose it.
- **Renaming a C name** with `as` in a plain list: it would need a second name for a C declaration in the generated C, which prints C names as written.
- **An error for a listed C name that a Cove declaration hides** (user decision 5).
- **Filtering impls or headers by the list.** Impls follow the module (see Architecture Decisions).
- **`cove deps` printing the list** (user decision 6).

---

## Notes

[^filter]: The other shape considered was to treat the listed names as declarations of the re-exporting module, at depth 0, taken from `ModuleScope::imported` after binding. It needs the bindings of every module before any lookup, does not cover C names, and makes a listed name silently beat a whole re-export's declaration of the same name, which the depth rule reports as a tie. Filtering the edge reuses the existing search, chains through any number of lists, and costs no line in `exported_declarations`.

[^fixpoint]: The closure `Module::reexports` passes through a list edge without filtering, and a list edge needs its target's exports after the target's own re-exports are folded, which a cycle of re-exports can make impossible to order. Repeating the pass over direct edges needs no ordering: each pass only adds names, and a pass that adds none ends it. A program without lists needs two passes, the second finding nothing. Keeping `drop_macros` inside the loop would let a typedef that another module passes on be merged and dropped on every pass, so the size would never settle; dropping once afterwards gives the same result, the union of typedefs and values minus the union of macros.

[^c-binding]: Binding a C name in the importing file would add a second way to see a C name, beside `c_visible`. The file sees every name its direct imports export already (spec 2.2), so the user's "usable unqualified" holds with the check alone. The check runs at collection, after `read_c_headers`, so the target's `c_exported` already holds what its own lists pass on.

[^c-alias]: An alias for a C name would have to print as the C name, and every place that binds a C name (`bind_c_name`, `names_type`, `c_typedef_struct`) would need to look it up through the alias. Accepting `as` silently would leave `F` unbound, so it is an error.

[^impls]: The motivating `std::io` defines its methods in its own `impl FILE`, which importers reach as a direct import, so it does not need this. Without it, `export import shapes::circle { Circle };` would let importers name `shapes::Circle` but not call `c.area()`, an error naming a module the user never imports. Passing impls on also needs no code, while filtering them would need a second closure. The headers follow the same closure, so a listed Cove function's prototype is in the importer's `.c`.

[^empty]: `Import::names` is empty both for no list and for `{}`. Without the error, `export import a {};` would pass everything on, the opposite of what it says. A plain `import a {};` stays allowed, since it binds nothing and means nothing else.

---

## Implementation Notes

- **Test name.** The plan creates `tests/errors/c_name_list_alias`, but a test of that name already exists: it checks that `import c "stdio.h" { __x as x };` fails to parse. It is kept unchanged, and the new test of `import lib { FILE as F };` is `tests/errors/module_list_c_alias`, with the content the plan gives.
- **Verification grep.** `grep -rn 'export import[^;]*{[^}]* as ' tests/ docs/ lib/` prints one line, `tests/diagnostics/reexport_imports/main.cove:4`, the `export import other { z as w };` the plan adds there on purpose to check the new error. Nothing else matches.
- **NOTES.md.** Besides the plan's feature-table row, the test count in its summary goes from 225 to 230.
- **Budget.** 40 net code lines under `src/` (48 added, 8 removed), against 50.
- **User decision 9, `__` names** (2026-11-19, after the audit). A C name starting with `__` cannot be listed in a module import's list, plain or `export`: the scanner already rejects a listed name containing `__` (spec 3.6), and `import c "h" { __foo };` stays the way to make one visible. No code changes; spec 2.2, 2.4 and 2.5 and CLAUDE.md say so. A `__` name therefore never passes through a re-export with a list. The error is the one for any listed name containing `__`, which `tests/diagnostics/double_underscore_imports` pins with a Cove-style name (`t__wo`); a `__` C name takes the same path in the scanner, before any module is read, so it has no test of its own.
- **User decision 10, the audit's advisories** (2026-11-19). All were fixed:
  - The tour's list example now names `geo`'s real `Vec2` and `distance`.
  - `tests/run/c_name_lists` pins decision 8: a file-scope `int stdout` beside `{ stdout }`, and two lists naming `EOF`.
  - `tests/diagnostics/reexport_unlisted_c` pins that an unlisted C name is not visible unqualified. `realloc` is marked `warn_unused_result` in glibc's `stdlib.h`, so its ignored result is reported in `mid`, which sees it, and not in `main`, where `mid`'s list leaves it out. Must-use is the observable sign of a C name having a Cove type.
  - Spec 2.5 says `FILE as FILE` is the same as `FILE`, and `tests/run/c_name_lists` lists `EOF as EOF`. Rejecting it would need a new field on `ImportedName` to record whether `as` was written.
  - In the C fold, `merge_reexported` now reports whether `into` gained a name, from `insert(...).second`. This replaces the size count before and after each module. The invariant is that the loop ends after a pass in which no module's `c_exported` gained a name. It still holds: an insert that adds nothing returns false, and `drop_macros` stays outside the loop, so nothing is ever removed inside it. The re-insertion of names already present is only a lookup per name per pass, and avoiding it would need a worklist.
  - The `is_export` test in `merge_reexported` stays, with a comment. It skips a plain import's target names, which `passes_on` would reject one at a time. It is not redundant work, only a redundant answer.
