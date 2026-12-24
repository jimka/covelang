---
depends-on: [doc-examples-groundwork]
---

# Examples for std::posix Files and Processes — Implementation Plan

## Overview

The functions of five POSIX headers get their examples: 207 doc statements, of which 49 are declared only under `-D_GNU_SOURCE`.

This is a group plan of phase 1. It is carried out as [How a group plan is carried out](implemented/doc-examples-groundwork.md#how-a-group-plan-is-carried-out) says; that section moves with its plan to `plans/implemented/` and is required reading. This plan adds the worklist, the hazards and the budget.

**Budget:** 4,000 lines added under `lib/std`, a hard limit, for 207 examples. The pilot's examples took 17.4 lines each, the three lines around the code included. No line of code changes, and `docs/api/` is generated and not counted.

---

## Architecture Decisions

The precedent is the pilot, [implemented/doc-example-section.md](implemented/doc-example-section.md).

### `exec` functions run in a child

Each `exec` example forks, calls `execv("/bin/sh", …)` or its sibling in the child, then `_exit(127)`, and the parent tests the status that `waitpid` gives. This was tried under AddressSanitizer. `vfork` and `_Fork` work the same way with `_exit`.

### `crypt` brings its library in the example

glibc declares `crypt` and does not define it. The example imports `c "crypt.h" pkg "libxcrypt"` as the example of `pkg` in [src/lex/words.h](../src/lex/words.h) does. This was tried and links.

### A call that sets an ID sets the one it has

`setuid(getuid())` and its seven siblings are always allowed. The comment says that a program started by root would name another user.

### What sets near-identical functions apart

| Family | What each example shows |
| --- | --- |
| `execl`, `execle`, `execlp`, `execv`, `execve`, `execvp`, `execvpe`, `fexecve`, `execveat` | a list or an array of arguments; the `p` forms: a name found through `PATH`; the `e` forms: an environment the script prints back by its exit status |
| `link`, `linkat`; `unlink`, `unlinkat`; `stat`, `fstatat`; and the other `at` forms | a path relative to an open directory, which `AT_FDCWD` or a changed working directory does not touch |
| `dup`, `dup2`, `dup3` | the lowest free number; a chosen number; the close-on-exec flag set in one step |
| `read`, `pread` | the offset moves; it does not |
| `fsync`, `fdatasync` | the same small file, with a comment on what each promises to have written |
| The `64` forms, such as `pread64` | an offset above 4 GB in a sparse file, which `ftruncate` makes without using space |
| `getresuid`, `setresuid`, `setreuid`, `seteuid` | the IDs before and after the call |

### Examples that do not run

| Name | Why |
| --- | --- |
| `unistd::pause` | waits for a signal, and one that comes before the call is missed |
| `unistd::daemon` | the process goes on in the background, detached from the test |
| `unistd::sync`, `syncfs` | wait for other programs' data to be written |
| `unistd::getpass`, `tcgetpgrp`, `tcsetpgrp` | need a terminal |
| `unistd::gethostid` | may ask a name server |
| `unistd::acct`, `chroot`, `sethostid`, `sethostname`, `setdomainname`, `vhangup` | need a privilege |
| `fcntl::open_by_handle_at` | needs a privilege |

Every other example runs.

---

## Worklist

Counted from the index on 2026-12-24. `--doc-format` prints the names of a module once it is in `EXAMPLE_MODULES`.

| Module | Doc statements | Of these, only under `-D_GNU_SOURCE` |
| --- | --- | --- |
| `std::posix::unistd` | 127 | 20 |
| `std::posix::fcntl` | 16 | 10 |
| `std::posix::dirent` | 18 | 5 |
| `std::posix::stat` | 21 | 2 |
| `std::posix::mman` | 25 | 12 |
| **Total** | **207** | 49 |

## Ordered Implementation Steps

1. Take the modules in the order of the worklist. For each: add it to `EXAMPLE_MODULES`, write its examples, and run `make test ONLY='api/examples'`. Check: `python3 -B tools/docs/gen_api.py --doc-format build/release/cove <module>` prints nothing.
2. For each, also run `make test ONLY='api/posix-gnu'`, which requires the hidden names' examples.
3. Do the comment review over all of them.
4. Run `make PROFILE=release api-docs` and commit `docs/api/` alone.
5. Write the Implementation Notes: the comments read and changed, names added to the list above, findings in std.

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/posix/dirent.cove` |
| Modify | `lib/std/posix/fcntl.cove` |
| Modify | `lib/std/posix/mman.cove` |
| Modify | `lib/std/posix/stat.cove` |
| Modify | `lib/std/posix/unistd.cove` |
| Modify | `tools/docs/gen_api.py`: lines of `EXAMPLE_MODULES`, and of `NO_EXAMPLE` if one is needed |
| Modify | `docs/api/`, by `make api-docs` |

## Verification

- `make test ONLY='api* tools project/test_vscode'` passes.
- `git diff -U0 <start> -- lib | grep '^[-+][^-+]' | grep -v '^+ *\*'` prints nothing but the opening and closing lines of one-line comments that became blocks, so no code changed.
- `git diff --numstat <start> -- lib` against the budget.
- `grep -c 'Example (not run):'` over the files gives 15 in all: the names above.

## Potential Challenges

- **Optional calls.** `pkey_alloc` failed with `ENOSPC` on the development machine. The five `pkey_` functions, `process_madvise`, `process_mrelease`, `mlock2`, `name_to_handle_at`, `fallocate` and `copy_file_range` test the result, and assert more only where it worked.
- **`alarm` and `ualarm`** replace the test's time limit. Assert the result of the second call, not of the first.
- **`closefrom` and `close_range`** start at a descriptor the example opened last.
- **`setsid`, `setpgid`, `setpgrp` and `nice`** run in a child.
- **`getlogin`, `ttyname`, `ttyslot` and their `_r` forms** find nothing without a terminal. Handle both results.
- **`profil`** stops with a null buffer by its doc comment, but glibc declares that argument non-null, so clang rejects a literal null. Show starting it only, and record the disagreement as a finding.
- **`revoke` and `setlogin`** always fail with `ENOSYS`, as their doc comments say; that is what their examples show.
- **`mknod`** makes a FIFO, which needs no privilege.
- **Directory order** is not promised: `scandir` with `alphasort`, or count the entries.
- **A file's name in `/proc` or `/dev`** may be missing in a container; use files the example makes.

## Critical Files

- [doc-examples-groundwork.md](implemented/doc-examples-groundwork.md): the common part.
- [docs/conventions.md](../docs/conventions.md#examples-and-markdown).
- The pilot: [lib/std/pool.cove](../lib/std/pool.cove), [lib/std/os.cove](../lib/std/os.cove), [lib/std/posix/wait.cove](../lib/std/posix/wait.cove).

## Non-Goals

- Changes to std's behaviour, and changes to other sections of a doc comment.
- Changes to documents other than this plan: `doc-examples-required` updates them once.
- Examples for the modules' C types, constants and trait impls, which need none.

## Implementation Notes

Deviations, each open to the user's review:

- **`mman::shm_open` and `mman::shm_unlink` do not run.** The plan's list does not name them. A shared memory object is a file under `/dev/shm`, which is outside the example's own directory: a test that stops halfway leaves it behind, and its fixed name may meet another program's. So 17 examples do not run, not 15.
- **The examples add 4,071 lines** to `lib/std`, against 4,000: 19.7 lines each. `git diff --numstat` says 4,079 added and 8 removed, since it pairs some lines wrongly; with `--patience` it says 4,071 and none. The cuts left are the clean-up of files and the tests of results, which the conventions ask for.
- **`unistd::nice`, `setsid`, `setpgrp`, `closefrom` and `close_range`** run in a child, as the plan says. For the last two the child is also their usual place, before an `exec`.
- **`unistd::setpgid`** moves a child from the parent, and signals that child alone, not its group.
- **`dirent::readdir64`'s example does not compare `d_ino` with `st_ino`.** The two may differ on an overlay file system, which containers use.

Findings:

- **`profil`:** its doc comment says that a null `buf` stops the sampling. glibc declares `buf` non-null, so clang rejects a literal null, and UBSan reports a null variable. The example only starts the sampling. No text was changed.
- **The linker warns** about the examples of `getwd`, `revoke` and `setlogin`, and clang about those of `getwd` and `readdir_r`. Neither fails the check.
- **`NO_EXAMPLE` got no new name.** No bug was found in the documented behaviour.
- **The five `pkey_` examples** took only the branch without protection keys on the development machine, whose `pkey_alloc` fails.

The comment review read the 303 comment lines of the 207 examples, and changed 8. The audit read them all again, and its fixes changed or added 15; there are 308 now.

The audit took two rounds. The first had six blocking findings, all fixed in the examples:

- `chroot`, `setgid` and `setresgid` said nothing of root's supplementary groups. `chroot` now calls `setgroups`.
- The parent in `pipe` kept the end to write open while it read, so a child that wrote nothing left it waiting for ever.
- `vhangup` did not ignore the `SIGHUP` that a login program itself gets.
- `getresuid` printed its message also where `geteuid` shows the saved ID.
- `tcgetpgrp` and `ttyname` gave a wrong cause for a failure.
- `seekdir` copied a name with `strcpy`, which may be longer than its buffer on some file systems.

The second round had none. `scandir`'s example, found meanwhile, removed every `.log` file of the working directory; it now works in a directory of its own, and so do the other examples that count a directory's entries exactly.
