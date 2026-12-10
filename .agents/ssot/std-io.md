# std::io

A readable API of its own over `stdio.h`, passing on six of its names and `Error`; values then an `Error`; end of file is not an error except for `read_exact`; writes are discardable.

## Decisions

`std::io` (`lib/std/io.cove`) is a readable API of its own over `stdio.h` and passes on the listed names (user decisions, 2026-11-19 and 2026-11-22): `import std::libc::io { FILE, stdin, stdout, stderr, EOF, size_t };` and `import std::error { Error };` with `export { FILE, stdin, stdout, stderr, EOF, size_t, Error };` (since 2026-12-03; before, two `export import` lists) pass on those six `stdio.h` names and no other (spec 2.2), and give importers `io::Error`; it has no `import c` line, and it exports `typedef FILE File;`, `enum Mode` for `open_file` (twelve `fopen` modes, mapped by a `static const` table that folds to the string when inlined), `enum Origin` (`SEEK_*` values), `open_file`, `temp_file`, `remove`, `rename`, and the standard-output shortcuts `printf`, `write`, `write_line`, plus fifteen methods in `impl File`. Errors follow `std::error` (2026-11-22, replacing C's `NULL` or `EOF` and `errno`): each function that can fail returns its values, then an `Error`, `(Error){}` on success and `error::from_errno()`, read only after the C call failed, beside C's own failure value; end of file is not an error for `getc`, `read_line` and `read_bytes` (C's `EOF`, null line or short count with a success `Error`, `ferror` called only on that path), and `read_exact` reports it as `error::END_OF_FILE`; every wrapper is its one C call and a test of the result, `inline` except the two `printf`s, which name their variable arguments (spec 7.6); writes are `[[discardable]]` and return only an `Error`.

## Plan choices

Plan choices, not the user's and open to change: `write_bytes` returning only an `Error`, and no `eof()` or `error()`. From plan `std-string-builder` (2026-12-06), not the user's: `FileWriter` puts a stream behind `string::Writer`, keeping the first failure of its writes; `std::io` imports `std::string` and passes on `Writer`, the type `writer()` returns ([Writers](writers.md)).
