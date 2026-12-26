# Target files

Go-style `<path>.<arch>.cove` by the first part of the triple libclang gives for the build's flags; 64-bit platforms only; no C code in std.

## Decisions

Target files (spec 2.7, user decisions, 2026-11-26): Go-style files per architecture, `group.x86_64.cove` used instead of `group.cove` when the build targets x86-64; Cove and std target 64-bit platforms only for now; no C code in std, so per-architecture code is Cove with `import c` of intrinsic headers. The plan's choices, which the user approved as written (2026-11-26): architecture names only, the target triple's first part (`x86_64`, `aarch64`), with no operating-system names or aliases; the target from the C flags' `--target=`/`-target`, else the architecture cove was compiled for, with no process asked (replaced, below); the target file only from the directory that holds the module's file, the first directory holding either winning; a module may have target files only; entry files (`main.cove`, test files, a file named on the command line) have none; the files' declarations are not compared.

## Plan choices

From the clang-only plan (2026-12-04), not the user's and open to change, replacing the driver-process-facts plan's `-dumpmachine` question and its cache: the target is the triple libclang gives for an empty file parsed with the build's own flags (`c_target`, through `clang_getTranslationUnitTargetInfo`), asked before the import pre-pass, on every run, as it costs a few milliseconds; libclang gets no `--target` of Cove's, as the flags hold the user's; `arm64`, Apple's spelling, is read as `aarch64`; where libclang gives no triple, as for `--target=nonsense`, an import of a module whose search directory holds a target file of it is an error naming the reason, any other import takes the module's file; a package's compile flags, known only after the pre-pass, make `make_cc_command` ask again with the whole command, and a different triple is an error that says to give the target in `cflags`.

## Known gaps

- Nothing checks that a module's target files declare what its other files do (`gap:target-file-lacks-a-function`).
- `make test` compiles and runs the host's target files natively; on an x86-64 host with the cross packages installed, `make test-checked` and `make test ONLY='std*'` also build AArch64's for that target and run them under QEMU, so x86-64's are checked on an AArch64 host only when built for it.
