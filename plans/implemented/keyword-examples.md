---
depends-on: [doc-example-section]
---

# Usage Examples for Keywords, Attributes and Builtins — Implementation Plan

## Overview

Hover and completion on a keyword, an import line word (`c`, `as`, `pkg`, `link`), an attribute or a clang builtin show an explanation from the table `WORDS` ([src/lex/words.h:33](../../src/lex/words.h#L33)). This plan adds a usage example to 102 of its 106 entries. The example stands where `lib/std`'s doc comments have theirs, and `make test` runs it with the same code.

The example is a new field of the entry. `cove check --index` puts it into the text it already prints in `worddoc` lines. `tools/docs/gen_api.py` reads the examples back from those lines and builds them as a Cove project.

The work starts from `feature/doc-example-section`, whose checker it extends.

**Budget,** each a hard limit on added lines, closing braces, comments and blank lines included:

| Part | Added | Removed |
| --- | --- | --- |
| Compiler code: `src/sema/index.cpp`, and `src/lex/words.h` without its entries | 60 | 25 |
| Example text in `WORDS` (102 examples) | 1,600 | 0 |
| `tools/docs/gen_api.py`, doctests included | 115 | 40 |
| `tests/run.sh` | 25 | 10 |
| `tests/project/` | 25 | 5 |
| `editors/vscode/index.js` | 3 | 3 |
| Documents and decision files | 60 | 30 |

---

## Architecture Decisions

### Decided by the user (2026-12-24)

- Keywords, attributes and builtins get examples too, in a plan of their own.
- "I would like a developer to have everything in front of him, instead of having to constantly go to a separate documentation source."
- Longer hovers are acceptable.
- Examples run, not only compile, so that a wrong result fails.
- C types, constants and `errno` codes get none for now.

Everything below is a plan choice, open to change.

### The precedent is the `Example:` section of std's doc comments

[plans/implemented/doc-example-section.md](doc-example-section.md) fixed the section's place, its labels, its forms and its check. This plan uses all four. It departs in one point: the examples get a project and a check of their own, `api/word-examples`.[^own-check]

### The example is a raw string beside the text it belongs to

`Word` gets two fields: `example`, the code alone, and `runs`, true unless the entry says otherwise. An entry then reads as the code will be shown, with no quotes or `\n` to write:[^where]

```cpp
    {WordKind::Keyword, "while",
     "`while (condition)` runs its body while …\n"
     "See: C23 6.8.6.2, the while statement; C23 6.8.6.3, the do statement.",
     R"cove(
import std::libc::assert;

int n = 40;
int halvings = 0;

while (n > 1) {
    n /= 2;
    halvings++;
}

assert(halvings == 5);
)cove"},
```

- The code starts on the line after `R"cove(` and `)cove"` stands at the start of a line. Every example uses the delimiter `cove`, since code may hold `)"`, as `[[deprecated("use area()")]]` does.
- The compiler adds the label and the fence, so no entry can have them wrong or in the wrong place.
- `text` keeps its form, so the existing entries do not change.

### Where the section stands

The order is that of a function's doc comment. A builtin's note that only the C compiler knows it is a note, so the example comes before the note:

| Entry | Order in hover |
| --- | --- |
| Keyword, import line word, attribute | the paragraphs, `Example:`, `See:` |
| Builtin | description, `Parameters:`, `Returns:`, `Cost:`, `Example:`, the shared note, `See:` |
| Entry without an example | as today |

### A `worddoc` line holds one line of the text

Today a `worddoc` line holds a paragraph, and the extension joins the paragraphs with an empty line. Code has line breaks and empty lines of its own, so a `worddoc` line now holds one line of the Markdown text, empty lines included, and the extension joins the lines with `\n`. This changes the rule "a line per paragraph". It has one writer, `Indexer::word_docs`, and one reader in the product, the `worddoc` entry in `editors/vscode/index.js`. `gen_api.py` becomes a second reader. `cove query`, `cove-mcp`, `prose_check.py` and `gen_grammar.py` do not read these texts.

| Text | Lines printed |
| --- | --- |
| `A.\nSee: B.`, no example | `A.`, empty, `See: B.` |
| the same with the example `import m;`, empty line, `m::f();` | `A.`, empty, `Example:`, three backticks and `cove`, `import m;`, empty, `m::f();`, three backticks, empty, `See: B.` |

### Four entries have no example

- **The two entries with an empty name** hold the text shared by every other builtin and every other compiler attribute. An example there would show some other name than the one hovered.
- **`unsequenced` and `reproducible`** cannot have a correct example today. C23 puts them after the parameter list, where Cove's parser reports a syntax error, a [known gap](../../.agents/ssot/parsing.md). Before the declaration, Cove accepts them, but clang 20 warns that it ignores them, which `-Werror` turns into an error.

The texts of these two attributes say that the C compiler may then merge or reorder calls, which clang 20 never does. Both texts now state that clang 20, Cove's C compiler, ignores the attribute with a warning, and name the nearest one it honours: `[[gnu::const]]` for `unsequenced` and `[[gnu::pure]]` for `reproducible`.

A constant `NO_EXAMPLE` in `words.h` names these two attributes. A `static_assert` requires an example of every other named entry, and none of these four, so a new keyword cannot be added without one.

### Forms

An example has one of the forms std's examples have, plus one new form. Its text decides which:

| Form | Used when | What the check builds |
| --- | --- | --- |
| Statements | the default | the first paragraph, imports and any `export` lines, then a function that holds the rest |
| Program | the word needs a declaration at file scope, or an `#if` line | the file, with `main` as the function to run |
| Test file (new) | a line starts with `[[test]]` or `[[bench]]` | `example_<n>_test.cove` as it is, since Cove takes the two only in a test file |

`cove test` runs a `[[test]]` example itself. It compiles a `[[bench]]` one without running it, so that example alone is labelled `Example (not run):`.

### Rules for the examples

- **One use per word.** A word with several meanings, such as `static`, shows its main use in Cove. Its text explains the others.
- **A shared scene is fine.** `switch`, `case`, `default` and `break` may use one scene, but each must use its own word.
- **An attribute that only makes the compiler warn** is shown in code that does not warn. A comment quotes the warning. `deprecated`'s example calls the replacement, and its comment says `// A call of size_of() warns: … is deprecated: use area().`
- **A CPU feature** is asked for by name only under `#if defined(__x86_64__)`, as CI also runs on Arm. `[[cpu("avx2")]]` needs no `#if`: it makes no copy elsewhere.
- **`__builtin_unreachable`, `noreturn` and `__builtin_assume`** are written so that control never reaches the undefined or ending path. All three run.
- **`pkg`** uses `libxcrypt`, whose header and `.pc` file `libc6-dev` brings on Ubuntu, so CI has it.[^pkg]
- **`doc` and `optional`** document names of `fnmatch.h`, which std does not document, since a program documents a C name once. The two examples document different names.
- `docs/conventions.md` holds for all of them: results shown by `assert`, about 12 lines, `case` at the `switch`'s indentation.

### How the check knows that an example shows its word

The index answers it. The project's own `cove check --index --tests` prints a `word` line for each keyword, attribute, import line word and builtin in the code. An example must have a `word` line with its own key in its file. A text search would accept `for` in a comment, or `[[inline]]` for the keyword `inline`.

The check cannot tell whether the example shows the usual way to use the word. `docs/conventions.md` already says so for std's examples.

---

## The 102 examples

S is statements, P a program, T a test file. "†" marks the ones whose form was built, run and matched to its word in a prototype.

**Keywords (58)**

| Word | Form | Shows |
| --- | --- | --- |
| `alignas` † | S | an array whose address is a multiple of 64 |
| `alignof` † | S | the alignment of `double` against `char` |
| `auto` | S | a variable typed by its initializer |
| `bool` | S | a nonzero value converted to `true` |
| `break` | S | leaving a search loop at the first match |
| `case` | S | choosing one value of a `switch` |
| `char` † | S | a letter and its successor |
| `const` † | P | a const method called on a `const` value |
| `constexpr` † | S | a constant as an array length |
| `continue` | S | skipping the odd numbers of a sum |
| `default` | S | the value no `case` names |
| `do` | S | counting the digits of 0, one pass at least |
| `double` | S | a division that keeps its fraction |
| `else` | S | the larger of two numbers |
| `enum` † | P | an enumeration with a fixed underlying type |
| `extern` † | S | `environ`, which the C library defines |
| `false` | S | a flag set once something is found |
| `float` | S | a scalar, and a `float<4>` added lane by lane |
| `for` | S | the sum of an array |
| `goto` † | S | leaving two nested loops |
| `if` | S | a clamp at a limit |
| `inline` † | P | a small exported function |
| `int` | S | a division that drops its fraction |
| `long` | S | a `long long` product too large for 32 bits |
| `nullptr` † | S | a pointer that is not set, tested |
| `restrict` † | P | adding one array to another that does not overlap |
| `return` † | P | two values from a return type list |
| `short` | S | an array of samples and its size |
| `signed` | S | `signed char` holding -1 on every platform |
| `sizeof` † | S | an array's size and its element count |
| `static` † | P | a function private to its module |
| `static_assert` † | P | a struct's size checked when compiling |
| `struct` | P | a definition, a value and a member |
| `switch` | S | three cases and a `default` |
| `thread_local` † | P | a counter each thread has its own of |
| `true` | S | a loop condition that starts true |
| `typedef` † | S | a second name for a type |
| `typeof` † | S | a copy with the type of a variable |
| `typeof_unqual` † | S | a writable copy of a `const` value |
| `union` † | P | the bits of a `float` |
| `unsigned` | S | the wrap from 0 to the largest value |
| `void` † | P | a function with no result and a `void *` parameter |
| `volatile` † | P | a flag that a signal handler sets |
| `while` † | S | halving until 1 |
| `atomic` † | S | an atomic counter |
| `bitint` † | S | a 4-bit unsigned value that wraps |
| `complex` † | S | the magnitude of 3 + 4i |
| `import` † | S | a module, a name list and a renamed module |
| `impl` † | P | a static function and a method |
| `trait` † | P | a trait, its impl and a bound |
| `compose` † | P | a promoted field and method |
| `self` † | P | a method that changes its value |
| `Self` † | P | a constructor's return type |
| `__int128` † | S | a value above 64 bits |
| `int128_t` † | S | a constant built with a shift |
| `uint128_t` | S | the full product of two 64-bit values |
| `defer` † | S | a cleanup at the end of a block |
| `export` † | P | passing on a module and a name |

**Import line words (4)**

| Word | Form | Shows |
| --- | --- | --- |
| `c` † | S | a C header and a call of its function |
| `as` † | S | a name renamed in an import list |
| `pkg` † | S | a package with a version requirement |
| `link` † | S | `math.h` with the library `m` |

**Attributes (17)**

| Word | Form | Shows |
| --- | --- | --- |
| `deprecated` † | P | an old function that names its replacement |
| `fallthrough` † | S | one case going on into the next |
| `maybe_unused` † | S | a value only an `assert` reads |
| `nodiscard` † | P | a function whose result must be used |
| `noreturn` † | P | a function that ends the program, not reached |
| `export` † | P | a C name for a Cove function |
| `discardable` † | P | a call whose result is ignored |
| `inline` † | P | a call inlined where it is written |
| `test` † | T | a test |
| `bench` † | T | a benchmark, not run |
| `exact` † | P | a parameter that takes no conversion |
| `cpu` † | P | a loop compiled for AVX2 too |
| `doc` † | P | a doc comment for a C function |
| `optional` † | P | a name that not every build declares |
| `gnu::vector_size` † | P | a vector typedef |
| `gnu::format` † | P | a function with a checked format string |
| `gnu::sentinel` † | P | arguments ended by a null pointer |

**Builtins (23)**

| Word | Form | Shows |
| --- | --- | --- |
| `__atomic_signal_fence` † | S | data written before its ready flag |
| `__builtin_assume` † | S | a fact about a divisor |
| `__builtin_bswap64` | S | bytes reversed, and back |
| `__builtin_clzll` | S | the position of the highest set bit |
| `__builtin_convertvector` † | S | `float<2>` to `double<2>` |
| `__builtin_cpu_supports` † | P | a feature asked for under `#if` |
| `__builtin_ctz` | S | the index of the lowest set bit |
| `__builtin_ctzll` | S | walking the set bits of a 64-bit mask |
| `__builtin_elementwise_abs` | S | the sign dropped in each lane |
| `__builtin_elementwise_ceil` | S | each lane rounded up |
| `__builtin_elementwise_floor` | S | each lane rounded down |
| `__builtin_elementwise_max` † | S | the larger of each pair |
| `__builtin_elementwise_min` | S | the smaller of each pair |
| `__builtin_elementwise_round` † | S | halves rounded away from zero |
| `__builtin_elementwise_sqrt` | S | roots of perfect squares |
| `__builtin_expect` † | S | a rare branch |
| `__builtin_nan` † | S | a value unequal to itself |
| `__builtin_sqrt` | S | a root without a header |
| `__builtin_sqrtf` | S | the same in `float` |
| `__builtin_popcountll` | S | the number of set bits |
| `__builtin_shufflevector` † | S | the lanes reversed |
| `__builtin_unpredictable` † | S | a count under a random-looking test |
| `__builtin_unreachable` † | P | a `switch` that covers every value |

---

## Implementation

Every snippet comes from a prototype outside the repository that built, ran and passed `project/test_index`, `project/test_vscode`, `project/test_api_docs`, `api/examples` and the new check.

### `src/lex/words.h`

```cpp
struct Word {
    WordKind kind;
    std::string_view name;
    std::string_view text;          // paragraphs separated by '\n', the last starting with "See: "
    std::string_view example = {};  // Cove code between two '\n', shown in a fence before the See: paragraph
    bool runs = true;               // whether make test runs the example; one it only compiles is labelled so
};
```

`well_formed` adds: `example` is empty exactly when the name is empty or in `NO_EXAMPLE`; else it starts and ends with `\n` and holds no tab, which would split the index line.

### `src/sema/index.cpp`

A function beside the `Indexer` class builds the Markdown, and `word_docs` prints it line by line:

```cpp
/** The Markdown of `word`: its paragraphs, with its example and then `note` before the last one, its See:. */
std::string word_markdown(const Word &word, std::string_view note);
```

It writes each `\n` of `text` and `note` as `\n\n`, and the example as `Example:` or `Example (not run):`, a `cove` fence, the code and an empty line. `word_docs` calls it with the shared builtin note for a `Builtin` entry, and with an empty note for any other entry and for the keys of `_unlisted`.

### `tools/docs/gen_api.py`

| Function | Change |
| --- | --- |
| `is_test(code)` | new: whether a line starts with `[[test]]` or `[[bench]]` |
| `example_faults` | an empty `names` skips the name check; a test file needs no opening imports |
| `example_module` | returns a test file unchanged, with nothing to call |
| `word_examples(cove)` | new: each key with its code and whether it runs, from the `worddoc` lines of `cove check --index` on an empty `main`; raises `GenError` with the faults of `example_faults` |
| `write_project(out, blocks)` | new: the second half of today's `Reference.write_examples`, which now calls it; names a test file `example_<n>_test.cove`, neither imports it nor gives it a test; returns each example's file |
| `main` | `--word-examples COVE DIR`, answered before `lib/` is read: writes the project and `DIR/words`, a sorted line `<file><TAB><key>` per example |

The first line of each example's file is `// <place>`. A word's place is `while in src/lex/words.h`.

### `tests/run.sh`

`check_api_examples` takes the mode, `--examples` or `--word-examples`, as its first argument. After the check for leftover files it runs this where the file `words` exists:

```bash
word_uses() {
    "$COVE" check --index --tests >index &&
        { ! awk -F'\t' 'NR == FNR { if ($1 == "word") used[$2 "\t" $6]; next } !($0 in used)' index words | grep . ||
            ! echo "the examples named above do not use their word"; }
}
```

The loop that names a failed example also looks for `<example>_test.cove`, and says "is the example of" before the place. A failure reads:

```text
FAIL examples_test::run_9 (217 ms): Aborted
source/example_9.cove:12: example: assertion failed: halvings == 6
example_9 is the example of while in src/lex/words.h
```

### `editors/vscode/index.js`

The `worddoc` entry ([line 638](../../editors/vscode/index.js#L638)) joins with `\n` in place of `\n\n`. Hover and completion both show `wordDocs`, so neither changes.

---

## Ordered Implementation Steps

1. **The index lines.** Add the two fields to `Word`, `word_markdown`, the new `word_docs` and the change in `index.js`. No entry has an example yet, and `well_formed` does not require one. In [tests/project/test_index.sh](../../tests/project/test_index.sh), line 821's paragraph count 2 becomes a line count of 3, and line 824's `tail -n 2` becomes `tail -n 3`. Check: `make PROFILE=release`, then `make test ONLY='project/test_index project/test_vscode'`.
2. **The generator.** Make the changes to `gen_api.py`, with doctests for a test file in `example_module` and `example_faults` and for empty `names`. Update the module docstring and `USAGE`. Check: `make test ONLY='api/examples tools project/test_api_docs project/test_impl_grid'`.
3. **The check.** Change `tests/run.sh`, and start `api/word-examples` as a `heavy` check with `API_INPUTS`. The run stamp already holds the compiler, so a changed example runs again. Add `while`'s example first, since `cove test` fails on a project with no test. Check: `make test ONLY='api/word-examples'`.
4. **The examples.** Write them in the table's order: keywords, import line words, attributes, builtins. Run the check after each group.
5. **The two texts.** Correct `unsequenced` and `reproducible`. Compile a function with `[[gnu::const]]` and one with `[[gnu::pure]]` first, to confirm that both pass without a warning.
6. **Require them.** Add `NO_EXAMPLE` and the conditions of `well_formed`. Check: remove one example, see the `static_assert` fail, and put it back.
7. **The tests.** Add the cases of [Expected Behaviour](#expected-behaviour).
8. **The documents.** See [Documentation Impact](#documentation-impact).

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/lex/words.h`, `src/sema/index.cpp` |
| Modify | `tools/docs/gen_api.py` |
| Modify | `editors/vscode/index.js` |
| Modify | `tests/run.sh`, `tests/project/test_index.sh`, `tests/project/test_vscode.sh` |
| Modify | `docs/build/editor-index.md`, `docs/editors/checking-and-navigation.md`, `docs/conventions.md` |
| Modify | `ARCHITECTURE.md`, `CLAUDE.md`, `tests/CLAUDE.md` |
| Modify | `.agents/ssot/README.md`, `editor-index.md`, `code-conventions.md`, `parsing.md` (all in `.agents/ssot/`) |

## Expected Behaviour

What each kind of entry shows, in the index and so in hover and completion:

| Entry | Example | Place | Tested by |
| --- | --- | --- | --- |
| Keyword, `while` | `Example:` | before `See:` | `test_index.sh` |
| Import line word, `c` | `Example:` | before `See:` | `test_index.sh` |
| Attribute with and without a prefix | `Example:` | before `See:` | `test_index.sh` |
| `[[bench]]` | `Example (not run):` | before `See:` | `test_index.sh` |
| Listed builtin, `__builtin_expect` | `Example:` | after `Cost:`, before the note | `test_index.sh` |
| Unlisted builtin or prefixed attribute | none | | `test_index.sh` |
| `[[unsequenced]]`, `[[reproducible]]` | none | | `test_index.sh` |
| `trait` in the extension's `wordDocs` | code keeps its indentation and empty lines | | `test_vscode.sh` |

In `test_index.sh`, one `awk` lists every key of the `worddoc` lines that has no example, and the test compares the list with the expected keys. That covers all entries.

What the check reports:

| Case | Result | Tested by |
| --- | --- | --- |
| A wrong `assert` in a statement example | fails, naming the assertion and the word | by hand |
| A wrong `assert` in the `[[test]]` example | the same | by hand |
| `goto`'s example with `goto` only in a comment | `the examples named above do not use their word` | by hand |
| A named entry without an example | cove does not compile | by hand, step 6 |
| Statements without imports | `<key>: the example does not open with a paragraph of imports, then its statements` | doctest |

The first three were tried in the prototype and gave these results.

## Verification

- `make test ONLY='api* tools project/test_index project/test_vscode project/test_api_docs project/test_impl_grid docs/*'`.
- `make lint`, since `src/` changes.
- In VS Code, hover `trait`, `[[cpu]]`, `__builtin_expect` and the `pkg` of an import line, and open the details of `while` in completion. The code is highlighted and indented.
- One full `make test` at the end, and one `make test-checked` on the tip, since `src/` changes.
- **Budget:** compare `git diff --numstat feature/doc-example-section` with the Overview's table. The `WORDS` entries count as example text.

## Documentation Impact

- [docs/build/editor-index.md](../../docs/build/editor-index.md), the `worddoc` paragraph: one line of the text per line, and the example, with the sample extended by an empty line.
- `docs/editors/checking-and-navigation.md`, the Hover row: a keyword's, attribute's, import line word's or builtin's text has an example.
- `docs/conventions.md`, Examples and Markdown: the test file form.
- `ARCHITECTURE.md`: `word_docs`, `word_markdown` and what `well_formed` checks.
- `CLAUDE.md`, the `make vscode` bullet: a new keyword's `WORDS` entry includes its example.
- `tests/CLAUDE.md`: `api/word-examples` beside `api/examples`, and that it needs `libxcrypt`'s development files.
- `.agents/ssot/editor-index.md`: the user's decision of 2026-12-24, the plan choices, and the two attributes without an example as a known gap. `code-conventions.md` links this plan where it says "in a separate plan". `parsing.md`'s gap on attributes after a declarator names `NO_EXAMPLE`, so that closing the gap leads there. `README.md` mentions the examples in the index line of Editor index.
- The spec, the tour, the rationale and the README do not change: the language does not.

## Potential Challenges

- **An extension older than the compiler** joins the lines with empty lines between them, so code looks double-spaced until `make vscode` is run and installed again. Say so in the commit message.
- **All examples are one program.** Two may not export one C name, document one C name, or implement one trait for one built-in type. Use a struct of the example's own.
- **A development machine without `libxcrypt`'s `.pc` file** fails the check with cove's message naming the package.
- **`words.h` grows** from 818 to about 2,300 lines. Each entry stays one block, and compile time does not change measurably.

## Critical Files

- [plans/implemented/doc-example-section.md](doc-example-section.md), the precedent, with its Implementation Notes.
- [src/lex/words.h](../../src/lex/words.h), [src/sema/index.cpp:251](../../src/sema/index.cpp#L251).
- [tools/docs/gen_api.py](../../tools/docs/gen_api.py): `example_faults`, `example_module`, `Reference.write_examples`, `main`.
- [tests/run.sh:876](../../tests/run.sh#L876): `check_api_examples`.
- [docs/conventions.md](../../docs/conventions.md), [WRITING.md](../../WRITING.md).

## Non-Goals

- **C types, constants and `errno` codes,** by the user's decision.
- **An example for each meaning of a word.** The text covers the others.
- **Reading an attribute after a parameter list,** which `unsequenced` and `reproducible` need. It is a parser change with a user decision of its own (2026-12-22).
- **A website page of the keywords.** The API reference covers `lib/` only.
- **Examples for builtins that `WORDS` does not list.**

## Notes

[^own-check]: One project for std's and the words' examples was considered. `api/examples` is skipped where simdutf is missing, which has nothing to do with keywords, and reads the whole index of `lib/` first. The new check took 3.6 s with 48 examples. A project of 101 examples built and ran in 1.3 s on 24 cores, with a drop in available memory of about 330 MB, above the light class's 300 MB and within the heavy class's 1,000 MB.

[^where]: Other places for the code were compared. Ordinary string literals need `\n\"` on every line, which is hard to write and to read, and no editor shows the code as code. A file per word, or one file for all, read by clang's `#embed` or by a build step, separates an example from the text it illustrates, needs a list that pairs the two, and `#embed` is only an extension in C++20. Reading a file at run time would make hover depend on an installed file. Raw strings already hold `cove init`'s program in `src/project/init.cpp`. Measured with 102 examples of 12 lines: about 19 KB of code; `lexer.cpp` compiles in 1.3 s as before; the release binary grows by about 0.5 %; the `worddoc` lines grow from 61 KB to about 120 KB in an index of 4.5 MB for a program that imports `std::io`, 1.3 %; and `cove check --index` takes the same 0.17 s.

[^pkg]: Any package can be missing on some machine. `libxcrypt` comes with the C library's development files on Ubuntu, which `clang-20` depends on, so the CI image, which installs nothing for this, has it. A stub package made by the check would let an example pass that does not work for the reader.

## Implementation Notes

Deviations, each open to the user's review:

- **Removed lines in `WORDS`:** 104 against the budget's 0. An entry's last text line ended in `"},` and now ends in `",`, as the plan's own sample of `while` shows, so 102 lines count as changed. Two more belong to the corrected texts.
- **Two examples differ in form or content from the table.** `__atomic_signal_fence` is a program with a real signal handler, not statements: a fence orders a thread against a handler, and without one the comment would describe something the reader cannot see. `__builtin_assume` is a program too, and states that a size is not negative, not a fact about a divisor: `bytes / 8` in a function of its own then compiles to one shift at `-O2` on x86-64, AArch64 and RISC-V 64, which was checked in clang's output.
- **`deprecated`'s comment does not quote the warning.** clang names the C symbol, `'deprecated__size_of' is deprecated: use area()`, so the comment says "A call of size_of() warns that it is deprecated: use area()."
- **The two corrected texts say "A C compiler may then"** in place of "The C compiler", and name how the attribute that clang honours is stricter: `[[gnu::const]]` forbids even reading what the arguments point to, `[[gnu::pure]]` changing it.
- **A failure of `api/examples` reads "is the example of"** too, as both modes share the line.
- **Some examples are longer than about 12 lines,** up to 25 without the imports: most declare a type, its impl and a `main`, and `switch` and `default` need several cases. The longest are `trait`, `thread_local`, `compose` and `__atomic_signal_fence`.

The claims in the examples' comments were checked against the compiler: each warning or error that a comment names was provoked (`deprecated`, `nodiscard`, `gnu::format`, `gnu::sentinel`, `[[exact]]`, a non-const method on a const value, a `noreturn` function without the attribute, `maybe_unused` in a release build, `FNM_CASEFOLD` without `-D_GNU_SOURCE`), `m::stem` and `m::Str` compile in a file that imports `export`'s example, `[[inline]]`'s program holds no call of `dot`, and `[[export]]`'s has the symbol `shop_total`. All 101 examples that run also passed in a release build with asserts, with `COVE_STD_NO_RUNTIME_SIMD`, and for AArch64 and RISC-V 64 under QEMU, `pkg`'s apart there, as the cross toolchains hold no libxcrypt.

The cases tried by hand, each undone, with what `make test ONLY='api/word-examples'` printed:

| Case | Printed |
| --- | --- |
| `while`'s last `assert` compares with 6 | `FAIL examples_test::run_44 (167 ms): Aborted`, `source/example_44.cove:12: example: assertion failed: halvings == 6`, `example_44 is the example of while in src/lex/words.h` |
| `[[test]]`'s last `assert` negated | `FAIL example_71_test::a_comment_starts_with_a_hash (206 ms): Aborted`, `source/example_71_test.cove:15: a_comment_starts_with_a_hash: assertion failed: code`, `example_71 is the example of [[test]] in src/lex/words.h` |
| `goto` only in a comment | `source/example_20.cove	goto`, `the examples named above do not use their word`, `example_20 is the example of goto in src/lex/words.h` |
| `__builtin_sqrtf` without its example | cove does not compile: `static assertion failed due to requirement 'well_formed()': every entry of WORDS needs the form well_formed checks, and an example` |
| `if`'s example without its import | `gen_api.py: if: the example does not open with a paragraph of imports, then its statements` |
| `int volume=130;` | `source/example_21.cove`, `cove fmt would change the examples named above, or cannot parse them`, `example_21 is the example of if in src/lex/words.h` |

The audit's first round found four comments that said something false, though every `assert` held. The check cannot see such an error, so every comment was read again for the builds and processors it holds on:

- `export` named `m::path::stem`, an error: a module passed on is reached as `m::name`.
- `__builtin_assume` promised one shift for a value that the compiler had in sight and folded.
- `[[cpu]]` said "compiled twice" of every build; only one for x86-64 has two copies.
- `[[doc]]`'s comment left out `fnmatch`'s error result.

The second round had no blocking finding, and found one more such comment, now corrected: `int128_t`'s said that no literal is as wide as 100 bits, but C23's `wb` literals are; none has the type.

**Measured** on 24 cores, by `make test FRESH=1 ONLY='api/word-examples'` with little other work running: the check takes 4.3 to 9.1 s, 9.4 s of processor time for the whole call, and MemAvailable drops by about 430 MB, within the heavy class's 1,000 MB.
