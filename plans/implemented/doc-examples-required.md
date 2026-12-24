---
depends-on: [doc-examples-groundwork, doc-examples-containers, doc-examples-libc, doc-examples-posix-files, doc-examples-math, doc-examples-posix-network, doc-examples-text, doc-examples-system]
---

# Examples Required in Every Module — Implementation Plan

## Overview

This plan ends the chain that [doc-examples-groundwork](../implemented/doc-examples-groundwork.md) starts. Every module of `lib/std` has its examples by now. The plan deletes `EXAMPLE_MODULES`, the list of finished modules, so that every public declaration needs an example. It then brings the documents up to date for the whole chain, and tests the chain once in full.

It is carried out on the tip of the chain, after all seven group plans.

**Budget,** each a hard limit:

| Part | Lines |
| --- | --- |
| `tools/docs/gen_api.py` | 10 added, 85 removed |
| `tests/run.sh` | 5 added, 5 removed |
| `tests/project/test_api_docs.sh`, `test_impl_grid.sh` | 15 added, 5 removed |
| Documents written by hand, decision files included | 60 added |
| `docs/api/` | generated, not counted |

---

## Architecture Decisions

### The precedent is how `Cost:` became required

[implemented/doc-cost-section.md](../implemented/doc-cost-section.md) made its section required in its last step, once all of std had it. This plan does the same.

### The rule holds for all of `lib/`

`doc_faults` requires an example of every public function, struct, union, enum and variable, and of every doc statement of a C function or function-like macro, in any module of `lib/`. `NO_EXAMPLE` stays: it is the list of exceptions, each with its reason.

### Two test scripts turn the rule off in their copy of the generator

`test_api_docs.sh` and `test_impl_grid.sh` run a copy of `gen_api.py` on small libraries of their own, which hold about 60 declarations without an example. Their subject is the pages, not examples. Each script changes its copy with `sed` so that nothing requires an example, and checks with `grep` that the change took. `test_api_docs.sh` copies the original again before its cases on required examples.[^fixtures]

---

## Ordered Implementation Steps

1. **The fixtures.** After the `cp` of `gen_api.py` in [tests/project/test_api_docs.sh:17](../../tests/project/test_api_docs.sh#L17) and [tests/project/test_impl_grid.sh:19](../../tests/project/test_impl_grid.sh#L19), add:

    ```bash
    # The fixture's declarations have no examples, which its cases are not about.
    sed -i 's/ if required and not blocks else/ if False else/' "$root/tools/docs/gen_api.py"
    grep -qF ' if False else' "$root/tools/docs/gen_api.py"
    ```

    In `test_api_docs.sh`, the line that adds `std::bind` and `std::geo` to `EXAMPLE_MODULES` becomes the `cp` of the original. The groundwork's `sed` for `NO_EXAMPLE` stays after it. Bring the comment above it up to date.
2. **The rule.** Delete `EXAMPLE_MODULES` and its comment from `tools/docs/gen_api.py`, and `listed` with its two uses in `doc_faults`. Its docstring says "required of the public ones that docs/conventions.md names". Check: `grep -rn EXAMPLE_MODULES tools tests docs/*.md .agents CLAUDE.md` finds only text that step 5 changes.
3. **The rule holds.** `python3 -B tools/docs/gen_api.py --doc-format build/release/cove` prints no fault, and neither does the form with `--cflag -D_GNU_SOURCE` for `std::posix`. A fault here is a declaration that no group plan covered, such as one that `main` gained meanwhile: write its example.
4. **The other processors and builds.** Write the examples once more with `--examples` and run them, by hand, in the four builds of [Verification](#verification).
5. **The documents.** See [Documentation Impact](#documentation-impact).
6. **The API pages.** Run `make PROFILE=release api-docs`.
7. **The full run.** Run `make test FRESH=1` once, through the memory guard. Compare the time of `api/examples` with that of `std debug`. If `api/examples` takes longer, move its `start_check` line in `tests/run.sh` before `start_std_runs 0`, since the longest check starts first there. If its memory exceeded 1,400 MB, raise the class `examples` to the measured value plus 15 %.

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `tools/docs/gen_api.py` |
| Modify | `tests/project/test_api_docs.sh`, `tests/project/test_impl_grid.sh` |
| Modify | `tests/run.sh`, only as step 7 says |
| Modify | `docs/conventions.md`, `docs/std/README.md`, `CLAUDE.md`, `tests/CLAUDE.md` |
| Modify | `.agents/ssot/code-conventions.md`, `std-doc-comments.md`, `c-name-docs.md`, `README.md` (all in `.agents/ssot/`) |
| Modify | `docs/api/`, by `make api-docs` |

## Expected Behaviour

| Case | Result | Tested by |
| --- | --- | --- |
| Public function without an example, in any module | `no Example: section` | `test_api_docs.sh`, the list `needed` as today |
| `static` or `_` name, trait impl's function, typedef, field, enumerator, constant | no fault | `test_api_docs.sh`, as today |
| A name of `NO_EXAMPLE` | no fault | `test_api_docs.sh`, from the groundwork |
| `Pool::add`'s example deleted | `api-docs` and `api/examples` fail and name `lib/std/pool.cove` | by hand, undone |

## Verification

- `make test ONLY='api* tools project/test_api_docs project/test_impl_grid project/test_vscode docs/*'`, then the full run of step 7. The chain changes nothing under `src/`, so `make test-checked` is not needed.
- The examples in four more builds. Take the project that `--examples` writes, `gnu` included, and remove `-fsanitize=address,undefined` from its `cove.project`:

    | Build | How |
    | --- | --- |
    | optimized, with asserts | `cove test --release --cflag -UNDEBUG` |
    | portable code | the same with `--cflag -DCOVE_STD_NO_RUNTIME_SIMD` |
    | AArch64, under QEMU | `--target=aarch64-linux-gnu` in `cflags` and `ldflags`, `QEMU_LD_PREFIX=/usr/aarch64-linux-gnu`, `QEMU_CPU=max`, `--timeout 60` |
    | RISC-V 64, under QEMU | the same with `riscv64-linux-gnu` |

    Tests that mock are skipped in the release builds. Leave out under QEMU the examples whose package the cross toolchain lacks: `std::text::simdutf`'s and `crypt`'s. A system call that QEMU does not carry out is no fault of the example; name each such example in the Implementation Notes.
- `grep -rc 'Example (not run):' lib/std` adds up to 44, the 43 names of the group plans and `os::exec`, plus those that the Implementation Notes of a group plan add.
- `git diff --numstat <start>` against the budget.

## Documentation Impact

- **`docs/conventions.md`** ([line 725](../../docs/conventions.md#L725)): delete the sentence on `EXAMPLE_MODULES`.
- **`docs/std/README.md`** ([line 157](../../docs/std/README.md#L157)): delete "So far … have them", and say that a C function of `std::libc` and `std::posix` has an example too.
- **`CLAUDE.md`:** the bullet on doc comments in `lib/std` adds that every public function, type and variable, and every doc statement of a C function, has an `Example:` that `make test` runs.
- **`tests/CLAUDE.md`:** the measured time of `api/examples`, if the page gives such figures for its neighbours, and the start order if step 7 changed it.
- **`.agents/ssot/code-conventions.md`:** the choice of `EXAMPLE_MODULES` ([line 89](../../.agents/ssot/code-conventions.md#L89)) becomes "required in every module since …". Add the names that `NO_EXAMPLE` gained in the group plans to the known gaps.
- **`.agents/ssot/std-doc-comments.md`, `c-name-docs.md`:** the examples are written. `README.md`: the chain's plans in the index line of code conventions.
- **Findings in std** from the seven Implementation Notes: list them in this plan's notes for the user. Do not change std here.

The spec, the tour, the rationale and the guide pages do not change: neither the language nor std's behaviour does.

## Potential Challenges

- **An example that fails on one processor only.** Correct the example, not the library, unless the doc comment's promise is broken; then it is a finding.
- **The size of the pages.** The API pages of `std::posix::unistd` and `std::list` grow by about 2,500 and 1,400 lines. If `mkdocs build --strict` takes noticeably longer, record the time.

## Critical Files

- [doc-examples-groundwork.md](../implemented/doc-examples-groundwork.md), [implemented/doc-example-section.md](../implemented/doc-example-section.md).
- [tools/docs/gen_api.py](../../tools/docs/gen_api.py): `doc_faults`, `example_faults`.
- [tests/project/test_api_docs.sh](../../tests/project/test_api_docs.sh), [tests/project/test_impl_grid.sh](../../tests/project/test_impl_grid.sh).

## Non-Goals

- Examples for C types, constants and `errno` codes, by the user's decision.
- Examples in target files: hover on a name of one still shows none, a known gap.

## Notes

[^fixtures]: Tried in a prototype: with the rule on for all modules and the two `sed` lines, both scripts pass. Writing 60 examples into the fixtures was rejected, since they would show nothing and hide what the fixtures are about. An option of `gen_api.py` that turns the rule off was rejected too, as only these scripts would use it.

## Implementation Notes

- **The rule holds.** No module of `lib/` lacked an example, with and without `-D_GNU_SOURCE`, and `NO_EXAMPLE` got no new name. `lib/` holds 1,608 examples: 1,462 run, 51 are labelled `Example (not run):`, and 95 are those of modules and traits, which are compiled only. The 51 are the plan's 44, the two of `std::posix::mman` and the five on netgroups of `std::posix::netdb`.
- **The examples are built in projects of at most 400** (`PROJECT_EXAMPLES` in `gen_api.py`), checked one after another, not in one project; pending the user's review. The groundwork measured a sanitized cove on repeated copies of the pilot's examples and gave 1.9 GB. On the real ones, `cove fmt` took 4,562 MB and `cove test` 4,009 MB, above any class the full run has room for. The time of cove grows faster than the number of modules; its memory grows more slowly than that, but without a bound. By hand, `cove fmt` and `cove test` of all projects together, the C compilers included in the peak:

    | cove | One project | At most 400 each |
    | --- | --- | --- |
    | release | 1,558 MB | 856 MB, 43 s partly cold |
    | sanitized | 4,562 MB, 202 s | 2,480 MB, 85 s |

    The class `examples` is now 1,000 MB in place of 1,400, and 2,900 MB in place of 2,500 for a sanitized cove: the peaks and 15 %.
- **`cove fmt` gets the C flags of `cove test`.** The header cache keeps a reading of the C headers by the C flags. The two commands had different ones, so a run with a cold cache read every header twice. In one project and with a cold cache, `cove test` then took 32 s in place of 55.
- **A failure in one project no longer hides those of the next:** `api/examples` checks every project and prints what fails in each.
- **`project/test_asserts` and `project/test_std_list` failed in the full run,** the first since the group plans: they named the lines 262 and 747 of `lib/std/list.cove`, which the examples moved. `at_fails` in `tests/project/lib.sh` now reads the line from the source.
- **`api/examples` starts first in `tests/run.sh`,** as it is the longest check: 2 min 7 s beside the others in the full run, where `std debug` took 25 s, and 45 s alone. The full run took 2 min 26 s, and earlier full runs of the chain 3 min 27 s and 4 min 15 s. A full run that started with the page cache full had room for 587 MB, so for one check at a time, and took 13 min.
- **Budgets passed,** pending the user's review: `tests/run.sh` adds 38 lines and removes 30 against 5 and 5, `gen_api.py` adds 17 against 10, and the two test scripts of the plan add 17 against 15. `tests/project/lib.sh`, `test_asserts.sh` and `test_std_list.sh`, which the plan does not name, add 17 more and remove 6.
- **The examples of `std::io`, `std::net`, `std::thread`, `std::time`, `std::mem::arena`, `std::test` and `std::bench`** were tried as those of the other modules were: 160 examples, built with `--release` and run 276 times, in directories that held files and directories of their names with content. None changed anything there, and none signals or waits for a process. The examples that do not run were read. One could do harm: the module example of `std::io` emptied `note.txt`. Its caller now names the file.
- **The four other builds.** The two `--release` builds pass: 1,375 tests and 2 skipped, which mock, and 85 of `gnu`. For AArch64 and RISC-V 64, 1,356 and 84 pass, and the same five fail in both. 18 examples of `std::text::simdutf` and that of `crypt` were left out. Each failure is QEMU 8.2's, shown by a C program without Cove:
    - `spawn::posix_spawn`, `posix_spawnattr_setpgroup` and `posix_spawnattr_setschedpolicy`: QEMU runs `vfork` as `fork`, so `posix_spawn` neither waits for the new program nor learns of its error.
    - `spawn::posix_spawn_file_actions_addfchdir_np` and `unistd::execveat`: with `QEMU_LD_PREFIX`, opening `/` or `/bin` opens the directory of that name under the prefix.
- **The full runs.** `make test` ended with 744 passed, 0 failed, 0 skipped in 2 min 26 s. `make test-checked` ran too, against the plan, as the chain changes `src/`: 754 passed, 0 failed, 0 skipped in 15 min 21 s, `api/examples` in 4 min 7 s. Between the two runs only the third review's fixes below were made, which `make test-checked` covers.
- **A known gap for `.agents/ssot/c-compiler.md`,** beyond the plan: an optimized build folds `ctermid(p) == p` to false. The doc comment of `ctermid` does not say so.
- **Links** of the chain's plans that broke when the plans moved are corrected.

Findings of the group plans that are still open, for the user:

- **`profil`:** its doc comment says that a null buffer stops the sampling. That is true, but glibc declares the parameter non-null, so a literal null does not compile.
- **`IN6ADDR_LOOPBACK_INIT` and `CMSG_SPACE`:** Cove warns that it cannot tell the type of the one as an initializer and does not evaluate the other as an array's length. Both are usual in C.
- **`std::fs` and `std::io` have no mode that refuses an existing file,** as `O_EXCL` does. So the example of `fs::write_file` writes and removes `count.txt`.
- **`posix_memalign` and `reallocarray`** do not show a failure, on which AddressSanitizer ends the process.

The review's first round had two blocking findings, both fixed:

- The memory of a sanitized cove was the groundwork's figure. The measurement above replaced it, and led to the smaller projects.
- `CLAUDE.md`, `docs/std/README.md` and two decision files said that every example runs, and named no exception.

The second round found three more, all from the smaller projects and fixed: two texts still spoke of one project, `--examples` removed every Cove project in its directory and not only its own, and these notes said that the memory grows faster than the number of modules.

The third round found that `at_fails` printed nothing where the source has no such assert, and its test then passed whatever cove reported. It now fails there.
