---
depends-on: [typed-macro-calls]
---

# Records Clang Declares Itself — Implementation Plan

## Overview

clang declares a few structs itself, in every C file, with no file and no place in C's scope: `struct __NSConstantString_tag` on every target, x86-64's `struct __va_list_tag` and AArch64's `struct __va_list`. C source can reach them only through a typedef clang also declares, `__NSConstantString` or `__builtin_va_list`. When Cove writes such a struct as `struct <name>`, C reads a new, incomplete tag. Today only x86-64's `__va_list_tag` is written correctly, by a name check in `HeaderReader::register_tag` ([src/sema/c_headers.cpp:2296](src/sema/c_headers.cpp#L2296)). For `typedef typeof(*(__NSConstantString *)0) ns_tag_t;` in a header, Cove gives five false results: the "incomplete here" error for `ID(ns).length`, libclang's "variable has incomplete type" for an object-like macro that names a local `ns`, the "conflicting types" clash for an `[[export]]` function the header declares alike, a C compiler error for a generic struct's field of that type, and libclang's "incomplete definition" for a member a macro replaces.

This plan replaces the name check with one table, `CLANG_RECORDS`, of the records clang 20 declares itself in C. `register_tag` names and spells every such record from the table, whichever path reached it, so every place that writes a type in C (`spelled()` in [src/sema/types.cpp:1213](src/sema/types.cpp#L1213)) writes it correctly. A record the table lacks, which clang 20 does not declare in C, gets a type Cove cannot tell, with the record as the reason. The table also takes over AArch64's naming from `HeaderReader::convert`, whose special branch is deleted. Everything here is a proposal; the user decided only that this handling gets its own plan (2026-12-16).

**Budget:** at most 32 added lines of code under `src/` (55 with comments and blank lines), counted by the formula in `## Verification`; about 18 lines are deleted. At most 55 added test lines.

---

## Architecture Decisions

### One table names and spells every record clang declares itself

The table in `register_tag` follows the precedent of `BUILTIN_KINDS` ([src/sema/c_headers.cpp:97](src/sema/c_headers.cpp#L97)), a table of the linked clang's facts that the header reader looks up. It also follows the decision that Cove matches libclang 20's fixed texts (`.agents/ssot/macro-calls.md`, Plan choices, Roles). Each row gives a record's own name, the typedef clang declares for it, and whether that typedef names the record or an array of it. A record clang declares itself is one with a name of its own and no file (`met.own_name && met.place.file.empty()`).[^why-table]

| Record clang declares | Target | Named in messages and hover | Written in C |
|---|---|---|---|
| `struct __NSConstantString_tag` | every target | `__NSConstantString` | `__NSConstantString` |
| `struct __va_list` | AArch64 | `__builtin_va_list` (as today) | `__builtin_va_list` (as today) |
| `struct __va_list_tag` | x86-64 | `struct __va_list_tag` (as today) | `typeof(**(__builtin_va_list *)0)` (as today) |
| any other | none in clang 20 C | `struct <name>` | a type Cove cannot tell |

The rule: a record whose typedef names it is named by that typedef, as `div_t` names an unnamed struct. A record whose typedef names an array of it keeps its own name and is written as that array's element (`TagInfo::c_spelling`).[^aarch64-name]

### Every listed record is a tag Cove source does not share

`register_tag` makes each record clang declares itself with `TypeTable::anonymous_c_tag`, which is not shared by name, never with `c_tag`. Its place no longer goes into `_definitions`, the list of definitions a declared-only tag names.[^not-shared] So a header or Cove code that writes `struct __NSConstantString_tag` gets another, incomplete tag, as in C. Its error then says that no header defines it, not `'' defines it`.

### `convert` no longer names AArch64's record

`HeaderReader::convert` ([src/sema/c_headers.cpp:2059](src/sema/c_headers.cpp#L2059)) loses its `implicit` branch, and `tag_of` loses its `implicit_name` parameter. Through `__builtin_va_list` or through `typeof`, AArch64's record now reaches `tag_of` the same way, and the table names it `__builtin_va_list` either way.[^order]

### A record the table lacks has a type Cove cannot tell

For an own-named record with no file that `CLANG_RECORDS` lacks, `register_tag` sets `TagInfo::type` to `_types.untold("'struct <name>' is a record clang declares itself, which Cove cannot write in C")`. `TypeTable::tag_type` returns `tag.type` once it is set, so every value of that record, everywhere, has that type.[^untold-type] This takes no change at any place that asks libclang or writes C.[^per-site]

The header cache must keep that reason. A `type` line whose unknown type has a reason but no spelling now writes `2` in its scalar word and the reason as the line's text, and `read_type` reads it back with `_types.untold`.[^cache]

---

## Internal Structure

The table, beside `MetTag` in the anonymous namespace of `src/sema/c_headers.cpp`:

```cpp
/** A record clang declares itself in every C file, with no file, which C source names only through clang's typedef. */
struct ClangRecord {
    std::string_view name;          // its own name, `__va_list_tag`
    std::string_view typedef_name;  // the typedef clang declares for it, `__builtin_va_list`
    bool element = false;           // the typedef names an array of it, so C writes it as `typeof(**(T *)0)`
};

/** The records clang 20 declares itself in C (spec 2.4), by register_tag's lookup of their own name. */
constexpr auto CLANG_RECORDS = std::to_array<ClangRecord>({
    {"__NSConstantString_tag", "__NSConstantString", false},  // every target
    {"__va_list", "__builtin_va_list", false},                // AArch64
    {"__va_list_tag", "__builtin_va_list", true},             // x86-64: `struct __va_list_tag[1]`
});
```

`register_tag`'s new opening, inside `if (is_new)`. `named` replaces `met.own_name` in the two lines that record definitions ([src/sema/c_headers.cpp:2304](src/sema/c_headers.cpp#L2304) and [2308](src/sema/c_headers.cpp#L2308)):

```cpp
bool own_record = met.own_name && met.place.file.empty();  // clang declares it itself
bool named = met.own_name && !own_record;                   // a tag Cove source and other parses share by name
const auto *row = std::ranges::find(CLANG_RECORDS, met.name, &ClangRecord::name);
bool listed = own_record && row != CLANG_RECORDS.end();
std::string record_name = listed && !row->element ? std::string(row->typedef_name)
                                                  : std::string(tag_keyword(met.kind)) + " " + met.name;
entry->second = own_record     ? &_types.anonymous_c_tag(met.kind, record_name)
                : !named       ? &_types.anonymous_c_tag(met.kind, met.name)
                : !met.defined ? ...  // the rest of the chain as today
entry->second->c_spelling = listed && row->element ? "typeof(**(" + std::string(row->typedef_name) + " *)0)" : "";

if (own_record && !listed) {
    entry->second->type = _types.untold("'" + record_name + "' is a record clang declares itself, which Cove "
                                        "cannot write in C");
}
```

---

## Ordered Implementation Steps

1. **`TagInfo`'s comments.** In [src/sema/types.h:91](src/sema/types.h#L91), `type`'s comment becomes: the tag's type, made on first use; a record clang declares itself that `CLANG_RECORDS` lacks gets a type Cove cannot tell from `register_tag`. In [src/sema/types.h:96](src/sema/types.h#L96), `c_spelling`'s comment becomes: how C writes a record clang declares itself as an array's element, x86-64's `struct __va_list_tag`, through clang's typedef; empty for any other tag. Check: `grep -n "c_spelling\|the tag's type" src/sema/types.h`.

2. **The table.** In `src/sema/c_headers.cpp`, add `ClangRecord` and `CLANG_RECORDS` (Internal Structure) after `tag_key`, before line 423. Check: `grep -n "CLANG_RECORDS" src/sema/c_headers.cpp` shows the definition only.

3. **`register_tag`.** In [src/sema/c_headers.cpp:2281](src/sema/c_headers.cpp#L2281), add the opening shown in Internal Structure at the top of `if (is_new)`, put the `own_record` branch first in the constructor chain, and replace the `va_list_tag` line and its `c_spelling` line (2296–2297) with the new `c_spelling` line. Replace the comment at 2292–2295 with: a record clang declares itself has no file, and `struct <name>` in C source would declare another tag; it is named and written through the typedef clang declares for it (`CLANG_RECORDS`), and one the table lacks is a type Cove cannot tell; the cached `tag` line holds `own_name`, the name and the file, so a context read from the header cache gets the same. In the two `if` lines that record definitions (2304, 2308), use `named` for `met.own_name`. Update the function's doc comment to add: a record clang declares itself is never shared. Check: `grep -n "va_list_tag" src/sema/c_headers.cpp` finds only the table row.

4. **`convert` and `tag_of`.** In `convert` (line 2059), delete `implicit`, `typedef_declaration`, the `CXFile` and `clang_getExpansionLocation` lines in the loop, and the `if (canonical.kind == CXType_Record && implicit)` block. The loop's last line becomes `written = clang_getTypedefDeclUnderlyingType(clang_getTypeDeclaration(written));`. Its doc comment (2052–2058) keeps the first sentence and says the parts are read as written so their typedefs stay; a record clang declares itself is named and written by `register_tag` (`CLANG_RECORDS`). In `tag_of` (line 2192 and its declaration at line 542), delete the `implicit_name` parameter, the block `if (!implicit_name.empty())` with its comment, and the doc comment's last sentence. Check: `grep -n "implicit" src/sema/c_headers.cpp` finds nothing about typedefs.

5. **Untold types in the header cache.** In `write_type` ([src/sema/c_headers.cpp:3313](src/sema/c_headers.cpp#L3313)), for an unknown type with an empty spelling and a reason, write `2` in place of the scalar flag and the reason in place of the spelling. In `read_type` (line 3263), read a `2` as `_types.untold(text)`, else `_types.unknown(text, scalar != 0)` as now. Update `write_type`'s doc comment: "whether an unknown type is a scalar, or 2 for one Cove cannot tell, and its spelling or that reason". Check: step 9's mutation, run twice.

6. **The diagnostics test.** In [tests/diagnostics/macro_calls/shapes.h](tests/diagnostics/macro_calls/shapes.h), after `ns_tag_t`, add `#define NS_LENGTH (ns.length)`, `#define ns_count length`, a comment "a tag of the record's name written in a header is another, incomplete one, as in C", and `struct __NSConstantString_tag *ns_named(void);`. In [main.cove:55-57](tests/diagnostics/macro_calls/main.cove#L55), replace the known-gap comment and `(void)ID(ns).length;` with a comment "clang's own record is written through its typedef, so libclang types each of these as C does", then `(void)ID(ns).length.x;`, `(void)NS_LENGTH.x;`, `(void)ns.ns_count.x;` and `(void)ns_named()->length;`. In `expected.txt`, replace line 18 with the four lines of cases 1–4 below, at the columns `cove emit` gives.

7. **The run test.** Create `tests/run/clang_records/` with `ns.h`, `main.cove` and `expected.txt` as in cases 5 and 6. `ns.h` has an include guard, the comment "clang declares struct __NSConstantString_tag itself; C source reaches it only through clang's __NSConstantString", `typedef typeof(*(__NSConstantString *)0) ns_tag_t;`, `#define ID(x) x`, `#define NS_LENGTH (ns.length)`, `#define ns_count length` and `long ns_length(ns_tag_t *p);`. `main.cove` has a header comment naming spec 2.4, `import c "ns.h";`, `import std::io;`, `struct Box<T> { T v; }`, `[[export("ns_length")]] long length_of(ns_tag_t *p)` returning `p.length`, and a `main` that sets `ns.length = 3`, makes `Box<ns_tag_t> box = { ns };` and prints `ID(ns).length`, `NS_LENGTH`, `ns.ns_count` and `length_of(&box.v)` with `%ld`. `expected.txt` is `3 3 3 3`.

8. **Documentation.** Make the edits of `## Documentation Impact`.

9. **Mutation check, then restore.** Delete the `__NSConstantString_tag` row and rebuild. Run `tests/diagnostics/macro_calls` twice in the same directory, so the second run reads the header cache. Both runs must give case 11. Restore the row.

10. **Size.** Run the formula of `## Verification` and stay within the budget.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/types.h` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `tests/diagnostics/macro_calls/shapes.h` |
| Modify | `tests/diagnostics/macro_calls/main.cove` |
| Modify | `tests/diagnostics/macro_calls/expected.txt` |
| Create | `tests/run/clang_records/ns.h` |
| Create | `tests/run/clang_records/main.cove` |
| Create | `tests/run/clang_records/expected.txt` |
| Modify | `docs/spec/2-modules.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/macro-calls.md` |

---

## Expected Behaviour

With `ns.h`'s or `shapes.h`'s `ns_tag_t ns`:

| # | Cove | Today | After | Test |
|---|---|---|---|---|
| 1 | `(void)ID(ns).length.x;` | error: `'struct __NSConstantString_tag' is incomplete here: … '' defines it` at `.length` | `error: '.x' needs a struct or union, but the operand has type 'long' (spec 4.1)` | diagnostics |
| 2 | `(void)NS_LENGTH.x;` | warning: Cove cannot tell …: libclang reports "variable has incomplete type …" | the same `'long'` error | diagnostics |
| 3 | `(void)ns.ns_count.x;` | warning: Cove cannot tell …: libclang reports "incomplete definition of type …" | the same `'long'` error | diagnostics |
| 4 | `(void)ns_named()->length;`, the header's `struct __NSConstantString_tag *ns_named(void);` | the incomplete error naming `''` | `error: 'struct __NSConstantString_tag' is incomplete here: this module's C file declares it but does not define it; no header of the program defines it (spec 2.4)` | diagnostics |
| 5 | `[[export("ns_length")]] long length_of(ns_tag_t *p)`, the header's `long ns_length(ns_tag_t *p);` | error: the C name 'ns_length' … clashes …: libclang reports "conflicting types for 'ns_length'" | no diagnostic; the generated C compiles under the strict flags | run |
| 6 | `Box<ns_tag_t> box = { ns };` | the C compiler's "field has incomplete type" | the instance's field is `__NSConstantString v;`; the program prints `3 3 3 3` | run |
| 7 | hover, or the `cove check --index` type of `ns` | `struct __NSConstantString_tag` | `__NSConstantString` | manual |
| 8 | x86-64 `va_list ap; va_start(ap).x;` | as `tests/diagnostics/macro_calls` line 54 expects | unchanged; `va_list` is `struct __va_list_tag[1]` | diagnostics, `tests/run/named_varargs` |
| 9 | AArch64, a header's `extern va_list g; typedef typeof(g) va_t;` and `va_list`, read in either order | `va_t` is `struct __va_list`, written `struct __va_list` in C, when it is read first | both are `__builtin_va_list`; `args` of an `...args` function is `__builtin_va_list` | manual, `--cflag --target=aarch64-linux-gnu` |
| 10 | cases 1–6 under `--cflag --target=aarch64-linux-gnu` and `riscv64-linux-gnu` | — | the same output | manual |
| 11 | step 9's mutation: no `__NSConstantString_tag` row | — | the first warning on case 1's line says `Cove cannot tell …: 'struct __NSConstantString_tag' is a record clang declares itself, which Cove cannot write in C (spec 2.4)`; no diagnostic names `''` or incompleteness on cases 1–3; the second run, from the header cache, prints the same; no ASan report | manual |
| 12 | x86-64 Cove code `struct __va_list_tag *p = nullptr; (void)p.gp_offset;` | accepted, as clang's record | an error that the struct is incomplete, as C reports: Cove code that writes the tag gets a new, incomplete tag (spec 2.4) | manual |

---

## Verification

Run every build and test under the project's guarded-run rules (one heavy job at a time, `flock` on the coordinator's lock).

- `make` builds `build/debug_checked/cove`; `make lint` passes.
- `tests/diagnostics/macro_calls`, `macro_arguments` and `named_varargs` pass as `check_diagnostic` in `tests/run.sh` runs them: `cove emit main.cove` prints exactly `expected.txt`'s lines.
- `tests/run/clang_records`, `macro_calls`, `c_macros` and `named_varargs` print their `expected.txt` with the `STRICT_C` flags of [tests/run.sh:124](tests/run.sh#L124).
- Cross-target: `tests/diagnostics/macro_calls` prints its `expected.txt` under `--cflag --target=aarch64-linux-gnu` and `--cflag --target=riscv64-linux-gnu`. `tests/run/clang_records` built with `--target=<triple>` in `cflags` and `ldflags` prints `3 3 3 3` under QEMU (`QEMU_LD_PREFIX=/usr/<triple>`). Case 9 holds in a scratch project with `cove check --index`.
- `tests/project/test_vscode.sh` passes in a fresh copy of `tests/project/fixture/`, as `check_project` runs it.
- Step 9's mutation gives case 11.
- `grep -rn "va_list_tag" src` finds only the table row and the `c_spelling` comment.
- `make test` passes.
- Size, against the commit the branch starts from: `git diff <start> -- src | grep '^+' | grep -v '^+++' | grep -cvE '^\+\s*(//|/\*|\*|$)'` is at most 32, and `git diff <start> -- src | grep '^+' | grep -vc '^+++'` at most 55. With the new test files staged (`git add -N tests/run/clang_records`), `git diff <start> -- tests | grep '^+' | grep -vc '^+++'` is at most 55.

---

## Documentation Impact

Every prose edit follows [WRITING.md](WRITING.md).

- [docs/spec/2-modules.md](docs/spec/2-modules.md), section 2.4, after the bullet on C tags (line 115): a new bullet. A struct that clang declares itself, which no header defines and C source reaches only through a typedef clang also declares, is a C type like any other. Name the three: `__NSConstantString`'s `struct __NSConstantString_tag` on every target, `va_list`'s `struct __va_list_tag` on x86-64 and `struct __va_list` on AArch64. Messages name it as C source does: by that typedef where it names the struct (`__NSConstantString`, AArch64's `__builtin_va_list`), else by its own name. The generated C writes it through the typedef, so `typedef typeof(*(__NSConstantString *)0) ns_tag_t;` in a header gives a complete `ns_tag_t`. Its own tag name, written in a header or in Cove code, is another, incomplete type, as in C. One Cove cannot write so has a type Cove cannot tell. Fragments only.
- The same section, **Types Cove cannot tell** (line 124): add "when it is a value of a struct clang declares itself that Cove cannot write in C (above)" to the list of causes.
- [ARCHITECTURE.md](ARCHITECTURE.md), item 6 (line 10): the sentence on `tag_of` and clang's records (`grep -n "a record clang declares itself" ARCHITECTURE.md`) becomes: a record clang declares itself, with a name of its own and no file, is made by `register_tag` from `CLANG_RECORDS` as an `anonymous_c_tag`, never shared and never among `_definitions`; it is named by clang's typedef where that typedef names it, else by its own name with `TagInfo::c_spelling` the array element's `typeof`; one the table lacks gets `TagInfo::type`, a type Cove cannot tell, which `tag_type` returns. The sentence "a `type` line ends with an unknown type's C spelling (`SemType::spelling`)" gains: or the reason of one Cove cannot tell, marked `2` in its scalar word.
- [.agents/ssot/macro-calls.md](.agents/ssot/macro-calls.md): in Decisions, the bullet on x86-64's `struct __va_list_tag` keeps its history and adds that the user's decision of 2026-12-16 gave the exact handling a plan of its own, `plans/clang-own-records.md`. Under Plan choices, add a bullet: `CLANG_RECORDS` names and writes every record clang 20 declares itself in C, whichever path reaches it (table rows, naming rule, never shared); `convert`'s implicit-typedef branch is deleted; a record the table lacks has a type Cove cannot tell, kept in the header cache. Under Known gaps, delete the last line, on records clang declares under a name of its own.

---

## Potential Challenges

- **Code that expects `tag_type(tag)` to be a tag.** Only `TypeTable::tag_type` reads `TagInfo::type` today. A caller that dereferences `tag_type(tag)->tag` would crash on the fallback type. Step 9's mutation runs under ASan and finds such a caller.
- **AArch64's `args` type.** `Checker::va_param_type` asks `typedef __builtin_va_list __cove_type__;`. Without `convert`'s branch, the answer reaches `tag_of` as an own-named record, and the `__va_list` row names it `__builtin_va_list`. Case 9 checks it.
- **Old header caches.** A cached `tag` line from before this change holds AArch64's record as `own_name 0` named `__builtin_va_list`. `register_tag` reads it as an unnamed tag of that name, which is the same result. No cached `type` line holds a `2`.
- **`ns_count` in a header.** The macro replaces every `ns_count` in the test's C files. No other name in the two tests is `ns_count`.

---

## Critical Files

- [src/sema/c_headers.cpp:97](src/sema/c_headers.cpp#L97) (`BUILTIN_KINDS`, the precedent for a table of clang's facts), [393](src/sema/c_headers.cpp#L393) (`MetTag`), [2059](src/sema/c_headers.cpp#L2059) (`convert`), [2192](src/sema/c_headers.cpp#L2192) (`tag_of`), [2281](src/sema/c_headers.cpp#L2281) (`register_tag`), [3263](src/sema/c_headers.cpp#L3263) (`read_type`), [3313](src/sema/c_headers.cpp#L3313) (`write_type`).
- [src/sema/types.cpp:606](src/sema/types.cpp#L606) (`TypeTable::tag_type`), [751](src/sema/types.cpp#L751) (`anonymous_c_tag`), [1213](src/sema/types.cpp#L1213) (`spelled`); [src/sema/types.h:83](src/sema/types.h#L83) (`TagInfo`).
- [src/sema/check_expr.cpp:2047](src/sema/check_expr.cpp#L2047): the incomplete error's text.
- [plans/implemented/typed-macro-calls.md](plans/implemented/typed-macro-calls.md), Implementation Notes: the name check and the removed `c_nameless` attempt.
- [.agents/ssot/macro-calls.md](.agents/ssot/macro-calls.md) and [.agents/ssot/named-variadic-parameters.md](.agents/ssot/named-variadic-parameters.md).

---

## Non-Goals

- **Finding clang's typedefs through libclang.** libclang has no call that lists them.[^why-table]
- **Records of other languages or extensions,** as Objective-C's `objc_super`, the blocks runtime's `__block_descriptor` and Microsoft's `_GUID`. No C type reaches them; if one ever did, it would get the fallback's type Cove cannot tell.
- **A header that defines a struct named like clang's record.** That reserved name (C23 7.1.3) keeps today's handling, apart from clang's record no longer counting among its definitions.

---

## Notes

[^why-table]: libclang does not visit implicit declarations: a probe that walks a translation unit's top-level cursors with `typedef typeof(*(__NSConstantString *)0) ns_tag_t;` finds `ns_tag_t` but not `__NSConstantString` or `__builtin_va_list`. libclang also has no type kind for `typeof`, which it reports as `CXType_Unexposed`, so `convert` cannot follow `ns_tag_t` to the typedef inside it. The typedef's name has to come from somewhere, and the pinned clang (`.agents/ssot/c-compiler.md`) fixes it. clang's `ASTContext` builds its own records with `buildImplicitRecord`: `__NSConstantString_tag`, the `va_list` records (`__va_list` for AArch64 and ARM, `__va_list_tag` for x86-64, PowerPC, SystemZ and Hexagon), `objc_super`, `__block_descriptor`, `__block_descriptor_withcopydispose` and, with `-fms-extensions`, `_GUID`. That list was checked in clang 13's source, the one at hand. libclang 20 probes on x86-64, AArch64 and RISC-V 64 find only the three rows reachable from C; `struct _GUID` written in C under `-fms-extensions` declares a tag with a file. Each row's spelling compiles under `-std=c23 -pedantic-errors -Wall -Wextra` on its targets, and `_Generic` confirms that `ns_tag_t` is `__NSConstantString` with `long length` and `int flags` on all three.

[^aarch64-name]: AArch64's record is already named `__builtin_va_list` today, and the user decision of 2026-12-16 in `.agents/ssot/named-variadic-parameters.md` gives `args` that type on AArch64. Naming `__NSConstantString_tag` by its typedef applies the same rule. x86-64's record cannot be named by its typedef, which names `struct __va_list_tag[1]`, so it keeps its own name, as the earlier plan decided.

[^not-shared]: Today `struct __NSConstantString_tag` and x86-64's `struct __va_list_tag` are made by `c_tag`, shared by kind and name, so Cove code that writes the tag gets clang's complete record, which C would not. The record's place also goes into `_definitions[usr]`. A header's own declaration of the tag has the same USR, so its incomplete error lists a definition with no file, `'' defines it`.

[^order]: Today the first path to reach AArch64's record decides its name. Through `__builtin_va_list` it is named `__builtin_va_list`. Through `typeof`, as `typedef typeof(g) va_t;` for `extern va_list g;`, it is `struct __va_list`, written `struct __va_list` in C, a new incomplete tag. With the table, the name and the spelling depend on the record alone. Deleting the branch removes about 12 lines. The branch did name any record that an implicit typedef reaches, but clang 20 has no such record outside the table.

[^untold-type]: `grep -rn "tag->type\b\|tag\.type\b" src` finds only `TypeTable::tag_type`. The C type reader makes every C tag's type through `tag_type`: `convert_unqualified` for a parse, `read_type` for the header cache and the answers cache. A cached tag goes through `register_tag` again, so it gets the same type.

[^per-site]: The earlier attempt (`plans/implemented/typed-macro-calls.md`, the user decision on the name check) added `TagInfo::c_nameless` and a cannot-tell answer in `question_argument`, `expansion_local_type` and `standing_declaration`: 19 code lines, and the generated C and `macro_member` were still wrong. About fifteen places write types in C (`c_declaration`, `c_type_spelling`, `Instances::spelled_type` and their callers). A rule at each would be one rule per place; writing the records correctly in `spelled()` and making the rest a type Cove cannot tell covers them all.

[^cache]: `write_type` writes the converted type. A typedef whose type is the fallback holds the unknown type itself, not the tag, so without the marker the cache would read it back as the silent unknown, which says that an error was reported, and Cove would stay silent. No unknown type with a reason is written to the cache today: header types are tags, built-in types or unknown types with a spelling.

---

## Implementation Notes

- **Drift from anonymous-struct-stand-ins.** The branch starts on `feature/anonymous-struct-stand-ins` (a2e15870), which added `TagInfo::c_spelling` for Cove tags without a name (`main__Pair`). Step 1's comment ("empty for any other tag") would have dropped that use, so the comment keeps `main__Pair` and adds the record clang declares itself as an array's element. User decision 2026-12-17: the comment keeps both uses, as the field now serves both. The plan's line numbers had shifted; nothing else in the plan's assumptions changed: `register_tag`, `convert`, `tag_of`, `read_type` and `write_type` were as the plan describes.
- **Known gap moved.** In `.agents/ssot/macro-calls.md` the gap this plan closes was no longer the last line of Known gaps (anonymous-struct-stand-ins added lines after it); the gap itself was deleted, as step 8 asks.
- **Size.** 36 added code lines under `src/` by the formula, against a budget of 32; 54 with comments and blank lines, against 55; 42 lines deleted, against about 18. The formula counts changed lines as added: `tag_of`'s two signatures, the two `if` lines that now test `named`, and the two `TagInfo` comment lines that start with a declaration; the `c_spelling` assignment wraps at 120 columns. Tests: 64 added lines, against 55, after audit round 1's fix below added the AArch64 test and a line that names `__NSConstantString`. User decision 2026-12-17: the overruns are accepted.
- **Case 12.** Cove code's `struct __va_list_tag *p = nullptr; (void)p.gp_offset;` now gets a new, incomplete tag, as C does, but the error comes from the C compiler at `cove build` (`incomplete definition of type 'struct __va_list_tag'`), not from `cove emit`: a tag whose name starts with `__` stays unbound (spec 2.4), and a tag no header declares keeps C's meaning (`.agents/ssot/c-headers.md`), as for `struct node`. The plan expects "an error that the struct is incomplete, as C reports". User decision 2026-12-17: Cove reports a member access through an incomplete tag no header declares, for every such tag, not this one alone, in a plan of its own, incomplete-tag-access, not in this branch; recorded as a known gap in `.agents/ssot/c-headers.md`.
- **Spec wording.** Spec 2.4 said that `ns_tag_t` is complete "with the members `length` and `flags`", which reads as the whole list. User decision 2026-12-17: it names all four, `isa`, `flags`, `str` and `length`, as clang 20's `__builtin_dump_struct` prints `struct __NSConstantString_tag` on x86-64.
- **Clang's own type names in Cove code.** `__NSConstantString *p = nullptr;`, or the same with `__builtin_va_list`, is read as an expression, since the parser does not know clang's own typedefs as type names, and gives the misleading error `'p' is not declared`. User decision 2026-12-17: such names become type names to the parser, in a plan of its own, clang-builtin-type-names, not in this branch; recorded as a known gap in `.agents/ssot/parsing.md`.
- **Manual checks** (x86-64 host, debug_checked build): case 7, `cove check --index` gives `ns` the type `__NSConstantString`, and `length_of`'s type `long (__NSConstantString *)`. Case 9, under `--cflag --target=aarch64-linux-gnu`, `va_t` from `typedef typeof(g) va_t;` and from `typedef typeof(*(va_list *)0) va_t;` and `args` of an `...args` function are all `__builtin_va_list`. Case 10, `tests/diagnostics/macro_calls` prints its `expected.txt` under `--target=aarch64-linux-gnu` and `riscv64-linux-gnu`, and `tests/run/clang_records`, built with `--target=<triple>` in `cflags` and `ldflags` and the strict flags, prints `3 3 3 3` under QEMU for both. Case 11, step 9's mutation: both runs, the second from the header cache, whose `type` line holds `2` and the reason, print the warning `Cove cannot tell the type of this operand, so '.length' is printed as written: 'struct __NSConstantString_tag' is a record clang declares itself, which Cove cannot write in C (spec 2.4)` at case 1's line, the same reason on cases 2 and 3, case 4's error, and no ASan report; the row was restored.
- **Audit round 1 fix: the naming rule and the AArch64 path pinned by tests.** The plan left cases 7 and 9 manual, so no test named `__NSConstantString`, and deleting `convert`'s branch, which changes AArch64's typeof path, ran only by hand. Invariant: a record clang declares itself is named by its `CLANG_RECORDS` row, whichever path reaches it first; `register_tag` is the one place that names it, and every message, the index and `spelled()` read that name or `c_spelling`. `tests/diagnostics/macro_calls` gains `(void)ns.nothing;`, expecting `'__NSConstantString' has no member named 'nothing'`, and `tests/diagnostics/clang_records_aarch64`, run with `--cflag --target=aarch64-linux-gnu` as `tests/diagnostics/conditionals_unavailable` passes a target, reads `typedef typeof(*(__builtin_va_list *)0) va_t;` and expects `'__builtin_va_list' has no member named 'nothing'`; the base gives `'struct __va_list'` there, checked by building it. Its header does not include `<stdarg.h>`, whose `va_list` typedef would reach the record through `__builtin_va_list` first, the path the base already named right.
