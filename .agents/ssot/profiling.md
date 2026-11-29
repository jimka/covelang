# Profiling

No compiler work; perf, then `tools/perf2cpuprofile.py` for VS Code's viewer.

## Decisions

Profiling (user decisions, 2026-11-26): no compiler work; perf with `--call-graph dwarf` on ordinary builds, then `tools/perf2cpuprofile.py` from `perf script` text to a `.cpuprofile` for VS Code's built-in viewer (`docs/profiling.md`); kept apart from the VS Code extension.

## Plan choices

Plan choices, not the user's: the converter reads only `perf script -F time,ip,sym,srcline --full-source-path` and asks no symbolizer; Cove names (`__` to `::`, copy suffixes dropped) only for frames of `.cove` files, compiler clone suffixes dropped everywhere; a function's node at its first sampled line and each other sampled line a `name:line` node below the innermost function; every sample weighted by the mean interval; installed as `cove-perf2cpuprofile`; tested on a recorded text when `python3` is present.
