---
depends-on: [release-lto, generic-results, const-self, std-error, std-io-errors, std-mem, std-vec, std-pool, string-update, generic-inline, mkdocs-site]
---

# Faster String Appends — Implementation Plan

## Overview

`String`'s `append` and `append_byte` in [lib/std/string.cove](lib/std/string.cove) get the bodies of the research prototype `ap7`, and growth moves into a new out-of-line method, `append_growing`, which rounds the new capacity up so that the block with its terminator fills a glibc `malloc` chunk (the prototype `gr6`'s one line). The layout does not change: 32 bytes, the allocator word with bit 0 as the heap flag, 22 inline bytes, and the `__builtin_expect` hint on the heap test. [docs/std/string.md](docs/std/string.md) gets the new costs and a short performance section on the cost of fresh heap strings per item and its fixes. The branch also adds two research reports to a new `research/` directory: the string research behind this plan, as `research/string-performance.md`, and the Goose research, as `research/goose-performance.md`.

This is a small phase after `mkdocs-site`, on the stack at `f178e9d`. Every path and line number below is that commit's. Library work only: neither the compiler nor the spec changes.

**Budget: 0 lines of `src/`.** `lib/std/string.cove` goes from 139 to at most 175 code lines (lines that are neither blank nor comments, braces included, counted as in Verification) and from 237 to at most 295 lines in all. The draft in this plan has 174 and 293. Tests grow by about 90 lines, the documents by about 40, and the two reports are copies (1,562 lines) outside the budget.

---

## Decisions Made by the User

Made on 2026-11-23, after seeing these measurements of `ap7`: all 335 tests passed; building a long string went from 0.32 to 0.21 s with gcc and with clang; short appends with clang went from 0.22 to 0.14 s; gcc's `append_byte` loop went from 0.10 to 0.07 s; nothing got slower.[^shown]

1. **"Yes, as a new plan":** adopt `ap7` and the one-line capacity rounding (4 to 9% less memory for built strings) as this small plan after `mkdocs-site`, with its own audit. `string-update` stays as it was reported.
2. **Budget:** `lib/std/string.cove` may grow to about 175 code lines. The user accepted that this adds a public `append_growing`.
3. **Heap default:** "Keep heap, document fixes". The default allocator stays `mem::heap`, and `docs/std/string.md` gets a short performance section naming the fixes.
4. **Report:** "Copy into the repo". The string research report goes in as `research/string-performance.md`, and (a later request) the Goose research report as `research/goose-performance.md`, in this plan's branch.

Everything else below is a plan choice, open to change.

---

## Architecture Decisions

### `ap7`'s bodies, with its comments corrected

`append`, `append_growing` and `append_byte` are the prototype's code, given in full under Implementation. Their shape follows `std::vec`: an `inline` fast path that calls an exported out-of-line growth function, as `Vec::push` calls `reserve` and `reserve` calls `vec::grow` ([lib/std/vec.cove:31](lib/std/vec.cove#L31), [lib/std/vec.cove:103](lib/std/vec.cove#L103)).[^precedent] `append_growing` must be exported, because an `inline` method's body may not call a `static` function of its module (spec 7.5).

Two comments change from the prototype. The comment before `append`'s terminator store described `ap6`'s order, where the length is stored before the copy too.[^ap6] It now says that only the terminator is stored before `memcpy`. `append`'s doc comment said "growth is a call of reserve" and now says `append_growing`.

`append_byte` keeps `ap7`'s fallback, `return self.append((Str){ &c, 1 });`, exactly as measured.[^fallback]

### Growth rounds up to one `size_t` short of a multiple of 16

`append_growing` computes the target as today, the larger of the needed length and twice the capacity, then rounds it up:

```cove
Error e = self.reserve(((want + sizeof(size_t)) | 15) - sizeof(size_t));
```

On 64-bit targets this is `gr6`'s `((want + 8) | 15) - 8`. The block, `capacity + 1` bytes with the terminator, then ends 8 bytes short of a multiple of 16. glibc's `malloc` serves a request from a chunk whose size is a multiple of 16 bytes and keeps one `size_t` of it, so a block of that size uses the whole chunk.[^glibc] `sizeof(size_t)` instead of `8` is a plan choice: it is the same number on 64-bit targets and also fits 32-bit glibc.

| Wanted capacity | Rounded capacity | Block | Why |
| --- | --- | --- | --- |
| 44 (22 inline, doubled) | 55 | 56 | glibc's chunk for a 45-byte request holds 56 bytes anyway |
| 55 | 55 | 56 | already 7 past a multiple of 16 |
| 56 | 71 | 72 | the next size with no unused bytes |
| 130 | 135 | 136 | the needed length decides, then rounds |

`reserve(n)` stays exact. Only `append`'s growth rounds.

### The heap stays the default; the page names the fixes

Nothing changes in how a `String` picks its allocator. `docs/std/string.md` gets a section `## Performance`, after the bullets. It says when the default costs something (a fresh `String` per item of a loop, grown past 22 bytes) and names five fixes: `clear()` and reuse, `reserve`, a scratch string copied exactly, an arena through `String::make(alloc)`, and `Str` views into one buffer. The figures come from the report's sections 4.3, 7 and 8, with the compilers and the C library that measured them.

### The rounding is stated as glibc's behaviour, not as a promise

The page says what the rounding does on 64-bit targets, that it matches how glibc's `malloc` sizes its chunks, measured with glibc 2.39, and that with another allocator it only adds up to 15 bytes. It does not promise that no byte is wasted, since the `Allocator` interface cannot ask for a block's usable size, and glibc's large blocks (`mmap`, from 128 KiB by default) are sized differently.

### The research reports go in `research/`, with one note at the top each

Both reports are copied as they are, with two kinds of edit:

- The opening sentences that give a scratchpad's absolute path are replaced by a note saying that the prototypes, programs, harness and data the report names were not kept, and that its relative paths (`R/…`, `$X/…`, `scratchpad/…`) only say where each figure came from. Every other path stays as written.
- Every code fence names its language. Both reports already do: the string report has one `cove` block, the Goose report two. A check in Verification confirms it.

The Goose report's note also credits Goose, the source it summarises, with its address and licence, and says that the report quotes none of Goose's code. Neither `make test` nor the website reads `research/`.[^not-read] The user documents mention a report only as plain text in a code span (`research/string-performance.md` in the Cove repository), never as a link, since `mkdocs build --strict` fails on a link out of `docs/`.

### Commits

The branch has five commits between the two plan moves:

1. Code: the library, the run test and the project test.
2. Documentation: `docs/std/string.md` and `docs/rationale.md`.
3. Documentation: the two research reports.
4. Tooling: CLAUDE.md, NOTES.md and ROADMAP.md.
5. Bookkeeping: this plan's Implementation Notes and the `string-update` notes' sentence.

The rounding and the new bodies form one code commit and one documentation commit.[^one-commit]

---

## Public API

One new method of `String`; the other signatures do not change.

```cove
impl String {
    // New: append's growth path, exported because the inline append calls it (spec 7.5). It always grows, to the
    // larger of len() + text.len and twice capacity(), rounded up; OUT_OF_MEMORY, with the string unchanged, on failure.
    Error append_growing(Str text);

    inline Error append(Str text);       // unchanged signature; grows through append_growing
    inline Error append_byte(char c);    // unchanged signature
}
```

`append_growing` is must-use, as every `Error` result is, and is not `inline`, so `std::string`'s `.c` file holds it, as it holds `reserve` and `find`.

---

## Implementation

Replace lines 197 to 222 of [lib/std/string.cove](lib/std/string.cove#L197) (`append`'s doc comment through `append_byte`) with this text. Everything outside those lines stays as it is.

```cove
    /**
     * Appends text. OUT_OF_MEMORY, with the string unchanged, when it must grow and cannot; it grows as
     * append_growing does. text must not point into this string unless reserve made room first. Its body is kept
     * small, since inline is only a hint: growth is a call of append_growing.
     */
    inline Error append(Str text) {
        bool heap = (self._alloc & 1) != 0;
        size_t len = __builtin_expect(heap, 0) ? self._len : self._tag;
        size_t room = (__builtin_expect(heap, 0) ? self._cap : INLINE_CAPACITY) - len;

        if (text.len > room) {
            return self.append_growing(text);
        }

        char *p = __builtin_expect(heap, 0) ? self._ptr : self._small;
        size_t end = len + text.len;

        // The terminator is stored before the bytes are copied: stored after them, its address was reloaded after the
        // call of memcpy, which delayed the next append (measured with gcc 13 and clang 18).
        p[end] = '\0';
        memcpy(p + len, text.data, text.len);

        if (__builtin_expect(heap, 0)) {
            self._len = end;
        } else {
            self._tag = (unsigned char)end;
        }

        return (Error){};
    }

    /**
     * append's growth path, public only because the inline append calls it (spec 7.5): grows to the larger of the
     * needed length and twice the capacity, rounded up, then appends text. It always grows, so call append instead.
     * OUT_OF_MEMORY, with the string unchanged, when it cannot grow.
     */
    Error append_growing(Str text) {
        size_t len = self.len();
        size_t doubled = 2 * self.capacity();
        size_t want = len + text.len > doubled ? len + text.len : doubled;
        // Rounded up so that the block, with its terminator, is one size_t short of a multiple of 16 bytes: glibc's
        // malloc hands out chunks of a multiple of 16 bytes and keeps one size_t of each, so the bytes it would leave
        // unused become capacity.
        Error e = self.reserve(((want + sizeof(size_t)) | 15) - sizeof(size_t));

        if (e.failed()) {
            return e;
        }

        memcpy(self._ptr + len, text.data, text.len);
        self._ptr[len + text.len] = '\0';
        self._len = len + text.len;

        return (Error){};
    }

    /** Appends the byte c, as append does. */
    inline Error append_byte(char c) {
        // One test of the heap bit, then each layout's own fields: a byte stored through data() may alias _alloc.
        if (__builtin_expect((self._alloc & 1) == 0, 1)) {
            size_t len = self._tag;

            if (len < INLINE_CAPACITY) {
                self._small[len] = c;
                self._small[len + 1] = '\0';
                self._tag = (unsigned char)(len + 1);

                return (Error){};
            }
        } else if (self._len < self._cap) {
            size_t len = self._len;
            char *p = self._ptr;

            p[len] = c;
            p[len + 1] = '\0';
            self._len = len + 1;

            return (Error){};
        }

        return self.append((Str){ &c, 1 });
    }
```

Rules the bodies rely on, for the reader and the audit:

- `append_growing` writes through `self._ptr` after `reserve` without testing the heap bit. That is safe because `want` is at least twice the capacity, so `reserve` always grows and always leaves the bytes on the heap.
- The terminator `append` stores before `memcpy` is at index `len + text.len`, past the source of a self-append after `reserve` (`s.append(s.as_str())`, whose bytes are `0` to `len - 1`), so that documented use still works. The run test's existing self-append case pins it.
- On failure, `reserve` changes nothing and `append_growing` returns before writing, so a failed `append` or `append_byte` leaves the bytes, the length and the capacity as they were.

---

## Ordered Implementation Steps

1. **Bookkeeping commit.** `git mv plans/string-append.md plans/in-progress/string-append.md`.

2. **Library.** In `lib/std/string.cove`, replace lines 197 to 222 with the Implementation text. Check: the code-line count in Verification prints 174 and at most 295 lines in all; `grep -n 'growth is a call of reserve' lib/std/string.cove` finds nothing; `grep -c '__builtin_expect' lib/std/string.cove` prints 10 (5 before).

3. **Run test, existing lines.** In `tests/run/std_string/main.cove`, line 128's comment becomes `// The twenty-third byte moves the contents to the heap, doubling the capacity and rounding it up to 55.`. In `tests/run/std_string/expected.txt`, change these lines (all are rounding):

    | Line | Was | Becomes |
    | --- | --- | --- |
    | 22 | `23 44 ! 0` | `23 55 ! 0` |
    | 33 | `37 44` | `37 55` |
    | 37 | `51199 819189 819200 out of memory` | `57343 917493 917495 out of memory` |
    | 41 | `1 1 45 22 "0123456789012345678901" 22` | `1 1 56 22 "0123456789012345678901" 22` |
    | 46 | `1 61 30 "0123456789012345678901abcdefgh" 30` | `1 72 30 "0123456789012345678901abcdefgh" 30` |
    | 47 | `5 131 130 130` | `5 136 130 135` |
    | 49 | `1 45` | `1 56` |
    | 50 | `0 44` | `0 55` |

4. **Run test, new cases.** Insert the two functions of the Addendum "New run-test cases" before line 366 (`/** What needs no room, in both layouts: …`), and in `main` call `check_append_byte();` and then `check_rounding();` after `check_calls();` (line 426). Insert their seven output lines after line 50 of `expected.txt`:

    ```text
    0 "abx" 3
    1 "abxy" 4 30
    2 72 31 71 ! 0
    56 55
    72 71
    1 152 56 71 0
    1 56 10 22 "0123456789"
    ```

    Check: `build/debug_checked/cove run tests/run/std_string/main.cove | diff - tests/run/std_string/expected.txt` prints nothing.

5. **Project test.** In `tests/project/test_std_string.sh`, replace the comment of lines 3 to 5 and the checks of lines 12 to 14 with the Addendum "Project test lines". Check: `make test` runs `test_std_string.sh` without failure.

6. **Code commit**, steps 2 to 5: `make` and `make test` pass first. Suggested title: "Make String's append and append_byte faster and round growth to malloc's chunks".

7. **Measure**, with the Addendum "Measurement". Record the table it prints in Implementation Notes. If a target fails, stop and report it to the user; do not change the code to meet it.

8. **Reference page.** Edit `docs/std/string.md` as `## Documentation Impact` says. Check: `make test` passes the page's blocks, and `make docs` builds with `--strict`.

9. **Rationale.** Edit `docs/rationale.md` line 614 as `## Documentation Impact` says. Check: `grep -c 'append_growing' docs/rationale.md` prints 1.

10. **Documentation commit**, steps 8 and 9.

11. **Research reports.** `mkdir research`, then copy the two reports:

    - `/tmp/claude-1000/-home-jika-cpp-covelang/fb3424b1-2cbd-4f9a-98d3-1a836536719f/scratchpad/string-research/report.md` to `research/string-performance.md`;
    - `/tmp/claude-1000/-home-jika-cpp-covelang/fb3424b1-2cbd-4f9a-98d3-1a836536719f/scratchpad/goose-research-report.md` to `research/goose-performance.md`.

    If either file is gone, stop and ask the user for it. Then make the edits of the Addendum "Research report edits". Check: `grep -rn '/tmp/\|/home/' research/` finds nothing; `` grep -n '^ *```' research/*.md `` lists only `cove` opening fences and bare closing ones (3 opening, 3 closing); `wc -l research/*.md` gives 1,056 and 510 lines.

12. **Documentation commit** for step 11. Suggested title: "Add the string and Goose performance research reports".

13. **CLAUDE.md, NOTES.md, ROADMAP.md.** Edit them as `## Documentation Impact` says. Check: `grep -n 'append_growing' CLAUDE.md` finds the Strings bullet; `grep -n 'string-append' NOTES.md` finds the table row.

14. **Tooling commit** for step 13.

15. **Bookkeeping.** In `plans/implemented/string-update.md` line 429, replace the sentence "gcc's `append_byte` loop, 1.4 times slower with LTO and 1.6 times at `-O2` in the table below, is a known cost, recorded here, clang being the reference compiler for performance." with "gcc's `append_byte` loop, 1.4 times slower with LTO and 1.6 times at `-O2` in the table below, was recorded here as a known cost, clang being the reference compiler for performance; string-append's `append_byte` removed it (`plans/implemented/string-append.md`).". Add `## Implementation Notes` to this plan, with step 7's table. Commit both together.[^known-cost]

16. **Bookkeeping commit.** `git mv plans/in-progress/string-append.md plans/implemented/string-append.md`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/string.cove` |
| Modify | `tests/run/std_string/main.cove` |
| Modify | `tests/run/std_string/expected.txt` |
| Modify | `tests/project/test_std_string.sh` |
| Modify | `docs/std/string.md` |
| Modify | `docs/rationale.md` |
| Create | `research/string-performance.md` |
| Create | `research/goose-performance.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |
| Modify | `ROADMAP.md` |
| Modify | `plans/implemented/string-update.md` |
| Move | `plans/string-append.md` → `plans/in-progress/` → `plans/implemented/` |

---

## Expected Behaviour

All of these are unit-testable through the run test, with the counting allocator of [tests/run/std_string/main.cove:22](tests/run/std_string/main.cove#L22) (it fills each block with `#`, so a missing terminator shows, and it can be told to fail).

**`append_byte`'s two paths that need no room:**

| Case | Result |
| --- | --- |
| inline `"abcdef"`, `set_len(2)`, then `append_byte('x')` | `"abx"`, length 3, no allocator call: the terminator is written over the old `d` |
| then `reserve(30)` and `append_byte('y')` | `"abxy"`, length 4, capacity 30, one call: the terminator is written over a `#` |
| full at 30 bytes on the heap, `append_byte('!')` | grows: 2 calls, resize to 72 bytes, length 31, capacity 71, `!` at index 30, terminator at 31 |

**Rounding** (64-bit), the table under Architecture Decisions:

| Case | Allocator asked for | `capacity()` |
| --- | --- | --- |
| the 23rd byte of an inline `String` | 56 | 55 |
| 55 bytes appended to an empty `String` | 56 | 55 |
| 56 bytes appended to an empty `String` | 72 | 71 |
| full at 30, `append_byte` | 72 | 71 |
| 100 bytes appended at length 30, capacity 30 | 136 | 135 |
| `reserve(30)`, `reserve(100)` | 31, 101 | 30, 100: exact |

**Failure with no change:**

| Case | Result |
| --- | --- |
| failing allocator, 16 bytes appended at length 56, capacity 71 | `OUT_OF_MEMORY`, asked for 152 (2 × 71 rounded to 151, plus 1), length 56, capacity 71, terminator still at 56 |
| failing allocator, 13 bytes appended to an inline `"0123456789"` | `OUT_OF_MEMORY`, asked for 56, length 10, capacity 22, `"0123456789"` |
| the existing `append_byte` failures, inline and on the heap | as today, with the rounded sizes asked (56 and 72) |
| an arena of 1 MiB filled by 16-byte appends | stops at 57,343 appends, length 917,493, capacity 917,495, `out of memory` |

**Unchanged:** a self-append after `reserve(2 * len)` (`80 abcdefghijab`), every case of `check_without_growth` and `check_full`, and the outputs of `tests/run/std_text` and `tests/diagnostics/std_string_must_use`.

**Generated C** (the project test): `append_growing` is an ordinary function in `std__string.c` with no `__inline__` copy; the header has five `__builtin_expect((self->_alloc & 1) != 0, 0)`, four `__builtin_expect(heap, 0)` and one `__builtin_expect((self->_alloc & 1) == 0, 1)`; in `append`'s copy, the line after `p[end] = '\0';` is the `memcpy`.

**Speed** (manual, the Addendum "Measurement"): with gcc 13 and clang 18 at `-O2`, the ratio of new to old median user time is at most 0.72 for longbuild with each compiler, 0.72 for three1-7 with clang, 0.85 for bytes1-21 with gcc and 0.65 for heapbytes with each compiler, and no row is above 1.07.

---

## Verification

- `make` and `make test` pass. A draft of this change passed all 338 cases of `make test`.
- `make docs` builds the site with `--strict`. Its first run installs MkDocs into `build/docs-venv`, which needs the network.
- Code lines of the library: `grep -v '^\s*$' lib/std/string.cove | grep -v '^\s*//' | grep -v '^\s*/\?\*' | wc -l` prints 174 (139 before), and `wc -l lib/std/string.cove` at most 295.
- `make test` and the website do not read `research/`: `grep -n 'research' tests/run.sh mkdocs.yml tools/mkdocs/hooks.py Makefile` finds nothing, and `git grep -n '](.*research/' docs README.md` finds no link.
- The run test under the sanitizers, with each compiler: `build/debug_checked/cove build tests/run/std_string/main.cove -d <scratch>/c -o <scratch>/t --cc gcc --cflag -O1 --cflag -fsanitize=address,undefined --cflag -fno-sanitize-recover=all`, then `<scratch>/t | diff - tests/run/std_string/expected.txt` prints nothing; the same with `--cc clang-18`. The draft passed both.
- Mutations: the draft's run test failed on each of nine broken copies of the library: either terminator store of `append_byte` removed, its heap path's length store removed, `<` made `<=` in either of its tests, `append`'s terminator store removed, `append_growing`'s terminator store removed, the rounding removed, and `append`'s room test off by one.
- gcc's false `-Wstringop-overflow` (the page's known gap): build the Addendum's probe programs at `-O2` with gcc and record in the notes which ones warn. The draft: `set_len` after `reserve(40)` still warns, a single 30-byte constant appended to a fresh `String` no longer does, and the same constant of 23 bytes or more appended twice now does, also in a project's `cove build --release`. The gap's wording covers all of them and stays.
- Step 7's measurement meets the speed targets of Expected Behaviour.

---

## Documentation Impact

### `docs/std/string.md`

- Line 50: "Every function and method but `find` and `reserve` is written `inline`" becomes "Every function and method but `find`, `reserve` and `append_growing` is written `inline`".
- Line 81, `append(t)`'s cost cell becomes: "a test of bit 0 of `_alloc`, a compare with the room left, a store of the terminator, `memcpy` and a store of the length; when full, a call of `append_growing`".
- After line 81, a new row: `` | `append_growing(t)` | `append`'s growth path, public only because `append` is `inline` (spec 7.5): grows, then appends `t`, an `Error` and no change on failure; call `append` instead | a call; `reserve` of the larger of the needed length and twice the capacity, rounded up (below), then `memcpy` and two stores | must use | ``.
- Line 82, `append_byte(c)`'s cost cell becomes: "a test of bit 0 of `_alloc`, a compare with the capacity and three stores; when full, `append`".
- Lines 127 to 129: the list of hinted methods becomes "`len()`, `capacity()`, `data()`, `as_str()`, `set_len()`, `append()` and `append_byte()`".
- After that bullet, two new bullets:
    - "`append` reads bit 0 once and stores the terminator before `memcpy`, and `append_byte` writes each layout's own fields after one test of the bit. A `char` store may change `_alloc` as far as the C compiler knows, so it otherwise tests the bit again after each store, and a terminator stored after `memcpy` had its address loaded again after the call, which held back the next `append`. With gcc 13 and clang 18 at `-O2`, building a long string from short pieces got 1.5 times faster, `append_byte` into a long string 1.8 times, and short appends with clang 1.25 to 1.55 times; nothing measured got slower beyond the noise."
    - "When `append` grows, it rounds the capacity up so that the block, with its terminator, is 8 bytes short of a multiple of 16 on 64-bit targets: from its inline bytes a `String` grows to 55, then 119, 247 and so on, rather than 44, 88, 176. glibc's `malloc` gives a request a chunk of a multiple of 16 bytes and keeps 8 of it, so it would give a block of 45 bytes room for 56 anyway; the rounding turns those bytes into capacity. Measured with glibc 2.39, a string that grows once takes the same memory, and strings built from pieces take 4 to 9% less. The rounding is a constant, not a question to the allocator, so with another allocator it only adds up to 15 bytes. `reserve(n)` stays exact."
- At the end of the page, a new section:

    ```text
    ## Performance

    A `String` that stays within 22 bytes calls no allocator, and one allocated once and kept, such as a map's key,
    pays for that one allocation. What costs is a fresh `String` for each item of a loop that grows past 22 bytes:
    each one allocates, may grow, and is freed. In loops that did nothing else (log lines built from six pieces, paths
    split and joined), that took 2 to 3 times as long as the same work written with the fixes below, and nothing in
    the code shows it. A program that also does other work loses a smaller share. The figures are from
    `research/string-performance.md` in the Cove repository, with gcc 13, clang 18 and glibc 2.39.

    - **Clear and reuse.** Keep one `String` outside the loop and call `clear()` for each item: it keeps its
      capacity, so after the first items nothing is allocated.
    - **Reserve.** When the length is known beforehand, one `reserve(n)` allocates exactly `n + 1` bytes, and the
      appends after it do not grow.
    - **A scratch string, copied exactly.** To keep each string you build, build it in one reused scratch `String`,
      then copy it with `reserve(scratch.len())` and one `append`: for a million kept strings built from pieces, 20%
      less memory and 1.15 to 1.2 times as fast as building each one in place.
    - **An arena.** `String::make(&from_arena)`, with the `Allocator` of a [std::mem](mem.md) arena that is reset
      after each unit of work: an allocation moves a pointer and `free()` gives nothing back. No string may be used
      after the reset.
    - **Views into one buffer.** Strings that do not change once made can be `Str` views into one buffer, such as a
      file read whole: two thirds of the memory of a `String` each, with no block per string.

    In the measured jobs the first three were as fast as an arena; an arena was faster where many strings must each
    own a block and live together.
    ```

    followed by this fragment, after a blank line, with the label sentence "The scratch copy:" before it:

    ```cove
        scratch.clear();
        // … scratch.append(piece) for each piece, each result checked …
        String kept = {};

        if (kept.reserve(scratch.len()).failed() || kept.append(scratch.as_str()).failed()) {
            kept.free();

            return false;
        }
    ```

    In the page, the section's text is Markdown, not inside a `text` fence: the fence above only shows the text to write. The fragment has no `// <path>.cove` first line, so `make test` does not compile it.

### `docs/rationale.md`

Line 614, in **Why.** of The standard library: the sentence "`append`'s body is small and its growth is a call: with `String`, whose inline bytes are inside the struct, an `inline` growth path or an inline copy of short data made gcc 13 stop inlining `append` in measured C versions, which then ran up to 1.7 times slower." becomes "`append`'s body is small and its growth is a call of `append_growing`, out of line: with `String`, whose inline bytes are inside the struct, an `inline` growth path or an inline copy of short data made gcc 13 stop inlining `append` in measured C versions, which then ran up to 1.7 times slower. `append` tests the heap bit once and stores the terminator before `memcpy`, since a `char` store may alias the bit's word and a terminator stored after the copy had its address loaded again after the call: building a long string got 1.5 times faster with gcc 13 and clang 18. Growth rounds the capacity up to fill glibc's `malloc` chunk, so strings built from pieces take 4 to 9% less memory." **Cost.** and **Not chosen.** do not change.

The spec, the tour, From C to Cove and the README's feature list describe nothing these bodies change.

### `CLAUDE.md`

- Line 5, the User documentation bullet, ends with: "`research/` holds research reports, kept as they were written; neither `make test` nor the website reads them."
- Line 48, the Strings bullet: before "Plan choices, not the user's and open to change:", insert "`append` reads the heap bit once and stores the terminator before `memcpy`, `append_byte` works on each layout's own fields, growth is the exported, out-of-line `append_growing`, which rounds the capacity up so that the block fills a glibc `malloc` chunk, and the heap stays the default allocator, with the fixes for fresh strings per item on `docs/std/string.md` (user decisions, 2026-11-23, from `research/string-performance.md`)." Then the plan choices become: "`reserve` stays out of line taking `self` and calls `vec::grow`, and `append_growing` calls it; the rounding is written with `sizeof(size_t)`; short compares and copies have no inline paths of their own (in C versions measured 2026-11-22, an inlined growth path or inline short copies made gcc stop inlining `append`, and inline short compares gained little or lost)."

### `NOTES.md`

After line 37's row, add `` | `std::string`'s faster `append` and `append_byte`, growth rounded to `malloc`'s chunks | [string-append.md](plans/implemented/string-append.md) | `feature/string-append` | ``. The case count on line 7 stays 338: no test directory is added.

### `ROADMAP.md`

After line 49's bullet "Allocators and errors", add: "- **The heap default stays** (decided 2026-11-23). Against an arena in whole jobs (`research/string-performance.md`, section 8), the default costs nothing while strings fit inline and for keys allocated once, and 2 to 3 times where fresh strings past 22 bytes are made per item; `docs/std/string.md` names the fixes, and an arena stays a choice per string, through `String::make`."

---

## Potential Challenges

- **Measurement noise.** Other work on the machine moves medians by 5 to 15%. Pin to one idle CPU, interleave the builds, and run a row that misses a target once more with 9 rounds before reporting it.
- **The scratchpad may be cleared.** Step 11 reads both reports from it. Do step 11 early if the branch is started late, and ask the user if a report is gone.
- **Wrapping in `append_growing`'s sum.** `want + sizeof(size_t)` wraps only for a `want` above `SIZE_MAX - 8`, which needs a string and a text of more than 2^63 bytes together; `len + text.len` itself already wraps there today. It is left as it is.[^wrap]
- **The `cove-test` plan moves this run test** to `tests/std/source/string_test.cove` (its step 16). Its implementer must carry `check_append_byte` and `check_rounding` across with the rest.

---

## Critical Files

- [lib/std/string.cove](lib/std/string.cove): the file this plan changes; `reserve` at line 157, `set_len` at 187, `append` at 202.
- [lib/std/vec.cove](lib/std/vec.cove): the precedent, `grow` (line 31) as an exported out-of-line growth function called from inline fast paths, `push` at line 103.
- [tests/run/std_string/main.cove](tests/run/std_string/main.cove) and its `expected.txt`: the counting allocator and the cases the new ones sit beside.
- [tests/project/test_std_string.sh](tests/project/test_std_string.sh): the generated-C checks.
- [docs/std/string.md](docs/std/string.md) and [docs/rationale.md](docs/rationale.md), section The standard library.
- [plans/implemented/string-update.md](plans/implemented/string-update.md): the previous `String` plan, its decisions and the notes line this plan edits.
- The string research report (step 11's path), sections 3.1, 3.2, 4.1, 4.3, 7 and 8.

---

## Non-Goals

- **The report's other candidates:** growth by 1.5, a 24-byte `String`, inline bytes kept zero with compares by words, a word-at-a-time hash, `find`'s last-byte test, interning and string tables, direct `malloc` calls for the null allocator. None was decided, and each is a change of its own.
- **`ap6`'s store order**, the length stored before `memcpy` as well. Not taken.[^ap6]
- **A fix for gcc's false `-Wstringop-overflow`.** It stays the page's known gap, with its forms recorded in the notes.
- **Rounding in `reserve`.** It stays exact, as the page and `Vec` promise.
- **A query of the allocator's usable size.** The `Allocator` interface has none; adding one is a `std::mem` change.
- **The research directory's prototypes, programs, data and results.** Only the reports are kept, as the user asked.
- **Measurements with LTO, on 32-bit targets or with other allocators.** The report did not run `ap7` with LTO; this plan does not add that.

---

## Addendum: New run-test cases

Inserted before line 366 of `tests/run/std_string/main.cove`. `Counter`, `counted_functions`, `Error`, `OUT_OF_MEMORY` and `STD` are already in the file.

```cove
/** append_byte's paths that need no room, in both layouts, then its growth in a block. */
void check_append_byte() {
    Counter counter = {};
    Allocator counted = { &counter, &counted_functions };
    String s = String::make(&counted);

    // Inline: the byte goes over one that set_len cut off, and the terminator after it.
    if (s.append("abcdef").failed()) {
        return;
    }

    s.set_len(2);

    if (s.append_byte('x').failed()) {
        return;
    }

    io::printf("%d \"%s\" %zu\n", counter.calls, s.data(), s.len());

    // In a block filled with '#', which shows a missing terminator.
    if (s.reserve(30).failed() || s.append_byte('y').failed()) {
        return;
    }

    io::printf("%d \"%s\" %zu %zu\n", counter.calls, s.data(), s.len(), s.capacity());

    // Full at 30 bytes: the next byte grows the block, to 2 * 30 rounded up to 71.
    if (s.append("abcdefghijklmnopqrstuvwxyz").failed() || s.append_byte('!').failed()) {
        return;
    }

    io::printf("%d %zu %zu %zu %c %d\n", counter.calls, counter.asked, s.len(), s.capacity(), s.data()[30],
               s.data()[31]);
    s.free();
}

/** The capacities append grows to, rounded up to 7 past a multiple of 16, and its failures without change. */
void check_rounding() {
    Counter counter = {};
    Allocator counted = { &counter, &counted_functions };
    String s = String::make(&counted);
    char bytes[100];
    memset(bytes, 'x', sizeof(bytes));

    // 55 needed bytes are already 7 past a multiple of 16; 56 round up to 71.
    if (s.append((Str){ bytes, 55 }).failed()) {
        return;
    }

    io::printf("%zu %zu\n", counter.asked, s.capacity());
    s.free();

    if (s.append((Str){ bytes, 56 }).failed()) {
        return;
    }

    io::printf("%zu %zu\n", counter.asked, s.capacity());

    // A failed growth leaves the bytes, the length and the capacity, in a block and inline.
    counter.failing = true;
    Error e = s.append((Str){ bytes, 16 });
    io::printf("%d %zu %zu %zu %d\n", e.is(OUT_OF_MEMORY, STD), counter.asked, s.len(), s.capacity(), s.data()[56]);
    s.free();

    if (s.append("0123456789").failed()) {
        return;
    }

    e = s.append("abcdefghijklm");
    io::printf("%d %zu %zu %zu \"%s\"\n", e.is(OUT_OF_MEMORY, STD), counter.asked, s.len(), s.capacity(), s.data());
    s.free();
}
```

## Addendum: Project test lines

Lines 3 to 5 of `tests/project/test_std_string.sh` become:

```sh
# make test cannot see these in the run test's output. std::string's thin methods are written inline, so their copies
# in its header are static inline, while reserve and append_growing, the growth path, are ordinary functions; the heap
# test of the five methods on the fast path carries __builtin_expect, append tests its local four times and append_byte
# once, and append stores the terminator before memcpy (docs/std/string.md).
```

Lines 12 to 14 become:

```sh
for function in reserve append_growing; do
    grep -q "^struct std__error__Error std__string__String__${function}(" c/std__string.c
    test "$(grep -c "std__string__String__${function}__inline__" c/std__string.cove.h)" -eq 0
done

test "$(grep -c '__builtin_expect((self->_alloc & 1) != 0, 0)' c/std__string.cove.h)" -eq 5
test "$(grep -c '__builtin_expect(heap, 0)' c/std__string.cove.h)" -eq 4
test "$(grep -c '__builtin_expect((self->_alloc & 1) == 0, 1)' c/std__string.cove.h)" -eq 1
grep -A1 '^    p\[end\] = .\\0.;$' c/std__string.cove.h | grep -q '^    memcpy(p + len, text.data, text.len);$'
```

The last line passed on the draft and failed when the store and `memcpy` were swapped in the generated header.

## Addendum: Research report edits

**`research/string-performance.md`.** Lines 3 to 5 ("Research run of 2026-11-23. Nothing in the repository …" through "(called `R/` below).") become:

```text
Research run of 2026-11-23, on `feature/string-update` (section 1). The prototypes, benchmark programs, harness, data
and results it names were in a research directory, called `R/` below, which was not kept: only this report is in the
repository, and the paths under `R/` only say where each figure came from. Its first two recommendations, `ap7` and
`gr6`'s rounding, are in `lib/std/string.cove` since `plans/implemented/string-append.md`.
```

Line 864, "All under `R/` = `/tmp/…/string-research/`.", becomes "All under `R/`, which was not kept (see the top of this report).". Nothing else changes; the one code fence is `cove` already.

**`research/goose-performance.md`.** Lines 3 and 4 ("Date: 2026-11-21. Scope: research only. …" through "`$X` stands for that directory.") become:

```text
Date: 2026-11-21. Scope: research only. It summarises Goose ([github.com/aardappel/goose](https://github.com/aardappel/goose),
Apache-2.0), a language that compiles to C, from its documents and benchmarks, and quotes none of its code. The
experiments were in a directory called `$X` below, and the harness, the Goose checkout and the compiler build it
names under `scratchpad/`; none of them was kept, only this report. It describes Cove as it was on that date: `String`,
for one, then kept 30 bytes inline.
```

Nothing else changes; its two code fences are `cove` already. Every other mention of Goose, its documents and its benchmarks stays, as the report's credit to its source.

## Addendum: Measurement

In a scratch directory outside the repository, with `TMPDIR` and `XDG_CACHE_HOME` set inside it:

1. `git archive f178e9d lib | tar -x -C cur` (the old std) and `git archive HEAD lib | tar -x -C new` after the code commit.
2. Write the three programs and the runner below.
3. For each program `sb`, `g`, `x`, each build `cur`, `new` and each compiler `gcc`, `clang-18`: `COVE_HOME=<scratch>/<build>/lib <repo>/build/debug_checked/cove build <program>.cove -d c-<program>-<build>-<cc> -o <program>-<build>-<cc> --cc <cc> --cflag -O2`, bounded with `timeout 300`.
4. `timeout 600 python3 -I measure.py 7 <idle cpu> .`; it prints one line per compiler and row: old and new median user seconds, then the ratio.

The draft's run, 7 rounds on CPU 7 of a Ryzen 9 7900 under WSL2 (gcc 13.3, clang 18.1, glibc 2.39; old, new, ratio):

| Row | gcc | clang |
| --- | --- | --- |
| longbuild | 0.323, 0.215, 0.66 | 0.335, 0.219, 0.65 |
| three1-7 | 0.149, 0.147, 0.99 | 0.226, 0.143, 0.63 |
| bytes1-21 | 0.108, 0.083, 0.77 | 0.109, 0.090, 0.83 |
| once1-21 | 0.097, 0.101, 1.04 | 0.112, 0.102, 0.91 |
| heapbytes | 0.329, 0.188, 0.57 | 0.328, 0.184, 0.56 |
| reuse1-11 | 0.107, 0.103, 0.96 | 0.115, 0.101, 0.88 |
| escaped | 0.187, 0.165, 0.89 | 0.188, 0.180, 0.96 |

The rows must stay one program per pair, as below: a draft that put all six rows in one program measured clang's three1-7 at 0.153 s on the old std instead of 0.226, since the C compiler then inlined differently.

`sb.cove`:

```cove
// Rows longbuild (argument b) and three1-7 (p) of research/string-performance.md.
import std::io;
import std::string { Str, String };

long build(const Str *p, int rounds) {
    long total = 0;
    String s = {};

    for (int r = 0; r < rounds; r++) {
        s.clear();

        for (int i = 0; i < 400000; i++) {
            if (s.append(p[i & 1023]).failed()) {
                return -1;
            }
        }

        total += (long)s.len();
    }

    s.free();

    return total;
}

long pieces(const Str *p, int n) {
    long total = 0;

    for (int i = 0; i < n; i++) {
        String s = {};

        if (s.append(p[i & 1023]).failed() || s.append(p[(i + 1) & 1023]).failed() || s.append(p[(i + 2) & 1023]).failed()) {
            return -1;
        }

        total += (long)s.len();
        s.free();
    }

    return total;
}

static const char text[] = "abcdefghijklmnop";

int main([[maybe_unused]] int argc, char **argv) {
    Str p[1024];
    unsigned seed = 3;

    for (int i = 0; i < 1024; i++) {
        seed = seed * 1103515245u + 12345u;
        p[i] = (Str){ text, 1 + (seed >> 8) % 7 };
    }

    io::printf("%ld\n", argv[1][0] == 'b' ? build(p, 200) : pieces(p, 20000000));

    return 0;
}
```

`g.cove`:

```cove
// Rows bytes1-21 (argument b) and once1-21 (o) of research/string-performance.md.
import std::io;
import std::string { Str, String };

long bytes(const Str *p, int n) {
    long total = 0;

    for (int i = 0; i < n; i++) {
        String s = {};
        Str t = p[i & 1023];

        for (size_t j = 0; j < t.len; j++) {
            if (s.append_byte(t.data[j]).failed()) {
                return -1;
            }
        }

        total += (long)s.len();
        s.free();
    }

    return total;
}

long once(const Str *p, int n) {
    long total = 0;

    for (int i = 0; i < n; i++) {
        String s = {};

        if (s.append(p[i & 1023]).failed() || s.append_byte('/').failed()) {
            return -1;
        }

        total += s.as_str().equals(p[(i + 1) & 1023]) ? 1 : (long)s.len();
        s.free();
    }

    return total;
}

static const char text[] = "abcdefghijklmnopqrstuvwxyz";

int main([[maybe_unused]] int argc, char **argv) {
    Str p[1024];
    unsigned seed = 3;

    for (int i = 0; i < 1024; i++) {
        seed = seed * 1103515245u + 12345u;
        p[i] = (Str){ text, 1 + (seed >> 8) % 21 };
    }

    io::printf("%ld\n", argv[1][0] == 'b' ? bytes(p, 6000000) : once(p, 30000000));

    return 0;
}
```

`x.cove`:

```cove
// Rows escaped (argument e), heapbytes (h) and reuse1-11 (r) of research/string-performance.md.
import std::io;
import std::string { Str, String };

[[gnu::noinline]] bool add(String *s, Str t) { return !s.append(t).failed(); }

long escaped(const Str *p, int n) {
    long total = 0;

    for (int i = 0; i < n; i++) {
        String s = {};

        if (!add(&s, p[i & 1023]) || !add(&s, p[(i + 1) & 1023])) {
            return -1;
        }

        total += (long)s.len();
        s.free();
    }

    return total;
}

long heap_bytes(const Str *p, int rounds) {
    long total = 0;
    String s = {};

    for (int r = 0; r < rounds; r++) {
        s.clear();

        for (int i = 0; i < 1000000; i++) {
            if (s.append_byte(p[i & 1023].data[0]).failed()) {
                return -1;
            }
        }

        total += (long)s.len();
    }

    s.free();

    return total;
}

long reuse(const Str *p, int n) {
    long total = 0;
    String s = {};

    for (int i = 0; i < n; i++) {
        s.clear();

        if (s.append(p[i & 1023]).failed() || s.append(p[(i + 1) & 1023]).failed()) {
            return -1;
        }

        total += s.data()[0];
    }

    s.free();

    return total;
}

static const char text[] = "abcdefghijklmnop";

int main([[maybe_unused]] int argc, char **argv) {
    Str p[1024];
    unsigned seed = 3;

    for (int i = 0; i < 1024; i++) {
        seed = seed * 1103515245u + 12345u;
        p[i] = (Str){ text, 1 + (seed >> 8) % 11 };
    }

    long r = argv[1][0] == 'e' ? escaped(p, 20000000) : argv[1][0] == 'h' ? heap_bytes(p, 100) : reuse(p, 20000000);
    io::printf("%ld\n", r);

    return 0;
}
```

`measure.py`:

```text
"""
Times the rows of research/string-performance.md that append and append_byte decide, for two builds of std:
python3 -I measure.py <rounds> <cpu> <dir>, with <program>-<build>-<cc> built in <dir> for the programs sb, g and x,
the builds cur and new, and the compilers gcc and clang-18. Every row of every build runs in turn, round after round,
pinned to one CPU; it prints the median user seconds of each and the ratio new / cur.
"""
import os
import statistics
import subprocess
import sys

# Each row: its program and the argument that picks it.
ROWS = {
    "longbuild": ("sb", "b"),
    "three1-7": ("sb", "p"),
    "bytes1-21": ("g", "b"),
    "once1-21": ("g", "o"),
    "heapbytes": ("x", "h"),
    "reuse1-11": ("x", "r"),
    "escaped": ("x", "e"),
}
COMPILERS = ["gcc", "clang-18"]


def user_seconds(argv: list[str]) -> float:
    """
    Run argv and return its user time; stop the measurement if it fails.
    """
    process = subprocess.Popen(argv, stdout=subprocess.DEVNULL)
    _, status, usage = os.wait4(process.pid, 0)

    if status != 0:
        sys.exit(f"failed: {' '.join(argv)}")

    return usage.ru_utime


def main() -> None:
    """
    Measure every row and print the medians.
    """
    rounds, cpu, directory = int(sys.argv[1]), sys.argv[2], sys.argv[3]
    times: dict[tuple[str, str, str], list[float]] = {}

    for _ in range(rounds):
        for cc in COMPILERS:
            for row, (program, arg) in ROWS.items():
                for build in ("cur", "new"):
                    exe = os.path.join(directory, f"{program}-{build}-{cc}")
                    # 60 s and 4 GiB bound a run that has gone wrong; each takes well under a second.
                    argv = ["timeout", "-k", "5", "60", "prlimit", "--as=4294967296", "taskset", "-c", cpu, exe, arg]
                    times.setdefault((cc, row, build), []).append(user_seconds(argv))

    for cc in COMPILERS:
        for row in ROWS:
            cur = statistics.median(times[(cc, row, "cur")])
            new = statistics.median(times[(cc, row, "new")])
            print(f"{cc:9} {row:10} {cur:.3f} {new:.3f} {new / cur:.2f}")


main()
```

**Probe programs for the known gap**, each a `main` that appends to a fresh `String s = {};`, prints `s.data()` and frees it, built with `--cc gcc --cflag -O2`: one 30-byte constant appended once; the same 30-byte constant appended twice (`s.append("…").failed() || s.append("…").failed()`); and `String t = {};` with `t.reserve(40)` then `t.set_len(30)`. Then the last two as `source/main.cove` of a project from `cove init`, built with `cove build --release`.

---

## Notes

[^precedent]: Searched for growth paths in std: `Vec::push` and `SmallVec::push` call `reserve`, which calls the exported `[[gnu::noinline]]` `vec::grow`; `String::append` called `reserve` inline. `append_growing` follows the same seam: a fast path written `inline`, an exported out-of-line function for the rare case. It takes `self` rather than values, as `String::reserve` does, because a `String`'s inline bytes are inside the struct (string-update's decision "`reserve` stays out of line and calls `vec::grow`"). No new pattern is introduced.

[^ap6]: `ap6` also stores the length before `memcpy`, so nothing is live across the call and it becomes a tail call where `append` is not inlined: 1.4 times faster on the research's `escaped` row with both compilers. It cost gcc 20% on once1-21 and 6% on three1-7, where `ap7` has no row slower than the branch beyond the noise, and the user adopted `ap7`. The report's section 3.1 has both.

[^fallback]: Calling `self.append_growing((Str){ &c, 1 })` directly would skip `append`'s second room test, since `append_byte` reaches that line only when full. It was not measured, and the user adopted the measured `ap7`; it stays a candidate for a later change.

[^glibc]: glibc's `malloc` (2.39 measured) gives a request of `n` bytes a chunk of `(n + 8 + 15) & ~15` bytes, at least 32, on 64-bit targets, and the caller may use all but 8 of them (`malloc_usable_size`). A capacity of 44 asks for 45 bytes and gets 56 usable; a capacity of 55 asks for 56 and gets 56. On 32-bit glibc the kept word is 4 bytes, so `sizeof(size_t)` keeps the rule there, but that was not measured. Blocks that glibc serves with `mmap` (128 KiB and up by default) are rounded to pages, where the rounding gains nothing and costs at most 15 bytes. The report's section 4.1: one append per string takes the same memory with 18% more capacity; strings built from 8-byte pieces take 4% (lines) to 9% (paths) less, since a string of 45 to 55 bytes no longer grows a second time; time within noise (0.96 to 1.06 of `ap6`).

[^not-read]: `tests/run.sh` reads `README.md`, `docs/*.md` and `docs/std/*.md` only (its loop at line 140), and `mkdocs.yml` sets `docs_dir: docs`, so a file under `research/` is neither compiled nor built into the site, and needs no `nav` entry. The hook reads only `README.md` besides `docs/`.

[^one-commit]: The commit skill asks for one code commit per functionality. The rounding is one line inside `append_growing`, which this change creates, and the user adopted `ap7` and the rounding as one change, measured together; split, the first commit would change every capacity in the test twice.

[^known-cost]: `git grep -n '1\.4 times slower\|1\.6 times\|known cost'` on the stack finds the known cost "gcc's `append_byte` loop is 1.4 to 1.6 times slower" only in `plans/implemented/string-update.md` line 429, its Implementation Notes. `docs/`, NOTES.md and CLAUDE.md never recorded it; the string-update plan's line 80 is a different measurement (an inlined growth path) and stays. The edit keeps the record of what was measured and says that it no longer holds. The measurement step shows the loop (bytes1-21) at 0.77 of the old time with gcc, and heapbytes at 0.57.

[^shown]: The figures are as the user was shown them. This plan's own run (Addendum "Measurement") reproduces the first two (longbuild 0.32 to 0.22 s with both compilers, three1-7 with clang 0.23 to 0.14 s) and measures gcc's bytes1-21 at 0.108 to 0.083 s, as the report's own tables do (0.106 to 0.082). The 0.07 s the user was shown came from the coordinator's rerun, which timed with `/usr/bin/time`'s two-decimal user seconds; the finer timings put gcc's gain on this loop at about 1.3 times, not 1.4.

[^wrap]: Guarding it would take a compare on the growth path for a case no 64-bit address space can reach; `reserve` already refuses any capacity of `PTRDIFF_MAX` or more.

## Implementation Notes

Implemented on `feature/string-append`, started from `f178e9d` plus `bb7033e` (this plan). Every line number the plan names matched; no drift. The only departures from the plan's text are the audit's corrections below. The library, the tests, the documents and the reports were written from the plan's own blocks; the counts it predicts all held: 174 code lines and 293 in all for `lib/std/string.cove` (294 after the contract below), 10 `__builtin_expect`, 1,056 and 510 report lines, 3 `cove` fences.

- **Test-first.** With the new run test and project test and the old library, the run test differed on 12 lines; three new lines already matched, `"abx"` and `"abxy"`, which pin `append_byte`'s results rather than fail first, and `56 55`, since 55 bytes into an empty `String` asked for 56 before as well and the project test failed at `append_growing`'s check; with the library, both passed.
- **Mutations.** Each of Verification's nine broken copies of the library, run through `COVE_HOME`, failed the run test.
- **Sanitizers.** The run test under ASan and UBSan at `-O1` printed `expected.txt` with gcc 13 and with clang 18. gcc's build now gives three `-Wstringop-overflow` warnings (none before), a 37- and a 23-byte constant appended to a fresh `String` (`check_allocators`, `check_calls_free`) and a 26-byte one appended to a `String` holding 4 bytes on the heap (`check_append_byte`), the forms below; `make test` builds without optimization and sees none.
- **Measurement** (Addendum "Measurement"), 7 rounds on CPU 7 of a Ryzen 9 7900 under WSL2, gcc 13.3, clang 18.1.3, glibc 2.39, load average 0.63 before and 0.79 after; old, new, ratio. Every target of Expected Behaviour holds.

    | Row | gcc | clang |
    | --- | --- | --- |
    | longbuild | 0.318, 0.214, 0.67 | 0.328, 0.211, 0.64 |
    | three1-7 | 0.148, 0.146, 0.98 | 0.222, 0.142, 0.64 |
    | bytes1-21 | 0.103, 0.081, 0.78 | 0.107, 0.090, 0.84 |
    | once1-21 | 0.095, 0.099, 1.05 | 0.112, 0.101, 0.91 |
    | heapbytes | 0.325, 0.185, 0.57 | 0.327, 0.183, 0.56 |
    | reuse1-11 | 0.105, 0.101, 0.96 | 0.113, 0.101, 0.89 |
    | escaped | 0.185, 0.164, 0.88 | 0.189, 0.178, 0.94 |

- **gcc's false `-Wstringop-overflow`**, the probes at `-O2`, old std and new: one 30-byte constant appended once warned before and no longer does; the same constant appended twice did not warn and now does, as does a 23-byte one, while a 22-byte one appended twice warns with neither; `set_len(30)` after `reserve(40)` warns with both. As `source/main.cove` of a project built with `cove build --release`, the twice-appended 30-byte constant warns and the `set_len` probe does not. The page's gap wording stays, as the plan says.
- **Audit round 1: three figures the plan dictated, corrected from the report.** The invariant: a figure a document gives for a measured job is the report's measurement of that job, not its inference line. `docs/std/string.md`'s performance section said the log-line and path loops took "2 to 3 times as long" as with the fixes; section 8 measured 1.4 times for paths (tuned heap 0.72 / 0.70) and 3.1 to 3.3 times for log lines (0.32 / 0.30), 3.9 to 5 times on `ap7`'s std, so the page now gives each job's factor (paths made 1.4 to 1.7 times in the advisories below). ROADMAP's bullet said the same "2 to 3 times" against an arena, where the report measured 1.2 to 2.1 times (its own summary line). The sentence step 15 put into `plans/implemented/string-update.md` said `append_byte` "removed" gcc's loss; the report puts gcc's bytes1-21 at 0.081 against the start point's 0.070, 1.15 to 1.2 times as the report words it, with LTO not run, and the sentence now says so. No other document gives these figures: outside `research/`, `git grep` finds "2 to 3 times" only in this plan's own Documentation Impact, kept as written, and CLAUDE.md gives no factor.
- **Audit advisories, fixed in one batch after round 2,** under the same invariant where they are figures. `append_growing`'s comment says that `text` must not point into the string, since it always reallocates and `reserve` first does not help (no line added). The page's cost cell for `append_growing` names the tests of `len()` and `capacity()`, as the other cells name their bodies' tests. The known gap no longer says "fresh": gcc now also warns on a long constant appended to a `String` that holds bytes (the probes above). "Nothing measured got slower beyond the noise" became "no row measured got more than 6% slower", since gcc's once1-21 measured 1.04, 1.05 and 1.06 in three runs. The performance section's paths factor is 1.4 to 1.7 times, the old std's 1.4 and `ap7`'s 1.59 to 1.66 (section 8), as the log-line range already spans both, with the job named first; string-update's sentence says 1.15 to 1.2 times, the report's wording, since the `ab2` body measured 0.083 against 0.070. Left as they are: `[[gnu::noinline]]` on `append_growing` and a measurement with LTO, which the plan lists as a non-goal and `reserve`, its precedent, does without.
- **The final round's finding: `append`'s contract narrowed (user decision, 2026-11-23, "Narrow the contract").** Storing the terminator before `memcpy` broke a self-append the old contract allowed: a view that starts at the new end, such as `tail = s.as_str().slice(7, 10)` after `s.set_len(4)`, lost its first byte to the terminator (`"abcd\0ij"` where the old std gave `"abcdhij"`). The plan's rules covered only views of the bytes in use. The user kept the measured `ap7` bodies and narrowed the contract instead. The invariant: a view passed to `append` points into the string only within its bytes in use, `0` to `len() - 1`, and the append needs no growth, so its source ends before index `len()` and the terminator at `len() + text.len` never touches it. `append`'s comment says so, `as_str()`'s says a view is valid until the string shrinks too, and the page's bullet on views adds `append_growing` to the operations that invalidate them (final advisory A1) and says that `set_len` and `clear` end views of the bytes past the new length; CLAUDE.md's Strings bullet records the rule. The new `check_view_of_itself` pins the allowed case, a view ending at the last byte in use appended inline and on the heap; it passed at once on this library, since the change is to the contract, not the code, and the forbidden case is not tested.
- **The final round's other advisories.** A2: `check_append_growing` pins that `append_growing` grows even when the text fits, from capacity 40 to 87. A4: `char bytes[100];` in `check_rounding` has a comment. Left: A3, the warning on a literal of 23 bytes or more appended twice, which the known gap covers and whose fix is a non-goal; A5, the report's final blank line, which the original has and which the plan's 1,056-line check counts.
- **The follow-up round's advisories, fixed after it and not reviewed again.** `check_view_of_itself`'s comment says each view ends next to where the copy starts, not next to the terminator, which is `text.len` further on, and its `reserve(40)` has a comment; CLAUDE.md's Strings bullet gives the no-growth half of the rule too; the code and documentation commits' messages name the narrowed contract and the two tests.
