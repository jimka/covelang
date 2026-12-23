# Command-line arguments

`std::cli`'s `Args`, a walk over `argv` that the program drives with its own `if` chain; an option is a whole argument starting with `-`, `--` included, which ends the options; `value()` takes the next argument verbatim; `rest()` the arguments left; no option table, messages or help text.

## Decisions

Tier 2 before the port (user decision, 2026-12-15): the tier 2 modules the compiler port needs, `std::cli` among them, are written before the port and designed against the C++ compiler's uses (ROADMAP.md, Deferred: a compiler written in Cove). For the port (user decisions, 2026-12-15): an optional value is a `(T, bool)` multiple return or a pointer that may be null, with no optional type, which `value()` follows.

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
