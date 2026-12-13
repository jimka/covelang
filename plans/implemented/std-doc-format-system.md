---
depends-on: [std-api-reference, module-and-trait-docs, std-doc-format-containers, std-doc-format-tables]
---

# Doc Comments of std's Remaining Modules, and the Layout Check in make test — Implementation Plan

## Overview

The last of four plans that write the doc comments of `lib/std` in the layouts the user decided on 2026-12-12, as `docs/conventions.md` states them: a function's description, `Parameters:`, `Returns:` and notes; a module doc comment with a description, `Example:` and `See:`; a trait's doc comment with its promise and an `Example:` impl; a function of a trait impl documented only where it differs from its trait's; a type's description, its members listed by the readers from their own comments; every `Example:` a whole file that `make test` compiles. Plan [module-and-trait-docs](module-and-trait-docs.md) made the tools show module doc comments, a trait function's doc for an impl function and a type's member list, and plan [std-doc-format-text](std-doc-format-text.md) added `tools/docs/gen_api.py --doc-format`, which checks the layouts against the index, and `--doc-dump`, which feeds `tools/docs/prose_check.py --before`.

This plan does three things:

1. **Writes** the doc comments of `std::io`, `std::fs`, `std::posix`, `std::mem`, `std::error`, `std::ops`, `std::test`, `std::bench`, `std::libc` and `std::types`, each file in one pass. It also lays out the three function-pointer fields of `mem::AllocatorFunctions`.

    | Item | Count |
    | --- | --- |
    | Function doc comments in the layout | 114: 83 public, 31 internal; the seven trait functions among them |
    | Functions of trait impls, kept and cut to what differs | 5: `Show` for `bool`, `float`, `double`, `long double` and `void *` |
    | Functions of trait impls whose doc comment is removed | 12: `Show` for the eleven character and integer types from `char` to `unsigned long long`, and `const void *` |
    | Module doc comments | 30, all in full: 12 of them `std::libc`'s topics and 5 `std::posix`'s headers, which declare no function |
    | Type doc comments | 12: 9 structs and 3 enums, with their 32 fields' and 32 enumerators' comments |
    | Traits | 7: `Eq`, `Ord`, `Add`, `Sub`, `Mul` and `Div` of `std::ops`, and `std::test`'s `Show`, each given an `Example:` |

2. **Makes the check part of `make test`:** with every module written, `gen_api.py` runs the layout check over every function, impl function, type, trait and module of `lib/` whenever it writes or checks the pages.
3. **Lays out the function doc comments of the documents' examples,** 27 of them.

**Budget.**

| Part | Budget |
| --- | --- |
| `lib/std` comments | at most 2,150 added or changed comment lines (an estimated 1,000 added and 290 rewritten for functions, 12 removed, 450 for module doc comments, 110 for trait doc comments, 35 for type doc comments, 120 header lines moved); no code line |
| `tools/docs/gen_api.py` | at most 10 added lines |
| `tests/run.sh` | its header comment's line for the `api-docs` check, one clause |
| Documents | at most 200 changed lines in the examples; one sentence in `docs/conventions.md` |
| `CLAUDE.md`, `.agents/ssot/` | one clause; one plan-choice paragraph in `code-conventions.md`, one sentence in `std-doc-comments.md` |

---

## Architecture Decisions

### The text plan's rules and tools, applied to the remaining modules

Each comment is rewritten by the table "How a comment is rewritten" of plan std-doc-format-text: every fact of the old comment stays, in the part where its reader looks for it.

### Traits state the contract once; an impl says only what differs

Each trait's doc comment says what implementing it promises and who calls it, then an `Example:` impl for a small struct a user might write: `Eq` and `Ord` for a two-field key, `Add`, `Sub`, `Mul` and `Div` for a fixed-point amount, `Show` for a struct that `test::equal` compares. Each of their functions gets the layout, its description stating what every impl must keep: `Ord::compare` returns a negative number, 0 or a positive number as this value orders before, with or after `other`, and `<`, `<=`, `>` and `>=` compare that result with 0.

Of the 17 functions of `Show`'s impls, 12 only say the trait's words for one more type: their doc comments are removed, and hover shows `Show::show_value`'s doc for them. What they say beyond the trait moves into the trait's doc comment, as a note: "Integers, character types included, show as decimal numbers, as `printf`'s `%d` family prints them; pointers with `%p`." The five that add something keep a doc comment cut to that:

| Impl function | Keeps |
| --- | --- |
| `Show for bool` | shows `true` or `false` |
| `Show for float` | 9 significant digits, which read back exactly (`FLT_DECIMAL_DIG`) |
| `Show for double` | 17 significant digits, which read back exactly (`DBL_DECIMAL_DIG`) |
| `Show for long double` | 21 significant digits, which read back exactly as x87's (`LDBL_DECIMAL_DIG`) |
| `Show for void *` | object pointers convert to `void *` and `const void *`, the only pointer types with an impl, since a `char *` would look like a comparison of text |

### Type doc comments

Each type's doc comment is cut to its description, by plan std-doc-format-text's "A type's doc comment": what a value represents, its zero value, ownership and lifetime, and the rules between its fields, then optional `Example:` and `See:`; a member it lists in prose keeps that fact in the member's own comment, since hover lists the members. `io::Mode`'s comment names the `fopen` mode of each enumerator in the enumerator's own comment already, where it stays.

### Each module's doc comment

| Files | Module doc comment |
| --- | --- |
| `io.cove`, `fs.cove`, `mem.cove`, `mem/arena.cove`, `error.cove`, `test.cove`, `bench.cove` | full; the example uses the module's main type or function as its guide page's first example does |
| `ops.cove` | full; the example uses `==` and `<` on a struct whose impls the traits' examples show |
| `libc.cove` and its 12 topic modules (`libc/assert.cove` to `libc/varargs.cove`) | full; the description names the headers it imports, and the example imports a name or two and calls them |
| `posix/io.cove`, `posix/mman.cove`, `posix/signal.cove`, `posix/stat.cove`, `posix/unistd.cove` | full, as the `std::libc` topics |
| `types.cove`, `types/floating.cove`, `types/integer.cove`, `types/vector.cove` | full; the example declares a variable of a type it names |

A header module's example is short, an import line and a call, since its names are C's and the C library's manuals describe them.

### Function-pointer fields follow the layout, by reading

`AllocatorFunctions`' fields `allocate`, `resize` and `free` ([lib/std/mem.cove:24](lib/std/mem.cove#L24) to 30) get `/** … */` comments in the layout, by the parameter names their types write (`context`, `size`, `align` …). The index gives no parameter names for a field's type, so `--doc-format` does not check them. `test.cove`'s field `body` takes nothing and returns nothing; its end-of-line comment stays.

### Four public comments lose an internal name

| Declaration | Names today | In words |
| --- | --- | --- |
| `FileWriter::write` | `_flush_and_write` | an out-of-line path that drains the buffer first |
| `Arena` | `_top` | the arena's next free byte |
| `Arena::alloc`, `alloc_aligned`, `make_n`, and the arena `Builder`'s `push` | `_overrun` | aborts with a message naming the request and the room left |

### The layout check joins the generator's other checks

`gen_api.py` already stops, naming the comment, when a listed doc comment holds `<`, `>` or `*` outside backticks. This plan makes it also run the layout check of `--doc-format`, over every function of `lib/`, before it writes or compares any page. A fault stops `make api-docs` and fails `make test`'s `api-docs` check, with the same lines `--doc-format` prints. `--doc-format` and `--doc-dump` stay, for checking or dumping a few modules while writing.

On x86-64 the check reads the `x86_64` target files, and on AArch64 the `aarch64` ones; CI's `make test` runs on both, so every target file of std is checked on one of them.

### The documents' function doc comments

Each `/** … */` comment above a function in a `cove` block of `README.md`, `docs/*.md` and `docs/*/*.md` gets the layout. The script found 27 on main (7951a0e6):

| Page | Comments |
| --- | --- |
| `docs/tour.md` | 4 |
| `docs/std/`: `error.md`, `heap.md`, `io.md`, `map.md`, `mem.md`, `pool.md`, `sort.md`, `test.md` | 2 each |
| `docs/std/`: `bench.md`, `deque.md`, `fs.md`, `hash.md`, `list.md`, `slice.md`; `docs/build/queries.md` | 1 each |

A `//` comment above a function in an example explains the example to the page's reader, and stays as it is. `docs/editors/refactoring.md`'s blocks show a tool's output and are left alone. A whole-file block must still compile, which a comment cannot change.

---

## Ordered Implementation Steps

1. **Re-read after the plans this one depends on have merged.**
    - The doc comments and header comments of the group's 30 files: the starting text, as `feature/std-api-reference` and std-code-conventions left it.
    - `docs/conventions.md`, "Doc comments", and plan std-doc-format-text's "How a comment is rewritten" and "A module doc comment from each file's header" (in `plans/implemented/`).
    - The `cove` blocks of `docs/std/`, which `feature/std-api-reference` edited: find the function doc comments again.

    Check: `python3 tools/docs/gen_api.py --doc-format build/release/cove std::string std::list std::map` prints nothing.
2. **The old text.** `python3 tools/docs/gen_api.py --doc-dump build/release/cove std::io std::fs std::posix std::mem std::error std::ops std::test std::bench std::libc std::types > <scratch>/old.md`, and each file's header, as plan std-doc-format-text's step 5 does.
3. **Rewrite,** one commit per row:

    | Commit | Files | Functions | Module doc comments | Traits |
    | --- | --- | --- | --- | --- |
    | 1 | `io.cove`, `fs.cove`, `posix/*.cove` | 39 | 7 | |
    | 2 | `mem.cove` (with the three fields), `mem/arena.cove`, `error.cove` | 36 | 3 | |
    | 3 | `ops.cove`, `test.cove`, `bench.cove` | 56: 39 in the layout, 5 cut, 12 removed | 3 | 7 |
    | 4 | `libc.cove`, `libc/*.cove`, `types.cove`, `types/*.cove` | none | 17 | |

    Also put every piece of code in backticks in the group's other doc comments, and fix the comments of [Four public comments lose an internal name](#four-public-comments-lose-an-internal-name). After each commit: `--doc-format` for its modules prints nothing, and `api/examples` builds the new examples.
4. **Facts kept.** Dump the ten modules again into `<scratch>/new.md`; `python3 tools/docs/prose_check.py --before <scratch>/old.md <scratch>/new.md`; put back each item it lists or name it in `## Implementation Notes`; read the word diff comment by comment, and each header's. The 12 removed impl comments show as lost; check that each fact of them is in `Show`'s note.
5. **The whole of `lib/`.** `python3 tools/docs/gen_api.py --doc-format build/release/cove` prints nothing.
6. **Wire the check.** In `gen_api.py`, run the layout check over every function, impl function, type, trait and module of `lib/` before writing or comparing pages, and stop on a fault as the Markdown check does. In `tests/run.sh`'s header comment, add to the `api-docs` line that it also checks the layout of every doc comment the layout check covers in `lib/`. Check, undoing each after: change one std function's `Returns:` label line to `Result:`, and `make PROFILE=release api-docs` stops naming that function; remove `std::deque`'s module doc comment, and it stops naming `std::deque`; change a `Returns:` label of `List::pop` from `T` to `size_t`, and it stops naming `pop`.
7. **Documents.**
    - The 27 comments of [The documents' function doc comments](#the-documents-function-doc-comments).
    - `docs/conventions.md`, section "Libraries shipped with Cove": "In Cove's repository, `make test` checks the layout of every function, type, trait and module doc comment in `lib/`, from the compiler's index, and compiles every `Example:` block."
    - Check: `make docs` passes.
8. **Internal documents.**
    - `CLAUDE.md`: in the `make test` bullet, after `tools/style_check.py`'s clause, add "and `tools/docs/gen_api.py`, run as the `api-docs` check, must find every function, trait and module doc comment of `lib/` in the sectioned layout of `docs/conventions.md`".
    - `.agents/ssot/code-conventions.md`: a plan-choice paragraph for the four doc-format plans: the check in `gen_api.py`, reading parameters from the index and return labels from the signature's text, with a "cannot tell" fault when they disagree with the index's type; impl functions' sections optional and a subsequence; module, trait and type parts, every `Example:` built as one project by `api/examples`, and `See:` links looked up in `docs/`; the dump compared by `prose_check.py --before` and a word diff; function-pointer fields and examples checked by reading; the groups.
    - `.agents/ssot/std-doc-comments.md`: function, module, trait and type doc comments have their layouts, checked by `make test`, and every `Example:` compiles; a trait impl's function has one only where it differs; a type's members are listed by the readers, not by hand.
    - Check: `grep -c 'sectioned layout' CLAUDE.md` prints 1.
9. **Last.** `make PROFILE=release api-docs`; `make docs`; `make test` through the memory-guarded wrapper. Check: no `FAIL` line.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/io.cove`, `fs.cove`, `posix/*.cove`, `mem.cove`, `mem/arena.cove`, `error.cove`, `ops.cove`, `test.cove`, `bench.cove`, `libc.cove`, `libc/*.cove`, `types.cove`, `types/*.cove`: comments only |
| Modify | `tools/docs/gen_api.py`, `tests/run.sh` |
| Modify | the pages of [The documents' function doc comments](#the-documents-function-doc-comments), `docs/conventions.md` |
| Modify | `docs/api/` (regenerated) |
| Modify | `CLAUDE.md`, `.agents/ssot/code-conventions.md`, `.agents/ssot/std-doc-comments.md` |

---

## Expected Behaviour

- `make PROFILE=release api-docs` and `make test` pass on the merged tree.
- A function doc comment of `lib/` without a `Returns:` section, for a function that returns a value, makes `make test` print `FAIL api-docs` with the line `P:N: f: no Returns: section, for Error`.
- A function added to `lib/` with a prose doc comment, a module without a module doc comment, a trait without an `Example:`, or a struct whose doc comment lists its fields by hand, such as a future `ext` module's, fails the same way until it is written.
- An undocumented function of a trait impl passes, and hover shows its trait function's doc.
- Hover on `std::libc::string` in an import shows its module doc comment (manual).
- Hover on `io::printf(` shows the description, `Parameters:` with `format` and `...args`, and `Returns:` with `Error` (manual).

---

## Verification

- `python3 tools/docs/gen_api.py --doc-format build/release/cove` prints nothing: every function of `lib/` is laid out.
- The deliberate fault of step 6 stops the generator.
- `prose_check.py --before` of the two dumps lists nothing that `## Implementation Notes` does not account for.
- `make docs` and `make test` pass; `tests/std` runs as many tests as before.

---

## Potential Challenges

- **Variadic functions.** `io::printf`, `File::printf` and `test::checkf` take `...args`: the item is `` - `...args`: ``, after the format's item.
- **The traits' examples and std's rules for impls.** A trait impl goes in the trait's module or the type's, by the orphan rule (`.agents/ssot/impls-and-traits.md`); each example declares its own struct beside its impl, so it compiles in a user's module, and `api/examples` builds it.
- **Headers that differ by target.** A `std::libc` or `std::posix` module's example uses names every 64-bit Linux target has, so it holds on AArch64 and RISC-V 64.
- **The check and a later `ext`.** Any library under `lib/` is checked from this plan on; its first plan writes its function doc comments in the layout from the start.

---

## Critical Files

- `tools/docs/gen_api.py`: the check, and where the generator stops on a doc comment today.
- `plans/implemented/std-doc-format-text.md`: the rewrite rules, the check and the dump.
- `docs/conventions.md`: the layout and its cases.

---

## Non-Goals

- **Code changes.** None.
- **The `//` comments above functions in the documents' examples:** they explain the example, not the function's interface.

---

## Implementation Notes

- **Sizes.** `lib/std`: 1,789 lines added and 352 removed against 3abf7266, all in comments (a comment-stripped comparison of every rewritten file against 3abf7266 finds no code difference); budget 2,150. `gen_api.py`: 7 added, 3 removed; budget 10. `tests/run.sh`: the one clause and its comment, 5 added, 3 removed. Documents: 260 lines added and 36 removed in the examples of `docs/tour.md`, `docs/build/queries.md` and sixteen `docs/std/` pages, over the 200 budgeted: 27 laid-out comments of seven to nine lines each, and `queries.md`'s outputs, whose line numbers moved. `docs/conventions.md`: 11 added, 12 removed, where its paragraph on the libraries shipped with Cove said the check ran by hand and that the other std modules kept their form. CLAUDE.md, ARCHITECTURE.md and the ssot: 12 added, 6 removed.
- **Deviation: `tests/project/test_api_docs.sh`.** Its fixture's doc comments did not follow the layouts, so the new gate stopped the generator in every case of the test. The fixture (`geo.cove`, `shape.cove`, `top.cove`) now follows them: module doc comments with a `See:` line, sections on each function, an `Example:` on its trait; the assertions that found lines by fixed numbers or by ambiguous greps compute them, and the case of a file whose first comment belongs to a declaration became a module without a module doc comment. Two new cases check the gate: `top.cove` without its `Returns:` section, and `geo.cove` without its module doc comment under `--check`, each stopping with the line `--doc-format` prints. The test fails with the wiring removed. 126 lines added, 24 removed.
- **Not-read lines.** `gen_api.py` now names on stderr, in every mode, the target files of another architecture that it does not read; before, only the modes that read `lib/` did, and writing and `--check` now read it.
- **Facts.** `prose_check.py --before` of the two dumps lists: `buffer` and `w` once fewer, now item labels; the integer type names and `%d`, `%u`, `%ld`, `%lu`, `%lld`, `%llu`, from the removed `Show` impl comments, which `Show`'s note now covers ("Integers, character types included, show as decimal numbers, as `printf`'s `%d` family prints them; pointers with `%p`."); `float` and `long double`, cut from the kept impls' comments, whose signatures name them; `%p` and `const`, now in `Show`'s note. The word diff of module and type comments was read; no fact is lost.
- **Headers.** The maintainers' notes of the old file headers stay as `//` notes after each module doc comment; the reader's part moved into the module doc comment.
- **Examples.** `api/examples` now builds 66 examples. The `std::posix::io` example imports it `as posix_io`, since `std::io` binds `io`; the variadic `std::libc::varargs` example sums `int` arguments with `va_arg`, as a `vfprintf` wrapper fails `-Wformat-nonliteral`. Integer types in examples come from `std::types`.
- **Internal names.** `FileWriter::write`, `Arena::alloc` and the others the plan named already left internal names out of their public comments; only `Arena`'s comment named `_top`, now "its top, the next free byte". `io.cove` names `_flush_and_write` only in `//` notes.
- **Constants.** The `//` comments of `std::bench`'s and `std::test`'s `static constexpr` constants became `/** */` doc comments, so they follow the rule for every declaration.
- **CLAUDE.md.** Its line on the conventions page now says the doc comments have fixed layouts that `lib/` follows and `make test` checks; the `make test` bullet names the layout check of the `api-docs` check in place of `--doc-format` run by hand.
- **`std::ops`'s module example.** The plan asked for `==` and `<` on a struct whose impls the traits' examples show; the example instead writes two generic functions bounded by `Eq` and `Ord`, since each trait's own example already shows an impl and the module's shows what a bound gives, within its 12 lines.
- **Hover.** The manual hover checks were done through `cove check --index`'s `doc` lines and `cove query show`, which VS Code reads, not in VS Code itself.
- **Audit round 1** found no BLOCKING finding; its advisories that were wrong statements this branch had written were corrected, each restoring the rule that a comment says only what the code does, with no reader of the text but hover, completion and the API reference, which were regenerated: `FileWriter::make`'s `buffer` item says the buffer may be null only when `size` is 0, as the assert `buffer != nullptr || size == 0` holds; `docs/std/io.md`'s `count_lines` returns its count also when the close fails, 0 only when the open or a read fails, as its body does; `std::libc` says each topic imports its own headers, and `std::libc::stdint` that `std::types` passes on the exact-width, pointer-sized and widest integer types and their limits, not the `least` and `fast` types or the formats, as `std::types::integer`'s export lists hold; the ssot's lead-in on the planned tooling is in the past tense.
