# 128-bit integers

Built-in keywords `int128_t` and `uint128_t`, C's `__int128` accepted.

## Decisions

128-bit integers (spec 7.10, user decisions, 2026-11-26): Cove and std target 64-bit platforms only for now; `int128_t` and `uint128_t` are built-in names that need no import (not `i128` and `u128`, which would decide the deferred names of NOTES.md's "Fixed-width type names and a warning on C's integer types", and not `unsigned _BitInt(128)`, which gcc 13 lacks); the frontend also accepts C's `__int128`; std writes its 64×64→128-bit multiply in Cove with these types, with no C helper header and no portable four-multiply form.

## Plan choices

Plan choices, not the user's and open to change: the names are keywords, so a declaration of either, a C typedef included, is an error; both types print as `int128_t` and `uint128_t`, declared with `__extension__` under `#ifdef __SIZEOF_INT128__` in `cove_types.h`'s prelude; no 128-bit literals, no `Show` impl.

## Known gaps

- A C header or C code that declares `int128_t` or `uint128_t` as a type other than the 128-bit integer conflicts with the typedef in `cove_types.h`, which the C compiler reports (`gap:header-with-its-own-int128`); GCC's predefined `__int128_t` and `__uint128_t` are errors in Cove source that name `int128_t` and `uint128_t` (supported-c.md), while a header's uses of them are typed (`gap:predefined-int128-name`).
