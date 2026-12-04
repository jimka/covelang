# Errors

`struct Error { int32_t code; uint32_t domain; }`, code 0 success, tested by `failed()`; std owns domains 0 to 255; every std module returns its values, then an `Error`, and passes on `Error`.

## Decisions

Errors (user decisions, 2026-11-22): `std::error` (`lib/std/error.cove`) holds `struct Error { int32_t code; uint32_t domain; }`, 8 bytes so a result and its error return in two registers; code 0 is success, tested by `e.failed()`, with no truthiness; std reserves domains 0 to 255 (`ERRNO` = 1, `STD` = 2) and a library picks a random other value, collisions accepted, nothing at startup; `error::message(e)` covers std's domains (`strerror`, a table) and gives `error <code> in domain <n>` otherwise, and a library writes its own `message`; every std module returns its values, then an `Error`, and one whose functions return an `Error` passes it on with `import std::error { Error };` and `export { Error };` (since 2026-12-03; before, `export import std::error { Error };`), so `m::Error` and `e.failed()` need no other import; `from_errno()` makes one from `errno` on the failure path, `UNKNOWN` in `STD` when `errno` is 0, so a failure never reads as success; `message` keeps a 39-byte thread-local buffer for other domains' text; allocation failure is `OUT_OF_MEMORY` in `STD`.
