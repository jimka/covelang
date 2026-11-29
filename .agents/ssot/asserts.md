# Asserts

A profile key `asserts`, off in release (`NDEBUG`), removing the user's `assert`s too.

## Decisions

Asserts (user decisions, 2026-11-22): each profile's key `asserts`, true by default in debug and false in release, where it defines `NDEBUG` (`docs/build.md`); a key of its own, so that a profile's `cflags` do not bring the asserts back; it removes the user's own `assert`s too, side effects included.

## Plan choices

Plan choices, not the user's: the flag's place, before every package and user cflag, and a single file, which has no profiles, keeping its asserts.
