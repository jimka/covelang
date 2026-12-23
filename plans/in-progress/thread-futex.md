# Futex Mutex and Condition for std::thread — Implementation Plan

## Overview

`std::thread`'s `Mutex` and `Condition` stop wrapping glibc's `pthread_mutex_t` and `pthread_cond_t`. Each becomes a futex word of std's own, read and written with std's atomics, and waits and wakes through Linux's `futex` system call. A futex word is a 32-bit integer in user memory that threads can sleep on in the kernel until another thread wakes them. The goal is std's mutex at parity with Rust's `std::sync::Mutex` and Zig's `std.Io.Mutex`: today std takes 3.72 to 4.03 ns for an uncontended lock, add and unlock against their 3.15 to 3.21, and 12.07 to 12.85 ns with four threads against Zig's 9.24 to 9.53 ([docs/performance/limits.md:89](docs/performance/limits.md#L89)). The mutex is Zig's three-state mutex, with the uncontended lock one inlined compare-and-swap. The condition is a sequence counter, as Rust's is, plus a count of waiters, so a signal with no waiter makes no system call. The public API does not change. `Thread`, `spawn` and the atomics stay as they are, on pthreads and `stdatomic.h`.

The change lives in [lib/std/thread.cove:158](lib/std/thread.cove#L158) to [:352](lib/std/thread.cove#L352) (`Mutex` and `Condition`) and its imports ([:32](lib/std/thread.cove#L32)). It adds tests to [tests/std/source/thread_test.cove](tests/std/source/thread_test.cove), measures the existing `Mutex` rows of [bench/compare/source/thread_test.cove](bench/compare/source/thread_test.cove) again, and updates the guide, the rationale page, the limits page, the results, the roadmap, the ssot area and the API reference. Work on a branch from `feature/std-net-poll`, the unmerged stack that holds `std::thread`. Nothing under `src/` changes.

**Budget:** `lib/std/thread.cove` at most **190 lines of code** by `## Verification`'s formula (lines that are not blank and not only a comment, closing braces included); it has 151 now. The estimate is 182: the 65 code lines of today's `Mutex` and `Condition` go, and about 96 come: imports 3, state constants 3, `_futex_wait` 5, `_futex_wake` 4, `Mutex` 37, `Condition` 44. With the sectioned doc comments every declaration carries, the file grows by at most 150 lines in all. Tests: at most 130 lines added to `tests/std/source/thread_test.cove`. No other file of `lib/` changes.

---

## Architecture Decisions

### Zig's three-state mutex, with no spinning

The precedent is Zig 0.17.1's `std.Io.Mutex` (`/opt/zig/lib/std/Io.zig:1716`, the mutex the benchmark already runs), which is the mutex of Drepper's "Futexes Are Tricky" with three states:

| `_state` | Meaning |
| --- | --- |
| `UNLOCKED` (0) | no thread holds the mutex |
| `LOCKED` (1) | a thread holds it, and no thread sleeps on it |
| `CONTENDED` (2) | a thread holds it, and threads may sleep on it |

- `lock`: one compare-and-swap of `UNLOCKED` to `LOCKED`, with acquire order, inlined at the call. When it fails, `_lock_contended(found)` runs out of line: if `found` is `CONTENDED` it sleeps once first, then it exchanges `CONTENDED` in, with acquire order, until the exchange returns `UNLOCKED`, sleeping on the word between tries.
- `unlock`: one exchange of `UNLOCKED` in, with release order, inlined. When the old value was `CONTENDED`, it wakes one sleeper.
- `try_lock`: the same compare-and-swap as `lock`, and no slow path.

A thread woken from the slow path holds the mutex in `CONTENDED` even when no one else sleeps, so its unlock makes one wake call that finds nobody. Zig, Rust and Drepper accept that cost. The slow path does not spin before it sleeps.[^no-spin] The fast-and-slow split copies `io::FileWriter::write` and its `[[gnu::noinline]] _flush_and_write` ([lib/std/io.cove:282](lib/std/io.cove#L282), [:339](lib/std/io.cove#L339)).

### A sequence counter and a waiter count for Condition

A pthreads condition cannot wait with a mutex that is not a `pthread_mutex_t`, so `Condition` changes with `Mutex`. It holds two atomic words: `_sequence`, the futex word, which every signal and broadcast adds 1 to, and `_waiters`, the number of threads inside a wait.

- A wait, holding the mutex, reads `_sequence` into `seen` and adds 1 to `_waiters`. It unlocks the mutex and sleeps on `_sequence` while the word still holds `seen`. It then subtracts 1 from `_waiters` and locks the mutex again.
- `signal` adds 1 to `_sequence`, then wakes one sleeper only when `_waiters` is not 0. `broadcast` does the same and wakes every sleeper.

Every operation is relaxed: the mutex orders the two threads, as in Rust's futex condition (`library/std/src/sys/sync/condvar/futex.rs`).[^waiters] The kernel's futex check closes the remaining window: a signal that lands between the waiter's unlock and its sleep changes `_sequence`, so the sleep returns at once.

### One wait helper and one wake helper, on the monotonic clock

Two module functions make the system calls. Both mutex and condition use them:

- `_futex_wait(word, expected, deadline)` calls `syscall(SYS_futex, word, FUTEX_WAIT_BITSET_PRIVATE, expected, deadline, nullptr, FUTEX_BITSET_MATCH_ANY)`. It sleeps while `*word == expected`, until a wake or until `deadline`, an absolute `struct timespec` on `CLOCK_MONOTONIC`, or forever when `deadline` is null. It returns false only when the deadline passed (`ETIMEDOUT`); a wake, a changed word (`EAGAIN`) or a signal handler (`EINTR`) return true.[^bitset]
- `_futex_wake(word, count)` calls `syscall(SYS_futex, word, FUTEX_WAKE_PRIVATE, count)`: 1 for `unlock` and `signal`, `INT32_MAX` for `broadcast`.

`_PRIVATE` tells the kernel that the word is not shared with another process, which skips a lookup of the page.[^private] `syscall` comes from `std::posix::unistd`, which documents it ([lib/std/posix/unistd.cove:2334](lib/std/posix/unistd.cove#L2334)), `SYS_futex` from `sys/syscall.h`, and the `FUTEX_` names from `linux/futex.h`. `wait_for` keeps its clamped deadline on `time::Instant`'s clock, as today ([lib/std/thread.cove:318](lib/std/thread.cove#L318)), and passes it as an absolute deadline.

### Linux only, with no pthreads fallback

`thread.cove` imports `linux/futex.h` on every system, so `std::thread` builds only on Linux. On another system, the build stops at that import with libclang's error naming the missing header. There is no `#if __linux__` branch on pthreads, and no target file.[^linux-only] This departs from the roadmap's "POSIX first, Linux-only facilities later" for these two types, by the user's decision of 2026-12-23.

### The zero value is ready; init and destroy stay

With a futex word, `{}` is an unlocked mutex and an idle condition, as [docs/conventions.md](docs/conventions.md) asks of a struct ("Design a struct so that its zero value, `{}`, is valid and empty"). The doc comments say so. `init` stays: it stores zeros and returns `{}`, which is now always success. `destroy` stays as a debug check: it asserts that the mutex is unlocked or that no thread waits on the condition, and does nothing in a release build. Both become `inline`. The API is unchanged.[^keep-init]

### Misuse asserts, in debug builds only

Each check is an `assert`, so a release build pays nothing for it:

| Call | Assert | Catches |
| --- | --- | --- |
| `Mutex::unlock` | `previous != UNLOCKED`, on the value its exchange returned | an unlock of an unlocked mutex, also from `Condition::wait` without the lock |
| `Mutex::destroy` | `load(&self._state, RELAXED) == UNLOCKED` | a destroy of a held mutex |
| `Condition::destroy` | `load(&self._waiters, RELAXED) == 0` | a destroy while a thread waits |
| `_futex_wait` | `result == 0 \|\| errno == EAGAIN \|\| errno == EINTR \|\| errno == ETIMEDOUT` | a bad address or argument |
| `_futex_wake` | `result >= 0` | a bad address or argument |

An unlock by a thread that does not hold the mutex is not caught, as with glibc's default mutex.

### ThreadSanitizer follows the mutex through its atomics

The futex mutex carries no ThreadSanitizer annotations. TSan instruments every C11 atomic operation, so it sees `lock`'s acquire compare-and-swap or exchange and `unlock`'s release exchange. From those it orders the accesses inside and outside the lock exactly, as for Rust's and Zig's mutexes, which carry no annotations either. A race on data the mutex guards is reported, and data it does guard is not. What TSan loses are its mutex reports for `thread::Mutex`: lock-order inversions (potential deadlocks), and an unlock by a thread that does not hold the lock. The guide and the ssot say so, and the report to the user asks about it.[^tsan]

### Coordinator's change: pthreads under ThreadSanitizer, so its reports stay exact

This replaces the paragraph above and its question (coordinator's decision, 2026-12-23, by the user's rule that tools give exact information or say they cannot tell, rather than record a gap). Under `#if __has_feature(thread_sanitizer)`, `Mutex` and `Condition` keep today's pthreads layout and bodies, which TSan intercepts, so a TSan build keeps every report it gives today: races, lock-order inversions and an unlock by a thread that does not hold the lock. Every other build gets the futex mutex and condition of this plan. The public API, the `{}`-is-ready rule and the misuse asserts are the same in both branches, so a program behaves the same in either; only the layout differs, and a whole program is compiled with one set of flags. `std-tsan` then tests the pthreads branch and every other std run the futex branch. Keep the branches small: one `#if` around the two structs' fields and one around their impl bodies, sharing the doc comments; whatever does not depend on the branch (the asserts, `wait_for`'s deadline) is written once. If `{}` cannot be a ready pthreads mutex in the TSan branch (`PTHREAD_MUTEX_INITIALIZER` is all zeros in glibc; check it and say so), keep what today's code does there. The guide and the ssot record this rule, not a TSan gap.

**Budget, replacing the one above:** `lib/std/thread.cove` at most **255 lines of code** by the formula (the 65 code lines of today's `Mutex` and `Condition` stay, inside the TSan branch), and the file grows by at most 220 lines in all. Tests unchanged: at most 130 lines added. If the kept branch can share more, spend less.

### Memory

A `Mutex` is 4 bytes, against `pthread_mutex_t`'s 40 on x86-64, and a `Condition` is 8, against `pthread_cond_t`'s 48. A struct that guards a field with a mutex shrinks by 36 bytes. The rationale page and the ssot record the sizes.

---

## Public API

The signatures do not change. The fields change, and so do the doc comments' rules and costs.

```cove
struct Mutex {
    atomic uint32_t _state;    // UNLOCKED, LOCKED or CONTENDED: the futex word threads sleep on
}

impl Mutex {
    inline Error init();             // stores UNLOCKED; always returns {}
    inline void destroy();           // asserts unlocked in debug builds; nothing in release builds
    inline void lock();
    inline bool try_lock();
    inline void unlock();
    [[gnu::noinline]] void _lock_contended(uint32_t found);    // lock's slow path
}

struct Condition {
    atomic uint32_t _sequence;    // the futex word: 1 added by every signal and broadcast
    atomic uint32_t _waiters;     // the threads inside wait and wait_for
}

impl Condition {
    inline Error init();          // stores zeros; always returns {}
    inline void destroy();        // asserts no waiter in debug builds; nothing in release builds
    inline void wait(Mutex *mutex);
    bool wait_for(Mutex *mutex, time::Duration timeout);
    inline void signal();
    inline void broadcast();
    bool _wait(Mutex *mutex, const struct timespec *deadline);    // wait's and wait_for's body
}

bool _futex_wait(atomic uint32_t *word, uint32_t expected, const struct timespec *deadline);
[[gnu::noinline]] void _futex_wake(atomic uint32_t *word, int32_t count);
```

---

## Internal Structure

The new state constants and helpers sit together before `struct Mutex`, under a heading comment:

```cove
static constexpr uint32_t UNLOCKED = 0;     // no thread holds the mutex
static constexpr uint32_t LOCKED = 1;       // a thread holds it, and none sleeps on it
static constexpr uint32_t CONTENDED = 2;    // a thread holds it, and threads may sleep on it

bool _futex_wait(atomic uint32_t *word, uint32_t expected, const struct timespec *deadline) {
    long result = syscall(SYS_futex, word, FUTEX_WAIT_BITSET_PRIVATE, expected, deadline, nullptr,
                          FUTEX_BITSET_MATCH_ANY);

    assert(result == 0 || errno == EAGAIN || errno == EINTR || errno == ETIMEDOUT);    // else a misuse; debug only

    return result == 0 || errno != ETIMEDOUT;
}
```

A header copy of an inline method may use a file-scope `static constexpr` object (spec 7.5), as `std::hash` does ([lib/std/hash.cove:84](lib/std/hash.cove#L84)).

The mutex's fast and slow paths:

```cove
inline void lock() {
    uint32_t found, bool taken = compare_exchange(&self._state, UNLOCKED, LOCKED, ACQUIRE);

    if (__builtin_expect(!taken, 0)) {
        self._lock_contended(found);
    }
}

[[gnu::noinline]] void _lock_contended(uint32_t found) {
    if (found == CONTENDED) {
        (void)_futex_wait(&self._state, CONTENDED, nullptr);    // woken, or the state changed: the loop tries
    }

    while (exchange(&self._state, CONTENDED, ACQUIRE) != UNLOCKED) {
        (void)_futex_wait(&self._state, CONTENDED, nullptr);    // as above
    }
}

inline void unlock() {
    uint32_t previous = exchange(&self._state, UNLOCKED, RELEASE);

    assert(previous != UNLOCKED);    // an unlock of an unlocked mutex; debug builds only

    if (previous == CONTENDED) {
        _futex_wake(&self._state, 1);
    }
}
```

`try_lock` is `uint32_t _, bool taken = compare_exchange(&self._state, UNLOCKED, LOCKED, ACQUIRE); return taken;`.

The condition's wait and signal:

```cove
bool _wait(Mutex *mutex, const struct timespec *deadline) {
    uint32_t seen = load(&self._sequence, RELAXED);

    (void)fetch_add(&self._waiters, 1, RELAXED);    // the count before is not needed
    mutex.unlock();
    bool woken = _futex_wait(&self._sequence, seen, deadline);
    (void)fetch_sub(&self._waiters, 1, RELAXED);    // as above
    mutex.lock();

    return woken;
}

inline void signal() {
    (void)fetch_add(&self._sequence, 1, RELAXED);    // a waiter compares its own copy, not this result

    if (load(&self._waiters, RELAXED) != 0) {
        _futex_wake(&self._sequence, 1);
    }
}
```

`broadcast` is `signal` with `INT32_MAX` in place of 1. `wait` is `(void)self._wait(mutex, nullptr);`, with a comment that a wait may end early anyway, so the result tells the caller nothing. `wait_for` keeps its first three lines ([lib/std/thread.cove:319](lib/std/thread.cove#L319) to [:321](lib/std/thread.cove#L321)) and ends in `return self._wait(mutex, &at);`.

---

## Ordered Implementation Steps

1. **Build the release compiler in the worktree:** `make PROFILE=release`. The `cove_*` tools and the checks below use it.

2. **`lib/std/thread.cove`: imports and the file comment.**
    - Replace the comment at [:29](lib/std/thread.cove#L29) to [:31](lib/std/thread.cove#L31) with: threads are POSIX's `pthread.h`; `Mutex` and `Condition` are futex words of std's own, waiting and waking through Linux's `futex` system call, which glibc does not wrap; a `pthread_` function returns 0 or its error number, so `spawn`'s failure is built from it; calls that fail only on a broken contract are checked by `assert`, in debug builds only.
    - Change `import std::libc::errno;`'s comment to `// EAGAIN, EINTR and ETIMEDOUT, the futex call's answers`. `EBUSY` is no longer used.
    - Change `import std::libc::stdint;`'s comment to `// uint32_t, int32_t, INT32_MAX, int64_t and INT64_MAX`.
    - After `import std::libc::time as ctime;`, add three imports, with end-of-line comments aligned:
        - `import std::posix::unistd { syscall };    // the futex system call, which glibc does not wrap`
        - `import c "sys/syscall.h";    // SYS_futex`
        - `import c "linux/futex.h";    // FUTEX_WAIT_BITSET_PRIVATE, FUTEX_WAKE_PRIVATE and FUTEX_BITSET_MATCH_ANY`
    - Change `import std::thread::raw;`'s comment to `// pthread.h, for threads, and stdatomic.h`.
    - Check: a scratch file with these three imports and one `syscall(SYS_futex, &word, FUTEX_WAKE_PRIVATE, INT32_MAX)` builds with `-Werror -Wall -Wextra -pedantic-errors` (checked while drafting); the module itself compiles in step 6.

3. **`lib/std/thread.cove`: the state constants and the two helpers,** between `Thread`'s impl (ends at [:156](lib/std/thread.cove#L156)) and `struct Mutex`. First a heading comment followed by a blank line ("The futex words of Mutex and Condition, and the two system calls on them."). Then the three `static constexpr uint32_t` constants of `## Internal Structure`, then `_futex_wait`, then `[[gnu::noinline]] void _futex_wake(atomic uint32_t *word, int32_t count)`, whose body is `[[maybe_unused]] long result = syscall(SYS_futex, word, FUTEX_WAKE_PRIVATE, count);` and `assert(result >= 0);` with the comment `// fails only for a bad word; debug builds only`. Each function gets the sectioned doc comment of [docs/conventions.md:365](docs/conventions.md#L365): summary, `Parameters:`, `Returns:` (`_futex_wait` only), `Cost:` ("One `futex` system call: a sleep in the kernel until a wake, the deadline or a signal, or an immediate return when `*word` differs from `expected`" and "One `futex` system call, which wakes up to `count` threads; the kernel decides"). Say in each summary that it is named with `_` because only std::thread's own methods, and their copies in other modules, call it.

4. **`lib/std/thread.cove`: `Mutex`** ([:158](lib/std/thread.cove#L158) to [:235](lib/std/thread.cove#L235)), replaced whole.
    - The struct doc comment: a lock that one thread holds at a time, in 4 bytes. The zero value, `{}`, is unlocked and ready, and `init` makes a mutex unlocked again. Never copy or move it while a thread uses it. A thread that locks it again while holding it deadlocks. Only the thread that locked it unlocks it, which debug builds check only for an unlock of an unlocked mutex. It works within one process: in memory shared with another process, a sleeper is never woken. The field is `atomic uint32_t _state;` with the comment of `## Public API`.
    - `inline Error init()`: `store(&self._state, UNLOCKED, RELAXED); return (Error){};`. Returns: "`Error`: `{}`, always: the mutex needs nothing from the system". Cost: "One store."
    - `inline void destroy()`: the assert of the misuse table, with `// a destroy of a held mutex; debug builds only`. Doc: ends the mutex, which must be unlocked; the zero value or `init` makes it ready again. Cost: "Nothing in a release build; a load and a compare in a debug build."
    - `inline void lock()` and `[[gnu::noinline]] void _lock_contended(uint32_t found)` as `## Internal Structure` shows. `lock`'s Cost: "One atomic compare-and-swap, inlined, when the mutex is free; else a call of `_lock_contended`." `_lock_contended`'s doc: lock's slow path, named with `_` as only `lock` calls it; `found` is the state `lock`'s compare-and-swap found. Cost: "An atomic exchange per try, and a `futex` wait system call between tries, until the holder unlocks."
    - `inline bool try_lock()`: as `## Internal Structure` says. The `Returns:` item stays. Cost: "One atomic compare-and-swap."
    - `inline void unlock()` as `## Internal Structure` shows. Cost: "One atomic exchange, inlined, and a `futex` wake system call when a thread may sleep on the mutex."
    - Check: `grep -n 'pthread_mutex' lib/std/thread.cove` finds nothing.

5. **`lib/std/thread.cove`: `Condition`** ([:237](lib/std/thread.cove#L237) to [:352](lib/std/thread.cove#L352)), replaced whole.
    - The struct doc comment keeps its first two sentences and "Its timed waits read the monotonic clock." It then says: 8 bytes; the zero value, `{}`, is ready, and `init` makes a condition idle again; never copy or move it while a thread uses it; call `destroy` only once no thread waits on it. The two fields as `## Public API` shows.
    - `inline Error init()`: two relaxed `store`s of 0, then `return (Error){};`. Returns and Cost as `Mutex::init`'s, "Two stores."
    - `inline void destroy()`: the assert of the misuse table, with `// a destroy while a thread waits; debug builds only`. Cost as `Mutex::destroy`'s.
    - `bool _wait(Mutex *mutex, const struct timespec *deadline)` as `## Internal Structure` shows. Doc: the body of `wait` and `wait_for`, named with `_` as only they call it; `deadline` is an absolute time on `CLOCK_MONOTONIC`, or null for none. Returns: "`bool`: false once the deadline has passed; true when woken, by a signal, a broadcast, or spuriously". Cost: "Two atomic adds, the unlock and lock of `mutex`, and a `futex` wait system call, which returns at once when a signal came after the read of `_sequence`."
    - `inline void wait(Mutex *mutex)`: `(void)self._wait(mutex, nullptr);` with its comment. Parameters unchanged. Cost: "As `_wait`, with no deadline."
    - `bool wait_for(Mutex *mutex, time::Duration timeout)`: the deadline lines stay; the last line is `return self._wait(mutex, &at);`. The doc keeps its Parameters and Returns. Cost: "A `clock_gettime`, usually answered in user space, then `_wait` with the deadline."
    - `inline void signal()` and `inline void broadcast()` as `## Internal Structure` shows. Costs: "An atomic add and a load, inlined; a `futex` wake system call only when a thread waits."
    - Check: `grep -n 'pthread_cond\|pthread_condattr' lib/std/thread.cove` finds nothing, and the size formula of `## Verification` gives at most 190.

6. **Tests: `tests/std/source/thread_test.cove`.** Keep every existing test. Add the five below after `init_and_destroy_succeed_on_zero_values` (line 447), each type and task with a doc comment as the file's others have. A test file may read another module's statics (spec 7.8 and 7.9), so the tests name `thread::CONTENDED` and `thread::UNLOCKED`.
    - `a_zero_value_mutex_and_condition_work_without_init`: `thread::Mutex lock = {};` and `thread::Condition condition = {};`, no `init`. `test::check(lock.try_lock())`, `test::check(!lock.try_lock())`, `lock.unlock()`, `lock.lock()`, `condition.signal()`, `condition.broadcast()`, `test::check(!condition.wait_for(&lock, 0))`, `lock.unlock()`, then `condition.destroy()` and `lock.destroy()`.
    - `a_blocked_lock_sleeps_until_the_unlock_wakes_it`: a task `Taker { thread::Mutex *lock; bool took; }` whose `run` locks, sets `took`, and unlocks. The test locks a `{}` mutex, spawns the taker, and loops `while (thread::load(&lock._state, thread::RELAXED) != thread::CONTENDED) { time::sleep(time::MILLISECOND); }`, so the taker is in `_lock_contended`. It then unlocks, joins, checks `taker.took`, and checks with `test::equal<uint32_t>` that `_state` is `thread::UNLOCKED`. It reads `took` only after the join, so TSan sees no race.
    - `a_turn_handed_back_and_forth_wakes_each_waiter`: `enum : int { ROUNDS = 1000, };` beside `STEPS`. A struct `Turns { thread::Mutex lock; thread::Condition changed; int turn; }` and a task `TurnTaker { Turns *turns; int me; }` whose `run` does `ROUNDS` times: lock; `while (turns.turn != me) { turns.changed.wait(&turns.lock); }`; `turns.turn = 1 - me;`; `turns.changed.signal();`; unlock. The test spawns takers 0 and 1 on one `{}` `Turns`, joins both, and checks `turn == 0`. A lost wake-up hangs it, and cove's 10 s limit fails it.
    - `unlocking_an_unlocked_mutex_asserts`: shaped as `contains_checks_its_range` ([tests/std/source/bitset_test.cove:450](tests/std/source/bitset_test.cove#L450)): `if (!test::debug_checks()) { test::skip("built without asserts"); }`, then `thread::Mutex lock = {};`, `test::expect_abort("previous != UNLOCKED");`, `lock.unlock();`.
    - `destroying_a_locked_mutex_asserts`: the same shape. Lock a `{}` mutex, `test::expect_abort("load(&self._state, RELAXED) == UNLOCKED");`, `lock.destroy();`. Each text is the assert's condition as written in Cove, as `bitset_test`'s `"i < self._size"` is; if the first run's abort message shows another text, use that text.
    - Check: in `tests/std`, `../../build/release/cove test --filter thread_test:: -Werror` passes every test. `--release` passes too, skipping the two assert tests.

7. **ThreadSanitizer and the machine code.**
    - `make test ONLY='std-tsan*'` passes, with every thread test run and none skipped.
    - Planted race: in a scratch copy of `tests/std`, make `LockedAdder::run` add to `count` without the lock when `i` is even. `cove test --filter thread_test::a_mutex_guards_a_shared_counter` with `-fsanitize=thread` in `[build]`'s `cflags` and `ldflags` must fail with `WARNING: ThreadSanitizer: data race`. Throw the copy away.
    - Machine code: build a scratch program with `build/release/cove build --cflag -O2 --cflag -DNDEBUG`, whose `[[gnu::noinline]]` function locks a `thread::Mutex`, adds 1 to a counter and unlocks it, n times. `objdump -d --no-show-raw-insn` of that function shows one `lock cmpxchg` and one `xchg` in the loop. Its only calls are to the symbols ending in `_lock_contended` and `_futex_wake`, off the loop's straight path.

8. **Measure and record.** Run `make PROFILE=release bench-compare ZIG=/opt/zig/build/stage3/bin/zig` alone on the machine ([docs/performance.md:28](docs/performance.md#L28)). The benchmark's code does not change.
    - Parity check before recording: in both tables (default and x86-64-v3), for the four rows `Mutex lock and unlock` and `Mutex, 4 threads` against `std::sync::Mutex (Rust)` and `std.Io.Mutex (Zig)`, each std column's time is at most the contender's time plus both spreads. If a row misses, find the cause in the machine code of step 7 before going on, and report it. Do not add spinning or other tuning this plan does not name.
    - [docs/performance/results.md](docs/performance/results.md): replace the eight `Mutex` rows of each table ([:459](docs/performance/results.md#L459) to [:466](docs/performance/results.md#L466) and [:973](docs/performance/results.md#L973) to [:980](docs/performance/results.md#L980)) with the new run's. Change the header line at [:18](docs/performance/results.md#L18) to "The `spawn and join` rows come from a later run of their own, on 2026-12-23, with the same machine and tools, and the `Mutex` rows from another, on <date>, at commit <short sha>." Leave the other rows alone.
    - [docs/performance/limits.md:89](docs/performance/limits.md#L89): delete the `thread::Mutex` bullet when every row met parity. Otherwise rewrite it with the measured numbers and the cause step 8's search found.
    - Check: `grep -c 'Mutex lock and unlock' docs/performance/results.md` is 8, and `grep -n 'glibc.s mutex' docs/performance/limits.md` finds nothing when parity held.

9. **Guide: [docs/std/thread.md](docs/std/thread.md).**
    - Lines 5 to 7: `std::thread` starts threads with POSIX's `pthread.h`, locks and waits with Linux's `futex` system call, and does its atomics with C's `stdatomic.h`, passing on none of their names.
    - `## Mutexes` (line 83): the zero value is unlocked and ready, and `init` is optional and never fails. A `Mutex` is 4 bytes. `lock` is one inlined compare-and-swap when the mutex is free, and sleeps in the kernel while another thread holds it. Rewrite the paragraph at lines 95 to 97: never copy or move a `Mutex` while a thread uses it; keep it in the struct it guards, or in static storage, and pass a pointer; debug builds assert an unlock of an unlocked mutex and a destroy of a held one.
    - `## Condition variables` (line 99): "`init` and `destroy` work as a `Mutex`'s do" stays; add that a `Condition` is 8 bytes and that a signal or broadcast with no waiter makes no system call.
    - `## Finding data races` (line 159): replace lines 170 and 171. TSan follows `std::thread`'s threads, since they are pthreads', and its mutexes and conditions through their atomic operations, so a race on data a `Mutex` guards prints its report with the `.cove` lines of both accesses. It does not report lock-order inversions (potential deadlocks) for a `thread::Mutex`, or an unlock by a thread that does not hold it, as for Rust's and Zig's mutexes. Keep the sentence on a test that raced.
    - `## Limits` (line 183): add "`Mutex` and `Condition` need Linux, whose `futex` call they sleep and wake through, and work within one process." Keep the other items.
    - Check: `make test ONLY='docs/std/thread.md'`.

10. **Rationale: [docs/rationale/threads.md](docs/rationale/threads.md).**
    - The `Race detection` bullet (line 6): ThreadSanitizer intercepts `pthread_create` and `pthread_join`, and neither `thrd_create` nor `thrd_join`.
    - Replace the paragraph at lines 18 to 20 with one on the futex words, by the user's decision of 2026-12-23. `Mutex` is Zig's three-state mutex, so the uncontended lock is one inlined compare-and-swap and the unlock one exchange. `Condition` is a sequence counter with a count of waiters. Both are ready as `{}`. A `Mutex` is 4 bytes against `pthread_mutex_t`'s 40 on x86-64, and a `Condition` 8 against `pthread_cond_t`'s 48.
    - The paragraph at lines 27 to 29: the deadline goes to the `futex` call as an absolute time on `CLOCK_MONOTONIC`.
    - `**Cost.**` (lines 41 to 58): `Mutex::lock` and `unlock` are an inlined compare-and-swap and exchange, with a `futex` call only when threads contend. A signal makes a `futex` call only when a thread waits. Replace the ratio table's two `Mutex` rows with the new default-flag ratios. Replace lines 57 and 58 with a sentence naming the result: std's mutex at parity with Rust's and Zig's.
    - `**Not chosen.**`: replace the futex bullet (lines 74 and 75) with five bullets, one sentence each, from this plan's footnotes: glibc's mutex[^glibc], spinning before sleeping[^no-spin], a pthreads fallback under `#if`[^linux-only], ThreadSanitizer annotations[^tsan], and a signal that always wakes[^waiters].
    - Check: `make test ONLY='docs/rationale/threads.md'`.

11. **Other pages.**
    - [docs/std/README.md:31](docs/std/README.md#L31): "… over POSIX's `pthread.h`, Linux's `futex` and C's `stdatomic.h`."
    - [ROADMAP.md:22](ROADMAP.md#L22) and [:102](ROADMAP.md#L102): after "Linux-only facilities such as `epoll` come later", add "; `std::thread`'s `Mutex` and `Condition` are Linux futexes already (user decision, 2026-12-23)". Row [:110](ROADMAP.md#L110): "over `pthread.h`, Linux's `futex` and `stdatomic.h`"; name `plans/implemented/thread-futex.md` beside `std-thread.md`; replace the mutex ratios with the new ones.
    - Check: `grep -n 'futex' ROADMAP.md docs/std/README.md` finds the three lines.

12. **The ssot: [.agents/ssot/std-thread.md](.agents/ssot/std-thread.md).**
    - Summary line and the index line ([.agents/ssot/README.md:45](.agents/ssot/README.md#L45)): "a facade over `pthread.h`" becomes "threads over `pthread.h`, `Mutex` and `Condition` futex words of std's own, Linux only". "initialized in place" becomes "ready as `{}`".
    - `## Decisions`: add the user decision of 2026-12-23. A Linux futex mutex for `std::thread`, as fast as Rust's and Zig's, departing from the roadmap's POSIX-first order. Performance first, memory second, with the two sizes. The pthreads-over-`threads.h` decision still holds for threads.
    - `## Plan choices`: under a new line "Plan choices of `plans/implemented/thread-futex.md` (<date>), not the user's and open to change:", one sentence each for Zig's mutex without spinning, the condition's sequence and waiter count, the two helpers on `FUTEX_WAIT_BITSET_PRIVATE` and `FUTEX_WAKE_PRIVATE`, Linux only with no fallback, `{}` ready with `init` and `destroy` kept, the misuse asserts, and no TSan annotations. In the `std-thread` list, rewrite the `init`/`destroy` bullet and the `pthread_condattr_setclock` bullet to point at the new ones. Leave the others.
    - `## Known gaps`: TSan reports no lock-order inversion and no unlock by another thread for `thread::Mutex`. A wait that sleeps through exactly 2^32 signals sees `_sequence` unchanged and sleeps on, as Rust's condition does. A `Mutex` or `Condition` in memory shared between processes never wakes a sleeper of the other process.
    - Check: `grep -n 'thread-futex' .agents/ssot/std-thread.md`.

13. **API reference:** `make PROFILE=release api-docs`. Check: `git diff --stat docs/api/` shows only `docs/api/std/thread.md`.

14. **Targeted checks:** `make test ONLY='std* docs/std/thread.md docs/rationale/threads.md api-docs api/examples fmt/std project/test_vscode site'`. That runs std's tests in debug, release, release with asserts, under UBSan, the thread tests under TSan, `std/counts`, and the target runs (wider instruction sets, `COVE_STD_NO_RUNTIME_SIMD`, AArch64 and RISC-V 64 under QEMU), plus the documents, the doc-comment checks, formatting and the site.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/thread.cove` |
| Modify | `tests/std/source/thread_test.cove` |
| Modify | `docs/std/thread.md` |
| Modify | `docs/rationale/threads.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/performance/results.md` |
| Modify | `docs/performance/limits.md` |
| Modify | `docs/api/std/thread.md` (written by `make api-docs`) |
| Modify | `ROADMAP.md` |
| Modify | `.agents/ssot/std-thread.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

The mutex's states, all unit-testable through `_state` and the tests of step 6:

| Call | State before | Result and state after | System calls |
| --- | --- | --- | --- |
| `lock` | `UNLOCKED` | holds it; `LOCKED` | none |
| `lock` | `LOCKED` | marks `CONTENDED`, sleeps until an unlock wakes it, then holds it in `CONTENDED` | a wait per wake-up |
| `lock` | `CONTENDED` | sleeps first, then as above | a wait per wake-up |
| `try_lock` | `UNLOCKED` | true; `LOCKED` | none |
| `try_lock` | `LOCKED` or `CONTENDED` | false; unchanged | none |
| `unlock` | `LOCKED` | `UNLOCKED` | none |
| `unlock` | `CONTENDED` | `UNLOCKED`, one sleeper woken | one wake |
| `unlock` | `UNLOCKED` | debug: aborts on `previous != UNLOCKED`; release: stays `UNLOCKED` | none |
| `destroy` | `LOCKED` | debug: aborts; release: nothing | none |
| any call | `{}`, no `init` | as `UNLOCKED` | as above |

The condition, unit-testable except the system-call column, which `strace -f -e futex` on a scratch program shows when wanted:

| Call | Situation | Result | System calls |
| --- | --- | --- | --- |
| `signal` or `broadcast` | no thread waits | `_sequence` + 1 | none |
| `signal` | threads wait | one wakes | one wake of 1 |
| `broadcast` | threads wait | every one wakes | one wake of `INT32_MAX` |
| `wait_for(&m, 0)` or `(&m, -time::SECOND)` | no signal | false at once | one wait, which times out at once |
| `wait_for(&m, 20 * time::MILLISECOND)` | no signal | false after at least 20 ms | one wait |
| `wait_for(&m, INT64_MAX)` | a signal | true | one wait |
| `wait` or `wait_for` | a signal between the read of `_sequence` and the sleep | returns at once, true | one wait, which finds the word changed |
| `wait` | the mutex not held | debug: aborts in `unlock` | none |
| `destroy` | a thread waits | debug: aborts | none |

Every existing test of `thread_test.cove` passes unchanged, also under TSan (`std-tsan debug`), UBSan and QEMU.

---

## Verification

- Size: `grep -cvE '^\s*(//.*|/\*\*.*|\*.*|\*/)?$' lib/std/thread.cove` is at most 190, and `git diff --stat lib/` shows only `lib/std/thread.cove`, with at most 150 lines added net.
- Doc layouts: `python3 tools/docs/gen_api.py --doc-format build/release/cove std::thread` prints no fault.
- Tests: step 6's runs, then step 7's TSan run, planted race and machine code, then step 14's targeted checks.
- Benchmark: step 8's run and its parity check, in both tables, against Rust and Zig, in one thread and four.
- Docs: `make docs` passes through step 14's `site`; `make test ONLY='docs/std/thread.md'` compiles `counter.cove`, which still calls `init` and `destroy`.
- Greps: `grep -n 'pthread_mutex_t\|pthread_cond_t' lib/std/thread.cove` finds nothing.

---

## Documentation Impact

`Mutex` and `Condition` keep their names and signatures, so no page names a removed symbol. What changes is what the pages say about them: the cost, the zero value, the size, Linux only, and ThreadSanitizer's reports. The pages are the guide ([docs/std/thread.md](docs/std/thread.md)), the rationale ([docs/rationale/threads.md](docs/rationale/threads.md)), the std index ([docs/std/README.md:31](docs/std/README.md#L31)), the results and limits pages, the roadmap, and `docs/api/std/thread.md` by `make api-docs`. The spec, the tour, the README's feature list and `docs/from-c.md` say nothing about how the mutex is built and stay as they are. `docs/from-c.md:225` maps `pthread_create`, which does not change. No `nav` entry changes.

---

## Potential Challenges

- **`syscall` is variadic,** so a wrong argument type is not caught. Pass exactly `word` (an `atomic uint32_t *`), the `FUTEX_` operation, `expected` as `uint32_t`, the `const struct timespec *`, `nullptr` and `FUTEX_BITSET_MATCH_ANY`, in that order. `Condition`'s tests and step 7's machine-code check exercise both calls.
- **The four-thread row is noisy:** run step 8 alone on the machine, as every comparison run is.
- **The assert tests under TSan:** `std-tsan debug` runs them, as it skips none. `unlock` asserts after its exchange and before any wake, so the abort comes with no TSan report. If TSan's handling of `SIGABRT` still fails them there, report it rather than skipping them.
- **QEMU's user mode passes `futex` through to the host kernel,** so the AArch64 and RISC-V 64 runs of step 14 exercise the real calls. `SYS_futex` exists on both, as both are 64-bit.

---

## Critical Files

- [lib/std/thread.cove](lib/std/thread.cove): the module changed; its atomics (`compare_exchange`, `exchange`, `load`, `store`, `fetch_add`, `fetch_sub`, from line 412) are what the mutex uses.
- `/opt/zig/lib/std/Io.zig:1716`: Zig 0.17.1's `Mutex`, the precedent for the mutex.
- `~/.rustup/toolchains/stable-x86_64-unknown-linux-gnu/lib/rustlib/src/rust/library/std/src/sys/sync/condvar/futex.rs` and `…/sys/pal/unix/futex.rs`: Rust's condition and its `FUTEX_WAIT_BITSET` call, the precedent for the condition.
- [lib/std/io.cove:282](lib/std/io.cove#L282) and [:339](lib/std/io.cove#L339): the inline fast path with a `[[gnu::noinline]]` `_` slow path.
- [tests/std/source/thread_test.cove](tests/std/source/thread_test.cove) and [tests/std/source/bitset_test.cove:450](tests/std/source/bitset_test.cove#L450): the tests' shapes, the assert test's included.
- [bench/compare/source/thread_test.cove](bench/compare/source/thread_test.cove) and [docs/performance.md](docs/performance.md): the rows step 8 measures again, and how to run them.
- [.agents/ssot/std-thread.md](.agents/ssot/std-thread.md), [plans/implemented/std-thread.md](plans/implemented/std-thread.md) and [docs/conventions.md](docs/conventions.md): the decisions kept, and the doc-comment layout.

---

## Non-Goals

- **Other systems.** No pthreads fallback and no FreeBSD `_umtx_op` path. `std::thread` is Linux only.
- **TSan's mutex reports** for `thread::Mutex` (lock-order inversions, an unlock by another thread). They need `__tsan_mutex_*` annotations that std cannot declare today ([^tsan]); a follow-up, if the user wants it.
- **Removing `init` and `destroy`,** now that `{}` is ready. The API stays as it is.
- **A timed lock, priority inheritance, a recursive mutex, requeueing waiters on broadcast.** None is asked for; glibc's default mutex has none of the last three either.
- **`Thread`, `spawn`, `join`, `detach` and the atomics.** They stay on pthreads and `stdatomic.h`, unchanged.
- **New benchmark works.** The existing `Mutex` rows are measured again. A condition variable ping-pong mostly measures the kernel's context switch, as the std-thread plan found.

---

## Notes

[^no-spin]: Rust's mutex (`library/std/src/sys/sync/mutex/futex.rs`) spins up to 100 times on `pause` before it sleeps; Zig's does not spin. In the existing benchmark with four threads, Rust's took 27.62 to 28.99 ns, 1.71 to 2.42 times glibc's, and Zig's 9.24 to 9.53 ([docs/performance/results.md:465](docs/performance/results.md#L465)). A prototype of this plan's mutex, Zig's shape written in Cove, measured 3.27 ns in one thread and 9.6 ns in four, against glibc's 3.97 and 12.5, on the benchmark's machine while drafting. Without spinning there is also no per-architecture pause instruction to choose.

[^waiters]: Rust's `notify_one` and `notify_all` always make a `futex` wake call, even when no thread waits. glibc's `pthread_cond_signal` makes none then, so Rust's shape would make a signal with no waiter slower than std's is today. The waiter count costs two relaxed atomic adds per wait, next to a system call. It is correct without stronger orders: a waiter adds itself while it holds the mutex, and a signaller that changed the waiter's condition under the mutex locked it after the waiter's unlock, so the mutex's release and acquire make the count visible to the signaller's load. A signaller that changes the condition without the mutex can lose a wake-up, with pthreads too. Zig's `Condition` counts waiters and signals in one packed word with an epoch, which is more code for the same result here.

[^bitset]: `FUTEX_WAIT` takes a relative timeout, so a wait that a signal handler interrupts would have to compute the time left again. `FUTEX_WAIT_BITSET` takes an absolute deadline on `CLOCK_MONOTONIC`, which `wait_for` already computes, and with `FUTEX_BITSET_MATCH_ANY` and no deadline it behaves as `FUTEX_WAIT`, so one helper serves the mutex too. Rust's Linux `futex_wait` uses the same call. `EINTR` returns true, so a waiter treats it as a spurious wake-up, which the condition's contract allows and the mutex's loop absorbs.

[^private]: pthreads' default mutex and condition are process-private too (`PTHREAD_PROCESS_PRIVATE`), and using one in memory shared between processes is undefined. With `_PRIVATE`, the kernel keys the sleeper by address in the process, not by the shared page, which is faster.

[^linux-only]: A pthreads branch would need `import c "pthread.h"` for the types under `#if !defined(__linux__)` and `import c "linux/futex.h"` under `#if defined(__linux__)`. Cove has no conditional import: spec 2.4 puts a conditional include in a C header of one's own, and std has no C code ([.agents/ssot/target-files.md](.agents/ssot/target-files.md)). Target files are chosen by architecture only, with no operating-system names (user decision, 2026-11-26). Such a branch would also never be compiled by `make test`, which runs on Linux. std already needs Linux elsewhere: `std::test` imports `linux/prctl.h`, and `std::net` calls `accept4`. With the import, a build on another system stops with libclang's "'linux/futex.h' file not found", which names the cause.

[^keep-init]: The request asked for the API to stay unless a change is needed, and none is: `init` and `destroy` still make sense as "make ready" and "check and end". Removing them would change every caller, the guide's `counter.cove`, the benchmark and the tests, for no speed. The report asks whether to remove them later.

[^glibc]: glibc's `pthread_mutex_lock` is a call into the C library that reads the mutex's kind (normal, recursive, error-checking, robust, priority-inheriting) before its compare-and-swap, and a `pthread_mutex_t` is 40 bytes on x86-64. That is the 0.6 to 0.8 ns per lock and unlock that `docs/performance/limits.md` recorded.

[^tsan]: Investigated while drafting. Rust's and Zig's futex mutexes carry no TSan annotations, and TSan follows them through their atomics. Abseil annotates its `Mutex` with `__tsan_mutex_pre_lock`, `__tsan_mutex_post_lock`, `__tsan_mutex_pre_unlock` and `__tsan_mutex_post_unlock`, declared in `sanitizer/tsan_interface.h`. Cove cannot use those here. The header comes with `libclang-rt-20-dev`, which a user of std may lack, and Cove has no conditional import. A name with `__` can be reached only by listing it on an `import c` line, and an `[[export]]` name may not contain `__` (user decision, 2026-11-22, [.agents/ssot/mangling.md](.agents/ssot/mangling.md)). TSan's older `AnnotateRWLockAcquired` and `AnnotateRWLockReleased` have plain names, and declaring them under `#if __has_feature(thread_sanitizer)` works in a Cove file: a prototype reported a lock-order inversion and an unlock of an unlocked mutex. But that API has no try-lock flag. A thread that holds `b` and calls `a.try_lock()` while others lock `a` then `b` got a false lock-order-inversion report, which pthreads' `trylock` never gives. A false report is worse than none, so the plan uses no annotations. An exact follow-up would let std declare the `__tsan_mutex_*` functions under that `#if`, by changing the `[[export]]` rule for reserved C names or allowing a conditional `import c`; then each of `lock`, `try_lock` (with `__tsan_mutex_try_lock`), `unlock` and `destroy` gains a three-line `#if` block. The same prototype, with no annotations, had TSan report a planted race on a counter that one thread changed outside the lock.

## Implementation Notes

- **Only `Mutex` has a ThreadSanitizer branch; `Condition` has one form.** The coordinator's change asked for both types to keep pthreads under TSan. `Condition`'s futex form loses none of TSan's reports: TSan has no report of its own for a condition variable, and `_wait` releases and retakes the mutex through `Mutex::unlock` and `Mutex::lock`, which in a TSan build are glibc's, so TSan sees the unlock and lock it would see inside `pthread_cond_wait`, and reports a wait without the lock as an unlock of an unlocked mutex. Keeping one form also keeps `{}` ready under TSan with no `pthread_cond_clockwait`, which glibc 2.39 declares only under `_GNU_SOURCE`: a zero `pthread_cond_t` is on `CLOCK_REALTIME`. This is the coordinator's "if the kept branch can share more, spend less".
- **`{}` is a ready `pthread_mutex_t` in the TSan branch:** glibc's `PTHREAD_MUTEX_INITIALIZER` is all zeros (`__PTHREAD_MUTEX_INITIALIZER(PTHREAD_MUTEX_TIMED_NP)` in `bits/struct_mutex.h`, with `PTHREAD_MUTEX_TIMED_NP` 0), so the zero-value rule holds in both branches, and TSan creates its state for a mutex at its first lock.
- **`init` is `*self = (Mutex){};` and `*self = (Condition){};`** rather than relaxed `store`s: one line that holds in both branches, as `init` runs before any other thread sees the object.
- **The branches:** one `#if __has_feature(thread_sanitizer)` around `Mutex`'s field, one inside each of `destroy`, `lock`, `try_lock` and `unlock`, and one `#if !__has_feature(thread_sanitizer)` around `_lock_contended`, which reads `_state`. The doc comments stand outside the `#if`s, once. The TSan branch's bodies are the earlier pthreads ones. The constants and the two futex helpers compile in both builds.
- **Three tests are not in the TSan build.** `a_contended_lock_takes_the_mutex_after_the_unlock` (the plan's `a_blocked_lock_sleeps_until_the_unlock_wakes_it`, renamed, as reaching `CONTENDED` proves the slow path and the wake but not the sleep, and driving `LockedAdder` rather than a task of its own), `unlocking_an_unlocked_mutex_asserts` and `destroying_a_locked_mutex_asserts` read `_state` or the futex branch's asserts, so they stand under `#if !__has_feature(thread_sanitizer)` in the test file; in that build TSan itself reports an unlock of an unlocked mutex. `std-tsan debug` runs the other 17 of `thread_test`'s tests and skips none, which its check requires. Step 7's "every thread test run" holds for the tests that build is given.
- **Costs that name no internal declaration:** `gen_api.py` rejects a public doc comment that names `_lock_contended` or `_wait`, so `lock`'s, `wait`'s and `wait_for`'s `Cost:` say what those do instead of naming them.
- **A blank line before each `#endif` that follows a block,** as `tools/style_check.py` asks of a multi-line statement.
- **Checked by hand under TSan:** a planted race in `a_mutex_guards_a_shared_counter` (the add without the lock on even steps) fails with `WARNING: ThreadSanitizer: data race`, and a scratch program that locks two `{}` mutexes in both orders and unlocks one twice gets `lock-order-inversion (potential deadlock)` and `unlock of an unlocked mutex (or by a wrong thread)`.
- **Machine code** (`-O2 -DNDEBUG`, x86-64): the loop of lock, add and unlock is `xor`, `lock cmpxchg`, `jne`, `incq`, `xor`, `xchg`, `cmp $2`, `jne`; the calls of `std__thread__Mutex___lock_contended` and `std__thread___futex_wake` stand off its straight path.
- **The benchmark measured only the thread rows,** as the std-thread plan's run did: `run.py`'s flow for every flag set and variant, with `--filter thread_test::` added to its two `cove test` calls for the run and reverted after. The first run was disturbed by another agent's work and thrown away; the second ran on a quiet machine, with a sampler that saw no other build or test during it. Its `Mutex` rows are in `docs/performance/results.md`.
- **Parity:** one thread, every column of both tables, level with Rust and Zig (`Ratio` 0.977 to 1.03), and 1.17 to 1.31 times faster than glibc. Four threads: 2.55 to 2.82 times faster than Rust, 1.14 to 1.21 than glibc, and behind Zig at 0.911 to 0.954, beyond both spreads in the x86-64-v3 table. The search of step 8 found the cause in the benchmark, not the mutex: the machine code of `Locker::run` reloads `self.lock`, `self.count` and `self.steps` on every round (the atomic operations are compiler barriers), and `std_lock_4`'s frame puts `lock` at 0xc, `count` at 0x10 and `tasks` from 0x20, so the reloads hit the contended cache line; Zig's `addLocked` gets them as arguments, in registers. A paired scratch run of the same loop, with the three fields copied to locals first, took 9.92 to 10.74 ns against 11.01 to 11.79, Zig's level. This first measurement left the row in `docs/performance/limits.md` with that cause, as the plan keeps the benchmark unchanged; the next note supersedes it.
- **Audit round 1 fix: `Condition::destroy` waits for woken waiters, as glibc's does.** The plan's `destroy` asserted `_waiters == 0`, but a waiter that a signal or broadcast woke still subtracts itself from `_waiters` after its sleep, so a destroy right after a broadcast under the lock (which glibc allows: its `pthread_cond_destroy` waits for woken waiters to drop their references) aborted, and freeing or re-`init`ing the condition then let the late subtraction write to freed or zeroed memory. Invariant: the waiter's release `fetch_sub` of `_waiters` is its last access to the condition, and `destroy` returns only after an acquire load reads 0, so no access to the condition follows `destroy`. Readers of `_waiters`: `signal` and `broadcast` (relaxed, ordered by the mutex as before), `destroy` (acquire), and the tests. The assert in `destroy` goes, so a destroy while a thread sleeps with no signal for it waits forever, as glibc's does; the ssot records it. Pinned by `destroy_waits_for_a_woken_waiter_to_leave`, which failed in debug (the assert) and release (`_waiters` 1 after `destroy`) before the fix. The docs now say to call `destroy` before freeing or reusing a condition. `sched_yield` comes through `pthread.h`, which `std::thread::raw` passes on. Advisories folded with it, as they were stale text: the rationale's **Clocks** bullet and its earlier figures, `errno` which a sleeping `lock` or a wait may change, and the TSan branch's assert comments. After round 2, two more advisories of the same kind: the ssot's gap line says that a `destroy` with a thread asleep spins on `sched_yield`, and the guide asks for `destroy` before a condition goes out of scope too.
- **Final audit round fix: `_futex_wait` gives the caller's `errno` back.** The plan's body left the futex call's `ETIMEDOUT`, `EAGAIN` or `EINTR` in `errno`, where glibc's `pthread_mutex_lock` and `pthread_cond_timedwait` leave it alone, so a contended `lock` inside an error path (`strerror(errno)` under a log lock) printed the wrong cause; round 1 had only documented it. Invariant: `errno` on return from `_futex_wait` is `errno` on entry, as `io.cove`'s `write_out` does with `saved_errno`; its readers are the assert and the `ETIMEDOUT` test, both before the restore, and no caller of `_futex_wait` reads `errno`. The two doc sentences that said `errno` may change are gone. Pinned in `a_zero_value_mutex_and_condition_work_without_init`, which sets `errno = EBADF` before a `wait_for` and failed with 110 before the fix; `ROUNDS` became a one-line `static constexpr`, keeping the tests at 130 lines. This fix came after the third and last review round, so no reviewer has read it; the ssot's stale "every operation is relaxed" line was corrected with it.
- **The four-thread loops read their task once (coordinator's decision, 2026-12-23, for a fair measurement).** `Locker::run` and `c_locker_run` in `bench/compare/source/thread_test.cove` copy `lock`, `count` and `steps` into locals before their loops, as Rust's scoped closure and C++'s and Zig's threads receive them in memory of their own; Rust's, C++'s and Zig's loops were checked and already had that shape. The thread rows were measured twice more with `run.py` filtered as before. Another agent's builds overlapped both: for half a minute at the end of the first, and for about two minutes of the second. The first, the less disturbed, is in `docs/performance/results.md`. Four threads against Zig then gave `Ratio` 0.984, 0.947 and 1.04 (default) and 1.01, 1.01 and 0.916 (x86-64-v3, whose clang 22 column the overlap reached). The second gave 1.09, 1.04 and 0.988, and 0.992, 1.02 and 0.947. Every cell is within both spreads, so the `thread::Mutex` bullet left `docs/performance/limits.md`. One thread stays level with Rust and Zig (0.992 to 1.02), and std is 1.19 to 1.28 times faster than glibc in both rows and 2.2 to 3.1 times faster than Rust with four threads.
- **Questions decided as the plan recommends, pending the user's review:** `std::thread` is Linux only, with no pthreads fallback outside ThreadSanitizer; `init` and `destroy` stay.
