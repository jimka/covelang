# pkg-config packages

`import c "h" pkg "p >= 1.2";`; flags from `[pkg.<name>]`, else from pkg-config, given every requirement of the package.

## Decisions

pkg-config packages (spec 2.4, [pkg-config.md](../../plans/implemented/pkg-config.md)): `import c "png.h" pkg "libpng";` is its own clause after `link`, and a package takes the place a `link` library would have in the link order. Its flags come from a `[pkg.<name>]` table in `cove.project` (keys `cflags` and `ldflags`), which replaces pkg-config for that package, else from pkg-config, run once with `--cflags` and once with `--libs` per package per run; `$PKG_CONFIG` picks the tool.

User decision (2026-12-05): an `import c … pkg` string may state a minimum version, for every package check from import lines.

## Plan choices

From the driver-process-facts plan (2026-12-02), not the user's and open to change: pkg-config runs through `run_captured`, its stderr shown whatever its status and its stdout split into flags as a POSIX shell splits words (`split_command`), so an escaped space stays in its flag; `$PKG_CONFIG` is split the same way.

From the pkg-versions plan (2026-12-05), not the user's and open to change: a package string is pkg-config's requirement syntax with single spaces, a name, or a name, a comparison (`>=`, `<=`, `=`, `!=`, `<`, `>`) and a version, any other form an error at the string; the name, the text before the first space, keys the `[pkg.<name>]` table and the once-per-package rule; every distinct requirement of a package goes, as written, to the same two pkg-config runs, and Cove compares no versions; the package error keeps its form without a version and otherwise names each requirement with a version (`for 'p >= 2'`, `in a version that meets it`, or `meets them all`); a table checks no version; `make test` and `test_vscode.sh` rely on cove's package error instead of probing pkg-config themselves ([simdutf](std-simdutf.md)).

From the vector-operand-errors plan (`plans/implemented/vector-operand-errors.md`, 2026-12-29; the user asked for the note, wording and design are the plan's), open to change: when the linker finds no definition for a C name that the program uses and whose `import c` line has no `link` or `pkg` clause, a note at that line, one per header, says to name the library. It does not guess which library: Cove reads no libraries. A line that has a clause gets no note, as the missing name may be another library's. The note goes by GNU ld's words in English, ``undefined reference to `a'``; another linker (`-fuse-ld=lld`) or language gets the linker's error alone.
