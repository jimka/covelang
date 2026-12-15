---
depends-on: [default-source, doc-cost-section]
---

# std::time, the monotonic clock and durations — Implementation Plan

## Overview

A new standard-library module `std::time` ([lib/std/time.cove](lib/std/time.cove)) gives the compiler port what the C++ compiler takes from `std::chrono` and `std::this_thread::sleep_for`. It holds three things:

- `Duration`, a length of time: a signed 64-bit count of nanoseconds, with the unit constants `NANOSECOND`, `MICROSECOND`, `MILLISECOND` and `SECOND`;
- `Instant`, a reading of the monotonic clock (`CLOCK_MONOTONIC`), with `Instant::now()`, `since` and `elapsed`;
- `sleep(Duration)`, over `nanosleep`, sleeping again for what is left after a signal handler interrupts it.

`std::time` calls `clock_gettime`, `nanosleep` and `CLOCK_MONOTONIC` as `time.h` declares them, through `std::libc::time`. Plan default-source, which lands first, makes Cove pass `-D_DEFAULT_SOURCE`, under which glibc's `time.h` declares these POSIX names. `std::bench` moves from the wall clock to `Instant` ([lib/std/bench.cove:65](lib/std/bench.cove#L65)). The change adds std tests, the guide page `docs/std/time.md`, the API page, a decision file, and updates the documents that list std's modules. Calendar time and ISO 8601 stay for later (ROADMAP.md's tier 2 row, [ROADMAP.md:107](ROADMAP.md#L107)).

**Budget: at most 190 added lines in `lib/std/`, at most 45 of them code** (lines that are neither blank nor only a comment, closing braces included), by the formulas in Verification. The estimate is 40 code lines: 35 in `time.cove`, and 5 for `std::bench`'s switch, which also removes about 15 lines. The doc comments, each function's with its `Cost:` section (plan doc-cost-section), bring `time.cove` to about 150 lines in all. Tests and documents are outside the budget.

---

## Decisions Made by the User

Not open:

1. The tier 2 modules the compiler port needs, `std::time`'s clock and durations among them, are written before the port and designed against the C++ compiler's uses (2026-12-15).
2. For the port: one arena per process; destructor functions plus `defer`; optional values are `(T, bool)` or a nullable pointer, with no optional type (2026-12-15).
3. Cove passes `-D_DEFAULT_SOURCE` with `-std=c2x` to every clang compile and libclang parse (plan default-source), and this plan uses the real POSIX headers instead of declaring hidden functions in Cove or hardcoding Linux's constant values (2026-12-15).
4. `time::Duration` is a plain `int64_t` typedef, as this plan proposed (2026-12-15).
5. Every std module returns its values, then an `Error`, for a function that can fail ([.agents/ssot/errors.md](.agents/ssot/errors.md)); no short type aliases such as `i32` ([.agents/ssot/type-names.md](.agents/ssot/type-names.md)); 64-bit targets only ([.agents/ssot/target-files.md](.agents/ssot/target-files.md)); internal names are `static` or start with `_` ([.agents/ssot/std-internal-names.md](.agents/ssot/std-internal-names.md)); every declaration of `lib/std` has a doc comment in `docs/conventions.md`'s layouts, a function's with its `Cost:` section ([.agents/ssot/code-conventions.md](.agents/ssot/code-conventions.md)); ROADMAP.md's principles, performance first.

Everything else below is a plan choice, open to change.

---

## Architecture Decisions

### What the port needs

The C++ compiler reads a clock in two files and compares no file times.[^uses] Each use maps to one line of `std::time`:

| C++ in `src/` | Cove with `std::time` |
|---|---|
| `constexpr std::chrono::milliseconds POLL_INTERVAL{250};` ([watch.cpp:36](src/project/watch.cpp#L36)) | `static constexpr time::Duration POLL_INTERVAL = 250 * time::MILLISECOND;` |
| `std::this_thread::sleep_for(POLL_INTERVAL);` ([watch.cpp:209](src/project/watch.cpp#L209), [test_runner.cpp:480](src/project/test_runner.cpp#L480)) | `time::sleep(POLL_INTERVAL);` |
| `auto deadline = steady_clock::now() + STOP_GRACE;` … `if (steady_clock::now() >= deadline)` ([watch.cpp:154](src/project/watch.cpp#L154)) | `time::Instant stopped = time::Instant::now();` … `if (stopped.elapsed() >= STOP_GRACE)` |
| `duration_cast<milliseconds>(steady_clock::now() - test.start).count()` ([test_runner.cpp:267](src/project/test_runner.cpp#L267)) | `test.start.elapsed() / time::MILLISECOND` |
| `now - test.start > std::chrono::seconds(timeout)`, `timeout` an `unsigned` ([test_runner.cpp:300](src/project/test_runner.cpp#L300)) | `now.since(test.start) > timeout * time::SECOND` |

The last row holds for `timeout` up to `UINT_MAX`, which `cove test --bench` passes: 4,294,967,295 s is 4.3 × 10¹⁸ ns, below `INT64_MAX`.

### Duration is a signed 64-bit count of nanoseconds

`typedef int64_t Duration;`, with the units as public enumerators of type `int64_t`. A duration is built and converted with C's operators: `250 * time::MILLISECOND`, `d / time::MILLISECOND`. Division truncates toward zero, as `duration_cast` does. The range is ±292 years.[^signed] The typedef follows Go's `time.Duration`, an integer count of nanoseconds with unit constants.[^typedef]

### Instant is a struct with one private field

`struct Instant { int64_t _ns; }`, read by the static `Instant::now()`. The struct keeps a reading apart from a `Duration` and from a later wall-clock type. `b.since(a)` is `b - a` as a `Duration`, and `a.elapsed()` is `Instant::now().since(a)`. A deadline is written as an elapsed time, so `Instant` needs no addition or comparison:

| `a` taken | `b` taken | `b.since(a)` | `a.since(b)` |
|---|---|---|---|
| at 5 s | at 7 s | `2 * SECOND` | `-2 * SECOND` |
| at 5 s | at 5 s | `0` | `0` |

The zero `Instant`, `{}`, is the clock's start, earlier than every reading. `now` is a static function of `Instant`, not a module function `time::now`, which would be ambiguous once calendar time arrives.[^now-name]

### The clock is CLOCK_MONOTONIC, read without an Error

`Instant::now()` calls `clock_gettime(CLOCK_MONOTONIC, …)`, the clock of libstdc++'s `steady_clock` and of Rust's `Instant`. It never steps back, and on Linux it does not count time suspended. `now` returns no `Error`, since `clock_gettime` cannot fail for this clock on Linux.[^no-error] `CLOCK_MONOTONIC` and `clockid_t` are the header's, so each system's own values hold.

### The clock and sleep come from time.h, through std::libc::time

`std::time` imports `std::libc::time`, the module of `time.h`, and calls `clock_gettime`, `nanosleep` and `CLOCK_MONOTONIC` unqualified, as `std::bench` calls `timespec_get` today. Under `-D_DEFAULT_SOURCE`, `time.h` declares them. `std::time` declares no C name of its own, and std gains no `std::posix` module for `time.h`.[^libc-time]

### sleep sleeps again after a signal

`sleep(Duration)` returns at once for zero or less. Otherwise it calls `nanosleep` with the duration and, while `nanosleep` fails with `EINTR`, calls it again with the time left, as libstdc++'s `sleep_for` does. It returns nothing: with a valid request, `nanosleep` fails only with `EINTR`.[^sleep]

### std::bench switches to Instant

`std::bench` reads `Instant::now()` in place of its own `now_ns()` over `timespec_get` with `TIME_UTC`. That clock is the wall clock, which a change of the date can step during a run, as the bench guide's Limits say ([docs/std/bench.md:127](docs/std/bench.md#L127)). Both clocks cost the same call. The switch removes std's one hand-written clock, and `tests/project/test_bench.sh`'s `spin` helper follows it.[^bench]

---

## Public API

`lib/std/time.cove`, module `std::time`:

```cove
typedef int64_t Duration;

enum : int64_t {
    NANOSECOND = 1,
    MICROSECOND = 1000,
    MILLISECOND = 1000000,
    SECOND = 1000000000,
};

struct Instant {
    int64_t _ns;
}

impl Instant {
    static inline Instant now();
    inline Duration since(Instant earlier) const;
    inline Duration elapsed() const;
}

void sleep(Duration duration);
```

The module exports nothing else: it passes on none of `time.h`'s names.

---

## Implementation

`std::time`'s imports, in this order:

```cove
import std::libc::stdint;    // int64_t
import std::libc::time;      // struct timespec, clock_gettime, nanosleep and CLOCK_MONOTONIC
import std::libc::errno;     // errno and EINTR
```

The two bodies that need care:

```cove
static inline Instant now() {
    struct timespec t = {};
    // Linux's CLOCK_MONOTONIC cannot fail: EINVAL is for a clock the system lacks, EFAULT for a bad address.
    (void)clock_gettime(CLOCK_MONOTONIC, &t);

    return (Instant){ (int64_t)t.tv_sec * SECOND + t.tv_nsec };
}

void sleep(Duration duration) {
    if (duration <= 0) {
        return;
    }

    struct timespec left = { duration / SECOND, duration % SECOND };

    // After a signal handler, nanosleep fails with EINTR and writes the time left, which the next call sleeps.
    while (nanosleep(&left, &left) != 0 && errno == EINTR) {
    }
}
```

`since` is `return self._ns - earlier._ns;`, and `elapsed` is `return Instant::now().since(*self);`. `sleep` is not `inline`, since its system call costs far more than a call.

### Doc comments

Each declaration gets the layout of `docs/conventions.md` (Doc comments). Each function's has its sections in order: the description, `Parameters:`, `Returns:`, then `Cost:`, a label line with one paragraph directly below it, required for every function of `lib/std` once plan doc-cost-section has landed. `sleep`'s, in full:

```cove
/**
 * Suspends the calling thread for at least a duration. After a signal handler runs, it sleeps for the rest.
 *
 * Parameters:
 * - `duration`: how long to sleep; zero or less returns at once.
 *
 * Cost:
 * One `nanosleep` system call, and one more after each signal handler that interrupts it; none for zero or less. The
 * kernel decides how long past `duration` the thread wakes.
 */
void sleep(Duration duration) {
```

The facts each declaration states:

| Declaration | Facts | `Cost:` paragraph |
|---|---|---|
| module `std::time` | The monotonic clock and lengths of time: `Instant`, `Duration` with its units, and `sleep`. `Example:` the `time_it` function below. `See:` `https://covelang.org/std/time/` and `https://covelang.org/api/std/time/`. | — |
| `Duration` | A length of time in nanoseconds, signed, so a difference of two instants may be negative; ±292 years; built and converted with C's operators and the units; division truncates toward zero; overflow is undefined behaviour. | — |
| the units | Each by its name, as a trailing comment: "one nanosecond", "1,000 nanoseconds", and so on. | — |
| `Instant` | A reading of the monotonic clock, which never steps back and, on Linux, does not count time suspended; its start is unspecified (boot on Linux), so a reading means nothing in another process or after a reboot; the zero value `{}` is the clock's start, before every reading. `_ns`: nanoseconds since the clock's start. | — |
| `now` | Description: reads the clock. Returns `Instant`: the clock now. | One `clock_gettime` call, which Linux usually answers in user space through the vDSO, without a system call; the C library and the kernel decide its cost. |
| `since` | Parameter `earlier`: the other reading. Returns `Duration`: this reading less `earlier`, negative when `earlier` is the later one. | A subtraction. |
| `elapsed` | Returns `Duration`: the time since this reading, never negative for a reading of `now`. | What `now` costs, then a subtraction. |
| `sleep` | As above. | As above. |

The module example, within the 12-line limit:

```cove
import std::time;

time::Duration time_it(void (*work)()) {
    time::Instant start = time::Instant::now();

    work();

    return start.elapsed();
}
```

---

## Ordered Implementation Steps

1. **Build.** In the worktree, `make PROFILE=release`, so that `make api-docs` and the cove-mcp queries use this checkout's compiler and `lib/`. The worktree starts from a `main` that holds plans default-source and doc-cost-section. Check: `grep -n DEFAULT_SOURCE_FLAG src/main.cpp` prints two lines, and `grep -n 'COST' tools/docs/gen_api.py` finds the constant.
2. **`lib/std/time.cove`** (create). The license header, the module doc comment, the imports of Implementation, then `Duration`, the units, `Instant` with its impl, and `sleep`, in that order, documented as the table says. Check: `python3 tools/style_check.py lib/std/time.cove` prints nothing, and `grep -c '^ *\* Cost:$' lib/std/time.cove` gives 4.
3. **`tests/std/source/time_test.cove`** (create). The license header, a first comment line `// std::time's API (docs/std/time.md): Duration's units, Instant and sleep.`, then one `[[test]]` per case of Expected Behaviour. Imports: `std::time`, `std::libc::time as libc_time` (for `timespec_get` and `TIME_UTC`; `as`, since `std::time` binds `time`), `std::posix::unistd` (`alarm`), `std::types`, `std::test`, and `import c "signal.h";` (`signal`, `SIGALRM`, `sig_atomic_t`). The signal case keeps a `static volatile sig_atomic_t alarmed` and a handler `static void note_alarm([[maybe_unused]] int signal_number)` that sets it to 1, and gives back the runner's alarm and handler afterwards (Potential Challenges). Check: in `tests/std`, `../../build/release/cove test --filter time_test` and `--release --filter time_test` pass all 7.
4. **`lib/std/bench.cove`** (modify).
    - Replace `import std::libc::time;` ([:33](lib/std/bench.cove#L33)) by `import std::time;`, and remove `import std::libc::stdint;` ([:31](lib/std/bench.cove#L31)), which nothing else in the file uses then.
    - The field `_start` ([:58](lib/std/bench.cove#L58)) becomes `time::Instant _start;    // when the running sample started`.
    - Delete `now_ns` and its doc comment ([:65–77](lib/std/bench.cove#L65)) and the blank line after it.
    - In `next()`: `time::Instant end = time::Instant::now();` ([:196](lib/std/bench.cove#L196)), `time::Duration elapsed = end.since(self._start);` ([:206](lib/std/bench.cove#L206)), `self._start = time::Instant::now();` ([:227](lib/std/bench.cove#L227)).
    - A `Cost:` paragraph of `std::bench` that names `now_ns`, `timespec_get` or the wall clock names `Instant::now` instead, with the cost `now`'s `Cost:` gives.
    - Check: `grep -n 'now_ns\|timespec\|int64_t\|TIME_UTC' lib/std/bench.cove` finds nothing.
5. **`tests/project/test_bench.sh`** (modify, [:217–238](tests/project/test_bench.sh#L217)). In `spin_case`'s file, replace `import std::libc::time;` by `import std::time;`, delete `now_ns`, and write `spin` as `static void spin(time::Duration duration)`, which takes `time::Instant start = time::Instant::now();` and loops `while (start.elapsed() < duration) { }` with the empty body on lines of its own. Its callers pass nanoseconds and stay as they are. Check: `bash -e tests/project/test_bench.sh` in a fixture copy, as `tests/run.sh` runs it, passes.
6. **Documents** (Documentation Impact): `docs/std/time.md` (create), `docs/std/README.md`, `mkdocs.yml`, `docs/std/bench.md`. Check: `grep -n 'std/time.md' mkdocs.yml docs/std/README.md` finds both.
7. **API reference.** Create the empty file `docs/api/std/time.md` first: the generator refuses a `See:` link to a page that does not exist yet, and the module doc comment links it (Potential Challenges). Then `make PROFILE=release api-docs`. Check: the page holds its entries, each function's with its `Cost:` label on a line of its own; `docs/api/README.md` lists the module; and `git diff --stat docs/api` also shows `std/bench.md`.
8. **Decision files.** `.agents/ssot/time.md` (create), its line in `.agents/ssot/README.md`, and the change to `benchmarks.md` (Documentation Impact).
9. **`ROADMAP.md`**: the intro's module list ([:5](ROADMAP.md#L5)) and the `std::time` row ([:107](ROADMAP.md#L107)).
10. **Verification** below, `make test` last.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `lib/std/time.cove` |
| Modify | `lib/std/bench.cove` |
| Create | `tests/std/source/time_test.cove` |
| Modify | `tests/project/test_bench.sh` |
| Create | `docs/std/time.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/std/bench.md` |
| Modify | `mkdocs.yml` |
| Create | `docs/api/std/time.md` (generated) |
| Modify | `docs/api/std/bench.md`, `docs/api/README.md` (generated) |
| Create | `.agents/ssot/time.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/benchmarks.md` |
| Modify | `ROADMAP.md` |

---

## Expected Behaviour

All are tests in `tests/std/source/time_test.cove`, run by `cove test` in every configuration `make test` runs, QEMU's included.

1. **`units_step_by_a_thousand`:** `NANOSECOND` is 1, `MICROSECOND` 1,000, `MILLISECOND` 1,000,000 and `SECOND` 1,000,000,000; `SECOND / MILLISECOND` is 1000. Compare with `test::equal<int64_t>`.
2. **`readings_never_go_back`:** of 1,000 readings in a row, each one's `since` of the one before is 0 or more.
3. **`since_is_the_difference_both_ways`:** `a`, then `sleep(MILLISECOND)`, then `b`: `b.since(a)` is at least `MILLISECOND`, and `a.since(b)` is `-b.since(a)`.
4. **`sleep_waits_at_least_its_duration`:** `sleep(20 * MILLISECOND)` leaves `start.elapsed()` at 20 ms or more. A clock of CPU time would fail this, as sleeping uses none.
5. **`sleep_of_zero_or_less_returns_at_once`:** `sleep(0)` then `sleep(-SECOND)` leave `start.elapsed()` below `SECOND`.
6. **`clock_is_not_the_wall_clock`:** `Instant::now().since((time::Instant){})` is below half the wall clock's nanoseconds since 1970, read by `timespec_get` with `TIME_UTC`. This fails if `now` reads `CLOCK_REALTIME`, so it checks that `now` reads the monotonic clock on each architecture.
7. **`sleep_resumes_after_a_signal`:** with a `SIGALRM` handler that sets `alarmed`, `alarm(1)`, then `sleep(1100 * MILLISECOND)`: `alarmed` is 1 and the sleep took at least 1,100 ms. The test then puts back the previous handler and the runner's alarm.

`std::bench`'s existing tests (`tests/std/source/bench_test.cove`, `tests/project/test_bench.sh`) cover its switch.

---

## Verification

1. **Size:** `git diff --numstat main -- lib/std` gives at most 190 added lines. `git diff -U0 main -- lib/std | grep '^+[^+]' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` gives at most 45.
2. **Layouts:** `python3 tools/docs/gen_api.py --doc-format build/release/cove std::time std::bench` prints nothing, with `PKG_CONFIG_PATH` as `make test` sets it. It reports a function without its `Cost:` section.
3. **No Cove declarations of C names:** `grep -n 'export("' lib/std/time.cove` finds nothing, and `ls lib/std/posix/time.cove` finds no file.
4. **Tests:** step 3's runs. Then `make test`, through the guard, as the user's guarded-test-runs rule says. It runs std's tests in every configuration, UBSan and QEMU included, compiles `docs/std/time.md`'s `pause.cove` under the strict flags, builds every `Example:` block, checks `docs/api/` with `gen_api.py --check`, builds the website with `mkdocs build --strict`, and runs `test_vscode.sh`, which checks that every declaration has a doc comment.
5. **The guide's example, by hand:** `pause.cove` from `docs/std/time.md`, run with `cove run pause.cove` in a scratch directory, prints `slept for 250 ms` or a few milliseconds more.
6. **Greps:** `grep -rn 'std::time' docs/std/README.md ROADMAP.md .agents/ssot/README.md` finds each; `grep -rn 'timespec_get' docs/std/bench.md lib/std/bench.cove` finds nothing.

---

## Documentation Impact

- **`docs/std/time.md`** (create), after `docs/std/fs.md`'s layout: a back link `[The standard library](README.md)`, one paragraph on what the module is with a link to `../api/std/time.md`, then the example, then these sections:

    ```cove
    // pause.cove
    import std::io;
    import std::time;

    int main() {
        time::Instant start = time::Instant::now();

        time::sleep(250 * time::MILLISECOND);
        io::printf("slept for %lld ms\n", (long long)(start.elapsed() / time::MILLISECOND));

        return 0;
    }
    ```

    - **Durations:** a signed `int64_t` count of nanoseconds; units multiply in and divide out, and division truncates toward zero; ±292 years; overflow is undefined behaviour, which UBSan reports. A `Duration` is an integer, so `time::sleep(250)` sleeps 250 ns: write the unit.
    - **Instants:** `now`, `since` and `elapsed`, the zero value, the clock's rules (`Instant`'s row in the doc-comment table), and a deadline as an elapsed time, as a `cove` fragment without a path line: `if (stopped.elapsed() >= STOP_GRACE)`.
    - **Sleeping:** at least the duration, more when the system is busy; the rest after a signal handler; zero or less returns at once.
    - **Limits:** calendar time and ISO 8601 are still to come (ROADMAP.md, by its GitHub address). The C names, `clock_gettime` and the rest, come with [`std::libc::time`](libc.md) for a program that needs another clock.

- **`docs/std/README.md`:** after the `std::fs` line ([:15](docs/std/README.md#L15)): `` - [`std::time`](time.md), the monotonic clock and lengths of time: `Instant`, `Duration` in nanoseconds, and `sleep`. ``
- **`mkdocs.yml`:** `- std/time.md` after `- std/fs.md` ([:165](mkdocs.yml#L165)).
- **`docs/std/bench.md`:** "The clock" ([:111–112](docs/std/bench.md#L111), as plan default-source leaves it) becomes: the clock is [std::time](time.md)'s `Instant`, `CLOCK_MONOTONIC`, which a change of the date never steps. In Limits ([:127](docs/std/bench.md#L127)), delete the first sentence's clause about the wall clock and the median ignoring a step.
- **API reference:** `make api-docs` writes `docs/api/std/time.md`, `docs/api/std/bench.md` and the index.
- **`.agents/ssot/time.md`** (create), titled `# Time`, after `paths-and-files.md`'s layout:
    - a summary line;
    - Decisions: the user's decisions 1 and 4 above, with their date;
    - Plan choices, from this plan: each Architecture Decision in one sentence; the units as enumerators; `Instant::now` as a static; `time.h`'s names through `std::libc::time`, with no `std::posix` module for them; `std::bench` on `Instant`;
    - Known gaps: none of its own; calendar time and ISO 8601 are still to come (ROADMAP.md).
- **`.agents/ssot/README.md`:** a line after Paths and files: `` - [Time](time.md): `std::time`'s `Instant` on `CLOCK_MONOTONIC`, `Duration` a signed 64-bit `int64_t` typedef counting nanoseconds, with unit constants; `sleep` over `nanosleep`, again after a signal; `time.h`'s names through `std::libc::time`; `std::bench` on `Instant`; calendar time later. ``
- **`.agents/ssot/benchmarks.md`:** in the plan choices, "the clock `timespec_get` with `TIME_UTC`" becomes "the clock `std::time`'s `Instant` (`CLOCK_MONOTONIC`), since plan std-time-clock (2026-12-15), in place of `timespec_get` with `TIME_UTC`, which a change of the date could step".
- **`ROADMAP.md`:** the intro list ([:5](ROADMAP.md#L5)) adds `std::time` (a monotonic clock and durations). The `std::time` row ([:107](ROADMAP.md#L107)) reads: a monotonic clock and durations, in place (`plans/implemented/std-time-clock.md`); calendar time, ISO 8601 formatting and parsing to come.
- **Not changed:** the spec, the tour, the rationale and `docs/from-c.md`'s C-patterns table, which cover language features, not std modules; `docs/conventions.md`; `docs/std/libc.md` and `docs/std/posix.md`, since plan default-source already says that `time.h` declares `clock_gettime`; `.agents/ssot/c-standard-library.md`; `ARCHITECTURE.md`, as no compiler stage changes.

---

## Potential Challenges

- **The generator refuses a `See:` link to a missing page.** `site_faults` ([tools/docs/gen_api.py:499](tools/docs/gen_api.py#L499)) checks that `docs/api/std/time.md` exists before it writes it; step 7 creates the empty page first, which `make api-docs` then overwrites.
- **The signal test and the test runner.** `cove test` starts each test in a process of its own with an alarm of its own, which ends the test if cove dies ([test_runner.cpp:67](src/project/test_runner.cpp#L67)). The test keeps what `alarm(1)` returns and gives it back with `(void)alarm(left)`, and gives back the handler `signal` returned.
- **The signal test takes 1.1 s** in each of std's runs. The runs go in parallel with other tests, so `make test` grows by less than that per run.
- **ROADMAP.md is also changed on `feature/roadmap-update`,** which is not merged. Rebase onto `main` after it lands; the `std::time` row is not in its diff, but the intro line may be.
- **Two modules end in `time`.** Inside `std::time`, `import std::libc::time;` binds `time` before `::`, which `std::time`'s code never writes: it calls the C names unqualified. A test or example that imports both renames one, as step 3's test file does with `as libc_time`.
- **Line numbers after the earlier plans.** Plans default-source and doc-cost-section change `lib/std/bench.cove`, `docs/std/bench.md` and `std::bench`'s doc comments before this plan runs. Find each place of step 4 and of Documentation Impact by its text, not by its line number.

---

## Critical Files

- [lib/std/libc/time.cove](lib/std/libc/time.cove): the module that passes `time.h` on.
- [lib/std/bench.cove](lib/std/bench.cove): the clock it replaces, the module it changes, and the precedent for calling `time.h`'s names unqualified.
- [lib/std/io.cove:170](lib/std/io.cove#L170): `write_out`, std's other `EINTR` loop.
- [docs/conventions.md](docs/conventions.md): the doc-comment layouts with `Cost:`, the block rule and constants as enumerators.
- `plans/implemented/doc-cost-section.md` (or `plans/doc-cost-section.md` until it lands): what a `Cost:` paragraph says.
- [docs/std/README.md](docs/std/README.md): the rules for every module.
- [docs/std/fs.md](docs/std/fs.md): a short guide page to follow.
- [tests/std/source/error_test.cove](tests/std/source/error_test.cove): a std test file's shape.
- [.agents/ssot/paths-and-files.md](.agents/ssot/paths-and-files.md): a tier 2 decision file's layout.

---

## Non-Goals

- **Calendar time, the wall clock and ISO 8601**, the rest of the tier 2 row: not needed by the port. The names leave room for them: a wall-clock type gets its own `now`, and a difference of two wall times is a `Duration`.
- **Arithmetic and comparison on `Instant`** (`add`, `ops::Ord`): the port writes deadlines as elapsed times.
- **Other clocks** (`CLOCK_BOOTTIME`, CPU time) and `clock_getres`: no use in the compiler. A program reaches them through `std::libc::time`.
- **File modification times:** plan std-path-and-fs leaves them out, since the C++ compiler compares none;[^uses] a later plan adds them beside the wall clock.
- **Hover text for `time.h`'s names:** plan libc-hover-docs writes Cove's text for the names `std::libc` passes on.
- **Rows in `make bench-compare`:** every contender reads the clock by the same `clock_gettime` call, so a comparison would time the C library against itself.
- **A timer for `std::os`:** `cc.cpp`'s `alarm` for the C compiler's time limit belongs to the process plan.[^uses]

---

## Notes

[^uses]: Found by grepping `src/` for `chrono`, `steady_clock`, `system_clock`, `sleep`, `usleep`, `nanosleep`, `clock_gettime`, `time(`, `mtime` and `last_write_time`. The clock appears only in `src/project/watch.cpp` (`POLL_INTERVAL` 250 ms, `STOP_GRACE` 1000 ms with a deadline, `STOP_POLL` 10 ms, two `sleep_for`) and `src/project/test_runner.cpp` (`POLL_INTERVAL` 2 ms, a `steady_clock::time_point` per test, its elapsed milliseconds printed, a timeout in seconds, one `sleep_for`). No file time is compared as a time: the incremental build compares digests, and `docs/build/compiling.md:110` says so. `src/backend/cc.cpp:354` calls `alarm(time_limit)` in a forked child, a process matter for `std::os`. `tests/run.sh`'s per-check times are the shell's, and `tools/cove_mcp.py`'s modification times are Python's, so neither is the compiler's.

[^signed]: Signed, because a difference can be negative: `a.since(b)` when `b` is the later reading, a deadline already passed, or two file times in either order. C's unsigned arithmetic would wrap such a difference into a huge positive value silently, while signed overflow is undefined behaviour that UBSan reports in `make test`'s UBSan run. Go's `Duration`, C++'s `nanoseconds` and the `tv_sec` of `struct stat`'s times are signed too, so a later file time in nanoseconds subtracts into a `Duration` without a conversion.

[^typedef]: A struct `Duration` was considered. It would make `time::sleep(250)` an error, where the typedef sleeps 250 ns, as Go's does. The cost: a file-scope constant could not be written, since `250 * time::MILLISECOND` would need a function call, and the C++ code declares its intervals as constants; every comparison and sum would need `std::ops` impls, four of them, about 40 lines; and conversions would need methods. The typedef gives C's operators, constants at file scope and `>` on durations with no code. The user accepted the typedef on 2026-12-15.

[^now-name]: Rust names its readings `Instant::now()` and `SystemTime::now()`; Go's `time.Now()` is the wall clock. A bare `time::now()` here would read the monotonic clock and leave a later calendar API to find another name for the wall clock.

[^no-error]: `clock_gettime` fails with `EINVAL` for a clock the system lacks and `EFAULT` for a bad address. POSIX.1-2008 requires `CLOCK_MONOTONIC`, and Linux has had it since 2.6, so neither failure can happen. An `Error` result would add a test at every reading for no case. `std::bench` already ignores the result of `timespec_get` the same way, with a comment ([lib/std/bench.cove:74](lib/std/bench.cove#L74)).

[^libc-time]: Checked while revising the plan: `clang-20 -std=c2x -D_DEFAULT_SOURCE -pedantic-errors` against glibc 2.39 declares `clock_gettime`, `nanosleep`, `clockid_t` and `CLOCK_MONOTONIC` in `time.h`, and the main tree's `cove` with `--cflag -D_DEFAULT_SOURCE` built and ran a file that imports `std::libc::time` and calls `clock_gettime(CLOCK_MONOTONIC, &t)` and `nanosleep` unqualified. `std::libc::time` is the place by [.agents/ssot/c-standard-library.md](.agents/ssot/c-standard-library.md): each `std::libc` topic module passes on every name its header declares, and plan default-source removes `std::posix::io` because `std::libc::io` now gives `stdio.h`'s POSIX names. A module `std::posix::time` that declared the three names in Cove, with Linux's value 1 for `CLOCK_MONOTONIC` and `clockid_t` written as `int`, was this plan's first design. It was dropped with the user's decision to use the real headers: it would repeat `time.h`'s declarations and bind every other system to Linux's values. ROADMAP.md's principle 3, which keeps a facade's raw C names in a module of their own, holds: `std::libc::time` is that module.

[^sleep]: `std::this_thread::sleep_for` in libstdc++ loops on `nanosleep` with the time left while it fails with `EINTR`; `sleep` keeps the C++ compiler's behaviour, and a signal handler that must stop a sleep sets a flag the caller checks after it. `nanosleep` fails otherwise only with `EINVAL`, for a negative or out-of-range request, which the guard and the split into seconds and nanoseconds rule out, and `EFAULT`, which a stack variable rules out. Linux measures `nanosleep` against `CLOCK_MONOTONIC`, the clock `Instant` reads. An absolute `clock_nanosleep` would not drift across many interruptions, but the compiler's sleeps are short polls, and the C++ code it replaces uses the relative form.

[^bench]: Both `timespec_get(TIME_UTC)` and `clock_gettime(CLOCK_MONOTONIC)` are answered through the vDSO on Linux, so a sample's cost does not change. `bench`'s doc comments name no clock outside `now_ns`, so its guide page changes, and any `Cost:` paragraph that plan doc-cost-section wrote naming `now_ns` or `timespec_get` follows step 4.

---

## Implementation Notes

- **Size:** `lib/std/` gains 133 lines and loses 27 (budget 190 added); 39 of the added lines are code and 11 code lines go (budget 45 code lines).
- **`now`'s `Cost:`** adds "Then a multiply and an add." after the table's paragraph, the conversion of the `timespec` to nanoseconds, so the cost names every operation. `std::bench`'s `next()` names `time::Instant::now` and its `clock_gettime` in its `Cost:`.
- **ROADMAP.md's `std::time` row** keeps the row's contents and adds a sentence on what is in place, as the `std::fs` row above it does, rather than rewriting the contents as Documentation Impact words it; the facts are the plan's.
- **`docs/std/bench.md`'s Limits** lost its whole first sentence, the clause on the wall clock and the median ignoring a step, since the median no longer needs to ignore a step; the paragraph now starts at "a comparison takes two variants".
- **Test-first:** the tests were run against a mutant of `time.cove` that read `CLOCK_REALTIME` and did not sleep again after `EINTR`; `clock_is_not_the_wall_clock` and `sleep_resumes_after_a_signal` failed, the other five passed, as their cases do not tell those two faults apart.
- **Audit round 1, documents that list std's modules:** the plan's Documentation Impact left the rationale and `docs/from-c.md` unchanged and did not name the README, but each lists every std module: the README's feature list, the rationale's module list and the C-patterns table, which has a row per module. Rule restored: the README's feature list and the rationale's module list name every std module, and the C-patterns table maps each module's C idiom; the tour's list, which names only some modules, stays as it is. Readers: the website and the documents' readers only; the rows add two whole-line table entries and no `cove` file block, so nothing `make test` compiles changes. `std::time` is now in all three, with two C-pattern rows (`clock_gettime` before and after, `nanosleep` in an `EINTR` loop).
- **Audit round 1, the signal test's import:** `time_test.cove` imports `std::posix::signal` in place of `import c "signal.h";`, which the plan's step 3 named. Rule restored: a test imports C headers through std's modules where one passes the header on (user decision on Cove-native tests, 2026-11-28); `std::posix::signal` exports `signal.h` whole, so `signal`, `SIGALRM` and `sig_atomic_t` stay unqualified and the test's code is unchanged.
