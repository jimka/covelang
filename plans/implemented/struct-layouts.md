# A C struct that two modules read otherwise — Implementation Plan

## Overview

Each module has a C file of its own, so two modules can read one definition of a C struct with other members: by an `#if` in it, by a macro or typedef that its members use, or by a `#pragma pack` before it. A value that passes between the two is then read wrong without a word (`gap:struct-of-two-layouts`). This plan makes Cove warn, once per struct and module, and closes the gap.

User decision, 2026-12-26: the warning goes in, at about 160 added lines in `src/`. Everything below is a plan choice, open to change. The budget is 170 added lines, and a net growth below 140.

---

## Architecture Decisions

### The layout is recorded with the tag

`UnitReader::tag_of` writes how its parse lays out each definition as a text: the members with their types, bit offsets and widths, or an enum's enumerators, then the size and alignment. The header cache keeps the text on the `tag` line. `TagInfo::c_layout` is the text of the first C file that reads the definition, and `TagInfo::c_other_layouts` holds those of the C files that read it otherwise. The tag stays one: with the layout in its key, a struct that only a pointer passes between modules would be two types, an error on code that works.

### The warning is about two modules, not about a value

The fault is a fact about two C files, so the warning does not follow values or pointers. A module gets it for a tag that its types mention and that what it uses of a module its imports reach mentions too, when the two C files lay the tag out otherwise. A module that only passes a pointer on gets it too: the fact holds there, and reading the same headers ends it. The bodies of inline and generic functions count as the module's that uses them, as its C compiles them.

The place is the first mention of the tag in the module, which every such module has; an `import c` line it may lack.

### One mechanism

Two different definitions under one name are the same fault, so the check replaces `Checker::warn_other_tag`, which warned at each use. Two definitions laid out alike no longer warn. Nor does a pointer to another type, a qualifier, or, in one definition, another name for a member at the same place or an enumerator that one C file alone reads: headers vary so by feature macros, and the values stay the same.

---

## Files to Modify

| File | Change |
|---|---|
| `src/sema/c_declarations.cpp`, `c_reader.h`, `c_cache.cpp`, `c_meaning.cpp`, `types.h`, `src/program.h` | the layout text, kept in the cache and compared per C file |
| `src/sema/check_c_names.cpp`, `check_expr.cpp`, `check_internal.h`, `check.cpp` | `check_other_tags` in place of `warn_other_tag` |
| `tests/diagnostics/c_struct_read_otherwise/`, `c_tag_of_another_module/`, `tests/project/test_c_header_cache.sh` | tests |
| `tests/gaps/c-headers.txt`, `.agents/ssot/`, `docs/spec/2-modules.md`, `architecture/` | the closed gap and the rule |

---

## Verification

The new test fails before the change. Targeted: `gaps*`, `style*`, `site*`, `docs*`, `run/*`, `errors/*`, `diagnostics/*`, `project/*`, `std*`, `api*`, `make lint`. Diagnostics, index and generated C of all test programs, std, simdutf, the project fixtures and the benchmarks are compared with the start point's compiler. Cold and warm instructions of `check --tests` on `tests/std` stay within 0.5 %.

## Non-Goals

- What C itself reads in a value: a header's `static inline` function, or `sizeof` of a type that the module names only there (`gap:inline-function-of-two-readings`).

## Implementation Notes

- The change is larger than its budget of 170 added lines in `src/` and a net growth below 140: 224 added, 30 removed. Two audit rounds found false warnings on valid headers (glibc's `fd_set`, zlib's `z_stream` under `ZLIB_CONST`) and silent wrong reads (anonymous members, inline methods reached through a bound, Cove structs around a C pointer), and their fixes stay in the change. The user accepted this size on 2026-12-26.
- `layout_difference` compares the texts part by part, by name first and else by place, in place of comparing whole texts, so that renamed members and extra enumerators of one definition are alike, and names the first part that differs.
- The other module's side is what the module uses of it, collected module by module, so a module that only uses the struct inside gives no warning.
- Every pointer reads alike, as the pointer itself passes unchanged, whatever it points to.
- Three gaps are recorded: a type named only in a `sizeof`, a struct without a name behind a pointer or array typedef, and a struct passed as a `void *`.
- Where a value of a struct that two headers define alike meets the other header's, the conversion error `cannot convert 'struct pt' to 'struct pt'` no longer has a warning beside it that names both headers.
