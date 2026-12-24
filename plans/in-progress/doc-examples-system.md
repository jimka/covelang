---
depends-on: [doc-examples-groundwork]
---

# Examples for System Modules — Implementation Plan

## Overview

Input and output, networking, threads, time, arenas, tests and benchmarks get their examples: 166 of them.

This is a group plan of phase 3. It is carried out as [How a group plan is carried out](implemented/doc-examples-groundwork.md#how-a-group-plan-is-carried-out) says; that section moves with its plan to `plans/implemented/` and is required reading. This plan adds the worklist, the hazards and the budget.

**Budget:** 3,300 lines added under `lib/std`, a hard limit, for 166 examples. The pilot's examples took 17.4 lines each, the three lines around the code included. No line of code changes, and `docs/api/` is generated and not counted.

---

## Architecture Decisions

The precedent is the pilot, [implemented/doc-example-section.md](implemented/doc-example-section.md).

### Sockets stay on the machine

Listen on `127.0.0.1:0` and read the port with `local_address`, as `echo.cove` in [docs/std/net.md](../docs/std/net.md) does. `resolve` gets a numeric host, so it asks no server. IPv6 addresses are only parsed and formatted.

### `std::test` in three forms

| Functions | Form |
| --- | --- |
| `check`, `require`, `checkf`, `succeeded`, `equal`, `equal_text`, `equal_c_text`, `opaque`, `debug_checks`, `report`, `Show::show_value`, and the two types | statements: a check that passes, with a comment on what a failure does |
| `mock`, `unmock`, `expect_abort`, `skip` | a test file, with `[[test]]` |
| `run` | a program, not run |

All three were tried. This is `mock`'s example:

```cove
import std::libc::time;
import std::test;

static time_t noon(time_t *) {
    return 43200;    // 12:00 on 1 January 1970
}

[[test]]
void the_clock_says_noon() {
    test::mock(time, noon);
    test::equal<time_t>(time(nullptr), 43200);
}
```

### `std::bench` runs outside `[[bench]]`

`start`, `compare`, `next`, `variant` and `keep` are shown as statements that measure for real, about half a second each. Only the example of the type `Bench` has the `[[bench]]` form, which `cove test` compiles and does not run.

### What sets near-identical functions apart

| Family | What each example shows |
| --- | --- |
| `File::write`, `write_line`, `write_byte`, `write_bytes`, `printf` | one line of a small file each: text, a line, a separator, binary data, a number |
| `File::read_line`, `read_line_slice`, `read_bytes`, `read_exact`, `read_byte` | what each gives at the end of the file, and who owns the text |
| `Fd::read_some`, `read_bytes`, `write_some`, `write_bytes` | on a pipe: `some` may move less than asked; `bytes` goes on until all is moved |
| `load`, `store`, `exchange`, `fetch_add`, … with `Order` | a flag that publishes data, a counter, a set of bits; each asserts the old value that the call gives back |
| `Mutex::lock`, `try_lock` | `try_lock` while the mutex is held gives false |
| `Arena::alloc`, `alloc_aligned`, `make`, `make_n`, `copy_str`, `grow_top` | raw bytes; an alignment; one object; an array; a text; the last block made longer |
| `Condition::signal`, `broadcast` | one waiter; all of them |

### Examples that do not run

| Name | Why |
| --- | --- |
| `test::run` | the generated `main` calls it; inside a test it would write a second result |
| `bench::Bench` | `cove test` never runs `[[bench]]` |

Every other example runs.

---

## Worklist

Counted from the index on 2026-12-24. `--doc-format` prints the names of a module once it is in `EXAMPLE_MODULES`.

| Module | Functions | Types and variables | Examples |
| --- | --- | --- | --- |
| `std::io` | 38 | 6 | 44 |
| `std::net` | 20 | 6 | 26 |
| `std::thread` | 26 | 4 | 30 |
| `std::time` | 13 | 3 | 16 |
| `std::mem::arena` | 23 | 3 | 26 |
| `std::test` | 16 | 2 | 18 |
| `std::bench` | 5 | 1 | 6 |
| **Total** | 141 | 25 | **166** |

## Ordered Implementation Steps

1. Take the modules in the order of the worklist. For each: add it to `EXAMPLE_MODULES`, write its examples, and run `make test ONLY='api/examples'`. Check: `python3 -B tools/docs/gen_api.py --doc-format build/release/cove <module>` prints nothing.
2. Do the comment review over all of them.
3. Run `make PROFILE=release api-docs` and commit `docs/api/` alone.
4. Write the Implementation Notes: the comments read and changed, names added to the list above, findings in std.

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/bench.cove` |
| Modify | `lib/std/io.cove` |
| Modify | `lib/std/mem/arena.cove` |
| Modify | `lib/std/net.cove` |
| Modify | `lib/std/test.cove` |
| Modify | `lib/std/thread.cove` |
| Modify | `lib/std/time.cove` |
| Modify | `tools/docs/gen_api.py`: lines of `EXAMPLE_MODULES`, and of `NO_EXAMPLE` if one is needed |
| Modify | `docs/api/`, by `make api-docs` |

## Verification

- `make test ONLY='api* tools project/test_vscode'` passes.
- `git diff -U0 <start> -- lib | grep '^[-+][^-+]' | grep -v '^+ *\*'` prints nothing but the opening and closing lines of one-line comments that became blocks, so no code changed.
- `git diff --numstat <start> -- lib` against the budget.
- `grep -c 'Example (not run):'` over the files gives 2 in all: the names above.

## Potential Challenges

- **Data races.** The examples run under AddressSanitizer, not ThreadSanitizer, so nothing reports a race. Share only through a `Mutex`, an atomic function or `join`, and have a second reader check each `std::thread` example.
- **A condition** is waited for in a loop that tests the shared state, and `wait_for` handles a timeout.
- **`Thread::detach`:** wait for the thread's last act through a condition, so that the process does not end first.
- **`compare_exchange_weak`** may fail for no reason: only in a loop.
- **Time.** `sleep` waits 1 ms, and the example asserts that at least that much passed. `DateTime` examples use a fixed time. `local_offset` depends on the machine; assert only that `Time::from` of a `DateTime` made with it gives the same time back.
- **`std::test`'s failing side** cannot be shown running, as it would fail the check. Say it in a comment, from the doc comment.
- **Standard output** belongs to the test's log: printing is fine, closing it is not.
- **An arena's block** may be written past its end without a report from AddressSanitizer. Check each size by eye.

## Critical Files

- [doc-examples-groundwork.md](implemented/doc-examples-groundwork.md): the common part.
- [docs/conventions.md](../docs/conventions.md#examples-and-markdown).
- The pilot: [lib/std/pool.cove](../lib/std/pool.cove), [lib/std/os.cove](../lib/std/os.cove), [lib/std/posix/wait.cove](../lib/std/posix/wait.cove).

## Non-Goals

- Changes to std's behaviour, and changes to other sections of a doc comment.
- Changes to documents other than this plan: `doc-examples-required` updates them once.
- Examples for the modules' C types, constants and trait impls, which need none.

## Implementation Notes

- **All 166 examples are written; 164 run.** The two that do not are the plan's: `test::run` and `bench::Bench`. There is no new entry of `NO_EXAMPLE`, and no code changed.
- **The budget is passed, pending the user's review:** 3,552 lines are added under `lib/std` against 3,300, and 7 one-line comments became blocks. An example takes 21.4 lines on average. A thread's example needs a task type and a join, 29 lines, and one for `Fd` or a stream needs both ends of a pipe or a connection. The first draft was about as long, and shortening further would drop the tests of the calls' results.
- **The methods of `File` and `FileWriter` work on `io::temp_file()`,** which has no name, and `Mode`, `open_file`, `File::close` and `Fd::write_bytes` on a file that `fs::make_temp_file` made. So a copied example neither empties nor removes a file of the reader's.
- **`test::report` is shown as what Cove writes around a check.** A call of a test's own has little use: a failure is counted by the check, not by `report`.
- **`Condition::destroy`** is shown after the join. That it waits for woken threads to leave cannot be shown by a result.
- **`net::accept4`,** C's function that the module declares, is public there and has an example too.
- **Beyond the plan's checks,** the examples of `std::thread` passed once under ThreadSanitizer, and those of `std::thread`, `std::net`, `std::io` and `std::time` 25 times each beside 24 busy loops on 24 cores. All modules but `std::bench` also passed in `--release`, with asserts and without, and all seven for AArch64 and RISC-V 64 under QEMU, in debug. These runs hold for the examples as committed.
- **The comment review** read the comments of the 166 examples, about 330. The writer's own reading changed 3. The independent review found 2 false or misleading ones: `time::sleep` said that three waits lie between three attempts, and `net::Family` called `[::]` an IPv6-only address, though Linux takes IPv4 connections there too by default. A third, on `Fd::read_bytes`, was made exact.
- **The review's first round** had three more blocking findings, all fixed:
    - `bench::start` timed `strlen` of a literal, which an optimized build computes in advance. It now times an array.
    - `test::skip` tested the reader's `EDITOR` variable, and failed where that is set but empty. It now reads `/proc/self/status`.
    - Three lines passed 120 characters. The plan's Verification does not name `style/lib`, which checks that.
- **The second round** had no blocking finding.
- **An example that waits for a thread waits forever in a release build whose `spawn` failed,** as an `assert` is all that tests `spawn`. The pilot tests its calls the same way.
- **No bug in std was found.** The libc, posix and text groups are on sibling branches, and nothing here needed them.
