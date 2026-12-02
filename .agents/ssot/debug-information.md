# Debug information

On by default, DWARF 4, no columns, compressed with zlib; off by `--no-debug-info` or `debug_info = false`.

## Decisions

Debug information (user decisions, 2026-11-22 and 2026-11-26): on by default, since the program never loads it (loaded bytes measured identical with and without `-g`); `-g -gdwarf-4 -gno-column-info` before the user's flags in both commands, DWARF 4 because binutils 2.42 misreads DWARF 5's file table (sourceware PR 30783) and no columns because they are the generated C's; the debug sections compressed with zlib at link (`-Wl,--compress-debug-sections=zlib`); off by `--no-debug-info` or a profile's `debug_info = false`, the command line winning (`docs/build.md`).

## Plan choices

Plan choices, not the user's: nothing added when off (no `-g0`), the debug profile's `-g` dropped from its default `cflags`, a single file and `cove test` following the same rule, libclang never given a `-g…` flag. Each build of an executable writes `<executable>.cove-names` beside it for the debugger scripts and the profile converter, with or without debug information, since both name functions from the symbol table (editor-accuracy-debugger plan, 2026-12-01; cove-names-in-tools plan, 2026-12-02; editor-support.md).

## Known gaps

- Debug information: `-g0` among the user's C flags reaches the compile command only, so a gcc link with `lto` still writes debug information (`debug_info = false` or `--no-debug-info` removes it from both commands); a C compiler other than gcc and clang gets the same flags, and one that rejects them needs `debug_info = false`.
