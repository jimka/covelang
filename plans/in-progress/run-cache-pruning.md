# Run Cache Pruning — Implementation Plan

## Overview

`cove run` on a file keeps its build in `<cache home>/cove/run/<digest>/`, and nothing removes these directories. The user's cache holds 19,583 of them, 405,000 files and directories, 8.4 GB (2026-12-26). After this plan a `cove run` that changed its own directory removes others once all of them hold more than 1 GiB, until they hold at most 768 MiB.

The work is in `run_build_dir` and `build_and_run` ([src/main.cpp:877](src/main.cpp#L877)) and `lock_build` ([src/project/test_runner.cpp:400](src/project/test_runner.cpp#L400)). It follows `HeaderReader::prune_cache` ([src/sema/c_headers.cpp:4055](src/sema/c_headers.cpp#L4055)).

**Size budget (hard):** 90 added lines in `src/`, comments and blank lines included.

---

## Architecture Decisions

### User decisions (2026-12-26)

1. The limit and what pruning leaves are the header cache's `CACHE_LIMIT` and `CACHE_KEEP`.
2. Directories whose script no longer exists go first, then those run longest ago. Each directory records its script's path and when it last ran.
3. Pruning happens only after a `cove run` that compiled something.
4. A directory that another `cove run` is using is skipped.

### The constants are shared, the pruning is not

`CACHE_LIMIT` and `CACHE_KEEP` move to `src/support/source.h`, beside `cache_home`. The two prunings differ in all else: one removes files by time, the other locked directories by script and time.

### A file `size` holds the total

`cove/run/size` holds one number, the bytes of all the directories. Each run adds what its own directory grew by, under a lock held for that moment only. Only when the number passes `CACHE_LIMIT` does the run measure every directory, prune, and write the measured total.[^walk] A missing or unreadable `size` counts as more than `CACHE_LIMIT`, so the first compiling run measures.

A run whose directory did not change size adds nothing and never prunes. An unchanged script therefore never does.

`run_build_dir` counts a directory when it creates it, so those that `cove check` makes count too. Sizes are apparent sizes (`st_size`) of files and directories.

### A file `script` holds the path, and its time the last run

`run_build_dir` writes the absolute path it takes the digest of to `<digest>/script`, and only touches the file when it is there. A directory was last used at the newest modification time of anything in it. The rule serves directories from before this change too: they have no `script`, so they count as having one that exists, at their newest file's time.

| Directory | Script | Newest time | Goes |
|---|---|---|---|
| A | gone | today | first |
| B | not recorded | 5 days ago | second |
| C | exists | 3 days ago | third |
| D | exists | an hour ago | last |

Only times of files are compared with each other, never with the clock. A clock stepped back 3 s can swap two directories used within 3 s of each other, which does no harm.

A script counts as gone only when the system says that its path does not exist. An error such as a denied permission does not count. A file system that is not mounted makes its scripts look gone, so they may compile again. A script reached through a symbolic link is recorded by the link's path.

### Lock files go with their directory

`lock_file` opens and locks a path, then checks that the path still names the file it locked, else tries again. Pruning locks with `LOCK_NB`, removes the directory, then the lock file, then lets go. A run that waited for that lock sees that the file is gone and locks the new one. `run_build_dir` therefore locks before it creates the directory, no longer after.

A run holds its own directory's lock, so its own pruning skips it like any other in use. Two prunings at once each lock a directory before they remove it.

`cove check` on a file takes no lock. It makes the directory it needs again when it is gone (`HeaderReader`), so pruning cannot fail it.

---

## Ordered Implementation Steps

1. `tests/project/test_run_cache.sh`: the cases of _Expected Behaviour_. It fails.
2. `src/support/source.h`, `src/sema/c_headers.cpp`: move the two constants.
3. `src/project/test_runner.{h,cpp}`: `int lock_file(const std::string &path, int how)`, which `lock_build` uses.
4. `src/main.cpp`: `run_build_dir` takes whether to lock, locks, creates `bin` and `c`, records the script and counts a new directory. New `measure_dir`, `count_run_size`, `prune_run_dirs`; `build_and_run` measures before and after the build, also after a failed one.
5. Measure a synthetic cache of 19,500 directories, cold and warm.
6. Documentation.

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `tests/project/test_run_cache.sh` |
| Modify | `src/main.cpp`, `src/project/test_runner.h`, `src/project/test_runner.cpp`, `src/support/source.h`, `src/sema/c_headers.cpp` |
| Modify | `docs/build/commands.md`, `docs/rationale/scripts.md` |
| Modify | `ARCHITECTURE.md`, `.agents/ssot/scripts.md` |

## Expected Behaviour

One table: each row a directory with its size (a sparse file), script, age, whether it is locked, and whether it is there after a run that compiled.

- Above the limit: the order of the table above, stopping at 768 MiB; a locked directory whose script is gone stays; the run's own directory stays; the lock file of a removed directory is gone, that of a kept one is not.
- A path with a newline or a byte that is not UTF-8 is found to exist.
- At the limit or below, nothing goes.
- An unchanged script's run prunes nothing, whatever `size` says.
- A run that waits for a lock while the directory is removed builds and runs.

## Verification

`make test ONLY='project/test_run_cache project/test_scripts project/test_c_header_cache project/test_check'`, `make lint`, and the measurement of step 5.

## Documentation Impact

`docs/build/commands.md` (Scripts): the layout, the rule, what a pruned running program loses. `docs/rationale/scripts.md`: the cost.

## Non-Goals

- No setting for the limit, as for the header cache.
- No message when directories are removed: it is only a cache.
- A build that is killed leaves its files uncounted until the next time every directory is measured.

## Notes

[^walk]: Reading the size of every file of the user's cache takes about 2 s in Python with a warm cache, too much for
    each compiling run. With `size`, the walk happens after 256 MiB of growth, over a cache of about 1 GiB.
    One number per directory instead would still open 20,000 files at each compiling run.

## Implementation Notes

Pending review by the user:

- **Size.** The branch adds 110 lines to `src/` against the budget of 90, and removes 22. Of the 110, 72 are code, 9 are the two constants, which moved.
- **Lock files stay.** The plan removed a lock file with its directory and gave `lock_file` a check that the path still names the locked file. That took some 25 lines more. An empty file per script ever run stays instead, and `lock_build` is unchanged. `run_build_dir` still locks before it creates the directory, since a run may wait while the directory is removed.
- **`cove check` neither records nor counts.** `docs/build/commands.md` (Checking) promises that it writes nothing but the header cache. The empty directories it makes are counted when every directory is measured, and pruned by their time.
- **`script` is written at every run,** not touched, which is one statement instead of two.
- **`size` stays locked while a run prunes,** so others that compiled wait, then find the total below the limit. Two prunings never overlap.

Measured on 2026-12-26 with a release build, other work running beside it, `h.cove` importing `std::io`. The synthetic cache had 19,500 directories, 410,000 entries, 8.3 GB. A cold cache could not be measured, since dropping the system's caches needs root.

| Run | Time |
|---|---|
| Unchanged, empty cache / after pruning | 80 ms / 79 ms |
| Edited, empty cache / after pruning, below the limit | 177 ms / 181 ms |
| Edited, all 1,840 directories measured, nothing to remove | 354 ms |
| First run, 19,500 directories measured and 17,660 removed | 10.8 s |

The last row happens once, for a cache from before this change. Afterwards the directories are measured once per 256 MiB or more of growth, over about 1 GiB.
