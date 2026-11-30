---
depends-on: [editor-index-gaps, editor-unsaved-buffers, editor-navigation-providers]
---

# Agent Queries — Implementation Plan

## Overview

AI agents working on Cove code answer "where is X declared", "who calls Y", "what does Y call", "what implements trait T", "what breaks if Z changes" and "what are Y's signature and doc" by grepping and reading whole files, which costs many tokens and several round trips. Codegraph, the query tool the user's agents use for other languages, cannot parse Cove. This plan adds `cove query <kind> <subject>`, which checks the program as `cove check --index` does and answers one of seven questions in a few grep-like lines: `def`, `show`, `refs`, `callers`, `callees`, `impls` and `outline`. It also adds `cove-mcp`, a small MCP server in Python's standard library, which exposes the seven kinds as tools so that agents call them as they call codegraph's.

The answers come from the editor index ([src/sema/index.cpp](../src/sema/index.cpp)) of the project's program and of its test build, read by a new [src/sema/query.cpp](../src/sema/query.cpp). Nothing is stored between queries: each query runs the check again, so an answer is never stale. The driver ([src/main.cpp](../src/main.cpp)) gets the command and runs the two checks in one process. Diagnostics get a quiet mode ([src/support/diag.cpp](../src/support/diag.cpp)). The MCP server is [tools/cove_mcp.py](../tools/cove_mcp.py), installed as `cove-mcp` beside `cove-perf2cpuprofile` ([Makefile:103-106](../Makefile#L103-L106)). The plan builds on [editor-index-gaps](editor-index-gaps.md) (`implements` lines, `self` at its method's `(`), [editor-navigation-providers](editor-navigation-providers.md) (`impl` lines) and [editor-unsaved-buffers](editor-unsaved-buffers.md) (`--unsaved`) as if they were implemented.

**Size budget (hard).** `src/`: at most **300 code lines** of net growth (no blank lines or comments), about 450 lines in all with the doc comments and blank lines the conventions add. `tools/`: at most **80 code lines**, about 120 in all. `Makefile`: one line. Tests and documents are not counted, nor are `.mcp.json` (9 lines) and the CLAUDE.md paragraph (4 lines) that register the server for this repository's agents. The estimate is 290 and 76.[^budget] The plan is not split: the MCP server (steps 5 to 7) depends only on the command line and can be left out or deferred without touching the rest; leaving it out also leaves out step 9's `.mcp.json` and CLAUDE.md paragraph. [Addendum: The Most Common Case](#addendum-the-most-common-case) compares a typical question asked through grep and file reads with the same question asked through `cove query`.

---

## Decisions Made by the User

1. 2026-11-29: add this plan ("Yes, add the agent-queries plan"): a codegraph-like query interface over Cove's own index, for more efficient AI-agent token use. The design details of the brief (an index stored on disk, the query kinds, the MCP server's language) were proposals, not the user's decisions.
2. 2026-11-26 (`.agents/ssot/editor-index.md`): editor features come from `cove check --index`, with no language server for the VS Code extension; other editors later through a thin LSP wrapper of the same command line.
3. 2026-11-29 (context of the editor series): refactorings only on project symbols; editor features on unsaved buffers where possible. This plan adds no refactoring; navigation, and so querying, works on library symbols too.
4. 2026-11-29, accepted the recommendation: this repository's own agents use `cove-mcp`, through a `.mcp.json` at the repository root and a paragraph in `CLAUDE.md` telling them to use the `cove_*` tools for `.cove` files instead of grep and reading files.

Every other choice below is this plan's and may be changed. Two proposals of the brief were replaced by something simpler: the index is not stored on disk, since a check is fast enough to run for every query, and the editor's JavaScript is not shared with the agents, since agents do not run Node.

---

## Architecture Decisions

### `cove query` checks the program and answers from its index

`cove query <kind> <subject> [<file>]` runs the checks of `cove check --index` with the index written into a string instead of stdout, then answers from that text with `answer_query` in `src/sema/query.cpp`. In a project it checks the program when `source/main.cove` exists and the test build when a `*_test.cove` file exists under `source/`, one after the other, and answers from both indexes together; with a file it checks that file's program. The precedent is `cove check --index` itself, whose option, mode rules and call in `generate_c` this command reuses ([src/main.cpp:468-471](../src/main.cpp#L468-L471)), and the extension's `index.js`, which also answers navigation from the index text of several checks.[^precedent]

| Command line | Checks run |
|---|---|
| `cove query refs twice`, project with `main.cove` and `geo_test.cove` | the program, then the test build |
| `cove query refs twice`, a library with tests and no `main.cove` | the test build |
| `cove query refs twice tool.cove` | the program of `tool.cove` |

### Nothing is stored; each query checks again

A query reads no index left by an earlier run, so it cannot answer from text that changed since. A check takes 30 to 80 ms for std and a 9,000-line project and 0.3 s for 40,000 lines, as editor-unsaved-buffers measured, and the C header cache keeps libclang out of it. Two builds double that. An agent's round trip takes seconds, so the check is a small share of each answer.[^no-store]

`cove check --watch` of cove-watch needs no change: there is no index file to keep fresh, as that plan's Non-Goals say.

### Diagnostics are quiet during a query, and a note says they exist

`set_diagnostics_quiet(bool)` in `diag.cpp` makes `report` print nothing while errors are still counted. `cove query` turns it on for its checks and off before it answers. When either check counted an error, the answer ends with one line:

```text
note: the check found errors, so answers may be incomplete; run 'cove check' to see them
```

When neither check printed an index (a syntax error outside a function body, an import that cannot be found, a name resolution error), the query prints only `cove: error: the check stopped before name resolution, so there is nothing to query; run 'cove check' to see why` on stderr and exits with 1.[^quiet]

### A subject is a name or a place

The subject is read as a place when it ends in `:<line>` or `:<line>:<col>` (numbers from 1, the column in bytes) after a file name, and as a name otherwise. A relative file is taken from the directory cove was started in, even though a project command works from the project directory.

- **A place** names the record of the index there: the record whose span holds the column on that line, or, with no column, the line's first declaration record, else its first record. Its subject is the record's target, the declaration the name refers to. A place in no record, or in one with no known target, is an error.
- **A name** is `name` or `Q::…::name`. It names every declaration called `name` among the `top` records, the `decl` records of kind `method` (a trait's functions) and those of kind `property` (fields). A local is found by its place only.
- **A qualifier** matches when `Q::…` equals the last segments of the declaration's **scope path**: the segments of its file's path without the extension (everything from the first `.` of the file name) followed by its container's segments. The container is an impl function's impl (the eleventh field of its `top` record) or, for a field, the type its `member` line names; `struct `, `union ` and `enum ` and type arguments (`<…>`) are left out.

| Subject | Declaration (scope path) | Named? |
|---|---|---|
| `twice` | `twice` in `source/geo.cove` (`source::geo`) | yes |
| `geo::twice` | the same | yes: `geo` is the last segment |
| `main::twice` | the same | no |
| `Point::sum` | `sum` of `impl Point` in `source/geo.cove` (`source::geo::Point`) | yes |
| `Area::area` | `area` of `impl Area for Point` (`source::geo::Point::Area`) | yes, and Square's too |
| `Vec::push` | `push` of `impl<T> Vec<T>` in `…/lib/cove/std/vec.cove` (`…::std::vec::Vec`) | yes |
| `Point::x` | field `x`, `member|struct Point|x|…` (`source::geo::Point`) | yes |
| `source/main.cove:10:27` | the record of `twice` in `total(&p) + twice<Square>(&s)`, whose target is `twice` | yes |

A name that names nothing is an error: `cove: error: no declaration named 'twise' (a local is found by its place, FILE:LINE:COL)`. A place with no record or target is one too: `cove: error: no name with a known declaration at source/main.cove:2:1`. Both exit with 1.

### Seven kinds, each in grep-like lines

Every answer line starts with a place, `<file>:<line>:<col>: `, in the index's spelling of the file (relative to the project directory in a project, absolute for a library or a header). Many answers use a **declaration line**: the place, the index's kind, the qualified name (container, `::`, name) and the declaration's source line, trimmed, cut at its first `//` and without a trailing `{`, as the extension's `declarationOf` shows it ([editors/vscode/index.js:320](../editors/vscode/index.js#L320)). A kind with nothing to answer prints `(none)`.

| Kind | Answers | Lines |
|---|---|---|
| `def` | where it is declared | a declaration line per declaration the subject names |
| `show` | signature, doc and source | per declaration: its declaration line, then its doc comment and its source lines, at most 50, each as `%5u | text`, as cove's diagnostics show source |
| `refs` | every use, which is what a change of it can break | a line per use of the subject's group (both builds, each place once), with the function it is in: `<place>: in <function>: <source line>`, or `<place>: <source line>` outside any function |
| `callers` | the functions that call it | a line per calling function, in the order of their first call: `<place of the caller>: <kind> <name>: calls on line 4` or `calls on lines 4, 9` |
| `callees` | what it calls | per declaration: its declaration line, then a declaration line, indented by two spaces, for each function or method called in its body, each once |
| `impls` | what implements it | for a trait or a type, a line per impl head on it, `<place>: <head line>`; for a trait's function, a declaration line per impl function that defines it |
| `outline` | the file's declarations | the subject is a file; a declaration line per `top` record and trait function of it |

A name that names several declarations is answered for all of them: `refs`, `callers` and `impls` take them together, each result once; `def`, `show`, `callees` and `outline` list each in turn.

### Groups and callers follow the extension's rules

The rules the editor series sets for the extension's navigation are kept, written again in C++:

- **The group** of a declaration (editor-index-gaps' `related`): a trait's function and every impl function that an `implements` line links to it, from either end. `refs` takes the group.
- **The calls** of a function (editor-navigation-providers' incoming calls): the `use` records of kind `function` or `method` whose target is the function itself or, for an impl function, its trait's function; for a trait's function, any function of its group. Each use's caller is the function whose `block` line holds it; the caller's name is the `top` record at that block's start.
- **The callees** (outgoing calls): the `use` records of kind `function` or `method` inside the function's block, whose `top` record is at the block's start.
- **The impls** (Go to Implementation rules 1 and 2): the `impl` lines whose trait is the subject or whose head's record targets it, else the impl functions of the subject's `implements` links.

| Subject | `callers` | Why |
|---|---|---|
| `Point::Area::area` | `total`, `twice` | `p.area()` calls it; `shape.area()` in `twice` calls the trait's `area`, which may call it |
| `Square::Area::area` | `twice` | `p.area()` in `total` calls Point's `area`, not Square's |
| `area` (all three) | `total`, `twice` | the trait's `area` takes its whole group |

The extension keeps its own JavaScript; `cove query` does not replace it.[^one-engine]

### `show` takes a function's block, else the brackets of its first line

`show` prints, for each declaration, the doc comment above it and its source lines:

- **The doc comment**: the run of `//` lines, or the block comment ending in `*/`, directly above the declaration's line, as `commentOf` finds it ([editors/vscode/index.js:346](../editors/vscode/index.js#L346)); a comment ending the declaration's line is part of that line.
- **The source lines**: for a function with a body, from its line to the end of its `block` line; for anything else, from its line while a `(`, `[` or `{` opened since its line's start is still open (a struct's, enum's or trait's body, a declaration over several lines).
- At most `MAX_SHOW_LINES` (50) lines of source per declaration; past them, a line `      | … (to line 245)` says where the rest ends.

### The MCP server is a Python script over `cove query`

`tools/cove_mcp.py` reads JSON-RPC messages, one per line, on stdin and writes its answers, one per line, on stdout: the MCP stdio transport. It answers `initialize`, `ping`, `tools/list` and `tools/call`, ignores notifications, and answers any other request with the error `-32601`. It offers one tool per kind, `cove_def` to `cove_outline`, each taking `subject` and an optional `path`, the project directory or a `.cove` file, defaulting to the directory the server runs in. A call runs `cove query <kind> <subject>` there, or with the file after the subject, and returns its stdout as the tool's text; when cove exits with another status than 0, the text is stdout followed by stderr, and the result has `isError` set.[^mcp-python]

It finds cove as `$COVE`, made absolute against the directory the server starts in (a call runs cove from another directory), else `cove` in its own directory (where `make install` puts both), else `cove` on `PATH`. Python 3.9 and its standard library are all it needs, as for `cove-perf2cpuprofile`.

| MCP message | Answer |
|---|---|
| `initialize` with `protocolVersion` `2025-06-18` | `{"protocolVersion":"2025-06-18","capabilities":{"tools":{}},"serverInfo":{"name":"cove","version":"1"}}` |
| `notifications/initialized` (no `id`) | none |
| `tools/list` | the seven tools, each with a description and an input schema |
| `tools/call` `cove_callers` `{"subject":"twice"}` | `{"content":[{"type":"text","text":"source/main.cove:7:5: function main: calls on line 10\n"}],"isError":false}` |
| `tools/call` `cove_def` `{"subject":"twise"}` | the same shape, the text cove's error, `isError` true |
| `tools/call` `cove_nothing` | error `-32602`, `unknown tool 'cove_nothing'` |
| `resources/list` | error `-32601` |

### This repository's agents use `cove-mcp` over the in-repo build

A `.mcp.json` at the repository root registers the server for Claude Code, as user decision 4 asks:

```json
{
  "mcpServers": {
    "cove": {
      "command": "python3",
      "args": ["tools/cove_mcp.py"],
      "env": {"COVE": "build/debug_checked/cove"}
    }
  }
}
```

Claude Code reads `.mcp.json` from the project root, asks once before it starts a project's server, and starts it in the directory it runs in, the repository root. The server runs the compiler `make` builds and the script of the same checkout, so it works without `make install`, and std's answers come from the repository's `lib/std` (`build/lib/cove` links to `lib/`), not from an installed copy.[^repo-mcp]

`CLAUDE.md` gets a section `## Querying Cove code` after Building and testing:

```text
## Querying Cove code

`.mcp.json` registers `cove-mcp` (`tools/cove_mcp.py`) over `build/debug_checked/cove`, so it answers once `make` has built it. For the `.cove` files of `lib/std` and `tests/`, use its `cove_*` tools instead of grep and reading files: `cove_def`, `cove_show` and `cove_outline` to read a declaration or a file, `cove_refs`, `cove_callers` and `cove_impls` before changing a declaration, `cove_callees` for what a function calls. Pass `path`: `tests/std` for std (its tests import std's modules), else the test's directory for `tests/project/fixture` or its `main.cove` for a `tests/run`, `tests/errors` or `tests/diagnostics` test. Grep stays for text: comments, strings, and the examples in documents, which are not `.cove` files. In a worktree, answers about std come from the main tree's `lib/std`.
```

### `cove query` stays apart from editor-extract-variable's `--extract`

`cove check --extract` (editor-extract-variable, with the kind `function` from editor-extract-function) answers from the checked syntax tree while the program is still in memory: statement spans, the locals a selection reads and writes. `cove query` answers from index text after the checks have ended, for two builds at once. They share no code, so they stay two mechanisms and neither extract plan changes.[^extract]

### A later LSP wrapper calls `cove query`

Nothing in this plan builds a language server. Each LSP request this would need maps to a kind: definition to `def` on a place, references to `refs`, call hierarchy to `callers` and `callees`, implementation to `impls`, hover to `show`, document symbols to `outline`. `--unsaved` is accepted, so a wrapper can pass the editor's buffers as the extension does. A wrapper would convert byte columns to the client's units.

---

## Public API

Command line (`cove help`, docs/build.md):

```text
usage: … cove query <kind> <name | file:line[:col]> [<file>]

  query       answer def, show, refs, callers, callees, impls or outline about a name or place (docs/build.md)

  --unsaved         check, query: read unsaved files from stdin, '<bytes> <path>' then the text, and use them instead of the saved files
```

| Misuse | Status 2 and the message |
|---|---|
| `cove query refs` | `'query' needs a kind and a subject: cove query <kind> <name or file:line[:col]> [<file>]` |
| `cove query frob twice` | `unknown query kind 'frob'; the kinds are def, show, refs, callers, callees, impls and outline` |
| `cove query refs twice --index` | `'--index' belongs to 'cove check'` (unchanged rule) |
| `cove query refs twice --tests` | `'--tests' belongs to 'cove check'` (unchanged rule) |

The exit status is 0 for an answer, `(none)` included, 1 for a subject that names nothing or a check that printed no index, 2 for misuse.

C++:

```cpp
// src/support/diag.h
/** Print no diagnostic while `quiet` is true; errors are still counted (cove query). */
void set_diagnostics_quiet(bool quiet);

// src/sema/query.h
/** The kinds `cove query` answers, in the order `cove help` names them. */
inline constexpr std::array<std::string_view, 7> QUERY_KINDS = {"def", "show", "refs", "callers", "callees", "impls",
                                                                 "outline"};

/** A `cove query` request: one of QUERY_KINDS, a name or place, and the directory a relative file is taken from. */
struct Query {
    std::string kind;
    std::string subject;
    std::string base_dir;
};

/**
 * Answer `query` (docs/build.md, Queries) from `index`, the text of `cove check --index` of each build, the program's
 * first, writing grep-like lines to `out`.
 *
 * @returns false after reporting a subject that names nothing.
 */
bool answer_query(const Query &query, const std::string &index, std::ostream &out);
```

`src/main.cpp`: `Options` gains `std::string query_kind` and `std::string query_subject`; `Options::index` becomes `std::ostream *index = nullptr` (`--index` sets `&std::cout`), and `generate_c`, `build` and their callers pass that pointer instead of a `bool`.

MCP tools (`tools/cove_mcp.py`): `cove_def`, `cove_show`, `cove_refs`, `cove_callers`, `cove_callees`, `cove_impls`, `cove_outline`, each with the input schema:

```json
{"type": "object",
 "properties": {"subject": {"type": "string"}, "path": {"type": "string"}},
 "required": ["subject"]}
```

---

## Internal Structure

**The parsed index** (`query.cpp`, anonymous namespace). Records and blocks keep their place in the index's spelling; a place that both builds' indexes hold keeps its first record.

```cpp
/** A place as the index writes it: the file, the line and the byte column from 1; an empty file for none. */
struct Place {
    std::string file;
    uint32_t line = 0;
    uint32_t col = 0;
    auto operator<=>(const Place &) const = default;
};

struct Record {             // a line of ten or eleven fields
    std::string role;       // top, decl or use
    Place at;
    uint32_t length = 0;
    std::string kind;
    Place target;
    std::string container;  // the eleventh field
};

struct Block {              // a `block` line of kind function, method or impl
    Place from;             // the function's name, where its `top` record is
    uint32_t end_line = 0;
};

struct Index {
    std::vector<Record> records;               // in index order, each place once
    std::map<Place, size_t> at;                // record by place
    std::vector<Block> functions;
    std::map<Place, Place> implements;         // impl function -> trait function
    std::vector<std::pair<Place, Place>> impls; // impl head, trait (empty file for an inherent impl)
    std::map<Place, std::string> member_types; // a field's place -> its type, from the member lines
};
```

Lines of any other kind (`export`, `scope`, `keyword`, `partial`, …) are skipped, as docs/build.md tells readers to.

**Source text** comes through `load_source` ([src/support/source.h:47](../src/support/source.h#L47)), one `SourceFile` per path, kept for the query, so `--unsaved` texts are read where cove read them. A record's name is the text at its place, `length` bytes long.

**Telling a place from a name** (`parse_place`):

```cpp
// "source/main.cove:10:27" -> {source/main.cove, 10, 27}; "main.cove:10" -> {main.cove, 10, 0};
// "geo::twice", "Point::sum" -> not a place (a `::`, or no number after the last `:`)
```

Take up to two trailing `:<digits>` groups from the right; a group whose `:` is preceded by another `:` ends the search. With none, the subject is a name.

**Comparing files** uses `std::filesystem::weakly_canonical` of `base_dir / file` for the subject's file and of each record's file (relative to cove's working directory), the latter kept in a map so each file is resolved once.

**The scope path** (`scope_path(const Record &)`):

```cpp
// "source/geo.cove", container "Point::Area" -> {"source", "geo", "Point", "Area"}
// ".../std/vec.x86_64.cove", container "Vec"  -> {..., "std", "vec", "Vec"}
// "source/geo.cove", field with member type "struct Pair<int>" -> {"source", "geo", "Pair"}
```

**The two checks** (`run_query` in `main.cpp`):

```cpp
int run_query(Options opts, const cove::Project *project, const fs::path &start_dir) {
    std::ostringstream index;
    std::vector<std::string> test_files;
    cove::set_diagnostics_quiet(true);
    std::vector<bool> builds;  // per build: whether it is the test build
    // the program when not a project or source/main.cove exists; the test build when find_test_files finds one
    int errors_before = cove::error_count();  // after find_test_files, whose "no test files" is no error here
    opts.command = "check";
    opts.index = &index;
    for (bool tests : builds) {
        opts.tests = tests;
        run_program(opts, project, start_dir);
        opts.unsaved = false;  // stdin was read once; load_source keeps the texts
    }
    // quiet off; no index -> the error of "Diagnostics are quiet…", EXIT_COMPILE_ERROR
    // answer_query({kind, subject, base}, index.str(), std::cout), base = start_dir in a project, else the cwd
    // the note when cove::error_count() > errors_before
}
```

`run_program` today stops after loading when `error_count() > 0` ([src/main.cpp:719](../src/main.cpp#L719)), which counts the errors of the first build in the second. It takes `int errors_before = cove::error_count();` at its start and compares with that instead.

---

## Ordered Implementation Steps

Plans editor-index-gaps, editor-unsaved-buffers and editor-navigation-providers are implemented first. Do not run `make test` except through the memory-guarded wrapper, and never two heavy runs at once (see [Verification](#verification)). Bracketed numbers are each step's estimated share of the budget, in code lines.

1. **Quiet diagnostics** [5].
    - `src/support/diag.h`: declare `set_diagnostics_quiet` after `set_warnings_as_errors`, with the doc comment of [Public API](#public-api).
    - `src/support/diag.cpp`: `bool g_quiet = false;` beside `g_warnings_as_errors` (line 17) with a doc comment; `report` (line 43) returns at once when `g_quiet`; `set_diagnostics_quiet` after `set_warnings_as_errors` (line 73).
    - Check: `grep -n 'g_quiet' src/support/diag.cpp` shows three lines.
2. **The query engine** (`src/sema/query.h`, `src/sema/query.cpp`, new, with the license header and a file comment like index.cpp's) [235].
    - `query.h`: `QUERY_KINDS`, `Query` and `answer_query` as [Public API](#public-api) gives them.
    - `query.cpp`, anonymous namespace: the structures of [Internal Structure](#internal-structure); `parse_index(const std::string &)` (split on `\n` and `\t`; ten or eleven fields a record, `block` lines of kind `function`, `method` or `impl`, `implements` lines, `impl` lines, `member` lines whose kind is `property`); a `Sources` class (`line(file, n)`, `name(const Record &)`, `declaration(const Place &)`, which trims, cuts at the first `//` and drops a trailing `{`); `parse_place`; `same_file`; `scope_path` and `named(const Record &, const std::vector<std::string> &segments)`; `subjects(const Query &)` returning the declarations' places, reporting the errors of [A subject is a name or a place](#a-subject-is-a-name-or-a-place).
    - Helpers shared by the kinds: `group(const Place &)`, `call_keys(const Place &)`, `function_at(const Place &)` (the `Block` holding a place, by file and line range, then column at the first and last line), `function_block(const Place &)` (the `Block` starting at a place), `declaration_line(const Place &, const Record &hint)` (the record at the place, else the hint's kind and length, for a C declaration a call targets).
    - One function per kind, `def`, `show`, `refs`, `callers`, `callees`, `impls`, `outline`, each writing its lines or `(none)`; `answer_query` parses, finds the subjects and calls the kind's function. `MAX_SHOW_LINES` (50) with a comment saying why.[^show-cap]
    - Check: `grep -n 'answer_query\|MAX_SHOW_LINES' src/sema/query.cpp` shows the definition and the constant; no build until step 3 is done.
3. **The driver** (`src/main.cpp`) [50].
    - `#include "sema/query.h"` and `<sstream>`.
    - `USAGE` (line 36): the synopsis line `       cove query <kind> <name | file:line[:col]> [<file>]` after the `cove run` line, the command line after `test` (line 51), and editor-unsaved-buffers' `--unsaved` line starting `check, query:`.
    - `Options` (line 132): `query_kind` and `query_subject` with a doc comment; `index` becomes `std::ostream *index = nullptr;` with its doc comment saying where the index goes.
    - `parse_options` (line 216): `--index` sets `opts.index = &std::cout;`; before the `opts.entry.empty()` branch (line 259), `else if (opts.command == "query" && opts.query_subject.empty())` stores the first positional argument in `query_kind` and the second in `query_subject`.
    - `check_mode_options` (line 279): the two misuse rules of [Public API](#public-api) first; editor-unsaved-buffers' rule becomes `opts.unsaved && opts.command != "check" && opts.command != "query"` with the message `'--unsaved' belongs to 'cove check' and 'cove query'`; the `--index` rule tests `opts.index != nullptr`.
    - `generate_c` (line 442) takes `std::ostream *index` and writes `write_index(program, *index)` when it is not null and resolution succeeded; `build` (line 482), `build_and_run` (line 567, `nullptr`), `build_project` (line 592) and `test_project` (line 633) pass `opts.index`.
    - `run_program` (line 703): `int errors_before = cove::error_count();` first, compared at line 719.
    - `run_query` as [Internal Structure](#internal-structure) shows, after `run_program`, with a doc comment.
    - `run_project` (line 805): after `load_project`, `run_query` for `query`, else `run_program`. `main`: add `"query"` to `known_command` (line 825); line 847 calls `run_query(opts, nullptr, {})` for `query` on a file.
    - Check: `make` (clang-tidy gate); in the fixture of [Expected Behaviour](#expected-behaviour), `build/debug_checked/cove query def twice` prints its line.
4. **Query tests** (`tests/project/test_query.sh`, new, license header, `source "$(dirname "$0")/lib.sh"`). Write the fixture with heredocs, then assert each case of [Expected Behaviour](#expected-behaviour) marked "test" with `prints` and `fails` from `lib.sh`; a case whose output holds an absolute std path checks with `grep -qF` on the line's start instead.
5. **The MCP server** (`tools/cove_mcp.py`, new) [75].
    - `#!/usr/bin/env python3`, the license header, a module docstring like `perf2cpuprofile.py`'s (what it is, installed as `cove-mcp`, Python 3.9 and its standard library).
    - Constants with comments: `PROTOCOL_VERSION = "2025-06-18"` (the revision written against, answered when the client asks for none), `QUERY_TIMEOUT_S = 120` (only stops a hung cove; a 40,000-line project answers in under a second), `KINDS`, a dict from each kind to its tool description.
    - Functions, typed and documented as the conventions ask: `cove_path()` (a relative `$COVE` made absolute with `os.path.abspath` at start-up, before any call changes directory), `tools()`, `call_tool(name, arguments)`, `handle(message)` (returns the answer or `None` for a notification), `main()`, which reads stdin line by line, writes each answer as one line of JSON and flushes.
    - `initialize` answers with the client's `protocolVersion` when it gives one, else `PROTOCOL_VERSION`. A line that is not JSON gets the error `-32700` with `id` null.
    - The descriptions tell an agent when to use each tool, as codegraph's do, for example `cove_callers`: "Which functions call a Cove function or method, from both the program and its tests. Use instead of grepping for the name." Each names the subject's forms (`twice`, `Point::sum`, `geo::twice`, `FILE:LINE[:COL]`; a file for `cove_outline`).
    - Check: `python3 -m py_compile tools/cove_mcp.py`.
6. **Install** (`Makefile`, the `install` rule at line 103): `install -m 755 tools/cove_mcp.py $(DESTDIR)$(PREFIX)/bin/cove-mcp` after the converter's line; the rule's comment (line 101) names `cove-mcp` too.
7. **MCP tests** (`tests/project/test_query.sh`, at its end, only `if command -v python3 >/dev/null`): pipe the MCP cases of [Expected Behaviour](#expected-behaviour) into `COVE="$COVE" python3 "$repo/tools/cove_mcp.py"` (`repo=$(realpath "$(dirname "$0")/../..")`, as test_vscode.sh sets it) and check the answers with a short `python3 -c` that loads each line with `json.loads`. The single-file case runs with `COVE` relative to the test's directory (`realpath --relative-to=. "$COVE"`).
8. **User documents.**
    - `docs/build.md`, Commands (line 117): a row `| \`cove query KIND SUBJECT\` | answer a question about the program's names from its index ([Queries](#queries)) | same, the file after the subject |`; Options: editor-unsaved-buffers' `--unsaved` row says `cove check` and `cove query`.
    - `docs/build.md`, a new section `## Queries` after The editor index and before Testing: what `cove query` checks (both builds, again for each query, quietly, with the note); the subject forms with the table of [A subject is a name or a place](#a-subject-is-a-name-or-a-place) cut to four rows; the kinds table; one example answer per kind from the fixture; the exit statuses; then `### For AI agents`: `cove-mcp`, its seven tools, the `.mcp.json` that registers it (`{"mcpServers": {"cove": {"command": "cove-mcp"}}}`), `COVE` to choose the compiler, and two sentences an agent's instructions can carry ("For `.cove` files use the `cove_*` tools instead of grep and reading files: `cove_def` and `cove_show` for a declaration, `cove_refs` and `cove_callers` before changing one.").
    - `README.md`: the install comment (line 101) names `cove-mcp`; the documents table (near line 89) gains `| Let an AI agent ask about a program's names | [Queries](docs/build.md#queries) |`.
9. **Project documents and this repository's agents.**
    - `ARCHITECTURE.md` item 7: after the `cove check --index` paragraph's first sentence, `cove query` (`Options::query_kind`, `query_subject`, `run_query`: the program and the test build checked in turn with the index in a string, `set_diagnostics_quiet`, `run_program`'s `errors_before`), and `answer_query` in `src/sema/query.cpp`, which reads the index text (records, function `block` lines, `implements`, `impl` and `member` lines) and answers the seven kinds; and `tools/cove_mcp.py`, the MCP server over it.
    - `CLAUDE.md`: the CLI bullet becomes `cove init|build|run|clean|emit|check|deps|test|query [-j N]`; Architecture item 7 ends "…`cove check` and its `--index`, `cove query`."; the `make PROFILE=release install` bullet adds "`tools/cove_mcp.py` as `cove-mcp`"; the section `## Querying Cove code` of [This repository's agents use `cove-mcp`](#this-repositorys-agents-use-cove-mcp-over-the-in-repo-build), after Building and testing, as written there.
    - `.mcp.json`, new, at the repository root, exactly as that decision gives it (JSON, so no license header). Check: `python3 -m json.tool .mcp.json`.
    - `.agents/ssot/agent-queries.md`, new, in the shape of the other area files: a one-line summary ("`cove query` answers seven kinds from both builds' indexes, checking again for each query; `cove-mcp`, a Python MCP server, offers them to agents."), `## Decisions` (user decisions 1 and 4, dated 2026-11-29, the second marked "accepted the recommendation"), `## Plan choices` (one clause per Architecture Decision, marked as the plan's), `## Known gaps` (the gaps of [Potential Challenges](#potential-challenges) marked "gap").
    - `.agents/ssot/README.md`: after the Editor scope completion line (or the Editor refactoring line, when editor-rename has added it), `- [Agent queries](agent-queries.md): \`cove query\` (def, show, refs, callers, callees, impls, outline) from both builds' indexes, checked again for each query; \`cove-mcp\` offers them to agents over MCP.`
10. **Verify** as [Verification](#verification) says.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/support/diag.h` |
| Modify | `src/support/diag.cpp` |
| Create | `src/sema/query.h` |
| Create | `src/sema/query.cpp` |
| Modify | `src/main.cpp` |
| Create | `tools/cove_mcp.py` |
| Modify | `Makefile` |
| Create | `.mcp.json` |
| Create | `tests/project/test_query.sh` |
| Modify | `docs/build.md` |
| Modify | `README.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `CLAUDE.md` |
| Create | `.agents/ssot/agent-queries.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

**The fixture** (test), a project `query` (`[project]` / `name = "query"`): the `nav` fixture of editor-navigation-providers with a doc comment on `twice`, and a test file. `source/geo.cove`:

```cove
struct Point {
    int x;
    int y;
}

struct Square {
    int side;
}

trait Area {
    int area() const;
}

impl Point {
    int sum() const {
        return self.x + self.y;
    }
}

impl Area for Point {
    int area() const {
        return self.x * self.y;
    }
}

impl Area for Square {
    int area() const {
        return self.side * self.side;
    }
}

/** Twice the area of `shape`. */
int twice<T: Area>(const T *shape) {
    return 2 * shape.area();
}
```

`source/main.cove`:

```cove
import geo { Point, Square, twice };

int total(const Point *p) {
    return p.sum() + p.area();
}

int main() {
    Point p = { .x = 2, .y = 3 };
    Square s = { .side = 4 };
    int all = total(&p) + twice<Square>(&s);

    all = all - 43;

    return all;
}
```

`source/geo_test.cove`:

```cove
import geo { Point };
import std::test;

[[test]]
void sums() {
    Point p = { .x = 1, .y = 2 };
    test::check(p.sum() == 3);
}
```

**Answers** (test; each is the whole stdout, nothing on stderr, status 0):

| Command | Output |
|---|---|
| `cove query def twice` | `source/geo.cove:33:5: function twice: int twice<T: Area>(const T *shape)` |
| `cove query def area` | `source/geo.cove:11:9: method area: int area() const;` / `source/geo.cove:21:9: method Point::Area::area: int area() const` / `source/geo.cove:27:9: method Square::Area::area: int area() const` |
| `cove query def geo::Point::sum` | `source/geo.cove:15:9: method Point::sum: int sum() const` |
| `cove query def Point::x` | `source/geo.cove:2:9: property Point::x: int x;` |
| `cove query def source/main.cove:10:27` | the line of `def twice` |
| `cove query def source/main.cove:10` | `source/main.cove:10:9: variable all: int all = total(&p) + twice<Square>(&s);` |
| `cove query refs twice` | `source/main.cove:1:29: import geo { Point, Square, twice };` / `source/main.cove:10:27: in main: int all = total(&p) + twice<Square>(&s);` |
| `cove query refs Point::sum` | `source/main.cove:4:14: in total: return p.sum() + p.area();` / `source/geo_test.cove:7:19: in sums: test::check(p.sum() == 3);` |
| `cove query refs Point::x` | `source/main.cove:8:18: in main: Point p = { .x = 2, .y = 3 };` / `source/geo.cove:16:21: in Point::sum: return self.x + self.y;` / `source/geo.cove:22:21: in Point::Area::area: return self.x * self.y;` / `source/geo_test.cove:6:18: in sums: Point p = { .x = 1, .y = 2 };` |
| `cove query refs area` | `source/main.cove:4:24: in total: return p.sum() + p.area();` / `source/geo.cove:34:22: in twice: return 2 * shape.area();` |
| `cove query refs source/main.cove:8:11` (the local `p`) | `source/main.cove:10:22: in main: int all = total(&p) + twice<Square>(&s);` |
| `cove query callers twice` | `source/main.cove:7:5: function main: calls on line 10` |
| `cove query callers Point::sum` | `source/main.cove:3:5: function total: calls on line 4` / `source/geo_test.cove:5:6: function sums: calls on line 7` |
| `cove query callers Point::Area::area` | `source/main.cove:3:5: function total: calls on line 4` / `source/geo.cove:33:5: function twice: calls on line 34` |
| `cove query callers Square::Area::area` | `source/geo.cove:33:5: function twice: calls on line 34` |
| `cove query callers main` | `(none)` |
| `cove query callees total` | `source/main.cove:3:5: function total: int total(const Point *p)` / `  source/geo.cove:15:9: method Point::sum: int sum() const` / `  source/geo.cove:21:9: method Point::Area::area: int area() const` |
| `cove query callees twice` | `source/geo.cove:33:5: function twice: int twice<T: Area>(const T *shape)` / `  source/geo.cove:11:9: method area: int area() const;` |
| `cove query callees area` | the three declaration lines of `def area`, each followed by `  (none)` |
| `cove query impls Area` | `source/geo.cove:20:15: impl Area for Point` / `source/geo.cove:26:15: impl Area for Square` |
| `cove query impls Point` | `source/geo.cove:14:6: impl Point` / `source/geo.cove:20:15: impl Area for Point` |
| `cove query impls area` | `source/geo.cove:21:9: method Point::Area::area: int area() const` / `source/geo.cove:27:9: method Square::Area::area: int area() const` |
| `cove query impls twice` | `(none)` |
| `cove query outline source/main.cove` | `source/main.cove:3:5: function total: int total(const Point *p)` / `source/main.cove:7:5: function main: int main()` |

`cove query outline source/geo.cove` (test) prints eight declaration lines: `Point`, `Square`, `Area` (`interface Area: trait Area`), the trait's `area`, `Point::sum`, `Point::Area::area`, `Square::Area::area`, `twice`.

`cove query show twice` (test):

```text
source/geo.cove:33:5: function twice: int twice<T: Area>(const T *shape)
   32 | /** Twice the area of `shape`. */
   33 | int twice<T: Area>(const T *shape) {
   34 |     return 2 * shape.area();
   35 | }
```

`cove query show Point` (test):

```text
source/geo.cove:1:8: struct Point: struct Point
    1 | struct Point {
    2 |     int x;
    3 |     int y;
    4 | }
```

**Where cove runs and what it reads** (test):

- From `source/`: `cove query outline main.cove` prints the two lines of `outline source/main.cove`: the file is taken from the start directory, the output keeps the project's spelling.
- A single file: `cove query callers twice one.cove`, with `one.cove` holding `int twice(int x) {` / `    return 2 * x;` / `}` / blank / `int main() {` / `    return twice(0);` / `}`, prints `one.cove:5:5: function main: calls on line 6`.
- `--unsaved`: with `source/main.cove`'s text on stdin plus a line `int thrice(int x) { return 3 * x; }` at its end (line 16), `cove query --unsaved def thrice` prints `source/main.cove:16:5: function thrice: int thrice(int x) { return 3 * x; }` (the `{` is not trailing, so it stays), and the file on disk is unchanged.
- A library with tests: after removing `source/main.cove`, `cove query refs Point::sum` prints only the `geo_test.cove` line.

**Errors** (test):

| Case | Result |
|---|---|
| `cove query refs twise` | status 1, stderr `cove: error: no declaration named 'twise' (a local is found by its place, FILE:LINE:COL)` |
| `cove query refs p` | status 1, the same message for `p` |
| `cove query def source/main.cove:2:1` | status 1, `cove: error: no name with a known declaration at source/main.cove:2:1` |
| `cove query refs` | status 2, `'query' needs a kind and a subject` |
| `cove query frob twice` | status 2, `unknown query kind 'frob'` |
| `cove query def twice --tests` | status 2, `'--tests' belongs to 'cove check'` |
| a type error added to `main.cove` (`int wrong() { Point q = 1; return 0; }` at its end), `cove query def twice` | status 0, stdout the line of `def twice`, then `note: the check found errors, so answers may be incomplete; run 'cove check' to see them`; stderr empty |
| a syntax error outside a body in `geo.cove` (`struct Broken {` at its end), `cove query def twice` | status 1, stderr only `cove: error: the check stopped before name resolution, so there is nothing to query; run 'cove check' to see why` |

**MCP** (test, with python3; requests one per line on stdin):

- `initialize` (id 1, `protocolVersion` `2025-06-18`), `notifications/initialized`, `tools/list` (id 2), `tools/call` `cove_callers` `{"subject":"twice"}` (id 3), `tools/call` `cove_def` `{"subject":"twise"}` (id 4), `tools/call` `cove_nothing` (id 5), `resources/list` (id 6), and the line `not json`: six answers with ids 1 to 6 and one with id null, as the table of [The MCP server](#the-mcp-server-is-a-python-script-over-cove-query) gives them; `tools/list` names the seven tools; id 3's text equals `cove query callers twice`'s stdout; id 4 has `isError` true and a text holding `no declaration named 'twise'`.
- `tools/call` `cove_callers` `{"subject":"twice","path":"<abs>/one.cove"}`, with `COVE` a path relative to the directory the server starts in, answers as the single-file case does.

**Manual**:

- Register `cove-mcp` in a scratch project's `.mcp.json`, start Claude Code there and ask "who calls twice?": the agent calls `cove_callers` and answers from its one line.
- After `make`, start Claude Code at this repository's root and approve the `cove` server: `claude mcp list` shows it connected, and "who calls `Vec::push`?" makes the agent call `cove_callers` with `path` `tests/std`.

---

## Verification

- No build or test run while drafting. When implementing: `make` (clang-tidy gate, ASan/UBSan) after step 3; then `make test` only through the memory-guarded wrapper: recreate `guarded-test.sh` in the scratchpad from `/home/jika/.claude/projects/-home-jika-cpp-covelang/memory/guarded-test-runs.md` if it is missing, run `guarded-test.sh <worktree> <log>` with `run_in_background`, and never run two heavy runs at once. It runs `test_query.sh` with the MCP part when python3 is installed, and the documents' code blocks and `mkdocs build --strict`.
- `python3 -m py_compile tools/cove_mcp.py`.
- Budget: `git diff main -- src/ | grep '^+' | grep -v '^+++' | grep -vE '^\+\s*(//|/\*|\*|$)' | wc -l` minus the same count for `^-` lines is at most 300; for `tools/cove_mcp.py`, `grep -vE '^\s*(#|$)' tools/cove_mcp.py | wc -l` less its docstring lines is at most 80. Past the budget by more than a few lines, stop and report instead of trimming by cleverness.
- `cove help` shows the `query` line and the synopsis.
- The manual MCP check of [Expected Behaviour](#expected-behaviour).

---

## Documentation Impact

- `docs/build.md`: Commands (row), Options (`--unsaved` row), the new Queries section with For AI agents.
- `README.md`: the install comment and the documents table.
- `ARCHITECTURE.md` item 7; `CLAUDE.md` (CLI bullet, Architecture item 7, the install bullet, the section Querying Cove code); `.mcp.json`; `.agents/ssot/agent-queries.md` and its line in `.agents/ssot/README.md`.
- No spec, tour, rationale, `docs/from-c.md` or `docs/std/` change: the language does not change. `docs/editors.md` does not change: the extension does not use `cove query`.

---

## Potential Challenges

- **The global error count across two checks**: `run_program`'s `errors_before` keeps the first build's errors from stopping the second; `generate_c`'s `error_count() == 0` only decides whether C is printed, which a check skips anyway.
- **Errors reported once per place** (`g_reported` in diag.cpp) are keyed by the `SourceFile`'s address; the second build's file may reuse the first's address and miss counting an error. Only the note can be missing; record as a gap.
- **Two checks per query** take twice a check's time, about 0.6 s at 40,000 lines; a gap if it ever matters, since a stored index would remove it.
- **clang-tidy's function size check** on `answer_query` and `run_query`: one function per kind, and `parse_index` split by line kind if the gate asks.
- Gaps to record (step 9):
    - gap: a C declaration is found by its place only, not by its name.
    - gap: a field is qualified by its type only when that type has `member` lines, which come from types the index's details name; a trait's function is printed and matched without its trait (`area`, not `Area::area`).
    - gap: a qualifier matches path segments, so `source::geo::twice` names `twice` too.
    - gap: a declaration line is cut at its first `//`, a `//` in a string included; `show` counts brackets without skipping strings and comments outside function bodies, up to 50 lines.
    - gap: `callers` counts any use of a function as a call, its address taken too, and lists no call through a function pointer or a function-like macro; a use outside every function body has no caller; a body with a syntax error has no `block` line, so its calls are missing (the call hierarchy's gaps, editor-navigation-providers).
    - gap: a file that neither build loads is not queried; a library with neither `source/main.cove` nor a test file has nothing to query.
    - gap: the check's diagnostics show only as the note; the note may be missing when an error of the second build was reported at a place the first build used.
    - gap: this repository's `.mcp.json` runs the main tree's `build/debug_checked/cove`, so in a worktree std's answers come from the main tree's `lib/std`, and before `make` every call fails with cove's absence.

---

## Critical Files

- [src/sema/index.cpp](../src/sema/index.cpp) and docs/build.md, The editor index: the format the engine reads, and what each line kind means.
- [src/main.cpp](../src/main.cpp): `Options`, `parse_options`, `check_mode_options`, `generate_c`, `run_program`, `run_project`, `main`; the precedent of `--index` and `--tests`.
- [editors/vscode/index.js](../editors/vscode/index.js): `declarationOf`, `commentOf`, and, as the series leaves it, `related` and `recordsOf`.
- [plans/editor-index-gaps.md](editor-index-gaps.md) (`implements` lines, `related`), [plans/editor-navigation-providers.md](editor-navigation-providers.md) (`impl` lines, call hierarchy, Go to Implementation), [plans/editor-unsaved-buffers.md](editor-unsaved-buffers.md) (`--unsaved`, `read_unsaved`, `load_source`).
- [src/support/diag.cpp](../src/support/diag.cpp), [src/support/source.h](../src/support/source.h).
- [tools/perf2cpuprofile.py](../tools/perf2cpuprofile.py): the precedent for an installed Python tool; [tests/project/test_index.sh](../tests/project/test_index.sh) and [tests/project/test_vscode.sh](../tests/project/test_vscode.sh): fixtures written with heredocs, `$repo`, python3 parts.

---

## Non-Goals

- **A transitive `impact` kind** (the callers of the callers, codegraph's blast radius): `refs` lists every place a change of a declaration can break, with the function it is in, and an agent follows `callers` further when it needs to.
- **Storing the index or a long-running cove**: each query checks again (see [Nothing is stored](#nothing-is-stored-each-query-checks-again)).
- **C names by name, locals by name**: by place only.
- **A machine-readable output format** (JSON, tab-separated): the grep-like lines are what agents read best; a later LSP wrapper can parse the leading place.
- **A language server, and moving the VS Code extension onto `cove query`**: the extension keeps its own readers.
- **Merging editor-extract-variable's `--extract` into `cove query`**.

---

## Addendum: The Most Common Case

An agent asked "who calls `push`?" in this repository's std and its tests, measured on `main` at `b90856b`:

| | grep and read | `cove query callers Vec::push` |
|---|---|---|
| Calls | `grep -rn '\bpush\b' lib/std tests/std`, then reads around the hits | one |
| Output read | 34 lines, 2.6 KB (about 700 tokens), mixing `Vec::push`, `SmallVec::push`, declarations, doc comments and calls, none saying which function holds it; then the five files hold 45 KB (about 11,000 tokens), of which an agent reads a few hundred lines (about 3,000 to 6,000 tokens) to find the enclosing functions | one line per calling function, about 20 tokens each, `Vec`'s only |
| Round trips | 3 to 6 model turns, a few seconds each | 1 turn; cove itself takes about 0.1 to 0.2 s for the two checks, estimated from editor-unsaved-buffers' measurements |

In the fixture of [Expected Behaviour](#expected-behaviour), `cove query callers Point::Area::area` prints two lines, about 40 tokens, naming `total` and `twice`; `grep -rn area source/` prints six lines (three declarations of different functions named `area`, a doc comment and two calls), none naming the function a call is in.

---

## Notes

[^budget]: Estimated shares. `src/`: quiet diagnostics 5; the engine 235 (structures 20, parsing the index 30, source text and declaration lines 15, places and file comparison 18, names and scope paths 25, groups, call keys and blocks 20, declaration lines 10, `def` and `outline` 8, `show` 25, `refs` 10, `callers` 18, `callees` 14, `impls` 15, `answer_query` and the subjects 7); the driver 50 (usage 3, options and parsing 6, mode rules 5, the index pointer 2 net, `errors_before` 1, `run_query` 25, dispatch 3, includes and the kind check 5). Total about 290 of 300. `tools/`: about 76, one of them making a relative `$COVE` absolute. Precedents: editor-index added 290 code lines to `src/`, editor-extract-variable and editor-extract-function budget 190 and 150.

[^precedent]: The search looked for an existing command that answers questions about a checked program: `cove check --index` is the one, with an option checked by `check_mode_options` and a call in `generate_c`; its readers, `index.js` and `completion.js`, answer navigation from the index text of several checks, combining both builds (editor-index-gaps). `cove query` is a new command rather than an option of `cove check`, because its arguments are a kind and a subject, not a file, and it runs two checks.

[^no-store]: The brief proposed an index left on disk by a check, read by queries in milliseconds, and asked how staleness would be handled. Storing it needs a file format on disk, a key (the digest of every loaded file, the cove executable and the options, as the header cache's), a fallback to checking when the key differs, and a choice of who writes it. That is about 40 lines more to save 50 to 300 ms per query, which an agent's turn of several seconds does not notice. Checking each time is always right and needs none of it.

[^quiet]: An agent reads stderr too when it runs cove through a shell, and both checks would report a shared module's errors twice. The note keeps the answer short and points at `cove check`, which prints each error once with its source line.

[^one-engine]: The extension's navigation runs in VS Code's process on indexes it already holds, answering as the cursor moves; calling `cove query` there would add a process per request and change nothing the user sees. Agents, and editors without Node, cannot run the extension's JavaScript, so the rules are written again in C++, about 70 of the engine's lines. A later LSP wrapper for other editors calls `cove query`, so they share that one engine. The two implementations follow the same rules, which the plans state, and their tests use the same fixture shape.

[^mcp-python]: A server inside cove (`cove mcp`) would need a JSON reader and writer in C++, about 150 lines the project does not have; Python's standard library has `json` and `subprocess`. `tools/perf2cpuprofile.py`, installed as `cove-perf2cpuprofile`, is the precedent for a Python tool shipped with cove. A Python engine (the whole query in Python over `cove check --index`, about 150 lines and no C++ change) was rejected: every query would need Python, the container images that run cove have none, and no editor could share it.

[^extract]: Putting extract under `cove query` would make one kind of seven need the live syntax tree and one build, unlike the others, and would move the extract plans' option and tests for no behaviour change. If the user later wants one command for every question, `--extract <what>:<begin>:<end>:<file>` can become `cove query extract <what>:<begin>:<end>:<file>`, with `run_query` running one check and `write_extract` called from `generate_c` as editor-extract-variable has it.

[^show-cap]: Fifty lines are about one screen and keep one declaration's answer under about 1,000 tokens; a declaration's doc comment and signature come first, which is what `show` is for, and the closing line says where the rest ends so the agent can read it. A whole function body is shown when it fits.

[^repo-mcp]: Claude Code's MCP documentation: project servers live in `.mcp.json` at the project root and need the user's approval once in an interactive session; `${VAR}` and `${VAR:-default}` expand in `command`, `args` and `env` from Claude Code's own environment, where `CLAUDE_PROJECT_DIR` is not set (it is set only in the server's), so `${CLAUDE_PROJECT_DIR:-.}` would give `.` and adds nothing over a relative path. The documentation does not say which directory a stdio server starts in; Claude Code starts it in its own working directory, the root it read `.mcp.json` from, and the manual check of Expected Behaviour confirms it for this repository. The installed `cove-mcp` was not chosen: it may be missing or older than the checkout's `cove query`, and its std is the installed copy, not the `lib/std` agents edit. `build/debug_checked/cove` is chosen over a release build because `make` builds it and every agent session here runs `make`; under ASan a query takes about twenty times a release check, one to a few seconds, still within an agent's turn.

---

## Implementation Notes

- **Budget, over: accepted by the user (2026-11-30).** By the Verification formula against the start point `feature/cove-watch`, `src/` grew by 535 code lines net against the plan's 300 (559 added, 24 removed; 510 before the user's fixes of 2026-11-30, below): `query.cpp` 425 (98 of them brace-only lines, which the plan's per-piece estimates left out, as earlier phases found for their plans, and about 20 includes, namespace and access lines), `query.h` 15, `main.cpp` +73 -17 before those fixes, `diag.cpp` and `diag.h` +15 -1 before them; in all lines, 790 against about 450 before them. Without the brace-only lines the engine is about 330 against the plan's 235: the source-text, declaration-line and subject pieces came out larger than estimated, each still one plain function. Trimmed without dropping behaviour: the scope path became one string compared by its `::` suffix (no segment vectors, no splitting of the subject), the type-argument stripper became `substr` up to `<` (containers in the index carry no type arguments, only member types do), `parse_place` became a two-step loop, and the kinds dispatch through a map. `tools/cove_mcp.py` is at 100 code lines against 80 (83 before the user's fixes), three of the first over being the audit's named JSON-RPC error codes, and the `Makefile` gains one line (and its install comment one more).
- **The type error of the note test.** The plan's `int wrong() { Point q = 1; return 0; }` is no error `cove check` reports (the C compiler would), so the note never showed; the test appends `int wrong(Point q) { return q.z; }`, which the type checker rejects, and checks the same answer, note and empty stderr.
- **Quiet diagnostics also cover `error(path, line, col, message)`**, the header errors, which print directly rather than through `report`: three lines more than the plan's step 1, else a C header's error would reach stderr during a query.
- **`Block` keeps its end as a `Place`** (`to`), so that "a block holds a place" is `from <= place && place <= to` by `Place`'s ordering, the file compared first; and `Index::impls` is a `std::set`, so that heads print sorted by place and once across both builds, where the index's sorted text would put line 9 after line 14.
- **A single file's base directory** is `fs::current_path()`, passed by `main` as `run_query`'s start directory, so that `run_query` takes one base for both modes; it is the plan's "else the cwd".
- **`outline` of a file no build loads** prints `(none)`, the rule for a kind with nothing to answer; the plan names no error for it.
- **The MCP server's edges**: a call without `subject` runs cove with an empty subject, whose misuse message comes back as an `isError` result; a cove that cannot start, or one past `QUERY_TIMEOUT_S`, gives an `isError` result with the exception's text. A call whose `path` is a file runs cove in the file's directory with its base name, so that the answer spells the file as the single-file case does.
- **README feature list**: CLAUDE.md asks a feature change to update it, so it gains a `Queries` line besides the plan's install comment and documents table, as cove-watch's `Watching` line did.
- **Commits**: `cove query` (engine, driver, quiet diagnostics and its tests) and `cove-mcp` (server, install line and the MCP part of `test_query.sh`) are separate code commits, each with its documentation commit, since the plan says the server can be left out without touching the rest.
- **Manual checks not run**: the two Claude Code checks of Expected Behaviour (Manual) need an interactive session that approves the project's server, which this run cannot start; the MCP part of `test_query.sh` exercises the same messages over stdio.
- **Audit round 1, two checks in one process.** Invariant restored: `g_reported` (diag.cpp), which reports an error once per file address, offset and message, holds only errors of the check in progress, since a file's address means nothing once its `Program` is freed. `run_query` calls the new `forget_reported_errors()` before each check, so the second check's files, which may reuse the first's addresses, count their own errors; its only reader is `error(Loc, …)`, and within one check nothing changes. Without it, an error of the second check at a reused address went uncounted, and resolution, collection and type checking, which compare error counts, could report success over unresolved names. The gap "the note may be missing" is gone from the decisions file and docs/build.md with it. No test reproduces it: ASan's quarantine keeps addresses from being reused in the debug build.
- **Audit round 1, files in an MCP subject: kept by the user (decision 2026-11-30).** Rule made explicit rather than changed: a file in a subject is relative to `path` (the project directory, or a `.cove` file's directory), which is how the answers spell files, so that a place copied from an answer works when passed back with the same `path`; std's files are absolute in answers. The `cove_outline` description said "relative to the directory the server runs in", which was wrong once `path` is given; the descriptions, docs/build.md (For AI agents) and the CLAUDE.md section now state the rule, and the MCP test passes a relative place with a file `path` from a server started in `source/`. Making subjects absolute against the server's directory, the auditor's first proposal, would have broken places copied from answers.
- **Audit round 1, smaller fixes.** The JSON-RPC error codes of `cove_mcp.py` are named constants with their source; `impls` prints heads and impl functions as it finds them, both index sets being sorted by place, instead of collecting them first (8 lines fewer).
- **Audit round 2.** ARCHITECTURE.md's driver paragraph names `forget_reported_errors` and the invariant it keeps, as CLAUDE.md asks of a change to a stage.
- **Audit round 3 (final), past the round cap: accepted by the user (2026-11-30).** Its one finding, of origin `original`, was that `show`'s 50-line cap with its closing line and the plural `calls on lines 6, 62` of `callers` had no test, since the plan marks neither case "test". It needed only test lines, so I added one single-file case, `lines.cove`, rather than leave it to the user; no source changed.
- **The real error when the checks give no index: user decision 2026-11-30.** `cove query` printed its own line, `the check stopped before name resolution…`, whenever no check printed an index, hiding why: a missing `source/main.cove` (with no test file no check ran at all), malformed `--unsaved` text, or a syntax error the quiet checks did not print. Invariant: a query that cannot answer says what `cove check` would. Quiet mode now holds each diagnostic's text instead of dropping it (`emit` in diag.cpp, the text built as a string rather than printed piecewise; `take_held_diagnostics`), `run_query` keeps the held text of the first check that reported any and prints it in place of an answer when the index is empty, its own line only when no check reported anything, and `query_builds` (split off `run_query`) runs the program's check also when there is no test file, so that it reports the missing entry file. `--unsaved` text is now read once by `run_query` before the checks, not by the first check: malformed text ends the query with its error, as it ends `cove check`, where the first check's failure to read it had left the test build answering from the saved files. test_query.sh compares the stderr of a query over a struct left open and over malformed `--unsaved` text with `cove check`'s, and checks the missing entry file with neither a `main.cove` nor a test file; the three rows failed before the fix. The known gaps "a library with neither … has nothing to query" and "the checks' diagnostics show only as the note" are gone or narrowed in the decisions file, and docs/build.md's exit-status sentence says what is shown.
- **The MCP server's malformed messages: user decision 2026-11-30.** A message that was no JSON object went to `handle` as it was, so a batch array or a number killed the server with a `TypeError`, and a call whose `arguments` was `[1]` killed it with an `AttributeError`. Invariant: every line gets an answer and the server keeps reading. `handle` answers a message that is no object with Invalid Request (`INVALID_REQUEST`, -32600, id null), and `malformed` turns `params` that are no object, a tool name that is no string and `arguments` that are no object with string `subject` and `path` into Invalid params (-32602), before any method is looked at. `call_tool` runs cove with `stdin=subprocess.DEVNULL`, so it never reads the client's requests. The MCP test gained a batch, a number, the three malformed calls and a non-string subject, then a ping that shows the server still answering, and a cove standing in as `cat`, whose call must return no text while the ping after it is still answered; they failed before the fix (the server died at the batch).
