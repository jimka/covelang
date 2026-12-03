# SIMD in std

Chosen at compile time only, no run-time detection; SSE2 and Neon in target files, portable code in 16-byte vectors, AVX2 under `#ifdef`; small leaf modules with a `portable` submodule; tests compare each implementation with the portable one.

## Decisions

SIMD in std (user decisions, 2026-11-26, `research/simd-selection.md`): std builds tier 1 portably first, then a SIMD pass over it before moving on (`ROADMAP.md`, Recommended order, item 3). Code per instruction-set level is chosen at compile time only, with no run-time CPU detection in tier 1: SSE2 and Neon in target files, portable code in 16-byte vector types, wider x86 paths behind `#ifdef __AVX2__` inside the x86-64 file's function bodies, enabled by the user's `-march` flags. SIMD lives in small leaf modules, each with a `portable` submodule that its architecture-neutral file re-exports and per-architecture files of the same names and signatures (they may export per-architecture constants such as a group width), hot functions `inline` without target attributes; a test compares every implementation with the portable one. Measuring is `std::bench` plus `cove test --bench`, running `[[bench]]` functions of the test files in the release profile.

## Known gaps

- Found by `research/simd-selection.md`: clang rejects `target_clones` on inline and generic copies, which carry `[[maybe_unused]]`; function names inside attribute strings (`ifunc`, `alias`) are not mangled, so a resolver needs `[[export]]`, which a test build refuses in a test file; GNU `asm` statements do not parse (a function or macro of a C header the module imports is the detour, as a `.cove` file defines no macros); an `[[inline]]` call of a `[[gnu::target]]` function from a function without that target is reported by the C compiler, not by Cove.
