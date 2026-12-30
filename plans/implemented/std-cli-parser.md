# std::cli::parser — Implementation Plan

## Overview

A new standard library module, `std::cli::parser` in `lib/std/cli/parser.cove`, parses a command line that the program declares. The program writes an array of `Item`s: its options, flags, arguments and subcommands, each with a pointer to the variable it sets. `Parser.parse(argc, argv)` stores the values, reports a misuse, and prints the help text.

The module reads the arguments through `Args` ([lib/std/cli.cove](lib/std/cli.cove)), which does not change. A program that uses only `Args` pays nothing for the new module. Nothing under `src/` changes.

**Size budget:** at most 470 lines of Cove code in `lib/std/cli/parser.cove`, counted by the formula in `## Verification` (closing braces included, comments and blank lines not), and at most 1,450 lines with the license header and doc comments. A complete prototype took 448 code lines.[^prototype] Tests and documents are outside the budget.

---

## Architecture Decisions

Decided by the user (2026-12-30): build it now, before tier 3; accept `--name=value`; no clustered short flags (`-xvf`) for now; subcommands in the first version; the declarations are an array of `Item`s; `Value.read` returns std's `Error`, and `parse` returns an exit status and whether to go on; no built-in `--version`. Everything else below is a plan choice and open to change.

### Where it belongs

The module sits on top of `Args`, which already decides what an option is and where `--` ends the options. `Args` keeps its contract, so the two forms stand side by side: `Args` for a program that drives the walk itself, `Parser` for one that declares its command line.

The precedent for the option table is the compiler's own `OPTIONS` ([src/main.cpp:298](src/main.cpp#L298)): one row per option, holding its name, value name, help, the commands it belongs to, and a function that stores the value. The precedent for a module below another is `std::mem::arena` ([lib/std/mem/arena.cove](lib/std/mem/arena.cove)).

What goes away: the claims in the documents that std has no option table and no `--name=value`. They stay true of `Args` only.

### Declarations are an array the program owns

The program fills an `Item items[]` and gives it to the `Parser` as a `Slice<Item>`. The module therefore has no capacity limit, no allocator, no failure while declaring, and nothing to free.[^array] The array must not be `const`: `parse` marks each `Item` it has seen.

The texts and targets are borrowed. They must live until `parse` returns, and the texts are usually literals. A `Str` or `Slice<char *>` that `parse` stores points into `argv`.

### Lists of words are one `Str`

Several names, commands or choices are written in one text, separated by spaces: `"-n --times"`, `"build run"`, `"strict transitive"`. This is how `OPTIONS` lists its commands. A choice that holds a space cannot be declared.

An argument the user types is always compared whole. The single argument `"-n --times"` is not an option.

### Values are typed through the trait `Value`

`Value` has one function, `Error read(Str text)`. It stores the value and returns success, or returns why it cannot, by std's error convention: usually the `Error` that `std::fmt` gave, or `error::from_std(error::OUT_OF_RANGE)`. The module implements it for `Str`, `int`, `int64_t`, `size_t` and `double`. A program implements it for its own structs.

An `Error` holds no text of the program's, so the wording belongs to the declaration: `.needs` says what the option or argument takes.[^reason]

| Declared with | `-n many` reports |
|---|---|
| `.needs = "a number above 0"` | `'-n' needs a number above 0, not 'many'` |
| no `.needs` | `'-n' cannot take 'many': invalid number` |

`.needs` replaces the reason for any value refused, a failed choice included. It never replaces `OUT_OF_MEMORY` of `error::STD`, which is no misuse (_The parser prints_, below).

A variable's value before `parse` is its default. An option given twice keeps the last value.

`impl Value` for an enum is not possible, so a fixed set of words is a `Str` target with `.choices`.

### Seven kinds of `Item`

Each is made by a static function of `Item`:

| Function | Declares | Target |
|---|---|---|
| `command` | a subcommand | none; `Parser.command` holds the chosen name |
| `flag` | an option with no value | `bool *`, set to true |
| `option` | an option with a value | `T *` |
| `repeated` | an option that may be given many times | `List<T> *`, to which each value is appended |
| `positional` | one argument, required unless `.required = false` | `T *` |
| `positionals` | one or more arguments; none is allowed with `.required = false` | `List<T> *` |
| `rest` | everything left, options included, as `argv` holds it | `Slice<char *> *` |

`repeated` and `positionals` are functions of their own, not a parameter, so the compiler checks that the target is a list.[^lists] The program owns the list, chooses its allocator and frees it. `rest` allocates nothing.

### Subcommands share one array

A program with `command` items takes its first non-option argument as the command. `.commands = "build run"` ties an item to those commands. An item without `.commands` belongs to all of them. So an option that several commands share is declared once.

| Command line, with `--release` for `build run` and `--quiet` for all | Result |
|---|---|
| `cove build --release` | `command` is `build`, `release` true |
| `cove --quiet build` | accepted: `--quiet` belongs to all |
| `cove --release build` | misuse: `'--release' belongs to: build run` |
| `cove clean --release` | the same misuse |
| `cove` | misuse: `'command' is missing` |

Two commands may each declare an option of the same name, with other targets and help, when their `.commands` do not overlap. The parser takes the item of the chosen command.

After `parse`, the program compares `parser.command` with the names it declared: `if (cove.command == "build")`.

### Reading one argument

| Argument | Rule |
|---|---|
| `--name=value` | the value is what follows the first `=`, and may be empty |
| `--name value`, `-n value` | the next argument is the value, whatever it holds: `-5`, `--`, `--other` |
| `-n=5`, `-n5` | misuse, `'-n=5' is not an option`; only names with two dashes split at `=` |
| `--flag=value` on a flag | misuse, `'--flag' takes no value` |
| `-Werror` | one option of that name; nothing is split |
| `-5` where an argument is expected | an option, so misuse unless declared; `-- -5` passes it as an argument |
| `-` | an argument, as in `Args` |

### Positionals are filled in declaration order, and `rest` starts by itself

Each non-option argument goes to the first `positional` of the command that has no value yet. `positionals` takes all that are left. Options may stand between them.

`rest` starts at the first non-option argument that no positional before it takes. When a positional before it has just been filled, `rest` starts directly after, options included.

`--` ends the options. With a `rest`, optional positionals before it are then skipped; required ones are still filled.

| Declared for `run` | Arguments after `run` | Result |
|---|---|---|
| `[file] [arguments]...` | `a.cove -v -- x` | `file` is `a.cove`; the rest is `-v`, `--`, `x` |
| `[file] [arguments]...` | `-- a b` | `file` keeps its default; the rest is `a`, `b` |
| `<file> [arguments]...` | `-- -tool x` | `file` is `-tool`; the rest is `x` |
| `<program>...` as a `rest` | `-q make -j 4` | `-q` is the program's own option; the rest is `make`, `-j`, `4` |

These rules give what `cove run` does today.

### The parser prints, and never ends the process

`parse` returns `(int, bool)`: the exit status and whether to go on.

| Outcome | Stream | Returns |
|---|---|---|
| parsed | none | `0, true` |
| `--help` or `-h` | help on stdout | `0, false` |
| misuse | the message on stderr | `2, false` |
| out of memory, from a list or a `read` | the message on stderr | `1, false` |

It stops at the first problem. Targets set before it keep their new values. `--help` is the parser's own name. `-h` is too, unless the program declares a `-h`. `--help` counts where it stands: after a command it shows that command's help, and a misuse before it is reported instead.

A misuse prints two lines, the second naming the chosen command if there is one:

```text
cove: '-j' needs a number above 0, not 'x'
try 'cove build --help'
```

The text is built in a `string::Builder` on `mem::heap`, and only for help or a misuse. When memory runs out, that text is cut short and the status stays the same. A list that cannot grow is reported as `'--cflag' cannot take '-O2': out of memory`, with status 1 and without the `try` line, since the command line is not at fault.

### A mistake in the declarations stops a debug build

`parse` starts with `assert(is_well_declared(self))`, as the conventions ask for a wrong argument that gives a wrong result. Before the assert fails, stderr names the item:

| Mistake | Line on stderr |
|---|---|
| two items with a shared name, for overlapping commands | `std::cli::parser: '--quiet' is declared twice` |
| a word in `.commands` that no `command` declares | `std::cli::parser: '--scale' is for a command not declared` |
| an option or flag whose text does not start with `-` | `std::cli::parser: 'quiet' is an option whose name does not start with '-'` |
| an option named `--help` | `std::cli::parser: '--help' is the parser's own` |

### Messages are tested as text

The static function `read_arguments(parser, argv, &text)` does all the work and writes the complete output into a `Builder`. `parse` only picks the stream. Tests call `read_arguments` directly, since a test may reach a module's statics (spec 7.9), and compare whole texts. One project script checks the streams and exit statuses.

---

## Public API

```cove
// module std::cli::parser
import std::cli { Arg, Args, Str, Slice };
import std::error { Error };
import std::list { List };

// Importers get Str, the type of every text here, Slice, the type of a `rest` target, and Error, what `read` returns.
export { Str, Slice, Error };

trait Value {
    Error read(Str text);    // stores the value, or returns why it cannot
}

impl Value for Str { … }
impl Value for int { … }
impl Value for int64_t { … }
impl Value for size_t { … }
impl Value for double { … }

struct Item { /* private fields */ }

impl Item {
    static Self command(Str name, Str help = "");
    static Self flag(Str names, bool *target, Str help = "", Str commands = "");
    static Self option<T: Value>(Str names, T *target, Str value = "VALUE", Str help = "", Str commands = "",
                                 Str choices = "", Str needs = "", bool required = false);
    static Self repeated<T: Value>(Str names, List<T> *target, Str value = "VALUE", Str help = "", Str commands = "",
                                   Str choices = "", Str needs = "", bool required = false);
    static Self positional<T: Value>(Str name, T *target, Str help = "", Str commands = "", Str choices = "",
                                     Str needs = "", bool required = true);
    static Self positionals<T: Value>(Str name, List<T> *target, Str help = "", Str commands = "", Str choices = "",
                                      Str needs = "", bool required = true);
    static Self rest(Str name, Slice<char *> *target, Str help = "", Str commands = "", bool required = false);
}

struct Parser {
    Str name;             // the program's name, for the usage line and the messages
    Str about;            // what the program does, for the help text
    Slice<Item> items;    // the declarations, borrowed
    Str command;          // set by parse(): the chosen command, empty when there is none
}

impl Parser {
    (int, bool) parse(int argc, char **argv);
}
```

Named arguments must stand in parameter order (spec 7.16): `.value`, `.help`, `.commands`, `.choices`, `.needs`, `.required`.

Use, checked to compile and run:

```cove
bool quiet = false;
int64_t times = 1;
Slice<char *> program = {};
Item items[] = {
    Item::option("-n --times", &times, .value = "N", .help = "how many times to run it"),
    Item::flag("-q --quiet", &quiet, .help = "print nothing"),
    Item::rest("program", &program, .help = "the program and its arguments", .required = true),
};
Parser launch = { "launch", "Runs a program several times.", items };
int status, bool run = launch.parse(argc, argv);

if (!run) {
    return status;
}
```

`launch --help` prints:

```text
usage: launch [options] <program>...

Runs a program several times.

arguments:
  program           the program and its arguments

options:
  -n, --times N     how many times to run it
  -q, --quiet       print nothing
  -h, --help        print this help
```

---

## Internal Structure

`Item`'s fields:

```cove
_Kind _kind;                 // which function made it
Str _names;                  // its names, separated by spaces; a positional's or command's one name
void *_target;               // the variable it sets; null for a command
Error (*_read)(void *, Str); // stores one value in `_target`; null for a command and a rest
Str _value;                  // what the help calls its value; empty for all but options
Str _help;
Str _commands;               // the commands it belongs to; empty for all
Str _choices;                // the values it takes; empty for any
Str _needs;                  // what a message says it takes; empty for the Error's own text
bool _required;
bool _many;                  // repeated, positionals and rest
bool _given;                 // set by parse
```

`enum _Kind { _COMMAND, _POSITIONAL, _REST, _OPTION, _FLAG }`: the order matters, since `_kind >= _OPTION` means an option or a flag, and the help's sections take ranges. `enum _Outcome { _GO_ON, _HELP, _MISUSE, _NO_MEMORY }` is what each step returns.

Three functions are the `_read` pointers. They start with `_` and are not `static`, since a generic function cannot use a static one of its module (spec 8.4):

```cove
Error _read_one<T: Value>(void *target, Str text);     // T *value = target; return value.read(text);
Error _read_more<T: Value>(void *target, Str text);    // reads into a T, then pushes it to the List<T>
Error _set_flag(void *target, [[maybe_unused]] Str text);
```

The walk, whose branch order decides the rules above:

```cove
while (outcome == _GO_ON && args.next(&arg)) {
    bool dashes = arg.is_option && arg.text == "--";

    if (arg.is_option && !dashes) {
        outcome = take_option(parser, &args, arg.text, text);
    } else if (choosing && !dashes) {
        outcome = choose_command(parser, arg.text, text);
        choosing = false;
    } else if (!take_rest(parser, &args, argv[arg.index + dashes:], .ended = dashes) && !dashes) {
        outcome = take_positional(parser, &args, arg, argv[arg.index + 1:], text);
    }
}

return outcome == _GO_ON ? check_required(parser, text) : outcome;
```

- `next_positional(parser, ended)` returns the first item of the command that is a `rest`, or a positional that is `_many` or not `_given`. With `ended`, it skips positionals that are not required.
- `take_rest(parser, args, arguments, ended)` returns false unless `next_positional` gives a `rest`. Otherwise it stores `arguments`, sets `_given` when there are any, and calls `args.rest()` to end the walk.
- `take_positional` stores the argument, then calls `take_rest` with the arguments after it.
- `take_option` splits at `=` only when the argument starts with `--`. It checks in this order: `--help`, or `-h` when undeclared; not declared; belongs to other commands; a flag with a value; a missing value. Then it calls `store`.
- `find_option` returns the item that applies to the chosen command, else any item of that name, so that the message can say which commands it belongs to.
- `store` checks `.choices`, then calls `_read`. For a refused value it writes `'NAME' needs NEEDS, not 'TEXT'` when the item has `.needs`, else `'NAME' cannot take 'TEXT': REASON`. The reason is the `Error`'s `message()`, or `not one of strict transitive` for a failed choice. For `OUT_OF_MEMORY` it always writes the second form and returns `_NO_MEMORY`.

The help has no trailing blanks and no doubled blank lines: `write_label`'s padding is written only when text follows it, and an empty `about` or command help is left out with its blank line.[^blanks]

The words of a text are read by one helper, `next_word(Str *words)`, which skips repeated spaces. `has_word` and `share_word` are built on it.

---

## Ordered Implementation Steps

1. **Tests first.** Create `tests/std/source/cli/parser_test.cove` with the cases marked *unit* in `## Expected Behaviour`. Import `std::cli::parser` whole beside `{ Item, Parser }`, to call `parser::read_arguments`. Reuse the `split` helper's form from `tests/std/source/cli_test.cove`. Check: `make test ONLY='std*'` fails, since the module is missing.
2. **Create `lib/std/cli/parser.cove`** in the order of `docs/conventions/names-and-files.md`: license header, module doc comment, imports, export line, constants, `Value` and its impls, the `_read` functions, `_Kind`, `Item` and its impl, the word helpers, `Parser`, `_Outcome`, the static functions, `impl Parser`.
    - Constants, each with its reason: `EXIT_MISUSE = 2`, the status getopt-based tools give; `LABEL_WIDTH = 20`, the column where help starts, as in `cove help`; `LABEL_GAP = 2`, the least room before it.
    - Mark `is_well_declared` `[[maybe_unused]]`: a build with `NDEBUG` drops its only call.
    - Check: `build/release/cove check lib/std/cli/parser.cove` and `build/release/cove fmt --check lib/std/cli/parser.cove`, then step 1's tests pass.
3. **Doc comments.** Every declaration has one, statics and fields included. Public functions, `Value`, `Item` and `Parser` have an `Example:`. `Value`'s example is a `Count` that takes only numbers above 0: it passes on `fmt::parse_int`'s `Error`, gives `OUT_OF_RANGE` for a number below 1, and is declared with `.needs`. `Value`'s description says that a code of a program's own domain has no text in `Error.message()`, so such a type is declared with `.needs`. The descriptions carry the rules of `## Architecture Decisions`: what is borrowed, defaults, and the order of positionals. `parse`'s `Cost:` is O(a × i) in the arguments and items, comparing names; it allocates only for help or a misuse, besides what lists grow. Check: `python3 tools/docs/gen_api.py --doc-format build/release/cove std::cli::parser`.
4. **Create `tests/project/test_std_cli.sh`** with the cases marked *script*, on the helpers of `tests/project/lib.sh`, as `test_std_pool.sh` does. Check: `make test ONLY='project/test_std_cli'`.
5. **Documents,** as listed in `## Documentation Impact`, then `make PROFILE=release api-docs`. Check: `make docs`.
6. **ssot and roadmap,** as listed there.
7. **Full run:** `make test`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `lib/std/cli/parser.cove` |
| Create | `tests/std/source/cli/parser_test.cove` |
| Create | `tests/project/test_std_cli.sh` |
| Create, generated | `docs/api/std/cli/parser.md` |
| Modify, generated | `docs/api/README.md` |
| Modify | `docs/std/cli.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/rationale/the-standard-library.md` |
| Modify | `docs/tour/input-output-and-text.md` |
| Modify | `docs/from-c/files-processes-and-networking.md` |
| Modify | `docs/book/the-command-line.md` |
| Modify | `ROADMAP.md` |
| Modify | `.agents/ssot/std-cli.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

The unit tests use one parser, `tool`, with commands `build`, `run`, `query` and `init`. `--quiet -q` is a flag for all commands. `--release` is a flag for `build run query`. For `build run` there are `-j --jobs` (`int`), `--cflag` (repeated) and `--c-visibility` (choices `strict transitive`). `init` has the required option `--scale` (`double`). The positionals are `kind` (`query`, choices `def refs`), `file` (`build run query`, optional) and `rest` `arguments` (`run`).

| Case | Arguments | Expected | How |
|---|---|---|---|
| all forms of a value | `build -j 4 --cflag -O2 --cflag=-g --jobs=5 a.cove` | jobs 5, two cflags, file `a.cove` | unit |
| empty attached value | `build --cflag=` | one empty cflag | unit |
| value that looks like an option | `build --cflag --` | cflag `--`, options go on | unit |
| defaults | `build` | every variable keeps its value | unit |
| missing value | `build -j` | `'-j' needs a value` | unit |
| bad number | `build -j x` | `'-j' cannot take 'x': invalid number` | unit |
| too large for `int` | `build -j 99999999999` | `'-j' cannot take '99999999999': out of range` | unit |
| bad choice | `build --c-visibility=q` | `'--c-visibility' cannot take 'q': not one of strict transitive` | unit |
| flag with a value | `build --quiet=1` | `'--quiet' takes no value` | unit |
| short name with `=` | `build -q=1` | `'-q=1' is not an option` | unit |
| negative number | `init --scale -2.5` | scale -2.5 | unit |
| negative number as an argument | `build -5`; `build -- -5` | `'-5' is not an option`; file `-5` | unit |
| words in one argument | `build "-j --jobs"` | `'-j --jobs' is not an option` | unit |
| no command; unknown; empty | none; `zap`; `""` | `'command' is missing`; `'zap' is not a command`; `'' is not a command` | unit |
| option of another command | `query -j 4`; `--release build` | `'-j' belongs to: build run`; `'--release' belongs to: build run query` | unit |
| shared option before the command | `-q build` | accepted | unit |
| required option | `init` | `'--scale' is missing` | unit |
| required argument | `query` | `'kind' is missing` | unit |
| one argument too many | `build a b` | `'b' is one argument too many` | unit |
| rest | the four rows of the `rest` table above | as there | unit |
| one or more | a parser with `positionals` and a flag: `a -v b`; none | two values and the flag; `'files' is missing` | unit |
| same option in two commands | `-o` declared for `build` and for `emit` | each sets its own target | unit |
| a type of the program's | `Count` with `-n 0`, without and with `.needs = "a number above 0"` | `'-n' cannot take '0': out of range`; `'-n' needs a number above 0, not '0'` | unit |
| `.needs` with a bad number, and with a failed choice | `-n many`; a choice option with `.needs = "a mode"`, given `q` | `'-n' needs a number above 0, not 'many'`; `… needs a mode, not 'q'` | unit |
| list that cannot grow | `List` on `mem::failing`, with `.needs` declared | `… cannot take …: out of memory`, no `try` line, `_NO_MEMORY` | unit |
| help | `--help`, `query --help`, `build -h` | whole text compared, commands listed only without a command | unit |
| items without help, empty `about` | `--help` | no line ends in a blank, no two blank lines in a row | unit |
| the program's own `-h` | a flag `-h` declared | sets the flag; help lists `--help` alone | unit |
| second `parse` | the same `Parser` twice | `command` and required checks start anew; lists keep growing | unit |
| `argc` 0, or no items | | `0, true` without commands | unit |
| streams and statuses | `--help`; a misuse; a good line | stdout and 0; stderr and 2; nothing printed by the parser | script |
| declaration mistakes | the four mistakes, one program each | the line on stderr, then a failed assertion; under `--cflag -DNDEBUG`, no line | script |
| wrong target type | an enum target; a `List` given to `positional` | cove's error `does not satisfy the bound 'Value'` | script |

---

## Verification

- Size: `grep -cvE '^\s*(//.*|/\*\*.*|\*|\* .*|\*/)?$' lib/std/cli/parser.cove` prints at most 470, and `wc -l` at most 1,450.
- `make test ONLY='std* project/test_std_cli api*'` while working; `make test` once at the end. `make test-checked` is not needed, since nothing under `src/` changes.
- `git diff --stat main -- src lib/std/cli.cove` prints nothing.
- `make docs` passes.
- By hand: run `repeat` from `docs/std/cli.md` with `--help` in a terminal, and read the layout.

---

## Documentation Impact

- **`docs/std/cli.md`:** a new section `## std::cli::parser`, as `docs/std/mem.md` has `## std::mem::arena`. It leads with a whole-file example, `// repeat.cove`, the `launch` program of `## Public API` with its imports and `main`. It then covers the kinds of items, values, `.needs` and choices, subcommands with a short example, `rest` and `--`, messages and help, and what is left out. The page's introduction says when to choose which: `Args` for one or two options or unusual rules, `Parser` for the rest. In "What the program keeps", say that the list is about `Args`, and point "No option table", "Help text" and the `--name=value` item to the new section.
- **`docs/std/README.md`:** line 25's entry names `std::cli::parser`.
- **`docs/rationale/the-standard-library.md`:** the "Not chosen" bullet on option tables (line 66) now says what was not chosen: a table with callbacks. Add why `Parser` stores through typed pointers instead, and that `Args` stays for programs that need no table.
- **`docs/tour/input-output-and-text.md`:** two sentences after `Args` in "Command-line arguments".
- **`docs/from-c/files-processes-and-networking.md`:** the `getopt_long` row (line 40) adds the `Item` form.
- **`docs/book/the-command-line.md`:** one sentence before the closing link: larger programs can declare their options with `std::cli::parser`.
- **`README.md`:** no change, since its list names top-level modules. `mkdocs.yml`: no change, since the page exists.
- **`ROADMAP.md`:** lines 5 and 111 name the parser and this plan.
- **`.agents/ssot/std-cli.md`:** the user's decisions of `## Architecture Decisions`, dated 2026-12-30, this plan's choices, and a note that "no option table" and "no `--name=value`" describe `Args`. Update the summary line and the index line in `.agents/ssot/README.md` (line 45).

---

## Potential Challenges

- **`const Item items[]` does not convert to `Slice<Item>`.** It is an error, but the message is about braces: `'items' needs braces of its own`. `Item`'s doc comment therefore says that the array must not be `const`.
- **Named arguments out of order are an error** (spec 7.16). Keep the parameter order the same in all the functions of `Item`.
- **Targets of size `uint64_t`.** It is the same type as `size_t` on 64-bit targets, so one impl serves both; a second would be a duplicate.
- **`printf` with a `Str`** needs `%.*s` and an `int` length, as elsewhere in std.

---

## Critical Files

- [lib/std/cli.cove](lib/std/cli.cove): `Args`, which the module reads through, and the doc-comment style to follow.
- [src/main.cpp:298](src/main.cpp#L298): `OPTIONS`, the precedent and the realistic test.
- [lib/std/mem/arena.cove](lib/std/mem/arena.cove): the layout of a submodule.
- [tests/std/source/cli_test.cove](tests/std/source/cli_test.cove): the form of the tests.
- [docs/conventions/doc-comments.md](docs/conventions/doc-comments.md) and [docs/conventions/libraries-and-documents.md](docs/conventions/libraries-and-documents.md).

---

## Non-Goals

- Clustered short flags: the user chose to wait.
- Nested subcommands, such as `git remote add`: no use in sight.
- Abbreviated long options, a result object, custom actions, argument files, parent parsers, exclusive groups. A program checks combinations of options after `parse`.
- A built-in `--version`, which the user chose to leave out. With a required argument declared, `prog --version` is a misuse, so such a program tests `argv[1]` before `parse`.
- Wrapping long help lines, and showing defaults: the program writes a default into its help text.
- Rewriting `cove`'s command line, or the book's programs, to use the parser.
- A benchmark: it runs once per process, over a few dozen items.

---

## Addendum: The compiler's command line

The prototype was tried on `cove`'s own command line. It declared ten commands, 14 of the 27 options of `OPTIONS` and all its arguments. An extract:

```cove
Item::command("build", "generate C and compile it into an executable"),
Item::command("run", "build and run; with a file, every argument after it goes to the program"),
Item::flag("--release", &o.release, "build the release profile", "deps emit check build run test query fmt"),
Item::repeated("--cflag", &o.cflags, "FLAG", "extra C compiler flag; repeatable",
               "deps emit check build run test query fmt"),
Item::option("--c-visibility", &o.visibility, "V", "what a C header makes visible",
             "emit check build run test query fmt", "strict transitive"),
Item::option("-j", &o.jobs, "N", "compile N C files at once", "build run test"),    // jobs is a Count, above 0
Item::flag("-Werror", &o.warnings_as_errors, "make cove's warnings errors", "emit check build run test query"),
Item::positional("kind", &o.kind, "what to ask", "query", "def show refs callers callees impls outline"),
Item::positional("subject", &o.subject, "a name or file:line[:col]", "query"),
Item::positional("file", &o.file, "a source file or a script", "deps emit check build run query fmt",
                 .required = false),
Item::rest("arguments", &o.program, "the program's own", "run"),
```

What the table does not cover, and how the program handles it:

| Today | With the parser |
|---|---|
| bare `cove` builds | the program tests `argc == 1` first |
| `cove help` | the program declares `help` and calls `parse` again with `--help` |
| an option for projects only, or for single files only | the program checks after `parse`, when it knows the mode |
| `--extract` replaces `--index`, and similar pairs | checks after `parse`, as `check_mode_options` does |
| `--indent N` or `tab` | a struct of the program with its own `Value` impl, and `.needs = "a number of spaces or 'tab'"` |
| `--cc` is gone, with a reason | a `Str` target, whose use the program reports after `parse` |
| the environment variables in the help | part of `about` |
| `cove build -- x` accepts and ignores `x` | `x` becomes the file |

---

## Notes

[^prototype]: The prototype compiled without warnings under `-Werror` in debug and release, passed `cove fmt --check`, and produced the outputs quoted in this plan, apart from those of `.needs` and `Error`, which came after it: its `read` returned a text.
    It was a project module, not yet under `lib/`, and had no doc comments.
    If it still exists, it is `/tmp/claude-1000/s/520766520326/scratchpad/plan/source/parser.cove`, with `main.cove` beside it holding the compiler's command line.
    The plan does not depend on it.

[^blanks]: The prototype pads every label and always writes the description, so an item without help ends in blanks.
    The size budget leaves room for the two tests this needs.

[^array]: The first proposal was a `Parser` with methods `p.option(…)` and `p.flag(…)` that add to a store inside it.
    That store needs either a fixed capacity, which fails when it is full, or a `List`, which needs an allocator, a kept failure and a `defer p.free()` in every program.
    The array needs none of them and reads the same line for line.
    What it gives up is adding an option under a condition at run time.

[^reason]: `read` returning a text was considered, with an empty one for success.
    It breaks std's one error convention (ROADMAP.md, principle 6), and an empty text for success is easy to misread.
    What is given up is a type with several reasons of its own: an item has one `.needs`, or std's text.

[^lists]: An `impl<T: Value> Value for List<T>` was considered, which would make any option with a list target repeatable.
    A positional would then also have to know that its target takes many, and generic code cannot call a bound's static function to ask (spec 8.7).

---

## Implementation Notes

- **`Parser` is written with field names** in the doc comments, the guide and the project script: `{ .name = "launch", .about = "…", .items = items }`. The plan's positional form compiles, but leaves `command` out, and clang's `-Wextra` warns about a missing initializer. The examples of `lib/` and the documents are built with `-Wextra -Werror`.
- **A misplaced option names the commands of every item of its name.** The plan's `find_option` returns one item, so with `-o` declared for `build` and for `emit`, the message would have named only one of them. `misplaced` lists both: `'-o' belongs to: build emit`.
- **The message is written only when there is one.** The prototype wrote the program's name into the `Builder` before it read the arguments, which allocates on a good command line too, against `parse`'s `Cost:`.
- **`--` is a fact of the whole walk** (audit, round 1). The plan's walk passed `ended` only to the step that read the `--`, so `a b -- make -j` for `<files>... [command]...` gave the files everything, `-- a b c` for `<kind> [file] [args]...` filled `file`, and `-- run` took the command as the rest. The rule that now holds at every step: after `--`, if the command has a rest, a positional takes an argument only while it is required and has none. `next_positional` alone answers it, and `--` itself only sets `ended`. Without a rest, `--` only ends the options. `has_commands` became `has_kind`, which also finds the rest.
- **`docs/releases.md`** got a line, which a rule added to `main` after the plan asks for.
- **Size:** 465 code lines, within the budget of 470, and 1,457 lines in all, 7 above the 1,450, for the doc comments of the fix above.
