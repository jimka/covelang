# C compiler

clang only, of LLVM 20: the C compiler is the `clang` of the LLVM installation libclang comes from, its path fixed when cove is built; libclang answers every C question, and clang only compiles and links.

## Decisions

The user's decisions of 2026-12-04 (`plans/implemented/clang-only.md`):

- Clang only: gcc is dropped as a compiler of the generated C, and with it the promise that gcc 13 or clang 18 builds it.
- LLVM 20 replaces LLVM 18 (`llvm-config-20`, `clang-20`, `libclang-20-dev`).
- The C compiler is always the `clang` of libclang's own LLVM installation, its path fixed when cove is built (`COVE_CLANG`, from `llvm-config --bindir`); there is no `cc` key, no `--cc` and no `$CC`, and a `cc` key or `--cc` is an error that names the change.
- In-process compiling is a later plan.
- A header enum whose values exceed every integer type has a type Cove cannot tell, with the reason, as a Cove enum's has, from libclang's `-Wenum-too-large` warning read while the headers are read (user decision, 2026-12-04, in place of a known gap).
- A constant of an enum whose type Cove cannot tell, a Cove enum's or a header's, and a macro alias of one, is one an `[[exact]]` parameter of an arithmetic type cannot tell either, with the enum's reason; a header's constant keeps the value clang truncates it to everywhere else, the value the program has (user decision, 2026-12-04).

## Plan choices

Not the user's; open to change (`plans/implemented/clang-only.md`).

- No start-up check that clang exists: a missing clang fails where it is run, with its path and the reason, and `cove check`, which needs no clang, does not look for it.
- `CcCommand` stays, with `cc = {COVE_CLANG}`, as the flags struct of the compile, the link, mocks and the test runner.
- libclang answers every question but compiling and linking: the target, the `#if` lines, unknown names and enum types, since with the compiler fixed to libclang's own clang it is the compiler's front end, with the same predefined macros, resource headers, target and flags.
- The link takes no `-g` flags, as clang writes debug information at compile, also with `-flto`.
- The `-Wenum-too-large` warning comes from the header parse itself, which takes `-Wsystem-headers` and that warning in place of `-w`, matches it to its enum by location, and acts on no other warning, nor on an error a warning makes in a system header, which the build hides; the header reader leaves out the flags that make warnings errors or hide them (`-Werror…`, `-pedantic-errors`, `-w`), as the header parse is not the generated C, which the build compiles with them.
- That `[[exact]]` rule takes any constant whose type Cove cannot tell, and any macro whose expansion references a constant of such an enum (`CName::references`), not only an alias: `#define LOW_PLUS (C_LOW + 1)` cannot tell, as Cove's `C_LOW + 1` cannot, and so does `#define LOW_INT ((int)C_LOW)`, where Cove's `(int)C_LOW` is judged by its value.
