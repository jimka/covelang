---
depends-on: [doc-examples-groundwork]
---

# Examples for std::libc — Implementation Plan

## Overview

The C functions and function-like macros of `std::libc`, apart from `math` and the finished `ctype`, get their examples: 233 doc statements.

This is a group plan of phase 1. It is carried out as [How a group plan is carried out](implemented/doc-examples-groundwork.md#how-a-group-plan-is-carried-out) says; that section moves with its plan to `plans/implemented/` and is required reading. This plan adds the worklist, the hazards and the budget.

**Budget:** 4,200 lines added under `lib/std`, a hard limit, for 233 examples. The pilot's examples took 17.4 lines each, the three lines around the code included. No line of code changes, and `docs/api/` is generated and not counted.

---

## Architecture Decisions

The precedent is the pilot, [implemented/doc-example-section.md](implemented/doc-example-section.md).

### Cove code, C functions

The examples are Cove: `nullptr`, `defer`, `import std::libc::…`. They use the documented C function directly, not `std::io` or `std::string` in its place.

### A program where a declaration is needed

`qsort`, `bsearch`, `atexit`, `at_quick_exit`, `on_exit`, `fopencookie` and the four `va_` macros need a function, so their examples have the program form. `atexit` was tried: the handler runs when the test process ends.

### What sets near-identical functions apart

| Family | What each example shows |
| --- | --- |
| `f` and `f_unlocked`, such as `fread_unlocked` | the first alone; the second between `flockfile` and `funlockfile`, reading or writing many bytes under one lock |
| `strcpy`, `strncpy`, `strlcpy`, `stpcpy` | `strcpy`: the size tested first; `strncpy`: no null byte when the text fills the array; `strlcpy`: the result tells of a cut; `stpcpy`: the end it returns, used for the next copy |
| `strtok`, `strtok_r`, `strsep` | `strtok_r`: two texts split at once; `strsep`: an empty field is kept |
| `atoi`, `strtol` | `strtol`: the end pointer finds a wrong digit, which `atoi` cannot report |
| `INT64_C` and its family | a constant wider than `int`; `UINT64_C`: one above `INT64_MAX` |
| `gmtime`, `localtime`, `mktime`, `timegm` | fields from a count, and a count from fields, each with the round trip |
| `drand48` and its nine siblings | the type and range of the result; the `_r` forms: a state of the example's own |

### Examples that do not run

| Name | Why |
| --- | --- |
| `std::libc::stdlib::abort` | ends the process by a signal |
| `std::libc::stdlib::exit`, `_Exit`, `quick_exit` | end the process; plain C has no child process to show them in |
| `std::libc::time::clock_settime` | needs a privilege, and changes the machine's clock |

Every other example runs.

---

## Worklist

Counted from the index on 2026-12-24. `--doc-format` prints the names of a module once it is in `EXAMPLE_MODULES`.

| Module | Functions | Types and variables | Doc statements | Examples |
| --- | --- | --- | --- | --- |
| `std::libc::io` | 0 | 0 | 67 | 67 |
| `std::libc::stdlib` | 0 | 0 | 72 | 72 |
| `std::libc::string` | 0 | 0 | 50 | 50 |
| `std::libc::time` | 0 | 0 | 29 | 29 |
| `std::libc::stdint` | 0 | 0 | 8 | 8 |
| `std::libc::varargs` | 0 | 0 | 4 | 4 |
| `std::libc::stddef` | 0 | 0 | 2 | 2 |
| `std::libc::assert` | 0 | 0 | 1 | 1 |
| **Total** | 0 | 0 | 233 | **233** |

## Ordered Implementation Steps

1. Take the modules in the order of the worklist. For each: add it to `EXAMPLE_MODULES`, write its examples, and run `make test ONLY='api/examples'`. Check: `python3 -B tools/docs/gen_api.py --doc-format build/release/cove <module>` prints nothing.
2. Do the comment review over all of them.
3. Run `make PROFILE=release api-docs` and commit `docs/api/` alone.
4. Write the Implementation Notes: the comments read and changed, names added to the list above, findings in std.

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/libc/assert.cove` |
| Modify | `lib/std/libc/io.cove` |
| Modify | `lib/std/libc/stddef.cove` |
| Modify | `lib/std/libc/stdint.cove` |
| Modify | `lib/std/libc/stdlib.cove` |
| Modify | `lib/std/libc/string.cove` |
| Modify | `lib/std/libc/time.cove` |
| Modify | `lib/std/libc/varargs.cove` |
| Modify | `tools/docs/gen_api.py`: lines of `EXAMPLE_MODULES`, and of `NO_EXAMPLE` if one is needed |
| Modify | `docs/api/`, by `make api-docs` |

## Verification

- `make test ONLY='api* tools project/test_vscode'` passes.
- `git diff -U0 <start> -- lib | grep '^[-+][^-+]' | grep -v '^+ *\*'` prints nothing but the opening and closing lines of one-line comments that became blocks, so no code changed.
- `git diff --numstat <start> -- lib` against the budget.
- `grep -c 'Example (not run):'` over the files gives 5 in all: the names above.

## Potential Challenges

- **The linker warns** about `tmpnam`, `tmpnam_r`, `tempnam` and `mktemp`. The warning fails nothing.
- **Locale functions,** such as `strcoll_l`, `strxfrm_l`, `strerror_l` and `strftime_l`: take the locale as [lib/std/libc/ctype.cove](../lib/std/libc/ctype.cove)'s `isalnum_l` example does. A program starts in the C locale; multibyte examples keep to ASCII or test only what holds there.
- **Time zone.** `localtime`, `mktime`, `ctime`, `timelocal` and `tzset` set `TZ` to `UTC0` with `setenv` and call `tzset` first. Fixed dates come from a `struct tm` or a constant `time_t`.
- **Sequences.** `srand` with the same seed gives the same sequence in the same program, which C23 promises. The numbers themselves are not promised.
- **`strerror` and its siblings:** assert that the text is not empty. `strerror_r` is the default build's form, not GNU's.
- **`putenv`** keeps the caller's array, so the array is `static`.
- **Standard input** is at its end: `getchar`, `getchar_unlocked`, `scanf` and `vscanf` are shown in a loop that ends there.
- **Standard output** belongs to the test's log. Do not close it; `freopen` and `setvbuf` work on a file the example opened.
- **Timers:** `timer_create` with `SIGEV_NONE`, so that no signal or thread is needed. `clock_nanosleep` and `nanosleep` wait at most 1 ms.
- **`sh`** exists where POSIX does, so `system` and `popen` may run it.

## Critical Files

- [doc-examples-groundwork.md](implemented/doc-examples-groundwork.md): the common part.
- [docs/conventions.md](../docs/conventions.md#examples-and-markdown).
- The pilot: [lib/std/pool.cove](../lib/std/pool.cove), [lib/std/os.cove](../lib/std/os.cove), [lib/std/posix/wait.cove](../lib/std/posix/wait.cove).

## Non-Goals

- Changes to std's behaviour, and changes to other sections of a doc comment.
- Changes to documents other than this plan: `doc-examples-required` updates them once.
- Examples for the modules' C types, constants and trait impls, which need none.
