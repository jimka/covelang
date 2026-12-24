---
depends-on: [doc-examples-groundwork, doc-examples-containers, doc-examples-libc, doc-examples-posix-files, doc-examples-math, doc-examples-posix-network, doc-examples-text, doc-examples-system]
---

# Examples Required in Every Module — Implementation Plan

## Overview

This plan ends the chain that [doc-examples-groundwork](implemented/doc-examples-groundwork.md) starts. Every module of `lib/std` has its examples by now. The plan deletes `EXAMPLE_MODULES`, the list of finished modules, so that every public declaration needs an example. It then brings the documents up to date for the whole chain, and tests the chain once in full.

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

[implemented/doc-cost-section.md](implemented/doc-cost-section.md) made its section required in its last step, once all of std had it. This plan does the same.

### The rule holds for all of `lib/`

`doc_faults` requires an example of every public function, struct, union, enum and variable, and of every doc statement of a C function or function-like macro, in any module of `lib/`. `NO_EXAMPLE` stays: it is the list of exceptions, each with its reason.

### Two test scripts turn the rule off in their copy of the generator

`test_api_docs.sh` and `test_impl_grid.sh` run a copy of `gen_api.py` on small libraries of their own, which hold about 60 declarations without an example. Their subject is the pages, not examples. Each script changes its copy with `sed` so that nothing requires an example, and checks with `grep` that the change took. `test_api_docs.sh` copies the original again before its cases on required examples.[^fixtures]

---

## Ordered Implementation Steps

1. **The fixtures.** After the `cp` of `gen_api.py` in [tests/project/test_api_docs.sh:17](../tests/project/test_api_docs.sh#L17) and [tests/project/test_impl_grid.sh:19](../tests/project/test_impl_grid.sh#L19), add:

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

- **`docs/conventions.md`** ([line 725](../docs/conventions.md#L725)): delete the sentence on `EXAMPLE_MODULES`.
- **`docs/std/README.md`** ([line 157](../docs/std/README.md#L157)): delete "So far … have them", and say that a C function of `std::libc` and `std::posix` has an example too.
- **`CLAUDE.md`:** the bullet on doc comments in `lib/std` adds that every public function, type and variable, and every doc statement of a C function, has an `Example:` that `make test` runs.
- **`tests/CLAUDE.md`:** the measured time of `api/examples`, if the page gives such figures for its neighbours, and the start order if step 7 changed it.
- **`.agents/ssot/code-conventions.md`:** the choice of `EXAMPLE_MODULES` ([line 89](../.agents/ssot/code-conventions.md#L89)) becomes "required in every module since …". Add the names that `NO_EXAMPLE` gained in the group plans to the known gaps.
- **`.agents/ssot/std-doc-comments.md`, `c-name-docs.md`:** the examples are written. `README.md`: the chain's plans in the index line of code conventions.
- **Findings in std** from the seven Implementation Notes: list them in this plan's notes for the user. Do not change std here.

The spec, the tour, the rationale and the guide pages do not change: neither the language nor std's behaviour does.

## Potential Challenges

- **An example that fails on one processor only.** Correct the example, not the library, unless the doc comment's promise is broken; then it is a finding.
- **The size of the pages.** The API pages of `std::posix::unistd` and `std::list` grow by about 2,500 and 1,400 lines. If `mkdocs build --strict` takes noticeably longer, record the time.

## Critical Files

- [doc-examples-groundwork.md](implemented/doc-examples-groundwork.md), [implemented/doc-example-section.md](implemented/doc-example-section.md).
- [tools/docs/gen_api.py](../tools/docs/gen_api.py): `doc_faults`, `example_faults`.
- [tests/project/test_api_docs.sh](../tests/project/test_api_docs.sh), [tests/project/test_impl_grid.sh](../tests/project/test_impl_grid.sh).

## Non-Goals

- Examples for C types, constants and `errno` codes, by the user's decision.
- Examples in target files: hover on a name of one still shows none, a known gap.

## Notes

[^fixtures]: Tried in a prototype: with the rule on for all modules and the two `sed` lines, both scripts pass. Writing 60 examples into the fixtures was rejected, since they would show nothing and hide what the fixtures are about. An option of `gen_api.py` that turns the rule off was rejected too, as only these scripts would use it.
