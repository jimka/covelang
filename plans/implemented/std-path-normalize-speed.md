---
depends-on: [std-os]
---

# Faster `path::normalize` — Implementation Plan

## Overview

`path::normalize` ([lib/std/path.cove:363](lib/std/path.cove#L363)) misses the target that plan std-path-and-fs set for it, "at or below" Zig's time, in `make bench-compare`. At the default flags it takes 392.57 ns for the 8 paths against 293.40 ns for Zig's `fs.path.resolveAllocPosix` (ratio 0.747) ([docs/performance/results.md:110](docs/performance/results.md#L110)). This plan rewrites the internal `path::_normalize_onto` ([lib/std/path.cove:317](lib/std/path.cove#L317)), which `normalize`, `fs::absolute` and `fs::canonical` share. It becomes a port of the loop of Go's `path.Clean`. The loop writes bytes straight into the `String`'s block, reserved once, instead of calling `join` and `String` methods for each component. The API, every result and the one exact allocation stay as they are.

In the prototype, inside `bench/compare` itself, the row went from 399 ns to 240–248 ns against Zig's 296–310 ns, a ratio of 1.23 to 1.26. At `-O3` it went to 1.36, and at `x86-64-v3` to 1.7 ([Addendum: Measurements](#addendum-measurements)). The change is portable code with no target files.

**This plan is written against commit `8cb0dd13`**, the tip of `feature/std-os`, which holds `std::path`. Every line number below is that commit's.

**Budget: 45 lines of code added to `lib/std/path.cove`**, net, counted by the formula in `## Verification`: lines that are not blank and not comment-only, closing-brace lines included. The prototype adds 58 and removes 17, a net of 41. With doc comments and blank lines the file grows by about 80 lines, from 380 to 460. Tests and documents are outside the budget.

---

## Decisions Made by the User (2026-12-15)

- **A follow-up plan** profiles `path::normalize`'s scan against Zig's and closes the gap at the default flags.
- **Success:** the `bench-compare` ratio against Zig is at or above 1.0 at the default flags, within the run's spread, and no worse at `x86-64-v3`.
- **Unchanged:** the API and every result. `tests/std`'s `path_test` and the benchmark's same-answer test still pass.
- **Portable code is preferred.** SIMD target files only if the measurement shows the scan needs them.

---

## Architecture Decisions

### The time went into one `String` call chain per component

The measurement found the cost in the shape of today's loop. The input bytes are not the problem, nor the allocation.[^where-time-went] For each component, `_normalize_onto` calls `next_component`, `out.as_str()`, `Str::equals` and `join`. Then `join` calls `String::len`, `String::data`, `append_byte` and `append`. Each of those tests the heap bit and the capacity and stores a terminator, and `append` calls `memcpy`. A `..` adds a call of `memrchr`.

Zig's loop also goes byte by byte and also allocates once per path. It is faster because it appends to a plain array.

So the fix is a loop that works on the reserved bytes directly. Searching with `memchr` was measured and is slower.[^not-memchr] Bounds checks cost nothing here: `Str::slice` has none ([lib/std/string.cove:165](lib/std/string.cove#L165)). Nothing needs SIMD, so no target file is added.[^no-simd]

### `_normalize_onto` ports the loop of Go's `path.Clean`

The new loop is the loop of Go's `path.Clean` (`src/path/path.go`). It reads the path with an index `r` and writes the result at an index `w`. A byte position `fixed` marks the part of the result that a `..` cannot remove. That part is the `/` of an absolute path, or the leading `..` components of a relative one. The rules are the ones `normalize` already applies (std-path-and-fs, "`normalize` is Go's `path.Clean`"), so every result stays the same.[^go-port]

| Before `path` (`out`) | `path` | Result | Why |
| --- | --- | --- | --- |
| `""` | `"a/./b//c/"` | `"a/b/c"` | `.` and empty components are skipped |
| `""` | `"a/../.."` | `".."` | the first `..` takes `a` off; the second finds nothing to take off and is written |
| `"../a"` | `"../.."` | `"../.."` | `fixed` is 2, so `a` comes off, then `..` is written |
| `"/home/u"` | `"../../.."` | `"/"` | `fixed` is 1; a `..` at the root is dropped |
| `"/home/u"` | `"/x/./y"` | `"/x/y"` | an absolute `path` restarts `out` at `"/"` |

The work is split three ways, as the conventions' Functions section asks.

- `_normalize_onto` reserves the bytes and writes the leading `/` of an absolute path.
- The static `fixed_prefix` finds `fixed`.
- The static `clean_onto` holds Go's loop, with Go's boundaries and a doc comment that names Go's function, as std's ports of ipnsort do ([lib/std/sort.cove:73](lib/std/sort.cove#L73)).

Writing into the block through `data_mut()`, then calling `set_len` once, follows `fs::read_rest` ([lib/std/fs.cove:351](lib/std/fs.cove#L351)).

### One `reserve` up front, of the most the result can take

`_normalize_onto` reserves `path.len` bytes when `out` is empty or `path` is absolute. Otherwise it reserves `out`'s length, plus 1 for the `/`, plus `path.len`. Normalizing only shortens `path`, so the loop never needs more. It writes with no capacity test.

`normalize` already reserved `path.len`, so this `reserve` returns at its first compare. `fs::normalized_under` ([lib/std/fs.cove:745](lib/std/fs.cove#L745)) already reserved `dir.len + 1 + rest.len`, so it returns there too.[^reserve-bound]

A failed `reserve` now leaves `out` unchanged. Today the components appended so far are kept. Both callers free `out` on failure, so they behave the same, and the doc comment says the new rule.

### `out` keeps its whole contract, a relative `out` included

`fixed_prefix` also handles a relative `out` that starts with `..` components, although no caller in std passes one today. The doc comment promises "a normalized path, or empty", and the result stays exact for every such `out`.[^fixed-prefix]

---

## Public API

None changes. `_normalize_onto` keeps its signature. Only its doc comment's `Returns` and `Cost` lines change (step 1).

```cove
Error _normalize_onto(String *out, Str path);    // internal: normalize and std::fs call it
(String, Error) normalize(Str path, const Allocator *alloc = nullptr);
```

---

## Internal Structure

The three functions replace today's `_normalize_onto` ([lib/std/path.cove:302-345](lib/std/path.cove#L302), its doc comment included), in this order: `fixed_prefix`, `clean_onto`, `_normalize_onto`. This is the prototype's code, measured and checked as the Addendum says.

```cove
static size_t fixed_prefix(Str done) {
    if (is_absolute(done)) {
        return 1;
    }

    size_t next = 0;    // where the next component would start

    while (next + 2 <= done.len && done.data[next] == '.' && done.data[next + 1] == '.' &&
           (next + 2 == done.len || done.data[next + 2] == '/')) {
        next += 3;
    }

    return next == 0 ? 0 : next - 1;
}

static inline size_t clean_onto(char *p, size_t len, size_t fixed, Str path) {
    const char *s = path.data;
    size_t n = path.len;
    size_t r = 0;
    size_t w = len;
    bool rooted = fixed == 1;    // only an absolute path fixes one byte; a ".." fixes two or more
    size_t start = rooted ? 1 : 0;    // where a component goes with no '/' before it

    while (r < n) {
        if (s[r] == '/') {
            r++;
        } else if (s[r] == '.' && (r + 1 == n || s[r + 1] == '/')) {
            r++;
        } else if (s[r] == '.' && s[r + 1] == '.' && (r + 2 == n || s[r + 2] == '/')) {
            r += 2;

            if (w > fixed) {
                w--;

                while (w > fixed && p[w] != '/') {
                    w--;
                }
            } else if (!rooted) {
                if (w != 0) {
                    p[w++] = '/';
                }

                p[w++] = '.';
                p[w++] = '.';
                fixed = w;
            }
        } else {
            if (w != start) {
                p[w++] = '/';
            }

            while (r < n && s[r] != '/') {
                p[w++] = s[r++];
            }
        }
    }

    return w;
}

Error _normalize_onto(String *out, Str path) {
    size_t len = is_absolute(path) ? 0 : out.len();
    Error e = out.reserve(len == 0 ? path.len : len + 1 + path.len);    // normalizing only shortens path

    if (e.failed()) {
        return e;
    }

    char *p = out.data_mut();

    if (is_absolute(path)) {
        p[0] = '/';
        len = 1;
    }

    out.set_len(clean_onto(p, len, fixed_prefix((Str){ p, len }), path));

    return (Error){};
}
```

Points the code relies on:

- **`s[r + 1]` in the third branch is in range.** That branch runs only when `s[r]` is `.` and the second branch did not take it, so `r + 1 < n`.
- **`fixed_prefix` of `"../../a"` is 5,** the end of `"../.."`. Of `".."` it is 2, of `"..a"` and `"a/b"` it is 0, and of `"/x"` it is 1.
- **A `..` that removes a component** steps `w` back to the last `/` past `fixed`, or to `fixed` itself. With `"a/b"` it gives `"a"`. With `"a"` it gives `""`, and `normalize` turns that into `"."`. With `"/a"` it gives `"/"`.
- **`next_component` stays.** `strip_prefix` still walks with it ([lib/std/path.cove:238](lib/std/path.cove#L238)). `join` stays public, and `_normalize_onto` no longer calls it.

---

## Ordered Implementation Steps

The prototype is in `/tmp/claude-1000/s/913502019772/scratchpad/nb/prototype/`: `path.cove`, the whole new file; `path.diff`, its diff against `8cb0dd13`; and `diff_test.cove`, `oldp.cove` and `cases_test.cove`, step 3's checks. That is scratch space and may be gone. The snippets in this plan are complete without it.

1. **`lib/std/path.cove`.** Replace lines 302-345, the doc comment and body of `_normalize_onto`, with the three functions of `## Internal Structure`, each preceded by its doc comment below. Keep the sectioned layout (`docs/conventions.md`, Doc comments).
    - `fixed_prefix`:

        ```text
        The bytes at the start of a normalized path that a `..` appended to it cannot remove: the `/` of an absolute path,
        else its leading `..` components and the `/` between them, `"../.."` of `"../../a"`.

        Parameters:
        - `done`: a normalized path, or empty.

        Returns:
        - `size_t`: their length; 0 for an empty path or one that starts with a name.

        Cost:
        A compare per byte of the leading `..` components.
        ```

    - `clean_onto`:

        ```text
        Writes a path's components after the first `len` bytes of `p`, by the loop of Go's `path.Clean`: repeated `/` and
        `.` components are skipped, a `..` takes the last component back off past `fixed`, or is written where nothing
        can be taken off and the path is relative.

        Parameters:
        - `p`: a normalized path's bytes, with room for `len + 1 + path.len`.
        - `len`: the bytes of `p` in use; `"/"` or empty when `path` is absolute.
        - `fixed`: the bytes of `p` that a `..` cannot remove, as `fixed_prefix` gives them.
        - `path`: the path to write; it must not view `p`'s bytes.

        Returns:
        - `size_t`: the bytes of `p` in use after.

        Cost:
        A pass over `path`'s bytes, storing each byte kept, and a pass back over the bytes a `..` takes off.
        ```

    - `_normalize_onto`: keep today's description and `Parameters` ([lines 303-310](lib/std/path.cove#L303)). Its `Returns` line becomes "- `Error`: `OUT_OF_MEMORY` when `out` must grow and cannot, with `out` unchanged; or success." Its `Cost` line becomes "A `String::reserve` of `out`'s length, a `/` and `path`'s length, then a pass over `path`'s bytes."
    - `normalize`'s doc comment and body stay. Its cost, "A pass over `path`, and one exact allocation of its length past 22 bytes", still holds.
    - Check: `grep -n 'join(out, component)\|rfind_byte' lib/std/path.cove` shows only `file_name`'s, `parent`'s and `extension`'s `rfind_byte` calls. `python3 tools/style_check.py lib/std/path.cove` prints nothing. `python3 tools/docs/gen_api.py --doc-format build/release/cove std::path` prints nothing, after `make PROFILE=release`.
2. **`tests/std/source/path_test.cove`.** Add the cases of `## Expected Behaviour`:
    - Append its eleven new `normalize` rows to the `cases` table of `normalize_cleans_as_go_does` ([line 63](tests/std/source/path_test.cove#L63)).
    - After `normalize_without_memory_returns_an_empty_string` (it ends at [line 90](tests/std/source/path_test.cove#L90)), add a struct `Appended { Str out; Str path; Str result; }`, with the doc comment "A normalized path, a path appended to it and what `_normalize_onto` makes of them.", and two tests.
    - `normalize_onto_appends_to_a_normalized_path` builds each `out` with `String::from`, calls `path::_normalize_onto(&out, cases[i].path)`, checks `test::succeeded` and the text with `test::checkf`, as `normalize_cleans_as_go_does` does, and frees `out`.
    - `normalize_onto_without_memory_leaves_the_path_unchanged` follows `join_without_memory_leaves_the_path_unchanged` ([line 118](tests/std/source/path_test.cove#L118)).
    - Change the file's top comment ([lines 5-6](tests/std/source/path_test.cove#L5)) to end "… normalized as Go's path.Clean does, with no system call. Each table is one of the plans' (std-path-and-fs, std-path-normalize-speed)."
    - Check: in `tests/std`, `cove test --filter path_test` passes, then `cove test --release --cflag -UNDEBUG --filter path_test`. Also run both once on a copy of `lib/` without step 1 (`COVE_HOME=<that copy>`). The new tests pin today's results, so they pass before and after.
3. **Check against today's code once.** In a scratch project outside the repository, copy today's `next_component`, `join` and `_normalize_onto` from commit `8cb0dd13` into a module, renamed. Compare the result of each with the new `path::_normalize_onto` for every string of 0 to 8 bytes over `a`, `.` and `/` (9,841 paths). Append each onto each of these `out`s: `""`, `"/"`, `"/a"`, `"/a/b"`, `".."`, `"../.."`, `"../a"`, `"../../a/a"`, `"a"`, `"a/a"`, `"aa/a"`. Every pair must give the same text. The prototype's `diff_test.cove` and `oldp.cove` are this check. It passed on the prototype. Record that it passed in `## Implementation Notes`, and commit nothing from it.
4. **Measure the row.** In `bench/compare`, build the default archives as `run.py` does, then run the one benchmark:

    ```sh
    python3 -c 'import run, sys; run.build_foreign(run.FlagSet("default", [], "", "baseline"), sys.argv[1])' "$(llvm-config-20 --bindir)/clang++"
    cove test --release --filter file_system_works_alike
    cove test --bench --filter normalizes_paths
    ```

    Run with `ZIG=/opt/zig/build/stage3/bin/zig` in the environment of the first command, `PKG_CONFIG_PATH` naming a `build/simdutf/lib/pkgconfig`, and `cove` the worktree's `build/release/cove`. The Zig ratio should be near 1.25. Below 1.0, stop and report: do not tune further without the user.
5. **The full comparison.** Run `make PROFILE=release bench-compare ZIG=/opt/zig/build/stage3/bin/zig > results.md` alone on a quiet machine, about 40 minutes (`docs/performance.md`, Running it). Use the session's heavy-work lock if one is in use. Its same-answer tests must pass. In `docs/performance/results.md`, replace only the two `path::normalize, 8 paths` rows of each table ([lines 109-110](docs/performance/results.md#L109) and [lines 370-371](docs/performance/results.md#L370)) with the new run's, as printed. The rest of the page stays, as plan std-path-and-fs did for its rows. Record every figure of the four rows in `## Implementation Notes`, and say in the commit message that the rows come from a run of their own.
6. **Documents.** Make the changes of `## Documentation Impact`, `make api-docs` among them.
7. **Build and test.** `make`, `make lint`, then `make test` through the guarded wrapper (the user's guarded-test rule), never two heavy runs at once.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/path.cove` |
| Modify | `tests/std/source/path_test.cove` |
| Modify | `docs/performance/results.md` |
| Modify | `docs/api/std/path.md` (written by `make api-docs`) |
| Modify | `.agents/ssot/paths-and-files.md` |
| Modify | `ROADMAP.md` |

---

## Expected Behaviour

All of these are unit tests in `tests/std/source/path_test.cove` and pass with today's code and with the new code. Each expected result follows Go's `path.Clean`, the rule `normalize` documents.

**`normalize`, new rows of `normalize_cleans_as_go_does`:**

| `path` | Result | What it pins |
| --- | --- | --- |
| `".."` | `".."` | a lone `..` of a relative path is kept |
| `"/"` | `"/"` | the root alone |
| `"//"` | `"/"` | repeated `/` at the root |
| `"/.."` | `"/"` | a `..` at the root is dropped |
| `"a/b/../../.."` | `".."` | two components taken off, then a `..` kept |
| `".a/..b/c.."` | `".a/..b/c.."` | names that start or end with dots are names |
| `"..."` | `"..."` | three dots are a name |
| `"/a/b/c/../../d"` | `"/a/d"` | two components taken off an absolute path |
| `"abc/./../def"` | `"def"` | `.` skipped, then a `..` takes the whole first component off |
| `"/home/user/project/source/../build/cache/x.cove.h"` | `"/home/user/project/build/cache/x.cove.h"` | a result past 22 bytes, in a heap block |
| `"lib//std/./string/search.x86_64.cove"` | `"lib/std/string/search.x86_64.cove"` | the benchmark's shapes |

**`_normalize_onto`, `normalize_onto_appends_to_a_normalized_path`:**

| `out` | `path` | Result |
| --- | --- | --- |
| `"/home/u"` | `"a/../b"` | `"/home/u/b"` |
| `"/home/u"` | `"../../.."` | `"/"` |
| `"/"` | `"a"` | `"/a"` |
| `"/home/u"` | `"/x/./y"` | `"/x/y"` |
| `".."` | `"../a"` | `"../../a"` |
| `"../a"` | `"../.."` | `"../.."` |
| `"a/b"` | `".."` | `"a"` |
| `"a"` | `".."` | `""` |
| `""` | `""` | `""` |
| `"/home/user/project"` | `"source/../build/cache/x.cove.h"` | `"/home/user/project/build/cache/x.cove.h"` |

**Without memory, `normalize_onto_without_memory_leaves_the_path_unchanged`:** a `String::make(&mem::failing)` holding `"/a"` (from `path::join`, which stays inline), then `path::_normalize_onto(&out, "bcdefghijklmnopqrstuvwxyz")` (25 bytes, so 28 do not fit inline). The result is `OUT_OF_MEMORY` in `error::STD`, and `out` is still `"/a"`.

**Unchanged, already tested:** the eight rows of `normalize_cleans_as_go_does`; `normalize_without_memory_returns_an_empty_string` (an empty `String`, capacity 22, `OUT_OF_MEMORY`); `fs_test`'s `absolute` and `canonical` tests, which reach `_normalize_onto` through `normalized_under`; and `bench/compare`'s `file_system_works_alike`, 207 bytes of results per iteration on every side.

**Manual (steps 4 and 5):** the Zig ratio at or above 1.0 at the default flags within the run's spread, and at `x86-64-v3` at or above today's 0.944.

---

## Verification

- `make` and `make lint` pass.
- **Size.** Count the lines of `lib/std/path.cove` that are not blank and not comment-only, before and after: `grep -cvE '^\s*(//|/\*|\*|$)' lib/std/path.cove`. It is 134 at `8cb0dd13`. The difference is at most 45.
- In `tests/std`, `cove test --filter path_test` and `cove test --filter fs_test` pass in debug and with `--release --cflag -UNDEBUG`. The new tests also pass on a `lib/` without step 1.
- Step 3's comparison with today's code finds no difference.
- `python3 tools/style_check.py lib/std/path.cove` prints nothing. `python3 tools/docs/gen_api.py --doc-format build/release/cove std::path` prints nothing.
- `make api-docs`, then `python3 tools/docs/gen_api.py --check build/release/cove` finds `docs/api/` current.
- `make test` passes, through the guard. Its UBSan run of `tests/std` checks the index arithmetic, and its AArch64 and RISC-V 64 runs under QEMU check the loop there.
- `make bench-compare` (step 5): the `fs.path.resolveAllocPosix (Zig)` row's ratio is at or above 1.0 at the default flags, within the spread. At `x86-64-v3` it is at or above 0.944. The `lexically_normal (C++)` row's ratio does not fall.
- `make docs` builds with `--strict`.

---

## Documentation Impact

- **`docs/api/std/path.md`**, rewritten by `make api-docs`: `normalize`'s source link moves from line 363. `_normalize_onto`, `fixed_prefix` and `clean_onto` are not listed: the first is an `_` name, the others are `static`.
- **`docs/performance/results.md`**: the four `path::normalize` rows, step 5.
- **`.agents/ssot/paths-and-files.md`**:
    - In `## Decisions`, after the paragraph "For tier 2's file system (user decisions, 2026-12-15) …", add: "`path::normalize` gets a follow-up plan, `plans/implemented/std-path-normalize-speed.md`, that profiles its scan against Zig's `fs.path.resolveAllocPosix` and closes the gap at the default flags: the ratio at or above 1.0 there, no worse at `x86-64-v3`, the API and results unchanged, portable code preferred (user decision, 2026-12-15)."
    - In `## Plan choices`, after the std-path-and-fs paragraph, add: "Plan choices of `plans/implemented/std-path-normalize-speed.md` (2026-12-15), not the user's and open to change: `_normalize_onto` reserves the most its result can take (`path.len` onto an empty `out` or for an absolute `path`, else `out`'s length, a `/` and `path.len`) and writes into the block by the loop of Go's `path.Clean`, in the static `clean_onto`, with `fixed_prefix` giving the bytes a `..` cannot remove; a failure leaves `out` unchanged; no `memchr` (measured slower on components of a few bytes) and no target files."
- **`ROADMAP.md`, the `std::fs`, `std::path` row ([line 107](ROADMAP.md#L107))**: after "(`plans/implemented/std-path-and-fs.md`)", add "; `path::normalize` faster than Zig's `resolveAllocPosix` by the loop of Go's `path.Clean` (`plans/implemented/std-path-normalize-speed.md`)".

`docs/std/path.md` stays: its rules, its table and "allocates once" still hold. There is no spec, tour, `from-c.md`, rationale or README change, since no language rule, public signature or feature moves. Plan std-path-and-fs's Implementation Notes keep their record of the miss.

---

## Potential Challenges

- **Re-reserving in `normalize`.** Reserving `len + 1 + path.len` with `len == 0` would ask for one byte more than `normalize` reserved. That means a second allocation, or a 22-byte result moved to the heap. Keep the `len == 0 ? path.len : …` form.
- **`p` must be read after `reserve`.** `data_mut()` changes when the string leaves its inline bytes, so take `p` only after the `reserve` succeeds, as the snippet does.
- **Aliasing.** `path` must not view `out`'s bytes. The doc comment already says so, and both callers pass separate buffers.
- **Noisy timings on WSL2.** If step 4's ratio sits near 1.0, run it twice before deciding. Step 5's run gives the published figures.

---

## Critical Files

- [lib/std/path.cove:40-72](lib/std/path.cove#L40): `next_component`, which `strip_prefix` keeps.
- [lib/std/path.cove:257-380](lib/std/path.cove#L257): `join`, `_normalize_onto` and `normalize`.
- [lib/std/string.cove:559-660](lib/std/string.cove#L559): `String::data_mut`, `reserve` and `set_len`.
- [lib/std/fs.cove:351](lib/std/fs.cove#L351): `read_rest`, the precedent for writing into a reserved `String` and calling `set_len` once.
- [lib/std/fs.cove:745](lib/std/fs.cove#L745): `normalized_under`, the other caller.
- [lib/std/sort.cove:73](lib/std/sort.cove#L73): how a port names its source in a doc comment.
- [tests/std/source/path_test.cove:56-133](tests/std/source/path_test.cove#L56): the tests this plan extends.
- [bench/compare/source/fs_test.cove:31-44](bench/compare/source/fs_test.cove#L31), [line 212](bench/compare/source/fs_test.cove#L212) and [line 246](bench/compare/source/fs_test.cove#L246): the benchmark's paths, loop and comparison.
- `/opt/zig/build/stage3/lib/zig/std/fs/path.zig:1172-1249`: Zig 0.17.1's `resolveAllocPosix` and `resolveAppendPosix`, the contender.
- [docs/conventions.md](docs/conventions.md), Functions and Doc comments.

---

## Non-Goals

- **The cost of returning a `String`.** `perf` shows a stall when the caller reads the `String` that `normalize` returns. Clang copies the value in 2-, 4- and 1-byte pieces, and the caller then loads 8 bytes. That copy belongs to every function returning a `String` by value. Fixing it is a change to `String` or to how multiple return values are lowered, for a plan of its own.[^stlf]
- **`String::reserve`'s allocation path.** Eight `reserve`s and `free`s cost 76 ns against 47 ns for `malloc` and `free` (a `noinline` `list::_grow`, a call through `Allocator`, a one-byte `memcpy`). That cost belongs to every `String`, the gap closes without touching it, and it is left as is.
- **SIMD target files.** The portable loop meets the target at both flag sets.[^no-simd]
- **`strip_prefix`.** It keeps `next_component`. No benchmark covers it.

---

## Addendum: Measurements

The figures are ns per 8 paths, std::bench's median ± half the interquartile range, on the AMD Ryzen 9 7900 of `docs/performance/results.md`. Every run used clang 20 and cove release builds of `feature/std-os`, with `COVE_HOME` pointing at a copy of `lib/` with or without the change.

**In `bench/compare`** (a copy, archives built by `run.py`'s `build_foreign`; `cove test --bench --filter normalizes_paths`):

| Flags | std before | Zig | Ratio | std after | Zig | Ratio |
| --- | --- | --- | --- | --- | --- | --- |
| default | 402.82 ±1.4% | 304.30 ±0.7% | 0.755 | 247.67 ±2.2%, 240.34 ±1.5% | 309.62 ±2.7%, 296.14 ±1.5% | 1.25, 1.23 |
| `-O3` (`run.o3_project()`) | 407.46 ±1.2% | 307.50 ±1.5% | 0.755 | 221.41 ±0.8% | 302.11 ±0.8% | 1.36 |
| `x86-64-v3` | 394.60 ±1.5% | 381.27 ±2.4% | 0.966 | 254.00 ±1.8% | 432.16 ±5.5% | 1.7 |

Against C++'s `lexically_normal`, the ratio went from 6.34 to 10.2 at the default flags. The x86-64-v3 and `-O3` "after" figures are of the first prototype, the same loop inlined into `_normalize_onto`. The default "after" figures are of the final three-function shape. No clang 22 cove was built for the prototype, so step 5 gives the first clang 22 figures.

**In a scratch project** (the same 8 paths, `std::bench`):

| Loop | ns per 8 paths |
| --- | --- |
| `path::normalize` today | 356–370 |
| Zig `resolveAllocPosix` | 290–313 |
| Zig `resolveAppendPosix` into one reused list (no allocation) | 217–233 |
| Go's loop, the prototype | 245–265 |
| a `memchr` per component, a `memcpy` per component | 338 |
| 8 `malloc` and `free` pairs | 47 |
| 8 `String::make`, `reserve(len)` and `free` | 76 |

**`perf stat`** over 160 million calls: today's `normalize` runs 855 instructions per call, the prototype about 680 with its allocation, and Zig's about 784. Today's profile spends 5.8% in `__memrchr_evex` and 5.1% in `memmove`, one call per `..` and one per component, beside the inlined `String` calls.

**Equality with today's code:** step 3's comparison, 9,841 paths onto 11 `out`s, found no difference on the prototype.

---

## Notes

[^where-time-went]: From the Addendum. Zig's loop without its allocation takes 217–233 ns, so Zig's time is almost all scan, while 8 `malloc`/`free` pairs take 47 ns. `normalize`'s 356–370 ns therefore holds about 290 ns of scan against Zig's 230. Both allocate once per path; std's allocation through `String::reserve` costs about 3.6 ns more per path than `malloc` (76 against 47 ns for 8), which is not where the gap is. `perf stat` counts 855 instructions per call against Zig's 784, and the per-component `String` calls make up the difference: each tests the heap bit and the capacity and stores a terminator, `memmove` and `memrchr` are real calls, and `out.as_str()` and `Str::equals` run once per component.

[^not-memchr]: Path components are a few bytes long, 4 on average in the benchmark's paths. A `memchr` call and a `memcpy` call per component cost more than the bytes they save: 338 ns against 259 ns for the byte loop in the same scratch run. glibc's `memchr` pays off on long runs, not here.

[^no-simd]: `.agents/ssot/simd-in-std.md` asks for parity with the fastest common implementations, and for SIMD target files only where they help. The portable loop is 1.23–1.36 times as fast as Zig at the default flags and 1.7 times at `x86-64-v3`, so the scan does not need vectors. A 16-byte compare to find each `/` would help only components longer than the ones measured.

[^go-port]: Go's `path.Clean` (Rob Pike's "Lexical File Names in Plan 9") reads with `r`, writes with `w` into a lazily copied buffer, and keeps `dotdot`, the index a `..` cannot back up past; `fixed` is `dotdot`. Go copies only when the output first differs from the input; here the output is always a separate block, so every kept byte is stored, which costs a store per byte and keeps the loop simple. Go's rules are the ones std-path-and-fs chose for `normalize`, so the port changes no result, as step 3 checks.

[^reserve-bound]: The result onto an empty `out` is never longer than `path`. Onto a non-empty `out`, at most one `/` is added, before the first component, and every later byte comes from `path`. A `..` that cannot be removed is written as `/..` in place of `path`'s own `/..`, or as `..` plus one `/` for the first. Reserving `path.len + 1` onto an empty `out` would make `normalize`'s exact reservation one byte short. A 22-byte result would then leave its inline bytes, and a longer one would grow its block a second time.

[^fixed-prefix]: Today's code reads `out` as a string, so `"../a"` followed by `".."` gives `".."`, and `".."` followed by `".."` gives `"../.."`. The new loop needs the same answer from a byte position. `fixed_prefix` computes it once, in a pass over `out`'s leading `..` components. For `std::fs`'s absolute directories it returns 1 after one compare. Dropping the relative case would save about eight lines, but it would make `_normalize_onto` wrong for inputs its doc comment allows.

[^stlf]: `perf record` on the AMD event `ls_bad_status2.stli_other` (a load that cannot take its bytes from an older store) puts most of those events at the caller's first 8-byte load of the returned `String`'s `_ptr`. The copy before it was stored in 2-, 4- and 2-byte pieces, because clang splits `String`'s union by the inline layout's byte stores (`_small`, `_tag`). They occur about 9 times per call, with today's code and with the prototype. A first look at `String::reserve`'s `self._alloc |= 1`, which clang turns into a one-byte `orb` before 8-byte loads of `_alloc`, removed the `orb` but not the events. This is a property of `String` values and of the lowering of `(String, Error)`, not of the scan.

---

## Implementation Notes

- **Size.** `grep -cvE '^\s*(//|/\*|\*|$)' lib/std/path.cove` is 175 after, 134 before: 41 lines of code net, within the budget of 45. The code is the plan's `## Internal Structure` as written.
- **Tests before and after (step 2).** The eleven new `normalize` rows and `normalize_onto_appends_to_a_normalized_path` pass in `tests/std` with `cove test --filter path_test`, debug and `--release --cflag -UNDEBUG`, both on a copy of `lib/` at `8cb0dd13` (`COVE_HOME` set to it; its generated `std__path.c` checked to hold no `clean_onto`) and on the new code. `fs_test` passes in both builds with the new code.
- **Comparison with today's code (step 3).** In a scratch project outside the repository, `oldp.cove` (today's `next_component`, `join` and `_normalize_onto`, renamed, compared line by line with `8cb0dd13`) against the new `path::_normalize_onto`: every string of 0 to 8 bytes over `a`, `.` and `/` (9,841 paths) appended onto each of the plan's 11 `out`s gives the same text, in debug and in `--release --cflag -UNDEBUG`. Nothing from it is committed.
- **`tests/std/source/path_test.cove` and `tools/style_check.py`.** The checker, which `make test` runs over `lib/` only, reports `multi-line-blank` at the new `checkf` call of `normalize_onto_appends_to_a_normalized_path`, as it does at the three existing `checkf` calls of the file's other table tests; the new test follows them.
- **Measurement (steps 4 and 5).** Measured in one run with every variant of `make bench-compare` (std at `-O2`, at `-O3`, compiled by clang 22, and the contenders), but only the `normalizes_paths` benchmark and the `file_system_works_alike` same-answer test: a scratch script imports `bench/compare/run.py` and runs its `main()` with `--filter` added to each `cove test`, under the session's heavy-work lock, so no other heavy job ran beside it. The same-answer test passed in every variant. Step 4's separate run was not made, since this run gives its figure. The four rows of `docs/performance/results.md` are this run's, as printed; the rest of the page is the full run of 2026-12-10. Figures in ns per 8 paths (std, std -O3, std clang 22, contender; ratios):
    - default, `lexically_normal (C++)`: 231.21 ±0.5%, 196.34 ±0.5%, 208.82 ±0.7%, 2388.62 ±0.3%; 10.3, 12.2, 11.5 (before: 6.55, 6.47, 6.06).
    - default, `fs.path.resolveAllocPosix (Zig)`: 231.44 ±0.5%, 196.42 ±1.2%, 208.40 ±0.6%, 283.81 ±1.2%; **1.23**, 1.45, 1.45 (before: 0.747, 0.765, 0.738). The target, at or above 1.0, is met.
    - x86-64-v3, `lexically_normal (C++)`: 232.36 ±0.2%, 201.49 ±1.8%, 200.13 ±0.6%, 2388.98 ±0.2%; 10.3, 12, 11.9 (before: 6.11, 6.35, 5.98).
    - x86-64-v3, `fs.path.resolveAllocPosix (Zig)`: 233.52 ±1.9%, 195.99 ±1.4%, 202.53 ±0.7%, 392.35 ±0.4%; **1.68**, 1.87, 1.86 (before: 0.944, 1.05, 1.02). At or above 0.944, as required.
- **Audit round 1, fix 1: `clean_onto`'s Parameters.** The plan's doc text promised `p` room for `len + 1 + path.len` and allowed an empty `len` for an absolute `path`; `_normalize_onto` reserves only `path.len` when `len` is 0 or `path` is absolute, and an empty `len` there would write a relative result. Invariant restored: the doc comment states exactly what its one caller provides (room for `path.len` bytes when `len` is 0 or `path` is absolute, else `len + 1 + path.len`; `len` is 1, the `/`, for an absolute `path`). Only the comment changed; the code and its one caller already met it.
- **Audit round 1, fix 2: the without-memory test (deviation from `## Expected Behaviour`).** The plan's path, `"bcdefghijklmnopqrstuvwxyz"`, is one component, so today's code also leaves `out` at `"/a"`, and the test could not tell the old rule (the components appended so far kept) from the new one (`out` unchanged), which the new `Returns` line states. The test now appends `"b/cdefghijklmnopqrstuvwxyz"` (26 bytes, past the inline 22 with `"/a"`): today's code leaves `"/a/b"`, the new code `"/a"`. Invariant: the test pins the one contract the change alters. So this test fails on `8cb0dd13` by design (checked: `got: "/a/b"`), and passes on the new code in debug and `--release --cflag -UNDEBUG`; every other new test passes on both.
- **Build and test (step 7).** `make` and `make lint` pass. `make test`, through the guard at the audited tip, gives 634 passed, 0 failed, 0 skipped in 23 min 29 s, with `simdutf`, `api-docs`, `api/examples`, the website's strict build, std's UBSan run and its AArch64 and RISC-V 64 runs under QEMU among them. `gen_api.py --check` finds `docs/api/` current.
- **Audit.** Round 1 found two BLOCKING items, both fixed above; round 2 closed both and found nothing new, so the audit stopped there. Its other advisories are settled by the user's decisions of 2026-12-16 below.
- **`_normalize_onto`'s Cost line (deviation from step 1's text, after the audit).** The plan's line, "A `String::reserve` of `out`'s length, a `/` and `path`'s length, then a pass over `path`'s bytes", named more than it reserves for an empty `out` or an absolute `path` (round 1's advisory), and left out `fixed_prefix`'s compares and the pass back a `..` makes. Fixed on the coordinator's request, as std's docs must be exact: it now says it reserves `path`'s length when `out` is empty or `path` is absolute, else `out`'s length, a `/` and `path`'s length; for a relative `path`, a compare per byte of `out`'s leading `..` components; then a pass over `path`'s bytes, storing each byte kept, and a pass back over the bytes a `..` takes off. Comment only: `make PROFILE=release api-docs` moved `normalize`'s link to line 446, `gen_api.py --check` and `--doc-format std::path` find nothing, and `cove test --filter path` in `tests/std` passes 20 of 20 in debug and in `--release --cflag -UNDEBUG`.
- **User decision 2026-12-16: the missing tests, the results page's dates and the `rooted` condition are fixed.**
    - **Tests.** `normalize_onto_appends_to_a_normalized_path` gains five rows: onto `"../.."`, `".."` gives `"../../.."`, `"a/.."` gives `"../.."` and `"a"` gives `"../../a"`; onto `"."`, `"./."` and `""` each keep `"."`. Each set fails on a mutation that removes what it pins: `fixed_prefix` reading only the first `..` gives `".."` for `"../.."` and `".."`, and `_normalize_onto` taking a `"."` `out` as empty gives `""` for both `"."` rows. Unmutated, `cove test --filter path` and `--filter fs_test` in `tests/std` pass in debug and `--release --cflag -UNDEBUG`.
    - **`docs/performance/results.md`.** Two lines after the header's first say which rows come from later runs of their own, with the same machine and tools: `fs::read_file`, `fs::Dir` (plan std-path-and-fs) and `os::run` (plan std-os), and this plan's `path::normalize`, all on 2026-12-15. `docs/performance.md`, which said the tables were one run pasted whole, now says that later runs replaced or added rows, as the header says.
    - **`rooted`.** `clean_onto` sets it by `is_absolute((Str){ p, len })`, saying that `out` is absolute, where it compared `fixed` with 1. The results are the same. Clang 20's `-O2` code for `_normalize_onto` keeps the loop as it was and tests `p[0]` once per call, where it compared `fixed` with 1; the Size note's count of code lines stays 175, and no line of `lib/` moves.
- **User decision 2026-12-16, "Follow Go": `_normalize_onto` onto `"."` gives Go's `path.Clean` of the joined path.** Before, `"."` and `"a"` gave `"./a"`, `"."` and `".."` gave `""` and `"."` and `"../a"` gave `"a"`, where Go gives `"a"`, `".."` and `"../a"`. An `out` of `"."` is now taken as empty, as Go's `Clean` drops a `.` component, by one compare of `out` with `"."` for a relative `path`. The contract stays the one `normalize` relies on, now stated in the doc comment: `out` becomes `path.Clean` of `out`, a `/` and `path`, or of `path` alone when `out` is empty or `"."` or `path` is absolute, but empty where that is `"."`, as `"a"` and `".."` already gave `""`; `normalize` turns an empty result into `"."`. So the two rows the earlier decision's tests pinned at `"."`, `"."` with `"./."` and with `""`, now give `""`, as `""` with `""` does. `normalize_onto_appends_to_a_normalized_path` gains `"."` with `"a"`, `".."` and `"../a"`, and its two `"."` rows change; all five failed before the change (`"./a"`, `""`, `"a"`, `"."`, `"."`). `"."` with `"/a"` is not added, since an absolute `path` never read `out` and gave `"/a"` before. Neither caller passes `"."`, so no result of `normalize` or `std::fs` changes. The audit round corrected `Appended`'s doc comment in the test, which now states that contract, and `_normalize_onto`'s, which now says that a `..` is dropped at the root `/`.
- **pending user review:** should `clean_onto`, a port of the loop of Go's BSD-licensed `path.Clean`, carry Go's licence notice, as `std::fmt`'s ports of Żmij and fast_float and `std::text::utf8`'s of simdutf do, or none, as `std::sort`'s port of ipnsort does — chose none, following `sort.cove`, which the plan names as the precedent, because the loop is a short algorithm rewritten in Cove rather than copied code.
- **User decision 2026-12-16, "Reserve exactly": `_normalize_onto` reserves `out`'s length, `path`'s length and a `/` only when `path` is not empty and `out` is not `"/"`,** where it reserved the `/` for any relative `path`: nothing is written for an empty `path`, and after the root's own `/` no other is written (the audit found the root case). The doc comment's `Cost:` line and `clean_onto`'s `p` parameter say so. A new test, `normalize_onto_reserves_no_slash_it_does_not_write`, in `String`s of `mem::failing`, appends `""` to a 22-byte `"/abcdefghijklmnopqrstu"`, its inline bytes full, and the 21 bytes `"abcdefghijklmnopqrstu"` to `"/"`: both succeed with the 22-byte path, and with the old reserve each fails with `OUT_OF_MEMORY` (the first by a mutation run once and reverted, the second before the root fix). `cove test --filter path_test` passes 10 of 10 and `--filter fs_test` 17 of 17 in `tests/std`, debug and `--release --cflag -UNDEBUG`; `make PROFILE=release api-docs` moved `normalize`'s link to line 449, and `gen_api.py --check` and `--doc-format std::path` find nothing. Size by the Size note's formula: 176 after, 134 before, 42 lines of code net, within the budget of 45 (the reserve's `/` got a line of its own). Speed unchanged (measured before the root case, which adds a compare of `out`'s last byte only for a relative `path` onto a non-empty `out`, a case `normalize` never has): `tests/std` has no `normalize` benchmark, so a scratch project timed the benchmark's eight paths through `std::bench` (`cove test --bench`, release profile, under the heavy-work lock), seven runs each of `lib/` before and after, alternating: before 197.2 to 204.0 ns per 8 paths (median 200.7), after 196.3 to 213.0 (median 196.9, one run at 213.0 ±2.9 %, the rest 196.3 to 198.6).
- **User decision 2026-12-16, "Keep empty convention": `_normalize_onto` keeps giving an empty result where Go's `path.Clean` gives `"."`,** as `"."` with `""` and `"."` with `"./."` give `""`, and `normalize` turns an empty result into `"."`; the alternative, `_normalize_onto` returning `"."` itself, was declined. Bookkeeping only: the doc comment already states the convention exactly ("but empty where that is `"."`"), `normalize`'s says that an empty result is `"."`, and `normalize_onto_appends_to_a_normalized_path` already pins both rows at `""`, so no code, test or API page changes.
