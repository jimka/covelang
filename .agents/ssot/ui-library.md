# UI library

Platform-agnostic parts in `std` (segmentation, event types, `std::ui`'s core, a cell renderer over `std::term`), platform parts in `ext::` (`ext::sdl`); immediate mode over a cache keyed by hash; one `float` unit; terminal first; nothing built yet.

## Decisions

Layers and mode (user decisions, 2026-12-18, discussion before [research/ui-library.md](../../research/ui-library.md)): platform-agnostic parts go in `std`, platform-specific parts in `ext::`; both retained and immediate mode are useful, but immediate mode has the greater short-term pay-off, so it comes first. A retained layer may come later on the same base.

The report's questions (user decisions, 2026-12-18, answering section 11 of [research/ui-library.md](../../research/ui-library.md) with "go with recommendations"):

1. The first slice is a terminal UI: segmentation, `std::term`, `std::ui`'s core and the cell renderer, before the graphical path.
2. `std::ui` lives in `std`, superseding ROADMAP.md's "probably outside std" for terminal widgets.
3. Layout and drawing use one `float` unit, logical pixels in a window and cells in a terminal, which the cell renderer rounds; no layout generic over its unit.
4. Grapheme, word and line segmentation (UAX #29, #14) are built in Cove with generated tables, not bound from libgrapheme.
5. Every box carries its key, a role and a label from the first version, so an `ext::accesskit` binding is additive.
6. The umbrella-header visibility rule (ROADMAP.md, Compiler work for the bindings, gap 1) and `fn R(P)` are planned before `ext::sdl`; checked tagged unions get a separate research report.
7. `ext::imgui` stays a candidate for developer tools beside a Cove `std::ui`.

## Known gaps

- The umbrella-header rule decided on 2026-11-21 is not in spec 2.4: every name of `SDL3/SDL.h` warns "not visible" in a module of the source root (`gap:umbrella-header`) (probed 2026-12-18, research/ui-library.md section 4.4).
- Clay's `CLAY({ .id = 1 }) { … }` cannot be written as in C, since a brace list is no argument of a macro's call as a statement (`gap:scope-macro-with-a-brace-list`; [macro-calls.md](macro-calls.md)); with a compound literal, `CLAY((Clay_ElementDeclaration){ .id = 1 }) { … }`, a macro of that shape works, as a loop macro takes a body since plan `loop-macro-bodies` (tried 2026-12-26 with a header of the same shape, not with Clay's own).
