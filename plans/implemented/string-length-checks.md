---
depends-on: [std-release-checks]
---

# Checks in Every Build for `Builder::commit` and `String::set_len` — Implementation Plan

## Overview

`Builder::commit(n)` and `String::set_len(n)` tell a text how many bytes a caller wrote into its memory. Too large an `n` makes later calls read and write outside that memory. Today `commit` checks `n` in debug builds only, and `set_len` never does. After this plan both check it in every build, print the caller's line and abort.

The change is in [lib/std/string.cove](../lib/std/string.cove). Four lines of [lib/std/fmt.cove](../lib/std/fmt.cove) change so that formatting numbers costs nothing more. The doc comments of [lib/std/pool.cove](../lib/std/pool.cove) and [lib/std/mem/arena.cove](../lib/std/mem/arena.cove) gain the reason why their checks stay in debug builds.

**Budget (hard), net growth, lines added minus lines removed.** `lib/`: **20** code lines (estimate 17) and **95** with comments and blank lines (estimate 75). `src/`: **0**. `docs/api/` is generated and not counted. If a limit is passed, stop and report.

Line numbers are those of `feature/std-release-checks` at `a34b2a8d6`, on which this plan builds. Search by name.

---

## Architecture Decisions

The user decided on 2026-12-27 that both functions check in every build. The rest are choices of this plan.

### A twin takes the caller's line

The precedent is `BitSet::insert` and its twin `_insert` ([lib/std/bitset.cove:387](../lib/std/bitset.cove#L387)). A *twin* is a function named `_` plus the name, in the same impl, with the parameters `file` and `line` added last. Cove calls it in place of the function written, with the place of the call. So `_commit` and `_set_len` need no compiler change.

### The bounds

| Function | Aborts when | Why that is the limit |
|---|---|---|
| `commit(n)` | `n > _cap - _len` | `_cap` leaves out the byte kept for the null byte, which `data()` and `finish()` write |
| `set_len(len)` | `len > capacity()` | the null byte goes to index `len`, and the memory has `capacity() + 1` bytes, inline and on the heap |

| Text | Largest `n` that works |
|---|---|
| `Builder b = {}`, which has no block | `commit(0)` |
| a builder over an array of 16 bytes, empty | `commit(15)` |
| `String s = {}`, inline | `set_len(22)` |
| a `String` after `reserve(40)` | `set_len(40)` |

`commit` compares with the room there is, not with the number given to `spare`, which the builder does not keep. A larger `n` that is still within the room adds bytes nobody wrote, but reaches no memory outside the block. The doc comment says so.

`commit`'s subtraction cannot wrap, since `_len <= _cap` always holds. The check must subtract, not add: `_len + n` could wrap.

### One new failure function

`string::_room_failed` serves both. The messages:

```text
main.cove:9: 600 is above the room of the Builder, 512
main.cove:9: 23 is above the capacity of the String, 22
```

The existing functions do not fit: `slice::_index_failed` and `_range_failed` report an index or a range, and `_short_failed` says "has length … and needs at least …", while the number here is a capacity.

### std's number appends skip the check

`append_int`, `append_uint`, `append_double` and `append_float` write `self._len += format_int(out, value);` (and its likes) instead of calling `commit`. With the check, clang no longer inlines `append_int`, and a line built by eight appends takes 26% longer.[^inlining] With this change the machine code of these functions is the same as today.

This is safe. Each function gets there only with room for at least `BUFFER_SIZE` bytes, and the `format_` functions write and return at most `BUFFER_SIZE - 1`.

Every other call in `lib/` keeps the checked function: the three calls of `commit` for `printf`, and those of `set_len` in `string.cove`, `fs.cove` and `path.cove`. None got measurably slower. `clear()` compiles to the same instructions, since 0 is never above a capacity.

### What it costs

In ns for each call; `printf` and the line are one whole text.[^measured]

| Work | Today | Checked everywhere | This plan |
|---|---|---|---|
| `append_int` | 4.12 | 4.77 | 4.15 |
| `append_double` | 16.54 | 16.43 | 16.63 |
| `append_float` | 12.22 | 12.37 | 12.10 |
| a line by eight appends | 9.20 | 11.67 | 9.96, same instructions as today |
| the same line by `printf` | 28.93 | 29.40 | 29.80 |
| `printf("%04x")` | 23.89 | 23.78 | 24.02 |
| `spare(16)`, a 16-byte copy, `commit` | 0.73 | 0.79 | 0.79 |
| `String::from`, 5 to 12 bytes | 4.86 | 4.88 | 4.90 |
| `String::from`, 30 to 37 bytes | 10.53 | 10.03 | 10.53 |
| `clear` and `append` | 2.34 | 2.52, same instructions | 2.36, same instructions |
| a 16-byte copy and `set_len`, inline | 0.62 | 0.62 | 0.63 |
| the same on the heap | 1.42 | 1.83 | 1.63 |
| `path::normalize` | 8.49 | 8.65 | 8.64 |

Rows with the same instructions still differ by up to 8%, so a difference of that size means nothing. A caller's own `commit` or `set_len` costs up to about 0.4 ns more.

---

## Public API

No signature that a program calls changes. New in `string.cove`:

```cove
[[noreturn, gnu::cold]] void _room_failed(size_t n, size_t room, const char *of, const char *file, int line);

// impl String
inline void _set_len(size_t len, const char *file, int line);

// impl Builder
inline void _commit(size_t n, const char *file, int line);
```

---

## Implementation

```cove
[[noreturn, gnu::cold]] void _room_failed(size_t n, size_t room, const char *of, const char *file, int line) {
    fprintf(stderr, "%s:%d: %zu is above the %s, %zu\n", file, line, n, of, room);
    abort();
}

inline void set_len(size_t len) {
    self._set_len(len, "", 0);
}

inline void _set_len(size_t len, const char *file, int line) {
    if (len > self.capacity()) {
        _room_failed(len, self.capacity(), "capacity of the String", file, line);
    }

    // the body of today's set_len
}

inline void commit(size_t n) {
    self._commit(n, "", 0);
}

inline void _commit(size_t n, const char *file, int line) {
    if (n > self._cap - self._len) {
        _room_failed(n, self._cap - self._len, "room of the Builder", file, line);
    }

    self._len += n;
}
```

---

## Ordered Implementation Steps

Run only the targeted checks named here.

1. **Tests first.** Add the aborting tests of `## Expected Behaviour` to [string_test.cove](../tests/std/source/string_test.cove), directly after `a_composed_view_aborts_at_the_call` (line 609). Tests above that line name their own line numbers as text, so add nothing above it, imports included. Watch the new ones fail in a `--release` run.
2. **`string.cove`.** Import `std::libc::io { fprintf, stderr }` and `std::libc::stdlib { abort }`. Add `_room_failed` before `impl String`, and the two twins. Lay their doc comments out as `BitSet::_insert`'s and `bitset::_integer_failed`'s. `import std::libc::assert;` stays, since `spare` uses it. Change the public comments:
    - `set_len`: "Sets the length and writes the terminator, checked in every build." Its parameter: "the new length, at most `capacity()`; one above it prints the line of the call and aborts". `Cost:` gains a read of the capacity and a compare.
    - `commit`: its parameter becomes "the bytes written, at most what `spare` was asked for; more than the room after the text prints the line of the call and aborts, in every build". `Cost:` becomes "A subtract, a compare and an add."
3. **`fmt.cove`.** Change the four calls `self.commit(format_…(out, value));` to `self._len += format_…(out, value);`. Extend the comment at the top of `impl Builder` ([line 1216](../lib/std/fmt.cove#L1216)) with the reason: "The length is added without `commit`, whose check would keep these from being inlined: the room holds `BUFFER_SIZE` bytes, and a number takes fewer." Check: `grep -n 'commit(' lib/std/fmt.cove` finds three calls.
4. **Reasons in `pool.cove` and `mem/arena.cove`**, comments only, one sentence in each function's doc comment. No code changes there.

    | Function | Reason to give |
    |---|---|
    | `Pool::at` | a release build leaves the check out, since every step along a chain of handles would pay the compare, and a stale handle would pass it |
    | `Pool::remove` | as for `at` |
    | `Arena::at` | a release build leaves the check out, so that following a link stays one load |
    | `Arena::ref` | a release build leaves the checks out, as `at` does, so that making a link stays a subtract, a shift and an add |
    | `Arena::grow_top` | only debug builds record the latest allocation, which keeps a release build's `Arena` at three words |
    | `Arena::reset` | `m` is a mark of this arena; debug builds find one past its end at the next allocation, and a release build leaves that out, since every allocation would pay the compare |
    | `arena::Builder::push` | a release build leaves the check out, since every element would pay the compare |

    `Pool::at_mut` and `Arena::at_mut` already refer to `at`.
5. `make PROFILE=release`, then `make PROFILE=release api-docs`, then `## Verification`, items 1 to 3. Steps 1 to 5 are the code commits: one for steps 1 to 3, one for step 4, each with its `docs/api/`.
6. The documents, then `.agents/ssot/`, as `## Documentation Impact` lists them.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `lib/std/string.cove`, `lib/std/fmt.cove` |
| Modify (comments) | `lib/std/pool.cove`, `lib/std/mem/arena.cove` |
| Modify | `tests/std/source/string_test.cove` |
| Regenerate | `docs/api/` |
| Modify | `docs/std/string.md`, `docs/rationale/builders-and-writers.md`, `docs/build/projects.md`, `.agents/ssot/asserts.md`, `.agents/ssot/writers.md`, `.agents/ssot/strings.md` |

---

## Expected Behaviour

All rows are unit tests, run in debug, in release and under UBSan. Each message starts with the test file and the line of the call.

| Call | Today, in release | After |
|---|---|---|
| `s.set_len(23)` on `{}` | writes past the inline bytes | aborts: `23 is above the capacity of the String, 22` |
| `s.set_len(41)` after `reserve(40)` | writes past the block | aborts: `41 is above the capacity of the String, 40` |
| `b.commit(16)` on an empty builder over 16 bytes | later calls pass the array's end | aborts: `16 is above the room of the Builder, 15` |
| `b.commit(6)` on that builder with 10 bytes of text | the same | aborts: `6 is above the room of the Builder, 5` |
| `b.commit(1)` on `{}` | the length counts a byte at null | aborts: `1 is above the room of the Builder, 0` |
| `b.commit(SIZE_MAX)` with 1 byte of text | the length wraps to 0 | aborts, naming `SIZE_MAX` in decimal |
| `[[inline]] s.set_len(23);` | as the first row | aborts, naming that line |
| `s.set_len(22)` on `{}`, `s.set_len(40)` after `reserve(40)` | works | works, and `data()` ends in a null byte |
| `b.commit(15)` on the builder over 16 bytes, then `b.data()` | works | works, and the array's last byte is the null byte |
| `b.commit(0)` on `{}` | works | works |

`fmt_test.cove`'s tests of number appends in fixed buffers keep their results.

---

## Verification

1. `make test ONLY='std* api* fmt/std project/test_std* project/test_mocks project/test_vscode'`. The `std*` runs cover debug, `--release` and UBSan.
2. **Speed.** Build a program that calls `append_int` in a loop, in a project's release profile, against `lib/` before and after. `objdump -d` must show the same instructions in the calling function, apart from addresses. If it does not, stop and report.
3. The size: `git diff --numstat a34b2a8d6 -- lib src`, or the actual start point. For code lines, leave out blank and comment lines.
4. After the documents: `make test ONLY='docs/* site'`.
5. The full `make test` runs once, at the end of the chain. `make test-checked` is needed only if another branch of the stack changes `src/`.

---

## Documentation Impact

| File | Change |
|---|---|
| [docs/std/string.md:130](../docs/std/string.md#L130) | A new item after the one on `append`: `set_len` above `capacity()` prints the line of the call and aborts, in every build |
| [docs/std/string.md:220](../docs/std/string.md#L220) | `commit` of more than the room aborts likewise. It cannot tell bytes that nobody wrote, so commit only what was written |
| [docs/rationale/builders-and-writers.md](../docs/rationale/builders-and-writers.md) | Under Cost: `commit` is a compare and an add; the number appends add to the length without it, and why |
| [docs/build/projects.md:92](../docs/build/projects.md#L92) | Both join the list of what every build checks |
| [.agents/ssot/asserts.md](../.agents/ssot/asserts.md) | Under Decisions: the user's decision of 2026-12-27 on both functions. Under Plan choices: `commit` and `set_len` leave the list of what release leaves unchecked. `Pool` and `Arena` stay in it, each with the reason of step 4. The number appends of std::fmt are added, as safe by their own test of the room |
| [.agents/ssot/writers.md:11](../.agents/ssot/writers.md#L11), [.agents/ssot/strings.md:29](../.agents/ssot/strings.md#L29) | `commit` and `set_len` are checked in every build |

The spec, the tour, `docs/from-c/` and `docs/performance/` need no change. The builder rows there time the number appends, whose code stays the same.

---

## Potential Challenges

- **Plan [std-slice-parameters](std-slice-parameters.md) edits the same files.** In `string.cove` it changes `Builder::over`, removes `over_slice` and renames calls in examples. In `fmt.cove` it changes one example, `append_uint`'s. It touches neither `commit` nor `set_len`. Its test edits lie below line 609, so they do not move the new tests. Whichever comes second generates `docs/api/` again.
- **If that plan comes first,** the new tests write `Builder::over(local)`; otherwise `Builder::over_slice(local)`.
- **A mock** of `commit` no longer sees the number appends. No test in the repository mocks it.

---

## Critical Files

- [lib/std/bitset.cove:78](../lib/std/bitset.cove#L78): `_integer_failed`, `insert` and `_insert`, the ones to mirror.
- [tests/std/source/bitset_test.cove:473](../tests/std/source/bitset_test.cove#L473): tests that name the line of the call.
- [docs/conventions/functions-and-errors.md:42](../docs/conventions/functions-and-errors.md#L42): the rule on checks and `assert`.
- [docs/conventions/doc-comments.md](../docs/conventions/doc-comments.md) and [WRITING.md](../WRITING.md).

---

## Non-Goals

- **Checks in release builds for `Pool` and `Arena`.** They keep their debug checks.
- **`spare(0)`**, which stays a debug `assert`: it gives a null pointer, not an access outside memory.
- **Remembering what `spare` was asked for.** That needs another word in each `Builder`.
- **An unchecked `commit` or `set_len` for programs.** Nobody asked for one.

---

## Notes

[^inlining]: Seen in `objdump` output on 2026-12-27. In the row "a line by eight appends", the calling function shrank
    from 261 to 159 instructions, as `append_int` became a function of its own. The failure path makes `append_int`
    too large for clang to inline there. A new internal function that skips the check was considered. It would hold one
    addition, and std's modules already use each other's `_` names.

[^measured]: Ryzen 9 7900, clang 20.1.2, a project's release profile (`-O2`, link-time optimization), with a trial of this
    plan's code in a copy of `lib/`. Each figure is the lowest of eight runs in turn, pinned to core 9, each the best round
    of 1,000 calls in 0.25 s. Other work ran on the machine (load 6 to 8). The median run was at most 6% above the
    lowest. The first two columns come from one session and the last from a second one, whose own figures for today were
    within 6% of the first's. The trial also gave all the messages of `## Expected Behaviour` it was tried on: rows 1, 2, 5
    and 7, in a build with `NDEBUG`.

---

## Implementation Notes

- The decision under _The bounds_ says that `commit`'s doc comment tells of a count that is too large but fits, while step 2's
  wording for the parameter does not. The comment's description has a sentence of its own for it.
- The rationale gives the cost of the check in `append_int` as "about a quarter longer", not in nanoseconds, since the
  plan's figures were measured on a loaded machine.
- Verification 2: a program's loops over `append_int` and `append_uint`, its calls of `append_double` and
  `append_float` and a line of eight appends have the same instructions, addresses apart, against `lib/` of
  `a34b2a8d6` and of this branch.
- Net growth of `lib/`: 17 code lines and 66 in all, of 20 and 95.
- Step 3's comment in `fmt.cove` says that the check would keep "these" from being inlined, which holds for
  `append_int` only. The comment names it, and says that all four add the length alike.
- `docs/std/fmt.md`, which the plan does not list, said that numbers are written through `spare` and `commit`. It now
  names `spare` alone.
