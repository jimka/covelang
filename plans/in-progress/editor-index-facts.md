---
depends-on: [c-declaration-records, macro-definitions, ast-structure, exact-bindings, unknown-reasons, driver-process-facts]
budget: "src/: at most 300 code lines of net growth, about 450 with comments and blank lines; editors/: no net growth"
---

# Editor Index Facts — Implementation Plan

## Overview

The editor and `cove query` read the index of `cove check --index` (docs/build.md, The editor index), but the index leaves out facts the compiler holds, so they parse the source text again with regular expressions and scanners of their own, and guess:

- **Import statements.** [editors/vscode/imports.js:16](../editors/vscode/imports.js#L16) reads them with ASCII-only patterns, so `import geo { größe };` gives the hint `'gr' is listed but never used`, and a statement with a comment inside gets no fix. [editors/vscode/module.js:22](../editors/vscode/module.js#L22) finds only an import whose path starts its line, so a module move misses the second import of `import a; import b;`.
- **Doc comments.** Three scanners with different rules: `commentOf` and `splitComment` in [editors/vscode/index.js:599](../editors/vscode/index.js#L599), `code_of` and `doc_start` in [src/sema/query.cpp:239](../src/sema/query.cpp#L239) and [:592](../src/sema/query.cpp#L592). `int n = 1'000; // count` breaks the first two, which take `'` for a quote.
- **Argument lists.** Change Signature finds argument and parameter lists, `self` and side effects by scanning ([editors/vscode/signature.js:172](../editors/vscode/signature.js#L172), [:41](../editors/vscode/signature.js#L41)). With `#define NEXT_ID next_id()`, removing the parameter whose argument is `NEXT_ID` drops the call without a note, while `(int)x` and `sizeof(x)` get false notes.
- **`[[export]]`.** The note that C callers keep the old parameters comes from a text match ([signature.js:403](../editors/vscode/signature.js#L403)), so `[[nodiscard, export("area")]]` gets none.
- **C or Cove.** Completion, hover and `cove query` tell a C declaration by its file not ending in `.cove` ([editors/vscode/completion.js:208](../editors/vscode/completion.js#L208), [query.cpp:498](../src/sema/query.cpp#L498)). So for a script `tool` without the extension, `cove query def twice tool` prints the declaration twice. Qualifiers match path segments, so `source::geo::twice` names `twice` and a script's module name does not ([query.cpp:399](../src/sema/query.cpp#L399)).
- **What a file sees.** Ctrl+Space never offers the file's own `#define`s or the names of its own `#include`s, which no line of the index gives ([completion.js:208](../editors/vscode/completion.js#L208)).
- **Callability and macro arguments.** `callers fps` for `int (*fps[2])(int)` called as `fps[0](n)` answers `(none)`, and so does `callers pp` for `int (**pp)(int)` called as `(*pp)(1)` ([src/sema/index.cpp:891](../src/sema/index.cpp#L891), [:908](../src/sema/index.cpp#L908)). A name in a macro's argument always gets the access `macro`, "not known", although the compiler asks libclang about that very call. `callees` and outgoing calls leave out the functions a body passes on, as `compare` to `qsort`.
- **Smaller guesses.** A file's own `#define` is placed by searching its line for `define` ([index.cpp:1148](../src/sema/index.cpp#L1148)). An included header whose name does not end in `.h` starts no check and is not sent unsaved ([editors/vscode/check.js:51](../editors/vscode/check.js#L51)). Refactoring checks compare errors by message only, so one old error hides any number of new ones with the same text ([editors/vscode/refactor.js:205](../editors/vscode/refactor.js#L205)).

This plan has the compiler write each of these facts once, as index lines, and the readers read them. The lexer records comments and each directive's name place. The parser records the places of import statements and of the brackets and commas of argument and parameter lists. The header reader records C doc comments, and the macro questions record how an expansion uses each argument. The index writes `importstmt`, `importentry`, `exported`, `doc`, `cdecl`, `module`, `list`, `item` and `csee` lines. The extension's import, doc-comment, argument-list and extension-test parsers, and query.cpp's comment scanners, go.

**Size budget (hard):** `src/` grows by at most **300 code lines** net, about **450** with comments and blank lines, by `## Verification`'s formula; the estimate is about 280.[^budget] `editors/` does not grow (estimate −60). It is a restructuring: `code_of`, `doc_start`, `own_macro_target`'s search, `commentOf`, `splitComment`, `CODE`, `statementAt`, `importsOf`'s pattern, `SIDE_EFFECT` and the source-text uses of `listAt` go. Tests and documents are not counted.

---

## Architecture Decisions

### The compiler writes each fact once as an index line, and readers read it

Every fact below is recorded where a stage already finds it (the lexer, the parser, the header reader, a macro question) and written by `Indexer` as a line of its own kind. The extension and query.cpp read the line, and no reader parses source text for structure. The precedent is the `span`, `callable` and `unused` lines: the parser's `Decl::signature_end`, the checker's types and the unused-import finder give a fact, `Indexer` writes it ([src/sema/index.cpp:730](../src/sema/index.cpp#L730), [:908](../src/sema/index.cpp#L908), [:154](../src/sema/index.cpp#L154)), and both readers read it.[^precedent] A record keeps its twelve fields; each new fact is a new kind of line, so no existing line changes shape.[^new-kinds]

The new lines, all in the sorted section after the names (docs/build.md), with ends given as the column after the last byte:

| Kind | Fields | Holds |
|---|---|---|
| `importstmt` | 18 | the file; the statement's first token, `export` or `import`; its path's start and end; the end of what stands before `{`, the alias or else the path; `{` and `}`, `0 0` without a list; `;`; the path joined by `::`; the name it binds. An `import c` line has `0 0` for the path, the head end and an empty path and name |
| `importentry` | 9 | the file; its statement's first token; the entry's start and end, its alias included; its name as written before `as`, or `*` |
| `exported` | 5 | the place of a function's or variable's declaration that has `[[export]]`; its C name |
| `doc` | 8 | a declaration's place; its doc comment's start and end |
| `cdecl` | 4 | the place of a C declaration a line targets: a header's, or a file's own `#define` |
| `module` | 3 | a module's file and its name, `geo`, `std::io` |
| `list` | 10 | the file; the place of a callee's or a declared function's name; its `(` and `)`; `1` when the first argument is the receiver, `Tr::m(p)`; `1` when a `//` comment is inside |
| `item` | 10 | the file; the list's name place; the item's number from 0; its start, after the `(` or `,` before it, and its end, the `,` or `)` after it; its effect: `none`, `effect` or `macro` for an argument, empty for a parameter |
| `csee` | 9 | the file; a C name its own preprocessor lines bring; its kind; its declaration's place; the line after which it is in effect, `0` from the top; the line where an own line ends it, `0` for none |

For `import geometrie::größe { Fläche as F, Punkt };` on line 1 (`ö`, `ß` and `ä` take two bytes each):

```text
importstmt|main.cove|1|1|1|8|1|26|1|26|1|27|1|49|1|50|geometrie::größe|größe
importentry|main.cove|1|1|1|29|1|41|Fläche
importentry|main.cove|1|1|1|43|1|48|Punkt
```

### Import statements are edited from their places

The parser records the `{`, `}` and `;` of each import (`Import::list_open`, `list_close`, `end`); the other places are there already. imports.js finds each `unused` finding's statement by its first token, the place the `unused` line already gives, and computes the removals of the decided table (unchanged) from the entries' places:

| Removing | Span |
|---|---|
| an entry before the last kept one | from its start to the next entry's start |
| the entries after the last kept one | from the end of the last kept one to the end of the last entry, so a trailing comma stays |
| every entry | from the head end to the `}` |
| the whole import | its lines, or the statement and the blanks after it, as `wholeRemoval` decides today |

A finding is shown only while every line of its statement maps to the document with one shift (`lineMapping`), so a statement edited since the check shows nothing until the next one. A comment inside a statement no longer stops the fix: it goes with the entry or list it stands in. module.js reads the path, its places and the binding from `importstmt`, and tells a module name in an import from one before `::` by whether its record lies inside a statement. `importFor` inserts after the line of the last statement's `;`.

### Doc comments follow one rule, in the compiler, for Cove and C

The lexer records every comment of a module's file (`Module::comments`), with whether it is a `//` comment and whether only blanks stand before it on its first line and after it on its last. The header reader records the same of each header file from libclang's tokens, which include comments (`clang_tokenize`, checked with libclang 18). One function, `doc_comment`, applies the rule docs/editors.md states, which the extension applied until now:

1. a comment that starts and ends on the signature's last line, with code before it and nothing after it;
2. else the comment that ends on the line above the declaration's first line, alone on its lines, and for a `//` comment, the run of `//` comments alone on the lines directly above it.

| Lines | Doc of the declaration on the last line |
|---|---|
| `// Counts.` / `// Twice.` / `int count = 0;` | lines 1 to 2 |
| `int n = 1'000; // thousand` | `// thousand`, columns 16 to 27 |
| `int x; /* c */` / `int y;` | none for `y`: the comment does not stand alone on its line |
| `/** a */ /** b */` / `int z;` | none: `/** b */` has a comment before it |

The index writes a `doc` line for each Cove declaration it writes a `top` or `decl` record for, from its `span` lines (its own line without one), and for a file's own `#define` from the directive's lines. A C declaration's doc range is computed when the headers are read, kept on `CName::doc` and `CPlace::doc` and in the header cache, and written where the index names the declaration.[^c-docs]

A declaration is shown, in hover, completion and `cove query`, from its first line to its signature's last, cut where a doc comment on that last line starts. Comments inside the lines are shown as written.[^inner-comments]

### Argument and parameter lists carry their brackets, commas and effects

The parser records the commas of a call's argument list (`Expr::commas`, with `Expr::close` for its `)`; the `(` is the call's `loc`) and of a function type's parameter list (`Type::commas`; `loc` and `end_loc` are its brackets). The index writes a `list` line and an `item` line per argument or parameter:

- for each call whose callee, after parentheses, each `*` and each subscript's array or pointer operand, names a function or method of a module in the source root;
- for each declaration, in a module of the source root, whose own type is a function type: a function, an impl's function or a trait's.[^source-root]

An argument's effect comes from its checked expression:

| Argument | Effect | Why |
|---|---|---|
| `next_id()`, `n = 2`, `i++`, `v` with `volatile int v` | `effect` | a call, a store or a volatile read |
| `NEXT_ID`, with `#define NEXT_ID next_id()` | `macro` | a macro whose expansion Cove does not read |
| `(int)x`, `sizeof(x)`, `p->n` | `none` | `sizeof`, `alignof`, `typeof` and a type name are not evaluated |

A `_Generic` counts its selected association (`unknown-reasons`' `Expr::selected`), or all of them while none is selected. signature.js takes lists, items, the receiver and the effects from these lines and rewrites the original text in one pass, inner lists first, with no second scan. `listAt` stays for the input box, which is the user's text, not the source.

### Each target says whether it is C, and each module its name

`Indexer::c_place_target` is the one function that turns a C place into a target: a header declaration's (`c_target`), a C member's (`field_target`), a C tag's (`tag_target`) and a file's own `#define` (`own_macro_target`). It writes a `cdecl` line for that place. A `module` line gives each module's name. The readers test `cdecl` where they tested `.cove`, and query.cpp matches a qualifier against the module's name, then the container, then the name:

| Subject | Before | After |
|---|---|---|
| `geo::twice` | `twice` of source/geo.cove | the same |
| `source::geo::twice` | `twice` of source/geo.cove | nothing: no module is named `source::geo` |
| `def twice tool`, a script `tool` | the declaration twice | once |

A subject's file is judged when a build read it, a module's or a header's, so `loaded` no longer tests the extension. Hover still shows a declaration in a Cove file's language and its doc as Markdown, by the file being a module's (`scope` lines), and C ones as C and plain text.

### `csee` lines give the C names a file's own preprocessor lines bring, line by line

The index writes a `csee` line for each definition `macro-definitions` records after an own line (`Context::own_macros[d]`), ended by the next own line that removes or replaces it (`own_removed`, `own_macros`), and for each typedef and value of `c_visible` that an own `#include` brings (`CName::directive`). A hoisted line counts from the top (`Module::directive_hoisted`, `from` 0); a definition a hoisted line ends is never in effect in the code and gets no line. Completion offers a `csee` name on the lines after `from` and before `until`, ranked with the C names.

```cove
import std::libc::io;    // line 1
#define EARLY 1          // line 2: hoisted
int f(void) {
#define LATE 2           // line 4: in place
    return EARLY + LATE; // line 5: both offered
}
#undef LATE              // line 7
int g(void) { return EARLY; } // line 8: EARLY only
```

```text
csee|main.cove|EARLY|macro|main.cove|2|9|0|0
csee|main.cove|LATE|macro|main.cove|4|9|4|7
```

### What can be called is decided by its type through arrays and pointers

A `callable` line is written for a value whose type reaches a function through any number of arrays and pointers, so `int (*fps[2])(int)` and `int (**pp)(int)` get one. The callee of a call is found after parentheses, each `*` and each subscript's array or pointer operand, so `fps` in `fps[0](n)` and `pp` in `(*pp)(1)` are `call`s. `cove query callers fps` then lists those calls. `callees` and the call hierarchy's outgoing calls also list the functions and callable values a body takes the address of, passes to a macro or reads, each with what it cannot follow, as `callers` already words it.

### A macro argument's access is read from the call's question

`exact-bindings` keeps each checked function-like macro call's libclang answer on the call (`Expr::macro_answer`), and writes each argument with a known type as a stand-in, `(*(__cove_arg_<n> *)0)`. The header reader now also reads, from the question's probe, how the expansion uses each stand-in, into `MacroAnswer::accesses`, one letter per argument.[^accesses] It walks up from the stand-in through parentheses, implicit conversions, each `*` and each subscript of which it is the array operand:

| Expansion, the argument `n` or `f` | Context reached | Access |
|---|---|---|
| `#define SET(a, v) ((a) = (v))` | left of `=`, or a compound assignment, `++`, `--`, with no `*` or subscript passed | `write` |
| `#define CALL(f) (f)(1)` | a call's callee | `call` |
| `#define ADDR(x) (&(x))` | operand of `&`, with no `*` or subscript passed | `address` |
| `#define READ(x) ((x) + 1)` | anything else | `read` |

Several uses take the first of `write`, `call`, `address`, `read`. The index applies an argument's access as the expression's own rules would at that place: a `call` marks the callee of the argument, a `write` or `address` the argument, a `read` nothing. An argument keeps `macro`, "what the expansion does with it is not known", when the question gives no access: it has no stand-in (a C name written as written, or a value of unknown type), its stand-in does not appear, or C reports an error in the question. Phase 4's roles decide first: an argument C looks up as a type, a member or not at all is no value use.

### The lexer records the name place of each directive

`lex_directive` records the place of the word after the directive's own name, skipping blanks and comments, in `Module::directive_names`, beside `directive_lines`. `own_macro_target` reads it, so `#  define  WIDE 3` and `#/* x */define NARROW 1` are placed at the macro's name.

### The small editor facts

- check.js treats a document as a header when an index lists its file (`readersOf(file).length > 0`), and sends every unsaved `file` document to `--unsaved`, so an included `.inc`, `.hpp` or extensionless header checks again and is read as typed.
- `newErrors` compares, per file, the multiset of normalized messages: each current diagnostic answers one error of the proposed check, and the rest are new.

---

## Public API

```cpp
// src/support/source.h
/** A range of a file: its first line and column and its last line and the column after its last byte; 0 for none. */
struct TextRange {
    uint32_t line = 0, col = 0, end_line = 0, end_col = 0;
};

/** A comment: its range, whether it starts with `//`, whether only blanks stand before it and after it on its lines. */
struct Comment {
    TextRange range;
    bool line_comment = false;
    bool alone_before = false;
    bool alone_after = false;
};

/** The doc comment of the declaration from line `first` to `signature` (docs/editors.md); a 0 line for none. */
TextRange doc_comment(std::span<const Comment> comments, uint32_t first, uint32_t signature);

// src/lex/lexer.h
/** What tokenize records beside the tokens: every comment, and each directive's name place, in order. */
struct LexRecords {
    std::vector<Comment> comments;
    std::vector<Loc> directive_names;  // one per Directive token; no file when it has no second word
};
std::vector<Token> tokenize(const SourceFile &file, uint32_t start_offset, LexRecords *records = nullptr);

// src/program.h (Module)
std::vector<Comment> comments;      // every comment of its file after its import section (lex_module)
std::vector<Loc> directive_names;   // beside directive_lines: the macro name of a `#define`, as the lexer read it

// src/modules/imports.h (Import)
Loc list_open, list_close, end;     // its `{` and `}` (no file without a list) and its `;`

// src/parse/ast.h
struct Expr { /* ... */ std::vector<Loc> commas; Loc close; };  // a call's argument commas and its `)`
struct Type { /* ... */ std::vector<Loc> commas; };             // a function type's parameter commas

// src/sema/types.h (CPlace), src/sema/c_headers.h (CName)
TextRange doc;                      // the doc comment of the C declaration, member or tag (doc_comment)

// src/sema/c_headers.h (MacroAnswer)
/** Per argument with a stand-in, how the expansion uses it: `w`, `c`, `a` or `r`; `?` when it cannot tell. */
std::string accesses;
```

---

## Internal Structure

`doc_comment`, in support/source.cpp:

```cpp
TextRange doc_comment(std::span<const Comment> comments, uint32_t first, uint32_t signature) {
    for (const Comment &c : comments) {  // 1: a trailing comment on the signature's last line
        if (c.range.line == signature && c.range.end_line == signature && c.alone_after && !c.alone_before) {
            return c.range;
        }
    }
    auto above = std::ranges::find_if(comments, [&](const Comment &c) {
        return c.range.end_line + 1 == first && c.alone_before && c.alone_after;
    });
    // 2: none, or the comment above, widened up through a run of `//` comments alone on consecutive lines
    ...
}
```

The header reader's comments of a file, once per file and read:

```text
comments_of(file): tokenize the whole file (clang_getRange of offsets 0 and its size), keep each CXToken_Comment's
  spelling extent as a TextRange, and set its flags from clang_getFileContents' bytes before and after it on its lines
documented(cursor, signature): doc_comment(comments_of(cursor's file), the extent's first line, signature)
```

`documented` is called with the extent's last line for a `CName` and a member, and with the name's line for a tag's definition, as the index's Cove spans do.

The argument effect, in index.cpp:

```text
effect_of(e, addressed = false):
  a call of a function-like macro                        -> macro, after its arguments' effects
  a call, an assignment, ++ or --                         -> effect
  a Name or Member of a volatile type, not addressed      -> effect
  sizeof, alignof, typeof, a type name                    -> none
  a Name bound to a macro                                 -> macro
  else the strongest of its operands (lhs with addressed = op is "&"), rhs, cond, args, init, the selected
  association: effect over macro over none
```

The access reader, in c_headers.cpp `read_answer`, over the `__cove_value__` and `__cove_stmt__` probes when `problem` is empty:

```text
visit(cursor, stack): if cursor is a UnaryOperator `*` whose first child is a CStyleCastExpr of type `__cove_arg_<n> *`:
    node = cursor; passed = false
    while the parent is a ParenExpr, an UnexposedExpr, a `*` UnaryOperator, or an ArraySubscriptExpr whose first child
        is node: passed |= the parent is a `*` or a subscript; node = parent
    access = callee of a CallExpr (its first child is node) -> c
           ; passed                                         -> r
           ; `&` -> a ; ++ or -- -> w ; first child of `=` or of a CompoundAssignOperator -> w ; else r
    accesses[n] = the first of w, c, a, r among accesses[n] and access
  recurse with cursor pushed
```

signature.js `rewriteFile`, from the index's lists, with offsets into the file's text now:

```text
lists sorted by `open`, last first; edits = []
for each list: texts = each item's original text, with the edits that lie inside it applied, trimmed
               text = rewrite(texts).join(', ')
               if text differs from the original item texts joined:
                   refuse when the list's `//` flag is set; drop the edits inside it; add { open + 1, close, text }
```

`csee`, in index.cpp:

```text
from(d) = directive_hoisted[d] ? 0 : directive_lines[d].second
for each typedef and value of c_visible with directive != 0: csee from(directive - 1), until 0
open = {}
for each own line d: at = from(d)
    for each name in own_removed[d] and in own_macros[d]: if open[name]: write it with until = at, unless at == 0
    for each record in own_macros[d]: open[name] = (record, at)
write each still open with until 0
```

---

## Ordered Implementation Steps

1. **Comments and the doc rule.** In [src/support/source.h](../src/support/source.h) add `TextRange`, `Comment` and `doc_comment`, and implement `doc_comment` in source.cpp as in `## Internal Structure`. Check: it compiles, `grep -n doc_comment src/support/source.h` finds one declaration.
2. **The lexer's records.** In [src/lex/lexer.h](../src/lex/lexer.h) add `LexRecords`, a `LexRecords *_records` member set by a constructor parameter, and the `tokenize` parameter. In [lexer.cpp:159](../src/lex/lexer.cpp#L159) `skip_comment_or_continuation` records each comment with its flags, from `_text` before its start and after its end. In `lex_directive` ([lexer.cpp:196](../src/lex/lexer.cpp#L196)), after the `#`, skip blanks and comments, the directive's word, blanks and comments again, and record the next identifier's place, else a `Loc{}`; then lex the rest as today. Check: `grep -n '_records' src/lex/lexer.cpp` shows the two recordings.
3. **The parser.** In [src/parse/parser.cpp:141](../src/parse/parser.cpp#L141) `lex_module` tokenizes from the end of the last import's `;` (`imports.back().end.offset + 1`, else 0) with a `LexRecords`, and moves `comments` and `directive_names` to the module; the tokens are the same, since only blanks and comments lie between.[^section-end] `drop_skipped_lines` (line 158) keeps `directive_names` beside `kept_lines`. Add the `Module` fields to [src/program.h:130](../src/program.h#L130). In [src/modules/imports.cpp](../src/modules/imports.cpp) set `list_open` in `parse_name_list`, `list_close` before its `expect("}")` and `end` before `parse_import`'s `expect(";")`. In [src/parse/parse_expr.cpp:294](../src/parse/parse_expr.cpp#L294) push each `,`'s place to `call->commas` and set `call->close` from `expect(")")`; in `parse_parameter_list` ([parse_decl.cpp:1275](../src/parse/parse_decl.cpp#L1275)) push each `,`'s place to `function->commas`. Check: `grep -n 'commas' src/parse/*.cpp` shows both.
4. **C doc comments.** Add `TextRange doc` to `CPlace` ([src/sema/types.h:46](../src/sema/types.h#L46)) and `CName`. In [src/sema/c_headers.cpp](../src/sema/c_headers.cpp) add `HeaderReader::comments_of` and `documented`, and call `documented` in `record` (after line 817, signature `c->last_line`), in `tag_of` for the definition (line 1122, signature its name's line) and in `collect_fields` for each member. Write each range as one cache word, `-` or `line:col:end_line:end_col` (`range_word`, `read_range_word`), before the file on the name line (line 1913), the field line (1885) and the tag `place` line (1876), and read it back at 1719, 1737 and 1667. Check: `test_c_header_cache.sh`'s new row (step 11).
5. **Macro argument accesses.** Add `MacroAnswer::accesses`. In `read_answer` ([c_headers.cpp:2035](../src/sema/c_headers.cpp#L2035)) size it to the probe call's argument count with `?`, and, when `problem` is empty, fill it by the access reader over the two probes. `encoded` and `decoded` write and read an `accesses <word>` line after `roles`, `-` for none. The stand-ins are numbered by the argument's index in `call->args`, which `exact-bindings`' `question_argument` must keep.
6. **Index: places, exports, modules, C marks.** In [src/sema/index.cpp](../src/sema/index.cpp):
    - `imports()` (line 552) writes an `importstmt` line per import and an `importentry` per listed name and `*`, from `Import`'s places; an entry's end is `binding_loc` plus the binding's bytes.
    - The `Decl` loop of `declarations()` (line 632) writes `exported` for a declaration with a symbol whose own or group attributes hold `export` (`find_attribute`), with `sym->c_name`.
    - `module()` keeps a `module` line.
    - Add `c_place_target(file, line, col, doc)`, which keeps a `cdecl` line and, for a range, a `doc` line. `c_target` (1125), `field_target` (963, now a member) for a C member, `tag_target` (82, now a member) for a C tag and `own_macro_target` (1148) call it. `own_macro_target` reads `_module->directive_names[directive]` and its search goes.
    Check: `grep -n 'find("define")' src/sema/index.cpp` finds nothing.
7. **Index: docs.** `declare()` (822) notes each declaration's place with its own line, and `span()` (730) with its first and signature lines, in `_docs`, a map from the target text to those two lines, the later call winning. After `labels()` in `module()`, write a `doc` line for each whose `doc_comment(_module->comments, …)` has a line. `own_macro_target` notes the directive's first and last lines the same way.
8. **Index: lists, effects, callability, accesses, csee.**
    - Add `effect_of` and write `list` and `item` lines as decided, from a call's `loc`, `commas` and `close` and from a declaration's `Type::loc`, `commas` and `end_loc`; the `//` flag from `_module->comments` between the brackets.
    - `callable_line` (908) follows `Array` and `Pointer` bases to a `Function`.
    - `callee_of` (891) passes each `*` and each `Index`'s operand whose type is an array or pointer.
    - In `accesses()` (842), each argument of a function-like macro call marks by `call.macro_answer->accesses[i]` as decided, `macro` for `?` or no answer.
    - Add `own_c_names()`, called in `module()`, which writes the `csee` lines.
9. **query.cpp.** In [src/sema/query.cpp](../src/sema/query.cpp):
    - `FIELDS` (41) gains `doc` 8, `cdecl` 4, `module` 3 and `header` 2, and `parse_index` fills `Index::docs` (place → `TextRange`), `cdecls`, `module_names` and `headers`.
    - `named` (399) builds the scope path from `module_names` instead of the file's path.
    - `find_subjects`' `in_c` (498) is `_index.cdecls.contains(r.target)`.
    - `loaded` (366) is "a module's file or a header".
    - `declaration` (422) cuts the signature's last line where its doc starts; delete `code_of`.
    - `show`'s first line is the doc's first line when it is above; delete `doc_start`.
    - `callees` (745) groups by callee and access and adds the address, macro and callable-read edges; `caller_line`'s wording moves to a shared `use_text(access, lines)`.
    Check: `grep -n 'code_of\|doc_start\|ends_with(".cove")' src/sema/query.cpp` finds nothing.
10. **The extension.**
    - index.js: `FIELDS` (line 27) gains the new kinds and `callable` 4; `parseIndex` reads them into `statements` (file → statements with their `entries`), `exporteds`, `docs`, `cdecls`, `lists` (name placeKey → `{ open, close, receiver, comment, items }`, items sorted by number), `csees` and `callables`. Delete `CODE`, `splitComment` and `commentOf`; add `docOf(index, target, lines)`, the comment's text with its markers taken off as `commentOf` takes them; `declarationOf` takes the doc range and cuts the last line there. Hover reads `docOf`, and shows the declaration as Cove and its doc as Markdown when `index.scopes.has(target.file)`, else as C and plain text.
    - completion.js: C names by `cdecls` (lines 156, 163, 208); `csee` names offered between their lines, mapped through `found.mapping`, left out while either line was edited; item docs by `docOf`.
    - imports.js: delete `IMPORT`, `ENTRY`, `bindingOf`, `nameOf` and `statementAt`; `findingsIn(statements, places, mapping)` and `removal` work from the places as decided; `showPause` and `importFor` read `statements`.
    - module.js: delete `NAME`, `IMPORT`, `IMPORT_LINE`; `importsOf(index, file)` reads `statements`, `aliased` when the binding differs from the path's last segment; a namespace record inside a statement is not a use before `::`.
    - signature.js: `planChange` takes each record's list from `lists`, refusing a declaration without one as today; old parameters and their names from the items and the parameter `decl` records inside them; `callItems` uses `receiver` and the items' effects, with the notes `which may have side effects` for `effect` and `which holds a macro whose expansion cove does not read, so it may have side effects` for `macro`; `rewriteFile` rewrites from the original items as `## Internal Structure` shows; the `[[export]]` note reads `exporteds`; `importing` tests the statements. Delete `SIDE_EFFECT` and the volatile `reads`.
    - navigation.js `outgoing` (274) adds the address, macro and callable-read edges with `UNFOLLOWED` texts, `read` added.
    - refactor.js `newErrors` (205) by multisets; check.js `isHeader` (51) and `held` (318) as decided.
    Check: `grep -n "commentOf\|splitComment\|SIDE_EFFECT\|\[\[export" editors/vscode/*.js`, `grep -n "endsWith('.cove')" editors/vscode/completion.js editors/vscode/index.js` and `grep -n "endsWith('.h')" editors/vscode/check.js` find nothing.
11. **Tests**, the rows of `## Expected Behaviour`, then the documents of `## Documentation Impact`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/support/source.h`, `src/support/source.cpp` |
| Modify | `src/lex/lexer.h`, `src/lex/lexer.cpp` |
| Modify | `src/parse/parser.cpp`, `src/parse/parse_expr.cpp`, `src/parse/parse_decl.cpp`, `src/parse/ast.h` |
| Modify | `src/modules/imports.h`, `src/modules/imports.cpp`, `src/program.h` |
| Modify | `src/sema/types.h`, `src/sema/c_headers.h`, `src/sema/c_headers.cpp` |
| Modify | `src/sema/index.cpp`, `src/sema/query.cpp` |
| Modify | `editors/vscode/index.js`, `completion.js`, `imports.js`, `module.js`, `signature.js`, `navigation.js`, `refactor.js`, `check.js` |
| Modify | `tests/project/test_index.sh`, `test_query.sh`, `test_vscode.sh`, `test_c_header_cache.sh` |
| Modify | `docs/build.md`, `docs/editors.md`, `ARCHITECTURE.md`, `CLAUDE.md` |
| Modify | `.agents/ssot/editor-index.md`, `editor-refactoring.md`, `agent-queries.md`, `unused-imports.md`, `editor-scope-completion.md` |

---

## Expected Behaviour

| # | Input | Result | Test |
|---|---|---|---|
| 1 | `import geometrie::größe { Fläche as F, Punkt };` | the `importstmt` and `importentry` lines of the decision | project (`test_index.sh`) |
| 2 | `import a; import b;` on line 2 | two `importstmt` lines, starts at columns 1 and 11, `;` at 9 and 19 | project |
| 3 | `Fläche` unused | hint `'Fläche' is listed but never used` over columns 29 to 41; the fix leaves `{ Punkt }` | unit (`test_vscode.sh`) |
| 4 | `import shapes {` / `    Area, // the area` / `    Point` / `};`, `Area` unused | a hint and a fix, which removes `Area, // the area` and the blanks up to `Point` | unit |
| 5 | moving module `b` with `import a; import b;` on one line | the second path is edited | unit |
| 6 | `[[nodiscard, export("area")]] int area_of(…)` | `exported` line `area`; Change Signature notes it | project and unit |
| 7 | the doc table's four rows | their `doc` lines, none for `y` and `z` | project |
| 8 | `source/calc.h`: `/* Doubles x. */` / `int twice(int x); // the twice` | `doc` at `// the twice`; hover shows `int twice(int x);` and `the twice` | project, unit |
| 9 | the same from the header cache | the same `doc` line | project (`test_c_header_cache.sh`) |
| 10 | `take(NEXT_ID, (int)x)`, `take(sizeof(x), next_id())`, `take(v, 1)` with `volatile int v` | items `macro`, `none`; `none`, `effect`; `effect`, `none` | project |
| 11 | removing `take`'s first parameter at row 10's calls | notes for `NEXT_ID` (macro wording) and `v`; none for `sizeof(x)` | unit |
| 12 | `shapes::Area::area(p)` | its `list` line has receiver `1` | project |
| 13 | a call `f(a, // c` / `b)` whose list changes | refused: the list holds a `//` comment | unit |
| 14 | `int (*fps[2])(int)`, `int (**pp)(int)`, `fps[0](n)`, `(*pp)(1)` | `callable` lines for both, access `call` at both uses; `callers fps` lists the call | project, `test_query.sh` |
| 15 | `SET(n, 2); CALL(twice); int *q = ADDR(n); int m = READ(n); CALL(abs);` | accesses `write`, `call`, `address`, `read`, and `macro` for the C name `abs` | project |
| 16 | `#define BAD(x) (x)->nope`, `BAD(n)` with `int n` | `macro`: C reports an error | project |
| 17 | rows 15 and 16 again from the answers cache | the same | project (`test_c_header_cache.sh`) |
| 18 | the `csee` example | its two lines; completion at line 5 offers `EARLY` and `LATE`, at line 8 only `EARLY`, at line 3 only `EARLY` | project, unit |
| 19 | `#  define  WIDE 3` and `#/* x */define NARROW 1` | `use` targets at `WIDE`'s and `NARROW`'s columns | project |
| 20 | `def twice tool` for a script `tool` | one declaration line | `test_query.sh` |
| 21 | `def source::geo::twice` | `cove: error: no declaration named 'source::geo::twice' …` | `test_query.sh` |
| 22 | `def n` for `int n = 1'000; // thousand` | `…: variable n: int n = 1'000;` | `test_query.sh` |
| 23 | `callees sort_all`, which calls `qsort(v, n, sizeof *v, compare)` | a line `…: function compare: takes its address on line 7 (calls through that pointer are not followed)` | `test_query.sh` |
| 24 | an included `cfg.inc` edited | each target whose index lists it is checked, with its unsaved text | unit |
| 25 | two current errors `x` and a proposed check with three `x` in that file | one new error | unit |
| 26 | every declaration of std | a `doc` line each (the existing std check, by `docs`) | unit |
| 27 | existing rows of `test_index.sh`, `test_query.sh` and `test_vscode.sh` that do not involve these lines | unchanged | all |

---

## Verification

- `make` builds with clang-tidy as the gate; `make test` through the guarded wrapper passes with the rows above.
- `grep -rn 'code_of\|doc_start' src/sema/query.cpp` and `grep -n "commentOf\|splitComment\|statementAt\|SIDE_EFFECT" editors/vscode/*.js` find nothing; `grep -n "endsWith('.cove')" editors/vscode/completion.js editors/vscode/index.js` finds nothing.
- `make vscode` packages the extension; `test_vscode.sh` runs `check.js`.
- Size: `git diff -U0 BASE -- src/ | grep -E '^[+-]' | grep -vE '^(\+\+\+|---)' | grep -vE '^[+-]\s*($|//|/\*|\*)'`, with `BASE` the commit this plan's implementation starts from, lists the counted lines; the `+` lines minus the `-` lines stay at or below 300, and all `+` minus all `-` lines near 450. The same for `editors/` stays at or below 0.

---

## Documentation Impact

- `docs/build.md`, The editor index:
    - the nine new kinds, each with its paragraph and an example, in the list of sorted kinds;
    - the access table: the macro row says the expansion's use as libclang reads the call, `macro` only where Cove cannot tell and why; the callee row says each `*` and each subscript's array or pointer operand;
    - `callable`: through any arrays and pointers;
    - `span`: a doc comment is the `doc` line's, no longer looked for by the editor;
    - Queries: the qualifier row names the module's name (`geo`, `std::io`); `def` and `show` use the `doc` lines; `callees` lists address, macro and value edges; the Limits line loses `source::geo::twice`.
- `docs/editors.md`: hover's doc comment comes from the index by the same rule; the unused-imports paragraph loses "an import with a comment inside it shows its hint but offers no fix"; Ctrl+Space offers the file's own `#define`s and own `#include` names on the lines they are in effect; the Change Signature limits (line 381) say lists and side effects come from the check, comments inside a changed list refuse a `//` only; the module-move limit (line 384) loses the path on another line.
- `ARCHITECTURE.md`: item 2 (`LexRecords`, `Module::comments`, `directive_names`, `Import`'s places, `commas`), item 6 (`comments_of`, `documented`, `CPlace::doc`, `MacroAnswer::accesses` and their cache lines), item 7's index paragraph and item 9 (the readers).
- `CLAUDE.md`: the std doc-comment line names `doc_comment` in `src/support/source.cpp` and the index's `doc` lines in place of `commentOf`.
- `.agents/ssot/editor-index.md`: plan choices of this plan; delete the gaps "a name nested inside a function-like macro call's argument has the access its expression has as written" and the doc comment scanner wording, keeping the rule's own limits.
- `.agents/ssot/editor-refactoring.md`: delete "argument lists are found by scanning the text", "side effects … judged from its text", "parameter names come from a rule on the text" and the module-move path gap.
- `.agents/ssot/agent-queries.md`: delete the path-segment gap; record module names and the `callees` edges as plan choices.
- `.agents/ssot/unused-imports.md`: delete "an import statement with a comment inside gets no fix".
- `.agents/ssot/editor-scope-completion.md`: record `csee` as a plan choice.

---

## Potential Challenges

- **Index size.** `doc`, `cdecl` and `csee` lines add a line per documented declaration and C target; `list` and `item` lines are written only for the source root's functions. Mitigation: std's calls get none, and the extension already reads the index once per check.
- **The header read tokenizes every header file with a recorded declaration.** Mitigation: once per file and read, and the cache keeps the ranges.
- **`exact-bindings` writes the stand-ins and `Expr::macro_answer`.** Mitigation: step 5 reads the cast's type spelling; if `exact-bindings` numbered stand-ins otherwise than by argument, the implementer keeps the argument index in the typedef's name.
- **`exactness-fixes` also edits `lex_directive`** (the quote fix of group 5). Mitigation: whichever lands second keeps both.
- **signature.js rewrites lists from the original text.** Mitigation: an outer list's items are read with the inner lists' edits applied, and an edit inside another is dropped for the outer one, which holds it, as today.

---

## Critical Files

- [src/sema/index.cpp](../src/sema/index.cpp): `imports` (552), `declarations` (599), `declare` (822), `accesses` (842), `callee_of` (891), `callable_line` (908), `c_target` (1125), `own_macro_target` (1148); `span` (730), the precedent.
- [src/sema/query.cpp](../src/sema/query.cpp): `parse_index`, `named`, `declaration`, `find_subjects`, `doc_start`, `callers`, `callees`.
- [src/lex/lexer.cpp](../src/lex/lexer.cpp): `skip_comment_or_continuation`, `lex_directive`, `tokenize`.
- [src/sema/c_headers.cpp](../src/sema/c_headers.cpp): `record`, `tag_of`, `collect_fields`, the cache lines, `read_answer`, `encoded`, `decoded`.
- [editors/vscode/imports.js](../editors/vscode/imports.js), [signature.js](../editors/vscode/signature.js), [index.js](../editors/vscode/index.js) (`parseIndex`, `commentOf`), [module.js](../editors/vscode/module.js).
- [plans/exact-bindings.md](exact-bindings.md) (stand-ins, `Expr::macro_answer`), [plans/macro-definitions.md](macro-definitions.md) (`own_macros`, `own_removed`, `directive_hoisted`), [plans/unknown-reasons.md](unknown-reasons.md) (`Expr::selected`).

---

## Non-Goals

- **A type or trait spelled before `::`** that a module move would shadow is still found by the text after its record (module.js `refuseClash`); the index gives qualifier segments as records, not as qualifiers.
- **Completion's type-parameter stops and argument counts** still read the declaration's line and the detail. They are not among this plan's facts.
- **Unused imports judged across both builds**, which `exact-bindings` named an editor concern: each build's `unused` lines are read as today. It is a question in the report.
- **A C name written as written in a macro's argument** keeps `macro`: B writes it as the generated C does, so no stand-in tells its uses apart from the expansion's own.
- **Comments inside a declaration's lines** are shown as written, including in `def`'s one line.

---

## Notes

[^budget]: Estimate by step, code lines counted by the formula: comments and the doc rule +30; the lexer +28; the parser, imports and AST +27; C doc comments +54; macro argument accesses +42; index places, exports, modules and C marks +30; docs +18; lists, effects, callability, accesses and `csee` +80, with −17 from `own_macro_target`'s search and the old macro marking; query.cpp +43 −57. About +350 −75. The extension: imports.js −40, module.js −15, signature.js −10, index.js −15, completion.js +8, navigation.js +8, refactor.js +6.

[^precedent]: Searched for how an editor fact reaches the readers: `span` from `Decl::signature_end`, `type` from the checked types, `callable` from a use's type, `unused` from the finder, `skip` from `Module::skipped`, `hidden` from `name_findings`. Each is computed by a stage, kept on the AST or the module, and written as a line of its own kind; the readers dispatch on the first field. The new lines follow them. Recording comments in the lexer follows `directive_lines`, which `lex_module` already derives from the lexer's tokens.

[^new-kinds]: Putting the export name or a C flag on the `top` and `use` records was considered. A record of another field count is skipped by every reader by the rule docs/build.md states, so the change would have to reach every reader and every test row of the twelve-field records at once; a line of its own kind leaves them as they are.

[^c-docs]: Computing a C declaration's doc comment at index time was rejected: with a header cache hit there is no libclang unit to read comments from, and Cove's own lexer reports an error on some valid C (digraphs, stray characters). libclang's `clang_Cursor_getCommentRange`, even with `-fparse-all-comments`, attaches only comments above a declaration (checked with libclang 18: `int twice(int x); // trailing` gets the comment above it), so the rule docs/editors.md states for both languages would differ for headers. Tokens with comments keep one rule.

[^inner-comments]: Cutting each line at a comment, as `code_of` and `splitComment` did, needs every comment's place. Only the doc comment's is written, which is the one a declaration's lines end in by rule 1, so the cut is exact for it; other comments inside a signature are part of its text as written.

[^source-root]: Change Signature edits only project files, and only a project function's calls are edited, so std's and other libraries' calls need no list. Writing them would add a line per argument of every std call to every index.

[^accesses]: Checked with libclang 18 by printing the cursors of a `__typeof__` probe: each stand-in is a `UnaryOperator` (dereference) over a `CStyleCastExpr` of type `__cove_arg_<n> *`, inside the expansion's own `ParenExpr`s; an assignment is a `BinaryOperator` with the stand-in's chain as its first child, `&` a `UnaryOperator` (address of), a call a `CallExpr` whose first child is an `UnexposedExpr` (the implicit conversion) over it; `clang_getCursorUnaryOperatorKind` and `clang_getCursorBinaryOperatorKind` give the operators. A new role-probe view with markers declared as variables was rejected: a marker needs a type, and with a wrong one the expansion is invalid and its references are lost, which is why role probes read diagnostics. The question already writes each argument with its real type.

[^section-end]: `body_offset` is the first token after the import section, so tokenizing from it skips a doc comment between the last import and the first declaration. The end of the last `;` lies between tokens too, and from 0 the lexer still skips a `#!` line.
