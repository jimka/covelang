# std::cli — Implementation Plan

## Overview

A new standard library module, `std::cli` in `lib/std/cli.cove`, gives a program its command-line arguments one at a time: `Args`, a walk over `main`'s `argv` that the program drives with its own `if` chain. Each step gives an `Arg`: the argument's text as a `Str`, whether it is an option, and its index in `argv`. After an option that takes a value, `value()` takes the next argument whatever it holds. `rest()` hands over every argument not yet walked, as `cove run FILE args` and a `--` need. The module keeps no option table and writes no message: the program words each error, so the messages stay exactly its own.

The design is fitted to the C++ compiler's command line, which the port to Cove will parse with it ([src/main.cpp:273](src/main.cpp#L273), `parse_options`; [src/main.cpp:215](src/main.cpp#L215), `take_option_value`; [src/main.cpp:1581](src/main.cpp#L1581), `main`). [Addendum: The compiler's command line](#addendum-the-compilers-command-line) lists every shape and message it handles, and the `std::cli` calls the port reproduces each with. The plan also adds the tests, the guide page `docs/std/cli.md`, the API reference page, the documents that list std's modules, ROADMAP.md's row and an `.agents/ssot/` area file.

**Size budget:** at most 60 lines of Cove code in `lib/std/cli.cove`, counted by the formula in `## Verification` (closing braces included, doc comments and blank lines not), and at most 230 lines in the file with its license header and doc comments. A prototype of the design was 46 code lines.[^prototype] Tests and documents are outside the budget.

---

## Architecture Decisions

### A walk the program drives, shaped like std's walks

`Args` is a walk in std's iteration convention for elements with no address: `bool next(Arg *out)` writes the next argument and returns true, then returns false, written `while (args.next(&arg))`. Its precedent is `bitset::Iter` ([lib/std/bitset.cove:67](lib/std/bitset.cove#L67)), and the module's layout follows `std::fs` and `std::bitset`: license header, module doc comment, imports, export line, types, impl.[^walk-shape]

There is no declarative option table and no callback.[^no-table] The program decides which options exist and which take a value, in its own `if` chain over `arg.text`.

### An option is a whole argument

An argument is an option when it starts with `-`, is longer than that one byte, and no `--` has ended the options. `arg.text` is the whole argument, dashes included: `--release`, `-j`, `-Werror`. Nothing is split: no short options clustered, no `-j4`, no `--name=value`.[^whole-word]

| Arguments after the program's name | `next()` gives, in order (`text`, `is_option`, `index`) |
|---|---|
| `build --release -j 4 main.cove`, with `value()` called after `-j` | `build` no 1; `--release` yes 2; `-j` yes 3 (value `4`); `main.cove` no 5 |
| `-Werror - ""` | `-Werror` yes 1; `-` no 2; the empty argument no 3 |
| `-- -v --` | `--` yes 1; `-v` no 2; `--` no 3 |

### `--` is given to the program, then ends the options

`next()` gives `--` like any option, `is_option` true, and every later argument is no option. The program decides what `--` means: skip it, or take `rest()`.[^dashdash]

### `value()` takes the next argument verbatim

`(Str, bool) value()` takes the next argument as the value of the option just given, whatever it holds: `-O2`, `--`, or an empty argument. It never ends the options, even when it takes `--`. With no argument left it returns an empty `Str` and false, and the program writes its own message, such as cove's `option '-j' needs a value`.[^value-verbatim][^optional]

| Arguments | Calls | Results |
|---|---|---|
| `--cflag -O2 --cflag -- -v` | `next`, `value`, `next`, `value`, `next` | `--cflag`; `-O2` true; `--cflag`; `--` true; `-v`, still an option |
| `-j` | `next`, `value`, `next` | `-j`; empty and false; false |

### `rest()` hands over the remaining arguments and ends the walk

`Slice<char *> rest()` returns the arguments not yet walked, pointing into `argv`, and ends the walk, so `next()` then returns false. With nothing left it returns an empty slice with a null `data`.[^null-plus-zero] With `run tool.cove -v -- x`, after `next()` gives `tool.cove`, `rest()` is `-v`, `--`, `x`.

### Indexes are `argv`'s

`Arg.index` is the argument's index in `argv`, 1 for the first after the program's name. `Args::make(argc, argv)` takes `main`'s parameters unchanged, `int` and `char **`, and starts at `argv[1]`; with an `argc` of 0 it walks nothing. The zero `Args`, `{}`, walks nothing too.[^index][^make-types]

### No messages, no error codes, no help text

`std::cli` returns no `Error` and adds no code to `error::STD`: its one failure, a missing value, is the `false` of `value()`. Usage and help text stay the program's, as cove's `USAGE` constant is ([src/main.cpp:54](src/main.cpp#L54)). Numbers in values are read with `std::fmt`'s `parse_int` and `parse_uint`.[^no-messages]

### Cost, and the standard for new modules

Each `next()` and `value()` costs one `strlen` of the argument (`to_str()`) and a few compares; `make` and `rest` cost a few stores. The module has no benchmark, no SIMD and no target file.[^cost]

---

## Public API

```cove
// lib/std/cli.cove: module std::cli
import std::libc::stddef { size_t };
import std::string { Str };
import std::slice { Slice };

// Importers get Str, the text of each argument, Slice, what rest returns, and size_t, an argument's index.
export { Str, Slice, size_t };

struct Arg {
    Str text;          // the argument as given, dashes included; it points into argv
    bool is_option;    // starts with '-', is longer than that, and no `--` came before it
    size_t index;      // its index in argv: 1 for the first argument after the program's name
}

struct Args {
    char **_argv;            // main's argv
    size_t _count;           // main's argc
    size_t _next;            // the index in _argv of the argument the next step reads
    bool _options_ended;     // whether next() has given a `--`, so no later argument is an option
}

impl Args {
    static inline Self make(int argc, char **argv);
    bool next(Arg *out);
    (Str, bool) value();
    Slice<char *> rest();
}
```

`make` is `static inline`; `next`, `value` and `rest` are ordinary out-of-line methods, not `inline`, since each runs once per argument. None is `const`. None is `[[discardable]]`.

---

## Internal Structure

The prototype's bodies, compiled and run under `tests/run.sh`'s `STRICT_C` flags:[^prototype]

```cove
static inline Self make(int argc, char **argv) {
    return (Self){ ._argv = argv, ._count = (size_t)argc, ._next = argc > 0 ? 1 : 0 };
}

bool next(Arg *out) {
    if (self._next >= self._count) {
        return false;
    }

    Str text = self._argv[self._next].to_str();
    bool is_option = !self._options_ended && text.len > 1 && text.data[0] == '-';

    self._options_ended = self._options_ended || (is_option && text.equals("--"));
    *out = (Arg){ .text = text, .is_option = is_option, .index = self._next };
    self._next++;

    return true;
}

(Str, bool) value() {
    if (self._next >= self._count) {
        return (Str){}, false;
    }

    Str text = self._argv[self._next].to_str();
    self._next++;

    return text, true;
}

Slice<char *> rest() {
    if (self._next >= self._count) {
        return (Slice<char *>){};    // no `_argv + _next`: the zero Args' _argv is null, and null + 0 is undefined in C23
    }

    Slice<char *> rest = { self._argv + self._next, self._count - self._next };
    self._next = self._count;

    return rest;
}
```

### Doc comments

Each follows `docs/conventions.md` (Doc comments): the sectioned layout for functions, structured comments for the structs, a trailing `//` comment on each field, and the cost as the last sentence of each function's comment. What each must say:

- **Module doc comment** (at most 60 words, `Example:` of at most 12 lines, then `See:`): "Command-line arguments: `Args`, a walk over `main`'s `argv` that gives each argument as an `Arg`, its text a `Str`, telling options from other arguments; `value()` takes an option's value and `rest()` the arguments left. The program decides which options exist and words its own messages." Example, checked to compile:

    ```cove
    import std::cli { Args, Arg };

    bool asks_for_help(int argc, char **argv) {
        Args args = Args::make(argc, argv);
        Arg arg;
        while (args.next(&arg)) {
            if (arg.is_option && arg.text.equals("--help")) {
                return true;
            }
        }
        return false;
    }
    ```

    `See: [the std::cli guide](https://covelang.org/std/cli/), [std::cli](https://covelang.org/api/std/cli/).`
- **`Arg`**: one argument as `next()` gives it; `text` points into `argv`, so it lives as long as `argv` does, the whole run for `main`'s; the zero `Arg` is an empty positional argument at index 0.
- **`Args`**: a walk over a program's arguments; the rule of what an option is (the table's first two rows as prose: `-Werror` is one option, `-` alone is not one); `--` is given as an option and ends the options; it holds a copy of `argv`'s pointer and changes nothing in `argv`; the zero `Args` walks nothing; its fields are private.
- **`make`**: `argc` and `argv` are `main`'s; `argv[0]`, the program's name, is skipped; an `argc` of 0 walks nothing. Returns `Self`. Cost: a few stores.
- **`next`**: `out` is written with the next argument, left alone after the last. Returns `bool`: true when `*out` was written, false after the last argument or after `rest()`. Cost: a `strlen` of the argument and a few compares.
- **`value`**: takes the next argument as the value of the option `next()` just gave, whatever it holds, `-O2` or `--` included, and never ends the options. Returns `Str`: the value, empty when none is left; `bool`: false when no argument was left. Cost: a `strlen` of the argument.
- **`rest`**: returns `Slice<char *>`: the arguments not yet walked, in `argv`'s storage, empty with a null `data` when none is left; ends the walk. Cost: a few stores.

A public doc comment names no `_` field (`docs/conventions.md`, Examples and Markdown).

---

## Ordered Implementation Steps

1. **Write `lib/std/cli.cove`.** The three-line license header ([lib/std/fs.cove:1](lib/std/fs.cove#L1)), the module doc comment, the imports and export line of `## Public API`, then `Arg`, `Args` and `impl Args` with the bodies of `## Internal Structure` and the doc comments of its Doc comments list. Check: `grep -cvE '^\s*(\*|/\*|//|$)' lib/std/cli.cove` prints at most 60, `wc -l lib/std/cli.cove` at most 230, and `python3 tools/style_check.py lib/std/cli.cove` prints nothing.

2. **Write `tests/std/source/cli_test.cove`**, one `[[test]]` per row of `## Expected Behaviour`, with this file's own helper `split`, which turns one `char` array of null-separated words into an `argv`:[^test-words]

    ```cove
    enum : size_t {
        MAX_ARGS = 8,    // more than any test's command line
    };

    /**
     * Splits a command line into `argv` as `main` gets it.
     *
     * Parameters:
     * - `words`: the arguments, the program's name first, each ended by a null byte.
     * - `size`: the bytes of `words`, its last null byte included: `sizeof(words)`.
     * - `argv`: receives a pointer to each argument, then a null pointer; room for `MAX_ARGS + 1`.
     *
     * Returns:
     * - `int`: the number of arguments, the program's name included.
     */
    static int split(char *words, size_t size, char **argv) {
        int argc = 0;
        size_t start = 0;

        for (size_t i = 0; i < size; i++) {
            if (words[i] == '\0') {
                argv[argc] = words + start;
                argc++;
                start = i + 1;
            }
        }

        argv[argc] = nullptr;

        return argc;
    }
    ```

    A test reads `char words[] = "cove\0build\0--release\0-j\0004\0main.cove"; char *argv[MAX_ARGS + 1]; Args args = Args::make(split(words, sizeof(words), argv), argv);`. It imports `std::types { size_t }`, `std::test` and `std::cli { Args, Arg, Str }`, and checks with `test::check`, `test::equal<size_t>` and `test::equal_text`. The file opens with the license header and a `//` line saying what it tests, as [tests/std/source/fs_test.cove](tests/std/source/fs_test.cove#L1) does. Check: from `tests/std`, `../../build/debug_checked/cove test --filter cli_test -Werror` followed by `tests/run.sh`'s `STRICT_C` flags ([tests/run.sh:124](tests/run.sh#L124)) passes every test.

3. **Write the API reference.** Run `make api-docs`, which adds `docs/api/std/cli.md` and the module's line in `docs/api/README.md`. Check: `git status docs/api` shows those two files and nothing else.

4. **Write the guide page `docs/std/cli.md`.** Its layout, after WRITING.md's rules for std pages:
    - `# std::cli`, then `[The standard library](README.md)`.
    - One paragraph: `Args` walks `main`'s arguments, `next(&arg)` gives each as an `Arg`, `value()` takes an option's value, `rest()` the arguments left; the program decides which options exist and words its messages. Then a link to `[The std::cli reference](../api/std/cli.md)`.
    - The whole-file example of `## Addendum: The guide's example`, as given there.
    - `## Options and other arguments`: the option rule and the first table of Architecture Decisions.
    - `## Values`: `value()`'s rule and its table.
    - `## The end of the options`: `--`, and `rest()` for a program's own arguments, as `cove run FILE args` passes everything after the file.
    - `## What the program keeps`: messages, help text and numbers (`fmt::parse_int`, `fmt::parse_uint`); no option table, no clustering, no `--name=value`, with the reason in one sentence each.

    Check: `python3 tools/docs/prose_check.py docs/std/cli.md` lists no paragraph over 150 words.

5. **List the module.**
    - `docs/std/README.md`: after the `std::fs` line ([docs/std/README.md:15](docs/std/README.md#L15)), `- [`std::cli`](cli.md), command-line arguments: `Args`, a walk over `main`'s `argv` that tells options from other arguments and takes their values.`
    - `mkdocs.yml`: `- std/cli.md` after `- std/fs.md` ([mkdocs.yml:165](mkdocs.yml#L165)).
    - `README.md`: add `` `std::cli` `` after `` `std::fs` `` in the standard library item ([README.md:97](README.md#L97)).
    - `docs/rationale/the-standard-library.md`: `- `std::cli`: command-line arguments.` after the `std::fs` line ([docs/rationale/the-standard-library.md:8](docs/rationale/the-standard-library.md#L8)), and a **Not chosen.** bullet: "An option table with callbacks, as `getopt_long`'s or a declarative parser's: Cove has no closures, and a program's own `if` chain already says which options take a value, so a table would say it twice."
    - `docs/from-c.md`: after the `rename(a, b)` row ([docs/from-c.md:198](docs/from-c.md#L198)), the row `| A `getopt_long` loop over an option table, reading `optarg` | `Args args = Args::make(argc, argv);` and `while (args.next(&arg))`, testing `arg.text.equals("-j")` and taking `Str v, bool given = args.value();`, with `import std::cli { Args, Arg };` | [The standard library](rationale/the-standard-library.md) |`.
    - `docs/tour.md`: after the **Numbers as text** item ([docs/tour.md:590](docs/tour.md#L590)), the item `- **Command-line arguments:** `import std::cli { Args, Arg };` gives `Args`, a walk over `main`'s arguments: `Args args = Args::make(argc, argv); Arg arg; while (args.next(&arg))` gives each one, `arg.is_option` tells `-v` or `--release` from a file name, and `Str value, bool given = args.value();` takes an option's value. [The reference](std/cli.md) has the details.`; and `` `std::cli` `` after `` `std::io` `` in the list of std pages near the end ([docs/tour.md:1012](docs/tour.md#L1012)).

    Check: `grep -n 'std::cli' README.md docs/tour.md docs/from-c.md docs/std/README.md docs/rationale/the-standard-library.md mkdocs.yml` shows one hit in each file but `docs/tour.md`, which has two.

6. **Update ROADMAP.md.**[^roadmap-branch]
    - The Tier 2 table's `std::cli` row: Contents becomes "Command-line argument parsing: `Args`, a walk over `argv` that the program drives, with `value()` and `rest()`; no option table. In place (`plans/implemented/std-cli.md`), designed against the C++ compiler's command line."
    - The opening sentence that lists what std holds ([ROADMAP.md:5](ROADMAP.md#L5)): add `std::cli` (command-line arguments) after `std::io`'s entry.
    - The Recommended order item that names `std::cli` (item 6, found with `grep -n 'std::cli' ROADMAP.md`): add, after its list of modules, "`std::cli` is done (`plans/implemented/std-cli.md`)".

7. **Record the decisions.**
    - Create `.agents/ssot/std-cli.md` with the content of `## Addendum: The area file`.
    - `.agents/ssot/README.md`: after the Paths and files line ([.agents/ssot/README.md:36](.agents/ssot/README.md#L36)), `- [Command-line arguments](std-cli.md): `std::cli`'s `Args`, a walk over `argv` that the program drives with its own `if` chain; an option is a whole argument starting with `-`, `--` included, which ends the options; `value()` takes the next argument verbatim, `(Str, bool)`; `rest()`; indexes are `argv`'s; no option table, clustering, `--name=value`, messages or help text.`
    - `.agents/ssot/iteration.md`: add a row to the table of walks for new containers: `| command-line arguments (`std::cli`) | `Args` itself, from `Args::make(argc, argv)`; `next(&arg)` writes each `Arg` and returns true, then false | none | an `Arg` has no address; `value()` and `rest()` take arguments out of the walk (plan std-cli) |`.

    Check: `grep -n 'std-cli' .agents/ssot/README.md .agents/ssot/iteration.md` shows both lines.

8. **Run the checks of `## Verification`.**

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `lib/std/cli.cove` |
| Create | `tests/std/source/cli_test.cove` |
| Create | `docs/api/std/cli.md` (by `make api-docs`) |
| Modify | `docs/api/README.md` (by `make api-docs`) |
| Create | `docs/std/cli.md` |
| Modify | `docs/std/README.md` |
| Modify | `mkdocs.yml` |
| Modify | `README.md` |
| Modify | `docs/rationale/the-standard-library.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/tour.md` |
| Modify | `ROADMAP.md` |
| Create | `.agents/ssot/std-cli.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/iteration.md` |

---

## Expected Behaviour

All rows are unit tests in `tests/std/source/cli_test.cove`. The arguments are those after the program's name, `p`, which is `argv[0]`.

| Test | Arguments | Calls | Results |
|---|---|---|---|
| `options_and_other_arguments_come_in_order_with_their_indexes` | `build --release -j 4 main.cove` | `next` five times with `value` after `-j`, then `rest` | `build`, not an option, index 1; `--release`, option, 2; `-j`, option, 3; value `4`, true; `main.cove`, not an option, 5; then `next` false; `rest` has length 0 |
| `a_single_dash_word_is_one_option_and_a_lone_dash_is_none` | `-Werror - ""` | `next` four times | `-Werror` option; `-` not an option; the empty argument not an option, length 0; then false |
| `a_value_is_the_next_argument_whatever_it_holds` | `--cflag -O2 --cflag -- -v` | `next`, `value`, `next`, `value`, `next` | `-O2` true; `--` true; `-v` is still an option |
| `a_missing_value_is_false` | `-j` | `next`, `value`, `next` | `-j`; empty text and false; false |
| `a_double_dash_is_an_option_and_ends_the_options` | `-- -v --` | `next` three times | `--` option, index 1; `-v` not an option; `--` not an option |
| `rest_gives_the_arguments_left_and_ends_the_walk` | `run tool.cove -v -- x` | `next` twice, `rest`, `next`, `rest` | `rest` has length 3, `data == argv + 3`, `data[0]` is `-v`; then `next` false; the second `rest` has length 0 and null `data` |
| `no_arguments_walk_nothing` | none (`argc` 1), and `Args::make(0, argv)` with `argv` holding only the null pointer, and `Args args = {};` | `next`, `value`, `rest` on each | `next` false; `value` empty and false; `rest` length 0, null `data` |

The guide's example, built by `make test`'s document check, covers a whole program with these calls; its messages, run by hand, are in `## Addendum: The guide's example`.

---

## Verification

- Size: `grep -cvE '^\s*(\*|/\*|//|$)' lib/std/cli.cove` prints at most 60; `wc -l lib/std/cli.cove` at most 230.
- Style: `python3 tools/style_check.py lib/std/cli.cove` prints nothing.
- Doc layouts: after `make PROFILE=release`, `python3 tools/docs/gen_api.py --doc-format build/release/cove std::cli` reports nothing.
- Tests: from `tests/std`, `../../build/debug_checked/cove test --filter cli_test -Werror` with the `STRICT_C` flags passes all seven tests.
- API reference: `python3 tools/docs/gen_api.py --check build/debug_checked/cove` names no stale page.
- Website: `make docs` builds with `--strict`.
- Prose: `python3 tools/docs/prose_check.py docs/std/cli.md` shows no paragraph over 150 words.
- Everything: `make test`, run only through the guarded wrapper of the user's memory (guarded-test-runs), never beside another heavy run. It covers the std runs in every profile, the `docs/std/cli.md` example, `api/examples` (the module doc comment's example), the doc-comment coverage of `test_vscode.sh`, and `tools/style_check.py` on `lib/`.

---

## Documentation Impact

- `std::cli` is a top-level module, so it gets its guide page `docs/std/cli.md`, a line in `docs/std/README.md` and a `nav` entry in `mkdocs.yml` (step 5).
- `docs/api/std/cli.md` and the module's line in `docs/api/README.md` come from `make api-docs` only, never by hand (step 3).
- The feature lists that name std's modules: `README.md`, `docs/tour.md`, `docs/rationale/the-standard-library.md`, and the C-patterns table of `docs/from-c.md` (step 5).
- No spec section changes, since a std module adds no language rule; `docs/conventions.md` is unchanged, since the module follows its rules and adds none.

---

## Potential Challenges

- **Octal escapes in the test words.** `"-j\04"` is `-j` and the byte 4, since an octal escape takes up to three digits; write `\000` before a word that starts with a digit: `"-j\0004"`.
- **No string literal in an `argv` array.** `char *argv[] = { "p" };` fails `-Wwrite-strings` under `STRICT_C`, and a cast fails `-Wcast-qual`; build `argv` with `split` from a `char` array.
- **`make api-docs` needs simdutf's flags.** Where pkg-config cannot give simdutf, run `make simdutf SIMDUTF_REPO=~/cpp/external_repos/simdutf` first.
- **`%.*s` takes an `int`.** The guide's example casts `(int)text.len` for `-Wformat=2`, and never passes the null `data` of an empty `Str` to `printf`.

---

## Critical Files

- [lib/std/bitset.cove:62](lib/std/bitset.cove#L62): `Iter` and its `bool next(size_t *out)`, the walk shape `Args` follows, with its doc comments.
- [lib/std/fs.cove](lib/std/fs.cove): a small std module's layout, module doc comment and export line.
- [lib/std/string.cove:805](lib/std/string.cove#L805): `char *::to_str`, which `next` and `value` call; [lib/std/string.cove:122](lib/std/string.cove#L122): `Str::equals`.
- [lib/std/slice.cove](lib/std/slice.cove): `Slice<T>`, which `rest` returns.
- [src/main.cpp:215](src/main.cpp#L215) to [src/main.cpp:351](src/main.cpp#L351): the C++ parse that the design covers.
- `docs/conventions.md` (Doc comments) and `docs/std/README.md` (Rules for every module).
- [docs/std/fs.md](docs/std/fs.md): a guide page's shape.
- [tests/std/source/fs_test.cove](tests/std/source/fs_test.cove): a std test file's shape.

---

## Non-Goals

- **Short options clustered (`-abc`), attached values (`-j4`) and `--name=value`.** They would change how cove reads `-Werror` and `--filter=x`; a program that wants `--name=value` splits `arg.text` with `Str::cut("=")`.[^whole-word]
- **An option table, generated usage or help text, and error messages.** The program keeps them.[^no-table][^no-messages]
- **Typed values.** Numbers come from `std::fmt`; a choice among words is `value.equals(...)`.
- **Environment variables.** `COVE_PATH`, `COVE_HOME` and the others belong to `std::os`.
- **Porting the compiler's command line.** The port uses `std::cli` later; the addendum says how.
- **Using `std::cli` in `std::test`.** `test::run` keeps its two `strcmp`s over `argv` ([lib/std/test.cove:682](lib/std/test.cove#L682)), since a test binary's command line is cove's runner's, not a user's.
- **A benchmark.**[^cost]

---

## Addendum: The compiler's command line

Every shape and message of cove's parse, with the `std::cli` calls the port uses. Line numbers are in [src/main.cpp](src/main.cpp). The messages go through the port's own `error_general`, as `cove::error_general` prints them today, so their text and prefix are unchanged; after a parse failure the port prints `USAGE` on stderr and exits with 2, as [src/main.cpp:1606](src/main.cpp#L1606) does.

| Shape or message | Today | In the port |
|---|---|---|
| The command first; `help`, `-h` or `--help` print `USAGE` on stdout, exit 0; no argument means `build` in a project; anything else prints `USAGE` on stderr, exit 2 | 1584–1609 | the first `next()`: `false` means no argument; else `arg.text` compared with the command words; `-h` arrives as an option |
| A flag with no value: `--release`, `-Werror`, `--tests`, `--index`, `--unsaved`, `--watch`, `--bench`, `--no-debug-info`, `--warn-c-names`, `--warn-unused-imports` | 304–326 | `arg.is_option` and `arg.text.equals(...)` |
| An option whose value is the next argument, verbatim: `--root`, `-d`, `-o`, `--cflag` (repeatable), `-j`, `--timeout`, `--filter`, `--extract`, `--c-visibility`, `--cc` | 289–302 | `args.value()` |
| `option '<option>' needs a value` | 219 | `value()` returns false; the message quotes `arg.text` |
| `the option '--cc' is gone: …` | 234 | after `value()` returns true, so a missing value is reported first, as today |
| `'-j' needs a positive number, not '<value>'` | 242 | `fmt::parse_int(value)` failed, or the number is below 1 or above `INT_MAX` (`from_chars` into an `int` refuses the same texts: no `+`, no spaces, no `0x`) |
| `'--timeout' needs a positive number of seconds, not '<value>'` | 250 | `fmt::parse_uint(value)` failed, or the number is below 1 or above `UINT32_MAX` |
| `'--c-visibility' needs 'strict' or 'transitive', not '<value>'` | 260 | `value.equals("strict")`, `value.equals("transitive")` |
| `unknown option '<argument>'` | 328 | the chain's last branch for `arg.is_option` |
| `-` alone is a file, not an option | 285 | `is_option` is false for a one-byte argument |
| `--` ends the options; the rest is the program's; `--` counts as given; `program_at` is its index | 293–299 | `arg.text.equals("--")`, then `args.rest()`; `program_at` from `arg.index` |
| `cove run FILE args`: everything after the file is the program's, `--` included | 338–343 | `args.rest()` after the first file argument; `program_at` is `arg.index + 1` |
| `cove query KIND SUBJECT [FILE]`: three arguments that are no options | 331–334 | counted by the program; `query_at` from `arg.index` |
| `unexpected argument '<argument>'` | 345 | an argument that is no option once every place is filled |
| `given`: each option as spelled, `--` included, values left out, for `option_misuse` | 285–287 | append `arg.text` whenever `arg.is_option`; a value from `value()` is never appended |
| `watch_flags`: the indexes of `--watch`, so that `--cflag --watch` keeps its value | 314 | `arg.index` |
| The mode checks (`'-o' belongs to 'cove build'`, `'--release' needs a project; …`, the query and file checks) | 414–478 | unchanged program logic over `given` and the parsed values |

C++'s indexes count from the first argument after `cove`; `arg.index` counts from `argv[0]`, so each is the C++ index plus 1, and the port's `command_line` is `argv` from index 1.

---

## Addendum: The guide's example

The whole-file example for `docs/std/cli.md`. It was built with `cli` as a project module in place of `std::cli` under the `STRICT_C` flags and `-Werror`, and run.[^prototype]

```cove
// launch.cove
import std::io;
import std::fmt;
import std::cli { Args, Arg, Str, Slice };

/**
 * Reports a misuse of the command line on the standard error.
 *
 * Parameters:
 * - `before`: the message's text before `text`.
 * - `text`: the argument or value the message quotes.
 * - `after`: the message's text after it.
 *
 * Returns:
 * - `int`: 2, the exit status for misuse that getopt-based tools give.
 */
static int misuse(const char *before, Str text, const char *after) {
    stderr.printf("launch: %s%.*s%s\n", before, (int)text.len, text.data, after);

    return 2;
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg;
    bool quiet = false;
    int64_t times = 1;

    while (args.next(&arg)) {
        if (!arg.is_option) {
            Slice<char *> rest = args.rest();    // the program's own arguments, options or not

            if (!quiet) {
                io::printf("%.*s with %zu arguments, %lld times\n", (int)arg.text.len, arg.text.data, rest.len,
                           (long long)times);
            }

            return 0;
        } else if (arg.text.equals("--")) {
            continue;    // the options end: the next argument is the program, even one that starts with '-'
        } else if (arg.text.equals("--quiet")) {
            quiet = true;
        } else if (arg.text.equals("-n")) {
            Str value, bool given = args.value();

            if (!given) {
                return misuse("option '", arg.text, "' needs a value");
            }

            int64_t n, fmt::Error e = fmt::parse_int(value);

            if (e.failed() || n < 1) {
                return misuse("'-n' needs a positive number, not '", value, "'");
            }

            times = n;
        } else {
            return misuse("unknown option '", arg.text, "'");
        }
    }

    stderr.write_line("launch: needs a program to run");

    return 2;
}
```

Run by hand:

| Command | Output | Exit |
|---|---|---|
| `launch -n 3 make -j 4 all` | `make with 3 arguments, 3 times` | 0 |
| `launch -- -tool x` | `-tool with 1 arguments, 1 times` | 0 |
| `launch -n` | `launch: option '-n' needs a value` | 2 |
| `launch -n 0 x` | `launch: '-n' needs a positive number, not '0'` | 2 |
| `launch -x` | `launch: unknown option '-x'` | 2 |
| `launch` | `launch: needs a program to run` | 2 |

---

## Addendum: The area file

The content of `.agents/ssot/std-cli.md`:

```markdown
# Command-line arguments

`std::cli`'s `Args`, a walk over `argv` that the program drives with its own `if` chain; an option is a whole argument starting with `-`, `--` included, which ends the options; `value()` takes the next argument verbatim; `rest()` the arguments left; no option table, messages or help text.

## Decisions

Tier 2 before the port (user decision, 2026-12-15): the tier 2 modules the compiler port needs, `std::cli` among them, are written before the port and designed against the C++ compiler's uses (ROADMAP.md, After tier 1). For the port (user decisions, 2026-12-15): an optional value is a `(T, bool)` multiple return or a pointer that may be null, with no optional type, which `value()` follows.

## Plan choices

From plan std-cli, not the user's and open to change:

- A walk the program drives, `while (args.next(&arg))`, in iteration.md's shape for elements with no address; no option table and no callbacks, since Cove has no closures and the program's `if` chain already says which options take a value.
- An option is an argument that starts with `-`, is longer than that byte, and comes before any `--`; its text is the whole argument. No clustered short options, no attached values, no `--name=value`: cove's `-Werror` is one option, and its parse takes values only as separate arguments.
- `--` is given as an option, then ends the options, so a program can tell `cove build -- x` from `cove build x`.
- `value()` returns `(Str, bool)`, taking the next argument verbatim (`--cflag -O2`, `--cflag --`) and never ending the options; a missing value is its `false`, not an `Error`, and no code is added to `error::STD`.
- `rest()` returns a `Slice<char *>` into `argv` and ends the walk; empty with a null `data` when nothing is left.
- `Arg.index` is the index in `argv`; `Args::make(int argc, char **argv)` takes `main`'s parameters and starts at `argv[1]`; the zero `Args` walks nothing.
- The module writes no message and no help text; numbers come from `std::fmt`.
- No benchmark, SIMD or target file: one `strlen` per argument, run once per process.

## Known gaps

None.
```

---

## Notes

[^prototype]: The design was checked before writing this plan. `Arg`, `Args` and the four functions of `## Internal Structure`, as a module `cli` of a scratch project, built with the main tree's `build/debug_checked/cove` (commit 9396275e) under `-Werror` and `tests/run.sh`'s `STRICT_C` flags. Two tests in the shape of step 2, `split` included, passed under `cove test`. The guide's example, importing `cli` in place of `std::cli`, built the same way and gave the outputs in its addendum's table. With short doc comments and no license header, the module was 46 code lines by the size formula.

[^walk-shape]: iteration.md's plan choices give new walks two shapes: an address, then null, for elements that have addresses, and `bool next(T *out)` for elements that have none. An `Arg` is built at each step, so it has no address to give. The user chose the `bool` shape for `BitSet`'s walk on 2026-12-09, with `while (it.next(&i))`. `(Arg, bool) next()`, the port's shape for optional values, would not fit in a `while` condition.

[^no-table]: getopt_long, Python's argparse and Rust's clap take a table of options so that the parser knows which ones take a value. Here the program knows that already, and says it by calling `value()`. A table would hold a second copy of what the program's chain holds, and callbacks need closures, which Cove does not have. Cove's own command line also has rules per command and per mode (`OPTION_USES`, [src/main.cpp:376](src/main.cpp#L376)), which no common table format expresses, so cove would keep its checks after parsing anyway. Rust's lexopt has the same driven shape and was the model.

[^whole-word]: getopt-style clustering would read `-Werror` as `-W` `-e` `-r` `-r` `-o` `-r`, so cove's single-dash words rule it out. Cove takes every value as a separate argument, so attached values have no user in the design target. Splitting `--filter=x` would also change what cove says about it today: `unknown option '--filter=x'`. The port would then need an extra rule to keep that message exact. A program that wants `--name=value` can split `arg.text` with `Str::cut("=")` itself.

[^dashdash]: Cove reports `'--' belongs to 'cove run'` for `cove build -- x` ([src/main.cpp:391](src/main.cpp#L391) lists `--` among the options) and records the index of `--` as `program_at` for `--watch`. A parser that dropped `--` would give `cove build -- x` and `cove build x` the same arguments, and the port could not tell the two apart.

[^value-verbatim]: `take_option_value` takes `args[++i]` whatever it holds ([src/main.cpp:225](src/main.cpp#L225)), so `--cflag -O2` passes `-O2` to clang and `--cflag --` passes `--`, after which options go on. `value()` does the same, so the port's command line means what today's does.

[^optional]: The user decided on 2026-12-15 that the port's optional values are `(T, bool)` multiple returns or nullable pointers. A missing value is the program's misuse to report in its own words, not a failure of the module, so it gets no `Error` code. A code would also have to carry the option's name to make an exact message.

[^no-messages]: Every message of cove's parse names an option or a value and its meaning for cove: `'-j' needs a positive number`. A module that wrote messages would need a template per kind of failure and would still not know which options exist. Leaving the text to the program keeps it exact by construction, which CLAUDE.md asks of cove's diagnostics.

[^index]: `watch_command` rebuilds the command line without the arguments taken as `--watch`, by their indexes ([src/main.cpp:1516](src/main.cpp#L1516)), so that `--cflag --watch` keeps its value. `query_at` and `program_at` are indexes too. `argv`'s own index is the one fact every caller can map without knowing how the walk counts.

[^make-types]: `main` receives `int argc, char **argv`. A `const char *const *` parameter would need a cast at every call in C, since C adds qualifiers only at the first level of a pointer. `std::test`'s `run(int argc, char **argv, …)` takes the same pair ([lib/std/test.cove:682](lib/std/test.cove#L682)). An `argc` of 0 is possible on Linux, for a program started with an empty `argv`, so `make` starts at index 0 then and walks nothing.

[^null-plus-zero]: The zero `Args` has a null `_argv`, and `null + 0` is undefined in C23, so `rest()` returns `{}` rather than `_argv + _next` when nothing is left. An empty slice with a null `data` is std's zero slice (slices.md).

[^cost]: ROADMAP.md's principle 1 asks a new module to start from the fastest known strategy and aim for parity with common implementations. Argument parsing runs once per process over a few dozen arguments. Each step here costs one `strlen` and a few compares, which is no more than getopt_long, which compares each option against its table, or lexopt, which converts each `OsString`. As with `std::slice`, which met the standard by costing nothing beyond its layout, there is nothing to measure that a program could notice, so the module has no benchmark.

[^test-words]: Under `STRICT_C`, `-Wwrite-strings` rejects a string literal as a `char *`, and `-Wcast-qual` rejects casting the qualifier away, so a test cannot write `char *argv[] = { "p", nullptr };`. One `char` array of null-separated words, split into pointers, is writable and needs no cast; `tests/std/source/string_test.cove:702` builds its `argv` from a writable array the same way.

[^roadmap-branch]: On `main`, ROADMAP.md's After tier 1 section says the tier 2 modules are written alongside the port. The branch `feature/roadmap-update` (commit 9396275e, not yet merged) rewrites it to "Tier 2 first" and adds the Recommended order's item 6 for the operating system layer. Step 6 finds its places by the `std::cli` text, which both versions have, so it applies to whichever is on `main` when the plan is implemented.

---

## Implementation Notes

- **The API page before `make api-docs`.** `gen_api.py` checks that each `See:` link of a doc comment names a page of `docs/`, and the module doc comment links `https://covelang.org/api/std/cli/`, the page `make api-docs` is about to write. The first run therefore stopped with `See: links https://covelang.org/api/std/cli/, which is no page of docs/`. An empty `docs/api/std/cli.md` written first let the run go on, and the run wrote the page over it. Every new module meets this; `site_faults` could count the pages the run writes as present, which is a change to the tool outside this plan.
- **`equal_text` for `rest()`'s first element.** Step 2 names `test::equal_text` and the Expected Behaviour row says `data[0]` is `-v`. `test::equal_c_text` takes `[[exact]] const char *`, so a `char *` element is compared as `rest.data[0].to_str()` with `equal_text`.
- **One helper for the empty walks.** `no_arguments_walk_nothing` checks `next`, `value` and `rest` on three walks, so the test file has a second static helper, `check_walks_nothing(Args *)`, beside `split`.
- **The rationale's Not chosen bullet names `std::cli`.** The page's Not chosen list covers every module of std, so the bullet starts "An option table with callbacks for `std::cli`" rather than the plan's "An option table with callbacks", so that a reader knows which module it is about. The plan's check of one `std::cli` hit per file therefore finds two in `docs/rationale/the-standard-library.md`, and `mkdocs.yml` spells the page `std/cli.md`.
- **ROADMAP.md's Recommended order item.** "`std::cli` is done (`plans/implemented/std-cli.md`)" went in parentheses after "designed against the C++ compiler's uses", which ends the item's list of modules.
- **Audit round 1: the module example counts options.** The plan's module example, `asks_for_help`, had no blank line before its `while` or its last `return`, which `docs/conventions.md` (Formatting) requires and which every example in `lib/` follows. With the two blank lines it has 14 lines, over the 12-line cap of a module example. The example now counts the options of an `Args` passed by value: `Arg arg;`, a counter, the walk adding `arg.is_option`, and the return, 12 lines. The rule restored is the blank-line rule for examples, which no tool checks: review alone holds an example to it. The new shape passes the checks that do read the example, `api/examples`, which builds it with the strict C flags, and the 12-line check of `gen_api.py`. The example no longer calls `Args::make`, which the guide page's example and `make`'s doc comment show.
