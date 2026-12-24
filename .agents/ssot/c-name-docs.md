# Doc comments for C names

A module documents the C names its own `import c` headers bring with a doc statement, a doc comment above `[[doc(…)]];` ([spec 2.8](../../docs/spec/2-modules.md#28-documenting-c-names)); hover, completion, `cove query show` and the API reference show its comment in place of the header's.

## Decisions

Text for C names (user decisions, 2026-12-15): the text lives in the module that imports the header, by a statement of its own, not in import or export lines; Cove's text replaces the header's comment in hover; it follows the layouts of `docs/conventions.md`; re-exports carry it. `Cost:` renders on its own line, as plan doc-cost-section defines it.

The statement (user decisions, 2026-12-15, `plans/implemented/c-name-doc-statement.md`):

1. The form is C23's attribute declaration, `[[doc(…)]];`, a doc comment above it: `[[doc(sin, sinf, sinl)]];`, `[[doc(struct tm)]];`, `[[doc(struct stat.st_size)]];`.
2. Names a target lacks are allowed only under the explicit marker `optional`, written `[[doc(FP_FAST_FMA), optional]];`; an unmarked statement is strict, so a typo there is an error.
3. A second documentation of one C name in a program is an error, with a note at the first.
4. Two different declarations of one macro, typedef or tag name in one program share the text (a known gap, below).
5. C23 clause numbers in examples are checked against N3220.
6. Documented C functions and function-like macros get a `Cost:` section.
7. `cove query show` picks the doc text by the name the subject spells, as hover does, and gives exactly hover's text for a name, headed by the key in C's name spaces of every name that text documents at the declaration's place, as `struct pair.b` for `pair_t.b` (2026-12-15, after the implementation showed every text at the place).
8. What one place declares is told apart by C's name spaces (C23 6.2.3): a member by its struct or union, a tag by its keyword, any other name as it is, so one macro call's member, tag and function of one name each keep their own text, and two structs' members of one name that one macro call declares are no second documentation (2026-12-15, closing the gap the implementation's audit found).
9. std's `Returns:` labels of C functions and function-like macros are machine-checked (2026-12-15): `test_vscode.sh` compares each label with the type the index gives the function's address, or a call of the macro with its family's sample arguments from a table of one line per family, and requires a statement without labels to name things with no value; a `void` label stands only beside other types. A family's labels are one per name, in order, as `docs/conventions.md` lists them, and the check fails a single label for several names (user decision, 2026-12-16). Every call has a type since 2026-12-16; `FD_ZERO` is checked as a statement, by Cove's error and its `void` (`plans/implemented/typed-macro-calls.md`).

Examples (user decisions, 2026-12-24, `plans/implemented/doc-example-section.md`): the C functions and function-like macros of `std::libc` and `std::posix` have an `Example:` too, but for `NO_EXAMPLE`'s two names, one for a family being enough ([Code conventions](code-conventions.md)). C types, constants and `errno` codes need none for now; something may be wanted later.

## Plan choices

Plan choices, not the user's and open to change (`plans/implemented/c-name-doc-statement.md`): the statement is no `DeclGroup`, kept in `Ast::c_docs`; an entry may name what the module's own headers make visible (`Module::c_own`), as an export list's bare entry; members by their tag or a typedef of their struct or union, among `TagInfo::fields`; `optional` inside the same brackets, its one spelling; every statement needs a doc comment; the text is keyed in the program by the documented key, a member by its declaration's place and its struct's or union's name (`TagInfo::name`) and its own, so every name of its struct or union finds the one text, and written as a `cdoc` line at each place a C file's parse declares it, with its key in its name space (`struct tm.tm_year`, `struct tm`, `sin`), so a reader looks it up by place and key, a C member's use and member line carrying its struct's or union's name as their container; a `cdocentry` line per entry, with the shape `--doc-format` counts; hover keeps the header's declaration lines; the API page lists the statement as written, never the header's declaration; a function's items are counted, not named; every statement's comment ends with a `See:` reference.

`[[doc(x)]]` is a doc statement only when `;` follows its attribute specifiers, C23's grammar for an attribute declaration; before a declaration it is an attribute of that declaration, so `[[doc(x)]] int y;`, also with `int y;` on the next line, gets the misplaced error, which shows the statement's form with its `;` (implementation, 2026-12-15).

## Known gaps

- Two different declarations of one macro, typedef or tag name in one program share the text (user decision 4): the text is keyed by the name in its name space of C, so each place that declares that name gets it.
- Hover's declaration lines stay the header's, with glibc's `__dest` names and `__THROW`; the statement's names are on the API page instead.
- A text reaches only programs that load its documenting module: `import std::libc::io;` alone shows the header's text for `size_t`, documented in `std::libc::stddef`.
- A typo in an `optional` statement is unchecked where no header declares the name, or where its struct or union lacks the member.
- A member that a macro gives, as glibc's `st_mtime` under Cove's `-D_DEFAULT_SOURCE`, is not among the tag's fields, so a member entry never names it; its macro entry documents it. A use of such a member is the macro's use, as C's tools have it, targeting the macro's `#define` by the macro's bare name, so hover and `cove query` there show that entry (plan posix-hover-docs, 2026-12-15).
