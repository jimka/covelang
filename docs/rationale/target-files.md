# Target files

A module can have a version per architecture: `group.x86_64.cove` replaces `group.cove` when the build targets x86-64. Rules: [spec 2.7](../spec/2-modules.md#27-target-files).

```cove
// group.x86_64.cove, used instead of group.cove when the target is x86-64
import c "emmintrin.h";
import std::types;

int match(const uint8_t *ctrl, uint8_t h2) {
    __m128i group = _mm_loadu_si128((const __m128i *)ctrl);

    return _mm_movemask_epi8(_mm_cmpeq_epi8(group, _mm_set1_epi8((char)h2)));
}
```
```c
// generated C, abridged: group.c, from group.x86_64.cove on x86-64
int group__match(const uint8_t *ctrl, uint8_t h2) {
    __m128i group = _mm_loadu_si128((const __m128i *)ctrl);
    return _mm_movemask_epi8(_mm_cmpeq_epi8(group, _mm_set1_epi8((char)h2)));
}
```

**Why.** Code that uses one architecture's instructions, such as SSE2 intrinsics, must not reach the compiler on another. C hides it with `#if defined(__x86_64__)`. Cove reads only the lines that `#if` keeps, but a file's imports come before its preprocessor lines, so an `import c` line cannot be conditional. A file per architecture keeps each version plain Cove with its own imports. The choice happens where Cove already chooses files: when it looks a module up. Go chooses files the same way (`match_amd64.go`). The target is the one that the C flags give with `--target`. The C compiler and the header reader see it too, so all three agree.

**Cost.** None at run time: the other files are not read. In the build, one more file test per module and search directory, and no process.

**Not chosen.**

- `#if` around declarations: it cannot hide an `import c` line, and a file would hold several versions of a function.
- Conditional imports: the code that uses the header would still need hiding.
- Asking the C compiler for its target (`cc -dumpmachine`): a process on every build, and the header reader would still follow only the flags.
- Names for operating systems: std supports POSIX systems only for now.
