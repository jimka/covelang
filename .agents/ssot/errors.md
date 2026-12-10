# Errors

`struct Error { int32_t code; uint32_t domain; }`, code 0 success, tested by `failed()`; std owns domains 0 to 255; every std module returns its values, then an `Error`, and passes on `Error`.

## Decisions

Errors (user decisions, 2026-11-22): `std::error` (`lib/std/error.cove`) holds `struct Error { int32_t code; uint32_t domain; }`, 8 bytes so a result and its error return in two registers; code 0 is success, tested by `e.failed()`, with no truthiness; std reserves domains 0 to 255 (`ERRNO` = 1, `STD` = 2) and a library picks a random other value, collisions accepted, nothing at startup; `error::message(e)` covers std's domains (`strerror`, a table) and gives `error <code> in domain <n>` otherwise, and a library writes its own `message`; every std module returns its values, then an `Error`, and one whose functions return an `Error` passes it on with `import std::error { Error };` and `export { Error };` (since 2026-12-03; before, `export import std::error { Error };`), so `m::Error` and `e.failed()` need no other import; `from_errno()` makes one from `errno` on the failure path, `UNKNOWN` in `STD` when `errno` is 0, so a failure never reads as success; `message` keeps a 39-byte thread-local buffer for other domains' text; allocation failure is `OUT_OF_MEMORY` in `STD`.

## Plan choices

`INVALID_ENCODING` (4) and `INVALID_BASE64` (5) in `STD`, from the simdutf plan, a plan choice (2026-12-04): UTF-16 or UTF-32 input that is not well formed, and base64 that does not decode, shared with a future portable base64 in `std::encoding`, so that an accelerator and its portable partner report the same errors and `message` gives their text without importing a binding. `INVALID_NUMBER` (6) and `OUT_OF_RANGE` (7) in `STD`, from the number-parsing plan, a plan choice (2026-12-04): a text that is not a number, and a number the type cannot hold, named generally so that later parsers can use them. `INVALID_RADIX` (8) in `STD`, from the parsing follow-ups plan (2026-12-05): a number base (radix) outside what a parser reads. That a misused base has a code of its own, and its name `INVALID_RADIX`, which keeps it apart from `INVALID_BASE64`, are the user's decisions (2026-12-05); its text `"invalid radix"` is a plan choice.

From plan `std-string-builder` (2026-12-06), not the user's: a sink that keeps its first failure, a `string::Builder` or a writer, lets its writes return nothing or a discardable `Error`, and its owner reads the failure once from the sink ([Writers](writers.md)).
