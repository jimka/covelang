# Target files

Go-style `<path>.<arch>.cove` by the target triple's first part; 64-bit platforms only; no C code in std.

## Decisions

Target files (spec 2.7, user decisions, 2026-11-26): Go-style files per architecture, `group.x86_64.cove` used instead of `group.cove` when the build targets x86-64; Cove and std target 64-bit platforms only for now; no C code in std, so per-architecture code is Cove with `import c` of intrinsic headers. The plan's choices, which the user approved as written (2026-11-26): architecture names only, the target triple's first part (`x86_64`, `aarch64`), with no operating-system names or aliases; the target from the C flags' `--target=`/`-target`, else the architecture cove was compiled for, with no process asked; the target file only from the directory that holds the module's file, the first directory holding either winning; a module may have target files only; entry files (`main.cove`, test files, a file named on the command line) have none; the files' declarations are not compared.

## Known gaps

- Target files (spec 2.7): a cross compiler other than clang, given by `--cc` or `CC` with no `--target` flag, gets the target files of cove's own architecture, and libclang reads the headers for that architecture too; a target given inside the compiler command, `--cc "clang --target=…"` or `CC` set so, is seen by neither `target_arch` nor libclang, so both use cove's own architecture while the C compiler targets another; a package's compile flags do not set the target; `--target=arm64-…` looks for `arm64` files, not `aarch64` ones; nothing checks that a module's target files declare what its other files do, and `make test` compiles only the host's target files, so one for another architecture is checked only when built for it.
