# The Doc Comment of a Block — Implementation Plan

## Overview

A comment outside a block is about the block, never about its first member, and a comment inside a block can document the member it follows. Today `// c` above `enum { MAX = 8 };` documents `MAX`, and `cove fmt` loses that when it splits the line.

The rule moves from line numbers to items, the units that `cove fmt` puts on lines of their own. One function, `doc_comment`, now answers for Cove code in [src/sema/index.cpp](src/sema/index.cpp), and `cove fmt` places comments by the same rule ([src/format/format.cpp:667](src/format/format.cpp#L667)). C headers get the same rule for blocks ([src/sema/c_declarations.cpp:499](src/sema/c_declarations.cpp#L499)). Two known gaps of `cove fmt` close.

**Budget for `src/`: at most 40 net lines of code, and 70 net lines with comments and blank lines.** A prototype of this plan came to 40 and 61.[^prototype] The branch is `feature/doc-comment-of-a-block`, from the tip of `feature/sort-imports` (`c6bd0c768`), not from `main`.

---

## Architecture Decisions

### Decisions of the user (2027-01-01)

1. A comment above a block, in any layout, is about the block. It documents no member.
2. So is a comment after the block: `enum { MAX = 8 }; // c` is about the enum.
3. A comment attached to a member, inside the block, documents the member: `enum { MAX = 8 /* c */ };` documents `MAX`.
4. `enum {    // c` with the members on later lines: the comment is about the enum. This is the user's choice for now and open to change.
5. The fix is a small branch of its own on `feature/sort-imports`.

### The rule: a comment belongs to an item

An **item** is what `cove fmt` starts a line with: a declaration, statement, member, enumerator, or a function of an impl or trait. The parser already marks each item's first token (`TokenMark::item_start`).

- **A comment above a line** is about the item that starts that line.
- **A comment after code** is about the last item before it in the comment's own block. It must end its line or stand before a block's `}`.
- **A comment right after a `{`** that ends its line counts as standing in the block around, so it is about what the `{` belongs to.

The comment documents what its item declares, if the item's signature ends on the comment's line. An item that declares nothing documented, such as an unnamed enum, a plain impl or a call, still takes the comment, and then nothing has it. As today, a comment after code wins over one above.

| Code | Documents today | Will document |
|---|---|---|
| `// c` above `enum { MAX = 8 };` | `MAX` | nothing (the enum) |
| `enum { MAX = 8 }; // c` | `MAX` | nothing (the enum) |
| `enum { MAX = 8 /* c */ };` | nothing | `MAX` |
| `enum { A = 1, B = 2 /* c */ };` | nothing | `B` |
| `struct P { int x; }; // c` | `P` | `P` |
| `struct P { int x; /* c */ }; // d` | `P`: d | `x`: c, `P`: d |
| `// c` above `impl P { int f(void) { return 1; } }` | `f` | nothing (the impl) |
| `int f(void) { return 1; // c`, `}` on the next line | `f` | nothing (the `return`) |
| `int width; int height; // c` | `width` | `height` |
| `int x = 1; g(x); // c` | `x` | nothing (the call) |
| `// c` above `} int g(void);` | `g` | nothing |
| `void f(void) { /* c */ }` | nothing | nothing |

The last-item part replaces "the declaration that starts first" and is this plan's choice, not the user's.[^last]

### Where it belongs

`doc_comment` stays the one function that the index, the missing-docs warning and the doc statements ask. It takes the module and two byte offsets instead of comments and two lines, because line numbers cannot tell the two sides of a `}` apart. It moves to `src/sema/index.cpp`, whose header all its callers include. The precedent is `Module::token_marks`, by which the parser already tells `cove fmt` where items start ([src/program.h:165](src/program.h#L165)).

The old rule was read at six places: `Indexer::docs`, `check_c_docs`, `missing_doc`, `above_comment`, `HeaderReader::documented`, and the formatter's `Documented`. The old entry point goes away, so none of them can ask by line number. What is left of it, the search above a line, becomes `comment_above`, which `above_comment` uses directly.

### `cove fmt` keeps one `Documented` per block

`Documented` moves from the formatter into `Frame`, its record of an open block. Each frame then knows the signature of its own current item, and a comment asks the frame it stands in, or the one around after a `{`. The comparison of which declaration starts first goes away.

The parser marks every signature's end, an unnamed enum's and a plain impl's too, so the comment after such a block goes on its opening line. `end_signature` loses its `documented` parameter. The last signature of an item wins, which is right because a Cove declaration holds one name and a named struct takes no declarator (spec 7.2, 7.3): `typedef struct { int k; } Key; // c` becomes `} Key;    // c`.

### A comment before a `}` ends its line

`cove fmt` puts `/* c */` before a block's `}` at the end of the line of code before it, whether or not it documents something. Before this it got a line of its own. In `{ /* c */ }` it keeps its own line.

```cove
enum {    // about the enum
    MAX = 8    /* about MAX */
};
```

### C headers follow the same rule for blocks

A member takes no comment from above the line its struct, union or enum starts on, and none from the end of the line that this one ends on. `HeaderReader::documented` reads both lines from libclang. Everything else in headers stays as it is, so `int x; int y; /* c */` in a header still documents both.[^headers]

---

## Public API

```cpp
// src/support/source.h, replacing doc_comment(comments, first, signature)
TextRange comment_above(std::span<const Comment> comments, uint32_t first);

// src/sema/index.h
TextRange doc_comment(const Module &module, uint32_t first, uint32_t end);

// src/parse/parser_internal.h
Loc end_signature();
```

---

## Internal Structure

`doc_comment`, in `src/sema/index.cpp` outside the unnamed namespace, before the second one starts:

```cpp
TextRange doc_comment(const Module &module, uint32_t first, uint32_t end) {
    const SourceFile &file = *module.file;
    const std::vector<Token> &tokens = module.tokens;
    uint32_t line = loc_at(file, end).line();
    auto token_at = [&tokens](uint32_t offset) {
        auto at = std::ranges::lower_bound(tokens, offset, {}, [](const Token &token) { return token.loc.offset; });

        return static_cast<size_t>(at - tokens.begin());
    };

    for (const Comment &comment : module.comments) {
        const TextRange &range = comment.range;
        uint32_t at = file.line_starts[range.line - 1] + range.col - 1;
        bool closes = trimmed(file.line_text(range.end_line).substr(range.end_col - 1)).starts_with("}");

        if (range.line != line || range.end_line != line || at < end || !(comment.alone_after || closes)) {
            continue;
        }

        size_t stop = token_at(at);
        stop -= tokens[stop - 1].is("{") && !closes ? 1 : 0;  // right after a `{`, it is about what the block is of
        int depth = 0;

        for (size_t i = token_at(end); i < stop && depth >= 0; i++) {
            bool item = depth == 0 && module.token_marks[i].item_start && !tokens[i].is(";");
            depth += item || tokens[i].is("}") ? -1 : tokens[i].is("{") ? 1 : 0;
        }

        if (depth == 0) {
            return range;
        }
    }

    size_t i = token_at(first);
    auto starts_line = [&](size_t at) { return at == 0 || on_later_line(tokens[at].loc, tokens[at - 1].loc); };

    while (!starts_line(i) && !module.token_marks[i].item_start) {
        i--;
    }

    return starts_line(i) ? comment_above(module.comments, loc_at(file, first).line()) : TextRange{};
}
```

- The `for` over tokens ends with `depth` 0 only if no block closes around the declaration and no other item starts before the comment. The `;` exception is for the `;` after a `}`, which the parser marks as an item.
- The `while` finds the item that holds the declaration. It lets `int c, Error e = f();` and `for (int i = 0; …)` keep the comment above them for their names.

`HeaderReader::documented`, with a helper `lines_of(CXCursor)` in the file's unnamed namespace that returns the first and last expansion line of the cursor's extent:

```cpp
    CXCursor parent = clang_getCursorSemanticParent(cursor);
    bool member = clang_isDeclaration(clang_getCursorKind(parent)) != 0;
    auto [opens, closes] = member ? lines_of(parent) : std::pair(0U, 0U);
    unsigned first = lines_of(cursor).first;
    // the old loop over comments_of(cursor), with `&& signature != closes`
    return first != opens ? comment_above(comments, first) : TextRange{};
```

---

## Ordered Implementation Steps

Commit tests with the code they test. Commits carry no AI attribution; a hook rejects it.

1. **Write the failing tests first.** In `tests/project/test_fmt.sh`, add the table-driven test that `## Expected Behaviour` describes, after the block that starts at line 178. Run `make PROFILE=release`, then `make test ONLY='project/test_fmt'`, and see it fail because `MAX` has the comment above the enum.
2. **Split the line rule.** In `src/support/source.cpp:110` and `source.h:95`, remove `doc_comment` and keep its second half as `comment_above`, with its doc comment cut to that half.
3. **Mark every signature.** In `src/parse/parser.cpp:276` and `parser_internal.h:175`, drop the parameter of `end_signature`. Drop the arguments at `src/parse/parse_decl.cpp:521`, `:808` and `:1353`. Update the comment of `end_signature` and the one of `TokenMark::signature_end` in `src/program.h:165`: it marks every signature's end. Check: `grep -rn 'end_signature(.\+)' src/parse/*.cpp` shows only empty argument lists.
4. **Add `doc_comment`** to `src/sema/index.h` and `index.cpp` as above, with a doc comment that states the rule and links `docs/build/editor-index.md`.
5. **Switch its callers:**
    - `src/sema/index.cpp`: `_docs` becomes `std::map<Target, std::pair<uint32_t, uint32_t>>`, the offsets of the first token and of the signature's end. Change the writes at lines 2007, 2173, 2256 and 2623; the last two use `after(name).offset` and `after(label).offset` as the end. `docs()` at 2053 sorts by these pairs and calls `doc_comment(*_module, lines.first, lines.second)`. Keep its `given` set: it still gives a function's comment to the function and not to its parameters. Update the comments of `docs`, `span` and `_docs`.
    - `src/sema/collect.cpp:643`: pass `module`, `statement.loc.offset`, `statement.end.offset`.
    - `src/sema/fixes.cpp:692`: pass `module`, `group.loc.offset`, `signature_end.offset`.
    - `src/sema/fixes.cpp:70`: call `comment_above(module.comments, first.line())` and delete the comment about line 0.
6. **Change the formatter,** `src/format/format.cpp`:
    - Move `struct Documented` above `Frame`, drop its `first`, and give `Frame` a member `Documented documented`. Remove `_documented`. Add `{}` for it at the end of the initializer in `push_frame`, or clang warns.
    - `start_item`: `frame.documented = {};`.
    - Replace the function `end_signature` by two statements at its call (line 377): `_lines.back().signs = true;` and `_frames.back().documented = {piece.end_line, _lines.size() - 1};`.
    - `track_braces`, for a brace list's `{`: clear the copied frame's `documented`, and set `_lines.back().signs = false`, since a comment among the values documents nothing. Without the second, `int xs[] = { 1, // one` pushes its comment to the next line.
    - `place_comment`: `bool opening = _last.text == "{";`, then read `documented` from `_frames[_frames.size() - (opening ? 2 : 1)]`. Move the search for `next` above it. A comment ends its line if it is `alone_after`, or if `!opening` and `next` is on `piece.end_line` and `closes_block(*next)`; use that in place of `alone_after` in the condition at line 682.
7. **Change the C headers,** `src/sema/c_declarations.cpp`: add `lines_of`, use it in `documented` (499), for `first_line` and `last_line` (436–438, with `std::tie`), and in `collect_fields` (855–858).
8. **Close the two gaps.** Delete the cases `comment-above-a-split-block` and `comment-after-a-typed-discard` from `tests/gaps/formatting.txt`, and their entries from `.agents/ssot/formatting.md:78-79`. Check: `make test ONLY='gaps/*'`.
9. **Update the existing test** in `tests/project/test_fmt.sh`: the count at line 232 goes from 21 to 16. Replace the doc statement block at line 236: `[[doc(abs)]]; int z = 0; // c` is now an error, "this doc statement has no doc comment", and formats nothing wrongly; assert that error.
10. **Add the C header case** to `tests/project/test_index.sh` beside the one at line 3084.
11. **Update the documents** (`## Documentation Impact`).
12. **Measure the budget** and run `## Verification`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/support/source.h`, `src/support/source.cpp` |
| Modify | `src/program.h` |
| Modify | `src/parse/parser.cpp`, `src/parse/parser_internal.h`, `src/parse/parse_decl.cpp` |
| Modify | `src/sema/index.h`, `src/sema/index.cpp`, `src/sema/collect.cpp`, `src/sema/fixes.cpp`, `src/sema/c_declarations.cpp` |
| Modify | `src/format/format.cpp` |
| Modify | `tests/project/test_fmt.sh`, `tests/project/test_index.sh`, `tests/gaps/formatting.txt` |
| Modify | `docs/editors/checking-and-navigation.md`, `docs/build/editor-index.md`, `docs/build/commands.md`, `docs/build/projects.md`, `docs/spec/2-modules.md`, `docs/conventions/doc-comments.md`, `docs/releases.md` |
| Modify | `architecture/2-parser.md`, `architecture/3-declaration-collection.md`, `architecture/6-c-headers.md`, `architecture/7-driver.md`, `architecture/10-formatter.md` |
| Modify | `.agents/ssot/formatting.md`, `.agents/ssot/editor-index.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

All cases are testable. Each row is a file of its own. The test checks three things: the names that have a comment in `cove check --index`, the same list after `cove fmt`, and that a second `cove fmt` changes nothing. The rows are those of the table under _The rule_, and these:

| Code | Documented | Layout after `cove fmt` |
|---|---|---|
| `enum { MAX = 8 }; // c` | – | `enum {    // c` |
| `enum { MAX = 8 /* c */ };` | `MAX` | `MAX = 8    /* c */` |
| `enum { A = 1 /* a */, B = 2 /* b */ };` | `B`: b | `A = 1 /* a */,` then `B = 2    /* b */` |
| `enum {    // c`, `MAX = 8` below | – | unchanged |
| `enum E { A = 1, // c`, `B = 2 };` below | `A` | `A = 1,    // c` |
| `// c` above `struct P { int x; };` | `P` | the comment stays above |
| `struct P { union { int a; float b; /* c */ }; int z; }; // d` | `b`: c, `P`: d | each on its line |
| `struct P { union { int a; } u; // c`, `int z; };` below | `u` | `} u;    // c` |
| `impl P { int f(void) { return 1; } } // c` | – | `impl P {    // c` |
| `impl P { int f(void) { return 1; } /* c */ }` | `f` | `int f(void) {    /* c */` |
| `impl<T> P<T> { … } // c` | the impl (its head `P`) | `impl<T> P<T> {    // c` |
| `trait T { int f(void); /* c */ } // d` | `f`: c, `T`: d | each on its line |
| `int f(void) { return 1; } // c` | `f` | `int f(void) {    // c` |
| `int f(int x) { if (x) { int y = 1; /* c */ } return 2; } // d` | `y`: c, `f`: d | each on its line |
| `typedef struct { int k; /* c */ } Key; // d` | `k`: c, `Key`: d | `} Key;    // d` |
| `struct P { int x; /* a */ /* b */ };` | `x`: b | `int x;    /* a */ /* b */` |
| `int a; int xs[] = { 1, // c`, `2 };` below | – | `int xs[] = { 1,    // c` |
| `int a; int xs[] = { // c`, `1, 2 };` below | `xs` | `int xs[] = {    // c` |
| `int _, int _ = pair(); int kept = 0; // c` | `kept` | `int kept = 0;    // c` |
| `// c` above `int c, int d = pair();` | `c` | unchanged |

**Missing-docs warning:** `cove check` now warns at `f` in `// c` above `impl P { int f(void) { return 1; } }`, and no longer takes `// c` in `int f(void) { return 1; // c` for a doc comment.

**C header** (`tests/project/test_index.sh`):

```c
/* About the enum. */
enum { ONE = 1, TWO = 2 };
enum { THREE = 3 }; /* About the other. */
typedef struct { int a; } pair_t; /* About pair_t. */
struct named { int b; }; /* About named. */
int x; int y; /* Both. */
struct multi {
    int c; /* About c. */
};
```

Documented: `pair_t`, `struct named`, `x`, `y` and `struct multi.c`. Today `ONE`, `TWO`, `THREE`, `pair_t.a` and `struct named.b` are too.

---

## Verification

- While working, build with `make PROFILE=release` and run only targeted checks: `make test ONLY='project/test_fmt project/test_index* project/test_missing_docs project/test_query project/test_api_docs project/test_vscode gaps/* diagnostics/* errors/*'`.
- **No documentation of `lib/` changes.** `make PROFILE=release api-docs` leaves `git status docs/api` clean. It needs simdutf: `make simdutf`, or `PKG_CONFIG_PATH` on a built copy.
- `make test ONLY='fmt/std'` passes: `cove fmt` changes no file of `lib/` or of std's tests.
- **Budget:** in `git diff c6bd0c768 -- src`, lines added minus lines removed are at most 70. Without blank and comment lines they are at most 40.
- **At the very end, on the tip:** one full `make test`, `make lint`, and one `make test-checked`, each full run only through the guard in `~/.claude/projects/-home-jika-cpp-covelang/memory/guarded-test-runs.md`, one at a time.
- No merge, push or rebase.

---

## Documentation Impact

Write by `WRITING.md`. State the rule in full once, in `docs/build/editor-index.md`, and link to it.

- `docs/build/editor-index.md:301`: replace the rule and the sentence "documents only the declaration that starts first" by the item rule, with its difference for C headers.
- `docs/editors/checking-and-navigation.md:152`: the same replacement, in short, with the enum examples.
- `docs/build/commands.md:216-226`: the comment goes to the last item of the line, no longer the first. Rewrite the `LOW`/`HIGH` example: the comment goes after `enum {`. Remove the first four bullets of what comments can lose; the one about `} // a` and `Key; // b` stays. Say that a comment before a `}` ends the line before.
- `docs/build/projects.md:120`: "one at the end of its signature's line" gets "after the function or its `{`".
- `docs/spec/2-modules.md:301`: a comment at the end of the line counts only if no other declaration follows the statement there.
- `docs/conventions/doc-comments.md:9`: a comment above or after a block is about the block; a member's goes inside.
- `docs/releases.md`, Unreleased, _New in the tools_: one entry for what documents what, naming the doc statement that now is an error.
- `architecture/`: `2-parser.md:136` (every signature), `3-declaration-collection.md:201`, `6-c-headers.md` (a paragraph for `documented`), `7-driver.md:177-178` (`_docs`, `docs`, `doc_comment`), `10-formatter.md:25` (`Documented` per frame).
- `.agents/ssot/formatting.md`: record the five user decisions, number 4 as open to change. Rewrite the plan choices at lines 58 and 59 and remove the one at line 60. Record the last-item rule as this plan's choice. Add to `editor-index.md` the C header rule with its numbers, and adjust the `README.md` line for formatting.

---

## Potential Challenges

- **`token_marks` must be filled.** `doc_comment` runs after parsing in all its callers; `comment_above` is for those that only look above.
- **Names in the middle of a line.** `_docs` gets some names without their declaration's start. The `while` loop in `doc_comment` walks back to the item, so do not replace it by "the first token starts the line": that lost about 65 comments in `lib/` and `tests/`.
- **The translation unit's extent.** Its lines could equal a declaration's by chance, so `documented` uses the parent's lines only when `clang_isDeclaration` holds.

---

## Critical Files

- `src/program.h:140-170`, `TokenMark`, the precedent.
- `src/format/format.cpp:140-190` and `:505-745`, frames and comment placement.
- `src/sema/index.cpp:2000-2075`, `span` and `docs`.
- `src/sema/c_declarations.cpp:430-505`.
- `tests/project/test_fmt.sh:178-245`, the test to extend.
- `plans/implemented/fmt-split-and-blank-lines.md`, the design this changes.

---

## Non-Goals

- **Documenting an unnamed enum or a plain impl.** No name carries the comment, so hover has no place to show it.
- **`A = 1 /* a */, B`:** a comment before a `,` or `;` documents nothing, as today. It is a question for the user.
- **`} // a` and then `Key; // b`:** `gap:comment-before-a-joined-name` stays. Cove joins the name to the `}`, and the comment with it.
- **`/* c */ }` in C headers** documents nothing, as today. None was found in the headers measured.

---

## Notes

[^prototype]: The prototype had the code under `## Internal Structure` and the steps above. All 55 layouts tried kept their documented names through `cove fmt`, and a second run changed nothing. Of 616 targeted checks, two failed: `gaps/formatting`, for the two gaps that close, and `project/test_fmt`, for the changed count and doc statement in step 9. With those edits `test_fmt` passed. `tools/docs/gen_api.py --check` passed, so no line of `docs/api/` changes. Over std, its tests, `tests/run` and the examples, three Cove comments moved, all outside a one-line block: `tests/run/compose_rules`, `impl_function_kinds`, and the enum `TWO_BITS`.

[^last]: With "the first declaration", `enum { A = 1, B = 2 /* b */ };` would give `B`'s comment to `A`, against decision 3. Using the last item everywhere keeps one rule, lets `cove fmt` leave the comment where it stands, and closes the gap about typed discards. "First" was a plan choice of `fmt-split-and-blank-lines`, made so that a one-line struct's comment went to the struct. The block part of the new rule does that now.

[^headers]: Measured with both rules over the system headers that `lib/std` imports and 20 sets of third-party headers, among them GTK, OpenSSL, Python, Vulkan, X11, SQLite, libuv, libxml2, zstd, libclang and the Linux headers. Of 2,524 documented names in system headers none loses its comment. Of 25,896 in the others five do, and all five had the block's comment: `CXTLS_None`, `CXTLS_Dynamic` and `CXTLS_Static` of `clang-c/Index.h:2625`; `ZSTD_fast` of `zstd.h:315`, which showed "Compression strategies, listed from fastest to strongest"; and a field of `gobject.h:922`, which showed `<private>`. None gains one. Keeping the old rule for headers would save about 15 lines and keep these wrong texts.
