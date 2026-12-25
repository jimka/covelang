# Conditional code

libclang, the front end of the C compiler, decides which lines a file's `#if`s keep, before Cove reads the file. Cove reads, checks and prints only those lines. Rules: [spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor).

```cove
// pick.cove
#ifdef FAST
int pick() {
    return 1;
}
#else
int pick() {
    return 2;
}
#endif
```
```c
// generated C, abridged, without -DFAST
int pick__pick(void) {
    return 2;
}
```

**Why.** Cove used to read every line, also the branch the build skips. So the two `pick`s were defined twice, and code that only one build compiles was checked in every build. Which lines a build keeps depends on its compiler and flags (`#ifdef __clang__`, `-DFAST`) and on the macros of its headers. Only that compiler's preprocessor knows them exactly, so Cove asks libclang, which is that preprocessor. Every stage after it sees one file, the one the build compiles, and so does libclang's reading of the file's own lines.

An argument that a macro drops in this build, as `assert` drops its argument under `NDEBUG`, is not compiled either. So a release build does not check `assert(p == self._last)` for a field it no longer declares. Cove reads, once per macro, how the macro's expansion uses each argument, with the other macro probes (Checked macro calls, below).

**Cost.** One question to libclang, after the module's C file, for every module whose own preprocessor lines hold a conditional or an `#error`. The answer is kept in the answers cache until the module's preprocessor lines, its C file, the compiler or the flags change. A module that tests for a file with `__has_include` or `__has_embed`, or reads `__LINE__` there, is asked in every run, since the file may come or go. A program with no conditional or `#error` of its own never asks. When libclang finds an error in those lines, the build stops at it.

**Not chosen.**

- A run of the C compiler with `-E`: a process for every check, where libclang, the compiler's own front end, gives the same answer.
- Evaluating `#if` in Cove: it repeats the preprocessor and still needs every header's macros.
- Keeping the conditionals in the generated C: an exported `inline` body could then be checked one way, and compiled another way in a module that reads the condition otherwise.
