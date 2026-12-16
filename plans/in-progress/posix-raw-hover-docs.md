---
depends-on: [posix-hover-docs, std-path-and-fs, std-os]
---

# Hover docs for std::posix's raw modules — Implementation Plan

## Overview

Cove gets its own text for the C names that the four raw modules added by plans std-path-and-fs and std-os pass on:
[lib/std/posix/wait.cove](../lib/std/posix/wait.cove) (`sys/wait.h`), [spawn.cove](../lib/std/posix/spawn.cove)
(`spawn.h`), [fcntl.cove](../lib/std/posix/fcntl.cove) (`fcntl.h`) and [dirent.cove](../lib/std/posix/dirent.cove)
(`dirent.h`). Today hover on `waitpid`, `posix_spawn`, `O_CLOEXEC` or `struct dirent` shows glibc's header comment or
nothing. Each entry is a doc comment above a doc statement, `[[doc(names)]];` (spec 2.8), written as plan
posix-hover-docs wrote the entries of `unistd`, `stat`, `mman` and `signal`.

Three smaller changes go with the entries. The status macros and flags of `sys/wait.h` (`WIFEXITED`, `WNOHANG`, …)
move from `std::libc::stdlib` to `std::posix::wait`, their home by the rule of the user's decision 17. Four obsolete
`limits.h` names that `dirent.h` brings under `-D_GNU_SOURCE` get an `optional` entry in `std::libc::limits`. And the
coverage check of `tests/project/test_vscode.sh` reads the list of `std::posix` modules from `lib/std/posix/`, so
every module there is checked and a new raw module cannot ship undocumented.

**Budget.**

| Part | Budget |
| --- | --- |
| The four modules, blank lines included | at most 2,800 added lines |
| Their `[[doc(…)]];` declaration lines | at most 200 |
| `std::libc` (`stdlib.cove`, `limits.cove`) and `mman.cove` | at most 50 lines removed and 25 added |
| `tests/project/test_vscode.sh` | at most 25 code lines added or changed |
| `docs/std/posix.md`, `docs/std/libc.md` and the ssot | about 25 lines |

The estimate is about 130 entries: 67 function entries of about 18 lines, 3 function-like macro families, and about 60
type, constant, tag and member entries of 6 to 12 lines (Addendum B). `docs/api/` is regenerated, not written.

---

## Architecture Decisions

### The user's decisions

Decided by the user on 2026-12-15:

- `std::posix::wait`, `spawn`, `fcntl` and `dirent` get doc statements in the style of the other `std::posix` modules,
  and this plan is implemented right after it is written.
- libc's names that are not C23's are `optional`, and the POSIX names that several headers share have their homes in
  `std::posix` (decision 17, `plans/implemented/libc-hover-docs.md`, Implementation Notes).
- `test_vscode.sh` checks std's `Returns:` labels of C functions and function-like macros by a probe table (decision
  18). The new statements pass it.
- Uncertain facts are checked against primary sources: POSIX.1-2024, glibc 2.39 and the Linux man pages (decision 19).
  C23 clauses cite N3220.
- Documented C functions and function-like macros get a `Cost:` section.

The decisions of plan posix-hover-docs hold too: the text is original, WRITING.md applies, functions use the function
layout, everything else prose ending with `See:`, a POSIX name cites its page ("See: POSIX `waitpid`."), names a build
may not declare take `optional`, and clang builtins are out of scope.

### Entries follow plan posix-hover-docs

Plan posix-hover-docs, as implemented in `lib/std/posix/unistd.cove`, `stat.cove`, `mman.cove` and `signal.cove`, is
the precedent for every rule this plan does not restate: the order within a module, families, the class sentences of
optional entries, `Parameters:` names from POSIX's synopsis, `Returns:` labels as POSIX spells the type, citations,
and the strace rule for `Cost:`.[^precedent] Its `Internal Structure` shows the four forms (function, optional
function, member, family).

### Scope: what each header declares itself, under any of the six builds

A name is in a module's scope when a module of the source root holding `import c "<header>";` and
`export c "<header>";` passes it on, under Cove's default flags or with `-D_GNU_SOURCE`, on x86-64, AArch64 or
RISC-V 64. Strict visibility keeps such a module to its header and the header's private files (`bits/…`), so names of
other public headers, such as `sched.h`'s `struct sched_param` in `spawn.h`, are out. The four exclusions of plan
posix-hover-docs apply: glibc's `_` names outside POSIX's families, `std::libc`'s C23 names, the register layouts, and
tags a typedef of the same name wraps. Members starting with `_` are out, so `posix_spawnattr_t` and
`posix_spawn_file_actions_t` have no member entries.

Measured on 2026-12-16 with glibc 2.39 and clang 20 (Addendum A):

| Module | In scope | Documented elsewhere already | New text here |
| --- | --- | --- | --- |
| wait | 52 names, 2 tags | `pid_t` (unistd); `siginfo_t`, its 20 `si_` macros, `union sigval` (signal); `id_t` (libc::stdlib) | 29 names, 1 tag |
| spawn | 41 names | `sigset_t` (signal) | 40 names |
| fcntl | 194 names, 8 tags, 17 members | 46 names, 4 tags (`unistd`, `stat`, `std::libc`, `mman`'s `struct iovec`) | 148 names, 4 tags, 17 members |
| dirent | 86 names, 2 tags, 10 members | `ino_t` (stat); 44 `limits.h` names (libc::limits) | 37 names, 2 tags, 10 members, and 4 names in libc::limits |

The 29 names of wait count the 13 status macros and flags that move from `std::libc::stdlib`.

### Homes: a name belongs to the header that owns the file declaring it

A second documentation of a name is an error, so each shared name has one home. Decision 17's rule (the header that
declares the name under the most builds, a tie to `std::posix`) decided the homes so far. Applied word for word to
`dirent.h`, it would move 44 `limits.h` names, such as `SSIZE_MAX` and `_POSIX_ARG_MAX`, into `std::posix::dirent`,
because glibc's `dirent.h` includes `bits/posix1_lim.h` to define `MAXNAMLEN`. So this plan states the rule by owner
first, and decision 17's count decides only where no header owns the name:[^homes]

1. C23's names stay in `std::libc` (user decision).
2. A name that a public header declares itself, and no other public header does, belongs to that header.
3. A name in a private file of glibc belongs to the header that the file's own "Never include <bits/…> directly; use
   <…> instead" line names. A private file without that line, which only one private file includes, belongs to that
   file's owner: `bits/local_lim.h` and `bits/pthread_stack_min.h` belong to `limits.h` through `bits/posix1_lim.h`.
4. Otherwise decision 17's rule decides. That covers the private files without an owner, such as the `bits/types/`
   files and `bits/pthreadtypes.h`, which several headers include; a typedef or macro that several public headers each
   declare themselves; and a name whose owner has no Cove module. Most builds win; a tie goes to `std::posix`, and
   within `std::posix` to the first of unistd, stat, mman, signal, dirent, fcntl, spawn, wait.

| Name | Declared by | Rule | Home |
| --- | --- | --- | --- |
| `WNOHANG` | `bits/waitflags.h`, reached by `stdlib.h` and `sys/wait.h` | 3: "use <sys/wait.h>" | wait (moves from libc::stdlib) |
| `WEXITSTATUS` | `stdlib.h` and `sys/wait.h`, each itself | 4: `sys/wait.h` also under `-U_DEFAULT_SOURCE`; a tie in the six builds goes to `std::posix` | wait (moves) |
| `SSIZE_MAX`, `_POSIX_ARG_MAX` | `bits/posix1_lim.h`, reached by `limits.h` and `dirent.h` | 3: "use <limits.h>" | libc::limits (stays) |
| `HOST_NAME_MAX` | `bits/local_lim.h`, included only by `bits/posix1_lim.h` | 3 | libc::limits (stays) |
| `id_t` | `sys/wait.h` itself on x86-64 and RISC-V 64; `sys/types.h` in all six builds | 4: more builds | libc::stdlib (stays) |
| `idtype_t`, `P_ALL` | `bits/types/idtype_t.h`, reached only by `sys/wait.h` | 4 | wait |
| `struct iovec` | tag declared in `bits/mman_ext.h`, defined in `bits/types/struct_iovec.h` (both `-D_GNU_SOURCE`) | 4: a tie, mman first | mman (stays); its members in fcntl |
| `S_IFMT`, `F_OK`, `pid_t`, `struct stat` | `fcntl.h` and `sys/stat.h` or `unistd.h` | 2, 3 or 4 | stat or unistd (stay) |

Every home that plans libc-hover-docs and posix-hover-docs chose stays where it is under this rule. Only the 13
`sys/wait.h` names move.

### `struct iovec`: the tag in mman, the members in fcntl

Under `-D_GNU_SOURCE`, `fcntl.h` defines `struct iovec` with `iov_base` and `iov_len`, for `vmsplice`. A member entry
must stand in a module whose own headers declare the member, so `fcntl.cove` documents the two members, in class G.
The tag's entry stays in `mman.cove`. Its first paragraph changes so that it holds at both places: `sys/mman.h`
declares the tag for `process_madvise`, and `fcntl.h` defines it with its members for `vmsplice`.

### POSIX's names, checked against POSIX.1-2024

A family never mixes POSIX's names with extras, so each name's POSIX status decides its entry. These were read on
POSIX.1-2024's pages `<sys/wait.h>`, `<spawn.h>`, `<fcntl.h>` and `<dirent.h>` on 2026-12-16 (decision 19), and
Addendum A gives each name's side:

| Name | POSIX.1-2024 | Entry |
| --- | --- | --- |
| `WCOREDUMP` | POSIX | joins the status family |
| `wait3`, `wait4` | not POSIX (`wait3` removed in Issue 6) | extras |
| `POSIX_SPAWN_SETSID` | POSIX (Issue 8); glibc 2.39 declares it only with `_GNU_SOURCE` | an optional entry apart, class G |
| `posix_spawn_file_actions_addchdir_np` | POSIX names it `posix_spawn_file_actions_addchdir`, which glibc 2.39 does not declare | an extra; its text names POSIX's spelling |
| `F_OFD_GETLK`, `F_GETOWN_EX`, `struct f_owner_ex`, `F_OWNER_PID`, `F_OWNER_PGRP` | POSIX (Issue 8); glibc 2.39 declares them only with `_GNU_SOURCE` | POSIX entries, class G |
| `DT_BLK` … `DT_UNKNOWN` | POSIX | a POSIX family; `DT_WHT` an extra apart |
| `struct dirent.d_type`, `d_off`, `d_reclen` | POSIX has `d_type` and `d_reclen` only in `struct posix_dent` | member extras |
| `readdir_r` | POSIX, obsolescent | its text says so |

POSIX's names that glibc 2.39 does not declare (`O_CLOFORK`, `FD_CLOFORK`, `F_DUPFD_CLOFORK`, `O_EXEC`, `O_SEARCH`,
`O_TTY_INIT`, `posix_getdents`, `struct posix_dent`, `DT_MQ` and its kin) are not in scope: no statement can name
them.

### Classes and their sentences

The new modules have plain entries and two optional classes of plan posix-hover-docs, G and LG, with its sentences
word for word. No name is architecture-only: the one such name, `id_t`, stays in `std::libc::stdlib`.

| Class | Example | The sentence, last before `See:` |
| --- | --- | --- |
| plain | `waitpid`, `O_CLOEXEC` | none |
| G | `splice`, `POSIX_SPAWN_SETSID`, `struct file_handle` | "Cove's default flags leave it undeclared in glibc 2.39; adding `--cflag -D_GNU_SOURCE` declares it. Cove cannot tell what another C library declares." |
| LG | `open64`, `struct flock64` | the same, with "`--cflag -D_LARGEFILE64_SOURCE` or `--cflag -D_GNU_SOURCE`" |

The `*64` functions share one entry per module and class: `fcntl.cove` has an LG entry (`creat64`, `fcntl64`,
`open64`, `openat64`, `posix_fadvise64`, `posix_fallocate64`) and a G entry (`fallocate64`); `dirent.cove` has an LG
entry (`readdir64`, `readdir64_r`, `getdirentries64`) and a G entry (`alphasort64`, `scandir64`, `scandirat64`,
`versionsort64`).

### The moved `sys/wait.h` entries

The two entries of [lib/std/libc/stdlib.cove:1410](../lib/std/libc/stdlib.cove#L1410) to
[:1452](../lib/std/libc/stdlib.cove#L1452) leave `stdlib.cove`. In `wait.cove` they become plain statements in
`std::posix`'s style: the status family gains `WCOREDUMP`, its citation becomes "See: POSIX `<sys/wait.h>`.", and each
`Returns:` label stays `int`. The flags family keeps its six names.

### Four obsolete `limits.h` names go to `std::libc::limits`

`_POSIX_FD_SETSIZE`, `_POSIX_HIWAT`, `_POSIX_QLIMIT` and `_POSIX_UIO_MAXIOV` are in `bits/posix1_lim.h`, which glibc
declares under `-D_GNU_SOURCE`, and which POSIX.1-2024's `<limits.h>` does not define. By the owner rule they belong to
`limits.h`. They get one `optional` statement after the POSIX minimums at
[lib/std/libc/limits.cove:403](../lib/std/libc/limits.cove#L403), cited as `limits.cove` cites glibc's own names:
"See: glibc's bits/posix1_lim.h."[^old-limits]

### `Cost:` from strace

`Cost:` states what strace showed on glibc 2.39 (x86-64), as plan posix-hover-docs did. Addendum C gives the lines
measured on 2026-12-16 and the functions still to measure. Where glibc's source and strace disagree, strace wins and
the Implementation Notes say so.

### Coverage: every module of `lib/std/posix`

`test_vscode.sh` builds its list of `std::posix` modules from `lib/std/posix/*.cove` (target files apart), each with
the header its one `import c` line names, instead of the four written out at
[tests/project/test_vscode.sh:1835](../tests/project/test_vscode.sh#L1835). The same list feeds `libcImports`
([:1686](../tests/project/test_vscode.sh#L1686)), so the `std::libc` probe sees the moved names' text and a name
documented in both libraries fails it. A new module in `lib/std/posix/` is then checked without a test change.

Three more test changes go with it:

- The probe's accepted errors ([:1855](../tests/project/test_vscode.sh#L1855)) take any incomplete type,
  `'[^']*' is incomplete here:`, since `struct rusage` and `DIR` are incomplete like `struct iovec`.
- `posixMacroCalls` ([:1823](../tests/project/test_vscode.sh#L1823)) gains one line per new macro family:
  `[/^wait::W/, { 1: 'c', 2: 'c, c' }]` and `[/^dirent::(IFTODT|DTTOIF)$/, { 1: 'c' }]`. `libcMacroCalls` drops
  `W|` from `[/^stdlib::(alloca|W|htobe|htole|be|le)/, …]` at [:1749](../tests/project/test_vscode.sh#L1749).
- The list of names whose text `std::posix` holds, at [:1728](../tests/project/test_vscode.sh#L1728), gains the 13
  `sys/wait.h` names.

A hover check of the new modules, beside `posixhover` at [:1907](../tests/project/test_vscode.sh#L1907), shows that the
text reaches the editor.

---

## Ordered Implementation Steps

Each module step ends with **the module checks**:

- `build/release/cove` exists (`flock … make PROFILE=release` once, after `free -m` shows more than 6 GB available).
- `python3 tools/docs/gen_api.py --doc-format build/release/cove std::posix::<module>` prints no fault, and the same
  with `--cflag -D_GNU_SOURCE` prints none.
- `build/release/cove check --index` of a scratch `main.cove` that imports the module, with and without
  `--cflag -D_GNU_SOURCE`, prints no diagnostic.
- `flock … make PROFILE=release api-docs` rewrites `docs/api/std/posix/<module>.md`, which lists each new entry.

1. **Check the inventory.** Rebuild Addendum A by Verification's commands with this branch's compiler. Each
   difference goes into the plan's Implementation Notes, with the treatment that Scope and Homes give it. Check: the
   counts match Addendum A, or the notes explain each difference.
2. **Coverage first.** In `tests/project/test_vscode.sh`:
    - Replace `posixHeaders` ([:1835](../tests/project/test_vscode.sh#L1835)) with a map read from
      `lib/std/posix/`: each `<name>.cove` without a second dot, mapped to the header of its one
      `import c "<header>";` line, asserting that there is exactly one. Move it above `libcImports`.
    - Build `libcImports` ([:1686](../tests/project/test_vscode.sh#L1686)) as `import std::libc;` plus one
      `import std::posix::<name>;` per key of that map.
    - Generalise the incomplete-type alternative of the expected errors at
      [:1855](../tests/project/test_vscode.sh#L1855) to `'[^']*' is incomplete here:`, and its comment.
    - Check: running `test_vscode.sh` alone (Verification) fails, naming the new modules' undocumented names. That
      failure is the worklist for steps 3 to 7.
3. **wait.** Move the two `sys/wait.h` entries out of `lib/std/libc/stdlib.cove` (lines 1410 to 1452) into
   `wait.cove`, as The moved entries says. Write the rest of Addendum A's wait list: `wait`, `waitpid`, `waitid`;
   `idtype_t` with `P_ALL P_PID P_PGID`; the extras `P_PIDFD`, `wait3`, `wait4`, `WCOREFLAG`,
   `W_EXITCODE W_STOPCODE`, `WAIT_ANY WAIT_MYPGRP`; and the tag `struct rusage`, whose text says that
   `sys/resource.h` gives its members. In the module doc comment, replace "The POSIX manuals describe them." with
   unistd's sentence: "Cove documents each name; an entry says which feature-test macros declare a name that Cove's
   default flags hide." Add the `wait::W` line to `posixMacroCalls`, drop `W|` from `libcMacroCalls`, and add the
   13 names to the list at [:1728](../tests/project/test_vscode.sh#L1728). Check: the module checks; `gen_api.py
   --doc-format build/release/cove std::libc::stdlib` prints no fault.
4. **spawn.** Addendum A's spawn list: the two types, the 21 POSIX functions (one entry each), the six POSIX flags as
   one family, `POSIX_SPAWN_SETSID` apart (G), the eight extra functions, and `POSIX_SPAWN_USEVFORK
   POSIX_SPAWN_SETCGROUP` (G). Each function's `Returns:` says that it returns 0 or an error number and does not set
   `errno`. Change the module doc comment as in step 3. Check: the module checks.
5. **fcntl.** Addendum A's fcntl list: `struct flock` and its five members; the POSIX functions; the POSIX families
   (`AT_`, `FD_CLOEXEC`, the `fcntl` commands, the lock types, the access modes, the creation flags, the status flags,
   `POSIX_FADV_`); the POSIX class-G entries (`F_OFD_*`, `F_GETOWN_EX F_SETOWN_EX`, `F_OWNER_PID F_OWNER_PGRP`,
   `struct f_owner_ex` and its two members); then the extras, a family per kind and class; `struct file_handle` and
   its members; `struct iovec`'s two members; `struct flock64` with one member family; the two `*64` entries. Change
   the module doc comment as in step 3. In `mman.cove`, change the first paragraph of `struct iovec`'s entry
   ([lib/std/posix/mman.cove:32](../lib/std/posix/mman.cove#L32)) as the iovec decision says. Check: the module
   checks, also for `std::posix::mman`.
6. **dirent.** Addendum A's dirent list: `DIR`; `struct dirent` with `d_ino` and `d_name` (POSIX) and `d_off`,
   `d_reclen`, `d_type` (extras, one entry each) and `d_fileno`; the POSIX functions, `readdir_r` saying it is
   obsolescent; the `DT_` family and `DT_WHT` apart; `IFTODT DTTOIF` in the function layout; `MAXNAMLEN`; the extras;
   `ino64_t`; `struct dirent64` with one member family; the two `*64` entries. Add the `dirent::(IFTODT|DTTOIF)`
   line to `posixMacroCalls`. Change the module doc comment as in step 3. Check: the module checks.
7. **The four `limits.h` names.** Add the `optional` statement of `_POSIX_FD_SETSIZE`, `_POSIX_HIWAT`,
   `_POSIX_QLIMIT` and `_POSIX_UIO_MAXIOV` to `lib/std/libc/limits.cove` after line 403. Check: `gen_api.py
   --doc-format --cflag -D_GNU_SOURCE build/release/cove std::libc::limits` prints no fault.
8. **Hover.** After the `posixhover` call ([:1907](../tests/project/test_vscode.sh#L1907)), add
   `checkHovers('posixrawhover', lines, names)` over the program of Expected Behaviour, with the names `opendir`,
   `readdir`, `O_CLOEXEC`, `posix_spawn_file_actions_init`, `waitpid`, `WNOHANG`, `WEXITSTATUS` and `d_type`.
   Check: `test_vscode.sh` alone passes.
9. **Cost lines.** Measure each function of Addendum C's last table with strace, under `-D_GNU_SOURCE`, and set its
   line. Check: every `Cost:` of the four modules matches Addendum C or a measurement in the Implementation Notes.
10. **Originality and prose.** Compare each module's text, in runs of six words, with the installed man pages
    (sections 2 and 3), glibc's headers and POSIX.1-2024's four pages, and rewrite each run found. Split any sentence
    over 40 words. Check: the runs found and rewritten go into the Implementation Notes.
11. **Guides and decisions.**
    - `docs/std/posix.md`, lines 21 to 30: say that hover and the API reference show Cove's text for every name a
      module's header declares, and drop the sentence about `dirent`, `fcntl`, `spawn` and `wait`. In the second
      bullet, add that the status macros and flags of `sys/wait.h`, which `stdlib.h` declares too, have their text in
      `wait`, and that `limits.h`'s names that `dirent.h` brings, such as `SSIZE_MAX`, have theirs in
      `std::libc::limits`.
    - `docs/std/libc.md`, lines 65 to 67: name "the status macros and flags of `sys/wait.h`" beside the POSIX types
      whose text is in `std::posix`.
    - `.agents/ssot/c-standard-library.md`: in the decision paragraph of line 15, add the `sys/wait.h` names to the
      homes in `wait`; under Plan choices, a paragraph for this plan: the owner rule for homes, the scope of the four
      modules, `struct iovec`'s split, the four `limits.h` names, and the coverage list read from `lib/std/posix/`;
      under Known gaps, that a program importing `std::libc` without `std::posix::wait` sees glibc's text for the
      `W…` names, and that `struct rusage`'s and `sched.h`'s names keep glibc's comments.
    - Check: `python3 tools/docs/prose_check.py docs/std/posix.md docs/std/libc.md` lists no new paragraph over 150
      words.
12. **Whole check.** `flock … make PROFILE=release api-docs`, then `git status docs/api` shows the eight pages of
    Files. The full `make test` runs only through the guarded wrapper, and only when the run's instructions allow it;
    otherwise run `test_vscode.sh` alone and `gen_api.py --check`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/posix/wait.cove` |
| Modify | `lib/std/posix/spawn.cove` |
| Modify | `lib/std/posix/fcntl.cove` |
| Modify | `lib/std/posix/dirent.cove` |
| Modify | `lib/std/posix/mman.cove` (`struct iovec`'s text) |
| Modify | `lib/std/libc/stdlib.cove` (two entries removed) |
| Modify | `lib/std/libc/limits.cove` (one entry added) |
| Modify | `tests/project/test_vscode.sh` |
| Modify (generated) | `docs/api/std/posix/wait.md`, `spawn.md`, `fcntl.md`, `dirent.md`, `mman.md`, `docs/api/std/libc/stdlib.md`, `limits.md`, and any page `make api-docs` rewrites |
| Modify | `docs/std/posix.md` |
| Modify | `docs/std/libc.md` |
| Modify | `.agents/ssot/c-standard-library.md` |

---

## Expected Behaviour

The hover check's program, `posixrawhover`:

```cove
import std::posix::dirent;
import std::posix::fcntl;
import std::posix::spawn;
import std::posix::wait;

int main() {
    int status = 0;
    DIR *dir = opendir(".");
    struct dirent *entry = dir == nullptr ? nullptr : readdir(dir);
    int fd = open(".", O_RDONLY | O_CLOEXEC);
    posix_spawn_file_actions_t actions;

    posix_spawn_file_actions_init(&actions);
    waitpid(-1, &status, WNOHANG);
    return WEXITSTATUS(status) + fd + (entry == nullptr ? 0 : entry->d_type);
}
```

| Build | Hover on, or does | Shows | How |
| --- | --- | --- | --- |
| default flags | `waitpid` | Cove's entry, `Cost:` on its own line | hover check |
| default flags | `WEXITSTATUS` | the status family, now from `std::posix::wait` | hover check |
| default flags | `posix_spawn_file_actions_init` | Cove's entry | hover check |
| default flags | `O_CLOEXEC` | the creation flags' family | hover check |
| default flags | `entry->d_type` | the `d_type` member entry | hover check |
| `-D_GNU_SOURCE` | `fcntl::splice` | Cove's entry with its G sentence | manual, or the coverage check's `cdoc` line |
| `-D_GNU_SOURCE` | `iov.iov_base` after `import std::posix::fcntl;` | fcntl's member entry | coverage check |
| `-D_GNU_SOURCE` | `struct iovec` | mman's entry, naming both headers | manual |
| `-D_LARGEFILE64_SOURCE` | `dirent::readdir64` | the LG `*64` entry | manual |
| default flags | `SSIZE_MAX` with `std::libc` loaded | `std::libc::limits`' text, as before | coverage check |
| default flags | `WNOHANG` with only `std::libc` loaded | glibc's comment (the accepted gap) | manual |
| `make test` | `test_vscode.sh` with one new entry removed | fails, naming that entry's names | manual |
| `make test` | a new `lib/std/posix/<x>.cove` without entries | fails, naming its names | manual |
| `make test` | `api/posix-gnu` and `api-docs` | `ok` | `tests/run.sh` |

---

## Verification

- Inventory (step 1). For each module and for each build (default flags, `-D_GNU_SOURCE`, `-D_XOPEN_SOURCE=700`,
  `-D_LARGEFILE64_SOURCE` and `-U_DEFAULT_SOURCE` on x86-64; default and `-D_GNU_SOURCE` with
  `--cflag --target=aarch64-linux-gnu` and `--target=riscv64-linux-gnu`), in a scratch project with `h<module>.cove`
  holding `import c "<header>";` and `export c "<header>";` and a `main.cove` that imports it:

    ```sh
    build/release/cove check --index [flags] > index.txt
    awk -F'\t' '$1=="export" && $2 ~ /h<module>\.cove$/ {print $3, $5}' index.txt | sort -u
    awk -F'\t' '$1=="tag" && $2 ~ /h<module>\.cove$/ {print $3, $4, $5}' index.txt | sort -u
    ```

    Members come from a `main.cove` that dots a pointer to each tag and type (`member` lines). A name's class comes
    from the builds that declare it. The documented names come from the `[[doc(…)]]` lists of `lib/std/libc/` and
    `lib/std/posix/`.
- `test_vscode.sh` alone, as `check_project` in `tests/run.sh` runs it: copy `tests/project/fixture/` to a scratch
  directory, then from there `flock … env COVE=<worktree>/build/release/cove bash -e
  <worktree>/tests/project/test_vscode.sh`.
- Layout: `gen_api.py --doc-format build/release/cove std::posix`, with and without `--cflag -D_GNU_SOURCE`, prints no
  fault; so does `std::libc::stdlib` and, with `-D_GNU_SOURCE`, `std::libc::limits`.
- Cost: strace a C program under `-D_GNU_SOURCE` that calls each function of Addendum C's last table once.
- Size, against the branch's base `be622773`:

    ```sh
    git diff be622773 --stat -- lib/std/posix/ lib/std/libc/
    git diff be622773 -- lib/std/posix/{wait,spawn,fcntl,dirent}.cove | grep -c '^+\[\[doc\|^+      '
    git diff be622773 -- tests/project/test_vscode.sh | grep '^[+-]' | grep -v '^+++\|^---' \
        | grep -vE '^[+-]\s*($|//)' | wc -l
    ```

    The first gives the totals (at most 2,800 added lines in the four modules), the second the declaration lines (at
    most 200), the third the test lines (at most 25 added or changed).

---

## Documentation Impact

- `docs/std/posix.md` and `docs/std/libc.md`: step 11.
- `docs/api/`: regenerated by `make api-docs`.
- No spec, rationale, tour, README or `docs/conventions.md` change: no language feature changes, and the conventions'
  "C names" section already covers doc statements.

---

## Potential Challenges

- **The status macros are defined at two places.** `stdlib.h` defines `WEXITSTATUS` only when `sys/wait.h` was not
  included first; a doc statement's text is keyed by name, so both places show `wait`'s entry where that module is
  loaded.
- **`fdopendir` changes its descriptor.** strace shows glibc 2.39 setting `FD_CLOEXEC` on `fd`; the entry says so, as
  a fact of glibc.
- **`posix_spawn` and its kin return an error number.** Their `Returns:` must not say "-1 with `errno` set", unlike
  `open` beside them.
- **Long families in fcntl.** The `fcntl` commands and the `O_` flags each take a paragraph per member; the budget
  counts them.
- **A newer glibc declares POSIX.1-2024's names**, such as `O_CLOFORK` or `posix_getdents`. The coverage check then
  fails, naming them, which is the intended prompt to document them.

---

## Critical Files

- `plans/implemented/posix-hover-docs.md` and its Implementation Notes, and `lib/std/posix/unistd.cove`,
  `stat.cove`, `mman.cove` and `signal.cove`: the precedent for every entry.
- `plans/implemented/libc-hover-docs.md`, Implementation Notes: decision 17, the homes.
- [tests/project/test_vscode.sh:1674](../tests/project/test_vscode.sh#L1674) to
  [:1911](../tests/project/test_vscode.sh#L1911): the coverage, label and hover checks.
- [lib/std/libc/stdlib.cove:1410](../lib/std/libc/stdlib.cove#L1410): the entries that move.
- [docs/conventions.md:475](../docs/conventions.md#L475): C names; [WRITING.md](../WRITING.md).
- [.agents/ssot/c-standard-library.md](../.agents/ssot/c-standard-library.md) and
  [.agents/ssot/c-name-docs.md](../.agents/ssot/c-name-docs.md).
- POSIX.1-2024's pages `<sys/wait.h>`, `<spawn.h>`, `<fcntl.h>`, `<dirent.h>` and `<limits.h>`
  (`https://pubs.opengroup.org/onlinepubs/9799919799/basedefs/`), the man pages and `/usr/include`: facts only, never
  wording.

---

## Non-Goals

- Names that the four headers bring from other public headers: `sched.h`'s `struct sched_param` in `spawn.h`,
  `sys/types.h`'s typedefs where they come from there, `linux/falloc.h`'s `FALLOC_FL_*` in `fcntl.h`, and
  `sys/resource.h`'s members of `struct rusage`.
- POSIX.1-2024's names that glibc 2.39 does not declare, listed under POSIX's names.
- Moving `limits.h`'s names out of `std::libc::limits` (the owner rule keeps them).
- Text in a program that does not load a name's home module.
- Building these modules under `-U_DEFAULT_SOURCE`: std needs Cove's default flags (plan `default-source`).

---

## Addendum A: The inventory

Measured on 2026-12-16 with glibc 2.39 and clang 20, by Verification's commands, with a release cove of `be622773`,
after Scope's exclusions. "Plain" means declared under Cove's default flags on x86-64, AArch64 and RISC-V 64.

### `std::posix::wait`

- POSIX, plain (21): `idtype_t P_ALL P_PGID P_PID wait waitid waitpid WCOREDUMP WEXITSTATUS WIFCONTINUED WIFEXITED
  WIFSIGNALED WIFSTOPPED WSTOPSIG WTERMSIG WCONTINUED WEXITED WNOHANG WNOWAIT WSTOPPED WUNTRACED`, of which the 13
  `W…` names other than `WCOREDUMP` move from `std::libc::stdlib`.
- Extra, plain (8 and a tag): `P_PIDFD WAIT_ANY WAIT_MYPGRP WCOREFLAG W_EXITCODE W_STOPCODE wait3 wait4`,
  `struct rusage` (declared without members).
- Documented elsewhere: `pid_t`; `siginfo_t`, `union sigval` and the `si_` member macros; `id_t`.

### `std::posix::spawn`

- POSIX, plain (29): `posix_spawnattr_t posix_spawn_file_actions_t POSIX_SPAWN_RESETIDS POSIX_SPAWN_SETPGROUP
  POSIX_SPAWN_SETSCHEDPARAM POSIX_SPAWN_SETSCHEDULER POSIX_SPAWN_SETSIGDEF POSIX_SPAWN_SETSIGMASK posix_spawn
  posix_spawnp posix_spawn_file_actions_init posix_spawn_file_actions_destroy posix_spawn_file_actions_addopen
  posix_spawn_file_actions_addclose posix_spawn_file_actions_adddup2 posix_spawnattr_init posix_spawnattr_destroy
  posix_spawnattr_getflags posix_spawnattr_setflags posix_spawnattr_getpgroup posix_spawnattr_setpgroup
  posix_spawnattr_getschedparam posix_spawnattr_setschedparam posix_spawnattr_getschedpolicy
  posix_spawnattr_setschedpolicy posix_spawnattr_getsigdefault posix_spawnattr_setsigdefault
  posix_spawnattr_getsigmask posix_spawnattr_setsigmask`
- POSIX, G (1): `POSIX_SPAWN_SETSID`
- Extra, plain (8): `posix_spawn_file_actions_addchdir_np posix_spawn_file_actions_addfchdir_np
  posix_spawn_file_actions_addclosefrom_np posix_spawn_file_actions_addtcsetpgrp_np posix_spawnattr_getcgroup_np
  posix_spawnattr_setcgroup_np pidfd_spawn pidfd_spawnp`
- Extra, G (2): `POSIX_SPAWN_USEVFORK POSIX_SPAWN_SETCGROUP`
- Documented elsewhere: `sigset_t`.

### `std::posix::fcntl`

- POSIX, plain (48, a tag, 5 members): `creat fcntl open openat posix_fadvise posix_fallocate AT_EACCESS AT_FDCWD
  AT_REMOVEDIR AT_SYMLINK_FOLLOW AT_SYMLINK_NOFOLLOW FD_CLOEXEC F_DUPFD F_DUPFD_CLOEXEC F_GETFD F_SETFD F_GETFL F_SETFL
  F_GETLK F_SETLK F_SETLKW F_GETOWN F_SETOWN F_RDLCK F_UNLCK F_WRLCK O_ACCMODE O_RDONLY O_RDWR O_WRONLY O_CLOEXEC
  O_CREAT O_DIRECTORY O_EXCL O_NOCTTY O_NOFOLLOW O_TRUNC O_APPEND O_DSYNC O_NONBLOCK O_RSYNC O_SYNC
  POSIX_FADV_DONTNEED POSIX_FADV_NOREUSE POSIX_FADV_NORMAL POSIX_FADV_RANDOM POSIX_FADV_SEQUENTIAL
  POSIX_FADV_WILLNEED`; `struct flock` with `l_type l_whence l_start l_len l_pid`
- POSIX, G (7, a tag, 2 members): `F_OFD_GETLK F_OFD_SETLK F_OFD_SETLKW F_GETOWN_EX F_SETOWN_EX F_OWNER_PID
  F_OWNER_PGRP`; `struct f_owner_ex` with `type pid`
- Extra, plain (17): `FAPPEND FASYNC FFSYNC FNDELAY FNONBLOCK F_EXLCK F_SHLCK F_GETLK64 F_SETLK64 F_SETLKW64 LOCK_EX
  LOCK_NB LOCK_SH LOCK_UN O_ASYNC O_FSYNC O_NDELAY`
- Extra, G (69, 2 members of `struct iovec`, and a tag with 3 members): `AT_EMPTY_PATH AT_HANDLE_FID AT_NO_AUTOMOUNT AT_RECURSIVE AT_STATX_DONT_SYNC
  AT_STATX_FORCE_SYNC AT_STATX_SYNC_AS_STAT AT_STATX_SYNC_TYPE DN_ACCESS DN_ATTRIB DN_CREATE DN_DELETE DN_MODIFY
  DN_MULTISHOT DN_RENAME F_ADD_SEALS F_GET_SEALS F_SEAL_EXEC F_SEAL_FUTURE_WRITE F_SEAL_GROW F_SEAL_SEAL
  F_SEAL_SHRINK F_SEAL_WRITE F_GETLEASE F_SETLEASE F_OWNER_TID F_OWNER_GID F_GETPIPE_SZ F_SETPIPE_SZ F_GETSIG
  F_SETSIG F_NOTIFY F_GET_RW_HINT F_SET_RW_HINT F_GET_FILE_RW_HINT F_SET_FILE_RW_HINT RWF_WRITE_LIFE_NOT_SET
  RWH_WRITE_LIFE_EXTREME RWH_WRITE_LIFE_LONG RWH_WRITE_LIFE_MEDIUM RWH_WRITE_LIFE_NONE RWH_WRITE_LIFE_NOT_SET
  RWH_WRITE_LIFE_SHORT LOCK_MAND LOCK_READ LOCK_RW LOCK_WRITE MAX_HANDLE_SZ O_DIRECT O_NOATIME O_PATH O_TMPFILE
  SPLICE_F_GIFT SPLICE_F_MORE SPLICE_F_MOVE SPLICE_F_NONBLOCK SYNC_FILE_RANGE_WAIT_AFTER SYNC_FILE_RANGE_WAIT_BEFORE
  SYNC_FILE_RANGE_WRITE SYNC_FILE_RANGE_WRITE_AND_WAIT fallocate name_to_handle_at open_by_handle_at readahead splice
  sync_file_range tee vmsplice fallocate64`; `struct file_handle` with `handle_bytes handle_type f_handle`; `struct
  iovec`'s `iov_base iov_len`
- Extra, LG (7, a tag, 5 members): `O_LARGEFILE creat64 fcntl64 open64 openat64 posix_fadvise64 posix_fallocate64`;
  `struct flock64` with its five members
- Documented elsewhere: `F_OK R_OK W_OK X_OK F_LOCK F_TEST F_TLOCK F_ULOCK lockf lockf64 off_t off64_t pid_t`
  (unistd); `mode_t`, the 23 `S_I…` constants, `UTIME_NOW UTIME_OMIT`, `st_atime st_ctime st_mtime`, `struct stat`,
  `struct stat64` (stat); `SEEK_SET SEEK_CUR SEEK_END time_t struct timespec` (libc); the tag `struct iovec` (mman).

### `std::posix::dirent`

- POSIX, plain (20, a tag, 2 members): `DIR DT_BLK DT_CHR DT_DIR DT_FIFO DT_LNK DT_REG DT_SOCK DT_UNKNOWN alphasort
  closedir dirfd fdopendir opendir readdir readdir_r rewinddir scandir seekdir telldir`; `struct dirent` with
  `d_ino d_name`
- Extra, plain (6, 3 members): `DT_WHT IFTODT DTTOIF MAXNAMLEN d_fileno getdirentries`, and the member entries
  `d_off d_reclen d_type` of `struct dirent`
- Extra, G (8, and 4 for `std::libc::limits`): `ino64_t versionsort scandirat getdents64 alphasort64 scandir64 scandirat64 versionsort64`, and
  `_POSIX_FD_SETSIZE _POSIX_HIWAT _POSIX_QLIMIT _POSIX_UIO_MAXIOV`, which go to `std::libc::limits`
- Extra, LG (3, a tag, 5 members): `readdir64 readdir64_r getdirentries64`; `struct dirent64` with its five members
- Documented elsewhere: `ino_t` (stat); the 44 `limits.h` names of `bits/posix1_lim.h`, `bits/local_lim.h` and
  `bits/pthread_stack_min.h`, such as `SSIZE_MAX`, `HOST_NAME_MAX` and `_POSIX_ARG_MAX` (libc::limits).

---

## Addendum B: The estimate per module

| Module | Function entries | Other entries | Doc lines, about | Declaration lines, about | With blank lines, about |
| --- | --- | --- | --- | --- | --- |
| wait | 5, and 2 macro families | 7 | 220 | 15 | 250 |
| spawn | 29 | 5 | 600 | 40 | 680 |
| fcntl | 16 | 40 | 800 | 70 | 900 |
| dirent | 17, and 1 macro family | 14 | 420 | 30 | 480 |
| **Total** | **67, and 3 macro families** | **66** | **about 2,040** | **about 155** | **about 2,310** |

A function entry runs about 18 lines, as in plan posix-hover-docs' modules; a family with a paragraph per member runs
longer. The budget of 2,800 allows the 20 % by which that plan's text outgrew its estimate.

---

## Addendum C: `Cost:` lines

Measured with strace on glibc 2.39, x86-64, on 2026-12-16:

| Functions | `Cost:` |
| --- | --- |
| `open openat creat fcntl posix_fadvise readahead` | One system call. |
| `posix_fallocate` | One system call, `fallocate`. Step 9 reads glibc 2.39's fallback where the file system refuses it, and the line names it. |
| `opendir` | Two system calls in glibc 2.39, `openat` and `fstat`, and one allocation for the stream. |
| `fdopendir` | Three system calls in glibc 2.39: `fstat`, and two `fcntl`, the second setting `FD_CLOEXEC` on `fd`; and one allocation. |
| `readdir readdir_r readdir64 readdir64_r` | No system call while the stream's buffer holds entries; else one, `getdents64`, which refills it. |
| `telldir dirfd` | No system call. |
| `seekdir rewinddir` | One system call, `lseek`. |
| `closedir` | One system call, `close`, and the stream's memory freed. |
| `scandir` | `opendir`'s calls, one `getdents64` per buffer of entries and one more at the end, and `close`; one allocation per entry kept, and a sort of the kept entries. |
| `posix_spawn` | Three system calls in the parent, `clone3` among them, which returns once the child has called `execve` or failed; in the child, one system call per file action and attribute, two for the signal mask, and `execve`. |
| `posix_spawnp` | As `posix_spawn`, with one `execve` per directory of `PATH` tried, until one succeeds. |
| `posix_spawnattr_*`, `posix_spawn_file_actions_init`, `posix_spawn_file_actions_destroy` | No system call. |
| `wait waitpid` | One system call, `wait4`, which waits for a child unless `WNOHANG` is given. |
| `waitid` | One system call, `waitid`, which waits likewise. |
| the `W…` macros, `IFTODT DTTOIF` | No call: a few operations, which the C compiler inlines. |

Still to measure in step 9: `posix_spawn_file_actions_add*` (allocation by glibc), `pidfd_spawn pidfd_spawnp`,
`wait3 wait4`, `alphasort versionsort`, `getdirentries getdents64`, `scandirat`, `fallocate`, `name_to_handle_at`,
`open_by_handle_at`, `splice tee vmsplice sync_file_range`, and the `*64` functions.

---

## Notes

[^precedent]: The search for precedent found one kind of entry for C names of POSIX headers: plan posix-hover-docs'
    entries in `lib/std/posix/`, which follow plan libc-hover-docs' house style. The four new modules are the same kind
    of module (one header, `import c` and `export c`, no Cove code), written by plans std-path-and-fs and std-os with
    "The POSIX manuals describe them." in place of entries. No new pattern is needed.

[^homes]: Decision 17 moved 25 names and tags, all types or tags declared by `bits/types/` files or repeated by several
    public headers, so "most builds" and "the owning header" never disagreed. They first disagree for `dirent.h`, which
    includes `bits/posix1_lim.h` only to define `MAXNAMLEN`. POSIX.1-2024 defines those names in `<limits.h>`, and
    glibc's file says "use <limits.h> instead". Text for `SSIZE_MAX` in a directory module would also leave a program
    that imports `std::libc::limits` alone with glibc's comment. Every home already chosen is the same under both
    rules, which Addendum A's "Documented elsewhere" lines confirm name by name. The owner rule is this plan's choice;
    the report puts it to the user as a question decided as recommended.

[^old-limits]: POSIX.1-2024's `<limits.h>` page, read on 2026-12-16, defines none of the four. glibc keeps them under
    `!defined __USE_XOPEN2K || defined __USE_GNU` in `bits/posix1_lim.h`. `std::libc`'s own coverage check runs only
    under Cove's default flags, so it never met them; the `std::posix` check meets them through `dirent.h` under
    `-D_GNU_SOURCE`.

---

## Implementation Notes

- **Inventory (step 1).** The inventory, rerun over the nine builds of Addendum A after the entries were written, gives
  the counts of its table exactly (wait 52 names and 2 tags, spawn 41, fcntl 194 names and 8 tags, dirent 86 names
  and 2 tags, besides the reserved names the coverage check leaves out), and every in-scope name and tag has a
  `[[doc(…)]]` in `lib/std/libc/` or `lib/std/posix/`. No difference to record.
- **Cost lines measured in step 9** (strace, glibc 2.39, x86-64, `-D_GNU_SOURCE`), where they differ from or add to
  Addendum C:
    - `posix_spawn`: five system calls in the parent, not three: `mmap` and `munmap` of the child's stack, two
      `rt_sigprocmask`, and `clone3` (`CLONE_VM | CLONE_VFORK | CLONE_CLEAR_SIGHAND`); a program that cannot be run
      returns `ENOENT` after a `wait4` that reaps the child (exit status 127). The entry says so.
    - `posix_spawn_file_actions_addclose`, `addopen`, `addclosefrom_np` and `addtcsetpgrp_np` make one system call
      each (`prlimit64`, which reads the descriptor limit), `adddup2` two, `addchdir_np` and `addfchdir_np` none; the
      list of actions grows by an allocation every eighth action, and `addopen` and `addchdir_np` copy the path.
      `adddup2` of a descriptor onto itself clears `FD_CLOEXEC` in the child (measured).
    - `pidfd_spawn`, `pidfd_spawnp`: as `posix_spawn`, with `CLONE_PIDFD`, and on the first call a `waitid` that probes
      for `P_PIDFD`.
    - `wait3`, `wait4`: one system call, `wait4`.
    - `getdirentries`: two system calls, `lseek` (`SEEK_CUR`) and `getdents64`.
    - `scandirat`: as `scandir`, from `openat` on the directory descriptor.
    - `posix_fallocate`: on a file system that refuses `fallocate` with `EOPNOTSUPP` (measured on WSL's drvfs),
      glibc 2.39 falls back to `fcntl`, `fstat` and `fstatfs`, then one `pwrite` of a zero byte per block of the
      range. The entry says so.
    - `open64`, `creat64`, `fcntl64`, `posix_fadvise64`: the system calls of the functions without `64`.
- **Originality (step 10).** The six-word comparison found runs in the access modes, `O_NOCTTY`, `DN_RENAME`, the
  `F_OFD_*` sentence and the order of `posix_spawn`'s file actions; each was rewritten. The runs left are fixed terms,
  such as a constant's name with its header's own words for it ("the file descriptor flag").
- **Facts checked against sources the plan did not name.** `F_GET_FILE_RW_HINT` and `F_SET_FILE_RW_HINT` were removed
  in Linux 5.18 (commit 7b12e496, checked with GitHub's compare API), and fail with `EINVAL` since; `LOCK_MAND` is
  ignored by Linux, which returns success; `F_EXLCK` and `F_SHLCK` are refused with `EINVAL` (`assign_type` in Linux's
  `fs/locks.c`).
- **Test lines (step 8).** The test diff counts 27 code lines against the budget of 25: reading `posixHeaders` from
  `lib/std/posix/` takes five, the `W` names one more for each line they start, and `IFTODT`'s own sample one.
- **Base failures.** At the base `be622773`, `test_vscode.sh` fails in a keyword hover, in the coverage asserts of
  `std::libc` and `std::posix`, and in `posixhover`'s `st_mtime`, because C-name doc keys now follow C's name spaces;
  another branch fixes them, and this branch is to be rebased onto it. This branch's checks use the new keys (the hover
  of `d_type` as `struct dirent.d_type`). Checked by running this branch's `test_vscode.sh` merged with
  `feature/api-docs-checks`' fix at `e4e0cac9`, `st_mtime`'s hover left out: it passes.
- **Doc format.** `gen_api.py --doc-format` found one fault, `IFTODT, DTTOIF` naming two parameters where each macro
  takes one; the family's one item is now labelled `` `mode`, `dirtype` ``, as a family's `Returns:` labels are.
- **Manual checks of Expected Behaviour**, run on 2026-12-16 with this branch's release cove and `test_vscode.sh`
  merged with `feature/api-docs-checks`' fix, in scratch copies:
    - Hover on `struct iovec` under `-D_GNU_SOURCE`, with `fcntl` and `mman` imported, shows mman's entry naming
      `sys/mman.h`, `fcntl.h` and `sys/uio.h`; on `iov_base` and `iov_len`, fcntl's member entry.
    - Hover on `readdir64` under `-D_LARGEFILE64_SOURCE` shows the LG `*64` entry with its class sentence; on
      `splice` under `-D_GNU_SOURCE`, its entry with the G sentence.
    - Hover on `WNOHANG` in a program importing only `std::libc` shows glibc's comment, "Don't block waiting.", the
      recorded gap; on `SSIZE_MAX` with `std::libc` and `dirent` loaded, `std::libc::limits`' text.
    - Step 2's check: with `dirent.cove` as at the base, the coverage check fails naming `dirent.h`'s 26 names.
      With `waitid`'s entry removed, it fails naming `waitid`. With a new `lib/std/posix/xattr.cove` that imports
      `sys/xattr.h` and documents nothing, it fails naming the header's 14 names, with no change to the test.
- **Audit round 1 fixes.**
    - Text that holds only for glibc 2.39 under a POSIX citation (`FD_CLOEXEC` as "the one descriptor flag",
      `F_GETFD`'s result, "one of the three" access modes) now says so and names what POSIX.1-2024 adds
      (`FD_CLOFORK`, `O_EXEC`, `O_SEARCH`). Invariant: an entry citing POSIX states POSIX's facts, and a glibc- or
      Linux-only fact names glibc or Linux (plan libc-hover-docs' rule); the other `only`/`exactly`/`every` claims of
      the four modules were read again and hold.
    - The ssot's user-decision paragraph no longer lists the `W…` names, whose move is a plan choice pending review;
      the Plan choices bullet says it, and the Known gaps line keeps the gap. Invariant: Decisions hold only the
      user's decisions.
    - Facts corrected beside them: glibc's `__spawn_valid_fd` refuses a descriptor at or above the limit, not one past
      it; `posix_spawn_file_actions_destroy` frees `addchdir_np`'s copy too; `bits/posix1_lim.h` declares the four
      limits also where no feature-test macro asks for POSIX.1-2001 or later; the posix guide says that a shared
      name's text shows where its module is loaded; the libc guide names the module its last sentence means.
- **Factual advisories fixed after the final round** (the coordinator's request), each checked against glibc 2.39's
  source (tag `glibc-2.39` and the `release/2.39/master` branch), its installed and cross headers, and POSIX.1-2024:
    - `posix_fallocate`'s fallback (`sysdeps/posix/posix_fallocate.c`) steps by the file system's block size, at most
      4,096 bytes, and before the file's end reads a byte and writes only where it is 0; the `Cost:` now says so.
    - `pidfd_spawn`'s `pidfd` may be null (the header's comment and `__nonnull ((2, 5))`); `__spawni` then still opens
      the pidfd and stores it nowhere (`if ((ec == 0) && (pid != NULL))`), so the descriptor stays open. The entry says
      so. `pidfd_spawnp`'s header requires `pidfd`, so its entry is unchanged. The failed-`execve` leak of the 2.39
      tag is fixed on the release branch that distributions ship, so no entry mentions it.
    - `O_LARGEFILE` is 0 on x86-64, AArch64 (LP64) and RISC-V 64 (`__O_LARGEFILE` in each `bits/fcntl.h`).
    - `struct rusage` cites POSIX `<sys/resource.h>`, which defines it with `ru_utime` and `ru_stime`; `ru_maxrss` is
      Linux's.
    - `F_GETFD`'s result is the kernel's, so its scope is "on Linux".
- **Documentation and cosmetic fixes** (user decision 2026-12-16: "Fix documentation problems and cosmetic items"):
    - A family's `Returns:` item labels one type per member, as docs/conventions.md (C names) says and most of
      `std::libc` and `std::posix` do: `alphasort64`'s and `creat64`'s families no longer give one `int` for all.
    - The four obsolete `limits.h` names' condition is exact, in the ssot and in their entry: `bits/posix1_lim.h`'s
      `#if !defined __USE_XOPEN2K || defined __USE_GNU`, reached through `limits.h` only under `__USE_POSIX`: that
      is `_GNU_SOURCE`, or a POSIX older than POSIX.1-2001 asked for, `_POSIX_C_SOURCE` below 200112L and
      `_XOPEN_SOURCE`, if set, below 600. Cove's `-D_DEFAULT_SOURCE` makes `_POSIX_C_SOURCE` 200809L, so under
      Cove's default flags adding `-D_GNU_SOURCE` declares them (checked with clang 20 and glibc 2.39's headers).
    - Tag entries follow `std::posix::stat`'s order: `struct flock64`'s entries come right after `struct flock`'s, and
      `struct dirent64`'s members are listed in the order of `struct dirent`'s entries.
    - `IFTODT`'s `Returns:` label is `unsigned int`, the type of a call with a mode (`mode_t`), as the label of a
      function-like macro says the type of a call with the arguments its parameters describe; `test_vscode.sh` now
      calls it with `info.st_mode`, not an `int`, and fails on the old `int` label (seen).
    - `F_GETFD`'s entry already said "on Linux"; unchanged. The label `` `mode`, `dirtype` `` of `IFTODT, DTTOIF`
      stays, as `--doc-format` requires.
- **Pending user review.**
    - The owner rule for a name that several headers declare — chose the header that owns it (`SSIZE_MAX` in
      `std::libc::limits`, the `W…` names in `std::posix::wait`) because a program that imports the owner alone then
      sees Cove's text, and every earlier home is the same under both rules.
    - Moving `sys/wait.h`'s 13 names from `std::libc::stdlib` to `std::posix::wait` — chose to move them, by the owner
      rule; a program importing `std::libc` without `std::posix::wait` sees glibc's comment, recorded as a known gap.
    - The four obsolete `limits.h` names (`_POSIX_FD_SETSIZE`, `_POSIX_HIWAT`, `_POSIX_QLIMIT`, `_POSIX_UIO_MAXIOV`)
      — chose an `optional` entry in `std::libc::limits` saying POSIX.1-2024 does not define them, because
      `dirent.h` brings them under `-D_GNU_SOURCE` and the coverage check meets them there.
    - Splitting `struct iovec` — chose the tag's text in `std::posix::mman` and the members' in `std::posix::fcntl`,
      which defines them for `vmsplice`, because `sys/mman.h` declares only the tag.
    - `id_t` — chose to keep its text in `std::libc::stdlib`, its home under decision 17, because `sys/wait.h`
      declares it itself only on x86-64 and RISC-V 64, while `sys/types.h` declares it in all six builds.
