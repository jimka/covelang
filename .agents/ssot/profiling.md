# Profiling

Perf, then `tools/perf2cpuprofile.py` for VS Code's viewer, with names and definition lines from the names file.

## Decisions

Profiling (user decisions, 2026-11-26): perf with `--call-graph dwarf` on ordinary builds, then `tools/perf2cpuprofile.py` from `perf script` text to a `.cpuprofile` for VS Code's built-in viewer (`docs/profiling.md`); kept apart from the VS Code extension.

Profiling (user decision, 2026-12-01, replacing 2026-11-26's "no compiler work"): the converter may read `<executable>.cove-names`, and the names file gains each function's definition line.

## Plan choices

Plan choices, not the user's: the converter reads only `perf script -F time,ip,sym,dso,srcline --full-source-path` and asks no symbolizer; each frame's Cove name and definition line from the names file beside its `dso`, a name it does not list and every name of a dso without one (not an absolute path, or no file) keeping its C name; compiler clone suffixes dropped everywhere before the lookup, as no C identifier holds a `.`; a listed function's node at its definition line, an unlisted one's with no line, and each other line the innermost frame ended on a `name:line` node below it; notes on standard error when no frame names a dso and for each dso with `.cove` frames but no names file (cove-names-in-tools plan, 2026-12-02); every sample weighted by the mean interval; installed as `cove-perf2cpuprofile`; tested on a recorded text when `python3` is present.

## Known gaps

- The converter reads the names file beside a frame's executable as it is when it converts, and the file holds no build id, so a recording converted after the executable was built again takes the new build's Cove names and definition lines, and a function the new build no longer lists keeps its C name, with nothing to say so (cove-names-in-tools; left by the 2026-12-03 stopping rule: a build id in the names file, compared with the executable's, would tell).
