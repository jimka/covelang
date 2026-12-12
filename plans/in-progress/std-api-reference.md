---
depends-on: [docs-split-into-index-pages]
---

# API Reference Generated from the Index — Implementation Plan

## Overview

A new script, `tools/docs/gen_api.py`, writes an API reference for every library under `lib/` into `docs/api/`: one Markdown page per module and an index page, `docs/api/README.md`. It reads `cove check --index`, the index the VS Code extension reads, for a program that imports every module. Each public declaration gets an anchor, its signature as written, its doc comment and a link to its line on GitHub. The pages are committed. `make api-docs` writes them, and `make test` fails when they are stale, as it does for `lib/std/fmt/pow10.cove` ([tests/run.sh:488](tests/run.sh#L488)). The website lists the reference after the standard library guide.

The hand-written pages in `docs/std/` become the guide: their 55 tables that list declarations one by one are cut, about 10,760 of their 45,800 words. What a cut row says about one declaration beyond its doc comment moves into that doc comment in `lib/std`. To show signatures exactly, the compiler's `span` lines gain two columns, and enumerators and impl blocks get `span` lines too. Five doc comments get backticks so that they render as Markdown.

This plan runs after `feature/generated-c-compile-fixes` and `feature/docs-split-into-index-pages` have merged. Line numbers are of `d58f8e88`, the tip of the first. The split rewrites `mkdocs.yml`'s nav, the document globs of `tests/run.sh` and `tools/docs/prose_check.py`, and moves `docs/build.md`'s sections onto pages of their own. [Places to re-read on the split's tip](#places-to-re-read-on-the-splits-tip) lists what the implementer reads again there.

**Budget.**

- Compiler and index readers (`src/`, `editors/vscode/index.js`): at most 35 added or changed lines of code.
- `tools/docs/gen_api.py`: at most 340 lines of code, and 620 lines in all with docstrings, comments and blank lines.
- Wiring (`tests/run.sh`, `Makefile`, `Dockerfile`, `mkdocs.yml`): at most 45 added lines.
- `lib/std`: at most 600 added comment lines, and no line of code changed.
- `docs/std/`: the 55 tables listed under [Tables to cut](#tables-to-cut) removed (558 lines), and at most 60 lines added.

[Verification](#verification) gives the command that counts each.[^budget]

---

## Architecture Decisions

### The reference is generated from `cove check --index` and committed, with a staleness check

`gen_api.py` runs the cove it is given on a temporary project whose `source/main.cove` imports every module of `lib/`, and reads the index it prints. The precedent for that program is the doc-comment check of [tests/project/test_vscode.sh:1461](tests/project/test_vscode.sh#L1461), which builds the same "everything" project. The precedent for a committed, generated file that `make test` regenerates and compares is `tools/fmt/gen_pow10.py` ([tests/run.sh:488](tests/run.sh#L488)) and `tools/vscode/gen_grammar.py` ([tests/project/test_vscode.sh:11](tests/project/test_vscode.sh#L11)).[^why-index]

### The `span` line gives exact columns, and enumerators and impls get one

A `span` line has seven fields today. It gains two at its end: the column of the declaration's first token, and the column just after its signature's last token. This is a restructuring: the index gave a declaration's lines only, so a reader had to show whole lines. 185 of the 632 public declarations of std have a body on their signature's line, such as `size_t len() const { return self._len; }`.[^span-columns]

- The parser records the place after the last token of each signature: a declarator's (`Decl::signature_end`, now the place after the token), a struct, union or enum head's before its `{` (`TagDecl::signature_end`, new), an impl head's before its `{` (`ImplDecl::signature_end`, new) and an enumerator's after its value (`Enumerator::end`, new).
- An enumerator gets a `span` line at its name, from its name to the end of its value.
- An impl block gets a `span` line at its head's place, the place its `impl` line gives, from its `impl` keyword to its `{`. It records no doc comment.
- A C declaration's `span` line gets `0` and `0`: Cove does not keep libclang's columns.

The extension and `cove query` keep their line-based display. They only accept the new field count.

### Target files are never documented; their modules are documented from the file every other target uses

The reference documents a module from its own file, `group.cove`, never from a target file such as `group.x86_64.cove` (spec 2.7). `gen_api.py` runs one `cove check --index` for the program of every module. A module file that this index does not hold is the base file of a module whose target file the host uses. `gen_api.py` checks each such file on its own, as an entry file (`cove check --index lib/std/map/group.cove`), and takes that file's lines from that index. A place in a target file, such as a binding of `group` on x86-64, is read as the same name in the module's base file. So x86-64, AArch64 and RISC-V 64 hosts write the same pages.[^arch]

| Host | `std::map::group` loads | Lines for `lib/std/map/group.cove` come from |
| --- | --- | --- |
| x86-64 | `group.x86_64.cove` | `cove check --index lib/std/map/group.cove` |
| AArch64 | `group.aarch64.cove` | `cove check --index lib/std/map/group.cove` |
| RISC-V 64 | `group.cove` | the program's index |

Signatures and doc comments are quoted from the source by the index's places. The only spelling the generator takes from Cove's checker is an impl function's container, such as `unsigned long::Hash`, which is the same on every 64-bit Linux target.

A module with target files but no base file has nothing every host can document. `gen_api.py` stops with an error that names it. std has none.

### A package that cove cannot get stops the generator, and `make test` prints a SKIP line

The program imports every module, `std::text::simdutf` included. Where pkg-config cannot give a package that a module's `import c … pkg` line requires, cove reports `cannot get the flags of package '<name>'` and prints no index. `gen_api.py` then stops and prints cove's message. `make api-docs` fails with it. `make test` reports `SKIP api-docs:` with cove's message, as it does for simdutf's own tests ([tests/run.sh:298](tests/run.sh#L298)). The generator never writes pages without the module, so its output does not depend on what is installed.[^simdutf]

### One page per module under `docs/api/<root>/`, with explicit anchors

Module `<root>::a::b` is `docs/api/<root>/a/b.md`; `std::map::group::portable` is `docs/api/std/map/group/portable.md`. `docs/api/README.md` lists every module, grouped by root. Any directory `lib/<root>/` is a root, so a later `lib/ext/` needs no new tooling.

Each declaration's heading holds a raw HTML anchor, `<a id="…"></a>`, whose id comes from the heading's text by one function, `anchor`. `anchor` writes `::` as `.` and `*` as `ptr`, replaces each run of other characters that are not letters, digits, `_` or `.` with `-`, and trims `-` from both ends. Ids are case-sensitive. A later heading whose id is already used on its page gets `-2`, `-3` and so on.[^anchors]

| Declaration | Heading text | Id |
| --- | --- | --- |
| `struct List<T>` | `List` | `List` |
| `size_t len() const` in `impl<T> List<T>` | `List::len` | `List.len` |
| field `domain` of `struct Error` | `Error.domain` | `Error.domain` |
| `int compare(const Self *other) const` in `impl ops::Ord for Str` | `Str::Ord::compare` | `Str.Ord.compare` |
| `hash` in `impl Hash for const void *` | `const void *::Hash::hash` | `const-void-ptr.Hash.hash` |
| the impl block `impl<T: ops::Ord> Slice<T>` | `impl<T: ops::Ord> Slice<T>` | `impl-T-ops.Ord-Slice-T` |
| a second impl block with the same head in one file | its head | the first one's id with `-2` |
| enumerator `WRITE` and function `write` of `std::io` | `WRITE`, `write` | `WRITE`, `write` |

A module-level declaration's heading is its name. A field's is `<struct>.<field>`. A trait's function's is `<trait>::<name>`. An impl function's is `<container>::<name>`, its container as the index's twelfth field gives it. An impl block's heading is its head as written, from `impl` to before `{`, and its id is `impl-` followed by `anchor` of the head without `impl`.

### Which declarations are listed

The selection is the one the doc-comment check of [tests/project/test_vscode.sh:1489](tests/project/test_vscode.sh#L1489) uses: every `top` record, and every `decl` record of kind `property`, `method` or `function` that has a container. Of these, the reference leaves out internal names, by the rule of `.agents/ssot/std-internal-names.md`:

- a name that starts with `_`;
- a member of a type or trait whose name starts with `_`: any `::` segment of the container starts with `_`;
- a module-level declaration whose `export` line marks it static (its last field `1`).

A field whose `decl` record has no container, a member of an anonymous struct or union, belongs to the struct whose `span` holds its line. Every such field in std is internal today.

An impl block gets a heading when it holds a listed function, or no function at all. An impl function belongs to the impl whose `span` holds its line.

### Doc comments are Markdown, and a code span that names a declaration links to it

A doc comment's text is what hover shows: the `doc` line's range, each line without its comment markers and trimmed, as `docOf` in [editors/vscode/index.js:656](editors/vscode/index.js#L656) does. It is Markdown, as hover renders a Cove file's doc comment. A blank line in the comment starts a new paragraph.

A code span whose whole text is a name path, optionally followed by `()`, links to the declaration it names, looked up as the declaring file would look it up:

1. A span naming one of the declaration's own parameters, `self` or `Self` stays plain.
2. `name`: a field or inherent impl function of the declaration's own type or trait, then a name the declaring file declares or imports (its module's `export` lines and its `import` lines).
3. `a::b`: `a` as a module the file binds (`binding` lines), whose names are its `export` lines, then those of each module its `passes` lines name; else `a` as a type found by rule 2, and `b` its field or inherent impl function.
4. A span that is a module path of the reference, such as `std::mem::arena`, links to that module's page.

A span that names nothing the reference lists stays code, so a link never points at a guess.

| Doc comment of | Code span | Link |
| --- | --- | --- |
| `List::data_mut` | `` `data()` `` | `#List.data` |
| `List` | `` `mem::heap` `` | `../mem.md#heap` (`list.cove` binds `mem`) |
| `List::at` | `` `i < len()` `` | none: not a name path |
| `Str::Ord::compare` | `` `*other` `` | none |
| a function with a parameter `size` in an impl with a method `size()` | `` `size` `` | none: a parameter |

`gen_api.py` stops with the file and line of a listed doc comment that holds `<`, `>` or `*` outside a code span. `docs/std/README.md` already requires backticks there. An unescaped `<T>` would vanish from the page as an HTML tag. Five doc comments break the rule today and are fixed (step 4).

### What a cut table row says goes into a doc comment or stays in the guide, by one rule

A fact about one declaration goes into that declaration's doc comment: what it does or gives, its failure, the C function it calls, the asserts that check it, and its cost. Everything else stays in the guide: facts that compare declarations or hold for a whole module, passed-on names, examples, tables of behaviour such as growth or misuse, and notes lists.[^cut-rule]

A row naming two declarations gives each its part. A cost written as "as `data()`" stays relative, in a code span, which then links. "Must use" needs no text: a function's result is must-use unless its signature shows `[[discardable]]`, which the index page says once.

### The website lists the index page; module pages are reached from it

`mkdocs.yml` gets one nav entry, `API reference: api/README.md`, and `not_in_nav: /api/**`, so the module pages need no nav lines while `--strict` still fails on any other page missing from the nav. Module pages are reached from the index page and from the guides.[^nav]

### WRITING.md covers doc comments; prose_check does not read generated pages

Doc comments are now the reference's prose, so `WRITING.md`'s scope gains them, and text this plan writes into them follows its six rules. `tools/docs/prose_check.py` does not read `docs/api/`: a page there is fixed in `lib/`, never on the page. The longest listed doc comment is 117 words, under the 150-word limit.[^prose]

---

## Public API

### `cove check --index`: the `span` line

```text
span|<file>|<line>|<col>|<first line>|<signature's last line>|<last line>|<first column>|<signature end column>
```

Nine fields. The last two are new: the column of the declaration's first token on its first line, and the column after its signature's last token on its signature's last line. Both are `0` for a C declaration. Enumerators and impl blocks now have span lines too.

### `tools/docs/gen_api.py`

```text
gen_api.py COVE            writes docs/api/ from lib/, replacing what it holds
gen_api.py --check COVE    exits 1, naming each stale, missing or extra page, when docs/api/ is not what it would write
```

Exit status 0 when the pages are written or current, 1 otherwise. On a failed check of `lib/`, it prints cove's diagnostics and exits 1.

### `make api-docs`

Runs `python3 tools/docs/gen_api.py $(TARGET)`, with `PKG_CONFIG_PATH` set as `make test` sets it ([Makefile:117](Makefile#L117)). `make PROFILE=release api-docs` uses the release cove, which checks std in seconds rather than about 45.

---

## Internal Structure

### Compiler changes

```cpp
// parser_internal.h / parser.cpp: the place just after the last token consumed.
Loc Parser::previous_end_loc() const;   // previous_loc() with offset previous_end() and col + the token's length

// ast.h
struct TagDecl    { /* … */ Loc signature_end; };   // after the head's last token, before `{`
struct ImplDecl   { /* … */ Loc signature_end; };   // after the head's last token, before `{`
struct Enumerator { /* … */ Loc end; };             // after its value's last token, or its name's
// Decl::signature_end becomes the place after the declarator's last token (was: that token's place).

// index.cpp
void span(const Ident &name, const Loc &first, const Loc &signature_end, uint32_t last);
//   writes "span\t<place>\t<first.line>\t<signature_end.line>\t<last>\t<first.col>\t<signature_end.col>\n"
//   and records the doc range as today; impl blocks call a variant that records no doc range.
```

| Declaration | `first` | `signature_end` |
| --- | --- | --- |
| `Decl` ([index.cpp:761](src/sema/index.cpp#L761)) | `decl.group->loc` | `decl.signature_end` |
| named tag with a body ([index.cpp:705](src/sema/index.cpp#L705)) | `tag.loc` | `tag.signature_end` |
| trait ([index.cpp:723](src/sema/index.cpp#L723)) | `trait.loc` | the trait's name's place plus its length |
| parameter ([index.cpp:777](src/sema/index.cpp#L777)) | `param.loc` | the name's place plus its length |
| enumerator ([index.cpp:713](src/sema/index.cpp#L713), new) | its name's place | `value.end` |
| impl block (`impl_line`, [index.cpp:789](src/sema/index.cpp#L789), new) | `decl.loc` | `decl.signature_end`, keyed by the head's place as the `impl` line writes it |
| C declaration ([index.cpp:1512](src/sema/index.cpp#L1512)) | — | `0` and `0` appended |

Signatures the reference then shows:

| Source | Shown |
| --- | --- |
| `    size_t len() const { return self._len; }` | `size_t len() const` |
| `struct Cap4 { char n[4]; }      // …` | `struct Cap4`, and field `n`: `char n[4]` |
| `const Allocator heap = { nullptr, &heap_functions };` | `const Allocator heap` |
| `    [[discardable]] T remove(size_t i) {` | `[[discardable]] T remove(size_t i)` |
| `enum Origin { FROM_START = SEEK_SET, FROM_CURRENT = SEEK_CUR, FROM_END = SEEK_END }` | `FROM_START = SEEK_SET`, … one per enumerator |
| `impl<T: ops::Ord> Slice<T> {` | `impl<T: ops::Ord> Slice<T>` |

A signature over several lines keeps its line breaks. Each line after the first loses at most as much leading space as the first token's column minus one, as `declarationOf` dedents ([editors/vscode/index.js:643](editors/vscode/index.js#L643)).

### `gen_api.py` outline

Standard library only, with the license header, type annotations and docstrings of `~/.claude/CODE_CONVENTIONS.md`. One function per step:

1. `find_modules(lib)`: each `lib/<root>/**/<name>.cove` whose `<name>` holds no `.` is module `<root>::<dirs>::<name>`. Each `<name>.<arch>.cove` beside it is one of its target files. A module with target files but no base file stops the run.
2. `read_indexes(cove, modules)`: in a temporary directory, write `cove.project` (`[project]\nname = "everything"\n`) and `source/main.cove` (`import <path> as m<n>;` per module, then `int main() {\n    return 0;\n}\n`), and run `cove check --index` there. Then run `cove check --index <absolute base file>` for each module file the first index's `module` lines do not name. Every run gets `COVE_HOME=<repo>/lib`, so cove reads the repository's library, not an installed one. A run that exits non-zero stops the generator with cove's stderr.
3. `parse_index(text)`: keep `module`, `top`, `decl`, `span`, `doc`, `export`, `passes`, `exportstmt`, `impl`, `binding` and `import` lines by their first field and field count, as `docs/build.md` (The editor index) gives them. Every file path goes through `os.path.realpath`. Records of a file come from the first index that holds the file.
4. `canonical(place)`: a place in a target file `<dir>/<name>.<arch>.cove` becomes what the same name means in `<dir>/<name>.cove`'s module. A binding to a target file binds the base file.
5. `select(index, file)`: the entries of [Which declarations are listed](#which-declarations-are-listed), and the impl blocks, sorted by place.
6. `render_module(...)`: the page, as below. `render_index(...)`: the index page.
7. `main`: write `docs/api/` anew, or with `--check` compare the pages it would write with the files there.

### Page shape

```markdown
# std::list

<!-- Generated by tools/docs/gen_api.py from lib/. Run `make api-docs`; do not edit. -->

The public declarations of [lib/std/list.cove](https://github.com/jimka/covelang/blob/main/lib/std/list.cove), with their doc comments. The guide is [std::list](../../std/list.md).

It passes on:

```cove
export { size_t, Error, Slice };
```

## <a id="MIN_CAPACITY"></a>`MIN_CAPACITY`

```cove
MIN_CAPACITY = 4
```

push's capacity for an empty list, skipping 1 and 2; Rust's Vec starts at 4 too

[lib/std/list.cove:21](https://github.com/jimka/covelang/blob/main/lib/std/list.cove#L21)

## <a id="List"></a>`List`

```cove
struct List<T>
```

A growable array of T from an allocator. …

Impls: [`impl<T> List<T>`](#impl-T-List-T).

[lib/std/list.cove:66](https://github.com/jimka/covelang/blob/main/lib/std/list.cove#L66)

## <a id="impl-T-List-T"></a>`impl<T> List<T>`

[lib/std/list.cove:74](https://github.com/jimka/covelang/blob/main/lib/std/list.cove#L74)

### <a id="List.make"></a>`List::make`

```cove
static Self make(const Allocator *alloc)
```

An empty list that allocates from alloc.

[lib/std/list.cove:75](https://github.com/jimka/covelang/blob/main/lib/std/list.cove#L75)
```

- A module-level declaration and an impl block are `##`; a field, a trait's function and an impl function are `###`.
- The guide link names `docs/<root>/<first segment>.md`, when that file exists: `std::map::group::portable`'s guide is `docs/std/map.md`.
- "It passes on" quotes each export line, from its `exportstmt` line's `export` to its `;`, in one `cove` block. After the block, each export of a whole module links that module's page.
- A module with target files says so after the guide link: "On some targets a target file stands in for this file with the same names (spec 2.7):", then a link to each target file on GitHub.
- "Impls:" follows the doc comment of a struct, union, enum or trait that has impls. It links every shown impl whose `impl` line names this declaration as its type or its trait, in any module, sorted by page and line.
- The source link uses the line of the declaration's name. The URL base is `https://github.com/jimka/covelang/blob/main/`, the one the license header names.
- The index page holds a title, the generated-file comment, two short paragraphs (what the reference is; must-use and `[[discardable]]`; internal names left out, linking `../std/README.md#rules-for-every-module`), then for each root a `## <root>` heading, a link to `docs/<root>/README.md` when it exists, and one list item per module linking its page.
- The generated text uses no link into `docs/spec.md`, `docs/build.md` or the other documents the split moves.

### Tables to cut

Line ranges at `d58f8e88`. `docs/std/` is not touched by the split.

| Page | Tables (first line to last) |
| --- | --- |
| `bench.md` | 78–84 |
| `bitset.md` | 64–71, 76–95 |
| `deque.md` | 95–100, 106–126 |
| `error.md` | 90–104, 106–109, 113–116 |
| `fmt.md` | 48–61, 108–118, 133–138, 273–278, 330–336 |
| `fs.md` | 11–14 |
| `hash.md` | 50–55, 61–71 |
| `heap.md` | 168–179, 188–202 |
| `io.md` | 37–48, 50–57, 76–93, 297–305 |
| `list.md` | 94–100, 107–133, 314–318, 335–347 |
| `map.md` | 102–107, 116–132, 202–209 |
| `mem.md` | 81–89, 91–108, 145–151, 155–159 |
| `ordered.md` | 72–78, 86–102 |
| `pool.md` | 94–98, 105–116 |
| `set.md` | 53–56, 63–76 |
| `slice.md` | 63–66, 71–78 |
| `sort.md` | 131–150 |
| `string.md` | 49–59, 65–68, 72–85, 103–117, 210–228, 279–282 |
| `test.md` | 69–77, 81–88 |
| `text.md` | 46–49, 51–56, 116–120, 122–136, 161–167 |

Each is a table whose first column is `Name`, `Method` or `Function` and whose rows describe declarations. Tables of C names, modules or behaviour stay, such as `types.md`'s `Names | From`, `libc.md`'s `Module | Headers` and `list.md`'s growth table at 137–145.

Each cut table becomes one sentence where it stood, in WRITING.md's style, for example: "[The `std::list` reference](../api/std/list.md) gives each declaration with what it does and costs." A row about passed-on names becomes part of that sentence, unless the page's prose already says it. A paragraph that introduced the table, such as "Methods of `List<T>` and `SmallList<T, C>`. They are generic, …" in `list.md`, keeps its text where it holds facts for several declarations.

### Places to re-read on the split's tip

- `mkdocs.yml`: the nav, to add the `API reference` entry after the standard library section, and its `not_in_nav`.
- `tests/run.sh`: the document loop and its glob (main: `README.md docs/*.md docs/std/*.md` at [tests/run.sh:604](tests/run.sh#L604)). A `docs/*/*.md` glob takes in `docs/api/README.md`, which passes the fence check; `docs/api/<root>/*.md` stays out.
- `tools/docs/prose_check.py`: `DOCUMENTS` ([prose_check.py:24](tools/docs/prose_check.py#L24)). If the split's glob takes in `docs/api/`, exclude that directory.
- `docs/build.md`'s pages: the editor index section's `span` paragraph (main: [docs/build.md:361](docs/build.md#L361)) and the Packages paragraph on `make test` and simdutf (main: [docs/build.md:141](docs/build.md#L141)).
- `CLAUDE.md`'s document list, `WRITING.md` and `.agents/ssot/docs-writing.md`, which the split edits.

---

## Ordered Implementation Steps

1. **Parser: signature ends.** In [src/parse/parser_internal.h:139](src/parse/parser_internal.h#L139) and [src/parse/parser.cpp:362](src/parse/parser.cpp#L362), add `Loc previous_end_loc() const`. In [src/parse/ast.h](src/parse/ast.h), add `TagDecl::signature_end` (after `body_end`, line 382), `ImplDecl::signature_end` (struct at line 515), `Enumerator::end` (struct at line 360), each with a doc comment, and change `Decl::signature_end`'s comment (line 405) to "the place after the declarator's last token". In [src/parse/parse_decl.cpp](src/parse/parse_decl.cpp): line 368 becomes `decl->signature_end = previous_end_loc();`; before `expect("{", "to open the impl block")` at line 559, `impl->signature_end = previous_end_loc();`; inside `if (at("{"))` at line 1049, `tag->signature_end = previous_end_loc();`; in `parse_enum_body`, after the `if (accept("="))` block at line 1172, `enumerator.end = previous_end_loc();` through `tag->enumerators.back()`. Check: `make` builds.
2. **Index: span columns.** In [src/sema/index.cpp](src/sema/index.cpp), change `span` (line 850) as [Compiler changes](#compiler-changes) shows, update its four callers, add the enumerator span in the loop at line 713 and the impl span in `impl_line` (line 789), and append `\t0\t0` to the C span at line 1512. Change the `span` count to 9 in [src/sema/query.cpp:43](src/sema/query.cpp#L43) and [editors/vscode/index.js:28](editors/vscode/index.js#L28). Update every `span|` line of [tests/project/test_index.sh](tests/project/test_index.sh) (lines 135–146, 818, 974, 992), working out each column from the fixture's text, and add one expected `span` line for an enumerator and one for an impl block, adding a one-line enum to one of the test's own projects if none has one. Check: `bash -e` of `test_index.sh`, `test_query.sh` and `test_vscode.sh` in a fixture copy, as `tests/run.sh` runs them, pass.
3. **The generator.** Write `tools/docs/gen_api.py` as [gen_api.py outline](#gen_apipy-outline) and [Page shape](#page-shape) say. Check: after `make PROFILE=release`, `python3 tools/docs/gen_api.py build/release/cove` stops at the first doc comment step 4 fixes, naming its file and line.
4. **Doc comments that break the Markdown rule.** Run the generator; it stops at each. Put the code in backticks in [lib/std/mem/arena.cove:135](lib/std/mem/arena.cove#L135) (`_overrun`, `n * sizeof(T)`, `PTRDIFF_MAX`), [lib/std/text/ascii.cove:31](lib/std/text/ascii.cove#L31) (`\t`, `\n`, `\v`, `\f`, `\r`) and [lib/std/string/search/portable.cove](lib/std/string/search/portable.cove) lines 50, 128, 200 and 248 (`k >= 2`, `i1 != i2`, `n >= 2`). Check: `python3 tools/docs/gen_api.py build/release/cove` writes `docs/api/README.md` and one page per module (59 for std), and `python3 tools/docs/gen_api.py --check build/release/cove` then exits 0.
5. **Wiring.** `Makefile`: an `api-docs` target beside `docs` ([Makefile:143](Makefile#L143)), with a comment, added to `.PHONY`. `tests/run.sh`: a `check_api_docs` function after `check_profile` that runs `python3 tools/docs/gen_api.py --check "$COVE"`; it reports `PASS api-docs`, or `SKIP api-docs: <cove's "cannot get the flags of package" line>` when stderr holds that text, or `FAIL api-docs` with the output; start it after `check_simdutf` ([tests/run.sh:581](tests/run.sh#L581)) when `python3` exists, and describe it in the header comment (lines 32–36). `Dockerfile`: replace `COPY --chown=tester lib/std/fmt/pow10.cove ./lib/std/fmt/` ([Dockerfile:76](Dockerfile#L76)) with `COPY --chown=tester lib ./lib`, and name the check in the comment at line 62. `mkdocs.yml`: the nav entry and `not_in_nav`. Generate and commit `docs/api/`. Check: `make docs` passes `--strict`; `make test` prints no `api-docs` failure; editing one doc comment in `lib/std` makes `make test` print `FAIL api-docs` naming the page.
6. **Header comments.** In the 45 `lib/` files whose header says "see the standard library reference, docs/std/…", write "guide" for "reference" (`grep -rl 'standard library reference' lib`). Check: that grep prints nothing; regenerate.
7. **Cut the tables, one page per commit, in the order of [Tables to cut](#tables-to-cut).** For each page:
    1. Save the old page: `git show HEAD:docs/std/<page> > /tmp/old.md`.
    2. For each row of each table to cut, read the doc comments of the declarations it names (the `cove_show` tool with `path: tests/std`, or the generated page). Add to each doc comment what the row says about that declaration beyond it, by [the rule](#what-a-cut-table-row-says-goes-into-a-doc-comment-or-stays-in-the-guide-by-one-rule): after the existing text, the contract facts, then the cost as its own sentence. Keep each comment line within 120 columns.
    3. Replace each table with its sentence ([Tables to cut](#tables-to-cut)).
    4. Run `make PROFILE=release api-docs`.
    5. Run `cat docs/std/<page> docs/api/std/<module>.md docs/api/std/<module>/**/*.md > /tmp/new.md` and `python3 tools/docs/prose_check.py --before /tmp/old.md /tmp/new.md`. Each item it lists must be a call form of a cut row, such as `v.push(x)`, whose declaration the reference lists, or a link whose target the reference now links by a code span. Anything else is a lost fact: put it back, in a doc comment or the guide.
8. **Guide and rule documents.** `docs/std/README.md`: after the module list, one paragraph saying the pages are guides and linking [the API reference](docs/api/README.md); in Rules for every module, "a reference page does not list it" becomes "the API reference leaves it out", and the Doc comments rule gains: a doc comment is Markdown, which the API reference and hover render, a code span naming a declaration links to it, and the declaration's cost ends it. `README.md`: in the documentation table ([README.md:97](README.md#L97)), "Look up a standard library module" becomes "Choose and use a standard library module", and a new row "Look up a standard library function, type or constant" links `docs/api/README.md`. `WRITING.md`: its scope sentence names the doc comments in `lib/`; "The std pages lead with a working example, then tables of names." becomes "The std pages lead with a working example and link their module's page of the API reference, which lists each declaration."
9. **Internal documents.** As [Documentation Impact](#documentation-impact) lists: `CLAUDE.md`, `ARCHITECTURE.md`, `docs/build.md`, the new `.agents/ssot/api-reference.md` with its index line, and the edits to `editor-index.md`, `std-doc-comments.md`, `std-internal-names.md` and `docs-writing.md`.
10. **Last.** Regenerate `docs/api/` with `make api-docs`, run `make docs`, then `make test` through the memory-guarded wrapper the user's workflow uses for `make test`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/parse/parser_internal.h`, `src/parse/parser.cpp`, `src/parse/ast.h`, `src/parse/parse_decl.cpp` |
| Modify | `src/sema/index.cpp`, `src/sema/query.cpp`, `editors/vscode/index.js` |
| Modify | `tests/project/test_index.sh` |
| Create | `tools/docs/gen_api.py` |
| Create | `docs/api/README.md` and one page per module under `docs/api/std/` (generated) |
| Modify | `Makefile`, `tests/run.sh`, `Dockerfile`, `mkdocs.yml` |
| Modify | `lib/std/**/*.cove`: doc comments and header comments only |
| Modify | the 20 pages of `docs/std/` that [Tables to cut](#tables-to-cut) lists, and `docs/std/README.md` |
| Modify | `README.md`, `WRITING.md`, `CLAUDE.md`, `ARCHITECTURE.md`, `docs/build.md` |
| Create | `.agents/ssot/api-reference.md` |
| Modify | `.agents/ssot/README.md`, `.agents/ssot/editor-index.md`, `.agents/ssot/std-doc-comments.md`, `.agents/ssot/std-internal-names.md`, `.agents/ssot/docs-writing.md` |

---

## Expected Behaviour

Unit-testable through `test_index.sh` (index lines) or by running the generator:

1. `span` lines: `sum` of `docs/build.md`'s example, `    int sum() const {` on line 12 with `    inline` alone on line 11 and its `}` on line 14, gives `span|source/geo.cove|12|9|11|12|14|5|20`. A C declaration's line ends in `|0|0`. An enumerator `B = 2,` gives a span from its name to after `2`. An impl head `impl Point {` gives a span keyed at `Point`, its first column that of `impl`.
2. `docs/api/std/list.md` holds `List` with `struct List<T>`, `List::len` with `size_t len() const` and no body, `Cap4.n` with `char n[4]`, and no `_grow`, `_data` or `HIGH_BITS`.
3. `docs/api/std/mem.md`'s `heap` shows `const Allocator heap`.
4. `docs/api/std/map/group.md` lists no declaration. It quotes `export std::map::group::portable;`, links `group/portable.md`, and names `group.x86_64.cove` and `group.aarch64.cove` as target files. `docs/api/std/map/group/portable.md` holds `match`, `load` and `Group`.
5. Links: `List::data_mut`'s doc links `data()` to `#List.data`; `List`'s doc links `mem::heap` to `../mem.md#heap`; `i < len()` stays code.
6. `Str` in `docs/api/std/string.md` lists the impls `impl Str`, `impl ops::Ord for Str`, `impl ops::Eq for Str` and `impl Hash for Str`, the last linking `hash.md#impl-Hash-for-Str`. `sort.md` holds `impl-T-ops.Ord-Slice-T` and `impl-T-Slice-T`.
7. `docs/api/std/io.md` holds the ids `WRITE` and `write`.
8. `docs/api/std/libc/io.md` lists no declaration and quotes `export c "stdio.h";`.
9. `gen_api.py --check` after a changed doc comment exits 1, names `docs/api/std/<module>.md` as stale and says to run `make api-docs`. A file added under `docs/api/` by hand is named as one it would not write, and a deleted page as missing.
10. With simdutf not on `PKG_CONFIG_PATH`, `gen_api.py` exits 1 with cove's `cannot get the flags of package 'simdutf'` message, and `tests/run.sh` prints `SKIP api-docs:` with it.
11. A doc comment of a listed declaration holding `List<T>` outside backticks stops the generator with its file and line.
12. The pages written on an x86-64 and on an AArch64 host are identical, which CI's two `docker build --target test` runs check through `--check`. Needs CI.

Manual: on the site, a guide's link such as `../api/std/list.md#List.push` scrolls to `List::push`, and the index page lists every module.

---

## Verification

- `make && make PROFILE=release`, `make PROFILE=release api-docs`, then `python3 tools/docs/gen_api.py --check build/release/cove` and `python3 tools/docs/gen_api.py --check build/debug_checked/cove`: both exit 0.
- `make docs`: `mkdocs build --strict` passes, so every link from the guides into `docs/api/` names an existing anchor.
- Every public declaration appears once: the number of ids in `docs/api/std/` that do not start with `impl-` equals the number of records the selection rule takes from the program's index. Run `grep -rho '<a id="[^"]*"' docs/api/std | grep -vc '"impl-'`, and compare it with a count of that rule over `cove check --index` of the everything project, records of target files left out. The prototype counted 632 on `lib/std` as it stands; the base files of the five modules with target files add none.
- `grep -rn 'standard library reference' lib` prints nothing.
- `make test` through the guarded wrapper: no failure, `api-docs` passes.
- Sizes, with `<base>` the branch's start:
    - `src/` and the extension: `git diff -U0 <base> -- src editors/vscode/index.js | grep -E '^\+' | grep -vE '^\+\+\+|^\+\s*($|//|/\*|\*)' | wc -l` at most 35.
    - The generator's code lines: `python3 -c "import ast,sys;s=open(sys.argv[1]).read();d=set();[d.update(range(n.body[0].lineno,n.body[0].end_lineno+1)) for n in ast.walk(ast.parse(s)) if isinstance(n,(ast.Module,ast.FunctionDef,ast.ClassDef)) and n.body and isinstance(n.body[0],ast.Expr) and isinstance(n.body[0].value,ast.Constant) and isinstance(n.body[0].value.value,str)];print(sum(1 for i,l in enumerate(s.split(chr(10)),1) if l.strip() and not l.strip().startswith('#') and i not in d))" tools/docs/gen_api.py` at most 340; `wc -l tools/docs/gen_api.py` at most 620.
    - Wiring: `git diff -U0 <base> -- tests/run.sh Makefile Dockerfile mkdocs.yml | grep -cE '^\+[^+]'` at most 45.
    - `lib/`: `git diff -U0 <base> -- lib | grep -E '^[+-][^+-]' | grep -vE '^[+-]\s*(//|/\*\*|\*)'` prints nothing (comments only), and `git diff -U0 <base> -- lib | grep -cE '^\+[^+]'` is at most 600.
    - `docs/std/`: `git diff --numstat <base> -- docs/std` adds at most 60 lines.

---

## Documentation Impact

- **CLAUDE.md.** The document list: `docs/std/` is "the standard library guide", and `docs/api/` "the API reference, one page per module of `lib/`, written by `make api-docs` from the doc comments and never edited by hand". The feature-change bullet: a change under `lib/` that adds, removes or changes a declaration, a doc comment or a line runs `make api-docs` in the same change, and a declaration's own facts and cost go in its doc comment, the guide page keeping what holds for the module. The doc-comment bullet: a doc comment is Markdown and is the reference's text. Building and testing: a `make api-docs` bullet (what it runs, `COVE_HOME`, the SKIP case, the release profile for speed), and in the `make test` bullet, the `api-docs` check with its SKIP line.
- **ARCHITECTURE.md.** Item 2 (Parser): `Decl::signature_end` is the place after the declarator's last token, and the new `TagDecl::signature_end`, `ImplDecl::signature_end` and `Enumerator::end`. Item 7, where the index's `span` lines are described: the two columns, the enumerator and impl spans, and the C spans' zeros. Item 9 (Editor support): a closing sentence on `tools/docs/gen_api.py`, which reads the same index for the API reference.
- **docs/build.md.** The `span` paragraph (line 361): nine fields, the two columns, the enumerator and impl spans, `0` and `0` for C, and its example line with the new fields. The Packages paragraph (line 141): `make test` also checks the API reference, or prints `SKIP api-docs:`.
- **`.agents/ssot/api-reference.md`** (new) and its line in `.agents/ssot/README.md`: the user's two decisions of 2026-12-12; this plan's choices (the generator and its program, entry checks of base files, the page layout and ids, the selection, Markdown and the link rule, the cut rule, `not_in_nav`, the SKIP, the span columns); the known gaps of [Non-Goals](#non-goals).
- **`.agents/ssot/editor-index.md`**: in the editor-accuracy-index plan choices, `span` lines have nine fields; enumerators and impl blocks have them.
- **`.agents/ssot/std-doc-comments.md`**: doc comments are the API reference's text, rendered as Markdown, with a declaration's cost.
- **`.agents/ssot/std-internal-names.md`**: "the reference pages leave them out" becomes "the API reference leaves them out", by the selection rule.
- **`.agents/ssot/docs-writing.md`**: WRITING.md now covers `lib/`'s doc comments; prose_check does not read `docs/api/`.

---

## Potential Challenges

- **The `make test` check takes about 45 seconds with the debug cove.** It is started third, after std's and simdutf's checks, so it runs beside them.
- **Any change under `lib/` makes the pages stale**, since each entry links its line. The stale message names `make api-docs`, and `make PROFILE=release api-docs` takes seconds.
- **An impl container on a typedef'd built-in type is the checker's spelling**, such as `unsigned long` for `uint64_t` on 64-bit Linux. std spells its built-in impls as `unsigned long`, so headings match the source; on a platform with another spelling the ids would differ, and only Linux runs `make test`.
- **`test_index.sh`'s span expectations change.** Work out each new column from the fixture's text rather than copying cove's output.
- **The table cut is long.** One commit per page keeps each reviewable; the `prose_check --before` run of step 7 catches a lost code span, number or link.
- **GitHub prefixes raw HTML ids with `user-content-`.** Its page script still follows `#List.push`, so links work on GitHub as on the site.

---

## Critical Files

- [tests/project/test_vscode.sh:1459](tests/project/test_vscode.sh#L1459): the everything program and the selection to mirror.
- [tests/run.sh:279](tests/run.sh#L279) (`check_simdutf`) and [tests/run.sh:488](tests/run.sh#L488) (the pow10 check): the precedents for the SKIP and for the staleness check.
- [docs/build.md:278](docs/build.md#L278): the editor index's line kinds and field counts.
- [editors/vscode/index.js:643](editors/vscode/index.js#L643) (`declarationOf`, `docOf`, `MARKERS` at line 33): how hover shows a declaration and its doc comment.
- [src/sema/index.cpp:699](src/sema/index.cpp#L699) (`declarations`), [src/sema/index.cpp:850](src/sema/index.cpp#L850) (`span`).
- [docs/std/README.md](docs/std/README.md): Rules for every module, internal names and doc comments.
- `.agents/ssot/std-internal-names.md`, `.agents/ssot/std-doc-comments.md`, `.agents/ssot/target-files.md`, `.agents/ssot/editor-index.md`.
- [WRITING.md](WRITING.md): the style of every sentence this plan writes.

---

## Non-Goals

- **`ext` itself.** The generator takes every `lib/<root>/`; no `ext` module is planned here.
- **Hover and `cove query show` using the new columns.** They keep showing whole lines; the columns make that a later, separate change.
- **Module pages in the site's sidebar.** They are reached from the index page and the guides.
- **A module's own description on its page.** A module's header comment is not a doc comment and not in the index; its guide page says what it is for.
- **Target files' own doc comments.** A target file declares the same names as its base module; the page documents the base.
- **Links inside signatures.** A signature is a code block, quoted as written.
- **A rewrite of existing doc comments for readability.** Text this plan writes follows WRITING.md; rewriting the rest belongs to the readability rewrite of `docs/std/`, which should now include `lib/`'s doc comments.
- **Links from the rationale, the tour or the build guide into the reference.** Their links to `docs/std/` pages stay valid.
- **Source links to a released version.** They point at `main`, as the site is built from `main`.

---

## Notes

[^budget]: The estimates come from a prototype run on this tree's index of every std module: 632 public declarations, 80 impl blocks, five doc comments that break the Markdown rule, and 185 signatures with a body on their last line. The generator's parts were sized at about 40 lines to run the checks, 45 to read the index, 40 to select and group, 30 to render signatures and doc comments, 35 to resolve links, 60 to write the pages and the index, 25 for `--check` and 15 for `main`. The doc-comment budget comes from the words in the cut tables' columns: `Cost` 3,741, `Does` 3,795 (mostly what the doc comments already say), `What it is` 1,587 and the rest under 400 each, about 5,500 new words at 12 to 14 words a comment line.

[^why-index]: The index already gives each declaration's place, kind, container, doc comment range, lines and visibility, and the `export`, `binding` and `import` lines that the link rule needs, by the compiler's own rules. Parsing `.cove` files in Python would repeat the parser and disagree with it on the cases the index exists to settle. The pages are committed, not built in the Pages workflow, because the user decided the workflow stays as it is and does not build cove.

[^span-columns]: Without columns, the generator would have to show whole lines, as hover does, and strip text by pattern: a trailing `{`, an `= …` initializer, a one-line body. Those patterns are guesses about Cove's grammar on a line; the parser knows where each signature ends. The two columns also make a field of a one-line struct exact: `struct Cap4 { char n[4]; }`'s field `n` starts at `char`, not at the line's start. An enumerator had no span line, so a one-line enum such as `io::Origin` would show the whole enum for each enumerator. An impl head had no extent in the index; its line was the only way to quote `impl<T: ops::Ord> Slice<T>`, whose bound tells the reader when its functions exist. The field count changes for every reader, but each reader takes lines by kind and count, so only the two counts change. Appending the fields keeps the existing ones at their positions.

[^arch]: A target file is the whole module on its architecture, so the program's index on x86-64 holds `group.x86_64.cove` and not `group.cove`. An entry file is used as named, with no target file (spec 2.7), which makes `cove check --index lib/std/map/group.cove` the exact way to read the base file on any host. In std the five base files (`hash/crc32`, `map/group`, `text/utf8/scan`, `string/search`, `bitset/popcount`) only pass on their `portable` submodule, so each check takes about a second with the debug cove. Reading a binding to `group.x86_64.cove` as `group.cove` matters for links: on x86-64, `group::match` in `std::map`'s doc comments would otherwise resolve into the target file, which the reference does not document, and the page would differ from RISC-V 64's. Configuring the program for a target without target files, such as RISC-V 64, was rejected: libclang would need that target's C headers on every machine that runs `make test`.

[^simdutf]: Writing the other pages without the simdutf modules was rejected: the index page and the type pages' impl lists would then depend on whether simdutf is installed, and a partial check needs to know which modules import the package, which only a check of each module tells. CI's image has simdutf (`make simdutf` into `/usr/local`), so the check always runs there, on x86-64 and Arm, and a developer's `make test` finds `build/simdutf` once `make simdutf` has run.

[^anchors]: The headings' own ids, which MkDocs's `toc` makes by lowercasing, cannot tell `io::WRITE` from `io::write`, nor `mem::AllocatorFunctions` from the field `Allocator.functions`; it would number them `write` and `write_1` in page order, so a guide's hand-written link could land on the wrong declaration with no error. The prototype found four such pairs in std. Explicit, case-sensitive ids avoid that. MkDocs 1.6 registers ids from raw HTML for its anchor check (`_RawHTMLPreprocessor` in `mkdocs/structure/pages.py`), so `--strict` still fails on a link to a missing id. Python-Markdown's `attr_list` would also set ids, but GitHub would show its `{ #id }` text in every heading. `ptr` stands for `*` so that `char *` and `char` get different ids and no id needs escaping in a link.

[^cut-rule]: Facts about one declaration were in two places, the table row and the doc comment, which the user decided must not drift apart. Hover and completion show the doc comment, so a cost moved there reaches the editor too. The guide keeps what a reader needs to choose a module or type, which no single doc comment can say. Notes lists under the tables are prose about several declarations and stay.

[^nav]: Listing about 60 module pages in `mkdocs.yml` by hand would go stale with every new module, and a generated nav would make the generator rewrite a hand-written file. MkDocs 1.6's `not_in_nav` takes gitignore patterns and silences only the omitted-page warning for those files.

[^prose]: The user's decision of 2026-12-10 keeps WRITING.md off internal files; doc comments are what hover, completion and now the website show to users, so they are user text. Checking the generated pages with prose_check would report doc comments on pages nobody edits; the readability rewrite decides whether its future 150-word gate reads `docs/api/` or the doc comments.

---

## Implementation Notes

### User decisions (2026-12-12)

- WRITING.md's scope includes the doc comments in `lib/`, since they are user-facing text on the website; the later readability rewrite of `docs/std/` covers them too.
- Each entry keeps its link to its source line, so any line shift under `lib/` makes the pages stale, and `make api-docs` regenerates them.

Both are recorded in `.agents/ssot/api-reference.md`, and the first in `.agents/ssot/docs-writing.md`.

### Verifications

- **`<a id>` inside a heading.** `mkdocs build --strict` accepts a link to an id that a raw `<a id>` in a heading gives, and fails on a missing one (`#List.nope`). It also showed a problem the plan did not foresee: `toc` gives every heading its own id from its lowercased text, so a link to `#write` could reach the heading `WRITE` and the table of contents linked the slugs, not the anchors. `tools/mkdocs/hooks.py` now has a Treeprocessor, `_HeadingIds`, run between the inline patterns and `toc`, that moves a heading's leading anchor id onto the heading, which `toc` keeps. It is 45 added lines in a file outside the plan's budget categories.
- **The check's time in `make test`.** `gen_api.py --check` takes about 53 s with the debug cove and 18 to 19 s with the release one. It starts third, beside std's and simdutf's runs, so `make test` does not wait for it alone.
- **`make test`.** After audit round 1's fixes it passes, 602 checks with none failed or skipped, in about 20 minutes through the guard, `test_api_docs.sh` among them.
- **Page count.** `lib/` has 58 modules that are not target files, and the generator writes 58 module pages and the index; the plan's 59 was a miscount.

### Deviations

- **Compose members get a span.** `Utf8.bytes`, a `compose` member, had no `span` line, so the generator could not quote it. The parser now sets its `Decl::signature_end` after its name and its `end_loc` at its `;`, with an expected line in `test_index.sh`. With the helpers `span_line` and `after`, the `src/` budget comes to 39 lines against 35.
- **An impl's owner comes from its head's target.** `File`'s methods were headed `struct _IO_FILE`, the checker's spelling of the typedef's type. The heading's type name is the name the `use` record at the impl head gives, and an impl attaches to the entry its head names, so `File` lists `impl File`.
- **A code span never links to the entry it is in.** `fs::remove`'s "as C's `remove` does" linked to `fs::remove` itself, the name the declaring file sees. A span that resolves to its own entry is the entry's name or a C name it shadows, and a link to the place the reader already is tells them nothing, so the generator leaves it unlinked (first a rule for a span after `C's `, replaced after audit round 1 as a heuristic). Spans that linked the wrong declaration were fixed in the text: `List::reserve`, `Allocator::free`, `Set`'s `insert`, `remove` and `reserve` (now `map::Map::insert` and so on), `SegmentedList`'s `push` (now `List::push`) and `FileWriter::flush`'s `write` (now `write(2)`). `tests/project/test_api_docs.sh` checks the rule.
- **Doc-comment budget.** `git diff -U0 main -- lib | grep -cE '^\+[^+]'` counts 976 added lines against 600, with 430 removed, after the audit's fixes (946 and 416 before them): about 6,300 net new words against the estimate of 5,500, 244 lines that are only `/**` or `*/` where a one-line comment became a block, and the rewrapped last lines of existing comments. Cutting text to fit would lose the cut tables' facts, which the plan forbids. The comments-only check prints 16 lines, all enumerator lines whose trailing comment changed (`std::error`'s codes) and `hash::FOLD_LOW` and `FOLD_HIGH`, whose comments moved above them; no code token changed.
- **Internal names left the doc comments.** `String::append` named `_append_growing`, `FileWriter::write` `_flush_and_write`, `SegmentedList` `_first_shelf_bits`, the arena's allocating methods and `Builder::push` `_overrun`, and `small_sort` `_quicksort`, which the reference does not list; their comments now say what those do (`small_sort` is `sort`'s step for short ranges).
- **Passed-on names.** Where a page's prose already says what the module passes on, the cut sentence does not repeat it. Every module page of the reference shows its `export` lines under "It passes on", then links each module they pass on whole and, after audit round 3, each name they pass on from another module to its entry (`std::set`'s `Iter` to `std::map`'s, the arena's `Str` to `std::string`'s), so no guide needs a sentence for where a passed-on name comes from; the two guide sentences round 3's fix had added are gone. `std::ordered`'s sentence names them, as its prose did not.
- **Facts the cut tables held, restored after audit round 1.** `Arena::copy_str`'s loads that call nothing, `Builder<T>`'s copy per module and `T`, `skip`'s `reason`, `heapsort`'s and `small_sort`'s `less<T>`, `String`'s compare by byte-swapped words, the methods `List`'s allocator table names, `FileWriter`'s `fflush` and `write(2)`, and `std::mem`'s guide line that the arena passes on `Allocator`, `Slice` and `Str`.
- **Tests that name list.cove's lines.** `test_asserts.sh` and `test_std_list.sh` expect an assert failure at `list.cove`'s `at` line; the longer doc comments moved it from 103 to 116 and from 349 to 402. The spec (7.4), `docs/build/projects.md` and `docs/std/libc.md` quote the same message and now say 116, as audit round 2 found.
- **`docs/std/` adds 61 lines against 60.** The line over is `std::libc`'s quote of the moved assert line.
- **Overruns accepted (user, 2026-12-12).** `src/` and the extension 39 code lines against 35; `lib/` 976 added comment lines against 600; `docs/std/` 61 against 60; `_HeadingIds`, 45 lines of `tools/mkdocs/hooks.py`; and `gen_api.py`, 348 code lines and 632 in all against 340 and 620, for the passed-on names' links and the batch below.
- **The ADVISORY batch after round 3 (user, 2026-12-12).** Fixed: an impl function whose impl has no span line, and a module directly under `lib/` (its guide `docs/<root>/README.md`), stop with a `GenError` naming the file, not a traceback; a doc line starting with `#`, `- `, `+ ` or a numbered item stops the generator like `<`; the Markdown check runs over the joined comment, with code spans paired across lines but never past a blank line, as Markdown pairs them (audit round 4 found the first version pairing a stray backtick across a paragraph break), and maps the place back to its line; `NO_PLACE` is dropped after `canonical`, not before, so a target file's type the base does not pass on never becomes an owner; `name_at` cuts `length` bytes before decoding, not characters after; `src/sema/query.cpp`'s `FIELDS` comment wraps at 120; `test_api_docs.sh` checks that the package error is a line starting `cove: error:`, as `tests/run.sh` matches it, and covers the new rules, a tag's attribute and a module directly under `lib/`; `docs/build/editor-index.md` says where an impl block's span is keyed. Not changed: an attribute before `struct` is not C23 (clang: misplaced attributes), and one after the keyword is already in the span, which the test checks, so the index needs no change; `-2` ids still depend on order, and a one-line struct's members still repeat its doc comment, both known gaps in `.agents/ssot/api-reference.md`. An impl without a span line cannot be written in a file that compiles, so the test does not cover its message. The line-start check is stricter than Python-Markdown, which reads a `#` or numbered line inside a paragraph as text; it stops the generator rather than mislead, and no std comment trips it. Round 3's "cut-table details weakened" items stay as they are, none a lost fact: `mem::failing`'s wording, the guide links of `INVALID_PATH`, the error codes and `std::test`'s helpers, which now link API entries or the spec, `Arena::allocator`'s unlinked "Allocator", and `parse_double`'s plan name, now a date.
- **Facts kept in the guide.** A fact that holds for the module rather than one declaration stays in the guide as prose: `std::fmt`'s table of powers of ten and its link-time cost, `std::hash`'s link to Instruction sets.
