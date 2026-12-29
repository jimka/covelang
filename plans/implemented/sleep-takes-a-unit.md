# `time::sleep` takes a count and a unit — Implementation Plan

## Overview

`time::sleep(250)` compiles and sleeps 250 ns, as its parameter is a `Duration`, a plain `int64_t` of nanoseconds ([lib/std/time.cove:222](../lib/std/time.cove#L222)). This plan gives `sleep` a second, required parameter, so that a forgotten unit is an error:

```cove
time::sleep(250);                       // error: 'time::sleep' takes 2 arguments, but 1 was given
time::sleep(250 * time::MILLISECOND);   // the same error
time::sleep(250, time::MILLISECOND);    // a quarter of a second
```

It is built on `feature/exists-and-string-numbers` (`7468c705b`), whose line numbers it uses.

**Budget:** nothing under `src/`. `lib/` grows by 2 lines of code; doc comments grow by about 6.

---

## Architecture Decisions

### What the user decided (2026-12-29)

- `sleep` takes a count and a unit: `time::sleep(250, time::MILLISECOND)`.
- The unit is required. With a default, the old `time::sleep(250 * time::MILLISECOND)` would still compile and sleep milliseconds times milliseconds.
- The compiler gets no new rule. `time::Duration d = 250;`, `elapsed > 250` and `io::poll(entries, 250)` stay unreported.
- A caller with a `Duration` writes `time::sleep(pause, time::NANOSECOND)`.

Every other decision below is this plan's.

### The signature is `void sleep(int64_t count, Duration unit)`

The unit is a `Duration`, as the constants `NANOSECOND` to `SECOND` are lengths of time. The count is an `int64_t`, so a `Duration` counted in nanoseconds fits it. The body starts with `Duration duration = count * unit;` and goes on as today.[^cost]

### Zero, negative and too long

- A product of zero or less returns at once, as today.
- A product beyond ±292 years is undefined behaviour, as for every `Duration`. The doc comment says so.[^overflow]

### A unit that is no named one is allowed

`time::sleep(250, 1000)` sleeps 250 µs, and `time::sleep(5, 60 * time::SECOND)` five minutes. The type cannot tell a named unit from another number, so the doc comment says that a plain number as the unit counts nanoseconds.

### A caller with a `Duration`

The doc comment and the guide both say: "A `Duration` is a count of nanoseconds, so sleep one with `time::sleep(pause, time::NANOSECOND)`." They also warn that any other unit multiplies it once more: with a `pause` of 250 ms, `time::sleep(pause, time::MILLISECOND)` sleeps almost three days, and no message says so.

### Calls that sleep one unit

`time::sleep(time::MILLISECOND)` becomes `time::sleep(1, time::MILLISECOND)`. The doc example of `sleep` that doubles its pause counts in milliseconds instead of holding a `Duration`: `int pause = 1;`, then `time::sleep(pause, time::MILLISECOND);`.

---

## Public API

```cove
void sleep(int64_t count, Duration unit);    // was: void sleep(Duration duration)
```

---

## Ordered Implementation Steps

1. **Tests:** in `tests/std/source/time_test.cove`, change the calls at lines 51 (`1, time::MILLISECOND`), 62 (`20, …`), 70 (`0, time::MILLISECOND`), 71 (`-1, time::SECOND`) and 94 (`1100, …`). Add `sleep_takes_a_duration_in_nanoseconds`: with `time::Duration pause = 20 * time::MILLISECOND;`, `time::sleep(pause, time::NANOSECOND)` takes at least `pause`. In `thread_test.cove`, change lines 325, 530 and 556 to `1, time::MILLISECOND`.
2. **`lib/std/time.cove:196`:** the new signature, body and doc comment. Parameters: `count`, how many units, zero or less returning at once; `unit`, the length of one, a constant such as `MILLISECOND`. Add the overflow, the unnamed unit and the `Duration` caller to the description. The cost gains a multiply. Change the example as decided above.
3. **Other examples in doc comments:** `lib/std/time.cove` lines 89, 153 and 155 (`1, time::MILLISECOND`) and 184 (`3, …`); `lib/std/thread.cove` lines 1134 and 1635 (`1, …`).
4. **Guides:**
    - `docs/std/time.md:21`: `time::sleep(250, time::MILLISECOND);`.
    - `docs/std/time.md:36`: replace by "A `Duration` is an integer, so a plain number beside one counts nanoseconds: `d > 250` compares with 250 ns, and `io::poll(entries, 250)` waits 1 ms. Write the unit."
    - `docs/std/time.md:55`: `time::sleep(count, unit)`, that the unit is required, and the `Duration` caller.
    - `docs/std/os.md:272`: `time::sleep(POLL, time::NANOSECOND);`. `POLL` stays a `Duration`, as `GRACE` beside it.
    - `docs/from-c/files-processes-and-networking.md:60`: `time::sleep(250, time::MILLISECOND)`.
5. **The book, `docs/book/measuring-time.md`:** line 24 becomes `time::sleep(10, time::MILLISECOND);`. Replace line 77 by:

    > **Always write the unit.** `time::sleep(250, time::MILLISECOND)` sleeps for a quarter of a second. If you forget the unit, Cove reports an error. It doesn't when you compare: `start.elapsed() >= 500` compiles, and means 500 nanoseconds, which is nearly nothing. Write `500 * time::MILLISECOND` there, as `LIMIT` does.

    The transcript stays the same.
6. **API reference:** `make PROFILE=release api-docs`.
7. **`.agents/ssot/time.md`:**
    - Decisions: the four of the user's above, dated. The one of 2026-12-15 keeps the typedef, but its "at the cost that `time::sleep(250)` sleeps 250 ns" no longer holds for `sleep`; say so there.
    - Decisions, one line: "`[[units]]`, an attribute that makes a plain number for a `Duration` an error everywhere, was proposed and not chosen now (2026-12-29): a new language rule of 113 lines of code in `src/`, 169 with comments, in a prototype, where a second parameter of `sleep` needs none; kept as an idea in `plans/duration-needs-a-unit.md`."
    - Plan choices: the signature, the undefined overflow, the unnamed unit. In the entry of `std-time-clock`, `sleep(Duration)` becomes `sleep(count, unit)`.
    - Known gaps: a plain number elsewhere still counts nanoseconds, and `time::sleep(pause, time::MILLISECOND)` with a `Duration` multiplies twice.
    - The first paragraph and the index line in `README.md`: "`sleep` of a count and a required unit".
8. **Commit `plans/duration-needs-a-unit.md`** with this plan, as the ssot points to it.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `lib/std/time.cove`, `lib/std/thread.cove` |
| Modify | `tests/std/source/time_test.cove`, `tests/std/source/thread_test.cove` |
| Modify | `docs/std/time.md`, `docs/std/os.md`, `docs/from-c/files-processes-and-networking.md`, `docs/book/measuring-time.md` |
| Modify | `docs/api/std/time.md`, `docs/api/std/thread.md` (written by `make api-docs`) |
| Modify | `.agents/ssot/time.md`, `.agents/ssot/README.md` |

`bench/`, `editors/`, `tools/`, `src/` and `tests/project/` have no call of `time::sleep`. The `sleep` in `tests/project/test_cove_test.sh`, `test_watch.sh` and `lib/std/posix/unistd.cove` is C's.

---

## Expected Behaviour

| Call | Result |
|---|---|
| `time::sleep(20, time::MILLISECOND)` | at least 20 ms |
| `time::sleep(pause, time::NANOSECOND)`, `pause` a `Duration` of 20 ms | at least 20 ms |
| `time::sleep(0, time::MILLISECOND)`, `time::sleep(-1, time::SECOND)` | returns at once |
| `time::sleep(1100, time::MILLISECOND)` with an alarm after 1 s | at least 1,100 ms |
| `time::sleep(250)`, `time::sleep(250 * time::MILLISECOND)` | the error above, by the compiler's existing check of argument counts, which has its tests |

The first four are cases of `time_test`.

---

## Verification

- `make PROFILE=release`, then `make test ONLY='std* api* fmt/std docs/std/* docs/book* docs/from-c/* site'`. No full run is needed for the change alone, as nothing under `src/` changes; the stack's one full `make test` goes through the memory guard.
- `git grep -nE 'time::sleep\([^,]*\)' -- lib tests docs` finds only text about the error, if any.

---

## Non-Goals

- **`io::poll` and `Condition::wait_for`** keep their `Duration` timeout. The user chose the form for `sleep`, and `io::poll` also takes `FOREVER`, which has no unit.
- **An error for a plain number elsewhere.** That is `plans/duration-needs-a-unit.md`.

---

## Notes

[^cost]: clang 20 at `-O2`, on a C copy of both functions: the new body is the old one plus one `imul`, 95 bytes in both after padding. A call with constants loads two registers instead of one, 5 bytes more, and so does a call with a `Duration` in a variable. A `nanosleep` system call follows, beside which one multiply does not count. A scratch copy of `lib/` with the new signature passed `time_test` and `thread_test`.

[^overflow]: Two ways to avoid the overflow were compiled and lost. A 128-bit product needs a call of the compiler's 128-bit division. Splitting the count by `SECOND / unit` needs two divisions by a variable, and fails for a unit that is longer than a second or does not divide one.
