---
depends-on: [c-header-visibility]
---

# C Header Name List — Implementation Plan

## Overview

Names starting with `__` that a C header declares are left out of what the header makes visible (spec 2.4, [c-header-visibility.md](plans/implemented/c-header-visibility.md)). This plan adds the escape hatch the user asked for: a brace list after the header, `import c "lw.h" { __lw_word, __lw_get };`, makes the listed names visible like the header's other names. A listed name is typed for the checker, visible in the module and in the modules that import it directly, and reachable as `m::__lw_get`.

Two files change. The import pre-pass reads the list into the existing `Import::names` ([src/modules/imports.cpp:89](src/modules/imports.cpp#L89)). The header reader records `__` names like any other and leaves them out per `import c` line when it fills `Module::c_exported` ([src/sema/c_headers.cpp:368](src/sema/c_headers.cpp#L368)). `Module::c_visible`, the parser's type oracle, name resolution and the checker already work from `c_exported`, so they need no change.

**Budget: `src/` grows by at most 40 lines of code and 60 lines in total** (insertions minus deletions; the total counts comments and blank lines). About 10 code lines are in `src/modules/imports.cpp` and 25 in `src/sema/c_headers.cpp`. Tests and docs are extra: one diagnostics test and two error tests.

---

## Architecture Decisions

### Decisions made by the user

1. An escape hatch in the module's `.cove` file lets a module expose `__` names from a C header.
2. Selecting and renaming imported names uses the brace form, `import a::b { n as z };`. There is no `from … import` syntax.
3. Out of scope here: a stricter opt-in visibility flag for C headers, planned separately. This design must stay compatible with it.

### The list reuses the module import's brace list

`import c "h" { __a, __b };` is parsed by `ImportScanner::parse_name_list`, the parser of `import a::b { n1, n2 };`, into `Import::names`. That brace list is the precedent ([src/modules/imports.cpp:89](src/modules/imports.cpp#L89)). For a C header the list differs in three ways:

- A listed name is not checked for `__` (spec 3.6 forbids `__` only in names declared in Cove).
- There is no `as` alias.[^no-as]
- Each name must start with `__`.[^only-reserved]

The list comes right after the header string, before `link`.[^before-link]

| Import line | Result |
|---|---|
| `import c "lw.h" { __lw_word, __lw_get };` | both names visible |
| `import c "zlib.h" { __x } link "z";` | `__x` visible, `-lz` linked |
| `import c "lw.h" { };` or `{ __lw_get, }` | allowed, as for module imports: no names, or a trailing comma |
| `import c "stdio.h" { printf };` | error at `printf`: `only names starting with '__' can be listed after 'import c', not 'printf' (spec 2.4)` |
| `import c "lw.h" { __lw_get as get };` | error at `as`: `expected '}' to close the import list` |
| `import c "zlib.h" link "z" { __x };` | error at `{`: `expected ';' after import` |

### A listed name must be something its own line's header brings

Each line keeps the `__` names that its header brings and that it lists. A listed name its header does not bring is an error at the name: `C header 'stdio.h' has no declaration named '__nope'`. The error stops the build after the C headers are read, like a libclang error.[^stop] What a header brings is what the visibility plan already attributes to its line: its own declarations and macros, and those of the headers it includes.[^per-line]

| Module's lines | Listed name | Result |
|---|---|---|
| `import c "a.h" { __in_a };`, `a.h` declares `__in_a` | `__in_a` | visible |
| `import c "a.h" { __in_sub };`, `a.h` includes `sub.h`, which declares it | `__in_sub` | visible: `sub.h` came in through `a.h`'s line |
| `import c "a.h" { __in_b }; import c "b.h";`, only `b.h` declares it | `__in_b` | error: `C header 'a.h' has no declaration named '__in_b'` |
| `import c "a.h" { __A_MAX };`, `a.h` has `#define __A_MAX 7` | `__A_MAX` | visible as a macro: `m::__A_MAX` reaches it, with unknown type |

A listed name that is also a macro of a visible header follows the existing rule: it is used as the macro, so it has no type.

### The reader records `__` names, and each line drops the ones it does not list

`HeaderReader::read_declaration` stops filtering names that start with `__`. A new `merge_listed` replaces the `merge` call in `read_exports`: it copies one header's declarations into `module.c_exported`, leaving out each `__` name that the module's line does not list, and reports listed names the header lacks.[^filter-late] Each own line of the header is merged, so two lines for the same header each keep what they list.

The C types that use an unlisted `__` name keep its meaning, as today, because the reader converts canonical types.

### Compatible with a stricter visibility flag

The list only adds names to what a line exposes, at the point where `read_exports` decides what a line exposes. A stricter filter, such as one that exposes only what a header declares itself, would act at the same point. Since non-`__` names are rejected in the list today, that plan is free to let the list name any name its filter hides.

---

## Internal Structure

`src/sema/c_headers.cpp`, a new free function after `merge` ([src/sema/c_headers.cpp:319](src/sema/c_headers.cpp#L319)):

```cpp
/**
 * Add to `into` what the header of the `import c` line `line` brings, `from`, leaving out each name starting with `__`
 * (C23 7.1.3) that `line` does not list (spec 2.4); the C types that use such a name keep its meaning.
 *
 * @returns false after reporting each name `line` lists that `from` does not hold.
 */
bool merge_listed(CDeclarations &into, CDeclarations from, const Import &line) {
    bool ok = true;

    for (const ImportedName &name : line.names) {
        if (!from.typedefs.contains(name.name) && !from.values.contains(name.name) && !from.macros.contains(name.name)) {
            error(name.loc, "C header '" + line.header + "' has no declaration named '" + name.name + "'");
            ok = false;
        }
    }

    auto hidden = [&](const std::string &name) {
        return name.starts_with("__") && std::ranges::find(line.names, name, &ImportedName::name) == line.names.end();
    };

    std::erase_if(from.typedefs, [&](const auto &entry) { return hidden(entry.first); });
    std::erase_if(from.values, [&](const auto &entry) { return hidden(entry.first); });
    std::erase_if(from.macros, hidden);
    merge(into, from);

    return ok;
}
```

`HeaderReader::read_exports`, the loop at the end ([src/sema/c_headers.cpp:382-391](src/sema/c_headers.cpp#L382)) becomes:

```cpp
    // An own header that a module below includes too is still the module's own. Each own line of a header keeps the
    // names starting with `__` it lists.
    bool ok = true;

    for (size_t i = 0; i < imports.size(); ++i) {
        for (const Import &own : module.imports.imports) {
            if (own.header == imports[i]->header) {
                ok = merge_listed(module.c_exported, entry->second[i], own) && ok;
            }
        }
    }

    return ok;
```

A module import has an empty `header`, and `imports[i]->header` never is, so comparing headers is enough.

`src/modules/imports.cpp`, `parse_name_list` after the change:

```cpp
    void parse_name_list(Import &import) {
        bool is_c = import.kind == ImportKind::CHeader;
        advance();

        while (!_tok.is("}")) {
            Loc loc = _tok.loc;
            std::string text = expect_identifier("name", !is_c);
            ImportedName &name = import.names.emplace_back(ImportedName{text, loc, text, loc});

            if (!is_c) {
                parse_alias(name.binding, name.binding_loc);
            } else if (!text.starts_with("__")) {
                error(loc, "only names starting with '__' can be listed after 'import c', not '" + text + "' (spec 2.4)");
            }

            if (!_tok.is(",")) {
                break;
            }

            advance();
        }

        expect("}", "to close the import list");
    }
```

---

## Ordered Implementation Steps

1. **Check the base.** `make` and `make test` pass on `main`.

2. **The import pre-pass: `src/modules/imports.h`, `src/modules/imports.cpp`.**
   - `imports.h`: the comment of `Import::names` becomes `/** Names made usable unqualified by a selective import, or the names starting with `__` that `import c "h" { … };` makes visible (spec 2.4). */`. Wrap at 120 columns.
   - `imports.cpp`, class comment ([line 14](src/modules/imports.cpp#L14)): the first grammar line becomes `import c "header.h" [{ name (, name)* [,] }] [link "name" (, "name")*] ;`.
   - `parse_c_header` ([line 58](src/modules/imports.cpp#L58)): after `import.header = expect_plain_string(…);`, add a blank line and `if (_tok.is("{")) { parse_name_list(import); }`, before the `link` check.
   - `parse_name_list` ([line 89](src/modules/imports.cpp#L89)): as in `## Internal Structure`. Give it a doc comment: `/** Parse a brace list of names: for a module, each with an optional `as` alias (spec 2.5); for a C header, names starting with `__` (spec 2.4). */`.
   - `expect_identifier` ([line 117](src/modules/imports.cpp#L117)): add a parameter `bool declares`, with no default. Call `check_declared_name` only when it is true. Give it a doc comment: `Consume an identifier; one this import declares (`declares`) is reported if it contains `__` (spec 3.6).` Pass `true` at the other three call sites (lines 72, 78 and 113).
   - Check: `make` succeeds with clang-tidy; `make test` passes unchanged.

3. **The header reader: `src/sema/c_headers.h`, `src/sema/c_headers.cpp`.**
   - `c_headers.h`, the comment of `CDeclarations` ([line 23](src/sema/c_headers.h#L23)): `a name starting with `__` (C23 7.1.3)` becomes `a name starting with `__` (C23 7.1.3) that its `import c` line does not list`.
   - `c_headers.cpp`, `read_declaration` ([line 135-137](src/sema/c_headers.cpp#L135)): the line `bool visible = out != nullptr && !name.starts_with("__");` becomes `bool visible = out != nullptr;`. Its comment becomes: `// A built-in macro comes from no header. A name reserved for the implementation (C23 7.1.3), such as `__off_t`, is recorded too: merge_listed leaves it out unless its line lists it (spec 2.4).`
   - Add `merge_listed` after `merge` (`## Internal Structure`). Wrap any line past 120 columns, as the rest of the file does.
   - `read_exports`: replace its last loop and `return true;` with the code in `## Internal Structure`. Its doc comment becomes: `Fill `module.c_exported` with what its own headers bring (spec 2.5), read after the headers of every module it imports, directly or not, which keep what they bring; a name starting with `__` only when its line lists it (spec 2.4). False after reporting libclang's errors or a listed name that its header does not bring.`
   - Check: `grep -n 'starts_with("__")' src/sema/c_headers.cpp` prints only the line in `merge_listed`; `make`; `make test` passes unchanged.

4. **Tests.** Create the files in `## Expected Behaviour`:
   - `tests/diagnostics/c_header_name_list/`: `lw.h`, `low.cove`, `mid.cove`, `main.cove`, `expected.txt`.
   - `tests/errors/c_name_list_not_reserved/`: `main.cove`, `expect`.
   - `tests/errors/c_name_list_undeclared/`: `main.cove`, `expect`.
   - Check: `make test` passes.

5. **Docs.**
   - `docs/spec.md` 2.4, first bullet ([docs/spec.md:56](docs/spec.md#L56)): after "Names that start with `__`, which C reserves for the implementation, are left out, but their types stay available inside the C types that use them." add "A module makes such a name visible by listing it (next bullet)."
   - `docs/spec.md` 2.4: after the `link` bullet ([docs/spec.md:57](docs/spec.md#L57)), add the bullet: "- `import c "header.h" { __a, __b };` makes the listed names visible like the header's other names, although they start with `__`: typed, visible in the module and in the modules that import it directly, and reachable as `m::__a` (2.5). Each listed name must start with `__`, and the header must declare it or define it as a macro, itself or through the headers it includes; anything else is an error. A listed name cannot be renamed with `as`. The list goes before `link`: `import c "zlib.h" { __x } link "z";`."
   - `docs/spec.md` 2, the example block ([docs/spec.md:32](docs/spec.md#L32)): after the `zlib.h` line, add `import c "lw.h" { __lw_word };       // C header, exposing a name with '__', see 2.4`, aligned with the comments above it.
   - `docs/tour.md` section 7 ([docs/tour.md:320](docs/tour.md#L320)): after "…even where a Cove function of that name hides it.", add "Names starting with `__` are left out, as C reserves them for the implementation; list one to expose it: `import c "lw.h" { __lw_word };`."
   - `CLAUDE.md`, architecture item 6: replace "Names starting with `__` are left out." with "Names starting with `__` are left out, unless the module's `import c` line lists them (`import c "h" { __foo };`, `Import::names`, spec 2.4); a listed name its header does not bring stops the build."
   - `CLAUDE.md`, Decisions already made, the C header visibility bullet: after "names starting with `__` are not made visible, and pass through to C when used" add "; `import c "h" { __foo };` makes a listed `__` name visible like the header's others, and only `__` names may be listed, with no `as`". Make the same change to the matching bullet in `NOTES.md`'s Settled list.
   - Check: `grep -n '{ __' docs/spec.md docs/tour.md CLAUDE.md NOTES.md` shows each new sentence.

6. **Run everything.** `make` with clang-tidy clean, `make test`, `make PROFILE=release`. Then check the budget:
   - `git diff --shortstat main -- src`: insertions minus deletions is at most 60.
   - `git diff main -- src | grep '^[+-][^+-]' | grep -v '^[+-]\s*\(//\|\*\|/\*\*\|$\)' | cut -c1 | sort | uniq -c`: added minus removed code lines is at most 40.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/modules/imports.h` |
| Modify | `src/modules/imports.cpp` |
| Modify | `src/sema/c_headers.h` |
| Modify | `src/sema/c_headers.cpp` |
| Create | `tests/diagnostics/c_header_name_list/lw.h` |
| Create | `tests/diagnostics/c_header_name_list/low.cove` |
| Create | `tests/diagnostics/c_header_name_list/mid.cove` |
| Create | `tests/diagnostics/c_header_name_list/main.cove` |
| Create | `tests/diagnostics/c_header_name_list/expected.txt` |
| Create | `tests/errors/c_name_list_not_reserved/main.cove` |
| Create | `tests/errors/c_name_list_not_reserved/expect` |
| Create | `tests/errors/c_name_list_undeclared/main.cove` |
| Create | `tests/errors/c_name_list_undeclared/expect` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

All cases below run through `make test`.

**Listed names are typed, visible and exported; unlisted ones stay hidden.** `tests/diagnostics/c_header_name_list/lw.h`:

```c
// A C header for the c_header_name_list test: names reserved for the implementation, three of which low.cove lists.
#ifndef LW_H
#define LW_H

typedef struct LwPt {
    int x;
} LwPt;

typedef int __lw_word;    // listed: a type name in low.cove and in its importers
LwPt *__lw_get(void);     // listed: typed
LwPt *__lw_hidden(void);  // not listed: hidden, passed to C when used
#define __LW_MAX 7        // listed: a macro, reachable as low::__LW_MAX

#endif
```

`low.cove`:

```
// Lists three of lw.h's reserved names, which this module and the modules importing it then see like the header's
// other names (spec 2.4).
import c "lw.h" { __lw_word, __lw_get, __LW_MAX };

__lw_word low_max() { return __LW_MAX; }
```

`mid.cove` (line numbers matter for `expected.txt`):

```
// Imports low directly, so it sees the reserved names low lists, unqualified or as low::name (spec 2.4, 2.5).
import low;

void uses() {
    __lw_get().nope;            // listed: typed, so struct LwPt is known here
    low::__lw_get().nope;       // the same function, through the module
    __lw_word w = 0;            // a listed typedef is a type name here
    w.nope;
    (void)low::__LW_MAX;        // a listed macro, through the module: unknown type, no diagnostic
    __lw_hidden().nope;         // not listed: hidden, so unknown type and no diagnostic
    (void)low::__lw_hidden;     // not listed: low does not expose it
}
```

`main.cove`:

```
// Imports mid only: the names low lists are two imports away, so they are left to the C compiler (spec 2.2).
import mid;

int main() {
    __lw_get().nope;            // not visible here: unknown type, no diagnostic
    return 0;
}
```

`expected.txt`:

```
mid.cove:5:16: error: 'struct LwPt' has no member named 'nope'
mid.cove:6:21: error: 'struct LwPt' has no member named 'nope'
mid.cove:8:7: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)
mid.cove:11:16: error: module 'low' has no declaration named '__lw_hidden'
```

Line 5 of `main.cove`, lines 9 and 10 of `mid.cove` and line 5 of `low.cove` give no diagnostic. Without this plan, line 3 of `low.cove` would be an error (`expected ';' after import`).

**A listed name must start with `__`.** `tests/errors/c_name_list_not_reserved/main.cove` holds `import c "stdio.h" { printf };`, a blank line and `int main() { return 0; }`. `expect` holds `only names starting with '__' can be listed after 'import c', not 'printf'`.

**A listed name must be one its header brings.** `tests/errors/c_name_list_undeclared/main.cove` holds `import c "stdio.h" { __nope };`, a blank line and `int main() { return 0; }`. `expect` holds `C header 'stdio.h' has no declaration named '__nope'`.

**Other cases**, from the tables in `## Architecture Decisions`, checked by hand with `cove emit` (not added as tests):

| Source | Result |
|---|---|
| `import c "lw.h" { __lw_get as get };` | `expected '}' to close the import list` |
| `import c "stdio.h" link "m" { __x };` | `expected ';' after import` |
| `import c "lw.h" { };` | same as `import c "lw.h";` |
| every existing test | passes unchanged: none has a list after `import c`, and unlisted `__` names stay hidden |

---

## Verification

- `make` builds with clang-tidy clean; `make PROFILE=release` builds.
- `make test` passes, including `diagnostics/c_header_name_list`, `errors/c_name_list_not_reserved`, `errors/c_name_list_undeclared`, and the unchanged `diagnostics/c_header_visibility` (whose `__low_internal` stays hidden).
- The three hand checks under **Other cases**, with `build/debug_checked/cove emit <file> -d <scratch dir>`.
- `time build/release/cove emit tests/run/std_libc/main.cove -d <scratch dir>` is within about 2 ms of `main`.[^filter-late]
- The budget check in step 6.

---

## Documentation Impact

- `docs/spec.md` 2 (example block) and 2.4, `docs/tour.md` section 7, `CLAUDE.md` (architecture item 6, decisions) and `NOTES.md` (Settled): step 5.
- Spec 2.5 needs no change: `m::name` already reaches what m's own headers make visible, which now includes listed names.
- Spec section 8's open questions are not touched.

---

## Potential Challenges

- **A name that belongs to a module below.** A `__` name that the module's header and a header of a module it imports both bring through a shared guarded sub-header belongs to the latter (CLAUDE.md known gaps), so listing it gives `has no declaration named`. That is the existing gap, not a new one; the error at least says so instead of hiding the name silently.
- **`as` gets the generic message** `expected '}' to close the import list`. Spec 2.4 says renaming is not allowed, which explains it.
- **`std::erase_if` on `unordered_map`** needs C++20, which the build uses; `<unordered_map>` and `<unordered_set>` are already included through `c_headers.h`.
- **The copy in `merge_listed`** (`from` by value) copies one header's declarations per own line. That is a few hundred entries for a libc header, negligible beside the libclang parse.

---

## Critical Files

- [src/modules/imports.cpp:89](src/modules/imports.cpp#L89) — `parse_name_list`, the precedent: the module import's brace list.
- [src/sema/c_headers.cpp:368](src/sema/c_headers.cpp#L368) — `read_exports`, where each own line's declarations go into `c_exported`.
- [src/sema/c_headers.cpp:127](src/sema/c_headers.cpp#L127) — `read_declaration`, which filters `__` names today.
- [src/sema/collect.cpp:354](src/sema/collect.cpp#L354) — `bind_selected_names`; `bind_imports` skips C header imports before calling it (`target == nullptr`, line 379), so a C list never reaches it.
- [tests/diagnostics/c_header_visibility/](tests/diagnostics/c_header_visibility/) — the test the new one mirrors.

---

## Non-Goals

- **Renaming with `as`** (`import c "h" { __foo as foo };`).[^no-as]
- **Listing names that do not start with `__`.** They are visible already; the stricter visibility flag may give them a meaning later.[^only-reserved]
- **A stricter opt-in visibility flag**: planned separately.
- **`__` tags** (`struct __locale_struct`): tags are known program-wide already, so a list has nothing to add for them.
- **A run test**: the generated C does not change, since a listed name prints as written, as an unlisted one does.

---

## Notes

[^no-as]: Renaming a C name would need the backend to print the original spelling for the alias. Today a C name has no Cove symbol to carry a C name: the resolver binds it to a `CName` (type and must-use only) and the backend prints it as written. An alias would need a new spelling field on `NamePath` or `CName`, a clash check with the module's own declarations, and handling in the parser's type oracle for aliased typedefs. The user's request is to expose `__` names, not to rename them, so the list takes plain names only, and spec 2.4 says so.

[^only-reserved]: A non-`__` name is visible already, so listing it could only be a no-op or an error. A no-op would read like a selective import that limits what the header exposes, which it would not do. An error keeps that meaning free for the stricter visibility flag being planned in parallel, which might want `import c "h" { name };` to expose a name its filter would hide. It costs one `if` in the scanner.

[^before-link]: The names belong to the header, so they follow it, as a module's list follows the module path and its `as`. After `link "z"` they would read as belonging to the library.

[^stop]: A missing name is most likely a typo or a name the header declares only under some `#if`. Going on would turn it into confusing later errors: a listed typedef that is not a type name fails to parse where it is used. libclang errors in the headers stop the build at the same point, in `read_c_headers`, so `read_exports` returning false follows that precedent.

[^per-line]: Checking each name against its own line's header mirrors `import a::b { n };`, where `n` must be declared by `b` (`module 'b' has no declaration named 'n'`), and the error can name the header. Checking against all of the module's headers together would be the same amount of code but would accept a list on the wrong line.

[^filter-late]: The reader caches each in-memory C file by its list of headers and shares the result between modules (`HeaderReader::_parsed`). Two modules can read the same file but list different names, so the filter cannot run in `read_declaration` without adding the lists to the cache key. Filtering in `merge_listed` keeps one rule in one place. The cost is recording `__` names that are then dropped: for `std::libc`'s 14 headers, clang 18 counts 234 typed `__` declarations (162 functions, 69 typedefs, 3 variables) and about 600 header `__` macros beside about 1,000 other names, each converted or inserted once per C file read, and copied per module. That is well under a millisecond against about 13 ms for the libclang parse.

## Implementation Notes

- **Start point.** The branch starts at `feature/pkg-config` (5d9f40a), which added a `pkg "p", …` clause to `import c` after `link` (`parse_c_header` in `src/modules/imports.cpp`). The list still goes right after the header string, so the grammar line of the class comment reads `import c "header.h" [{ name (, name)* [,] }] [link …] [pkg …] ;`, and `import c "h" { __x } link "z" pkg "p";` parses. Otherwise only line numbers moved; no other drift.
- **Spec placement.** The new spec 2.4 bullet goes after the `pkg` bullet rather than right after the `link` bullet, and says "The list goes before `link` and `pkg`", so the two clause bullets stay together. The spec's import example gets the `lw.h` line after the `png.h` line, which the plan did not know about.
- **`low::__lw_hidden` moved to an error test.** The plan's `mid.cove` line 11, `(void)low::__lw_hidden;`, is a name-resolution error, and a failed `resolve_names` stops before `check_types` (`generate_c` in `src/main.cpp`), so with it the three checker errors of `expected.txt` never print. That line and its expected line are left out of `tests/diagnostics/c_header_name_list`, and the case is `tests/errors/c_name_list_unlisted` (`lw.h` with one listed and one unlisted `__` function, `low.cove` listing one, `main.cove` calling both through `low::`), which expects `module 'low' has no declaration named '__lw_unlisted'`.
- **Line wrap.** The `only names starting with '__' …` error call in `parse_name_list` passes 120 columns on one line, so its message moves to a second line.
- **Two error tests beyond Expected Behaviour**, from the audit: `tests/errors/c_name_list_alias` (`{ __x as x }`) and `tests/errors/c_name_list_after_link` (`link "m" { __x }`), which the plan left to hand checks. The audit's cheap advisories were fixed as well: a blank line after the `if (declares)` block in `expect_identifier`, `read_declaration`'s `visible` renamed `from_header` (it no longer means visible), `ImportedName`'s comment covering a C header's list, and `is_c` renamed `is_c_header` as in `parse_import`. Duplicate names in a C list (`{ __a, __a }`) are still accepted, harmlessly: rejecting them would pass the budget.
- **Decision made by the user after the audit: a listed name is checked against all of the module's own headers together**, replacing the accepted default that a listed name must come from its own line's header. Each file is credited to the first `#include` line that brought it, so when two of a module's own headers include one guarded sub-header, its names belong to the first line, and the per-line check rejected a name listed on the second: `import c "stdio.h"; import c "sys/types.h" { __off_t };` reported `C header 'sys/types.h' has no declaration named '__off_t'`, although spec 2.4 counts a header's included headers. Every line merges into the same `Module::c_exported`, so checking per line only decided which line may list a name. The plan's `merge_listed`, which copied and filtered each own line's declarations, is replaced by `drop_unlisted(module, c)`, a sibling of `drop_macros`: `read_exports` keeps its merge loop unchanged and then calls it once on `module.c_exported`, which reports each listed name the merged declarations lack, at the name and naming its line's header, and removes each `__` name no line lists. That also drops the per-line copy of `CDeclarations`. Spec 2.4 now says one of the module's own headers must bring a listed name, and CLAUDE.md names `drop_unlisted`. The regression is pinned in `tests/diagnostics/c_header_name_list`: `lw.h` and the new `lw2.h` both include the new `lw_sub.h`, `low.cove` lists `__lw_sub` on `lw2.h`'s line, and `mid.cove` lines 11-12 use it as a typed `int` (`mid.cove:12:7`). The glibc case above was checked by hand and now succeeds.
- **A run test after all**, from audit round 2: the plan's Non-Goals say a run test is not needed because the generated C does not change, but it does: a listed function returning a pointer is now typed, so `low::__lw_get().x` gets auto-deref and lowers to `->`, where before it was emitted as `.` and failed in the C compiler. `tests/run/c_header_name_list` pins that, and a listed macro through the module, under `-pedantic-errors -Werror`. Round 2's comment and doc advisories were fixed too (`CDeclarations` and CLAUDE.md say "lines", and spec 2.4's new bullet repeats the exception for what an imported module's header already included). Two advisories are left: `drop_unlisted` also puts module imports' names into `listed`, which is harmless because such a name cannot contain `__` (spec 3.6), and skipping them would pass the budget; and a duplicate name (`{ __a, __a }`) is accepted, and reported twice if its header lacks it.
- **Listed names a module below brought first (fixed at the user's request, 2026-11-14).** A `__` name listed on an own header whose file a header of a module below had already included (`low` imports `a.h`, which includes `h.h`; `mid` imports `low` and lists `import c "h.h" { __hid_t };`) was reported missing, because the file belongs to the context's line. `drop_unlisted` now takes every declaration of the module's C file, checks a listed name against all of it and adds each listed one from it, so the name is found wherever the file declares it. `tests/run/c_header_name_list_below` pins it. The user accepted the size this adds.
- **Size.** `git diff --shortstat 5d9f40a -- src`: 92 insertions, 20 deletions (net +72, budget 60, over by 12 with the user's agreement after the fix above); before that fix it was 78 insertions and 20 deletions (net +58), of which 30 net lines were code (budget 40).
- **Checks.** `make` (clang-tidy clean; the `1 warning generated` lines are clang-tidy's suppressed header warnings, as on the start point), `make test` (193 tests) and `make PROFILE=release` pass. By hand with `cove emit`: `{ }`, `{ __lw_get, }` and `{ __LW_MAX } link "m"` succeed. `build/release/cove emit tests/run/std_libc/main.cove`, averaged over 20 runs, takes 27 ms on the branch against 26–27 ms on the start point.
