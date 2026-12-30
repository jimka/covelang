# Command-line arguments

`std::cli`'s `Args`, a walk over `argv` that the program drives with its own `if` chain; an option is a whole argument starting with `-`, `--` included, which ends the options; `value()` takes the next argument verbatim; `rest()` the arguments left; no option table, messages or help text. `std::cli::parser`'s `Parser`, on top of it, reads the command line that a program declares as an array of `Item`s, stores the values through typed pointers, words the misuses and writes the help.

## Decisions

Tier 2 before the port (user decision, 2026-12-15): the tier 2 modules the compiler port needs, `std::cli` among them, are written before the port and designed against the C++ compiler's uses (ROADMAP.md, Deferred: a compiler written in Cove). For the port (user decisions, 2026-12-15): an optional value is a `(T, bool)` multiple return or a pointer that may be null, with no optional type, which `value()` follows.

`std::cli::parser` (user decisions, 2026-12-30): built before tier 3, after Python's `argparse`. `--name=value` is accepted. Clustered short flags (`-xvf`) wait. Subcommands are in the first version. The declarations are an array of `Item`s that the program owns. `Value.read` returns std's `Error`, and `parse` returns an exit status and whether to go on. There is no built-in `--version`.

`std::cli` has one function that appends the arguments `rest()` gives to a `List<Str>`, for `os::run`; `rest()` stays a view of `argv`, and `ToStr` stays deferred (user decision, 2026-12-30).

## Plan choices

From plan std-cli, not the user's and open to change. "No option table" and "no `--name=value`" describe `Args`, not `std::cli::parser`:

- A walk the program drives, `while (args.next(&arg))`, in iteration.md's shape for elements with no address; no option table and no callbacks, since Cove has no closures and the program's `if` chain already says which options take a value.
- An option is an argument that starts with `-`, is longer than that byte, and comes before any `--`; its text is the whole argument. No clustered short options, no attached values, no `--name=value`: cove's `-Werror` is one option, and its parse takes values only as separate arguments.
- `--` is given as an option, then ends the options, so a program can tell `cove build -- x` from `cove build x`.
- `value()` returns `(Str, bool)`, taking the next argument verbatim (`--cflag -O2`, `--cflag --`) and never ending the options; a missing value is its `false`, not an `Error`, and no code is added to `error::STD`.
- `rest()` returns a `Slice<char *>` into `argv` and ends the walk; empty with a null `data` when nothing is left.
- `Arg.index` is the index in `argv`; `Args::make(int argc, char **argv)` takes `main`'s parameters and starts at `argv[1]`; the zero `Args` walks nothing.
- The module writes no message and no help text; numbers come from `std::fmt`.
- No benchmark, SIMD or target file: one `strlen` per argument, run once per process.

From plan std-cli-parser, not the user's and open to change:

- `Args` is unchanged, and the parser reads through it, so one place decides what an option is and what `--` ends.
- Several names, commands or choices are one `Str` with spaces between the words, as the compiler's `OPTIONS` lists its commands; so a choice that holds a space cannot be declared.
- The trait `Value` is implemented for `Str`, `int`, `int64_t`, `size_t` and `double`; an enum cannot implement it, so a fixed set of words is a `Str` with `.choices`. An `Error` holds no text of a program's, so `.needs` words the message for any refused value.
- `repeated` and `positionals` are functions of their own, so the compiler checks that the target is a `List`.
- Subcommands share one array: `.commands` ties an item to some of them, and two may declare one name.
- A `rest` starts directly after the last positional before it; after `--`, each required positional without an argument takes one, and then it starts: what `cove run` does.
- Help goes to stdout with status 0, a misuse to stderr with 2, and out of memory to stderr with 1, since the command line is then not at fault. `parse` stops at the first problem and never ends the process.
- A mistake in the declarations fails an `assert` after a line that names the item.
- `read_arguments` writes the whole output into a `Builder`, and only `parse` picks the stream, so tests compare whole texts.
- Documents and examples write `Parser` with field names, `{ .name = …, .about = …, .items = items }`: without them, clang's `-Wextra` warns that `command` has no initializer.
- Left out: subcommands below subcommands, shortened long options, exclusive groups, defaults in the help and wrapped help lines.

From plan std-argument-lists-and-text-slices, not the user's and open to change: the function is the method `extend_args` in an `impl List<Str>` of `std::cli`, by the rule for methods in [Code conventions](code-conventions.md), and not a free function; it takes a `Slice<char *const>`, reserves once and leaves the list unchanged on failure; `std::cli` passes on `Error`; the guide's `repeat` runs its command.

## Known gaps

Of `std::cli::parser`:

- The check of the declarations looks only at an option's first name for its dash, so `"-q, --quiet"` passes, and `-q` is then no option (`gap:comma-between-names`).
- The check does not report a `rest` declared before a required positional, which then never gets its argument, nor an optional positional before a required one, which then gets its argument only when both are given (`gap:required-after-rest`).
- A missing option with two names is quoted with both, as declared (`gap:missing-option-with-two-names`).
- The help lines up its descriptions by bytes, so a name outside ASCII shifts its line (`gap:help-column-in-bytes`).
