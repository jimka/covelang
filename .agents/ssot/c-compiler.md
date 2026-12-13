# C compiler

clang only, of LLVM 20: the C compiler is the `clang` of the LLVM installation libclang comes from, its path fixed when cove is built; libclang answers every C question, and clang only compiles and links.

## Decisions

The user's decisions of 2026-12-04 (`plans/implemented/clang-only.md`):

- Clang only: gcc is dropped as a compiler of the generated C, and with it the promise that gcc 13 or clang 18 builds it.
- LLVM 20 replaces LLVM 18 (`llvm-config-20`, `clang-20`, `libclang-20-dev`).
- The C compiler is always the `clang` of libclang's own LLVM installation, its path fixed when cove is built (`COVE_CLANG`, from `llvm-config --bindir`); there is no `cc` key, no `--cc` and no `$CC`, and a `cc` key or `--cc` is an error that names the change.
- In-process compiling is a later plan.
- cove itself is built by the `clang++` and checked by the `clang-tidy` of the same LLVM installation (user decision, 2026-12-13), from `llvm-config --bindir`, not the `clang++` and `clang-tidy` on `PATH`, which on Ubuntu 24.04 are clang 18's: one clang version builds cove and compiles its programs. clang 18 lowered a checked multiply of two `__int128` values on AArch64 to compiler-rt's `__muloti4`, which libgcc lacks, and clang-tidy 20's analyzer crashes on `__builtin_*_overflow` of `__int128`, so `check_constant.cpp` checks its 128-bit arithmetic without those builtins.
- clang-tidy runs in `make lint`, not in the build rule (user decision, 2026-12-13): with no `.clang-tidy`, its checks are the Clang Static Analyzer's, which took 512 of the 611 s of CPU time of a clean release build (AMD Ryzen 9 7900, WSL2, `-j12`): 84 s wall with it, 14 s without; 13 s and 3 s after editing one `.cpp` file, 83 s and 14 s after editing `src/sema/types.h`, which 38 of the 48 sources include. The gate stays: `make lint` fails on any finding, and the Dockerfile's build stage, and so CI, runs it.
- Without `-j`, the Makefile runs `nproc / 2 + 1` jobs (user decision, 2026-12-13), one per core, plus one, where each core has two threads; a `-j` on the command line wins. On the machine above, 25 jobs left a clean debug_checked build at 12.9 s, as 13 did, and saved 10% of `make lint` (60 s against 67 s) at twice the extra memory in use (5.1 GB against 2.5 GB).
- A header enum whose values exceed every integer type has a type Cove cannot tell, with the reason, as a Cove enum's has, from libclang's `-Wenum-too-large` warning read while the headers are read (user decision, 2026-12-04, in place of a known gap).
- A constant of an enum whose type Cove cannot tell, a Cove enum's or a header's, and a macro alias of one, is one an `[[exact]]` parameter of an arithmetic type cannot tell either, with the enum's reason; a header's constant keeps the value clang truncates it to everywhere else, the value the program has (user decision, 2026-12-04).
- Every link binds at start-up (user decision, 2026-12-06): `-Wl,-z,now` in the link command of every profile, every target and a single file, before the user's link flags, so `-Wl,-z,lazy` in `ldflags`, or a single file's `--cflag`, restores lazy binding; no profile key. It gives full RELRO, a GOT the loader makes read-only, so overwriting an entry cannot redirect a call; start-up was unchanged in plan `release-no-plt`'s measurements (2026-12-06, clang 20.1.2, glibc 2.39, AMD Ryzen 9 7900, WSL2); a missing function stops the program at load rather than at its first call; Ubuntu's programs and rustc's are linked the same way. A static non-PIE executable has nothing to bind.
- `-fno-plt` measured and not adopted (user decision, 2026-12-06: measure it, and make it the default only if it pays): in the same measurements, no benchmark of `tests/std` got faster beyond its run-to-run spread (every run with it faster than every run without), a loop of nothing but 8-byte `memcpy` calls saved about 0.2 ns a call, and clang 20 ignores it for RISC-V 64 with a warning. A project may add it to `cflags`.

## Plan choices

Not the user's; open to change (`plans/implemented/clang-only.md`).

- `make lint` keeps a stamp per source, `<object>.tidy`, that depends on the source and its object, so it builds the objects first, checks in parallel under `-j`, and checks a source again only when its object is rebuilt, which the object's dependency file decides; the Dockerfile runs it after the release build. `make test` does not run it.
- No start-up check that clang exists: a missing clang fails where it is run, with its path and the reason, and `cove check`, which needs no clang, does not look for it.
- `CcCommand` stays, with `cc = {COVE_CLANG}`, as the flags struct of the compile, the link, mocks and the test runner.
- libclang answers every question but compiling and linking: the target, the `#if` lines, unknown names and enum types, since with the compiler fixed to libclang's own clang it is the compiler's front end, with the same predefined macros, resource headers, target and flags.
- The link takes no `-g` flags, as clang writes debug information at compile, also with `-flto`.
- The `-Wenum-too-large` warning comes from the header parse itself, which takes `-Wsystem-headers` and that warning in place of `-w`, matches it to its enum by location, and acts on no other warning, nor on an error a warning makes in a system header, which the build hides; the header reader leaves out the flags that make warnings errors or hide them (`-Werror…`, `-pedantic-errors`, `-w`), as the header parse is not the generated C, which the build compiles with them.
- That `[[exact]]` rule takes any constant whose type Cove cannot tell, and any macro whose expansion references a constant of such an enum (`CName::references`), not only an alias: `#define LOW_PLUS (C_LOW + 1)` cannot tell, as Cove's `C_LOW + 1` cannot, and so does `#define LOW_INT ((int)C_LOW)`, where Cove's `(int)C_LOW` is judged by its value.
