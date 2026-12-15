---
depends-on: [doc-cost-section]
---

# Doc Comments for C Names — Implementation Plan

## Overview

A module documents the C names its own `import c` headers bring with a statement of its own: a doc comment, then the attribute declaration `[[doc(…)]];` naming them. Hover, completion, `cove query show` and the API reference then show that comment for the C name, in place of the header's comment.

```cove
import c "string.h";

export c "string.h";

/**
 * Copies `n` bytes from `src` to `dest`. The two ranges must not overlap; `memmove` allows that.
 *
 * Parameters:
 * - `dest`: where the bytes go; at least `n` bytes.
 * - `src`: where they come from; at least `n` bytes.
 * - `n`: how many bytes.
 *
 * Returns:
 * - `void *`: `dest`.
 *
 * Cost:
 * O(n), vectorized by the C library.
 *
 * See: C23 7.26.2.1.
 */
[[doc(memcpy)]];

/** The sine of `x`, in radians. `sinf` and `sinl` do the same for `float` and `long double`. … */
[[doc(sin, sinf, sinl)]];

[[doc(struct tm)]];          // A broken-down calendar time. See: C23 7.29.1.
[[doc(struct tm.tm_year)]];  // The years since 1900. See: C23 7.29.1.

/** … */
[[doc(FP_FAST_FMA, FP_FAST_FMAF, FP_FAST_FMAL), optional]];
```

The statement is new syntax in the parser ([src/parse/parse_decl.cpp:169](src/parse/parse_decl.cpp#L169)), checked during declaration collection ([src/sema/collect.cpp:550](src/sema/collect.cpp#L550)), written to `cove check --index` as two new line kinds ([src/sema/index.cpp:1762](src/sema/index.cpp#L1762)), and read by the VS Code extension ([editors/vscode/index.js:700](editors/vscode/index.js#L700)), `cove query` ([src/sema/query.cpp:596](src/sema/query.cpp#L596)) and the API generator ([tools/docs/gen_api.py:804](tools/docs/gen_api.py#L804)). It prints no C and adds no keyword. Its form is the user's decision of 2026-12-15.[^syntax] The clause numbers in this plan's examples are illustrations: the implementer checks each one written into a document or test against N3220, the public C23 draft on open-std.org (user decision, 2026-12-15).

**Budget (hard),** in lines that are neither blank nor comments, by the formulas in `## Verification`:

| Part | Budget |
| --- | --- |
| `src/` | at most 210 |
| `editors/vscode/` | at most 25 |
| `tools/docs/gen_api.py` | at most 70 |
| Tests (`tests/run`, `tests/diagnostics`, `tests/errors`, `tests/project/test_*.sh`) | at most 230, outside the source budget |
| Documents | no limit; each listed in `## Documentation Impact` |

About 202 code lines are planned in `src/`, 20 in `editors/` and 64 in `gen_api.py`.[^budget] If the implementation passes a limit, stop and report instead of trimming by special cases.

**User decisions (2026-12-15).** Each is marked where the plan applies it.

1. The statement is the C23 attribute declaration `[[doc(…)]];`, a doc comment above it: `[[doc(sin, sinf, sinl)]];`, `[[doc(struct tm)]];`, `[[doc(struct stat.st_size)]];`.
2. Names a target lacks are allowed only under an explicit marker; an unmarked statement is strict, so a typo there is an error. The user saw `[[doc(FP_FAST_FMA), optional]];`.
3. A second documentation of one C name in a program is an error, with a note at the first.
4. Two different declarations of one macro, typedef or tag name in one program share the text: accepted, and recorded as a known gap in the ssot file.
5. C23 clause numbers in examples are checked against N3220.
6. Documented C functions and function-like macros get a `Cost:` section ("fine and nice to have").

Earlier the same day the user decided: the text lives in the module that imports the header, by a statement of its own, not in import or export lines; Cove's text replaces the header's comment in hover; the text follows the layouts of `docs/conventions.md`; documentation is carried by re-exports. `Cost:` renders on its own line, as plan `doc-cost-section` defines it.

---

## Architecture Decisions

### The statement: `[[doc(…)]];` at file scope (user decision 1)

A doc statement is `[[`, `doc(`, one or more entries separated by `,`, `)`, optionally `, optional`, then `]]` and `;`, at file scope. An entry is one of:

| Entry | Documents | Key |
| --- | --- | --- |
| `memcpy` | a function, variable, enumeration constant, typedef or macro (object-like or function-like) | `memcpy` |
| `struct tm` (or `union u`, `enum e`) | a tag | `struct tm` |
| `struct tm.tm_year`, `div_t.quot`, `siginfo_t.si_code` | a member of a C struct or union, named by its tag or by a typedef of it, also a typedef of an anonymous struct | `struct tm.tm_year`, `div_t.quot`, `siginfo_t.si_code` |

The key is how errors and the duplicate check name the entry. The parser recognizes the statement at file scope by the four tokens `[`, `[`, `doc`, `(`; the lexer gives `[[` as two `[` tokens, as `at_attribute_start` ([src/parse/parser.cpp:922](src/parse/parser.cpp#L922)) reads them. The statement's own parser then reads the entries as names, not as attribute arguments, so each entry keeps its tokens' places for errors and the index.

`[[doc(…)]];` is a valid C23 attribute declaration (C23 6.7), which declares nothing, and whose meaning is its attribute's. Cove gives `doc` its meaning and prints nothing for it, as it prints none of its own attributes (`export`, `test` and the others, `is_cove_attribute`), so no C compiler ever reads it and no C meaning is replaced. Cove rejects every other attribute declaration today (`[[maybe_unused]];` is `expected a type, found ;`), and that stays. Elsewhere, `doc` and `optional` are errors that show the statement's form: `[[doc(twice)]] int x;`, `[[doc]]` on a struct member and `[[doc(x)]];` in a function body each report `'doc' documents C names in a statement of its own at file scope, as '[[doc(memcpy)]];' (spec 2.8)`. Attribute names are not keywords, so no identifier `doc` changes meaning.

The precedent for a file-scope form that declares no name is `static_assert` ([src/parse/parse_decl.cpp:250](src/parse/parse_decl.cpp#L250)). The statement differs in one way: it is not a `DeclGroup`, since no other stage reads it. The parser stores it in `Ast::c_docs` and returns no group, as it does for a stray `;`.

### What it may name: C names of the module's own headers

Each entry must name a C name or tag that the module's own `import c` headers make visible to it (`Module::c_own`), after their `__` lists; a member entry needs its struct or union there and the member among its fields (`TagInfo::fields`, which hold anonymous members' fields flattened). Anything else is an error. This is the rule an export list's bare entry follows, and its check is the precedent: `check_exported_names` tests `module.c_own.has(entry.name)` ([src/sema/collect.cpp:557](src/sema/collect.cpp#L557)).

The text belongs to the module that brings the header, whether it passes the name on or only uses it. A library passes it on, as `std::libc::string` passes on `string.h`.

| Module | Statement | Result |
| --- | --- | --- |
| `import c "string.h";` | `[[doc(memcpy)]];` | documented |
| `import std::libc::string;` only | `[[doc(memcpy)]];` | error: `'memcpy' is not a C name of this module's own headers: a doc statement documents what its module's 'import c' lines bring (spec 2.8)` |
| source root, `import c "stdio.h";` only | `[[doc(size_t)]];` | the same error: under strict visibility `stdio.h` does not make `size_t` visible |
| `import c "time.h";` | `[[doc(struct tm.tm_yaer)]];` | error: `'struct tm' has no member 'tm_yaer' (spec 2.8)` |

### Names a target lacks: `, optional` (user decision 2)

A plain statement is exact: every entry names something the build's headers declare, so a typo is an error. `optional`, a second attribute after `doc(…)` in the same brackets, relaxes one rule: an entry that the module's C file does not declare at all is allowed and documents nothing in this build. An entry that the C file does declare is still checked as above. glibc defines `FP_FAST_FMA` on AArch64 and not on x86-64, and `FP_FAST_FMAL` on neither, so `std::libc::math` writes `[[doc(FP_FAST_FMA, FP_FAST_FMAF, FP_FAST_FMAL), optional]];`: the AArch64 build documents the first two, the x86-64 build none, and neither fails.[^optional]

The marker also covers a member that the build's struct or union lacks: an entry whose struct or union the module's headers define, but without that member, documents nothing in an `optional` statement and is the member error in a plain one. glibc's `struct stat` has `st_mtim`, a `struct timespec`, only where `__USE_XOPEN2K8` is defined, as under `-D_GNU_SOURCE`, and there `st_mtime` is a macro, `st_mtim.tv_sec`, not a member; under Cove's default flags `st_mtime` is a member and `st_mtim` does not exist (both checked with `cove check --index`). So `std::posix` can write `[[doc(struct stat.st_mtim, struct stat.st_mtime, st_mtime), optional]];`: the default build documents the member `st_mtime`; the `-D_GNU_SOURCE` build documents `st_mtim` and the macro `st_mtime`, a plain macro entry. A member that a macro gives, as `s.st_mtime` there, is never among `TagInfo::fields` (the checker types it at the use, `macro_member`), so a member entry never names one; its macro entry documents it.

The same marker covers a POSIX name that glibc hides under Cove's default `-std=c2x`, such as `lstat`: with `optional` it is documented in a build whose flags declare it; without the marker, naming it is an error in the default build. Whether `std::posix` documents such names stays the sibling plan's question.

The marker has one spelling, the one the user saw: `optional` after `doc(…)`, inside the same `[[ ]]`. Any other attribute there is an error, `only 'optional' may follow 'doc(…)' in a doc statement (spec 2.8)`.[^marker]

### Every entry needs the doc comment, and is documented once per program

The statement's doc comment is found by `doc_comment` ([src/support/source.cpp:60](src/support/source.cpp#L60)), as a declaration's is: a comment at the end of its last line, else the comment alone on its lines directly above its first line, the `[[` line. A statement without one is an error, since it would do nothing.

A key is documented once in a program. A second entry of the same key, in the same statement, another statement or another module, is an error at the later one in `Program::modules` order, with a note at the first (user decision 3).[^duplicate] Library authors document each C name in one module: the libc plan puts `size_t` in `std::libc::stddef` only.

### The text attaches to the C name, at every place the program's C files declare it

The checker records each documented key in `Program::documented_c`. The index looks each key up in every parse of the program's C files (`Program::c_contexts`) and writes a `cdoc` line for each place one declares it: a typedef in `stdio.h` for one module and in `unistd.h` for another both get the text. Two different declarations of one macro, typedef or tag name in one program therefore share the text, a known gap the user accepted (user decision 4).[^by-name]

The editor's targets are places, and one place can declare several names: glibc's `mathcalls.h` line 64 declares `sin`, `sinf`, `sinl` and `sinf32` through one macro. So a `cdoc` line carries the name too, and every reader looks a C declaration's doc up by its place and the name the use spells. Hover on `sinf32`, which no statement names, keeps the header's comment, while hover on `sinf` shows the family's text.[^by-name]

A text reaches only programs that load its documenting module. A program that imports only `std::libc::io` does not load `std::libc::stddef`, so its `size_t` keeps the header's text (see Non-Goals).

### Two new index lines; the `doc` line keeps its meaning

| Line | Fields | Written |
| --- | --- | --- |
| `cdoc` | 10: the C declaration's file, line and column, the name, the comment's file, its first line and column, its last line and end column | for each documented key, at each place a C file of the program declares it (members: their `Field::c_place`; tags: `TagInfo::c_place`) |
| `cdocentry` | 7: the entry's file, line and column (its first token), its length to the end of its last name, its parameters, its results | for each entry of each statement, found or not |

`parameters` is the count of named parameters, with `...` after it for a variadic one (`1...` for `printf`), for a function or function-like macro; `-` for anything else; `?` for an entry of an `optional` statement that the build does not declare, a member its struct lacks included. `results` is `0` or `1` for a function (`0` for a `void` result); `-` for a function-like macro, whose call's type depends on its arguments, and anything else; `?` as above.

The statement's span and comment reuse the existing kinds at the first entry's place: a `span` line from the statement's first token to after its `;`, and a `doc` line of its comment. Each found entry also gets a `use` record at its name, to its C declaration, as an export list's entry does (`exported_entry`, [src/sema/index.cpp:646](src/sema/index.cpp#L646)), so go to definition and references work on it.[^new-lines]

Readers that do not know the new kinds skip them, since every reader dispatches by kind and field count. Plan `keyword-hover-docs` can add its own kind for keyword text without touching these.

### Hover shows the header's declaration and Cove's text as Markdown

Hover keeps its first part, the C declaration's lines from the header, exact as the header writes them. The doc part comes from the `cdoc` line for the target's place and the name the hovered record spells, when one exists, rendered as Markdown; otherwise from the header's `doc` line as plain text, as today. Completion shows the same text, looked up by the item's name. `docTextOf` ([editors/vscode/index.js:700](editors/vscode/index.js#L700)) gains the name as a fourth parameter; the trait-function lookup there is the precedent for a comment that lives in another file than the declaration.[^hover-line]

### The API reference lists each statement on its module's page

A module page lists each doc statement as an entry, in source order among the module's declarations: headed by its entries as written (`sin, sinf, sinl`, `struct tm.tm_year`), with the statement as written as its signature, its comment, and a link to its line. The statement is the same text on every host, so the pages stay the same on x86-64 and AArch64; nothing from a header appears on them.[^api] Entries whose names start with `_` (`_exit`, `_SC_PAGESIZE`) are listed: the rule that leaves out `_` names is for Cove's internal names.

`--doc-format` reads the index of `cove check --index` with the default flags, so an `optional` statement's entries that only another build declares are all `?` and unchecked there. Plan `posix-hover-docs` adds `--cflag` to `--doc-format`, passed on to that `cove check`, and an `api/posix-gnu` check under `-D_GNU_SOURCE`, so those entries are checked in that build too. It fits this design unchanged: `c_doc_faults` reads only the `cdocentry` shapes and the text, whatever flags produced them. Those lines belong to that plan, not this one. The API pages themselves are written from the statement as written, so they need no flag.

### `--doc-format` checks the layouts the user decided

| The entries are | Layout checked |
| --- | --- |
| a function or function-like macro among them | the function layout (`layout_faults`, with plan `doc-cost-section`'s `Cost:` rule), a `/** */` block, ending with a `See:` reference |
| only types, tags, members, variables, constants and object-like macros | the prose layout of a type (`part_faults(text, "type")`), ending with a `See:` reference |
| all `?` (an `optional` statement this build does not declare) | none; a build that declares them checks them |

Parameter names cannot be checked: glibc writes `__dest` or none, and C23's names are the text's own choice. So for a C function `layout_faults` checks the number of `Parameters:` items and of `Returns:` items, not their labels. Where the entries of one statement differ in parameters or results (`printf`, `vprintf`), the check requires each section that any entry needs and counts nothing. A `Returns:` label may list several types, one per family member: `` - `double`, `float`, `long double`: ``.[^layout]

Requiring `Cost:` for C functions and function-like macros, as for std's own functions, is user decision 6 (2026-12-15); `Cost:` stands on its own line with its paragraph directly below, as `doc-cost-section` defines it. Requiring the closing `See:` reference for every statement is this plan's reading of the user's decision ("prose ending with `See:`", "notes, `See:`").

A text ends with a `See:` reference when its last paragraph starts with `See:` or its last sentence does, so a one-line `//` comment qualifies: `[[doc(LIMIT)]];  // Four. See: dt.h.`

---

## Public API

The language gains the statement (spec 2.8, new):

```text
doc-statement:  '[' '[' 'doc' '(' entry (',' entry)* ')' (',' 'optional')? ']' ']' ';'      at file scope only
entry:          tag-keyword? identifier ('.' identifier)?
tag-keyword:    'struct' | 'union' | 'enum'
```

`cove check --index` gains the `cdoc` (10 fields) and `cdocentry` (7 fields) lines above; `docs/build/editor-index.md` documents them.

---

## Internal Structure

### AST (`src/parse/ast.h`)

```cpp
/** An entry of a doc statement (spec 2.8): a C name, a tag, or a member of a struct or union. */
struct CDocEntry {
    Loc loc;                         // its first token: the tag keyword, else the name
    std::string keyword;             // "struct", "union", "enum", or empty
    Ident name;                      // the name, or the tag's or typedef's name for a member
    Ident member;                    // the member's name; empty for none
    const CName *c_name = nullptr;   // Collection: the name in Module::c_own, or the typedef a member is named by
    const TagInfo *tag = nullptr;    // Collection: the tag, or the struct or union a member belongs to
    const Field *field = nullptr;    // Collection: the member
    std::string key() const;         // "memcpy", "struct tm", "struct tm.tm_year", "div_t.quot"
    Loc end() const;                 // after its last name, for cdocentry's length
};

/** A doc statement (spec 2.8): `[[doc(a, struct b, c.d), optional]];` and the doc comment that documents them. */
struct CDoc {
    Loc loc;                         // its first `[`
    Loc end;                         // after its `;`
    bool optional = false;           // `, optional` after `doc(…)`
    std::vector<CDocEntry> entries;
    TextRange doc;                   // Collection: its doc comment (doc_comment)
};
```

`Ast` gains `std::vector<CDoc> c_docs;` beside `items` ([src/parse/ast.h:996](src/parse/ast.h#L996)). It is filled while the first pass parses and never grows after it, so pointers into it stay valid.

### Program (`src/program.h`)

```cpp
/** A C name a doc statement documents (spec 2.8). */
struct DocumentedC {
    const Module *module = nullptr;
    const CDoc *statement = nullptr;
    const CDocEntry *entry = nullptr;
};

// In Program: each documented key, in key order, so that the index writes its lines in a fixed order.
std::map<std::string, DocumentedC> documented_c;
```

### The recognition (parser)

```cpp
/** Whether a doc statement starts here (spec 2.8): `[[doc(`. */
bool Parser::at_c_doc() const {
    return at_attribute_start() && peek(2).text == "doc" && at("(", 3);
}
```

`parse_c_doc` then reads `[`, `[`, `doc`, `(`; the entries, each an optional tag keyword, `expect_identifier`, and for a member `.` and `expect_identifier`, separated by `,`; `)`; then `,` and `optional`, or the error of the marker decision; `]`, `]`; and `;`, else `a doc statement ends with ';' after its ']]': '[[doc(memcpy)]];' (spec 2.8)`. It pushes the `CDoc` onto `_ast.c_docs`. A `,` not followed by an entry is `expect_identifier`'s usual error.

The misplaced `doc` and `optional` errors go in `parse_attribute` ([src/parse/parser.cpp:976](src/parse/parser.cpp#L976)), before its unknown-attribute check ([src/parse/parser.cpp:1036](src/parse/parser.cpp#L1036)), which every other attribute place reaches.

### The cdoc lines (index)

```cpp
// In write_index, after the modules: each documented key, at each place a C file of the program declares it.
std::set<std::string> lines;

for (const auto &[key, documented] : program.documented_c) {
    for (const Context &context : program.c_contexts | std::views::values) {
        for (size_t i = 0; i < context.entries(); i++) {
            if (std::optional<CPlace> place = documented_place(context.entry(i), *documented.entry)) {
                lines.insert(cdoc_line(*place, *documented.entry, *documented.module, documented.statement->doc));
            }
        }
    }
}
```

`documented_place` finds the entry in one `CDeclarations`: a name by `c_declared` ([src/sema/index.cpp:93](src/sema/index.cpp#L93)), a tag in `tags`, a member through its tag's or typedef's `TagInfo::fields`; it returns nothing for an empty `file`, as `-D` macros have. The name in the line is `entry.member.name` for a member, else `entry.name.name`: the identifier a use spells there.

---

## Ordered Implementation Steps

1. **AST and Program.** Add `CDocEntry`, `CDoc` and `Ast::c_docs` to [src/parse/ast.h](src/parse/ast.h), `CDocEntry::key` and `end` to [src/parse/ast.cpp](src/parse/ast.cpp), and `DocumentedC` and `Program::documented_c` to [src/program.h](src/program.h). Check: `make` builds.

2. **Parser.** In [src/parse/parse_decl.cpp:169](src/parse/parse_decl.cpp#L169) `parse_top_level_item`, before `at("impl")`: `if (at_c_doc()) { parse_c_doc(); return nullptr; }`. Add `at_c_doc` and `parse_c_doc` beside `parse_static_assert`, declared in [src/parse/parser_internal.h:188](src/parse/parser_internal.h#L188). In `parse_attribute`, a prefix-less `doc` or `optional` is the misplaced error of the statement decision. Check: `cove emit` of a file with `import c "string.h";` and `/** x */ [[doc(memcpy)]];` prints the same C as without the statement; `[[doc(memcpy)]] int x;` gives the misplaced error.

3. **Collection.** In [src/sema/collect.cpp](src/sema/collect.cpp), add `check_c_docs(Program &, Module &)` after `check_exported_names`, and call it in `collect_declarations` ([src/sema/collect.cpp:650](src/sema/collect.cpp#L650)) in its own loop over `program.modules`, after the `bind_imports` loop. Per statement:
    - `statement.doc = doc_comment(module.comments, statement.loc.line, statement.end.line)`; a 0 line is the error `this doc statement has no doc comment: write one directly above it, or at the end of its line (spec 2.8)` at `statement.loc`.
    - Per entry: find it in `module.c_own` (a name: `typedefs`, `values`, `macros` as `c_declared` orders them; a tag: `tags[key]`; a member: its tag's or typedef's `TagInfo` through `SemType::tag`, then the field by name). Set `c_name`, `tag` and `field`.
    - Not found and `statement.optional`: skip the entry, which documents nothing here, when `find_in_c_file(module, base key).entry == nullptr` (the name, tag or member's struct is not in the C file), or when it is a member entry whose struct or union was found without that member.
    - Not found otherwise: the error of the table in Architecture Decisions, the member one when the struct is found and the member is not.
    - Found: `program.documented_c.emplace(key, …)`; when the key is there already, the error `'<key>' is documented already, in module '<name>' (spec 2.8)` at the entry, and `note(first entry's loc, "documented here")`.

    Check: the `tests/diagnostics/c_name_docs` test of step 8 prints its expected lines.

4. **Index.** In [src/sema/index.cpp](src/sema/index.cpp):
    - `Indexer::c_doc_statements()`, called in `Indexer::module` beside `export_lines`: per statement, a `span` line at the first entry's place (`span_line(target_of(first.loc), statement.loc, statement.end, statement.end.line)`), `doc_line(target_of(first.loc), statement.doc)`, and per entry a `cdocentry` line and, when found, a `use` record at its name (`member` for a member) to `c_target(*c_name)`, `c_place_target(tag->c_place)` or `c_place_target(field->c_place)`, with the kinds `exported_entry` gives (`struct`/`enum` for a tag, `property` for a member).
    - `cdocentry`'s last two fields from `c_name`: a `CKind::Function` with a function `type`, its `params.size()` and `variadic`, and `0` when its `base` is `void`, else `1`; a macro with `function_like`, its `params` and `variadic`, and `-`; anything else `-` `-`; an entry the build does not declare `?` `?`.
    - In `write_index` ([src/sema/index.cpp:1762](src/sema/index.cpp#L1762)), after the modules, the `cdoc` lines of `## Internal Structure`.

    Check: `cove check --index` of the step 2 file prints a `cdoc` line at `string.h`'s `memcpy` and a `cdocentry` line at the statement.

5. **Query.** In [src/sema/query.cpp](src/sema/query.cpp): add `{"cdoc", 10}` to `FIELDS` ([src/sema/query.cpp:44](src/sema/query.cpp#L44)); read each `cdoc` line into `Index::cdocs`, a `std::multimap<Place, CDocText>` of the name, the comment's file and its `TextRange`; in `show` ([src/sema/query.cpp:596](src/sema/query.cpp#L596)), after `trait_doc`, for each `cdoc` at the subject's place print ``Documented for `<name>` (<file>:<line>):`` and the comment's lines, as `trait_doc` prints a trait function's. Check: `cove query show memcpy` from a program loading the documenting module prints the lines.

6. **Extension.** In [editors/vscode/index.js](editors/vscode/index.js): `cdoc: 10` in `FIELDS` ([editors/vscode/index.js:30](editors/vscode/index.js#L30)); a reader that fills `cdocs`, keyed `placeKey(target) + '\t' + name`, with `{ file, line, character, endLine, end }` as the `doc` reader builds them ([editors/vscode/index.js:560](editors/vscode/index.js#L560)); `docTextOf(index, place, linesOf, name)` reads `docOf(linesOf(c.file), c)` for the `cdoc` of `place` and `name` when one exists, else the place's own `doc` as now; `hoverAt` ([editors/vscode/index.js:350](editors/vscode/index.js#L350)) passes the record's spelled name (`found.entry.lines[record.line].slice(record.start, record.end)`, as `outline` reads one) and renders the text as Markdown when it came from a `cdoc` line. In [editors/vscode/completion.js:155](editors/vscode/completion.js#L155) `itemsFrom`, pass each item's name to `docTextOf`. `declarationOf` keeps the header's own `doc` range. Check: the `test_vscode.sh` cases of step 8.

7. **Generator.** In [tools/docs/gen_api.py](tools/docs/gen_api.py):
    - `FIELDS` gains `"cdocentry": 7`; `parse_index` keys it by line and column and stores `(length, parameters, results)` in a new `FileData.c_docs`.
    - `select` ([tools/docs/gen_api.py:804](tools/docs/gen_api.py#L804)) adds one `Entry` per statement: the file's `c_docs` grouped by their `span` line (one statement, one span), heading their names (`name_at(place, length)`) joined by `, `, level 2, `id=anchor(heading)`, `kind="cdoc"`, `signature=self.signature(path, span)`, `doc` by `doc_text` of the first entry's `doc` line. No `_` filter applies.
    - `layout_faults` ([tools/docs/gen_api.py:523](tools/docs/gen_api.py#L523)): an item `None` of `parameters` or `results` matches any label, and prints as `_`; `results` itself `None` is not checked. `ITEM` accepts a label of several code spans, `` - `double`, `float`, `long double`: ``, whose label is the spans' texts joined by `, `.
    - `c_doc_faults(path, group)`, called from `doc_faults` ([tools/docs/gen_api.py:1194](tools/docs/gen_api.py#L1194)) per statement, applies the table in Architecture Decisions; a fault names the statement's line and heading. A text whose last paragraph neither starts with `See:` nor has `See:` after its last `. ` is `the doc comment does not end with a See: reference`.
    - `write_examples` needs no change: the statement's `doc` line is among the file's `docs`.

    Check: `python3 -m doctest tools/docs/gen_api.py` with new doctests for `layout_faults` (`None` items, several-span label) and `make test`'s `test_api_docs.sh` cases of step 8.

8. **Tests** (outside the source budget):
    - `tests/run/c_name_docs/`: `main.cove` and `dt.h` (the header of `## Expected Behaviour`), documenting every entry form, an `optional` statement with an undeclared name and a member its struct lacks, and using the names; it prints `expected.txt`, and its C compiles under the strict flags.
    - `tests/diagnostics/c_name_docs/`: `main.cove`, a second module `other.cove` and `dt.h`, giving each error of `## Expected Behaviour` and the duplicate's note, in `expected.txt`.
    - `tests/errors/c_doc_entry_missing/`: `[[doc(twice, )]];` fails with `expect_identifier`'s error in `expect`.
    - `tests/errors/c_doc_misplaced/`: `[[doc(twice)]] int x;` fails with the misplaced error.
    - `tests/errors/c_doc_other_attribute/`: `[[doc(twice), cold]];` fails with the marker error.
    - `tests/project/test_index.sh`: the `cdoc`, `cdocentry`, `span`, `doc` and `use` lines of a statement, including a member, a member through a typedef, a tag, an undeclared entry of an `optional` statement and a member its struct lacks (`?` shapes, no `cdoc` line).
    - `tests/project/test_vscode.sh`: hover on a documented function shows the Cove text as Markdown and not the header's comment; on `fam.h`'s shared place, hover on the documented name shows the text and on the other the header's comment; completion's documentation the same.
    - `tests/project/test_query.sh`: `show` prints the `Documented for` lines.
    - `tests/project/test_api_docs.sh`: the fixture's lib gains a module with doc statements; its page lists them, and `--doc-format` reports the faults of `## Expected Behaviour`.

9. **Documents**, as `## Documentation Impact` lists.

10. **Full run.** `make`, `make PROFILE=release`, `make lint`, the size formulas, `make test` through the guard, `make docs`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/parse/ast.h`, `src/parse/ast.cpp` |
| Modify | `src/parse/parse_decl.cpp`, `src/parse/parser.cpp`, `src/parse/parser_internal.h` |
| Modify | `src/program.h` |
| Modify | `src/sema/collect.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `src/sema/query.cpp` |
| Modify | `editors/vscode/index.js`, `editors/vscode/completion.js` |
| Modify | `tools/docs/gen_api.py` |
| Create | `tests/run/c_name_docs/main.cove`, `dt.h`, `expected.txt` |
| Create | `tests/diagnostics/c_name_docs/main.cove`, `other.cove`, `dt.h`, `expected.txt` |
| Create | `tests/errors/c_doc_entry_missing/`, `tests/errors/c_doc_misplaced/`, `tests/errors/c_doc_other_attribute/` (each `main.cove`, `expect`) |
| Modify | `tests/project/test_index.sh`, `test_vscode.sh`, `test_query.sh`, `test_api_docs.sh` |
| Modify | `docs/spec/2-modules.md` (new section 2.8) |
| Modify | `docs/spec.md`, `docs/spec/7-1-supported-c.md` |
| Create | `docs/rationale/documenting-c-names.md` |
| Modify | `docs/rationale.md`, `mkdocs.yml`, `docs/tour.md`, `docs/from-c.md`, `README.md`, `docs/conventions.md` |
| Modify | `docs/editors/checking-and-navigation.md`, `docs/build/editor-index.md`, `docs/build/queries.md` |
| Modify | `ARCHITECTURE.md` |
| Create | `.agents/ssot/c-name-docs.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

The fixture header `dt.h`:

```c
/* Twice its argument. */
int twice(int x);
int log_to(const char *format, ...);
struct pair { int a; int b; };
typedef struct { long q; } box_t;
typedef long count_t;
enum mode { READ, WRITE };
#define LIMIT 4
#define SQ(x) ((x) * (x))
```

Module `bind` holds `import c "dt.h";` and `export c "dt.h";`; `main` imports `bind`. All unit-testable unless marked.

| In `bind` | Result |
| --- | --- |
| `/** Doubles. … */` `[[doc(twice)]];` | hover on `twice` in `main` and in `bind` shows `int twice(int x);` and "Doubles. …" as Markdown, not "Twice its argument." |
| `[[doc(twice)]];` with no comment | error: no doc comment |
| `[[doc(LIMIT, SQ, count_t, READ)]];` under one comment | each shows the text |
| `[[doc(struct pair)]];` and `[[doc(struct pair.b)]];` | hover on `struct pair` and on `p.b` shows each one's text; hover on `p.a` none |
| `[[doc(box_t.q)]];` | hover on `x.q` shows it |
| `[[doc(pair)]];` | error: not a C name of this module's own headers (the tag is `struct pair`) |
| `[[doc(struct pair.c)]];` | error: `'struct pair' has no member 'c'` |
| `[[doc(struct pair.c), optional]];` | no error; documents nothing (the member the build's struct lacks) |
| `[[doc(struct pear.a), optional]];` | no error; documents nothing (no `struct pear` in the C file) |
| `[[doc(box_t.c), optional]];` | no error; documents nothing (a member named through a typedef) |
| `[[doc(box_t.c)]];` | error: `'box_t' has no member 'c'` |
| `[[doc(twice, twice)]];` | error at the second `twice`: documented already, in module `bind`; note at the first |
| `[[doc(twice)]];` in `bind` and in `other`, which also imports `dt.h` | error at the one later in `Program::modules`, note at the first |
| `[[doc(printf)]];` in a module that imports `std::libc::io` only | error: not a C name of its own headers |
| `[[doc(LIMIT, NOT_HERE), optional]];` | `LIMIT` documented; `NOT_HERE` documents nothing, no error |
| `[[doc(LIMTI), optional]];` | no error (the marker's cost: a typo in a marked statement is unchecked where no header declares it) |
| `[[doc(NOT_HERE)]];` | error: not a C name of this module's own headers |
| `[[doc(twice), cold]];` | error: only `optional` may follow `doc(…)` |
| `[[doc(twice)]] int x;`, `[[doc(twice)]];` in a function body | error: `doc` stands in a statement of its own at file scope |
| `[[doc(twice)]]` with no `;` before the next declaration | error: a doc statement ends with `;` |
| `[[maybe_unused]];` | unchanged: `expected a type, found ;` |
| a header `fam.h` included twice, declaring `one` and then `two` at one place; `[[doc(one)]];` | hover on `one` shows the text, hover on `two` the header's comment (`test_vscode.sh`) |
| `cove query show twice` | the header lines, then ``Documented for `twice` (bind.cove:N):`` and the comment's lines |

`--doc-format` (`test_api_docs.sh`):

| Statement and text | Faults |
| --- | --- |
| `[[doc(twice)]];` with a description, `Parameters:` one item, `Returns:` one item, `Cost:`, `See:` | none |
| the same without `See:` | `the doc comment does not end with a See: reference` |
| the same with two `Parameters:` items | `Parameters: names x, y; the function takes _` |
| `[[doc(log_to)]];` with items `format` and `...` | none |
| `[[doc(SQ)]];` with one `Parameters:` item, no `Returns:`, `Cost:`, `See:` | none |
| `[[doc(LIMIT)]];  // Four. See: dt.h.` | none (prose; the last sentence is the reference) |
| `[[doc(LIMIT)]];  // Four.` | `the doc comment does not end with a See: reference` |
| `[[doc(twice, log_to)]];` with a `Parameters:` and a `Returns:` section, any items | none: different shapes, only the sections are required |
| a `Returns:` item `` - `int`, `long`: `` for a family | none |
| `[[doc(NOT_HERE), optional]];` | none: nothing to check in this build |

API page (`test_api_docs.sh`): the module's page has an entry headed `twice`, with ```` ```cove ```` `[[doc(twice)]];` as its signature, the doc text and a link to the line; one headed `struct pair.b`; one headed `_exit_code` for a C name `_exit_code`.

---

## Verification

- `make`, `make PROFILE=release`, `make lint`.
- `make test` through the guard: the new `tests/run`, `tests/diagnostics` and `tests/errors` cases, the `test_index.sh`, `test_vscode.sh`, `test_query.sh` and `test_api_docs.sh` cases, and `api-docs` unchanged (no lib file has a statement yet).
- `python3 -m doctest tools/docs/gen_api.py`.
- `make docs` passes `--strict` with the new rationale page in `nav`.
- Size, lines that are neither blank nor comments:
    - `git diff main -- src/ | grep '^+' | grep -v '^+++' | grep -vE '^\+\s*($|//|/\*|\*)' | wc -l` at most 210;
    - the same for `editors/` at most 25 and for `tools/docs/gen_api.py` (with `#` for comments and docstring lines counted) at most 70.
- `grep -n '"doc"' src/lex/lexer.cpp` finds nothing: no keyword was added; `tools/vscode/gen_grammar.py` needs no change.
- Manual, in VS Code: hover and completion on `twice` in the fixture, and on `memcpy` once a libc topic module documents it.

---

## Documentation Impact

- **Spec:** `docs/spec/2-modules.md` gains `## 2.8 Documenting C names`: the statement's form, that `[[doc(…)]];` is C23's attribute declaration given Cove's meaning and printed nowhere, what an entry may name (own headers, members, tags), `optional`, the doc comment rule, once per program, where the text shows (a program that loads the module, by name at each place), the layouts it follows with a link to `docs/conventions.md`, and that it prints no C. `docs/spec.md` gets its index line. `docs/spec/7-1-supported-c.md`, Attributes: Cove's attributes gain `doc` and `optional`, only in a doc statement (2.8); Declarations: an attribute declaration only as a doc statement.
- **Rationale:** new `docs/rationale/documenting-c-names.md` (what, the statement beside the generated C, which is unchanged, why: hover shows glibc's comments or nothing, cost: none at run time and a lookup per C file at `cove check --index`, not chosen: the footnoted alternatives); a line in `docs/rationale.md` under "C headers, macros and target files" and a `nav` entry in `mkdocs.yml`.
- **Tour:** `docs/tour.md` section 7, Working with C: one bullet showing a binding module that documents a name.
- **From C:** `docs/from-c.md`'s C-patterns table: a row "a comment above a prototype, in a header you wrap" → "`[[doc(name)]];` under a doc comment in the module that imports the header".
- **README:** a feature line: "Documented C names: `[[doc(memcpy)]];` under a doc comment gives a C name Cove's own text in hover and the API reference".
- **Conventions:** `docs/conventions.md`, Doc comments: a subsection "C names" with the two layouts, families with one statement, C23's parameter names, the multi-type `Returns:` label, `Cost:` on its own line, `See:` last, and `optional` only for names a target lacks.
- **Editors and tooling:** `docs/editors/checking-and-navigation.md` (hover's row: a documented C name's Cove text); `docs/build/editor-index.md` (the `cdoc` and `cdocentry` lines, and the `span` and `doc` lines at a statement's first entry); `docs/build/queries.md` (`show`'s `Documented for` lines).
- **ARCHITECTURE.md:** item 2 (the statement, `Ast::c_docs`), item 3 (`check_c_docs`, `Program::documented_c`), item 7 (the two index lines, `show`), item 9 (hover and completion by place and name, `gen_api.py`'s entries and checks).
- **ssot:** new `.agents/ssot/c-name-docs.md` with the user's decisions of 2026-12-15 (1 to 5 above and the earlier ones), this plan's choices and the known gaps: the shared text of user decision 4, hover's header declaration line, text only where the documenting module is loaded, an unchecked typo in an `optional` statement where no header declares it or its struct lacks the member, and the wrong index target of a member macro's use (Potential Challenges) until it is fixed; a line in `.agents/ssot/README.md`; a sentence in `std-doc-comments.md` and `api-reference.md` linking it.
- **docs/api/:** unchanged by this plan; the libc and posix plans regenerate it.

---

## Potential Challenges

- **`doc_comment` on a statement after a declaration on the line above:** `doc_comment` only takes a comment alone on its lines, so a field's trailing comment above is never taken.
- **Cost of the `cdoc` scan:** keys × C-file parses × header lines hash lookups, about 1,400 keys × a few parses × about 30 lines for `std::libc`: well under a millisecond each, and only under `--index`.
- **A tag defined differently in two C files:** each parse's `TagInfo` gives its own `c_place` and field places, so each gets a `cdoc` line.
- **A name that is both an enumerator and a macro** (glibc's `_SC_PAGESIZE`, an enumerator with a `#define` of itself): `CDeclarations::values` leaves out a name a macro defines, so the entry and every use bind to the macro, and the `cdoc` line is at the `#define`, where uses target.
- **A use of a member macro targets the wrong place today.** With `-D_GNU_SOURCE`, `cove check --index` of `s.st_mtime` on a `struct stat *` writes `use … property …/bits/struct_stat.h 83 14 long`: line 83 is the `#else` branch's `__time_t st_mtime;`, which that build does not have; the macro is `#define st_mtime` at line 78. So until that target is fixed, hover on `s.st_mtime` there shows neither the macro entry's text nor the right header comment. This is the index's member-macro target, not this plan's lookup, and is left to plan `posix-hover-docs` or a fix of its own; the member entry rule above is unaffected.
- **`span` lines at a non-declaration:** `spanOf` and query's `span_of` key spans by a target's place; a statement's first entry is never a target, so no reader mistakes it for a declaration.

---

## Critical Files

- [src/parse/parse_decl.cpp:169](src/parse/parse_decl.cpp#L169) (`parse_top_level_item`), [src/parse/parse_decl.cpp:250](src/parse/parse_decl.cpp#L250) (`parse_static_assert`, the precedent form).
- [src/sema/collect.cpp:550](src/sema/collect.cpp#L550) (`check_exported_names`, the precedent check), [src/sema/collect.cpp:650](src/sema/collect.cpp#L650) (`collect_declarations`).
- [src/sema/c_headers.h:133](src/sema/c_headers.h#L133) (`CDeclarations`), [src/program.h:162](src/program.h#L162) (`Module::c_own`), [src/sema/types.h:82](src/sema/types.h#L82) (`TagInfo`, `fields`, `c_place`).
- [src/sema/index.cpp:646](src/sema/index.cpp#L646) (`exported_entry`, the precedent use record), [src/sema/index.cpp:922](src/sema/index.cpp#L922) (`docs`, `doc_line`), [src/sema/index.cpp:1614](src/sema/index.cpp#L1614) (`c_target`, `c_place_target`), [src/sema/index.cpp:1762](src/sema/index.cpp#L1762) (`write_index`).
- [src/support/source.cpp:60](src/support/source.cpp#L60) (`doc_comment`).
- [src/sema/query.cpp:596](src/sema/query.cpp#L596) (`show`, `trait_doc`).
- [editors/vscode/index.js:350](editors/vscode/index.js#L350) (`hoverAt`), [editors/vscode/index.js:700](editors/vscode/index.js#L700) (`docTextOf`), [editors/vscode/completion.js:155](editors/vscode/completion.js#L155) (`itemsFrom`).
- [tools/docs/gen_api.py:523](tools/docs/gen_api.py#L523) (`layout_faults`), [tools/docs/gen_api.py:628](tools/docs/gen_api.py#L628) (`part_faults`), [tools/docs/gen_api.py:804](tools/docs/gen_api.py#L804) (`select`), [tools/docs/gen_api.py:1194](tools/docs/gen_api.py#L1194) (`doc_faults`).
- `plans/doc-cost-section.md`: where its `Cost:` check lives, which `c_doc_faults` calls for functions.

---

## Non-Goals

- **Hover's declaration line stays the header's**, with glibc's `__dest` names and `__THROW`. A prototype rebuilt from the type would be new text that no header holds; the statement's names are on the API page instead. Plan `posix-hover-docs` assumed hover shows the statement; it does not (see the report).
- **Text in a program that does not load the documenting module.** `import std::libc::io;` alone shows the header's text for `size_t`, documented in `std::libc::stddef`. Loading that module from `std::libc::io` would change the topic modules' rule that they import no other module (c-standard-library.md, 2026-11-18).
- **Linking code spans that name a documented C name** on the API pages: they stay code.
- **`--doc-dump`** does not dump statements.
- **Members reached through an anonymous member's own declarator**, members of a struct the module's headers only declare, and members a macro gives (glibc's `st_mtime` under `-D_GNU_SOURCE`, `siginfo_t`'s `si_pid`): an error in a plain statement and nothing in an `optional` one, as the member is not among the tag's fields; a macro entry (`[[doc(si_pid)]];`) documents a member macro.
- **Keyword and attribute text:** plan `keyword-hover-docs`.

---

## Addendum: Syntax options

The user chose the attribute declaration on 2026-12-15 (decision 1). The options compared at review:

| Option | Example | For | Against |
| --- | --- | --- | --- |
| a C23 attribute declaration (chosen) | `[[doc(sin, sinf, sinl)]];` | no keyword; a form C23 has; attribute names are not reserved, so no identifier changes meaning | an attribute declaration's arguments are free tokens to C, so Cove reads them with a parser of their own |
| `extern` with names | `extern memcpy;` | no keyword; reads "declared elsewhere" | `extern struct X;` would change meaning; `extern` already means something else |
| a new keyword `doc` | `doc memcpy;` | says what it does | breaks every identifier `doc`, such as libxml2's `xmlNode.doc` member |
| a contextual word | `c memcpy;` | echoes `import c` | `c memcpy;` is a valid declaration when a type `c` exists |
| restating the prototype | `extern void *memcpy(void *dest, const void *src, size_t n);` | gives parameter names | cannot cover macros, platform typedefs, tags or members; repeats the header |

---

## Implementation Notes

- **Recognition needs the `;`.** The plan's `at_c_doc` (`[[doc(` alone) makes `[[doc(twice)]] int x;` a doc statement missing its `;`, while `## Expected Behaviour` and `tests/errors/c_doc_misplaced` want the misplaced error for it. `at_c_doc` also asks that `;` follow the attribute specifiers (`skip_attribute_tokens`), which is C23's grammar: an attribute declaration is attribute specifiers then `;`, and without the `;` they belong to the declaration after them, where `parse_attribute` reports `doc`. So `[[doc(twice)]]` on a line before `int x;` gets the misplaced error too (`tests/errors/c_doc_no_semicolon`), and the missing-`;` error is left for specifiers after the first, as `[[doc(twice)]] [[optional]];` (`tests/errors/c_doc_separate_marker`). The error comes from `expect`, so it reads `expected ';' after a doc statement's ']]', as in '[[doc(memcpy)]];' (spec 2.8), found '['` rather than the plan's wording. Pending user review: whether a `doc` attribute without its `;` should say "misplaced" or "missing ';'" — chose the C23 grammar's reading because it gives each spelling one meaning and the plan's own expected behaviour.
- **`tests/errors/c_doc_in_body`** was added: `[[doc(twice)]];` in a function body is an attribute declaration there, which `parse_attribute` reports as misplaced.
- **`CDocEntry::end` was dropped**: the `cdocentry` line's length is computed from the last identifier of the entry where it is written, the one place that needs it.
- **`--doc-format` reports a statement's faults after the module's declarations'** in each file, rather than in line order with them, so `doc_faults`' loop over records stays as it was.
- **Budget.** Lines that are neither blank nor comments, against the start point `1a85e2e6`: `src/` 228 of 210 (220 before the audit's fixes), `editors/vscode/` 16 of 25, `tools/docs/gen_api.py` 76 of 70, tests about 235 of 230 (comment lines of the Cove and C texts in the scripts not counted). The plan says to stop and report past a limit; the run's instructions were not to stop. Pending user review: accept the overrun of 18 lines in `src/` and 6 in `gen_api.py` — chose to keep the implementation as it stands, trimmed only where the code got simpler (the marker check), because the remaining lines are the plan's own parts (the three entry forms, the four errors, the shape fields), each needed, and no special case was added.
- **Audit round 1, a member under two names.** The once-per-program check keyed an entry by its spelling, so `struct pair.b` and `pair_t.b` both passed and hover kept whichever `cdoc` line came last. Invariant restored: `Program::documented_c` holds one entry per documented member as a `cdoc` line tells members apart, by its field's place and name (`file:line:col.name`), which its tag and every typedef of it resolve to; names and tags by `CDocEntry::key`. The name is part of the key because one macro call can declare several members at one place (round 2 found the place alone rejecting `struct quad.c` and `struct quad.d`). Its readers are the duplicate check and `write_index`'s loop, which resolves each entry again per C file and sorts its lines in a set, so the key's spelling changes neither. `tests/diagnostics/c_name_docs` pins the alias case and the macro-made pair, and the ssot gap line that described the alias case is gone.
- **Audit round 1, `cove query show` at a place of several names.** `show` printed every `cdoc` line at the subject's place under its own heading, so `show sin` beside `[[doc(sin, sinf, sinl)]];` printed the one comment three times. Round 2's fix filtered by the header's text at the place, which is a macro call's text for a family, and so printed nothing (round 3 caught it). Invariant now: `show` answers per place, as its declaration lines do and as plan step 5 says, printing each comment that documents a name at the declaration's place once, headed by every name it documents there (`Documented for `f`, `g``). Hover answers per place and name, so for a place declaring several documented names `show` shows those texts too, each labelled with its names; carrying the subject's spelled name into `show` (from `find_subjects`, 5 to 8 lines) would match hover exactly, and was not done to keep the code within reach of its budget. `test_query.sh` pins a macro line declaring three names under two statements.
- **Audit round 3, found later: a member and another C name of one name at one place.** A macro that declares a struct member and a function of the same name at one expansion place, both documented, gives two `cdoc` lines of the same place and name, and readers keep one of them. It needs C that declares a member and another entity of one name in one macro call; recorded as a known gap in `.agents/ssot/c-name-docs.md` rather than fixed after the audit's last round. Pending user review: whether to turn it into an error in `write_index` (two texts for one place and name, 3 to 6 lines) — chose the gap line because the case is rare C and the audit's rounds were spent.
- **User decision 2026-12-15: `cove query show` picks the doc text by name, as hover does.** A subject found by a use carries that use (`Record::use`), and `show` prints only the comment whose `cdoc` key is what the use names (`c_doc_keys`, the same rule as the extension's `cdocOf`), headed by every key that comment documents at the place: `show f` beside `DECLS` prints `Documented for `f`, `g` (decls.cove:3):` and not h's text. A bare name's C subjects are told apart by place and key, so a member and a function of one name at one place are two subjects, and such a subject's declaration line names it by its use's spelling, where it read the macro call's text at the place before (`function D` for `f`). `test_query.sh` pins both.
- **Coordinator's instruction 2026-12-15, applying the user decision of 2026-11-30 (exact query answers): `refs` and `callers` are filtered by the subject's key**, rather than recording the gap the audit found. A subject's targets carry, for a C declaration found by a use, its key (`Targets`, `add_targets`), and a use of a C place counts only when its own key (`c_doc_keys`) is the subject's; Cove declarations keep every use of their place. `def` and `show` name a C member by its key (`property struct sized.len`), so the subjects one macro place declares are told apart. `test_query.sh` pins `refs f` and `callers f` beside `DECLS`, a member's and a tag's `refs` and `def len` at the `LENS` place, each of which listed everything at the place before. Size: `src/sema/query.cpp` 20 added and 6 removed, lines that are neither blank nor comments.
- **User decision 2026-12-15: the macro-place clash is fixed and its gap line removed.** A `cdoc` line's name field is now the key in C's name spaces (C23 6.2.3): a member's after its struct's or union's `TagInfo::name` (`struct pair.b`, `box_t.q`), a tag's after its keyword, any other name as it is (`c_doc_key`); `Program::documented_c` keys a member by its place and that key, so two structs' `len` from one macro call are no second documentation while `sized_t.len` after `struct sized.len` still is (`tests/diagnostics/c_name_docs`). The readers need the struct at a use, which the index did not give: a C member's `use` record and `member` line now carry its struct's or union's name as their container (`Indexer::owner_of`, a map from each field to the tag whose fields hold it, built once from `TypeTable::tags`), so every `member` line has an eleventh field, empty but for C members. Size, lines that are neither blank nor comments, both decisions together: `src/` 58 added and 26 removed, `editors/` 13 and 7, against the report's 3 to 6, which counted only the writer; the readers' half (hover, completion's member items, `show`) is what makes the texts exact. Tests: hover and completion over a macro declaring `struct sized.len`, `struct other.len` and `len` (`test_vscode.sh`), the index's keys (`test_index.sh`), `show` (`test_query.sh`). A tag and an ordinary name one macro call declares, as `typedef struct T T;` in a macro, had the same clash; the key's name spaces cover it too.
- **C23 clause numbers** written into the documents were checked against N3220 (open-std.org, read 2026-12-15): 6.7 Declarations (the attribute declaration), 7.12.4.6 The sin functions, 7.26.2.1 The memcpy function, 7.29.1 Components of time.

## Notes

[^syntax]: The options and their trade-offs are in `## Addendum: Syntax options`. The user chose a statement of its own over doc comments on import or export entries, then the attribute declaration among the statement forms (both 2026-12-15).

[^marker]: A separate `[[optional]]`, as in `[[doc(FP_FAST_FMA)]] [[optional]];`, was considered: it reads the same, but takes a second specifier to parse and a rule for its order. `, optional` inside the brackets is the form the user saw and the one with one place to look.

[^optional]: Two other ways were considered. A `#ifdef FP_FAST_FMA` around the statement keeps typos checked, but the API pages then differ between x86-64 and AArch64, and `make test`'s `api-docs` check, which runs on both in CI, fails on one; it also cannot name `FP_FAST_FMAL`, which no target defines. A warning for a name no header declares would fail std's `-Werror` builds and leave typos to a warning everywhere. The `optional` marker confines the unchecked case to statements that say so.

[^duplicate]: Showing both texts was considered: hover would list each module's text under its name. It costs code in all four readers for a case only a mistake creates, since a name has one meaning. An error tells the author at once. Its cost is that two libraries that both document a name cannot be loaded together; the user accepted it (decision 3).

[^by-name]: Keying by place alone fails twice. glibc guards `ssize_t` in `stdio.h`, `unistd.h` and `sys/types.h`, so its place depends on which header a C file includes first, and a text keyed by the documenting module's place would miss uses in other modules. And one place can declare several names (`sin`, `sinf`, `sinl`, `sinf32`, … at `mathcalls.h:64:1`, checked with `cove check --index` on 2026-12-15), so a place key would give `sinf32` the family's text. Keying the compiler's record by the name and the index line by place and name answers both. The cost is a known gap: two different declarations of one name in one program, such as two headers defining a macro differently, share the text; C gives a function or variable one definition per program, so only macros, typedefs and tags can differ. The user accepted the gap (decision 4).

[^new-lines]: Extending the `doc` line with the comment's file was considered: every reader of `doc` (extension, query, generator, their tests) would change for a field that is the declaration's own file in all but the new case, and it still could not tell `sin` from `sinf` at one place. A separate `cdoc` line leaves `doc` as it is.

[^hover-line]: The header's comment and Cove's are never both shown: Cove's replaces it (user decision, 2026-12-15).

[^api]: Listing the header's declaration on the page was considered and rejected: glibc's text and line numbers differ between versions and C libraries, so `gen_api.py --check` would report the pages stale on another machine.

[^layout]: The index spells a C function's type with typedefs resolved (`void * (void *, const void *, unsigned long)` for `memcpy`, seen on 2026-12-15), so a `Returns:` label `size_t` cannot be compared with it. Counting items is what the index can check exactly. The several-span label is plan `libc-hover-docs`'s requirement 4.

[^budget]: `src/`: the AST 22 (`CDocEntry` 11 with `key` and `end` 8 in ast.cpp, `CDoc` 7, the field 1), `Program` 6, the parser 38 (`at_c_doc` 3, `parse_c_doc` 26, the misplaced check in `parse_attribute` 4, dispatch and declarations 5), `check_c_docs` 54 (the doc comment 4, lookup of the three entry forms 22, the optional rule 6, errors 14, recording 8), the index 64 (`c_doc_statements` 22, the shape fields 14, `documented_place` 16, the `write_index` loop 12), query 18. About 202. `editors/`: `FIELDS` 1, the reader 5, `docTextOf` 5, `hoverAt` 6, `itemsFrom` 3: 20. `gen_api.py`: `FIELDS` and parsing 5, `FileData` 1, `select` 18, `layout_faults` and `ITEM` 8, `c_doc_faults` 28, the call 4: 64.
