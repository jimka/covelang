---
depends-on: [posix-raw-hover-docs]
---

# `fs::remove_all` never follows a swapped link — Implementation Plan

## Overview

`fs::remove_all` ([lib/std/fs.cove:658](lib/std/fs.cove#L658)) reads the top path's kind with `fstatat(AT_SYMLINK_NOFOLLOW)`, then hands it to the internal `remove_at` ([lib/std/fs.cove:598](lib/std/fs.cove#L598)). `remove_at` opens a directory with `openat(O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)`, walks it with `fdopendir` and `Dir::next`, and removes each entry relative to the directory's descriptor. When another process swaps a directory for a symbolic link or a file between the read of its kind and the `openat`, the open fails with `ELOOP` or `ENOTDIR`, and `remove_at` unlinks the entry as a file.

The user's fix, opening each directory with `O_NOFOLLOW` and `O_DIRECTORY` as Rust's `remove_dir_all` does, is already in the code since plan std-path-and-fs ([lib/std/fs.cove:600](lib/std/fs.cove#L600)).[^already-nofollow] The known gap in [.agents/ssot/paths-and-files.md:42](.agents/ssot/paths-and-files.md#L42) records what is still open, and this plan closes both parts:

- **The swap branch is untested.** A test now reaches it without timing, by calling `fs::remove_at` on an entry that is already a link or a file while passing the kind `DIRECTORY`. That is the state a swap leaves.
- **A path ending in `/` loses its rule under a swap.** `remove_all("d/")` asks for a directory, and a `d` swapped for a file or a link after the `fstatat` is unlinked today. With this plan it gives `ENOTDIR` and stays, as it would have without the swap.

**This plan is written against commit `d6afa76a`**, the tip of `feature/posix-raw-hover-docs`. Every line number below is that commit's.

**Budget: at most 4 lines of code added to `lib/std/fs.cove`**, net, counted by the formula in `## Verification` (lines that are neither blank nor only a comment, closing braces included). The prototype adds 3. With the doc comment's new lines and one blank line, the file grows by at most 10 lines. Tests and documents are outside the budget. There is no compiler change.

**Cost: no system call is added on any path.** After a swap of a path ending in `/`, one `unlinkat` is saved, since `remove_at` returns `ENOTDIR` instead of calling it.

---

## Decisions Made by the User (2026-12-16)

- A follow-up plan fixes the swap gap of `remove_all`, so that a swapped link is never followed: each directory is opened with `O_NOFOLLOW` and `O_DIRECTORY`, so a swapped link fails with `ELOOP` or `ENOTDIR`, as in Rust's `remove_dir_all`. The gap line goes once the gap is fixed.
- Earlier decisions that stand (2026-12-15): a last `.` or `..` is refused with `EINVAL`; `remove_all("/")` is allowed; a path ending in `/` gives `ENOTDIR` for anything that is not a directory, a symbolic link included, and links are never followed; a missing path succeeds.

---

## Architecture Decisions

### `remove_at` takes `dir_only`, which turns the swap fallback into `ENOTDIR`

`remove_at(int dir, const char *name, Kind kind, bool dir_only)` gets a fourth parameter. When the `openat` fails with `ELOOP` or `ENOTDIR` and `dir_only` is true, `remove_at` returns `(Error){ ENOTDIR, error::ERRNO }` and removes nothing. When `dir_only` is false, it unlinks the entry as it does today.

`remove_all` passes its own `dir_only`, true when the path ended in `/`. The recursive call for each entry of a walk passes `false`, since an entry's name comes from `d_name` and never ends in `/`.

The error is always `ENOTDIR`, also when the kernel reports `ELOOP` for a link.[^eloop] The user's decision names `ENOTDIR` for a link given with a trailing `/`, and `remove_all` already returns `ENOTDIR` when the `fstatat` sees the link. The answer must not depend on when the swap happened.

### `remove_all` keeps its own check of the kind

`remove_all`'s `if (dir_only && info.kind != DIRECTORY)` ([lib/std/fs.cove:688](lib/std/fs.cove#L688)) stays as it is. It answers a path that is not a directory when the call starts, with no `openat`, and `remove_at`'s new branch answers one that stopped being a directory during the call.[^keep-check]

### A swapped entry is unlinked, at the top too, unless the path ended in `/`

The precedent is Rust's `remove_dir_all_recursive` in `library/std/src/sys/fs/unix.rs`: an entry of a walk whose `openat` fails with `ENOTDIR` or `ELOOP` is unlinked with `unlinkat(parent_fd, name, 0)`, so a link is removed and never entered. `remove_at` already does this, and keeps doing it for every entry of a walk.

For the top path, Rust returns the error instead.[^rust-root] `remove_all` unlinks it when the path does not end in `/`: `remove_all` removes a file or a link the caller names, so a top directory swapped for one is removed as if the swap had come before the call. When the path ends in `/`, the first decision applies.

| State when `remove_at` opens the entry | `dir_only` | Result |
|---|---|---|
| A link `l` to a directory `o` (the entry was a directory when its kind was read) | false | `l` is unlinked, `o` and its files stay, success |
| A regular file `f` | false | `f` is unlinked, success |
| A link `l` to a directory `o` | true | `ENOTDIR`, `l`, `o` and its files stay |
| A regular file `f` | true | `ENOTDIR`, `f` stays |
| Nothing (removed in between) | either | success, as for a missing path |

### The test calls the static `fs::remove_at` with a kind that is no longer true

A test file reaches a module's `static` functions as `m::name` ([docs/spec/7-9-mocks-and-statics-in-tests.md](docs/spec/7-9-mocks-and-statics-in-tests.md)), and std's tests already do so: `hash_test` calls the static `hash::siphash_rounds` ([tests/std/source/hash_test.cove:463](tests/std/source/hash_test.cove#L463)). A swap leaves `remove_at` holding the kind `DIRECTORY` for a name that is now a link or a file. The test builds that state directly: it makes a link or a file, then calls `fs::remove_at(AT_FDCWD, name, fs::DIRECTORY, dir_only)`. No timing and no second process are involved.[^no-mock]

---

## Internal Structure

`remove_at` after the change. Only the signature, the recursive call and the three-line `if (dir_only)` block are new; the rest is the current body.

```cove
static Error remove_at(int dir, const char *name, Kind kind, bool dir_only) {
    if (kind == DIRECTORY) {
        int fd = fcntl::openat(dir, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);

        if (fd >= 0) {
            // ... unchanged, except the recursive call:
            //     e = remove_at(fd, entry.name.data, entry.kind, false);    // the name is d_name, which a null byte ends
        }

        if (errno != ELOOP && errno != ENOTDIR) {
            return errno == ENOENT ? (Error){} : error::from_errno();
        }

        if (dir_only) {
            return (Error){ ENOTDIR, error::ERRNO };
        }
    }

    return unistd::unlinkat(dir, name, 0) != 0 && errno != ENOENT ? error::from_errno() : (Error){};
}
```

The recursive call's line is 119 characters with its comment, within the conventions' 120.

---

## Ordered Implementation Steps

1. **Test first: `tests/std/source/fs_test.cove`.** After `remove_all_removes_a_tree_and_never_follows_a_link` ([tests/std/source/fs_test.cove:403](tests/std/source/fs_test.cove#L403)), add `[[test]] void remove_at_after_a_swap_never_follows_a_link()`. It works in a `test_dir()` with the usual `defer d.free();` and `defer (void)fs::remove_all(d.as_str());    // a test directory left behind fails no test`, and uses the file's helpers `under`, `dir_under`, `write_under` and `link_under`. Before the body, a comment says: "`remove_at` is handed the kind `DIRECTORY` for an entry that is now a link or a file, the state a directory swapped during `remove_all` leaves." The body, in this order:
    1. Make `o` with `o/keep`, and a link `l` to `o`'s path.
    2. `fs::remove_at(AT_FDCWD, l.data(), fs::DIRECTORY, true)` is `ENOTDIR` (`.is(ENOTDIR, error::ERRNO)`). Then `fs::read_link(l)` succeeds and `fs::metadata(keep)` succeeds. Check `keep` here, before the next call.[^order]
    3. `fs::remove_at(AT_FDCWD, l.data(), fs::DIRECTORY, false)` succeeds. Then `fs::metadata(l)` is `ENOENT` and `fs::metadata(keep)` succeeds.
    4. Make a regular file `f`. `remove_at(..., fs::DIRECTORY, true)` on it is `ENOTDIR` and `fs::metadata(f)` succeeds; `remove_at(..., fs::DIRECTORY, false)` succeeds and `fs::metadata(f)` is `ENOENT`.
    5. `remove_at(AT_FDCWD, <d>/missing, fs::DIRECTORY, true)` succeeds.

    The file already imports `std::posix::fcntl`, which gives `AT_FDCWD`. Run it now: the build fails, since `remove_at` takes three arguments. Check: the failure names `remove_at`'s argument count.
2. **`lib/std/fs.cove`, `remove_at`.** Add the parameter `bool dir_only` ([line 598](lib/std/fs.cove#L598)), pass `false` in the recursive call ([line 616](lib/std/fs.cove#L616)), and add, after the `if (errno != ELOOP && errno != ENOTDIR) { … }` block ([line 628](lib/std/fs.cove#L628)), a blank line and `if (dir_only) { return (Error){ ENOTDIR, error::ERRNO }; }` on three lines, as Internal Structure shows. Check: `grep -n 'remove_at(' lib/std/fs.cove` shows four arguments at every call.
3. **`lib/std/fs.cove`, `remove_at`'s doc comment** ([lines 578–597](lib/std/fs.cove#L578)):
    - In the description, the sentence "…fails to open with `ELOOP` or `ENOTDIR`, and is removed as a file, so what a link points to is never entered." becomes "…fails to open with `ELOOP` or `ENOTDIR`, and is removed as a file, or left alone with `ENOTDIR` under `dir_only`, so what a link points to is never entered."
    - Under Parameters, after `kind`: "- `dir_only`: true when the entry must be a directory, for a path that ended in `/`; false for an entry of a walk."
    - Under Returns, the line becomes "- `Error`: `ENOTDIR` when `dir_only` holds and the entry is no longer a directory; else the first failure other than `ENOENT`, which stops the removal; or success."
    - Cost stays.
4. **`lib/std/fs.cove`, `remove_all`.** Pass `dir_only` in its last line ([line 692](lib/std/fs.cove#L692)): `return remove_at(AT_FDCWD, c_name, info.kind, dir_only);`. Its doc comment stays: it already says a path ending in `/` must name a directory and that a swapped directory is not entered. Check: the test of step 1 passes in debug.
5. **Mutation checks**, run once each and reverted: drop `O_NOFOLLOW` from `remove_at`'s `openat`, and the new test fails (at step 1.2's `keep` check or step 1.3); remove the `if (dir_only)` block, and the test fails at step 1.2's `ENOTDIR` check. Check: both runs fail, and the restored file passes.
6. **`.agents/ssot/paths-and-files.md`.** As Documentation Impact says.
7. **`make api-docs`**, since `remove_all` and every later function of `fs.cove` move down. Check: `python3 tools/docs/gen_api.py --check <cove>` finds `docs/api/` current.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `lib/std/fs.cove` |
| Modify | `tests/std/source/fs_test.cove` |
| Modify | `.agents/ssot/paths-and-files.md` |
| Modify | `docs/api/std/fs.md` (written by `make api-docs`) |

---

## Expected Behaviour

All are unit tests in `tests/std/source/fs_test.cove` and run in every build of `tests/std`, `--release` included.

- **A link reached as a directory, `dir_only` false:** `remove_at(AT_FDCWD, "<d>/l", DIRECTORY, false)` with `l` a link to `<d>/o`, which holds `keep`: success; `l` is gone; `o/keep` stays.
- **The same with `dir_only` true:** `ENOTDIR`; `l` still reads as a link; `o/keep` stays.
- **A regular file reached as a directory:** with `dir_only` false, success and the file is gone; with `dir_only` true, `ENOTDIR` and the file stays.
- **An entry gone before the open:** `remove_at(AT_FDCWD, "<d>/missing", DIRECTORY, true)` succeeds, as `remove_all("<d>/missing/")` does.
- **Unchanged:** every case of `remove_all_removes_a_tree_and_never_follows_a_link` passes as before: a tree with a link to an outside directory, a top link, `l2/`, `f/`, `lf//`, `ld/`, `s/`, `l3/.`, `o/..`, `missing`, `missing/` and a regular file.

No case needs manual checking. Which of `ELOOP` and `ENOTDIR` the kernel gives for a link is not observable in the results, by the first decision.

---

## Verification

- **Size.** `grep -cvE '^\s*(//|/\*|\*|$)' lib/std/fs.cove` is 448 at `d6afa76a`; after the change it is at most 452.
- In `tests/std`, `cove test --filter fs_test` passes in debug, with `--release` and with `--release --cflag -UNDEBUG`, skipping no test of `fs_test`. Each run goes through the heavy-job lock.
- Step 5's two mutations each make the new test fail.
- `python3 tools/style_check.py lib/std/fs.cove` prints nothing. `python3 tools/docs/gen_api.py --doc-format <cove> std::fs` prints nothing.
- `make api-docs`, then `python3 tools/docs/gen_api.py --check <cove>` finds `docs/api/` current.
- `make test`, through the guard, passes.

---

## Documentation Impact

- **`.agents/ssot/paths-and-files.md`**:
    - In `## Decisions`, after the paragraph on `remove_all` and a trailing `/` ("`fs::remove_all` on a path ending in `/` gives `ENOTDIR` …"), add: "A directory swapped for a symbolic link during `fs::remove_all` is never followed: each directory is opened with `O_NOFOLLOW` and `O_DIRECTORY`, so a swapped link fails with `ELOOP` or `ENOTDIR`, as in Rust's `remove_dir_all`; a follow-up plan, `plans/implemented/fs-remove-all-nofollow.md`, closes the gap that remained (user decision, 2026-12-16)."
    - In `## Plan choices`, after the paragraph of `std-path-normalize-speed`, add: "Plan choices of `plans/implemented/fs-remove-all-nofollow.md` (2026-12-16), not the user's and open to change: `remove_at` takes `dir_only`, true only for `remove_all`'s top path ending in `/`, and then answers a directory swapped for a file or a link with `ENOTDIR`, removing nothing, also where the kernel says `ELOOP`; otherwise a swapped entry is unlinked, the top one too, where Rust's `remove_dir_all` returns the error for its root, since `remove_all` removes a file it is given; `remove_all` keeps its own check of `fstatat`'s kind, so a path ending in `/` that is no directory costs no `openat`; the swap is tested by calling the static `fs::remove_at` with the kind `DIRECTORY` on a link and on a file, not by a mock, which `--release` skips, nor by timing."
    - In `## Known gaps`, delete the last two sentences of the first bullet, from "`remove_at`'s `ELOOP` and `ENOTDIR` branch, …" to "…and the entry is the one the caller named." The bullet keeps its first sentence, on `Dir::next`'s `DT_UNKNOWN` fallback.
- **`docs/api/std/fs.md`**: rewritten by `make api-docs`; only source-line links change, since `remove_at` is `static` and not listed.

`docs/std/fs.md` ([line 157](docs/std/fs.md#L157)) stays: it says a path ending in `/` must name a directory and that a swapped directory is not entered, which now holds under a swap too. There is no spec, tour, `from-c.md`, rationale, README or ROADMAP change, since no public signature, language rule or feature moves.

---

## Potential Challenges

- **The order of checks in the test.** Without `O_NOFOLLOW`, a `dir_only` call follows the link, empties `o`, then fails its `unlinkat(AT_REMOVEDIR)` with `ENOTDIR`, so its `ENOTDIR` check passes. Check `o/keep` right after that call, as step 1.2 says, so the mutation is caught there.
- **A null byte after the name.** `remove_at` takes a C string. Pass `String::data()` of a path from `under`, which is null-terminated, not a `Str`.

---

## Critical Files

- [lib/std/fs.cove:578–692](lib/std/fs.cove#L578): `remove_at`, its doc comment and `remove_all`.
- [tests/std/source/fs_test.cove:58–135](tests/std/source/fs_test.cove#L58) and [403](tests/std/source/fs_test.cove#L403): the helpers and the existing removal test, whose style the new test follows.
- [tests/std/source/hash_test.cove:463](tests/std/source/hash_test.cove#L463): the precedent of a std test calling a module's static.
- [.agents/ssot/paths-and-files.md](.agents/ssot/paths-and-files.md): the decisions, plan choices and the gap line.
- [plans/implemented/std-path-and-fs.md](plans/implemented/std-path-and-fs.md): the `remove_all` decision's table and its Implementation Notes on the trailing `/`.
- [docs/conventions.md](docs/conventions.md): doc comments' sectioned layout and the test rules.

---

## Non-Goals

- **Links in the components before the last one of the top path.** The kernel resolves `a/b` in `remove_all("a/b/t")` as for every call by path, Rust's included; the walk below the top opens each child by its single name relative to an open descriptor, so no link inside the tree is ever resolved. Refusing links in the caller's own path, with `openat2`'s `RESOLVE_NO_SYMLINKS`, would change what the call means.
- **`Dir::next`'s `DT_UNKNOWN` fallback** stays untested and stays in the gap line; it needs a file system that leaves `d_type` unknown, which is outside this fix.

---

## Implementation Notes

- User decision 2026-12-16: add the missing tests and fix the documentation and cosmetic items of the audit.
    - `remove_at`'s `dir_only` line now says it applies only when `kind` is `DIRECTORY`; with another kind, the entry is unlinked.
    - The test of step 1 is renamed `remove_at_after_a_swap_to_a_link_file_or_nothing_unlinks_or_gives_enotdir`, since it checks a link, a file and a missing entry, and the file case's `true` and `false` calls are a blank line apart.
    - The `ELOOP` to `ENOTDIR` mapping has a test, `remove_at_gives_enotdir_for_eloop_under_dir_only`. Linux 6.18 gives `ENOTDIR` for a link opened with `O_DIRECTORY | O_NOFOLLOW` ([^eloop]), so the test opens `<d>/loop/x`, where `loop` is a link to itself: a loop met before the last component, which `O_NOFOLLOW` leaves alone, gives `ELOOP` on every kernel, also under QEMU's user mode, which passes the call to the host. It needs no mock, so `--release` runs it too. With `ELOOP` dropped from `remove_at`'s `errno` test, it fails.
- User decision 2026-12-16: keep the plan's five choices, which [.agents/ssot/paths-and-files.md](.agents/ssot/paths-and-files.md) now records as decisions rather than plan choices: `remove_at`'s `dir_only` gives `ENOTDIR` for a swapped entry met under a trailing `/`; `ELOOP` gives `ENOTDIR` too; a top path without `/` swapped for a link or a file is unlinked, unlike Rust's `remove_dir_all`; `remove_all` keeps its own early check of the kind; the tests call the static `fs::remove_at` with a kind that is out of date.

## Notes

[^already-nofollow]: Plan std-path-and-fs chose descriptors and `O_NOFOLLOW` after Rust's fix for CVE-2022-21658 (its footnote `remove-all`), and its table already listed "`t` swapped for a link to `o` after the top `fstatat`: `openat` fails with `ELOOP`; `unlinkat` removes the link `t`; `o` stays". It left the branch untested, verified by reading, because a test seemed to need a hook between `readdir` and `openat`, and its audit round 2 recorded the trailing-`/` case as a gap rather than give `remove_at` a parameter. A prototype of this plan, on `d6afa76a`, with the change of `## Internal Structure` and the test of step 1, passed `cove test --filter fs_test` in `tests/std`; with `O_NOFOLLOW` removed, the new test failed.

[^eloop]: Linux 6.18, where the tests run, gives `ENOTDIR` for `openat(O_DIRECTORY | O_NOFOLLOW)` on a link: its `do_open` checks `O_DIRECTORY` before `may_open` refuses a link with `ELOOP`. Rust's code notes that older kernels give `ELOOP`. Mapping both to `ENOTDIR` gives one answer on every kernel.

[^keep-check]: Moving the whole rule into `remove_at`, opening whenever `dir_only` holds and dropping `remove_all`'s check, saves about two lines, but `remove_all("f/")` for a regular file would then cost an `openat` before its `ENOTDIR`, and `remove_all`'s Cost section would need a case. The two checks read the same rule at two moments: the kind `fstatat` gave, and the open that comes later.

[^rust-root]: In Rust's `remove_dir_all_recursive`, `parent_fd` is `None` at the root, and an `ENOTDIR` or `ELOOP` from the root's `openat` is returned (`None => Err(err)`), with the comment "path will only be deleted if it is a directory". Before that, `remove_dir_all_modern` removes a root that `lstat` finds to be a link, and a root regular file is an error. `remove_all` differs on purpose: it removes a file or a link it is given (plan std-path-and-fs), so returning an error for a top directory swapped for a file would answer the same path differently by timing alone.

[^no-mock]: A mock of `openat` (spec 7.9) could swap the directory inside the call, but under `--release` a test that calls `test::mock` is skipped, and `tests/run.sh` requires every `--release --cflag -UNDEBUG` run of `tests/std`, the wider-instruction-set and QEMU runs too, to skip no test ([tests/run.sh:311](tests/run.sh#L311)). A second process racing the removal is not deterministic. Calling `remove_at` with a stale kind reaches the same branch with the same arguments a swap gives it.

[^order]: Found by the prototype's mutation run: with `O_NOFOLLOW` removed, the `dir_only` call opened the link's target, removed `o/keep`, and still returned `ENOTDIR`, from its final `unlinkat(AT_REMOVEDIR)` on the link. Only the check of `keep` right after it catches that at the call that did it.
