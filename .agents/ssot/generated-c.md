# Generated C

The C files Cove writes and removes; known gaps only.

## Known gaps

- On a case-insensitive file system, renaming a module only by case (`old` to `Old`) makes `remove_stale_files` remove the new C file by the old name, so that build fails and the next one succeeds.
- An exported `constexpr` object is declared `extern const` in its module's header, which does not compile, and clang 18 rejects C23 `constexpr` altogether, so std uses an `enum` for constants (found by `plans/std-bench.md`).
