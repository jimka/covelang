---
depends-on: [editor-accuracy-debugger]
budget: "src/: at most 35 code lines of net growth by the Verification formula, about 55 in all with comments and blank lines; tools/: 2 lines; lib/std/: one new module of 1 declaration and 4 lines in test.cove"
---

# Exactness Fixes — Implementation Plan

## Overview

Seven small fixes, each of which makes one message or one silent drop exact. Every one was checked at the stack tip (3ad0fc7) with `cove check`/`cove emit` or by reading the code. They are grouped by compiler stage, and each has one test.

| Stage | Fix | Today |
|---|---|---|
| Lexer | An unmatched quote in a directive stops at its line | `#warning don't use this` swallows the next line: `int helper(void) { return nothing_here; }` gets no error, and `helper` is not collected ([src/lex/lexer.cpp:210](../src/lex/lexer.cpp#L210)) |
| Import pre-pass | `import c <stdio.h>;` gets the `import c` message | `expected ';' after import`, at the `<` ([src/modules/imports.cpp:53](../src/modules/imports.cpp#L53)) |
| Import pre-pass | A carriage return is reported at its line and column, and a file of 4 GiB or more by its size | `cove: error: 'main.cove' contains a carriage return; …` with no place, so the editor shows a pop-up; a 4 GiB file is read whole, then called "cannot read" ([src/modules/module_graph.cpp:167](../src/modules/module_graph.cpp#L167), [src/support/source.cpp:133](../src/support/source.cpp#L133)) |
| Parser | An import after a preprocessor line names the rule | `#include <stdio.h>` above an import gives `imports must come before all declarations` ([src/parse/parser.cpp:462](../src/parse/parser.cpp#L462)) |
| Parser | `alignas` on a parameter or in a type name is an error | dropped from the generated C, silently, a compound literal's included ([src/parse/parse_decl.cpp:840](../src/parse/parse_decl.cpp#L840)) |
| `std::test` | `expect_abort` checks that the `stderr` stream writes to descriptor 2, through a new module `std::posix::io` | after `stderr = fopen(…)`, the test fails with `aborted, but printed no "x" after expect_abort` ([lib/std/test.cove:366](../lib/std/test.cove#L366)) |
| `cove-mcp` | A call with no `subject` is Invalid params | cove runs with an empty subject and its usage error comes back ([tools/cove_mcp.py:148](../tools/cove_mcp.py#L148)) |

The plan also evaluates `__func__` inside a macro's expansion, which gives the function's C name while `__func__` written in Cove gives its Cove name. No C23 lowering can change what the expansion names, so the code stays as spec 7.4 says. The plan changes only the record of the reason (decision below).

**Size budget (hard):** `src/` grows by at most **35 code lines** net, about **55** with comments and blank lines, by `## Verification`'s formula. The estimate is about 28.[^budget] `tools/cove_mcp.py` grows by 2 lines. `lib/std/` gains `lib/std/posix/io.cove` (one declaration) and 4 lines in `test.cove`.

---

## Architecture Decisions

### Each fix follows the code beside it

Each fix changes the function that makes the decision today, in that function's idiom. None adds a stage or a mechanism. The one new helper pair, `loc_at` and `unreadable_source` in `src/support/source.cpp`, has no precedent: no function turns a byte offset into a `Loc` today (searched: `Loc{` construction sites and every `line_starts` use), and the lexer's `here()` counts as it advances.[^precedent]

### Lexer: a quote in a directive ends at its line

`lex_directive` steps over a quoted run so that a newline inside a string does not end the directive. After the run it calls `advance()` once more for the closing quote, which is the newline when the quote is unmatched. It now steps over the closing quote only when there is one: `if (peek() == c) { advance(); }`.

| Directive line | Next line | Before | After |
|---|---|---|---|
| `#warning don't use this` | `int helper(void) { … }` | part of the directive | a declaration |
| `#define Q '"'` | anything | matched, unchanged | unchanged |
| `#error can"t` at the end of the file | none | `advance()` at the end is harmless | unchanged |

### Import pre-pass: `import c <…>` is read as an `import c`

`parse_import` decides `import c` by a string literal after `c`. It also decides it by a `<` after `c`, since `<` can follow no module path. `parse_c_header` then reports, at the `<`, the message it already has: `expected a plain "header.h" string after 'import c'`.

### Import pre-pass: a carriage return has a place, a large file its size

- `read_module` reports the first carriage return with `error(loc_at(*module.file, offset), …)`, so the editor gets a squiggle at it. The message is `carriage return in a Cove source file, which must use LF line endings, not CRLF (spec 7.1)`. `cove.project`'s check ([src/project/project.cpp:316](../src/project/project.cpp#L316)) keeps its form, `cove.project:<line>: …` being that file's style.
- `load_source` checks the file's size before reading it, and refuses one of 4 GiB or more, as now but without reading 4 GiB first.
- `unreadable_source(path)` gives the reason a caller prints when `load_source` returns null: `'<path>' is 4 GiB or larger, past the largest source file Cove reads`, or `cannot read '<path>'`. The four callers that print `cannot read` use it: `read_module`, `report_unloaded_marks`, `load_project` and `QueryAnswerer::report_unloaded`.

### Parser: the import rule names preprocessor lines

`reject_unsupported_keyword`'s message becomes `imports must come before all declarations and preprocessor lines (spec 2.1)`. Spec 2.1 allows only comments, blank lines, an interpreter line and imports before an import. The old text is a prefix of the new one, so the two existing `expect` files still match.

### Parser: `alignas` where it aligns nothing is an error

`check_specifiers_allowed` reports an alignment specifier in two contexts, at `spec.loc`, with `fatal` as its storage-class check does:

| Context | Example | Error |
|---|---|---|
| `DeclContext::Param` | `int g(alignas(8) int x)` | `'alignas' cannot apply to a parameter (C23 6.7.5)` |
| `DeclContext::TypeName` | `sizeof(alignas(8) int)`, `(alignas(8) int)1`, `(alignas(32) int[2]){ 1, 2 }` | `'alignas' cannot stand in a type name: C23 allows it only on a compound literal's type, which Cove does not support (spec 7.1)` |

Declarations, block declarations, `for` declarations and members keep their alignment, which the printer writes ([src/backend/c_printer.cpp:898](../src/backend/c_printer.cpp#L898)). A typedef, a function or a bit-field with `alignas` stays the C compiler's error, at the mapped line, since Cove prints it.

C allows a parameter's alignment nowhere, and a type name's only on a compound literal (C23 6.7.5). gcc 13 and clang 18 reject both.[^c-rule] For a compound literal, Cove rejects what C23 allows, with a row in spec 7.1's table, rather than printing it.[^compound-literal] The type name's message covers both cases, since `check_specifiers_allowed` runs before the `)` that tells a cast from a compound literal.

### `std::posix::io` declares `fileno` in Cove

The user decided on `std::posix::io` (2026-12-02): a module for POSIX's additions to `stdio.h`, which `-std=c2x` hides, starting with `fileno`. It declares each one in Cove with POSIX's signature and its C name, as `test_mocks.sh` declares `[[export("sensor_version")]] int version();` for a function defined in C:

```cove
/** The file descriptor `stream` reads and writes through; -1, with `errno` set, when it has none (POSIX). */
[[export("fileno")]] int fileno(FILE *stream);
```

The module imports `std::libc::io` for `FILE` and passes nothing on. Its importers import `std::libc::io` themselves for the streams.[^posix-io] The generated header `std__posix__io.cove.h` holds the prototype `int fileno(FILE *stream);`, which agrees with glibc's when a build's flags make `stdio.h` declare it too. The module has no definition, so it gets no `.c` file.

### `expect_abort` checks the stream before the descriptor

After `fflush(nullptr)`, `expect_abort` calls `posix_io::fileno(stderr)`. When that is not `STDERR_FILENO`, it ends the test through `misused` with `expect_abort cannot tell where the test's output stands: the stderr stream does not write to descriptor 2`. The `fstat` and `lseek` of descriptor 2 follow, unchanged.

| Test (`tests/project/test_cove_test.sh`) | What it does before `expect_abort("x")` | Verdict |
|---|---|---|
| `reassigns_stderr` | `stderr = fopen("elsewhere.txt", "w")` | `expect_abort cannot tell where the test's output stands: the stderr stream does not write to descriptor 2` (was `aborted, but printed no "x" after expect_abort`) |
| `reopens_stderr` | `freopen(…, stderr)`: glibc keeps descriptor 2, which now names another file | unchanged: `… descriptor 2 is not the log cove's runner opened` |
| `points_stderr_elsewhere` | `dup2(pipe, STDERR_FILENO)` | unchanged |

### `cove-mcp`: a missing `subject` is a malformed call

`malformed` returns `arguments must hold a subject` for a `tools/call` of a known tool whose arguments have no `subject`. The tool schemas mark `subject` required, and the user's decision (agent-queries.md, 2026-11-30) answers a call whose arguments are of the wrong shape with Invalid params (-32602). An unknown tool keeps its own `unknown tool '<name>'` answer.

### `__func__` in a macro's expansion keeps C's meaning

No change to the lowering. The expansion's text spells `__func__`, so only a declaration or macro of that identifier could change what it names. C reserves every identifier that starts with `__` (C23 7.1.3), and the lowering must keep the C23 meaning (lowering.md). A `static const char` per function with a name of Cove's cannot be reached, since the expansion does not spell that name.[^func]

The ssot gap line is rewritten from "a question for the user" to this reason, and the rationale's "not chosen" bullet gains the static-name variant. Spec 7.4 already states the rule.

---

## Public API

```cpp
// src/support/source.h, after struct Loc
/** The place of byte `offset` of `file`: its 1-based line and column, counted in bytes as the lexer counts them. */
Loc loc_at(const SourceFile &file, uint32_t offset);

/** Why load_source returned null for `path`: its size of 4 GiB or more, or "cannot read '<path>'". */
std::string unreadable_source(const std::string &path);
```

```cove
// lib/std/posix/io.cove, module std::posix::io
[[export("fileno")]] int fileno(FILE *stream);
```

---

## Implementation

```cpp
// src/support/source.cpp, anonymous namespace
/** Whether the file at `path` is too large for the 32-bit offsets of tokens and locations: 4 GiB or more. */
bool too_large(const std::string &path) {
    std::error_code ec;
    uintmax_t size = std::filesystem::file_size(path, ec);

    return !ec && size >= std::numeric_limits<uint32_t>::max();
}

Loc loc_at(const SourceFile &file, uint32_t offset) {
    auto next_line = std::ranges::upper_bound(file.line_starts, offset);
    auto line = static_cast<uint32_t>(next_line - file.line_starts.begin());

    return Loc{&file, offset, line, offset - file.line_starts[line - 1] + 1};
}
```

`file_size` returns `static_cast<uintmax_t>(-1)` on error, so `!ec` must be tested. `load_source`'s branch becomes `} else if (too_large(path) || !read_file(path, file->text)) {`, and its after-read size check (lines 131-135) goes, with its comment moved onto `too_large`.

---

## Ordered Implementation Steps

1. **`src/lex/lexer.cpp`, `lex_directive` (line 210).** Replace the `advance();` after the quote loop with `if (peek() == c) { advance(); }`, on three lines, with the comment `// An unmatched quote ends at the line's end, as the directive does.` Check: `grep -n 'peek() == c' src/lex/lexer.cpp` prints one line.

2. **`src/modules/imports.cpp`, `parse_import` (lines 53-54).** `is_c_header` becomes `_tok.kind == TokenKind::Identifier && _tok.text == "c" && (peek().kind == TokenKind::StringLiteral || peek().is("<"))`, with the comment `// A '<' follows no module path: 'import c <stdio.h>' is a header written as C writes it.` Check: `grep -n 'peek().is("<")' src/modules/imports.cpp` prints one line.

3. **`src/parse/parser.cpp`, `reject_unsupported_keyword` (line 462).** The message becomes `imports must come before all declarations and preprocessor lines (spec 2.1)`. Check: `grep -rn 'before all declarations (spec' src/` prints nothing.

4. **`src/support/source.h`, `src/support/source.cpp`.**
    - Declare `loc_at` and `unreadable_source` after `struct Loc`, as in `## Public API`.
    - In `source.cpp`, add `too_large` to the anonymous namespace and define `loc_at`, as in `## Implementation`. Define `unreadable_source` as one `return`: `too_large(path) ? "'" + path + "' is 4 GiB or larger, past the largest source file Cove reads" : "cannot read '" + path + "'"`.
    - In `load_source`, test `too_large(path)` before `read_file`, and delete the check after the read (lines 131-135).
    - Check: `grep -n 'numeric_limits<uint32_t>' src/support/source.cpp` prints one line, in `too_large`.

5. **`src/modules/module_graph.cpp`, `read_module` (lines 156-173).**
    - `error_general("cannot read '" + path + "'")` becomes `error_general(unreadable_source(path))`.
    - The carriage-return check becomes: `size_t carriage_return = module.file->text.find('\r');`, then, when it is not `npos`, `error(loc_at(*module.file, static_cast<uint32_t>(carriage_return)), "carriage return in a Cove source file, which must use LF line endings, not CRLF (spec 7.1)")`, `_ok = false;` and `return;`.
    - Check: `grep -n 'contains a carriage return' src/modules/module_graph.cpp` prints nothing.

6. **The other `cannot read` callers.** Each prints `unreadable_source(…)` instead:
    - `src/sema/tests.cpp:211`, in `report_unloaded_marks`: `unreadable_source(path)`;
    - `src/project/project.cpp:311`, in `load_project`: `unreadable_source(PROJECT_FILE)`;
    - `src/sema/query.cpp:354`, in `report_unloaded`: `unreadable_source((fs::path(_base_dir) / file).string())`.
    - Check: `grep -rn "\"cannot read '\" + " src/` prints only `unreadable_source`'s line.

7. **`src/parse/parse_decl.cpp`, `check_specifiers_allowed` (line 840).** After the `storage_ok` check, add:
    - `bool aligned = spec.align_type != nullptr || spec.align_expr != nullptr;`
    - for `aligned && ctx == DeclContext::Param`: `fatal(spec.loc, "'alignas' cannot apply to a parameter (C23 6.7.5)")`;
    - for `aligned && ctx == DeclContext::TypeName`: `fatal(spec.loc, "'alignas' cannot stand in a type name: C23 allows it only on a compound literal's type, which Cove does not support (spec 7.1)")`.
    - Add a comment above them: `// A parameter or a type name keeps no alignment, and C allows one only on a compound literal's type (C23 6.7.5).`
    - Check: `grep -c "'alignas' cannot" src/parse/parse_decl.cpp` prints 2.

8. **`lib/std/posix/io.cove` (new).** The license header, then the comment `// POSIX's additions to stdio.h, which -std=c2x hides, declared with POSIX's signatures so that no feature-test macro is needed; see the standard library reference, docs/std/posix.md in the Cove repository.` (wrapped at 120 columns), `import std::libc::io;`, a blank line, and the doc comment and declaration of `## Public API`. Check: `grep -c 'export("fileno")' lib/std/posix/io.cove` prints 1.

9. **`lib/std/test.cove`.**
    - Add `import std::posix::io as posix_io;` after `import std::posix::unistd;` (line 13). The alias is needed because `std::libc::io` also ends in `io` (spec 2.5).
    - In `expect_abort`, after `fflush(nullptr);` (line 368), add the `fileno` check of the decision, before `struct stat file = {};`. Add to the comment at lines 366-367: `The stderr stream must write to descriptor 2, as an abort's text goes through it.`
    - Check: `grep -n 'posix_io::fileno(stderr)' lib/std/test.cove` prints one line.

10. **`tools/cove_mcp.py`, `malformed` (line 148).** Before `return ""`, add `if method == "tools/call" and params.get("name") in TOOLS and "subject" not in arguments: return "arguments must hold a subject"`, on two lines. Extend the docstring: `or a known tool's arguments hold no subject`. Check: `grep -n 'must hold a subject' tools/cove_mcp.py` prints one line.

11. **Tests.** As listed in `## Expected Behaviour`.
    - Create `tests/errors/directive_unmatched_quote/`, `tests/errors/import_c_angle/`, `tests/errors/import_after_include/`, `tests/errors/alignas_parameter/` and `tests/errors/alignas_type_name/`, each a `main.cove` and an `expect`.
    - Update `tests/errors/crlf_line_endings/expect`.
    - In `tests/project/test_cove_test.sh`, line 326 becomes `verdict reassigns_stderr "expect_abort cannot tell where the test's output stands: the stderr stream does not write to descriptor 2"`.
    - In `tests/project/test_query.sh`, append the request `{"jsonrpc":"2.0","id":16,"method":"tools/call","params":{"name":"cove_def","arguments":{}}}` after the id-13 ping (line 378). Extend the id list at line 387 with `16`, and add `assert answers[14]["error"] == {"code": -32602, "message": "arguments must hold a subject"}, answers[14]`.

12. **Documents and decisions**, as `## Documentation Impact` lists.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/lex/lexer.cpp` |
| Modify | `src/modules/imports.cpp` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/support/source.h` |
| Modify | `src/support/source.cpp` |
| Modify | `src/modules/module_graph.cpp` |
| Modify | `src/sema/tests.cpp` |
| Modify | `src/project/project.cpp` |
| Modify | `src/sema/query.cpp` |
| Modify | `src/parse/parse_decl.cpp` |
| Create | `lib/std/posix/io.cove` |
| Modify | `lib/std/test.cove` |
| Modify | `tools/cove_mcp.py` |
| Create | `tests/errors/directive_unmatched_quote/main.cove`, `expect` |
| Create | `tests/errors/import_c_angle/main.cove`, `expect` |
| Create | `tests/errors/import_after_include/main.cove`, `expect` |
| Create | `tests/errors/alignas_parameter/main.cove`, `expect` |
| Create | `tests/errors/alignas_type_name/main.cove`, `expect` |
| Modify | `tests/errors/crlf_line_endings/expect` |
| Modify | `tests/project/test_cove_test.sh` |
| Modify | `tests/project/test_query.sh` |
| Modify | `docs/spec.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/std/posix.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/std/test.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/line-endings.md` |
| Modify | `.agents/ssot/c-standard-library.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/tests.md` |
| Modify | `.agents/ssot/asserts.md` |

---

## Expected Behaviour

All rows are automated (`make test`), except the 4 GiB row.

| Input | Result | Test |
|---|---|---|
| `#warning don't use this`, then `int helper(void) { return nothing_here; }` on line 2, then `int main(void) { return helper(); }` | `main.cove:2:27: error: 'nothing_here' is not declared (spec 2.4)` (today: exit 0) | `tests/errors/directive_unmatched_quote` |
| `import c <stdio.h>;` on line 1 | `main.cove:1:10: error: expected a plain "header.h" string after 'import c'` | `tests/errors/import_c_angle` |
| `#include <stdio.h>` on line 1, `import c "stdio.h";` on line 2 | `main.cove:2:1: error: imports must come before all declarations and preprocessor lines (spec 2.1)` | `tests/errors/import_after_include` |
| `import a;` after `int x;` | `imports must come before all declarations and preprocessor lines` (the old `expect` text still matches) | `tests/errors/import_after_decl` |
| the existing CRLF file, first `\r` at byte 16 of line 1 | `main.cove:1:17: error: carriage return in a Cove source file, which must use LF line endings, not CRLF (spec 7.1)` | `tests/errors/crlf_line_endings` (expect: that whole line) |
| a sparse file of 4 GiB (`truncate -s 4G big.cove`) | `cove: error: 'big.cove' is 4 GiB or larger, past the largest source file Cove reads`, with no 4 GiB read | manual, under `ulimit -v 2000000` |
| `int g(alignas(8) int x) { return x; }` on line 1, and a `main` | `main.cove:1:7: error: 'alignas' cannot apply to a parameter (C23 6.7.5)` | `tests/errors/alignas_parameter` |
| `int main(void) {`, then `    return (int)sizeof(alignas(8) int);` on line 2, then `}` | `main.cove:2:24: error: 'alignas' cannot stand in a type name: C23 allows it only on a compound literal's type, which Cove does not support (spec 7.1)` | `tests/errors/alignas_type_name` |
| `(alignas(32) int[2]){ 1, 2 }` and `(alignas(8) int)1` | the same type-name error | manual (`cove check`) |
| `alignas(64) char bytes[64];` in a block, `struct Aligned<T> { alignas(Pair<T, long>) char raw[16]; }` | unchanged, printed with `alignas` | `tests/std` (pool, vec, arena), `tests/run/generics` |
| `reassigns_stderr` under `cove test` | `FAIL runner::bad_test::reassigns_stderr: expect_abort cannot tell where the test's output stands: the stderr stream does not write to descriptor 2` | `tests/project/test_cove_test.sh` |
| `reopens_stderr`, `points_stderr_elsewhere` | unchanged verdicts | `tests/project/test_cove_test.sh` |
| MCP `tools/call` of `cove_def` with `"arguments":{}` | `{"code": -32602, "message": "arguments must hold a subject"}` | `tests/project/test_query.sh` |
| MCP `tools/call` of `cove_nothing` with `"arguments":{}` | still `unknown tool 'cove_nothing'` | `tests/project/test_query.sh` |

---

## Verification

- `make` (clang-tidy gate, ASan/UBSan build).
- `make test` only through the memory-guarded wrapper (`guarded-test.sh` from `/home/jika/.claude/projects/-home-jika-cpp-covelang/memory/guarded-test-runs.md`, with `run_in_background`). It covers the rows marked automated, `tests/std` in its three builds with `std::test`'s new import, and `test_vscode.sh`'s doc-comment check of `lib/std/posix/io.cove`.
- Manual: in a scratch directory, `truncate -s 4G big.cove`, then `(ulimit -v 2000000; cove check big.cove)` prints the size message and exits 1 without running out of memory. Delete the file.
- Manual: `cove check` on a file with `int *q = (alignas(32) int[2]){ 1, 2 };` in `main` gives the type-name error.
- Budget: `git diff feature/editor-accuracy-debugger -- src/ | grep '^+' | grep -v '^+++' | grep -vE '^\+\s*(//|/\*|\*|$)' | wc -l` minus the same count for `^-` lines is at most 35.

---

## Documentation Impact

- **docs/spec.md 7.1**, the table of differences from C23: add the row `` No `alignas` on a compound literal's type `` | `` `(alignas(16) int[4]){ … }` becomes a declared object, `alignas(16) int a[4] = { … };` ``.
- **docs/rationale.md** (line 974), the bullet on `__func__` in macro expansions: `` `__func__` in macro expansions as the Cove name: the expansion spells `__func__`, so only a `#define` or a declaration of that reserved identifier could change what it names (C23 7.1.3), and a `static const char` name of Cove's is not one the expansion spells; `__func__` written in Cove code is rewritten, a macro's stays C. ``
- **docs/std/posix.md**: the row `std::posix::io` | `stdio.h`'s POSIX additions, declared in Cove. After the first paragraph: `` `std::posix::io` is the exception: it declares, with POSIX's signatures, what POSIX adds to `stdio.h` and `-std=c2x` hides, starting with `fileno`, so it needs no feature-test macro, which a `stdio.h` included earlier by another module would defeat. It imports `std::libc::io` for `FILE`; import that module too for the streams. `` Add `posix_io::fileno(stderr)`, with `import std::posix::io as posix_io;`, to the bullet on qualification.
- **docs/std/README.md:21**: `` [`std::posix`](posix.md), POSIX headers by name, such as `std::posix::mman` for `sys/mman.h`, and `std::posix::io`, POSIX's additions to `stdio.h`. `` (`mkdocs.yml` already lists `std/posix.md`.)
- **docs/std/test.md**: line 85's last sentence becomes `` A text over 256 bytes, a `stderr` stream that does not write to descriptor 2, or a descriptor 2 that is not the file `cove test` opened, fails the test with that reason ``. Delete the Limits bullet at lines 238-239.
- **ARCHITECTURE.md item 8**: the `misused` clause becomes `` (an overlong `expect_abort` text, a `stderr` stream that does not write to descriptor 2, by `fileno` from `std::posix::io`, or a descriptor 2 that cannot be sought and so is not the log) ``.
- **.agents/ssot/line-endings.md**: add the plan choice: the first carriage return is reported at its line and column, so the editor shows it in place (`plans/exactness-fixes.md`).
- **.agents/ssot/c-standard-library.md**: add the user decision (2026-12-02): `std::posix::io`, the user's name, mirroring `std::libc::io`, holds POSIX's additions to `stdio.h` that `-std=c2x` hides, starting with `fileno`. Plan choice: each is declared in Cove with POSIX's signature and `[[export("<name>")]]`, not reached through a feature-test macro. In `.agents/ssot/README.md`, the line for C standard library gains `; std::posix::io declares POSIX's stdio.h additions in Cove`.
- **.agents/ssot/tests.md:19**: delete the clause on `expect_abort` checking descriptor 2 rather than the `stderr` stream.
- **.agents/ssot/asserts.md:20**: the gap becomes: `` `__func__`, `__FUNCTION__` and `__PRETTY_FUNCTION__` in a macro's expansion give the function's C name (spec 7.4): only a `#define` or declaration of the reserved identifier `__func__` could change what the expansion names, which the lowering's C23 meaning rules out. `` Drop "(a question for the user)".

---

## Potential Challenges

- **Other plans edit the same functions.** `driver-process-facts` rewrites `report_unloaded_marks` and `report_unloaded`, and edits `cove_mcp.py` line 143. `pass-one-type-names` edits `parse_alignment_specifier`, beside `check_specifiers_allowed`. Steps name functions, not only lines: whichever plan lands second keeps `unreadable_source` in the rewritten function, and the alignment check reads the fields however they are filled. Pass one fills them at once for `Param` and `TypeName`, so the check sees them.
- **The CRLF excerpt prints a carriage return.** `error(Loc)` shows line 1 with its `\r`. The `expect` is a substring of stderr, so the test does not depend on how the terminal shows it.
- **`fileno` under `-D_GNU_SOURCE`.** glibc's `stdio.h` then declares `fileno` too. The two prototypes agree, and plan `c-side-clashes` treats a matching declaration as legitimate. `std::test` calls it qualified, `posix_io::fileno`, so the Cove symbol is meant.

---

## Critical Files

- [src/lex/lexer.cpp:196](../src/lex/lexer.cpp#L196) `lex_directive`.
- [src/modules/imports.cpp:42](../src/modules/imports.cpp#L42) `parse_import`, and `expect_plain_string` at line 234.
- [src/support/source.cpp:121](../src/support/source.cpp#L121) `load_source`; [src/lex/lexer.cpp:130](../src/lex/lexer.cpp#L130) `Lexer::here`, which counts the columns `loc_at` must match.
- [src/modules/module_graph.cpp:156](../src/modules/module_graph.cpp#L156) `read_module`.
- [src/parse/parse_decl.cpp:840](../src/parse/parse_decl.cpp#L840) `check_specifiers_allowed`, the precedent for the `alignas` errors; `parse_parameter_list` (line 1275) and `parse_type_name` (line 1330), which call `parse_decl_specifiers` with `Param` and `TypeName`.
- [lib/std/test.cove:352](../lib/std/test.cove#L352) `expect_abort`, `misused` at line 338.
- [tests/project/test_mocks.sh:116](../tests/project/test_mocks.sh#L116), the precedent for a Cove declaration of a C function by `[[export]]`.
- [tools/cove_mcp.py:148](../tools/cove_mcp.py#L148) `malformed`.
- `plans/pass-one-type-names.md` and `plans/driver-process-facts.md`, which touch neighbouring code.

---

## Non-Goals

- **Non-ASCII identifiers by Unicode's rules** (report group 18: any byte ≥ 0x80 is an identifier byte, so `printf(“hi”);` gives a misleading "cannot tell whether '“hi”' is declared"). The exact fix needs a design of its own: where the XID_Start/XID_Continue table comes from and which Unicode version it follows, C23's rule that identifiers are in Normalization Form C, and whether Cove or the configured C compiler decides, as gcc and clang have tables of their own. Its estimate is 150-250 lines. It goes to the user as a separate plan.
- **`alignas` on a compound literal**, which C23 allows: rejected with an error (decision above), not printed.
- **Storage-class specifiers on a compound literal** (`(static int){ 1 }`), which `check_specifiers_allowed` already rejects as "not allowed here": not in the review's findings.
- **`cove.project`'s carriage-return message** keeps its `cove.project`-wide form.

---

## Notes

[^budget]: Estimated net code lines in `src/`: `lexer.cpp` +2; `imports.cpp` +1 (the condition wraps); `parser.cpp` 0 or +1; `source.h` +2; `source.cpp` +10 (`too_large` 5, `loc_at` 5, `unreadable_source` 3, the deleted size check −3); `module_graph.cpp` +2; `tests.cpp`, `project.cpp`, `query.cpp` 0; `parse_decl.cpp` +8 (the flag, two checks with their braces, the wrapped message). About 26-28.

[^precedent]: `Lexer::here()` (lexer.cpp:130) builds a `Loc` from the counts the lexer keeps as it advances; nothing turns an offset into one later. `SourceFile::line_starts` is filled by `load_source` and read only by `line_text` and `project.cpp`'s line loop. `loc_at` counts columns in bytes, as `advance` does, so its column agrees with the lexer's.

[^c-rule]: C11 6.7.5p2 forbade an alignment attribute "in a declaration of a typedef, or a bit-field, or a function, or a parameter". C23's 6.7.5 (after defect report 444) allows an alignment specifier only in a declaration's specifiers, a member declaration and a compound literal's type name; a parameter declaration is not a declaration in that grammar. At the tip, gcc 13.3 gives "alignment specified for parameter 'x'", "alignment specified for type name in 'sizeof'" and "… in cast"; clang 18 rejects all of these and also the compound literal.

[^compound-literal]: Printing the compound literal's alignment needs two more fields on `Expr` and a visit in each walker that reads a compound literal's type (resolution, checking, the backend's dependency walk, the printer, the index and generic copies), about 20 lines, and clang 18 rejects the result. Rejecting it is one check in a function that already rejects other compound-literal specifiers C23 added, and spec 7.1 then says so. This is a plan choice, open to the user's review.

[^posix-io]: A Cove declaration, not `#define _POSIX_C_SOURCE` before an `import c "stdio.h"`: a module that includes `stdio.h` earlier in the program fixes its declarations first, and a header's include guard then defeats the macro silently (the coordinator's note, open to the user's correction). Passing `FILE` on with `export import std::libc::io { FILE };` is not needed: `FILE` is a parameter type, std's rule passes on the types an API returns, and every caller already imports `std::libc::io` for `stderr`.

[^func]: C23 6.4.2.2 declares `__func__` implicitly, as if `static const char __func__[] = "name";` followed each function body's opening brace. The C compiler resolves the expansion's `__func__` to that declaration, or to a user's declaration or macro of the same identifier. The options considered: a `#define __func__ "at"` around each function, and a block-scope `static const char __func__[]`, both reserved identifiers (C23 7.1.3p2 makes them undefined behaviour); a `static const char` of a Cove-chosen name, which the expansion never spells; rewriting the macros that reach `__func__` from their definition text, which needs `#pragma push_macro`, an extension, and still redefines a header's macro; and a warning at each macro call whose expansion reaches `__func__`, which would fire at every call of an ordinary logging macro and has no fix in Cove code but passing `__func__` as an argument. Spec 7.4 already gives the expansion C's meaning, so the program does what the spec says; the change is to the recorded reason only.

## Implementation Notes

1. **Drift from driver-process-facts**: `report_unloaded_marks` is now `marked_unloaded_files` (src/sema/tests.cpp), and `unreadable_source(path)` went there. `QueryAnswerer::report_unloaded` is `Querier::report_unloaded`.
2. **`tests/errors/export_import_after_decl/expect` changed too**, which the Files table does not list: it held the whole old message with `(spec 2.1)`, which is not a part of the new one, so it now holds the new message. `import_after_decl`'s shorter text still matches unchanged.
3. **`unreadable_source` takes the name to print beside the path it tests** (audit round 3): the plan's call in `Querier::report_unloaded`, `unreadable_source((fs::path(_base_dir) / file).string())`, would have named the absolute path cove started in, where the message, its two neighbours in the same function and docs/build.md (Queries) name the subject's spelling, `source/none.cove`. `unreadable_source(path, name)` tests `path` and names `name`; the other three callers pass the path as both.
4. **Added to the scope by the coordinator: the probes and `c_target` say why the compiler could not be started.** `run_captured` gave `cannot run '<argv0>': <reason>` in `err`, which the probes left out (driver-process-facts Note 12). It now gives the reason alone, as `start_failure` says it, or `cannot create a temporary file for its output`, and each caller adds its context, as `report_cc_failure` does: the probes and `c_target` `the C compiler '<cc>' could not be started: <reason>`, the `#if` run `'<cc>' could not be started: <reason>`, and `pkg_config` keeps `cannot run '<argv0>': <reason>`. The two `*_unavailable` expected files and `tests/project/test_target.sh`, which pins `c_target`'s message through `cove deps`, are updated. Invariant: `run_captured`'s `err` on -1 is a reason without context; its four callers add theirs.
5. **The 4 GiB check without `ulimit -v`**: the ASan build reserves terabytes of address space for its shadow memory and cannot start under `ulimit -v 2000000`. The manual check ran `cove check` on a sparse 4 GiB file under `/usr/bin/time`: the size message, exit 1, and a peak resident size of 89 MB, so nothing was read.
6. **Documents beyond the list**: `docs/build.md` (cove-mcp's paragraph: a missing `subject` gets Invalid params), and ARCHITECTURE.md's items 1 (the carriage return's place, `loc_at`, `unreadable_source`) and 7 (`malformed`), as each stage's paragraph is updated with it; the ssot tests file's plan choices name `std::posix::io` for `fileno` beside `unistd` and `stat`.
7. **Manual checks**: `cove check` gives the type-name error for `(alignas(32) int[2]){ 1, 2 }` at 2:15 and for `(alignas(8) int)1` at 2:13; `#define Q '"'` and a block's `alignas(64) char bytes[64];` are unchanged, the latter printed with `alignas`; `#error can"t` at the end of a file without a newline reaches the C compiler's `#error`.
8. **Audit round 1 fixes**, each with the rule it restores:
    - **ARCHITECTURE.md item 5 says what `run_captured` gives now** (B1): the clause listed it among the callers that append `start_failure`'s reason; it now says `run_captured` gives the reason alone in `err` and each caller adds its context. Invariant: the stage paragraph describes `err` on -1 as Note 4 does; its readers are the paragraph's readers only.
    - **The decisions are recorded as the user made them** (B2): `tests.md` gains the user decision that `expect_abort` checks the `stderr` stream's descriptor; `c-standard-library.md` records the module's name as the user's decision and the Cove declaration with POSIX's signature as the coordinator's plan choice, with its reason, beside the `[[export]]` spelling and passing nothing on (corrected by the coordinator after the run's report); both files cite `plans/implemented/exactness-fixes.md`, the path after the last move.
    - **The porting guide has the new rejection** (B3): `docs/from-c.md`'s table of C that Cove rejects gains the compound literal with an alignment, and the rationale's Syntax changes says why it is rejected rather than printed (the plan's [^compound-literal]), as CLAUDE.md asks of a feature change.
9. **Audit round 2** closed the three findings and found none new. Of its advisories, one was fixed, since it could mislead: the rationale's sentence on the compound literal could be read as saying C23 forbids its alignment, and now says C23 forbids a parameter's and a cast's and allows a compound literal's. Footnote [^posix-io] calls the Cove declaration the coordinator's note, as the decision file now records it (Note 8).
10. **Audit round 3 (final) fix**: docs/build.md showed `cannot read 'source/none.cove'` while the code printed the absolute path (Note 3's first form). Rather than change the document, the message keeps the subject's spelling, as the function's other messages do, through `unreadable_source`'s second parameter. Invariant: every `cove query` message names a subject's file as the subject spells it; readers are docs/build.md and `test_query.sh`, which expects `cannot read 'source/none.cove'` again.
