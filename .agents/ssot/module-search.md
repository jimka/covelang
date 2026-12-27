# Module search

Source root, then `COVE_PATH`, then the system directory; `std` only from the system directory; `link` libraries and `pkg` packages once each, importers first.

## Decisions

Module search: source root, then `COVE_PATH`, then the system directory; `std` is reserved for the system directory; `link` libraries are linked once each, importers first. `pkg` packages take a `link` library's place in that order; their flags come from `[pkg.<name>]` in cove.project, else from pkg-config, run once with `--cflags` and once with `--libs` per package per run.

## Known gaps

- The default system directory is found through `/proc/self/exe`, so other systems need `COVE_HOME`.
- Link order follows the module graph, so a static library that needs another one must be named after it by the same import or by a module it imports (`gap:static-library-order`).
