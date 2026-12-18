---
depends-on: [static-calls-on-vector-types]
---

# Query Subjects for Impls on Built-in Types — Implementation Plan

## Overview

`cove query` names the functions of impls on built-in, pointer, vector and matrix types exactly, in its subjects and its answers. With `typedef float<3> Vec3f;` in one module and `impl float<3> { float sum() const … }` in another, `cove query def Vec3f::sum` and `cove query def 'float<3>::sum'` both find `sum`, and the answer names it `float<3>::sum`. Today neither subject finds it, and the answer prints `float::sum`. A typedef names the impls of the type it names, as `T::f` does in code after plan `static-calls-on-vector-types` ([spec 3.4](docs/spec/3-impl-blocks-and-traits.md#34-calls)): a Cove typedef of any module, or a C typedef a module's `import c` lines make visible, whatever the impl's head is written with. `cove query impls Vec3f` lists every impl on `float<3>`. `std::math`'s impls on `std::types`' typedefs are the first users (`Vec3f::length`, `Mat4f::perspective`).

The index gains one line kind, `alias`, written in `Indexer::members` ([src/sema/index.cpp:142](src/sema/index.cpp#L142)) by a new `Indexer::typedef_names`. The query reads it in `named` and `impls` ([src/sema/query.cpp:475](src/sema/query.cpp#L475), [query.cpp:932](src/sema/query.cpp#L932)), and `qualified` ([query.cpp:461](src/sema/query.cpp#L461)) stops cutting a container at its first `<`. Docs: `docs/build/queries.md`, `docs/build/editor-index.md`, `tools/cove_mcp.py`'s subject text, ARCHITECTURE.md and the decision files. Tests: a new block in `tests/project/test_query.sh`. Line numbers are main's at `cb5be545`; plan `static-calls-on-vector-types` lands first and moves some of `index.cpp`'s, so find each function by its name.

**Budget: `src/` grows by at most 50 lines of code and 90 lines in total** (insertions minus deletions from `git diff --numstat` against the branch's start point; code lines are lines that are neither blank nor comments, lines holding only a brace included). The estimate is 46 code lines: `index.cpp` +35, `query.cpp` +11.[^budget]

---

## Architecture Decisions

### Decisions made by the user

- **2026-12-18:** fix the gap in a plan of its own, so that `cove query` subjects and answers name the functions of impls on built-in, pointer, vector and matrix types exactly (accurate developer information first).
- **2026-12-18:** `T::f()` calls an impl's static function through any typedef of the impl's type (plan `static-calls-on-vector-types`, not yet implemented). This plan builds on its `typedef_impls` and depends on it.

### A typedef subject names what `T::f` names in code

A qualifier that is a typedef's name stands for the impls `T::f` would search for it: `typedef_impls` for a Cove typedef (added by `static-calls-on-vector-types`), `impl_type_symbol` of its type for a C typedef ([src/sema/impls.cpp:82](src/sema/impls.cpp#L82)). The precedent is that plan's `statics_at`, which writes index lines from the same two calls. Typedefs are transparent, as in code: `size_t` and `uint64_t` both name `impl size_t`'s functions on LP64, and `Text` with `typedef char *Text;` names `impl char *`'s. The module before the typedef is the function's module, as it is for a struct today.[^module]

With the test fixture of [Addendum: test files](#addendum-test-files), whose `linear` declares the typedefs and whose `geometry` holds the impls:

| Subject | Names `sum` of `impl float<3>` in `geometry`? | Why |
| --- | --- | --- |
| `Vec3f::sum` | yes | `linear`'s `Vec3f` names `float<3>` |
| `geometry::Vec3f::sum` | yes | the module before it is the function's |
| `float<3>::sum` | yes | the type as the answers spell it |
| `linear::Vec3f::sum` | no: "no declaration named 'linear::Vec3f::sum'" | `linear` is the typedef's module, not the function's |
| `Vec3f::length` | no | no impl on `float<3>` has `length` |

### `alias` lines, one per impl head and impl function and typedef

For each impl and each typedef whose name names the impl's type, the index writes an `alias` line at the impl's head and one at each of its functions: `alias`, that place, the typedef's place, and the impl as the typedef spells it, `Vec3f` or `Vec3f::Zero`. The function's `top` record keeps its container, `float<3>` or `float<3>::Zero`. Lines are keyed by place, so two modules' structs of one name never share their typedefs.[^per-place]

```text
alias|types/geometry.cove|8|1|types/linear.cove|1|18|Vec3f
alias|types/geometry.cove|9|11|types/linear.cove|1|18|Vec3f
alias|types/geometry.cove|15|17|types/linear.cove|1|18|Vec3f::Zero
```

The typedefs are every module's own Cove typedefs and the C typedefs in each module's `Module::c_visible`. A typedef whose type has no impl gets no line.[^visible-c]

### The answer prints the impl's type, as cove's messages spell it

A container is printed as the index gives it, `impl_function_spelling` without the name: `float<3>::sum`, `float<4,4>::identity`, `unsigned long::lanes`, `char *::width`, `float<3>::Zero::zero`, `struct Pair<int>::first`. `qualified` no longer cuts the container at its first `<`.[^strip] The answer never names a typedef: one type has many, and the declaration text after the colon shows how the head was written.[^canonical]

| Function | Container today | Container after |
| --- | --- | --- |
| `sum` in `impl Vec3f` | `float` | `float<3>` |
| `zero` in `impl Zero for Vec3f` | `float` (the trait is lost too) | `float<3>::Zero` |
| `first` in `impl Pair<int>` | `struct Pair` | `struct Pair<int>` |
| `width` in `impl char *` | `char *` | `char *` (unchanged) |

### `impls` follows `alias` lines too

`impls` with a typedef subject lists every impl on the typedef's type, however its head is written: a head is listed when its own record targets a subject (as today), or when one of its `alias` lines names a subject's place.

---

## Public API

The index line, in `docs/build/editor-index.md`'s terms:

```text
alias|<impl head or impl function: file|line|column>|<typedef: file|line|column>|<the impl as the typedef spells it>
```

No other interface changes. `cove query` takes the subjects of the decision table above.

---

## Internal Structure

`Indexer::typedef_names` ([src/sema/index.cpp](src/sema/index.cpp), after `impl_type_place`):

```cpp
/** A typedef's place, as a target, and its name. */
using TypedefNames = std::map<const Symbol *, std::set<std::pair<std::string, std::string>>>;

/**
 * The typedefs that name each type an impl is on, as `T::f` takes them (spec 3.4): every module's own Cove typedefs,
 * by typedef_impls, and the C typedefs its `import c` lines make visible, by impl_type_symbol of their type; each as
 * its place, a target, and its name.
 */
TypedefNames typedef_names() {
    TypedefNames names;
    auto add = [&names](const Symbol *owner, const std::string &to, const std::string &name) {
        if (auto found = names.find(owner); found != names.end()) {
            found->second.emplace(to, name);
        }
    };

    for (const ImplInfo &impl : _program.impls.all) {
        names[impl.type];
    }

    for (const auto &module : _program.modules) {
        for (const auto &[name, sym] : module->scope.symbols) {
            if (sym->kind == SymbolKind::Typedef) {
                add(typedef_impls(*sym, _program.impls, _program.types), target_of(declared_at(*sym)), name);
            }
        }

        for (const auto &[name, c] : module->c_visible.typedefs) {
            if (c.type != nullptr) {
                add(impl_type_symbol(_program.impls, c.type), target_of(c.file, c.line, c.col), name);
            }
        }
    }

    return names;
}
```

`target_of(c.file, c.line, c.col)` is the string `c_target` returns for the same name, without the `span`, `type` and `cdecl` lines `c_target` writes as a side effect. `TypedefNames` goes in the anonymous namespace before `class Indexer`.

In `members` ([index.cpp:142](src/sema/index.cpp#L142)), `impl_line` returns the head's target, and the loop over impls writes the `alias` lines:

```cpp
TypedefNames typedefs = typedef_names();

for (const ImplInfo &impl : _program.impls.all) {
    const TraitDecl *trait = …;                       // unchanged
    std::string type = impl_type_place(*impl.type);    // unchanged
    std::string head = impl_line(impl, type);
    std::string trait_part = impl.trait != nullptr ? "::" + impl.trait->name : "";

    for (const auto &[to, name] : typedefs[impl.type]) {
        std::string alias = '\t' + to + '\t' + name + trait_part + '\n';
        _sorted.push_back("alias\t" + head + alias);

        for (const auto &function : impl.functions | std::views::values) {
            _sorted.push_back("alias\t" + target_of(function->loc) + alias);
        }
    }

    …                                                  // the implements and static lines, unchanged
}
```

`impl_line` ([index.cpp:1015](src/sema/index.cpp#L1015)) becomes `std::string impl_line(…)`: it keeps `target_of(head)` in a local `at`, uses it in both lines it pushes, and returns it.

In [src/sema/query.cpp](src/sema/query.cpp):

```cpp
// Index, after `impls` (line 96)
std::multimap<Place, std::pair<Place, std::string>> aliases;  // an impl head or function -> the place of a typedef
                                                               // of its type, and the impl as that typedef spells it

// parse_index, after the `impl` branch (line 191)
} else if (head == "alias") {
    index.aliases.emplace(place_of(f, 1), std::pair{place_of(f, 4), f[7]});

// qualified (line 461): the last line becomes
return r.container.empty() ? name(r) : r.container + "::" + name(r);

// named (line 475)
bool named(const Record &r, const std::string &subject) {
    auto module = _index.module_names.find(r.at.file);
    std::string path = module != _index.module_names.end() ? "::" + module->second : "";
    std::vector<std::string> scopes = {qualified(r)};
    auto [from, to] = _index.aliases.equal_range(r.at);

    for (const auto &alias : std::ranges::subrange(from, to) | std::views::values) {
        scopes.push_back(alias.second + "::" + name(r));
    }

    return std::ranges::any_of(scopes, [&](const std::string &scope) {
        return (path + "::" + scope).ends_with("::" + subject);
    });
}

// impls (line 932), in the loop over _index.impls
auto [from, to] = _index.aliases.equal_range(head);
bool aliased = std::any_of(from, to, [&keys](const auto &alias) { return keys.contains(alias.second.first); });

if (keys.contains(trait) || keys.contains(record(head).target) || aliased) {
```

`FIELDS` ([query.cpp:43](src/sema/query.cpp#L43)) gains `{"alias", 8}`. Both builds' indexes may write one `alias` line twice; the duplicates in `aliases` change no answer.

---

## Ordered Implementation Steps

1. **Start.** Wait until plan `static-calls-on-vector-types` is on `main`, then branch from it. Check: `grep -n typedef_impls src/sema/lookup.h` shows its declaration.

2. **Index lines.** In [src/sema/index.cpp](src/sema/index.cpp): add `TypedefNames` and `typedef_names` (Internal Structure); make `impl_line` return the head's target; write the `alias` lines in `members`. Update `members`' doc comment: after "an `impl` line for each impl, with the declaration of the type it is on;" add "an `alias` line at each impl's head and at each of its functions for each typedef that names its type (typedef_names);" and add `alias` to its list of line kinds. Update `impl_line`'s doc comment: "…with no doc comment; returns the head's place as a target." Check: `build/debug_checked/cove check --index` on the fixture of step 5 prints the three lines of Architecture Decisions.

3. **Query.** In [src/sema/query.cpp](src/sema/query.cpp): `#include <ranges>`; `FIELDS` and its doc comment ("an `alias`'s eight, ending in the impl as a typedef spells it;"); `Index::aliases`; the `alias` branch of `parse_index`; `qualified`, `named` and `impls` as Internal Structure shows. Doc comments:
    - `qualified`: "A record's name after its container and `::`, as `Point::Area::area` or `float<3>::sum`; for one standing for a C member found by a use, its key, as `struct tm.tm_year` (c_doc_keys)."
    - `named`: "Whether a subject, `name` or `Q::…::name`, ends the record's scope path: its module's name (a `module` line), then its container, or that container as a typedef of its type spells it (an `alias` line), then its name."
    - `impls`: "`impls`: the heads of the impls of a trait or on a type, a typedef's through its `alias` lines however their heads name the type, else the impl functions defining a trait's function."
    - The file's opening comment: "its records, its function `block` lines, its `implements`, `impl`, `alias` and `span` lines".

   Check: `grep -n "find('<')" src/sema/query.cpp` finds nothing.

4. **Size.** `git diff --numstat <start> -- src` totals at most 90 added minus deleted lines, at most 50 of them code.

5. **Test.** In [tests/project/test_query.sh](tests/project/test_query.sh), after the block that ends with the `sort_all` callees check (line 486), before "# Unsaved text", add a block headed `# Impls on built-in, pointer, vector and matrix types: a function by a typedef of its type, a module's or a header's, wherever the impl is, or by the type as answers spell it; the answer names the type (spec 3.4).` It writes `types/linear.cove`, `types/geometry.cove`, `types/main.cove` and `pairs.cove` of [Addendum: test files](#addendum-test-files) with heredocs, then checks, each query with `types/main.cove` (or `pairs.cove`) as its file:
    - `prints` the line of each row of the first table of Expected Behaviour, for each subject in its row; `fails "cove: error: no declaration named 'linear::Vec3f::sum'"` for that subject;
    - `prints` the outline of Expected Behaviour for `q outline types/geometry.cove types/main.cove`;
    - `prints` the `impls` answers and the `callers` answer of Expected Behaviour;
    - `out=$("$COVE" check --index types/main.cove | tr '\t' '|')`, then `grep -qxF` each of the three `alias` lines of Architecture Decisions in `$out`.

6. **MCP text.** In [tools/cove_mcp.py:31](tools/cove_mcp.py#L31), `SUBJECT` becomes: " The subject is a name (`twice`), a qualified name (`Point::sum`, `geo::twice`; `Vec3f::sum` through a typedef of an impl's type, or `float<3>::sum`, the type as answers spell it) or a place (`FILE:LINE` or `FILE:LINE:COL`, the column in bytes, the file relative to `path` or absolute)." Check: `python3 -c 'import ast; ast.parse(open("tools/cove_mcp.py").read())'`.

7. **Queries reference.** In [docs/build/queries.md](docs/build/queries.md):
    - after the subject table's row at line 17, add the row: "| `Vec3f::sum`, `float<3>::sum`, `size_t::lanes` | a function of an impl on the type a typedef names, Cove's or a header's, however the impl's head names the type, as `T::f` names one in code ([spec 3.4](../spec/3-impl-blocks-and-traits.md#34-calls)), or of an impl on the type spelled as the answers spell it, as `float<4,4>`, `unsigned long`, `char *` or `struct Pair<int>`; the module before it is the function's, as for a struct, so `geometry::Vec3f::sum` names a `sum` of an impl in module `geometry` |";
    - the `def` row (line 25): after "its name after its container" insert ", an impl's container being the type it is on as cove's messages spell it, `float<3>::sum` for `sum` in `impl Vec3f` with `typedef float<3> Vec3f;`";
    - the `impls` row (line 30): "the impls of a trait or on a type, on the type a typedef names however their heads name it, or the impl functions that define a trait's function";
    - after the console block that ends with `cove query outline` (it ends at line 96), add: "For a module `linear` with `typedef float<3> Vec3f;` and a module `geometry` with `impl float<3>`, whose method is `sum`, and `impl Zero for Vec3f`:" and a `console` block with `$ cove query def Vec3f::sum`, `source/geometry.cove:9:11: method float<3>::sum: float sum() const`, `$ cove query impls Vec3f`, `source/geometry.cove:8:1: impl float<3>` and `source/geometry.cove:14:15: impl Zero for Vec3f`;
    - Limits (line 118): after the first clause add "; a type is no subject alone, so `impls` takes a typedef of a built-in, pointer, vector or matrix type, not `float<3>`".

8. **Index reference.** In [docs/build/editor-index.md](docs/build/editor-index.md):
    - the container row (line 28): "an impl's function's impl on its `top` line, such as `Point`, `Point::Area`, or for an impl on a type that has no declaration of its own, the type as cove's messages spell it, as `float<3>` and `void *::Show`; …" (the rest unchanged);
    - line 86: add `alias` first in the list of sorted lines, "come the `alias`, `binding`, …";
    - after the `static` line's example (line 173), add: "An `alias` line, eight fields, gives each typedef that names an impl's type, as `T::f` takes it ([spec 3.4](../spec/3-impl-blocks-and-traits.md#34-calls)): `alias`, the place of the impl's head, as its `impl` line gives it, or of one of its functions, the place of the typedef, a module's own or a header's that a module's `import c` lines make visible, and the impl as that typedef spells it, as `Vec3f` or `Vec3f::Zero` where the function's `top` line has `float<3>` or `float<3>::Zero`. `cove query` reads them, so that `Vec3f::sum` names the function ([Queries](queries.md)). For `impl float<3>` at line 8 and its `sum` at line 9 of `types/geometry.cove`, with `typedef float<3> Vec3f;` on line 1 of `types/linear.cove`:" and a `text` block with the first two `alias` lines of Architecture Decisions.

9. **ARCHITECTURE.md.**
    - In the Driver paragraph's `answer_query` sentence: "`implements`, `impl`, `span`" becomes "`implements`, `impl`, `alias`, `span`", and "qualifies a name by its module's name (`module` lines) and its record's container (`named`)" becomes "qualifies a name by its module's name (`module` lines) and its record's container, or that container as a typedef of an impl's type spells it (`alias` lines) (`named`), a typedef's impls also by those lines (`impls`)".
    - In the sentence "After the names come, sorted, the `callable` (…": insert before `callable`: "`alias` (`Indexer::typedef_names`: at each impl's head and function, each typedef, a module's own by `typedef_impls` or a header's in `Module::c_visible` by `impl_type_symbol`, that names the impl's type, with the impl as it spells it), ".

10. **Decisions.**
    - [.agents/ssot/agent-queries.md](.agents/ssot/agent-queries.md): under Decisions, "- 2026-12-18, user decision: `cove query` subjects and answers name the functions of impls on built-in, pointer, vector and matrix types exactly, in a plan of its own (query-impls-on-built-in-types)." After the module-and-trait-docs paragraph (line 25), add "Plan choices of query-impls-on-built-in-types (2026-12-18): a typedef qualifier names the impls `T::f` would search, Cove's by `typedef_impls`, a header's by `impl_type_symbol`, from `alias` lines at each impl's head and function; the module before it is the function's, as for a struct; the answer names the impl's type as cove's messages spell it, `float<3>::sum`, never a typedef; a container is no longer cut at `<`; `impls` of a typedef lists every impl on its type." Under Known gaps: "- A type is no subject alone: `impls 'float<3>'` names no declaration; a typedef of the type is the subject."
    - [.agents/ssot/impls-on-built-in-and-pointer-types.md](.agents/ssot/impls-on-built-in-and-pointer-types.md): in the Details bullet `static-calls-on-vector-types` added, "`cove query` for these impls deferred to `plans/query-impls-on-built-in-types.md`" becomes "`cove query` names their functions by a typedef or the type's spelling (`plans/query-impls-on-built-in-types.md`)". Check: `grep -n query-impls .agents/ssot/impls-on-built-in-and-pointer-types.md`.
    - [.agents/ssot/README.md:91](.agents/ssot/README.md#L91): after "checked again for each query" add "; an impl function also by a typedef of its type or by the type's spelling (`Vec3f::sum`, `float<3>::sum`)".

11. **Finish.** `make`, `make lint`, `make PROFILE=release`, `make test` (through the guard), `make docs`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/sema/index.cpp` |
| Modify | `src/sema/query.cpp` |
| Modify | `tests/project/test_query.sh` |
| Modify | `tools/cove_mcp.py` |
| Modify | `docs/build/queries.md` |
| Modify | `docs/build/editor-index.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/agent-queries.md` |
| Modify | `.agents/ssot/impls-on-built-in-and-pointer-types.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

All with the files of [Addendum: test files](#addendum-test-files), queried as `cove query KIND SUBJECT types/main.cove` (the last two rows with `pairs.cove`); all are in step 5's test.

| Subjects | Answer |
| --- | --- |
| `sum`, `Vec3f::sum`, `float<3>::sum`, `geometry::Vec3f::sum` | `types/geometry.cove:9:11: method float<3>::sum: float sum() const` |
| `Vec3f::Zero::zero`, `float<3>::Zero::zero` | `types/geometry.cove:15:17: function float<3>::Zero::zero: static Self zero()` |
| `Mat4f::identity`, `float<4,4>::identity` | `types/geometry.cove:21:18: function float<4,4>::identity: static Mat4f identity()` |
| `Index::twice`, `int::twice` | `types/geometry.cove:27:9: method int::twice: int twice() const` |
| `size_t::lanes`, `uint64_t::lanes`, `unsigned long::lanes` | `types/geometry.cove:33:19: function unsigned long::lanes: static size_t lanes()` |
| `Text::width`, `char *::width` | `types/geometry.cove:39:12: method char *::width: size_t width() const` |
| `linear::Vec3f::sum` | fails: `cove: error: no declaration named 'linear::Vec3f::sum' (a local is found by its place, FILE:LINE:COL)` |
| `first`, `struct Pair<int>::first` (in `pairs.cove`) | `pairs.cove:6:9: method struct Pair<int>::first: int first() const` |

`Index` and `Text` are `linear`'s typedefs, which `geometry` does not import: a typedef names its type's impls wherever they are. `uint64_t` is visible in `main` only, `size_t` in `geometry` only.

`outline types/geometry.cove`:

```text
types/geometry.cove:4:7: interface Zero: trait Zero
types/geometry.cove:9:11: method float<3>::sum: float sum() const
types/geometry.cove:15:17: function float<3>::Zero::zero: static Self zero()
types/geometry.cove:21:18: function float<4,4>::identity: static Mat4f identity()
types/geometry.cove:27:9: method int::twice: int twice() const
types/geometry.cove:33:19: function unsigned long::lanes: static size_t lanes()
types/geometry.cove:39:12: method char *::width: size_t width() const
```

| Query | Answer |
| --- | --- |
| `impls Vec3f` | `types/geometry.cove:8:1: impl float<3>` then `types/geometry.cove:14:15: impl Zero for Vec3f` |
| `impls Mat4f` | `types/geometry.cove:20:6: impl Mat4f` |
| `impls uint64_t` | `types/geometry.cove:32:6: impl size_t` |
| `impls Text` | `types/geometry.cove:38:1: impl char *` |
| `callers Vec3f::sum` | `types/main.cove:5:5: function main: calls on line 9` |

Unchanged, by the existing tests: every answer of `tests/project/test_query.sh` about `geo.cove`'s structs (`Point::sum`, `Point::Area::area`, `impls Point`).

Manual, in this repository after `make PROFILE=release`: `build/release/cove query def io::File::write` in `tests/std` finds std::io's `write` of `impl File` (`typedef FILE File;`), container `struct _IO_FILE`, and so does `FILE::write`.

---

## Verification

- `make` and `make lint` build without warnings.
- `make test` through the guard: `test_query.sh` with the new block passes, and `test_index.sh`, `test_vscode.sh` and `test_c_headers.sh` pass unchanged (the new lines are a new kind, which the extension skips).
- `make docs` builds with `--strict` (the new spec anchor link).
- Size: step 4.
- Speed: in `tests/std`, `time build/release/cove check --tests --index >/dev/null` before and after the change differ by less than 5%.

---

## Documentation Impact

`docs/build/queries.md` gives the subjects and the answer's container; `docs/build/editor-index.md` the `alias` line and the container field; `tools/cove_mcp.py` the subject text agents read. No spec section changes: spec 3.4 states what a typedef names, and this plan makes the queries follow it. No `lib/` change, so `make api-docs` does not run.

---

## Potential Challenges

- **`typedef_impls` as landed.** If `static-calls-on-vector-types` lands it under another name or signature, call what it landed; the rule is "the symbol whose impls `T::f` searches for the Cove typedef".
- **Shell quoting in the test.** Subjects with `<`, `*` or a space go in single quotes: `q def 'char *::width' types/main.cove`.
- **Header places.** The test checks no header place: the `alias` lines it greps are Cove typedefs', and the C typedefs show only through answers in `geometry.cove`.
- **Columns.** The expected places were read off the fixture with `build/release/cove` on `main`; reformatting the fixture moves them.

---

## Critical Files

- [src/sema/index.cpp:142](src/sema/index.cpp#L142) `members`, [index.cpp:1015](src/sema/index.cpp#L1015) `impl_line`, `impl_type_place`, `c_target`, and `statics_at` from `static-calls-on-vector-types` (the precedent).
- [src/sema/query.cpp:461](src/sema/query.cpp#L461) `qualified`, `named`, `find_subjects`, `impls`, `parse_index`.
- [src/sema/impls.cpp:82](src/sema/impls.cpp#L82) `impl_type_symbol`; `typedef_impls` in `src/sema/lookup.cpp`.
- [src/sema/impls.cpp:274](src/sema/impls.cpp#L274) `impl_function_spelling`, which writes the containers.
- [tests/project/test_query.sh](tests/project/test_query.sh), its `q`, `prints` and `fails` helpers and its single-file blocks (`sep.cove`, `sorts.cove`).
- `plans/static-calls-on-vector-types.md`, its Internal Structure and the index lines it lists.

---

## Non-Goals

- **A type alone as a subject** (`impls 'float<3>'`): no declaration has that name, and the error says so; a typedef of the type is the subject. Recorded as a known gap.
- **The typedef's module before it** (`linear::Vec3f::sum`): the scope path's module is the declaration's, as for structs today.
- **Naming the typedef in answers:** the answer names the type.
- **`struct` in containers** (`struct Pair<int>`, `struct Point *`): kept, as cove's messages spell them.
- **A typedef of an instance naming its generic's impls:** a typedef names the impls `T::f` searches, the instance's own.
- **Editor features** (completion, workspace symbols): they read the index's records, which keep their containers; the extension skips `alias` lines.

---

## Addendum: test files

`types/linear.cove`:

```cove
typedef float<3> Vec3f;
typedef float<4,4> Mat4f;
typedef int Index;
typedef char *Text;
```

`types/geometry.cove`:

```cove
import linear { Vec3f, Mat4f };
import c "stddef.h";

trait Zero {
    static Self zero();
}

impl float<3> {
    float sum() const {
        return self.x + self.y + self.z;
    }
}

impl Zero for Vec3f {
    static Self zero() {
        return (Vec3f){ 0, 0, 0 };
    }
}

impl Mat4f {
    static Mat4f identity() {
        return (Mat4f){ { 1 }, { 0, 1 }, { 0, 0, 1 }, { 0, 0, 0, 1 } };
    }
}

impl int {
    int twice() const {
        return 2 * *self;
    }
}

impl size_t {
    static size_t lanes() {
        return 4;
    }
}

impl char * {
    size_t width() const {
        return 1;
    }
}
```

`types/main.cove`:

```cove
import linear { Vec3f };
import geometry;
import c "stdint.h";

int main(void) {
    Vec3f v = { 1, 2, 3 };
    uint64_t n = 2;

    return (int)(v.sum() - 6) + (int)(n - 2);
}
```

`pairs.cove`:

```cove
struct Pair<T> {
    T a;
}

impl Pair<int> {
    int first() const {
        return self.a;
    }
}

int main() {
    return 0;
}
```

---

## Notes

[^budget]: Estimate by file, code lines. `index.cpp` +35: `TypedefNames` 1, `typedef_names` 24, `members` +9 (the `typedefs` local, `head`, `trait_part`, the two loops and their pushes), `impl_line` +1 (the `at` local and its `return`, one push line reused). `query.cpp` +11: the include 1, `FIELDS` 0 to 1, `Index::aliases` 1, the `alias` branch 2, `qualified` −1, `named` +6, `impls` +2. Doc comments add about 15 lines and blank lines about 10, so the total is about 71.

[^module]: The scope path a subject matches is the declaration's module's name, then its container, then its name ([docs/build/queries.md](docs/build/queries.md)); for `impl Point` in `geometry` with `Point` from `linear`, `linear::Point::sum` names nothing today. A typedef replaces only the container, so the same holds for `Vec3f`. Taking the typedef's module too would give one subject two module rules.

[^per-place]: Function records carry their container only as a string, `impl_function_spelling` without the name. Two modules may each declare `struct Point` with `impl Point *`, both written `struct Point *`; a line that linked a typedef to a container string would give `GeoPtr::f` the other module's functions too. A line at each head and function, from the impls' symbol itself, is exact. The query side then needs no knowledge of types: it compares the subject with each spelling of the container.

[^visible-c]: Resolution takes any C typedef a module can name, so the index walks `Module::c_visible.typedefs`, where names starting with `__` that no `import c` line lists are absent already. A walk of only the typedefs the program writes would miss `uint64_t::lanes` in a program that writes only `size_t`, which still names the function. A bare C name as a subject of its own, as in `impls uint64_t`, still needs a use of it, as for every C declaration today. The walk costs one `impl_type_symbol` per visible typedef, a map lookup by mangled type, and writes lines only for typedefs of types that have impls: in std, the integer typedefs of `<stdint.h>` and `<sys/types.h>`, a few hundred lines in an index of hundreds of thousands.

[^strip]: The cut at `<` came from the first `cove query` (0f730176), which took a field's container from its struct's type, as `struct Stack<int>`. No container needs it now: a generic impl's container is its generic struct's name, `Stack`, which has no `<`. It cuts `float<3>::Zero` to `float`, losing the trait too, so `Zero::zero` names nothing today, and `struct Pair<int>` to `struct Pair`. Probed with `build/release/cove` on `main`.

[^canonical]: A type has a typedef per module and per header, and the impl's head is written with one of them or none. The type is the one name that is the same for every function of the impls, and it is the name a subject can always use. The declaration text after the colon shows the impl function as written.

## Implementation Notes

- **No drift.** `typedef_impls` (`src/sema/lookup.cpp`) landed with the plan's signature; `members`, `impl_line`, `qualified`, `named` and `impls` were found by name, the code as Internal Structure shows. The one change of shape: `impls`' lambda captures `[&]` instead of `[&keys]`, so that its line fits the 120 columns.
- **Test.** The new block of `tests/project/test_query.sh` loops over each row's subjects with `for subject in …`, one `prints` per subject, as step 5 asks. It failed on the start point with `float::sum` for `float<3>::sum` and passes now.
- **Speed.** `build/release/cove check --tests --index` in `tests/std`, three runs each, took 24.7, 24.2 and 23.9 s at the start point and 24.0, 24.2 and 24.1 s with the change, after audit round 3's fix; the index gains 608 `alias` lines over 195,687.
- **Manual check.** In `tests/std`, `cove query def io::File::write` and `cove query def FILE::write` both print `…/std/io.cove:652:34: method struct _IO_FILE::write: [[discardable]] inline Error write(Str text)`, and `cove query impls File` prints `…/std/io.cove:619:6: impl File`.
- **Audit round 1, typedefs of a generic struct's instance.** `typedef_names` took only `typedef_impls`, which gives an instance's own symbol when it has impls of its own, else its generic's; so with `impl Pair<int>` present, `IntPair::get` named nothing and `impls IntPair` left out `impl<T> Pair<T>`, whose `get` `q.get()` calls, while `LongPair::get` found it. The round-1 fix added every typedef's `shared_impl_symbol` beside it, flat; audit round 2 found that this ignored the precedence lookup applies (below) and, for a C struct, added the impls of another module's declaration of the tag, whose statics `T::f` does not reach. The test block gained `aliases.cove`: a Cove typedef of a Cove struct (`Pt::sum`, `impls Pt`), of a header's struct (`File::put`, `FILE::put`, `impls File`), and of three instances, one with impls of its own (`IntPair`), one without (`LongPair`), and one whose own impls hide a generic method and a generic trait impl (`IntBox`). Put to the user (answered below): the plan's Non-goal said a typedef of an instance names "the instance's own" impls — chose the impls `T::f` and method lookup reach, the instance's own and the generic's they do not hide, because the plan's rule is that a typedef names what `T::f` searches, and "own only" would leave `LongPair::get` unnamed though `lp.get()` calls it.
- **Audit round 2, the generic's impls an instance's own hide.** Invariant now: a typedef of an instance names its own impls (`typedef_impls`), and when those exist, its generic's too, less what they hide: a generic inherent function the instance's impls define again (`hiding_function`), and a generic impl of a trait the instance implements itself, head and functions (`find_trait_impl`), as `lookup_impl_function` takes them (spec 8.6). `TypedefNames` carries, for the generic's entry, the instance's own symbol, which `members` checks before each `alias` line; every other entry carries null and is written whole. Readers: `members`, and through the `alias` lines `named` and `impls`.
- **Audit round 3, another module's impls on a declaration of a C tag.** Round 2's fix named the generic's impls for instances only, so a typedef of a C struct, a module's or a header's, no longer named the methods another module writes on a declaration of the tag (`impl struct foo` under `struct foo;`), which a call reaches after the definition's own (spec 2.4): `def Bar::three` said "no declaration" and `impls Bar` left that impl out. Round 2's notes gave a wrong reason for leaving it: the static functions to leave out are told by `has_self`, which needs no change to resolution. Invariant now: every typedef, Cove's or a header's, names its own type's impls (`typedef_impls`, `impl_type_symbol`) and those of its type's `shared_impl_symbol`, a generic's for an instance and the declaration's for a C tag's definition (`own_or_generic_impl`), less what the own type's impls hide (`find_trait_impl`, `hiding_function`), and less, for a C tag's declaration, the static functions `T::f` does not reach (`resolve_type_path` takes no `shared_impl_symbol` for a C struct's typedef). `TypedefNames` marks an entry reached through `shared_impl_symbol` and carries the own symbol, null when the own type has no impls, which then hides nothing. Readers: `members`, and through the `alias` lines `named` and `impls`. `test_query.sh` gained `twin/`, a module whose impl is on a header's declaration of `struct foo`: `Bar::three` and `CFoo::three` name its method, `Bar::two` only the definition's, `Bar::one`, its static, nothing, and `impls Bar` both impls. This fix came after the audit's third and last round, so no reviewer has seen it.
- **Found later, not fixed:** audit round 2 found that the type's own spelling, `struct Pair<int>::get`, does not name the generic's `get`, which `IntPair::get` names: a container spelled as the answers spell it matches only the impl's own container (`named`). Left for the user to decide with the Non-goal question above.
- **Review after the audit cap (orchestrator, 2026-12-18).** A fresh read-only review of round 3's fix found one wrong answer and one rare one, both fixed in `members` (`src/sema/index.cpp`) with tests in `test_query.sh`, seen failing first: a typedef of an instance named the generic's static functions, `def IntCell::make` and `def LongCell::Make::build`, which `T::f` does not reach (spec 3.4), so a static function of a generic is now never named through a typedef; and an own function hid a shared one of the other kind, so with `static int four()` in the definition's impl and `int four() const` in another module's impl on the tag's declaration, `def Bar::four` left out the method `b.four()` calls, so hiding now needs the same kind (`is_wanted` in `lookup_impl_function`).
- **Size.** `src/` grows by 92 lines in total (118 added, 26 removed) and 58 code lines, against the budget of 90 and 50, after the review fix below. Put to the user (answered below): accept the overrun of 8 code lines and 2 lines in all — chose to keep it because the lines are the precedence and reach checks of audit rounds 2 and 3, without which a typedef names a function its type's calls do not reach, or misses one they do; the plan's "own only" rule fits the budget but names nothing for a typedef of an instance without impls of its own.
- **User answers, 2026-12-19.** A typedef of an instance reaches the instance's own impls and the generic's functions those impls do not hide, as chosen above. The overrun of 58 code lines and 92 in all is accepted. `struct Pair<int>::get`, the instance's own spelling, is to follow the same rule as its typedef, also for an instance without impls of its own. Plan `typedef-instance-static-calls`, later in this chain, does that.
