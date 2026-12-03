# Generated C

The C files Cove writes and removes, and the debugger's names file; known gaps.

## Plan choices

Beside the generated C, every build of an executable writes `<executable>.cove-names`, the Cove names and definition lines the debugger scripts and the profile converter show, whatever debug information says (editor-accuracy-debugger plan, 2026-12-01; cove-names-in-tools plan, 2026-12-02; debug-information.md).

From the driver-process-facts plan (2026-12-02): `cove test` decides the `#if` lines of the files it does not load in `<c dir>/unloaded/`, with a `cove-c-kept.cache` of their own; each run `--watch` starts writes `build/watch-files`, the files it read or looked for; the C compiler's target triple is kept in `<cache home>/cove/target/<command_key>`, in the probes' cache format.

## Known gaps

- On a case-insensitive file system, renaming a module only by case (`old` to `Old`) makes `remove_stale_files` remove the new C file by the old name, so that build fails and the next one succeeds.
- An exported `constexpr` object is declared `extern const` in its module's header, which does not compile, and clang 18 rejects C23 `constexpr` altogether, so std uses an `enum` for constants (found by `plans/std-bench.md`).
