---
depends-on: [std-api-reference, cove-code-conventions]
---

# std Code Brought into Line with the Code Conventions — Implementation Plan

## Overview

Plan [cove-code-conventions](cove-code-conventions.md) writes `docs/conventions.md`, the code conventions for Cove. This plan brings the code of `lib/std` into line with that page:

- formatting, with the user's three rules of 2026-12-12: no one-line bodies, four spaces per level, and a blank line between the imports and the export lines;
- long functions, the order of functions, and unexplained numbers.

It adds `tools/style_check.py`, a text checker of nine formatting rules, which `make test` runs on `lib/`. It formats the Cove examples of the user documents by the same rules. It makes the page the one home of the naming and doc-comment rules, which [docs/std/README.md:60](docs/std/README.md#L60) and [docs/std/README.md:114](docs/std/README.md#L114) state today.

Function doc comments are not rewritten here. Four plans lay them out by module group, after this one: [std-doc-format-text](std-doc-format-text.md), [std-doc-format-containers](std-doc-format-containers.md), [std-doc-format-tables](std-doc-format-tables.md) and [std-doc-format-system](std-doc-format-system.md). This plan writes the doc comments of the functions it creates in the page's layout, and moves the comments that one-line declarations share, unchanged.

The deviations were measured on main (7951a0e6) and are listed in [Deviations found](#deviations-found). No public API of std changes: every name already follows the naming rule, and every fix is to formatting, comments, the order of declarations or the inside of a function.

`feature/std-api-reference` changes many doc comments in `lib/std`, the pages of `docs/std/` and `WRITING.md`'s scope. Its generator writes `docs/api/`, whose pages link each declaration's line. This plan therefore starts on main after that branch has merged, re-reads the places [step 1](#ordered-implementation-steps) lists, and regenerates `docs/api/` last.

**Budget.**

| Part | Budget |
| --- | --- |
| `tools/style_check.py` | at most 270 lines that are not blank and not comments (`grep -cvE '^\s*($\|#)'`), at most 360 lines in all |
| `tests/run.sh` | at most 20 added lines; the fixtures in `tests/style/` are tests, outside the budget |
| `lib/std` code | at most 870 added or changed lines, moves excluded: about 550 for the one-line blocks, 63 blank lines before export lines, 250 for the rest |
| `lib/std` moves | the blocks [Order inside a file](#order-inside-a-file) lists, moved unchanged: at most 1,000 lines |
| `lib/std` comments | at most 450 added or changed comment lines |
| `docs/` | `docs/std/README.md` at most 10 changed lines; `docs/conventions.md` one added sentence; the examples of [Examples in the documents](#examples-in-the-documents), at most 420 changed lines; the line number in three documents |
| `CLAUDE.md`, `.agents/ssot/` | two edited sentences; one plan-choice paragraph in each of three area files |

---

## Architecture Decisions

### A text checker for the formatting rules, beside prose_check

`tools/style_check.py` reads `.cove` files as text and reports nine formatting rules of `docs/conventions.md`. `make test` runs it on `lib/` and on two fixtures. The precedent is [tools/docs/prose_check.py](tools/docs/prose_check.py), a standard-library Python script with its fixture test in `check_profile` ([tests/run.sh:497](tests/run.sh#L497)). It checks `lib/`, so `std` and every later `ext` module, and nothing else.[^checker-scope]

Before looking at code, the checker blanks comments, block comments across lines included, and the contents of string and character literals. It then follows the braces of each file with a stack, marking each `{` as a block or a brace list:

- **A block's `{`** follows `)` and one or more spaces, optionally `const` (`) {`, `) const {`); or `else` or `do`; or a `case` or `default` label; or ends a line that starts, after attributes and `static` or `typedef`, with `struct`, `union`, `enum`, `impl` or `trait` and holds no `=` or `(`.
- **Any other `{`** opens a brace list: `= {`, `(Error){`, `{ {`, `import m { a }`, `export { … }`.

| Line | `{` is |
| --- | --- |
| `if (n == 0) {` | a block |
| `inline size_t len() const {` | a block |
| `impl<T: ops::Ord> Slice<T> {` | a block |
| `return (Error){ error::OUT_OF_MEMORY, error::STD };` | a brace list |
| `struct timespec t = {};` | a brace list |
| `default: {` | a block, which adds no indentation level |

A line **starts a statement** when the code line before it ends in `;`, in a block's `{` or `}`, or is a `case` or `default` label, or when it is the file's first code line. Every other code line is a **continuation line**.

The nine rules, each with its id:

| Id | Reports | Not reported |
| --- | --- | --- |
| `line-length` | a line of more than 120 characters (code points) | |
| `braces` | an `if`, `else`, `for`, `while` or `do` whose body is not a `{` block | `} while (c);` ending a `do` |
| `one-statement` | two `;` on one line, outside a `for (…)` header; a statement after a `case` or `default` label on its line | `default: {` |
| `block-lines` | code after a block's `{` on its line, or code before a block's `}` on its line | an empty block `{}`; `} else {`; `} while (c);`; every brace list |
| `indent` | a tab before a line's code; a line starting a statement whose indentation is not four spaces per open block; a preprocessor line not in column 1 | continuation lines; the rows of a brace list; comment lines |
| `return-blank` | a `return` whose previous line is not blank | the previous line ends in `{`, is a `case …:` or `default:` label, or is a preprocessor line; `//` lines directly above the `return` are skipped first |
| `export-blank` | the first `export` line of a file, with the `//` lines directly above it, not preceded by a blank line | a file with no import before its first `export` line |
| `comment-gap` | code followed by `//` with fewer than four spaces between | a line that is only a comment |
| `multi-line-blank` | in a function body, a statement over several lines with no blank line before it, or after it | before: the previous line ends in `{`, is a label, or is a preprocessor line such as the `#pragma` of a loop; after: the next line starts with `}` or is a label |

How `indent` counts: each open block adds one level of four spaces, except the block of a `case` or `default` label. A `case` or `default` label stands one level left of the statements of its `switch`, at the `switch`'s own indentation. A line starting with `}` stands at the level of the line that opened its block.

What counts as a function body, and as one statement, for `multi-line-blank`:

| Lines | Kind |
| --- | --- |
| the lines of a `struct`, `union`, `enum`, `impl` or `trait` block, or of a brace list | not checked |
| the lines of any other block | checked |
| `if (a) {` … `} else {` … `}` | one statement, to the `}` not followed by `else` |
| `size_t k = c ? f(x)` / `: g(x);` | one statement, to the line ending in `;` |

Doc comments are not checked here: their layout is checked from the index by plan std-doc-format-text's check, which knows each function's parameters and results.[^no-doc-rule]

### One-line blocks are opened, and their shared comments move unchanged

Each one-line block of [One-line blocks](#one-line-blocks) is written over lines, its statements, fields or enumerators one per line. The code inside does not change, so the generated C and the machine code do not either.

| Today | After |
| --- | --- |
| `size_t len() const { return self._len; }` | three lines; the doc comment above stays where it is |
| ``/** Hashes a `bool` … */`` above `impl Hash for bool { inline uint64_t hash(…) const { … } }` | `impl Hash for bool {`, then the comment, indented, above the function's three lines, then `}`. The impl line gets no comment, as std's other trait impls have none. |
| ``struct Cap4 { char n[4]; }    // `SmallList` capacity: …`` | the comment, as a `/** … */` line, above a three-line struct; the field gets the end-of-line comment `// the room for 4 elements, never read` |
| `enum Origin { FROM_START = SEEK_SET, … }` with a comment above | the enumerators one per line, each with an end-of-line comment naming its C constant |
| `enum : uint32_t { REPLACEMENT = 0xFFFD };    // U+FFFD …` | three lines, the comment on the enumerator's line |
| `struct Utf8 { compose Str bytes; }` | three lines; the field gets `// the text's bytes, valid UTF-8` |
| `case _FOLD_512: return fold_512(crc, data, size);` | the label on its line, the `return` on the next |
| `inline uint64_t match_full(Group g) { return match_free(g) ^ 0xFFFF; }    // 0xFFFF: …` | the end-of-line comment stays with the statement, on the `return` line; the hover then shows the `/** … */` above the function, which today loses to that comment |

The comment a trait impl shared with its function becomes the function's doc comment word for word. The doc-format plans give it the layout.[^moved-comments]

### Extracted helpers are called under `[[inline]]`

Each function this plan splits keeps its machine code: every call of a helper it extracts is a statement marked `[[inline]]` (spec 7.5), so the C compiler sees the body it saw before. The helper is `static` and placed just before its caller. Its doc comment has the page's sectioned layout.[^inline]

### Ports keep their boundaries

`fmt.cove`'s `scan_decimal`, `sort.cove`'s `_driftsort` and `fmt.cove`'s `eisel_lemire` are ports and stay whole, as the page's "Functions" section allows. Their doc comments already name their sources.

### Helpers first, by a stable order

In the five files that call later functions, each function moves to just before the first function or impl that calls it, together with any of its own callees that would then come after it. Every other function keeps its place, and functions that call each other keep their order. This is the page's rule "a helper comes before the first code that calls it", the user's decision of 2026-12-12.

### Line numbers that the tests and documents quote are updated in the same commit

Opening one-line blocks in `list.cove` moves `List::at`'s `assert` from line 103. Four files quote that line:

- [tests/project/test_asserts.sh:36](tests/project/test_asserts.sh#L36), with lines 43 and 53;
- [docs/spec/7-4-lowering.md:63](docs/spec/7-4-lowering.md#L63);
- [docs/std/libc.md:16](docs/std/libc.md#L16);
- [docs/build/projects.md:92](docs/build/projects.md#L92).

The commit that moves the line updates all six places to the new line. `grep -rn 'list.cove:[0-9]' tests docs` finds them again.

---

## Deviations found

Measured on main (7951a0e6) with a throwaway script over the 66 files of `lib/std`, and over `cove check --index` of a project that imports every std module. File and line numbers are of that commit; after `feature/std-api-reference` merges, find each one again by its function or declaration name, as that branch changes comment lines only.

### Formatting

- **Lines over 120 characters (5):** [sort.cove:175](lib/std/sort.cove#L175), [test.cove:204](lib/std/test.cove#L204), [test.cove:237](lib/std/test.cove#L237), [string.cove:29](lib/std/string.cove#L29), [text/utf8.cove:107](lib/std/text/utf8.cove#L107). Fix: break the comment or the expression.
- **End-of-line comments closer than four spaces (4):** [bench.cove:32](lib/std/bench.cove#L32) and [bench.cove:36](lib/std/bench.cove#L36), whose struct's field comments are also out of line with each other; [map.cove:85](lib/std/map.cove#L85); [text/utf8.cove:43](lib/std/text/utf8.cove#L43). Fix: four spaces, and line up the comments of `struct Bench`.
- **Statements over several lines without blank lines around them (11):**

    | Place | Statement | Missing |
    | --- | --- | --- |
    | [sort.cove:298](lib/std/sort.cove#L298) | `size_t k = equal ? …` | before and after |
    | [string.cove:162](lib/std/string.cove#L162) | `size_t found =` | before |
    | [string/search.x86_64.cove:249](lib/std/string/search.x86_64.cove#L249) | `Vec16u8 row = …` | before and after |
    | [string/search.x86_64.cove:413](lib/std/string/search.x86_64.cove#L413) | `__m128i bytes = n >= 4 ? …` | after |
    | [text/utf8/scan.x86_64.cove:77](lib/std/text/utf8/scan.x86_64.cove#L77) | `__m256i special = …` | before and after |
    | [text/utf8/scan.x86_64.cove:98](lib/std/text/utf8/scan.x86_64.cove#L98) | `__m128i special = …` | before and after |
    | [text/utf8/scan.aarch64.cove:26](lib/std/text/utf8/scan.aarch64.cove#L26) | `uint8x16_t special = …` | before and after |
    | [fmt.cove:654](lib/std/fmt.cove#L654) | `self.append_int(…)` before `break;` | after |
    | [fmt.cove:660](lib/std/fmt.cove#L660) | `self.append_uint(…)` before `break;` | after |
    | [bench.cove:84](lib/std/bench.cove#L84) | `printf(…)` before `continue;` | after |
    | [bench.cove:91](lib/std/bench.cove#L91) | `printf(…)` before `continue;` | after |

    A comment line directly above a statement moves with it, so the blank line goes above the comment.
- **Indentation:** none. A prototype of `indent` finds no line in `lib/std` on main.
- **No blank line between the imports and the export lines (63):** every file of `lib/std` that has export lines puts them, with their `//` comment, directly after the last import. Fix: one blank line above the comment.

### One-line blocks

217 lines hold a block's contents beside its braces: 178 one-line function bodies, 32 one-line trait impls and 7 one-line types. Seven more put a statement after a `case` label. By file:

| File | Lines |
| --- | --- |
| `list.cove` | 30 (with `Cap4`, `Cap8`, `Cap16`, `Cap32`) |
| `string.cove`, `ordered.cove` | 21 each |
| `hash.cove` | 19 (18 trait impls) |
| `test.cove` | 17 (the impls of `Show`) |
| `io.cove` | 12 (with `enum Origin`) |
| `map.cove`, `heap.cove` | 10 each |
| `text/ascii.cove`, `mem/arena.cove` | 9 each |
| `set.cove` | 8 |
| `pool.cove` | 7 |
| `map/group.aarch64.cove` | 6 |
| `slice.cove`, `map/group.x86_64.cove` | 5 each |
| `bitset.cove` | 4 |
| `text/utf8.cove` (with `Utf8` and `REPLACEMENT`), `text/simdutf.cove`, `sort.cove`, `deque.cove` | 3 each |
| `map/group/portable.cove`, `error.cove`, `bitset/popcount.x86_64.cove` | 2 each |
| `text/utf8/scan.x86_64.cove`, `mem.cove`, `hash/crc32/portable.cove`, `hash/crc32.aarch64.cove`, `fmt.cove`, `bench.cove` | 1 each |
| `case` labels with a statement | [hash/crc32.x86_64.cove:288](lib/std/hash/crc32.x86_64.cove#L288) to 291, [text/utf8/scan.x86_64.cove:220](lib/std/text/utf8/scan.x86_64.cove#L220) to 222 |

`mem.cove`'s empty body `{}` (line 93) stays.

### Small fixes

- **`constexpr` without `static` (3):** [fmt.cove:949](lib/std/fmt.cove#L949) `MAX_MANTISSA_DIGITS`, [fmt.cove:952](lib/std/fmt.cove#L952) `EXPONENT_LIMIT`, [fmt.cove:1217](lib/std/fmt.cove#L1217) `BIG_LIMBS`. A file-scope `constexpr` object is `static` already (spec 2.2), so adding `static` changes nothing but matches std's other internal constants. `ordered.cove`'s `NODE_BYTES` shows that a `static constexpr` may size a struct's array.
- **`(void)` casts with no reason (3):** [test.cove:93](lib/std/test.cove#L93) `(void)fwrite(…)`, [bench.cove:46](lib/std/bench.cove#L46) `(void)timespec_get(…)`, [mem/arena.cove:200](lib/std/mem/arena.cove#L200) `(void)self.alloc(size)`. Fix: an end-of-line comment saying why the result does not matter there.
- **A `static_assert` with a bare number:** [string.cove:52](lib/std/string.cove#L52) compares with `4 * sizeof(size_t)` and has no message. Fix: the message `"a String is 32 bytes on 64-bit targets"`, as the `Builder` assert at [string.cove:562](lib/std/string.cove#L562) has.

### Long functions

| Function | Lines of code | Split |
| --- | --- | --- |
| `_Tree::grow`, [ordered.cove:311](lib/std/ordered.cove#L311) | 59 | the loop that allocates a node per full node into `_Tree::make_split_nodes<S>(_Head *h, _Head **fresh)`, returning `(size_t, Error)` and undoing on failure; the split of one node into `_Head::split_into<S>(_Head *right, size_t mid)`, returning the median slot |
| `_Tree::rebalance`, [ordered.cove:465](lib/std/ordered.cove#L465) | 56 | the three cases into `_Head::take_from_left<S>(_Head *p)`, `_Head::take_from_right<S>(_Head *p)` and `_Tree::merge_children<S>(_Head *p, size_t k)` |
| `find_any_avx2`, [string/search.x86_64.cove:263](lib/std/string/search.x86_64.cove#L263) | 54 | building the set into `[[gnu::target("avx2")]] static _ByteSet byte_set_avx2(const char *set, size_t n)`; the path for 16 to 31 bytes into `[[gnu::target("avx2")]] static size_t find_any_avx2_under_32(const _ByteSet *s, const char *text, size_t len)` |
| `Builder::printf`, [fmt.cove:607](lib/std/fmt.cove#L607) | 45 | the literal run, the `if (*p != '%')` branch, into `static const char *append_literal_run(Builder *b, const char *p)`, returning where the scan continues; every `va_arg` stays in `printf`, as its comment requires |
| `harley_seal`, [bitset/popcount.x86_64.cove:93](lib/std/bitset/popcount.x86_64.cove#L93) | 35 | one 16-word block into `static inline void add_block(Vec4u64 *ones, Vec4u64 *twos, Vec4u64 *fours, Vec4u64 *eights, Vec4u64 *sixteens, const uint64_t *p)`, which owns the six temporaries |
| `scan_decimal` (47), `_driftsort` (33), `eisel_lemire` (30) | | kept: ports |

Each helper gets a doc comment in the page's sectioned layout. Each call of it is a statement marked `[[inline]]`: a declaration, a destructuring, an expression statement or a `return`, never a condition.

### Order inside a file

64 calls reach a function declared later outside the caller's own impl. The blocks to move:

| File | Move |
| --- | --- |
| `sort.cove` | the whole file into helpers-first order: today the public functions come first and their helpers after, in call order |
| `heap.cove` | `_least_child`, `_sift_down`, `_sift_up`, then the `_with` functions each before its plain twin, all before `struct Heap` and its impl, which call them |
| `io.cove` | the statics `drain`, `write_out` and `fail` before `impl FileWriter`; the shortcuts `write` and `write_line` after `impl File`, whose methods they call |
| `fmt.cove` | `LITERAL_STEP`, `fast_conversion`, `append_literal`, `append_c_text` and `print_rest` before `printf`'s impl; `read_eight`, `is_eight_digits` and `parse_eight_digits` before `parse_digits` |
| `hash.cove` | `_read32`, `_read64` and `_fold_long`, with the constants and helpers they use, before the impl of `Hash` for `Str` |

`sort.cove`'s `_driftsort`, `_logical_merge` and `_quicksort_stable` call each other, so they keep their relative order.

### Numbers

About 300 lines in 89 functions hold a number other than 0, 1 and 2 with no name and no comment on the line or heading its block. [Addendum: Numbers worklist](#addendum-numbers-worklist) lists the functions. For each one, the implementer applies the page's four cases first; a number none covers gets a comment heading its block or function, or a named constant. Two kinds already need nothing more than a check:

- The attribute arguments of `printf` in `io.cove`, `fmt.cove` and `test.cove` (`gnu::format(printf, 2, 3)`).
- The ports marked in the worklist, whose doc comments name the source: check that the name is there.

---

## Ordered Implementation Steps

1. **Re-read after `feature/std-api-reference` merges.** On the merged main, read:
    - `docs/std/README.md`, its Rules for every module: the "Names", "Internal names" and "Doc comments" bullets, which that branch edits.
    - `WRITING.md`'s scope and `.agents/ssot/docs-writing.md`, `std-doc-comments.md`, `std-internal-names.md` and the new `api-reference.md`.
    - `tools/docs/gen_api.py`, and how `make test` reports stale pages of `docs/api/`.
    - `docs/conventions.md`, merged by plan cove-code-conventions: its "Formatting" and "Doc comments" sections.
    - The doc comments that sit on one-line declarations of [One-line blocks](#one-line-blocks): that branch may have changed their text, which the moves of step 6 keep as it is then.

    Check: `git log --oneline -1 -- tools/docs/gen_api.py` prints a commit, and `test -f docs/conventions.md` succeeds.
2. **Write the checker.** Create `tools/style_check.py` with the license header and the shape of `tools/docs/prose_check.py` (typed functions with docstrings, a `main`). Command line: `python3 tools/style_check.py [PATH ...]`, each a `.cove` file or a directory walked for `.cove` files, default `lib`. Output: one line per finding, `<path>:<line>: <id>: <message>`, sorted by path and line, at most one line per id and line; exit 1 when there is one, else 0 with no output. Check: the budget's two counts.
3. **Fixtures.** Create `tests/style/bad.cove`, with one violation of each rule and the exceptions of the tables beside them, and `tests/style/expected.txt`, the output for it, written from the [Expected Behaviour](#expected-behaviour) cases; and `tests/style/good.cove`, holding only exceptions. Check: `python3 tools/style_check.py tests/style/bad.cove | diff - tests/style/expected.txt` prints nothing; `python3 tools/style_check.py tests/style/good.cove` prints nothing and exits 0.
4. **Formatting fixes.** Run `python3 tools/style_check.py lib` and fix each finding of the rules other than `block-lines` and `one-statement`; they are the [Formatting](#formatting) list. Check: it prints only `block-lines` and `one-statement` lines.
5. **Small fixes.** The three `static constexpr`, three `(void)` comments and the `static_assert` message of [Small fixes](#small-fixes). Check: `grep -n '^constexpr' lib/std/fmt.cove` prints nothing.
6. **One-line blocks,** one commit per file group, as [One-line blocks are opened](#one-line-blocks-are-opened-and-their-shared-comments-move-unchanged) shows. In the commit that changes `list.cove`, update the six places of [Line numbers that the tests and documents quote](#line-numbers-that-the-tests-and-documents-quote-are-updated-in-the-same-commit). Check:
    - `python3 tools/style_check.py lib` prints nothing.
    - `grep -rn 'list.cove:[0-9]' tests docs` names the assert's new line, which `sed -n '<line>p' lib/std/list.cove` shows to be `assert(i < self._len);`.
    - `cove emit` of a test of `tests/std` writes the same `.c` files as before the step, apart from `#line` numbers: `diff <(sed '/^#line/d' before.c) <(sed '/^#line/d' after.c)` prints nothing for `list.c` and `hash.c`.
7. **Long functions.** Split the five functions of [Long functions](#long-functions). Check: `cove test` in `tests/std` passes in debug and `--release`, and on x86-64 with `--release --cflag -UNDEBUG --cflag -march=x86-64-v3`, which runs `find_any_avx2` and `harley_seal`'s AVX2 kernel without the run-time choice.
8. **Order.** Move the blocks of [Order inside a file](#order-inside-a-file). Check: rerun the call-order query of [Verification](#verification); it lists only `_driftsort`, `_logical_merge` and `_quicksort_stable`.
9. **Numbers.** Work through [Addendum: Numbers worklist](#addendum-numbers-worklist). Check: each function of the list is ticked off in `## Implementation Notes`, with what was done, or "covered by case N".
10. **Wire the checker into `make test`.** In `check_profile` ([tests/run.sh:436](tests/run.sh#L436)), after the prose checks, add three checks in their shape: `style/fixture` (the diff of step 3), `style/good` and `style/lib` (`python3 tools/style_check.py lib` exits 0). Add a line for it to the header comment of `tests/run.sh` (after line 34). Check: `make test` shows no `FAIL style` line.
11. **Documents.**
    - `docs/std/README.md`: the "Names" bullet keeps only "A C name keeps C's spelling … not for the C call it makes" and links [the naming rules](../conventions.md#names). The "Doc comments" bullet keeps "every declaration has one, … statics and `_` fields included" and `make test`'s check, and links [the doc-comment rules](../conventions.md#doc-comments) for the rest, the function layout included.
    - `docs/conventions.md`, section "Formatting": add "In Cove's repository, `make test` checks these rules for `lib/` with `tools/style_check.py`."
    - The examples of [Examples in the documents](#examples-in-the-documents).
    - Check: `make docs` passes, and `grep -c 'conventions.md' docs/std/README.md` prints 2.
12. **Internal documents.**
    - `CLAUDE.md:11`: "written as `docs/std/README.md` (Rules for every module) says" becomes "written as `docs/conventions.md` (Doc comments) says". The `make test` bullet gains "with `python3`, `tools/style_check.py` must find nothing in `lib/` and print `tests/style/expected.txt` for `tests/style/bad.cove`", after the prose checker's clause.
    - `.agents/ssot/code-conventions.md`: a plan-choice paragraph for this plan: the checker, its nine rules, its block and continuation-line tests, and its scope; helpers called under `[[inline]]`; the three ports kept whole; the stable move order; the comments of one-line declarations moved word for word.
    - `.agents/ssot/std-doc-comments.md`: the doc-comment rules live in `docs/conventions.md`.
    - `.agents/ssot/std-internal-names.md`: a public declaration's doc comment names no internal name, as the reference pages do not.
    - Check: `grep -c 'style_check' CLAUDE.md` prints 1.
13. **Last.** Run `make PROFILE=release api-docs` to regenerate `docs/api/`, whose links name lines that steps 4 to 9 moved. Then `make docs`, and `make test` through the memory-guarded wrapper the user's workflow uses. Check: no `FAIL` line.

---

## Examples in the documents

Every `cove` block of the user documents follows the page, except one that shows a tool's output, which shows it as the tool writes it: the blocks of `docs/editors/refactoring.md` are left alone. A Cove block of the rationale followed by its generated C keeps the C as it is: that C is Cove's output, abridged. The `cove` blocks of `docs/std/` are re-read after step 1, since `feature/std-api-reference` edits those pages. The script found, by the line of the block's opening fence on main:

| Rule | Blocks |
| --- | --- |
| blank line before `return` | `docs/rationale/`: `checked-names-and-calls.md:5`, `inlining.md:5`, `macro-calls.md:5`, `multiple-return-values.md:5`, `must-use-results.md:5`, `target-files.md:5`, `the-standard-library.md:28`; `docs/spec/2-modules.md:62`; `docs/spec/7-6-named-variadic-parameters.md:5` (two); `docs/std/io.md:17`, `io.md:97`, `mem.md:12`; `docs/tour.md`: 11, 67, 108, 143, 361, 505, 778 |
| one statement per line | `docs/rationale/c-headers.md:5`, `docs/spec/3-impl-blocks-and-traits.md:110` and `:135`, `docs/spec/5-composition.md:5`, `docs/spec/8-generics.md:157`, `docs/tour.md:440` |
| braces | `docs/tour.md:143` (`for (; n; n = n.next)`) |
| a blank line between the imports and the export lines | `docs/from-c.md:46`; `docs/rationale/export-lines.md:5`; `docs/spec/2-modules.md`: 7, 47, 62, 77 |
| blank lines around a statement over several lines | `docs/spec/7-6-named-variadic-parameters.md:5`, `docs/tour.md:143` |
| a block on one line (153 lines in 70 blocks) | `README.md:11` (4); `docs/from-c.md`: 9 (4), 93, 301; `docs/build/editor-index.md:42`; `docs/rationale/`: `c-headers.md:5`, `composition.md:5` (3), `conditional-code.md:5` (2), `const-methods.md:5` (4), `dot-through-pointers.md:5`, `export-lines.md:5`, `generics.md`: 5, 52 (4), 90 (4), `inlining.md:5` (2), `inner-braces.md:5` (2), `methods-and-impl-blocks.md:5` (2), `mocks.md:5`, `modules.md`: 5 (3), 37, `null-safe-access.md:5` (2), `syntax-changes.md:5`, `traits.md:5` (4); `docs/spec/`: `2-modules.md`: 7, 47, `3-impl-blocks-and-traits.md`: 5 (5), 110 (2), 135 (5), `4-member-access-and-auto-deref.md`: 5, 39 (2), `5-composition.md:5` (5), `6-return-values.md:26`, `7-2-definitions-end-at-the-closing-brace.md:5`, `7-3-one-declarator-per-declaration.md:5`, `7-5-inlining.md:12` (2), `7-7-string-literals-as-str.md:5` (2), `8-generics.md`: 5 (2), 157 (5), 202 (5), 264 (3); `docs/std/`: `deque.md:12`, `error.md:125` (2), `hash.md`: 15, 92 (3), 117, `mem.md:12`, `ops.md:9` (3), `sort.md`: 59, 105 (3), `test.md`: 143 (3), 167 (2); `docs/tour.md`: 49 (2), 108 (2), 143, 185 (6), 214 (2), 232, 250 (2), 270, 292 (5), 324, 361, 440, 505, 544 (3), 575 (3), 677, 695, 744 (3), 831 |

To find the one-line blocks again after the merge, write each `cove` block to a file and run the checker on it; a fragment's `indent` findings are ignored, since a fragment starts inside a function.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `tools/style_check.py` |
| Create | `tests/style/bad.cove`, `tests/style/good.cove`, `tests/style/expected.txt` |
| Modify | `tests/run.sh` |
| Modify | `lib/std/`: every file of [One-line blocks](#one-line-blocks), and `bitset/popcount.x86_64.cove`, `fmt.cove`, `hash.cove`, `heap.cove`, `io.cove`, `map.cove`, `mem/arena.cove`, `ordered.cove`, `sort.cove`, `string.cove`, `string/search.x86_64.cove`, `test.cove`, `text/utf8.cove`, `text/utf8/scan.x86_64.cove`, `text/utf8/scan.aarch64.cove`, and every file whose numbers step 9 changes, and the 63 files with export lines, `fmt/pow10.cove` through its generator |
| Modify | `tools/fmt/gen_pow10.py` (the blank line before the export line) |
| Modify | `tests/project/test_asserts.sh` |
| Modify | `docs/std/README.md`, `docs/conventions.md`, `docs/spec/7-4-lowering.md`, `docs/std/libc.md`, `docs/build/projects.md` |
| Modify | the pages of [Examples in the documents](#examples-in-the-documents) |
| Modify | `docs/api/` (regenerated) |
| Modify | `CLAUDE.md`, `.agents/ssot/code-conventions.md`, `.agents/ssot/std-doc-comments.md`, `.agents/ssot/std-internal-names.md` |

---

## Expected Behaviour

The checker, unit-tested by the fixtures of step 3. Each row is a line of `bad.cove` or `good.cove` and what it prints (`P` stands for the file's path).

| Code | Output |
| --- | --- |
| a 121-character line | `P:N: line-length: 121 characters, more than 120` |
| a line of 120 characters with a `Ż` | nothing |
| `if (x) return 1;` | `P:N: braces: the body of 'if' has no braces` |
| `} while (n > 0);` ending a `do { … }` | nothing |
| `int a = 1; int b = 2;` | `P:N: one-statement: two statements on one line` |
| `case 1: return 2;` | `P:N: one-statement: a statement after a case label` |
| `for (int i = 0; i < n; i++) {` | nothing |
| `io::printf("a; b; c\n");` | nothing |
| `size_t len() const { return self._len; }` | `P:N: block-lines: code after a block's '{' on its line` |
| `impl Hash for bool { inline uint64_t hash(uint64_t s) const { return s; } }` | one `block-lines` line |
| `struct Row { Str text; uint32_t crc; }` | `block-lines` |
| `    x++; }` closing a function | `P:N: block-lines: code before a block's '}' on its line` |
| `return (Error){ error::OUT_OF_MEMORY, error::STD };` | nothing |
| `static const uint8_t T[2] = { 1, 2 };` | nothing |
| `import std::libc::stddef { size_t };` | nothing |
| `void f(int unused) {}` | nothing |
| `} else {` | nothing |
| a statement indented 6 spaces in a function body | `P:N: indent: 6 spaces, 4 expected` |
| a line indented with a tab | `P:N: indent: a tab in the indentation` |
| `    #pragma clang loop unroll(full)` | `P:N: indent: a preprocessor line not in column 1` |
| `switch (c) {` at 4 spaces, `case 'd':` at 4, its statement at 8, `default: {` at 4, its statement at 8 and `}` at 4 | nothing |
| a call's second line lined up under its `(` at 23 spaces | nothing: a continuation line |
| the rows of `static const uint8_t T[] = {` indented 6 spaces | nothing: a brace list's rows |
| a `// comment` line indented 3 spaces | nothing |
| `x = 1;` then `return x;` on the next line | `P:N: return-blank: no blank line before 'return'` (N the `return`'s line) |
| `{` then `return x;` | nothing |
| `#else` then `return true;` | nothing |
| `case 2:` then `return 4;` | nothing |
| `x++;` then a `// why` line then `return x;` | `return-blank`, at the `return` |
| `int a = 0;   // three spaces` | `P:N: comment-gap: 3 spaces before the comment, fewer than 4` |
| `int a = 0;    // four spaces` | nothing |
| `x = 1;` then `size_t k = c ? f(x)` / `: g(x);` | `P:N: multi-line-blank: no blank line before this statement` |
| the same statement followed directly by `x++;` | `P:N: multi-line-blank: no blank line after this statement` (N its last line) |
| `{` then an `if (a) {` … `}` block, then `}` | nothing |
| `#pragma clang loop unroll(full)` then `for (…) {` … `}` after a blank line | nothing |
| a struct field `S slots[A < B ? A` / `: B];` | nothing: not a function body |
| an export list over two lines at file scope | nothing |
| `import std::error;` then `// why` then `export { Error };` | `P:N: export-blank: no blank line between the imports and the export lines` (N the comment's line) |
| the same with a blank line after the import | nothing |

Run on `lib/` after step 6: no output, exit 0.

std's behaviour is unchanged: `tests/std` passes in every run of `make test`, with as many tests as before.

---

## Verification

- `python3 tools/style_check.py lib` prints nothing; `make test` runs it as `style/lib`.
- `tests/std` passes `cove test` in every build `make test` runs, among them the `-march=x86-64-v3` and `-march=x86-64-v4 …` runs that reach the split SIMD kernels, and the AArch64 runs under QEMU that reach `scan.aarch64.cove` and `group.aarch64.cove`.
- The call-order query: with `cove check --index` of a project importing every std module, list each `use` line of access `call` whose target, in the same file, is declared after the end of the caller's `span`, leaving out calls inside one impl. After step 8 it lists only calls among `_driftsort`, `_logical_merge` and `_quicksort_stable`.
- `test_vscode.sh`'s doc-comment coverage check passes: every declaration that step 6 split from a shared line still has a doc comment.
- `make PROFILE=release api-docs`, then `make test`: the API reference is current and its generator accepts every doc comment.
- `git diff --stat main -- lib/std` against the budget, with the moved blocks counted as moves.

---

## Documentation Impact

- `docs/std/README.md`: the "Names" and "Doc comments" bullets point at `docs/conventions.md`.
- `docs/conventions.md`: one sentence on `tools/style_check.py`.
- The example blocks of [Examples in the documents](#examples-in-the-documents).
- `docs/spec/7-4-lowering.md`, `docs/std/libc.md` and `docs/build/projects.md`: the line of `List::at`'s assert.
- `docs/api/`: regenerated, as every change under `lib/` makes it stale.
- No public name of std changes, so no page needs a rename.

---

## Potential Challenges

- **Generated `fmt/pow10.cove`.** The checker reads it too. On main it fails only `export-blank`, one of the 63 files: add the blank line to `HEADER` in `tools/fmt/gen_pow10.py` and regenerate the file, never edit it, since `make test` compares the two. Any later rule it fails is fixed the same way.
- **Target files for other architectures.** `scan.aarch64.cove`, `crc32.aarch64.cove` and `group.aarch64.cove` are not compiled on x86-64. `make test`'s AArch64 runs under QEMU compile them; where QEMU is missing they print a `SKIP` line, so check that line is absent before calling steps 6 and 7 done.
- **Moves and `[[gnu::noinline]]`.** Moving a function does not change its attributes; a helper extracted from a `[[gnu::noinline]]` function stays inlined into it through `[[inline]]`.
- **A compound literal written `(T) {`.** The checker would take its `{` for a block's. None exists in `lib/std`; the page asks for `(T){`, and a finding on one is fixed by removing the space.
- **The four doc-format plans follow this one.** They rewrite the comments step 6 moves; keep each moved comment's text exactly, so their fact check compares like with like.

---

## Critical Files

- `docs/conventions.md`: the rules this plan applies.
- [tools/docs/prose_check.py](tools/docs/prose_check.py) and [tests/run.sh:497](tests/run.sh#L497): the precedent for the checker and its test.
- [docs/std/README.md:55](docs/std/README.md#L55): the bullets step 11 shortens.
- [docs/spec/7-5-inlining.md](docs/spec/7-5-inlining.md): where `[[inline]]` may stand.
- `plans/std-api-reference.md`: what the merged branch changed, and its staleness check.

---

## Non-Goals

- **Public API changes.** None was found.
- **Function doc comments' layout,** and the backticks and internal names of doc comments: the four doc-format plans do that, module group by module group, so each comment is rewritten once.
- **Checking tests and the documents' examples mechanically.** `tests/std` and the documents' examples follow the page by review.
- **The order of imports,** which the page leaves open.
- **`ext` tooling.** The checker already walks `lib/`, so an `ext` directory is checked when it appears.

---

## Addendum: Numbers worklist

Functions with a number no name or comment explains, by file, on main. "Port" marks a function whose doc comment names a source; check only that it does.

| File | Functions |
| --- | --- |
| `bench.cove` | `median_and_spread` (the quartiles `3 * SAMPLES / 4`, the percent `100`) |
| `bitset/popcount.x86_64.cove` | `harley_seal` (block offsets, after its split), `count_vpopcntdq` |
| `fmt.cove` | `write_digits`, `to_decimal_of`, `write_exponent`, `lay_out`, `digit_value`, `parse_digits`, `parse_uint`, `parse_int` (the base `36`), `big_shift_left`, `read_digits`; ports: `mul_high`, `to_bcd8`, `to_decimal_irregular`, `to_decimal_double`, `to_decimal_float`, `to_decimal`, `significant_digits`, `write_shortest`, `truncate_mantissa`, `scan_decimal` |
| `hash.cove` | `hash` of `Str`, `_read64`, `mix_blocks`, `long_input` (`112`), `rapidhash`, `_fold_long`, `sip_rounds` (the rotations), `siphash_rounds`, `siphash13` |
| `hash/crc32.x86_64.cove` | `finish`, `fold_128`, `fold_256`, `fold_512` |
| `hash/crc32/portable.cove` | `read64`, `step`, `update` |
| `map.cove`, `map/group/portable.cove` | `_Table::max_len` (the load factor `cap / 8`), `load` |
| `sort.cove` | `_quicksort`, `_pseudo_median`, `_presort` (`13`, `9`), `_quicksort_stable`, `_sort8_stable`; port: `_small_sort_stable` |
| `string.cove` | `String`'s `compare`, the `static_assert` of [Small fixes](#small-fixes) |
| `string/search.x86_64.cove` | `lane_bits64`, `pair_lanes`, `find_pair_avx2`, `rfind_pair_avx2`, `lane_bits32`, `set_mask16`, `find_any_avx2` and its two helpers, `overlapping`, `find_any_short` |
| `string/search/portable.cove` | `lane_bits`, `same_bytes`, `find_pair`, `pair_mask`, `rfind_pair`, `find_any` |
| `text/ascii.cove` | `lower_lanes`, `equals_ignore_case` |
| `text/utf8.cove` | `decode`, `encode` (UTF-8's ranges: one comment heading each function can name them) |
| `text/utf8/scan.aarch64.cove` | `check`, `_blocks` |
| `text/utf8/scan.x86_64.cove` | `check32`, `check16`, `blocks_avx2`, `blocks_ssse3`, `lane_total`, `count_avx2`, `valid_prefix` |
| `text/utf8/scan/portable.cove` | `boundary`, `valid_prefix`, `count` |
| `test.cove` | `run` (`argv[3]`, the argument count) |

---

## Implementation Notes

Deviations, each with what the plan called for, what was done and why:

- **The block test** reads the code of the `{`'s statement before it, across lines and whatever the spacing, not whether the `{` ends its line or follows `)` and a space: a one-line `struct S { int x; }` has to count as a block for `block-lines` to report it, and audit round 1 found that the spacing test let `f(){ … }`, `if (x){`, `defer { … }`, a bare `{ … }` and a body on the line after its signature through, and took the line after a `defer` block for a continuation. A `{` opens a body after a `)` whose `(` follows a name or `>`, not `return` (a function's parameters, a condition), after `else`, `do`, `defer` or a label, or as a statement of its own; a type after a `struct`, `union`, `enum`, `impl` or `trait` head; anything else is a brace list. Invariant: the walk's kinds are what every rule reads (`block-lines`, `one-statement`'s depth, `indent`'s and `multi-line-blank`'s exemption of lists, and whether the line after a `}` starts a statement); the statement's code resets only at a `;` outside parentheses and at a block's braces, so a compound literal in a condition, `if (f((T){ 1 }))`, keeps its `if`. `return-blank` also reads a `return` after attributes, `[[inline]] return`. The checker's output on main's `lib/` and on `tests/std/source/` is unchanged; the fixtures pin each case.
- **Checker size.** The first working version was 313 counted lines and 423 in all; it was brought to 264 and 356, and after audit round 1's block test to 266 and 359, by merging the two keyword patterns, turning `Line`'s helper methods into fields, folding the reporter into a dict and `close_brace`, `expected_level` and `continues` into their callers. Its output on main's `lib/` is identical before and after (324 findings).
- **Measured counts** differ from the plan's: `multi-line-blank` found 30 statements in `lib/std`, not 11 (the plan's prototype did not end a statement at a `}` that closes an outer block); `line-length` found 3, as `feature/cove-code-conventions` had fixed 2; the call-order query found 79 calls to later functions, not 64. All were fixed.
- **`_Tree::make_split_nodes<S>`** returns only `Error`, not `(size_t, Error)`: its caller never used the count.
- **heap.cove's order** is `_least_child`, `_sift_up`, `_sift_down`, not `_sift_down` before `_sift_up`, since `_sift_down` calls `_sift_up` (Floyd's pop), and helpers come first.
- **hash.cove's order**: rather than moving `_read32`, `_read64` and `_fold_long` up beside `SECRETS`, `impl Hash for Str` and `impl Hash for String` moved down after `_fold_long`, before `SipKey`. That keeps the rapidhash and foldhash ports together under their notices, and it moves fewer lines.
- **sort.cove's two "steps of" headings** became one, after `STABLE_UNROLL`, since the helpers-first order interleaves the steps of `sort` and `sort_stable`.
- **io.cove's helpers** `fail`, `write_out` and `drain` sit between `struct FileWriter` and its impl, not before the struct, so that they follow the type they take.
- **Budgets.** `lib/std` code and comments together: about 1,190 added lines against 870 plus 450; moves: 1,017 lines against 1,000, most of them `sort.cove`'s whole-file order; `tests/run.sh`: 20 added lines; the documents' examples: 648 added and 210 removed lines against 420 changed, since each of the 155 one-line block lines became three to six lines and the declarations they split need a blank line between them. Every line is one the page's rules ask for.
- **Documents.** The plan's list missed `comment-gap` (16 lines, fixed) and listed `docs/conventions.md`'s "Before" example, which breaks `return-blank` on purpose and stays. Opening `int first() const` in `docs/build/editor-index.md` moves `sum` two lines, so its `use` and `span` lines were updated from a `cove check --index` of the example. `docs/std/README.md`'s Doc comments bullet names `tests/project/test_vscode.sh` as its check, as CLAUDE.md does, since the bullet on main no longer named one. `docs/conventions.md`'s sentence says the checker covers "the layout rules of this page that need no judgment", as it checks nine of them, not all.
- **Quoted line numbers.** `tests/project/test_std_list.sh` quotes the `assert` lines of `List::at` and `SmallList::at` too (116 and 402 on main, 150 and 460 now), which the plan's list missed; it is updated in the same commit as `list.cove`.
- **Dockerfile.** Its note on what `python3` runs in the test stage now names the style checker's checks.

Numbers worklist (step 9), by function:

- `bench.cove`: `median_and_spread`: a comment on the quartiles and the percent.
- `bitset/popcount.x86_64.cove`: `harley_seal`: a comment on the sums' weights; `add_block`'s offsets covered by its doc comment; `count_vpopcntdq`: covered by its doc comment.
- `fmt.cove`: `lay_out`: a comment on -4 and `digits[16]`; `digit_value`: ten digits then 26 letters; `parse_digits`: base 10's path; `parse_uint`, `parse_int`: the base assert's 36; `read_digits`: one decimal digit; `write_digits`, `to_decimal_of`, `big_shift_left`: covered by their doc comments; ports whose doc comments name their source: `mul_high`, `to_bcd8`, `to_decimal_irregular`, `to_decimal_double`, `to_decimal_float`, `to_decimal`, `significant_digits`, `write_shortest`, `truncate_mantissa`, `scan_decimal`, `write_exponent`.
- `hash.cove`: `long_input`: 112; `siphash13`: SipHash-1-3's rounds; `hash` of `Str`, `_read64`, `mix_blocks`, `rapidhash`, `_fold_long`, `sip_rounds`, `siphash_rounds`: covered by their doc comments and the port notices.
- `hash/crc32.x86_64.cove`: `finish`: a comment on the multiply selectors; `fold_512`: its comment names 0x00 and 0x11; `fold_128`, `fold_256`: covered by their doc comments (lane counts and strides).
- `hash/crc32/portable.cove`: `step`, `update`: 0xFF as a table index; `read64`: covered by its doc comment.
- `map.cove`, `map/group/portable.cove`: `_Table::max_len`, `load`: covered by their doc comments.
- `sort.cove`: `_quicksort` and the two other pivot choices: `n8`'s comment; `_pseudo_median`, `_presort`, `_quicksort_stable`, `_sort8_stable`: covered by their doc comments; `_small_sort_stable`: a port, named.
- `string.cove`: `compare`: covered by its doc comment; the `static_assert` has its message.
- `string/search.x86_64.cove`: `set_mask16`: a comment pointing at `set_lanes`'s; `lane_bits64`, `pair_lanes`, `find_pair_avx2`, `rfind_pair_avx2`, `lane_bits32`, `find_any_avx2` and its two helpers, `overlapping`, `find_any_short`: covered by their doc comments.
- `string/search/portable.cove`: every function covered by its doc comment.
- `text/ascii.cove`: `lower_lanes`, `equals_ignore_case`: covered by their doc comments.
- `text/utf8.cove`: `encode`: a comment heading it names UTF-8's forms; `decode`: covered by its doc comment.
- `text/utf8/scan.aarch64.cove`: `check`: a comment on the nibbles; `_blocks`: covered by its doc comment.
- `text/utf8/scan.x86_64.cove`: `check32`, `check16`: comments on the nibble mask; `blocks_avx2`, `blocks_ssse3`, `lane_total`, `count_avx2`, `valid_prefix`: covered by their doc comments and the comments heading their loops.
- `text/utf8/scan/portable.cove`: every function covered by its doc comment.
- `test.cove`: `run`: a comment on `argv`.

## Notes

[^checker-scope]: The rules the checker leaves out need judgment: whether a function is too long, whether a number is explained, whether a comment says why. `tests/std` and the documents' examples are Cove code too, but they hold fragments and long test functions; checking them would need exceptions per kind of file. Running the checker over `lib/` keeps std and ext in line, where the user asked for it. A prototype of `block-lines`, `one-statement` and `indent` over `lib/std` on main found exactly the 217 and 7 lines of [One-line blocks](#one-line-blocks), and no `indent` finding; over `tests/std/source/` it found 28 one-line blocks, which stay.

[^no-doc-rule]: A text checker cannot tell a function's parameters and results as the compiler does: a generic's type parameters, a function-pointer parameter's own parameter list and a return type list all look alike to a regular expression. The index states them, so the layout check reads it.

[^moved-comments]: Rewriting the moved comments here would mix formatting and wording in one diff, and the doc-format plans rewrite every function comment anyway, checked against the text before them. Each field and enumerator that leaves a shared line needs a comment of its own, as every std declaration has one; those comments are new, and short.

[^inline]: No benchmark of `tests/std` times `find_any`, `printf` or the B-tree's growth paths, so a split could slow them without `make test` showing it. `[[inline]]` makes the question moot: the C compiler gets the same body as before. std's rule is that a caller pays only for what it uses (ROADMAP.md, principle 1).
