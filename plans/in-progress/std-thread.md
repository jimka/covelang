# std::thread — Implementation Plan

## Overview

A new tier 2 module, `std::thread` ([lib/std/thread.cove](lib/std/thread.cove), new), with threads, mutexes, condition variables and atomic operations with explicit memory orders. It is a facade in Cove over POSIX's `pthread.h` and C's `stdatomic.h`, the roadmap's row ([ROADMAP.md:110](ROADMAP.md#L110)). The raw C names of both headers are reachable through `std::thread::raw` ([lib/std/thread/raw.cove](lib/std/thread/raw.cove), new), a module that only imports and passes on the two headers, as `std::text::simdutf::raw` does for simdutf ([lib/std/text/simdutf/raw.cove](lib/std/text/simdutf/raw.cove)).

The API is a `Task` trait whose `run()` a new thread calls, `spawn` of a `T *` whose `T` implements `Task`, `Thread` with `join` and `detach`, `Mutex`, `Condition` with a timed `wait_for` on the monotonic clock, and eleven generic functions over the language's `atomic` types (`load` to `fence`) taking an `Order`. Failures carry the error number the C call returns, in `error::ERRNO`. The change also adds std's tests (`tests/std/source/thread_test.cove`), a ThreadSanitizer run of those tests in `make test` (`std-tsan debug`, [tests/run.sh](tests/run.sh)), three `bench/compare` works against C, C++, Rust and Zig, the guide page, a rationale page, the API reference, the ssot area, and the roadmap row's status. Nothing under `src/` changes.

**Budget: 200 lines of code** in `lib/std/thread.cove` and `lib/std/thread/raw.cove`, counted by the formula of `## Verification` (lines that are not blank and not only a comment, closing braces included); about 950 lines with doc comments and blank lines, since every declaration carries the sectioned doc comment of [docs/conventions.md:365](docs/conventions.md#L365). The estimate is about 180 lines: imports and exports 11, `Task` 3, `Thread` with `_error_from`, `_run_task`, `spawn`, `join` and `detach` 38, `Mutex` 27, `Condition` with `wait_for` 40, `Order` with its two helpers 16, the eleven atomic functions 40, `raw.cove` 4. Tests, `tests/run.sh` and the benchmark are outside the budget: about 340 lines of tests, about 25 lines of `tests/run.sh`, and about 350 lines of benchmark across five files.

## Decisions Made by the User

1. The roadmap row: threads, mutexes, condition variables and atomics, built in Cove as a facade.
2. The report's questions, answered with its recommendations (2026-12-23):
    - **pthreads, not `threads.h`.** `raw.cove` imports `pthread.h` beside `stdatomic.h`, each C call is a `pthread_` function, a failure is errno's `(Error){ result, error::ERRNO }` from the returned code, and `make test` gains a ThreadSanitizer copy of std's thread tests beside `std-ubsan`.
    - The raw C names stay in `std::thread::raw`, with no doc text per name.

---

## Architecture Decisions

### A facade over pthread.h and stdatomic.h, shaped as std::os

`std::thread` follows `std::os` ([lib/std/os.cove](lib/std/os.cove)), the closest sibling: a struct per kernel object with a private field (`Child` holds `_pid`, [os.cove:126](lib/std/os.cove#L126)), small methods that are their C call and a test of its result, values then an `Error`, and `export { Error };` ([os.cove:46](lib/std/os.cove#L46)). `std::os` also turns a POSIX call's returned error number into an `Error`: `spawn` returns `(Error){ failed, error::ERRNO }` ([os.cove:701](lib/std/os.cove#L701)). The C calls are `pthread.h`'s, as the user decided.[^pthreads]

### std::thread::raw passes on the two headers, with no doc text per name

`std::thread::raw` holds `import c` and `export c` lines for `pthread.h` and `stdatomic.h` and nothing else, as `std::text::simdutf::raw` does. `std::thread` imports it and calls the C names unqualified. Hover on a raw name shows the header's own comment.[^raw-placement]

### A typed spawn through a trait bound

`spawn<T: Task>(T *task)` starts a thread that calls `task.run()`. The function passed to `pthread_create` is `_run_task<T>`, a generic copy per task type, which converts the `void *` back to `T *`, calls `run()` and returns `nullptr`. The task's type picks the function, so nothing is allocated and no function is called through a pointer of another type.[^typed-spawn] `_run_task` and `_error_from` start with `_` and are not `static`, since the copies of `spawn` in other modules call them (spec 8.4; [docs/std/README.md:66](docs/std/README.md#L66), internal names).

A thread returns nothing: `Task::run()` is `void`, and a task leaves its results in its own fields, which the spawning thread reads after `join`.[^no-result]

### Setup can fail; a misuse is a debug assert

`Mutex::init`, `Condition::init` and `spawn` return an `Error`, since POSIX lets the library fail for want of memory or resources there. `lock`, `try_lock`, `unlock`, `destroy`, `Condition::wait`, `wait_for`, `signal`, `broadcast`, `join` and `detach` return no `Error`: on an initialized object they fail only when the caller breaks their contract, such as joining a thread twice. Each checks its C result with `assert` in debug builds, as Rust's standard library does over pthreads.[^asserts] The result variable is `[[maybe_unused]]` where the `assert` is its only reader, since `NDEBUG` removes the `assert`.

A `pthread_` function returns 0 or the error number, and leaves `errno` alone. `_error_from(int result)` turns that returned number into an `Error`:[^errno-codes]

| C result | `Error` |
| --- | --- |
| `0` | success, `{}` |
| `EAGAIN` (as from `pthread_create` at the thread limit) | `{ EAGAIN, ERRNO }` |
| `ENOMEM` | `{ ENOMEM, ERRNO }` |

The error is exact: the caller gets the cause the C library gave, and `error::message` prints `strerror`'s text for it.

### Mutexes and conditions are initialized in place

A `Mutex` or `Condition` is a struct holding the C object; `init()` initializes it where it lies and `destroy()` ends it. The zero value is not ready. Nothing returns one by value after its `init`, since POSIX leaves a copy of an initialized mutex undefined, and the doc comments tell the caller never to copy or move one.[^in-place]

### A timed wait on the monotonic clock, for conditions only

`Condition::init` sets the condition's clock to `CLOCK_MONOTONIC` with `pthread_condattr_setclock`, the clock of `std::time::Instant` ([lib/std/time.cove:64](lib/std/time.cove#L64)). `Condition::wait_for(Mutex *mutex, time::Duration timeout)` waits as `wait` does, but at most `timeout`: it returns true when woken before the timeout, by a signal or spuriously, and false once the timeout has passed. It reads `Instant::now()`, adds the timeout, and passes the sum to `pthread_cond_timedwait` as an absolute `struct timespec`. The sum is clamped, so no timeout makes an invalid deadline:[^timed-wait]

| `timeout` | Deadline passed to `pthread_cond_timedwait` | Result with no signal |
| --- | --- | --- |
| `-time::SECOND` or `0` | now | false at once |
| `20 * time::MILLISECOND` | now + 20 ms | false after at least 20 ms |
| `INT64_MAX` | `INT64_MAX` nanoseconds after the clock's start, about 292 years | waits for a signal |

A mutex has no timed lock.

### Atomics: generic functions over the language's atomic types

There is no `Atomic<T>` type. A program declares `atomic int n;` as today (spec 7.1), whose operators are sequentially consistent, and calls `thread::load(&n, thread::ACQUIRE)`, `thread::fetch_add(&n, 1, thread::RELAXED)` and the rest for another order. Each function is an `inline` generic over `atomic T *` that calls the `_explicit` function of `stdatomic.h`. This fulfils the user's decision of 2026-12-18 that explicit memory orders belong to std's atomics ([.agents/ssot/supported-c.md:26](.agents/ssot/supported-c.md#L26)).[^no-wrapper]

`fetch_add` is bounded by `ops::Add` and `fetch_sub` by `ops::Sub`, so a pointer or a struct argument is Cove's error at the call, naming the bound (checked while drafting). `fetch_and`, `fetch_or` and `fetch_xor` have no bound, since no trait covers exactly the integer types; a `float` or pointer argument there is the C compiler's error inside std's body, as for other generic copies that C rejects (a known gap, recorded in the ssot).

### One order, its applicable part per operation

The order is required: the operators of an `atomic` object are already the sequentially consistent spelling, and a function exists to name another order. Every operation takes all five orders. Each uses the part of the order that applies to it:

| `Order` | `load`, and `compare_exchange`'s failure | `store` | `exchange`, `fetch_*`, `compare_exchange`'s success, `fence` |
| --- | --- | --- | --- |
| `RELAXED` | relaxed | relaxed | relaxed |
| `ACQUIRE` | acquire | relaxed | acquire |
| `RELEASE` | relaxed | release | release |
| `ACQ_REL` | acquire | release | acquire and release |
| `SEQ_CST` | sequentially consistent | sequentially consistent | sequentially consistent |

`_acquire_part(order)` gives the second column and `_release_part(order)` the third. A call with a constant order folds them away once the copy is inlined, which `## Verification` checks in the machine code. A compare-exchange takes one order, as C++'s one-order `compare_exchange_strong` does, and derives its failure order by the same rule.[^order-parts]

### A ThreadSanitizer run of std's thread tests

`make test` gains a check, `std-tsan debug`, the fifth entry of `std_runs` ([tests/run.sh:1061](tests/run.sh#L1061)), shaped as `std-ubsan debug` ([plans/implemented/std-ubsan-tests.md](plans/implemented/std-ubsan-tests.md), [.agents/ssot/tests.md:43](.agents/ssot/tests.md#L43)). ThreadSanitizer (TSan) is clang's detector of data races: an instrumented program reports two threads touching one object without ordering, and exits with status 66 at the end, which fails the test.

- The copy's `cove.project` gets `[build]` `cflags` and `ldflags` of `-fsanitize=thread`, and the run passes `--filter thread_test::`, so only std's thread tests run.[^tsan-scope]
- Before the run, a probe builds and runs an empty program with `-fsanitize=thread`. A program that fails to run gives a `SKIP` line quoting TSan's first line, since TSan needs a memory layout that some kernels and containers refuse. A failure to build it is a `FAIL`, as the sanitizer runtime is required, as for `std-ubsan`.[^tsan-probe]
- `std/counts` leaves `std-tsan` out, since it runs a part of std's tests by design.
- `tests/run.sh` unsets `TSAN_OPTIONS`, as it unsets `UBSAN_OPTIONS`, so a developer's `exitcode=0` cannot make a race pass.

### Benchmarks of the mutex and the thread, not of the atomics

`bench/compare` gets three works, after `os_test.cove`'s shape ([bench/compare/source/os_test.cove](bench/compare/source/os_test.cove)): a lock and unlock in one thread, four threads sharing one lock, and a spawn and join. std's mutex and spawn are the same glibc calls as the C contender's, so the std–C rows measure the facade's own cost, which should be none. The atomic functions compile to the instruction each language's atomics compile to, so they get a machine-code check instead of a work.[^bench-scope]

---

## Public API

All in `std::thread` unless noted. Costs are what each doc comment's `Cost:` states, on glibc 2.39.

```cove
// lib/std/thread.cove
import std::error { Error };
import std::ops;
import std::time;               // Instant and Duration, for wait_for
import std::libc::assert;
import std::libc::errno;        // EBUSY and ETIMEDOUT
import std::libc::stdint;       // INT64_MAX
import std::libc::time as ctime;    // struct timespec and CLOCK_MONOTONIC; `as`, since std::time binds `time`
import std::thread::raw;        // pthread.h and stdatomic.h

export { Error };

trait Task {
    void run();
}

struct Thread {
    pthread_t _thread;    // the C thread; not a thread in the zero value
}

(Thread, Error) spawn<T: Task>(T *task);

impl Thread {
    inline void join() const;
    inline void detach() const;
}

struct Mutex {
    pthread_mutex_t _mutex;    // the C mutex; ready only after init()
}

impl Mutex {
    Error init();
    void destroy();
    inline void lock();
    inline bool try_lock();
    inline void unlock();
}

struct Condition {
    pthread_cond_t _cond;    // the C condition variable, on CLOCK_MONOTONIC; ready only after init()
}

impl Condition {
    Error init();
    void destroy();
    inline void wait(Mutex *mutex);
    bool wait_for(Mutex *mutex, time::Duration timeout);
    inline void signal();
    inline void broadcast();
}

enum Order {
    RELAXED = memory_order_relaxed,
    ACQUIRE = memory_order_acquire,
    RELEASE = memory_order_release,
    ACQ_REL = memory_order_acq_rel,
    SEQ_CST = memory_order_seq_cst,
}

inline T load<T>(const atomic T *object, Order order);
inline void store<T>(atomic T *object, T value, Order order);
inline T exchange<T>(atomic T *object, T value, Order order);
inline (T, bool) compare_exchange<T>(atomic T *object, T expected, T desired, Order order);
inline (T, bool) compare_exchange_weak<T>(atomic T *object, T expected, T desired, Order order);
inline T fetch_add<T: ops::Add>(atomic T *object, T operand, Order order);
inline T fetch_sub<T: ops::Sub>(atomic T *object, T operand, Order order);
inline T fetch_and<T>(atomic T *object, T operand, Order order);
inline T fetch_or<T>(atomic T *object, T operand, Order order);
inline T fetch_xor<T>(atomic T *object, T operand, Order order);
inline void fence(Order order);

// internal: called by the copies of the generic and inline functions in other modules
Error _error_from(int result);
void *_run_task<T: Task>(void *task);
inline Order _acquire_part(Order order);
inline Order _release_part(Order order);
```

```cove
// lib/std/thread/raw.cove
import c "pthread.h";
import c "stdatomic.h";

export c "pthread.h";
export c "stdatomic.h";
```

| Declaration | What it does | Cost (each doc comment's `Cost:`) |
| --- | --- | --- |
| `Task::run` | the thread's work; the impl writes it | the impl's |
| `spawn` | starts a thread running `task.run()`; `task` must stay valid until the thread ends | `pthread_create`: a `clone3` system call, and an `mmap` of the default 8 MiB stack unless glibc's cache of freed stacks holds one; the C library and the kernel decide |
| `Thread::join` | waits for the thread to end; once per thread | `pthread_join`: a futex wait until the thread ends, none when it has ended |
| `Thread::detach` | lets the thread end on its own; then never join it | `pthread_detach`: a few stores, no system call |
| `Mutex::init` | makes the mutex ready, unlocked | `pthread_mutex_init` with default attributes: a few stores, no system call |
| `Mutex::destroy` | ends the mutex, which must be unlocked | `pthread_mutex_destroy`: a few instructions |
| `Mutex::lock` | waits for and takes the lock | `pthread_mutex_lock`, a call into the C library: one atomic compare-and-swap when the lock is free; a futex system call while another thread holds it |
| `Mutex::try_lock` | takes the lock if free; true when taken | `pthread_mutex_trylock`: one atomic compare-and-swap |
| `Mutex::unlock` | releases the lock, held by this thread | `pthread_mutex_unlock`: one atomic exchange; a futex wake when a thread waits |
| `Condition::init` | makes the condition ready, on the monotonic clock | `pthread_condattr_init`, `pthread_condattr_setclock`, `pthread_cond_init` and `pthread_condattr_destroy`: a few stores each, no system call |
| `Condition::destroy` | ends the condition, which no thread waits on | `pthread_cond_destroy`: a few instructions |
| `Condition::wait` | releases `mutex`, waits for a signal, takes `mutex` again; may wake without a signal | `pthread_cond_wait`: a futex wait, with the unlock and lock of `mutex` |
| `Condition::wait_for` | as `wait`, for at most `timeout`; false when it passed | `Instant::now`, a `clock_gettime` usually answered in user space, then `pthread_cond_timedwait`: as `wait`, the futex wait ending at the deadline |
| `Condition::signal` / `broadcast` | wakes one / every waiting thread | an atomic operation; a futex wake system call when a thread waits |
| `load` … `fence` | the `_explicit` operation with the applicable part of `order` | what the C compiler emits for the operation and order: for a lock-free type, one instruction or a short loop of them on x86-64 and AArch64; a type that is not lock-free calls libatomic, which Cove does not link |

---

## Internal Structure

`_run_task` and `spawn`; the start is `pthread_create`'s, so the C library's thread start synchronizes the task's earlier writes with `run()`:

```cove
void *_run_task<T: Task>(void *task) {
    T *typed = task;

    typed.run();

    return nullptr;    // the thread's result, which join does not read
}

(Thread, Error) spawn<T: Task>(T *task) {
    Thread thread = {};
    Error e = _error_from(pthread_create(&thread._thread, nullptr, _run_task<T>, task));

    if (e.failed()) {
        return (Thread){}, e;
    }

    return thread, e;
}

Error _error_from(int result) {
    return result != 0 ? (Error){ result, error::ERRNO } : (Error){};
}
```

A method whose C call fails only on misuse, here `lock` (the others follow it):

```cove
inline void lock() {
    [[maybe_unused]] int result = pthread_mutex_lock(&self._mutex);

    assert(result == 0);    // fails only for a mutex that init did not make ready; debug builds only
}
```

`try_lock` asserts `result == 0 || result == EBUSY` and returns `result == 0`.

`Condition::init` and `wait_for`:

```cove
Error init() {
    pthread_condattr_t attr = {};
    int result = pthread_condattr_init(&attr);

    result = result != 0 ? result : pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    result = result != 0 ? result : pthread_cond_init(&self._cond, &attr);
    (void)pthread_condattr_destroy(&attr);    // cannot fail on an initialized attribute object

    return _error_from(result);
}

bool wait_for(Mutex *mutex, time::Duration timeout) {
    int64_t now = time::Instant::now()._ns;
    int64_t deadline = timeout <= 0 ? now : timeout > INT64_MAX - now ? INT64_MAX : now + timeout;
    struct timespec at = { deadline / time::SECOND, deadline % time::SECOND };
    int result = pthread_cond_timedwait(&self._cond, &mutex._mutex, &at);

    assert(result == 0 || result == ETIMEDOUT);    // anything else is a misuse; debug builds only

    return result == 0;
}
```

The order parts and two of the atomic functions:

```cove
inline Order _acquire_part(Order order) {
    return order == RELEASE ? RELAXED : order == ACQ_REL ? ACQUIRE : order;
}

inline Order _release_part(Order order) {
    return order == ACQUIRE ? RELAXED : order == ACQ_REL ? RELEASE : order;
}

inline T load<T>(const atomic T *object, Order order) {
    return atomic_load_explicit(object, _acquire_part(order));
}

inline (T, bool) compare_exchange<T>(atomic T *object, T expected, T desired, Order order) {
    bool swapped = atomic_compare_exchange_strong_explicit(object, &expected, desired, order, _acquire_part(order));

    return expected, swapped;    // the value found: `expected` itself when it swapped
}
```

`store` passes `_release_part(order)`; `exchange`, `fetch_*`, `compare_exchange_weak`'s success and `fence` pass `order` unchanged. An `Order` passes to the `memory_order` parameter with no cast; the strict flags of std's test runs accept it (checked while drafting).

---

## Ordered Implementation Steps

1. **Create `lib/std/thread/raw.cove`.** The license header, then a module doc comment shaped as `simdutf::raw`'s: one sentence ("`pthread.h`'s and `stdatomic.h`'s C names, for code that needs more than `std::thread` offers, such as `pthread_attr_setstacksize`, `pthread_once`, `pthread_key_create`, read-write locks or `atomic_flag`"), an `Example:` of at most 12 lines (such as a function returning `raw::pthread_equal(raw::pthread_self(), other)`), and `See:` links to `https://covelang.org/std/thread/` and `https://covelang.org/api/std/thread/raw/`. Then the four lines of `## Public API`. Check: `build/release/cove check` of a scratch file importing it and calling `(void)raw::pthread_self();` prints nothing.

2. **Create `lib/std/thread.cove`: header, module doc comment, imports, `Task`, `Thread`.** The module doc comment (at most 60 words, then `Example:`, then `See:` to the guide and `https://covelang.org/api/std/thread/`) names `Task`, `spawn`, `Thread`, `Mutex`, `Condition`, `Order` and the atomic functions. A suggested example of 10 lines: a `static long total;` and `static thread::Mutex total_lock;` with a function `add(long n)` that locks, `defer`s the unlock and adds. Then the imports and export of `## Public API`; `Task` with a trait doc comment and an `Example:` impl for a small struct; `Thread`; `_error_from` (as in `## Internal Structure`); `_run_task`; `spawn`; `Thread::join` and `Thread::detach`, each `inline`, `const`, an assert-checked call of `pthread_join(self._thread, nullptr)` or `pthread_detach(self._thread)`. Every declaration gets its doc comment by [docs/conventions.md:365](docs/conventions.md#L365): `spawn`'s `task` item says it must stay valid, and unwritten by other threads, until `join` returns, or for a detached thread until the thread ends; its `Returns:` items say `{}` on success, else errno's `Error` that `pthread_create` returns, `EAGAIN` when the system lacks the resources for another thread or a limit on threads is reached. `Thread`'s doc comment says the zero value is no thread and that a join or detach of it, or a second one of a thread, is undefined, as in C, and asserted in debug builds where the C library reports it. Check: `python3 tools/docs/gen_api.py --doc-format build/release/cove std::thread` prints no fault.

3. **Add `Mutex` to `lib/std/thread.cove`.** The struct, then `init` (`return _error_from(pthread_mutex_init(&self._mutex, nullptr));`), `destroy` (an assert-checked `pthread_mutex_destroy(&self._mutex)`), and the inline `lock`, `try_lock` and `unlock` of `## Internal Structure`. The struct's doc comment: the zero value is not ready, `init` once before any thread uses it, never copy or move it after `init`, `destroy` once no thread uses it; a lock taken by this thread again deadlocks; `unlock` only by the thread that locked. `init`'s `Returns:` item: success on glibc always; errno's `Error`, such as `EAGAIN` or `ENOMEM`, if another C library fails. Check: step 2's `gen_api.py` command.

4. **Add `Condition` to `lib/std/thread.cove`.** The struct; `init` and `wait_for` as in `## Internal Structure`; `destroy` (an assert-checked `pthread_cond_destroy`); inline `wait(Mutex *mutex)` (`pthread_cond_wait(&self._cond, &mutex._mutex)`, asserted), `signal` (`pthread_cond_signal`) and `broadcast` (`pthread_cond_broadcast`), both asserted. `wait`'s and `wait_for`'s `mutex` item: locked by this thread; the call returns with it locked again. Their description: it may return without a signal, so the caller waits in a loop on its own condition, as the guide shows. `wait_for`'s `timeout` item: at most this long, on the monotonic clock; 0 or less returns false at once, and a timeout beyond `INT64_MAX` nanoseconds from the clock's start waits until a signal. Its `Returns:` item: true when woken before the timeout, by a signal or spuriously; false once the timeout has passed. `init`'s `Returns:` item as `Mutex::init`'s. Check: step 2's command.

5. **Add `Order`, the two helpers and the eleven atomic functions.** `Order` with an enumerator comment each (what it orders, one line). `_acquire_part` and `_release_part` as in `## Internal Structure`, each with the function layout and the table's column in prose. The eleven functions in the order of `## Public API`, each `inline`, one call of `atomic_<name>_explicit` (`atomic_thread_fence` for `fence`), with `order` or its part as the decision table gives. Each `order` item states which part it uses ("its acquire part: `RELEASE` reads as `RELAXED`, `ACQ_REL` as `ACQUIRE`"). `compare_exchange`'s `Returns:` items: `T`, the value found, which is `expected` when it swapped, and `bool`, whether it swapped; `compare_exchange_weak` adds that it may fail while the value equals `expected`, so it belongs in a loop. The description of each says `object` points to an `atomic` object, and that a type that is not lock-free needs libatomic, which Cove does not link. Check: `grep -cvE '^\s*(//.*|/\*\*.*|\*.*|\*/)?$' lib/std/thread.cove lib/std/thread/raw.cove` sums to at most 200; step 2's command.

6. **Format and look at the machine code.** Run `build/release/cove fmt` on the two new files. Then a scratch project with `void put(atomic int *p, int v) { thread::store(p, v, thread::RELEASE); }` and `int get(const atomic int *p) { return thread::load(p, thread::ACQUIRE); }`, built with `--release`; `objdump -d` of its executable shows each function as one `mov` and a `ret` on x86-64, with no branch on the order. Check: as stated.

7. **Create `tests/std/source/thread_test.cove`** with one `[[test]]` per row of `## Expected Behaviour` marked unit-testable. A test file has no license header. Each task is a small struct with `impl thread::Task for …`. Every check runs on the main thread after `join`, so a failure prints at the test's own line. Keep each test short: four threads of 10,000 steps at most, so it ends in well under a second under QEMU. The table-driven tests loop over `Order orders[] = { thread::RELAXED, thread::ACQUIRE, thread::RELEASE, thread::ACQ_REL, thread::SEQ_CST };`. Every test must be free of data races, as `std-tsan` runs them all: shared plain values are touched only under the `Mutex` or after `join`, or ordered by a release store and an acquire load. Check: in `tests/std`, `build/release/cove test --filter thread -Werror` passes, then `--release` too; then `build/release/cove fmt` on the file.

8. **Add `std-tsan debug` to `tests/run.sh`.**
    - Line 83: `unset … UBSAN_OPTIONS …` gains `TSAN_OPTIONS`.
    - Before `check_std_run` (line 410), a function `probe_tsan`, shaped as `probe_cross_target` (line 386): write the same empty `empty.cove`; `"$COVE" build --cflag -fsanitize=thread "$work/empty.cove" -d "$work/empty-c" -o "$work/empty"`, whose failure is `report_failure "$check"` and `return 1`; then run `"$work/empty"`, whose failure is `report_skip "$check" "this machine cannot run ThreadSanitizer's programs (exit status ${PIPESTATUS[0]}): $(head -n 1 "$work/stderr")"` and `return 1`. Its comment says why: TSan needs a memory layout that some kernels and containers refuse, which is the machine's, not std's; the runtime itself is required, as for `std-ubsan`. A single file's `--cflag` reaches the link ([docs/build/compiling.md:132](docs/build/compiling.md#L132)).
    - `check_std_run`: its comment (line 410) names `std-tsan` beside `std-ubsan`; `local` gains `filter=()`; the `case $copy` gains, after `std-ubsan)`, a `std-tsan)` branch: `probe_tsan || return`, then the `printf` of `std-ubsan`'s branch with `-fsanitize=thread`, then `filter=(--filter thread_test::)`, with a comment: only std's thread tests run, as only they start threads; a race's report makes TSan's exit status 66 at the test's end, which fails it. The `"$COVE" test` command line gains `"${filter[@]}"` after `"${limit[@]}"`.
    - `check_std_counts` (line 467): the `sed` gains `/^ok   std-tsan /d;` before its `s` command, and the function's comment says `std-tsan` is left out, as it runs only `thread_test`'s tests.
    - `std_runs` (line 1061) gains `"std-tsan||"` last.
    - The header comment's `tests/std/` entry (line 18) adds, after the `std-ubsan` clause: "and std's thread tests once more in debug in a copy built with ThreadSanitizer (std-tsan), a SKIP line instead where this machine cannot run its programs".
    Check: `make PROFILE=release`, then `make test ONLY='std-tsan*'` prints `ok   std-tsan debug` with `ran <n> tests`, `<n>` the count of `thread_test`'s tests. Then in a scratch copy of `tests/std` with `-fsanitize=thread` in `cove.project`, add a test whose task and main thread both write one plain `static int` without the lock; `build/release/cove test --filter thread_test:: -Werror` fails that test with `WARNING: ThreadSanitizer: data race` at its `.cove` lines. Delete the scratch copy.

9. **Describe the new check.**
    - [tests/CLAUDE.md](tests/CLAUDE.md) line 7: after "…and runs with the developer's `UBSAN_OPTIONS` unset;" add "and once more in debug, in a copy whose `cove.project` adds `-fsanitize=thread` to `[build]`'s `cflags` and `ldflags`, running only `thread_test`'s tests (`--filter thread_test::`) and skipping none, so that a data race ThreadSanitizer finds in `lib/std/thread.cove` or its tests fails it as `FAIL std-tsan debug`, with the developer's `TSAN_OPTIONS` unset, after a probe whose empty program built with `-fsanitize=thread` must build, or the check fails, and run, or a `SKIP std-tsan debug` line quotes its first line;". In the same line, `std/counts`'s sentence "compares the count of tests each run that passed ran" becomes "compares the count of tests each run that passed ran, `std-tsan`'s apart,".
    - [CLAUDE.md:17](CLAUDE.md#L17): "and std's tests in debug, `--release`, `--release --cflag -UNDEBUG` and under UBSan." becomes "and std's tests in debug, `--release`, `--release --cflag -UNDEBUG` and under UBSan, and its thread tests under ThreadSanitizer."
    - [.agents/ssot/tests.md](.agents/ssot/tests.md): after the `std-ubsan-tests` paragraph (line 43), a paragraph "From plan `std-thread` (2026-12-23; the run itself is the user's decision): …" stating the run as step 8 builds it: the fifth entry of the std loop, `std-tsan debug`, `-fsanitize=thread` in `[build]`, only `--filter thread_test::`, TSan's exit status 66 as the failure, `TSAN_OPTIONS` unset, the probe's `FAIL` for a build failure and `SKIP` for a run failure, left out of `std/counts`; debug only; no such run of the rest of std, of `tests/simdutf` or of the target runs.
    - [docs/build/testing.md:83](docs/build/testing.md#L83), the sanitizer bullet: append "ThreadSanitizer reads no such option from `cove test`: a race's report lets the test go on, and its exit status 66 at the end fails the test."
    Check: `grep -n "std-tsan" tests/CLAUDE.md .agents/ssot/tests.md tests/run.sh` shows each.

10. **Thread facts in `std::mem`'s doc comments.** In [lib/std/mem.cove:237](lib/std/mem.cove#L237), `heap`'s doc comment gains: "Any thread may call it at any time, as it may call `malloc`." In [lib/std/mem/arena.cove:67](lib/std/mem/arena.cove#L67), `Arena`'s gains: "One thread at a time uses an `Arena`; it takes no lock." Check: `grep -n "Any thread may call it" lib/std/mem.cove` gives one line.

11. **Write the API reference.** `make PROFILE=release api-docs`. Check: `docs/api/std/thread.md` and `docs/api/std/thread/raw.md` exist, and `git status docs/api` lists them with the changed `mem` pages.

12. **Benchmark: `bench/compare/source/thread_test.cove`** (new, license header, shaped as `os_test.cove`), with `import std::thread;` and `import c "pthread.h";`. Three works, each a std loop and a C loop in this file, and a `[[bench]]` that measures std against each contender, plus a `[[test]]` that runs every loop at n 1 and 3 and checks `harness::inputs.result == n`:
    - `"Mutex lock and unlock"`: n times lock, add 1 to a counter, unlock, in one thread; result: the counter. Contenders: `pthread_mutex_lock` (C), `std::mutex` (C++), `std::sync::Mutex<u64>` (Rust), `std.Io.Mutex` (Zig).
    - `"Mutex, 4 threads"`: four threads share n steps (n / 4 each, the first n % 4 one more), each step the lock, add and unlock of one counter; result: the counter. Contenders: the same mutexes with `pthread_create` (C), `std::thread` (C++), `std::thread::scope` (Rust), `std.Thread.spawn` (Zig).
    - `"spawn and join"`: n times spawn a thread whose work adds 1 to a counter, then join it; result: the counter. Contenders: `pthread_create` and `pthread_join` (C), `std::thread` and `join` (C++), `std::thread::spawn` and `join` (Rust), `std.Thread.spawn` and `join` (Zig).
    Declare the C++, Rust and Zig loops in [bench/compare/source/foreign.h](bench/compare/source/foreign.h) beside `cxx_fork_execv` (line 181), `rust_command_status` (244) and `zig_spawn_wait` (296); write them in [bench/compare/cxx/compare.cpp](bench/compare/cxx/compare.cpp) (after `cxx_fork_execv`, line 1214), [bench/compare/rust/src/lib.rs](bench/compare/rust/src/lib.rs) (after `rust_command_status`, line 1541) and [bench/compare/zig/compare.zig](bench/compare/zig/compare.zig) (after `zig_spawn_wait`, line 1353). Zig 0.17.1's mutex is `std.Io.Mutex` (`lib/std/Io.zig`, `pub const Mutex`), locked by `lockUncancelable(io)` and released by `unlock(io)`, with the `io` of a `std.Io.Threaded` that the loop makes by `std.Io.Threaded.init(std.heap.c_allocator, .{})` and ends with `deinit()`. Check: in `bench/compare`, `cove test --filter thread` passes (the same-answer test).

13. **Run the comparison and record it.** Run `make PROFILE=release bench-compare` alone on the machine, as [docs/performance.md:28](docs/performance.md#L28) shows. Copy the twelve thread rows of each table into [docs/performance/results.md](docs/performance/results.md), and add a header line beside the `os::run` one (line 4): "The `Mutex` and `spawn and join` rows come from a later run of their own, on <date>, with the same machine and tools." Add the contenders to the libstdc++, Rust std and Zig std rows of [docs/performance/contenders.md](docs/performance/contenders.md) and a row for glibc's `pthread_mutex_lock` and `pthread_create`. Where std is slower than a contender beyond both spreads, such as against a futex mutex of Rust's or Zig's, add a line to [docs/performance/limits.md](docs/performance/limits.md) naming the cause: glibc's mutex is a call into the C library, and a futex mutex of std's own is Linux-only, later work. Where std is slower than C beyond both spreads, the facade costs something it should not: find the cause in the machine code before recording the row. Check: `grep -c "Mutex lock and unlock" docs/performance/results.md` is at least 8.

14. **Guide page `docs/std/thread.md`** (new), shaped as [docs/std/time.md](docs/std/time.md): `# std::thread`, the back link, a paragraph naming what the module is and that it calls `pthread.h` and `stdatomic.h` and passes on none of their names, a link to the reference, and a whole-file example `// counter.cove` (four tasks adding to one `long` under a `Mutex` and to an `atomic long` with `fetch_add` at `RELAXED`, then printing both). Sections: `## Threads` (`Task`, `spawn`, the task's lifetime, what `join` makes visible, `detach`, results in the task's fields, `thread_local` for per-thread data, a failed spawn's `Error`, `EAGAIN` at the thread limit); `## Mutexes` (`init` in place, `lock` with `defer unlock`, `try_lock`, no copies, `destroy`); `## Condition variables` (the wait loop as a code fragment, `signal`, `broadcast`, and `wait_for` with a second fragment that waits up to a total time by passing the time left, `budget - start.elapsed()`, on each round); `## Atomics` (the `atomic` keyword's sequentially consistent operators, the functions for other orders, the order table of Architecture Decisions, `compare_exchange`'s two results, the address of an `atomic` object only, lock-free types only); `## Finding data races` (a `toml` fragment with `-fsanitize=thread` in `[build]`'s `cflags` and `ldflags`, and that TSan follows `std::thread`'s threads, locks and atomics, with a link to [Testing](../build/testing.md)); `## Threads and the rest of std` (a link to the new rule of step 15); `## Raw C names` (`std::thread::raw`); `## Limits` (no timed mutex lock, thread names, stack sizes, read-write locks, `pthread_once` or thread-specific storage: `std::thread::raw` has the C names; every `cove` block other than `counter.cove` is a fragment). Check: `make test ONLY='docs/std/thread.md'` passes.

15. **`docs/std/README.md`.** After the `std::time` line ([docs/std/README.md:24](docs/std/README.md#L24)) add: "- [`std::thread`](thread.md), threads, mutexes, condition variables and atomic operations with explicit memory orders, over POSIX's `pthread.h` and C's `stdatomic.h`." After the Allocators rule (line 88 to 91) add a rule: "- Threads: std's types lock nothing. A value that one thread changes while another reads or changes it needs a [`thread::Mutex`](thread.md) or atomic operations; a value only read may be shared. `mem::heap` may be called from any thread, as `malloc` may; an `Arena`, a container, a `String` and a `Builder` belong to one thread at a time. `error::message`'s text is per thread, and `std::io`'s streams lock as C's do." Check: `grep -n "std's types lock nothing" docs/std/README.md`.

16. **`mkdocs.yml`.** Add `- std/thread.md` after `- std/time.md` (line 176) and `- rationale/threads.md` after `- rationale/processes.md` (line 137). Check: `make docs` passes with `--strict`.

17. **Rationale page `docs/rationale/threads.md`** (new), shaped as [docs/rationale/processes.md](docs/rationale/processes.md): `**Why.**` (a facade over `pthread.h`, the typed spawn by a trait, initialization in place, errno's codes for setup failures, debug asserts for misuse, the timed wait on the monotonic clock, atomics as functions on the language's types with the order parts, the ThreadSanitizer run), `**Cost.**` (the table of `## Public API` in prose, and the benchmark's results with a link to [Results](../performance/results.md)), `**Not chosen.**` (the alternatives in this plan's footnotes: C11's `threads.h`, a spawn by function pointer, an `Atomic<T>` type, a mutex that guards data, an `Error` from `lock`, a required failure order, a futex mutex of std's own, timed waits on the wall clock, a deadline form of `wait_for`, a timed mutex lock). Add `    - [Threads](rationale/threads.md)` after [docs/rationale.md:73](docs/rationale.md#L73), and `- \`std::thread\`: threads, mutexes, condition variables and atomics.` after [docs/rationale/the-standard-library.md:13](docs/rationale/the-standard-library.md#L13). Check: `make test ONLY='docs/rationale/threads.md'`.

18. **Other documents that name the module or the atomics.**
    - [README.md:101](README.md#L101): add `` `std::thread` `` after `` `std::time` ``.
    - [docs/from-c.md](docs/from-c.md), the table of `## C patterns and their Cove form`, after the `nanosleep` row (line 213): `| \`pthread_create\` or \`thrd_create\` with a \`void *\` argument | \`thread::Thread t, thread::Error e = thread::spawn(&task);\` with \`impl thread::Task for Job\`, then \`t.join()\`, with \`import std::thread;\` | [Threads](rationale/threads.md) |` and `| \`atomic_load_explicit(&n, memory_order_acquire)\` | \`thread::load(&n, thread::ACQUIRE)\`, with \`import std::thread;\` | [Threads](rationale/threads.md) |`.
    - [docs/spec/7-1-supported-c.md:117](docs/spec/7-1-supported-c.md#L117): "another memory order is a call of the `_explicit` functions of `stdatomic.h`" becomes "another memory order is a call of `std::thread`'s functions, such as `thread::load(&n, thread::ACQUIRE)` ([std::thread](../std/thread.md)), or of the `_explicit` functions of `stdatomic.h`".
    - [docs/rationale/supported-c.md:60](docs/rationale/supported-c.md#L60): "explicit orders belong to std's planned atomics over `stdatomic.h`" becomes "explicit orders are `std::thread`'s functions, such as `thread::load(&n, thread::ACQUIRE)`".
    Check: `grep -rn "planned atomics" docs/` prints nothing.

19. **The ssot.** Create `.agents/ssot/std-thread.md` ("# Threads"), shaped as [.agents/ssot/std-os.md](.agents/ssot/std-os.md): a summary line; `## Decisions` (the roadmap row and its build-or-bind, the principles the brief lists, the 2026-12-18 decision on explicit orders, and the 2026-12-23 decisions of pthreads over `threads.h`, with errno's codes and the ThreadSanitizer run, and of the raw names in `std::thread::raw` without doc text, each with its date); `## Plan choices` (from plan `std-thread`, not the user's: every decision of this plan's Architecture Decisions in one sentence each, `wait_for` with its clamp and no timed mutex lock among them, and the benchmark's works); `## Known gaps` (`fetch_and`, `fetch_or` and `fetch_xor` of a type C rejects are the C compiler's error inside std's body). Add an index line after `Time` ([.agents/ssot/README.md:42](.agents/ssot/README.md#L42)): "- [Threads](std-thread.md): `std::thread`, a facade over `pthread.h`; `spawn` of a `T: Task`; `Mutex` and `Condition` initialized in place; setup failures errno's codes; misuse asserted in debug builds; `Condition::wait_for` on `CLOCK_MONOTONIC`, no timed lock; atomics as `load` to `fence` over the `atomic` types with an `Order`, each operation using its part of the order; raw names in `std::thread::raw`; thread tests under ThreadSanitizer (`std-tsan`)." In [.agents/ssot/supported-c.md:47](.agents/ssot/supported-c.md#L47), append: "Plan `std-thread` gave them functions instead, `thread::load` to `thread::fence` ([std-thread.md](std-thread.md))." Check: `grep -n "std-thread.md" .agents/ssot/README.md`.

20. **ROADMAP.md.** In the opening paragraph's list ([ROADMAP.md:5](ROADMAP.md#L5)) add "`std::thread` (threads, mutexes, condition variables and atomics)" after `std::time`'s entry. In the Status table's tier 2 row (line 22) drop `` `std::thread` `` from "What is left". The tier 2 row (line 110) becomes `| \`std::thread\` | Done | Threads, mutexes, condition variables, atomics over \`pthread.h\` and \`stdatomic.h\`. In place (\`plans/implemented/std-thread.md\`): \`spawn\` of a \`Task\`, \`Thread\`, \`Mutex\`, \`Condition\` with \`wait_for\` on the monotonic clock, and \`load\` to \`fence\` over the \`atomic\` types with an \`Order\`; the raw names in \`std::thread::raw\`; std's thread tests also run under ThreadSanitizer. | Build |`. Check: `grep -n "std::thread" ROADMAP.md`.

21. **Targeted checks, then one full run.** `make PROFILE=release`, then `make test ONLY='std* fmt/std api-docs api/examples project/test_vscode docs/std/thread.md docs/std/README.md docs/rationale/threads.md docs/from-c.md docs/build/testing.md site tools'`, which includes `std-tsan debug`, `std/counts` and std's target runs under QEMU. Then one `make test`. Nothing under `src/` changes, so no `make test-checked`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/thread.cove` |
| Create | `lib/std/thread/raw.cove` |
| Create | `tests/std/source/thread_test.cove` |
| Modify | `tests/run.sh` |
| Modify | `tests/CLAUDE.md` |
| Modify | `CLAUDE.md` |
| Modify | `docs/build/testing.md` |
| Modify | `.agents/ssot/tests.md` |
| Modify | `lib/std/mem.cove` |
| Modify | `lib/std/mem/arena.cove` |
| Create | `docs/api/std/thread.md`, `docs/api/std/thread/raw.md` (written by `make api-docs`) |
| Modify | `docs/api/std/mem.md`, `docs/api/std/mem/arena.md` (written by `make api-docs`) |
| Create | `bench/compare/source/thread_test.cove` |
| Modify | `bench/compare/source/foreign.h` |
| Modify | `bench/compare/cxx/compare.cpp` |
| Modify | `bench/compare/rust/src/lib.rs` |
| Modify | `bench/compare/zig/compare.zig` |
| Modify | `docs/performance/results.md` |
| Modify | `docs/performance/contenders.md` |
| Modify | `docs/performance/limits.md` (only where std is slower beyond the spreads) |
| Create | `docs/std/thread.md` |
| Modify | `docs/std/README.md` |
| Create | `docs/rationale/threads.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/rationale/the-standard-library.md` |
| Modify | `docs/rationale/supported-c.md` |
| Modify | `docs/spec/7-1-supported-c.md` |
| Modify | `docs/from-c.md` |
| Modify | `README.md` |
| Modify | `mkdocs.yml` |
| Create | `.agents/ssot/std-thread.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/supported-c.md` |
| Modify | `ROADMAP.md` |

---

## Expected Behaviour

All unit-testable in `tests/std/source/thread_test.cove` unless marked manual. `std-tsan debug` runs every unit-testable row under ThreadSanitizer too, so each must pass there without a race report.

1. **Spawn and join.** A task whose `run()` sets its field `answer` to 42: after `spawn` succeeds and `join` returns, `answer` is 42.
2. **Shared counter under a mutex.** Four tasks share one `long` and one initialized `Mutex`; each adds 1 ten thousand times, locking and unlocking around each add: after the four joins the counter is 40,000.
3. **Atomic counter.** Four tasks each call `thread::fetch_add(&n, 1, thread::RELAXED)` on one `atomic int` ten thousand times: 40,000 after the joins.
4. **`try_lock`.** With the main thread holding the lock, a task's `try_lock()` returns false; after the main thread unlocks, a second task's returns true (and it unlocks).
5. **Condition handoff.** A task locks, waits on the `Condition` in a loop until a shared `ready` is true, notes `woke = true` and unlocks. The main thread sets `ready` under the lock and calls `signal()`. After `join`, `woke` is true.
6. **Broadcast.** Three tasks wait as in 5 for `go`; the main thread sets `go` under the lock and calls `broadcast()`; all three joins return and all three note `woke`.
7. **`wait_for` times out.** On an initialized `Condition` and a `Mutex` the main thread holds, with no other thread: `wait_for(&m, 0)` and `wait_for(&m, -time::SECOND)` return false; `wait_for(&m, 20 * time::MILLISECOND)` returns false, and `start.elapsed()` of an `Instant` read before the call is at least `20 * time::MILLISECOND`. Assert no upper bound: a loaded machine or QEMU may wake it late.
8. **`wait_for` wakes on a signal.** A task sets a shared `ready` under the lock and calls `signal()`. The main thread, holding the lock, loops `while (!ready && woken) { woken = c.wait_for(&m, INT64_MAX); }` with `bool woken = true;` before it: after `join`, `ready` and `woken` are both true (the clamp makes `INT64_MAX` a valid deadline).
9. **Detach.** A task in static storage sets an `atomic int` flag with `thread::store(&flag, 1, thread::RELEASE)`; the main thread detaches it and polls `thread::load(&flag, thread::ACQUIRE)` with `time::sleep(time::MILLISECOND)` for up to 5 seconds: the flag becomes 1.
10. **Message passing.** A task writes 99 to a plain `int` and then stores 1 to an `atomic int` at `RELEASE`; the main thread loads the flag at `ACQUIRE` until 1, then reads 99. (This checks the values; under `std-tsan` it also checks the ordering, as TSan would report the plain `int` if the release and acquire did not order it.)
11. **Values under every order** (table-driven over the five orders, on an `atomic int` set to 5 before each):

    | Call | Result | Object after |
    | --- | --- | --- |
    | `load(&n, order)` | 5 | 5 |
    | `store(&n, 7, order)` | — | 7 |
    | `exchange(&n, 7, order)` | 5 | 7 |
    | `compare_exchange(&n, 5, 9, order)` | 5, true | 9 |
    | `compare_exchange(&n, 4, 9, order)` | 5, false | 5 |
    | `compare_exchange_weak(&n, 5, 9, order)` in a loop until true | 5, true | 9 |
    | `fetch_add(&n, 3, order)` | 5 | 8 |
    | `fetch_sub(&n, 3, order)` | 5 | 2 |
    | `fetch_and(&n, 4, order)` | 5 | 4 |
    | `fetch_or(&n, 2, order)` | 5 | 7 |
    | `fetch_xor(&n, 1, order)` | 5 | 4 |

    `fence(order)` returns for each order.
12. **Other types.** On an `atomic uint64_t` set to `UINT64_MAX`, `fetch_add(&u, 1, SEQ_CST)` returns `UINT64_MAX` and leaves 0. On an `atomic(Node *)` holding null, `compare_exchange(&p, nullptr, &node, ACQ_REL)` returns null and true and leaves `&node`; `exchange(&p, nullptr, RELAXED)` returns `&node`. On an `atomic float` set to 1.5, `fetch_add(&f, 2.0f, RELAXED)` returns 1.5 and leaves 3.5.
13. **Order parts** (table-driven, the decision table's columns):

    | `order` | `_acquire_part(order)` | `_release_part(order)` |
    | --- | --- | --- |
    | `RELAXED` | `RELAXED` | `RELAXED` |
    | `ACQUIRE` | `ACQUIRE` | `RELAXED` |
    | `RELEASE` | `RELAXED` | `RELEASE` |
    | `ACQ_REL` | `ACQUIRE` | `RELEASE` |
    | `SEQ_CST` | `SEQ_CST` | `SEQ_CST` |

14. **Error mapping.** `_error_from(0)` has not failed; `_error_from(EAGAIN)` is `{ EAGAIN, ERRNO }` and `_error_from(ENOMEM)` is `{ ENOMEM, ERRNO }`, and `error::message` of the first is `strerror(EAGAIN)`'s text. The test imports `std::libc::errno` for the constants.
15. **Initialization.** `Mutex::init` and `Condition::init` of zero-initialized structs succeed, and `destroy` after them returns.
16. **A pointer to `fetch_add`.** `thread::fetch_add(&p, q, thread::RELAXED)` with `atomic(Node *) p` is Cove's error `'struct Node *' does not satisfy the bound 'Add' of type parameter 'T' of 'fetch_add' (spec 8.7)`, at the call. Manual: a scratch file and `cove check` (generic bounds already have their tests).
17. **A failed spawn** returns `{}` and errno's `Error`, `EAGAIN` at the thread limit. Manual and review only: no test can make `pthread_create` fail reliably without changing the user's process limits; row 14 covers the mapping.
18. **Inlined orders.** Step 6's machine-code check. Manual.
19. **A race fails `std-tsan`.** Step 8's planted race fails its test with TSan's report at the `.cove` lines; `std-tsan debug` passes on the committed tests. Manual for the planted race; `make test` for the pass.

---

## Verification

- Size: `grep -cvE '^\s*(//.*|/\*\*.*|\*.*|\*/)?$' lib/std/thread.cove lib/std/thread/raw.cove` sums to at most 200.
- Doc layouts: `python3 tools/docs/gen_api.py --doc-format build/release/cove std::thread std::thread::raw std::mem std::mem::arena` prints no fault.
- Tests: in `tests/std`, `build/release/cove test --filter thread -Werror` and the same with `--release`; `make test ONLY='std-tsan*'` and step 8's planted race; then step 21's `make test ONLY=…`, which runs std's tests in debug, release, release with asserts, under UBSan, the thread tests under TSan, `std/counts`, and the target runs (wider instruction sets, `COVE_STD_NO_RUNTIME_SIMD`, AArch64 and RISC-V 64 under QEMU), and the doc-comment check of `test_vscode.sh`.
- Formatting: `fmt/std` passes.
- Docs: `make docs` passes; `make test ONLY='docs/std/thread.md'` compiles `counter.cove`.
- Machine code: step 6.
- Benchmark: `cove test --filter thread` in `bench/compare`, then step 13's run.
- Greps: `grep -rn "planned atomics" docs/` prints nothing; `grep -rn "threads.h" lib/std/thread.cove lib/std/thread/raw.cove docs/std/thread.md` prints nothing; `grep -n "std::thread" ROADMAP.md README.md docs/std/README.md mkdocs.yml` shows each new line.
- Last: one full `make test`.

---

## Documentation Impact

- New top-level module: `docs/std/thread.md`, its index line in `docs/std/README.md`, its `nav` entry in `mkdocs.yml`, and `docs/api/` by `make api-docs` (steps 11 and 14 to 16).
- A rule shared by every module, threads, in `docs/std/README.md`'s `## Rules for every module` (step 15); `docs/std/mem.md` already says one thread uses an arena at a time (line 134) and needs no change.
- Rationale: `docs/rationale/threads.md` with its index line and `nav` entry, and the module list of `docs/rationale/the-standard-library.md` (step 17).
- The C-patterns table of `docs/from-c.md`, the README's feature list, spec 7.1's sentence on memory orders and `docs/rationale/supported-c.md`'s "planned atomics" (step 18).
- The test suite's new check in `tests/CLAUDE.md`, `CLAUDE.md`, `.agents/ssot/tests.md`, `tests/run.sh`'s header, and TSan's exit status in `docs/build/testing.md` (steps 8 and 9).
- The tour and `docs/conventions.md` need no change: neither covers threads.
- The ssot area and the roadmap row (steps 19 and 20).

---

## Potential Challenges

- **A test that hangs** in a condition wait blocks until cove's timeout (10 s, 60 s under QEMU): every waiter loops on a flag set under the lock before the signal, so a lost signal cannot hang it.
- **The release run's unused results**: `NDEBUG` removes each `assert`, so a result read only by its `assert` is `[[maybe_unused]]`, as in `## Internal Structure`; without it the strict flags fail the release build (seen while drafting). `wait_for`'s `result` also feeds its return and needs no attribute.
- **A generic that calls a `static` function** is an error (spec 8.4), so `_run_task`, `_error_from` and the order helpers are exported `_` names, not `static` (seen while drafting).
- **`std::time` and `std::libc::time` both bind `time`**: import the second `as ctime`, as `std::os` imports `std::libc::io as stdio`; its C names, `struct timespec` and `CLOCK_MONOTONIC`, stay reachable unqualified (seen while drafting).
- **`EBUSY` and `ETIMEDOUT` come from `std::libc::errno`**: naming them through `import c "errno.h"` is Cove's error that `std::libc::errno` exposes them (seen while drafting), so `thread.cove` and the test import that module.
- **A plain `int *` passed where `atomic T *` is wanted** gets the C compiler's incompatible-pointer warning at the call, an error under `-Werror`, as for a non-generic function; the guide says to pass the address of an `atomic` object.
- **`wait_for`'s timing test under QEMU or a loaded machine**: assert only that at least the timeout passed, never at most.
- **TSan cannot run everywhere**: where the kernel's address-space randomization is too wide and TSan cannot turn it off, as a container's system-call filter may forbid, the probe gives `SKIP std-tsan debug` with TSan's first line rather than a failure of std's tests.
- **The four-thread benchmark is noisy** on a loaded machine: run step 13 alone, as every comparison run is.
- **Zig 0.17.1's mutex takes an `Io`**: use `std.Io.Threaded.init`, not `global_single_threaded`, whose comment says it supports no concurrency.

---

## Critical Files

- [lib/std/os.cove](lib/std/os.cove): the precedent for structure, `Child`'s private field, the `Error` returns, the returned-code `Error` at line 701 and the export line.
- [lib/std/text/simdutf/raw.cove](lib/std/text/simdutf/raw.cove) and [lib/std/text/simdutf.cove:36](lib/std/text/simdutf.cove#L36): the raw module and its import.
- [lib/std/time.cove](lib/std/time.cove): `Instant`, its `_ns` on `CLOCK_MONOTONIC`, and `Duration`.
- [lib/std/sort.cove:547](lib/std/sort.cove#L547): a generic std function with its doc layout.
- [lib/std/error.cove:47](lib/std/error.cove#L47): the `ERRNO` domain and `Error`'s fields.
- [lib/std/mem/arena.cove](lib/std/mem/arena.cove): `assert` in std and its import.
- [lib/std/posix/signal.cove:29](lib/std/posix/signal.cove#L29): where the `pthread_` types' doc text lives.
- [tests/run.sh](tests/run.sh): `probe_cross_target` (line 386), `check_std_run` (415), `check_std_counts` (464), `std_runs` (1061).
- [plans/implemented/std-ubsan-tests.md](plans/implemented/std-ubsan-tests.md) and [.agents/ssot/tests.md:43](.agents/ssot/tests.md#L43): the sanitizer run this plan's `std-tsan` follows.
- [docs/conventions.md](docs/conventions.md), sections Doc comments and Libraries shipped with Cove.
- [docs/std/README.md](docs/std/README.md): the rules for every module.
- [docs/spec/8-generics.md](docs/spec/8-generics.md): bounds (8.7), copies and their static rule (8.4, 8.5).
- [bench/compare/source/os_test.cove](bench/compare/source/os_test.cove) and [bench/CLAUDE.md](bench/CLAUDE.md): the benchmark's shape.
- [.agents/ssot/std-os.md](.agents/ssot/std-os.md), [.agents/ssot/errors.md](.agents/ssot/errors.md), [.agents/ssot/supported-c.md](.agents/ssot/supported-c.md), [.agents/ssot/c-standard-library.md](.agents/ssot/c-standard-library.md).

---

## Non-Goals

- **A timed mutex lock and a deadline form of `wait_for`**: `pthread_mutex_timedlock` takes the wall clock, and its monotonic form `pthread_mutex_clocklock` needs `_GNU_SOURCE` on glibc 2.39; a deadline form needs arithmetic on `Instant` that `std::time` lacks. The raw names stay reachable.
- **Thread names, stack sizes, read-write locks, `pthread_once`, thread-specific storage, `yield` and `sleep`**: not in the roadmap row; `std::thread::raw` has `pthread.h`'s, `thread_local` gives per-thread data, and `time::sleep` sleeps.
- **TSan over all of std's tests or the target runs**: only the thread tests start threads.
- **A mutex of std's own over futexes**: Linux-only, and the roadmap puts Linux-only facilities after POSIX.
- **`atomic`'s hover text in `src/lex/words.h`** keeps naming `stdatomic.h`'s `_explicit` functions, which stays true; it can name `std::thread` when the compiler next changes there.
- **Atomic operations on types that are not lock-free**: they need libatomic, which Cove does not link.

---

## Addendum: Why pthreads, not threads.h

C11's `threads.h` was the roadmap row's first wording. Checked while drafting, on glibc 2.39 and clang 20, it loses three kinds of information that `pthread.h` keeps:

- **Race detection.** ThreadSanitizer of LLVM 20 intercepts `pthread_create`, `pthread_mutex_lock` and `pthread_cond_wait`, and none of `thrd_create`, `mtx_lock` or `cnd_wait`: a program starting threads with `thrd_create` dies under it with a SEGV in the new thread. The same program over pthreads runs, and TSan reports a planted race at its Cove lines (rechecked for this revision: `main.cove:45` and `:75`, exit status 66, with std's strict flags).
- **Causes of failure.** glibc's `thrd_create` returns `thrd_error` for every `pthread_create` failure but `ENOMEM`, `EBUSY` and `ETIMEDOUT`, so the usual one, `EAGAIN`, had to be reported as `UNKNOWN`.
- **Clocks.** `cnd_timedwait` and `mtx_timedlock` take a `TIME_UTC` deadline, which a change of the date steps; a pthreads condition can be put on `CLOCK_MONOTONIC`.

The public API is the same over either header. glibc 2.34 and later hold pthreads in `libc.so`, so no `-pthread` link flag is needed (checked: a program over `pthread.h` links and runs with Cove's default flags).

---

## Notes

[^pthreads]: The user chose pthreads over `threads.h` on 2026-12-23, for the reasons in `## Addendum: Why pthreads, not threads.h`: ThreadSanitizer follows pthreads and not `threads.h`, pthreads report the cause of a failure, and a pthreads condition can wait on the monotonic clock. A program over `pthread.h` and `stdatomic.h` compiles clean under std's strict flags with Cove's default `-D_DEFAULT_SOURCE`, which makes glibc declare every function this plan calls, `pthread_condattr_setclock` included (checked while drafting).

[^raw-placement]: The user chose the raw names in `std::thread::raw`, with no doc text per name (2026-12-23). A `std::posix::pthread` module with Cove's text for each name, as `std::posix`'s other headers have, would add about 120 functions of `pthread.h` to document, beside about 80 macros and types of `stdatomic.h`, which no `std::posix` or `std::libc` topic holds. The thirteen `pthread_` types keep their text in `std::posix::signal`, their home module by plan posix-hover-docs' rule ([.agents/ssot/c-standard-library.md:15](.agents/ssot/c-standard-library.md#L15)); `raw` adds no `[[doc]]` statement for them.

[^typed-spawn]: A spawn of `void (*run)(T *)` with a `T *` argument cannot reach the thread without either allocating a record of the two, which principle 5 forbids without an allocator, or calling `run` through a pointer converted to `void *(*)(void *)`, which C leaves undefined and UBSan's `-fsanitize=function` reports in C since clang 17. A trait bound gives the C compiler one `_run_task<T>` per task type, whose body calls `run()` directly. Prototyped while drafting across three modules (a raw module, a facade and a program), in debug and release under std's strict flags, and again over `pthread_create` for this revision, also under ThreadSanitizer. The function pointer form of `inline` parameters (spec 8.1) does not help: it specializes `spawn`, not the function `pthread_create` calls.

[^no-result]: C's thread result is a `void *` and Rust's `JoinHandle<T>` returns a value; a `Task` already holds the thread's state, so a field carries a result of any type and `join` needs no return value. A program that wants the `void *` uses `std::thread::raw`.

[^asserts]: Rust's `std` over pthreads checks `pthread_mutex_lock` and `pthread_mutex_unlock` with `debug_assert_eq!(r, 0)`. glibc's mutex of default attributes returns 0 from lock and unlock on an initialized mutex, and its `pthread_cond_wait`, `signal` and `broadcast` always return 0; POSIX's errors for `pthread_join` and `pthread_detach` are `EDEADLK`, `EINVAL` and `ESRCH`, and for `pthread_mutex_destroy` and `pthread_cond_destroy` `EBUSY`, each a misuse. An `Error` return would make every caller test a result that cannot fail in a correct program. Aborting in release too would cost a test and a call per lock for nothing glibc reports.

[^errno-codes]: POSIX's thread functions return their error number and leave `errno` unspecified, so `error::from_errno`, which reads `errno`, would report a stale value. `_error_from` takes the returned number, as `std::os::spawn` does for `posix_spawn`. glibc's `pthread_mutex_init`, `pthread_cond_init` and the attribute calls always return 0; POSIX lets another C library return `EAGAIN`, `ENOMEM` or `EPERM` there, and `pthread_create` returns `EAGAIN` at the thread limit or when the stack cannot be mapped.

[^in-place]: POSIX: "Only mutex itself may be used for performing synchronization. The result of referring to copies of mutex in calls to `pthread_mutex_lock()` … is undefined." A `static (Mutex, Error) make()` returning the value would copy it after initialization. A zero value that works without `init` holds on glibc and musl, whose `PTHREAD_MUTEX_INITIALIZER` is all zeros, but POSIX does not promise it, and a condition on `CLOCK_MONOTONIC` is never the zero value.

[^timed-wait]: The timed wait costs about 12 lines and nothing on any other call: `init` gains the attribute calls, once per condition, and `wait` and `signal` are unchanged. A condition's clock set with `pthread_condattr_setclock` makes `pthread_cond_timedwait` read a monotonic deadline under Cove's default flags; `pthread_cond_clockwait`, the other way to a monotonic wait, needs `_GNU_SOURCE` on glibc 2.39, which std would have to declare itself. A timeout rather than a deadline follows Rust's `Condvar::wait_timeout` and needs nothing new in `std::time`; a loop waiting up to a total time passes the time left, which `Instant::elapsed` gives. The clamp keeps the deadline's nanoseconds in `[now, INT64_MAX]`, so `tv_nsec` is never negative and the sum never overflows, and `pthread_cond_timedwait` never returns `EINVAL`. Checked while drafting: a 20 ms wait with no signal returned `ETIMEDOUT` after 20 ms, under std's strict flags and under ThreadSanitizer. A timed mutex lock was not added: its monotonic form also needs `_GNU_SOURCE`, and Rust's mutex has none either.

[^tsan-scope]: Only the thread tests start threads, so TSan has nothing to find in the rest of std's tests, which it would run several times slower and with several times the memory. A filtered run ran fewer tests than `std debug` by design, which is why `std/counts` leaves it out rather than comparing a count that differs on purpose. TSan reads its options from `TSAN_OPTIONS`; its default `exitcode=66` applies at a normal exit, and std's test main returns normally, so the test runner sees a non-zero status and fails the test with no change under `src/` (checked while drafting: exit status 66 with a race, 0 without).

[^tsan-probe]: UBSan needs nothing from the kernel, so `std-ubsan` has no probe and its failure is std's. TSan maps its shadow memory at fixed addresses: with wide address-space randomization LLVM 20's runtime starts the program again with randomization turned off, through `personality(ADDR_NO_RANDOMIZE)`, which Docker's default system-call filter does not allow. Whether the CI's Docker build meets this was not checked; the probe makes either outcome truthful, a `SKIP` naming TSan's own message where the machine cannot run it, and a run of the tests everywhere else.

[^no-wrapper]: An `Atomic<T>` struct, the example name in `.agents/ssot/supported-c.md`'s plan choices, would be a second spelling of the language's `atomic T`, with its own methods beside the operators the keyword already gives. Functions over `atomic T *` add the orders and nothing else; inference reads `T` from `atomic int *` (checked while drafting). The brief's proposal said to decide by what is simplest.

[^order-parts]: C leaves a load at `release` or `acq_rel`, a store at `acquire` or `acq_rel`, and a compare-exchange failure at `release` or `acq_rel` undefined. With the order a parameter of an inline copy, clang does not see a constant when checking it, and its code for a non-constant order maps an invalid one to relaxed, silently. Taking the applicable part makes every call defined and documented, and matches the rule C++ uses to derive the failure order of its one-order `compare_exchange_strong`. A separate failure order, as C's `_explicit` takes, was not chosen: it adds a parameter whose invalid values are undefined, for the rare case where the failure order is stronger than the success's part, which `std::thread::raw` still covers.

[^bench-scope]: Every contender's atomic `fetch_add` on x86-64 is `lock xadd`, so a work would measure the processor. The mutex works compare glibc's mutex, which C's contender and C++'s `std::mutex` also call, with Rust's and Zig's futex mutexes, whose lock is inlined; the spawn work compares thread starts. A condition variable ping-pong mostly measures the kernel's context switch, and was left out.

---

## Implementation Notes

- **Size.** `lib/std/thread.cove` and `lib/std/thread/raw.cove` count 155 lines of code by `## Verification`'s formula (151 and 4), within the budget of 200.
- **The test file's license header.** Step 7 says a test file has none, but `CLAUDE.md` lists `tests/std/source/` among the directories whose files carry it, and every other file there does, so `tests/std/source/thread_test.cove` has it.
- **`wait_for` reads the clock through `Instant::since`.** `## Internal Structure` reads `time::Instant::now()._ns`, another module's private field; the code reads `time::Instant::now().since((time::Instant){})`, the same nanoseconds through `std::time`'s public API, which folds to the same load once inlined.
- **The order-part test compares `int`s.** `test::equal`'s parameters are `[[exact]]`, so an `Order` does not convert to `int` there; the test casts both sides, and compares `Error::domain`, a `uint32_t`, with `test::check(… == error::ERRNO)`.
- **The guide's example uses `defer` in the loop body,** as the module doc comment does, so the counter's lock is released at the end of each step.
- **Rust's spawn work returns 1 from the thread,** which `join` gives back and the loop adds: `std::thread::spawn` takes a `'static` closure, so a counter on the loop's stack cannot be lent to it without an `Arc`, whose allocation would be a cost the other contenders do not pay. The work still starts and joins n threads, each giving one.
- **Zig's lock works make their `std.Io.Threaded` per call,** outside the timed loop's iterations, as `zig_spawn_wait` does; the uncontended lock never touches the `Io`.
- **The thread rows were measured by a run of their own,** run.py's flow for every flag set and variant with `cove test --filter thread_test::`, rather than a whole `make bench-compare`, as the header line of `docs/performance/results.md` says; the other rows are unchanged.
- **The ssot index line** comes after the `Random numbers` line, which phase 1 added after `Time`, so the tier 2 modules stay together.
- **`tests/run.sh`'s probe** reads `PIPESTATUS[0]` into a local before its `report_skip`, so the message line stays within 120 characters.
- **The plan's two open points were decided as it stands** (keep `Condition::wait_for`; the std-tsan probe may SKIP with TSan's message where TSan cannot run), pending the user's review.
- **Audit round 1, fix 1: `Condition::init` destroys only an attribute object it initialized.** The plan's code chained `pthread_condattr_init`, `setclock` and `cond_init` and then always called `pthread_condattr_destroy`, which is undefined after a failed `pthread_condattr_init`. Invariant: `pthread_condattr_destroy` runs exactly when `pthread_condattr_init` returned 0. `init` now returns at once when the attribute's init fails, and a `defer` after that check destroys it on every later exit. Nothing else reads the attribute object; the error returned is unchanged on every path.
- **Audit round 1, fix 2: one home for the rule "returned error number → `Error`".** The plan's `_error_from` in `std::thread` was a second copy of what `std::os::spawn` wrote inline twice (`failed != 0 ? (Error){ failed, error::ERRNO } : (Error){}`). Invariant: an error number a C call returns becomes `{}` for 0, else `ERRNO` and the number, by one function. It is now `error::from_code(int code)` beside `from_errno` in `std::error`; `os::spawn`'s two returns, `spawn`, `Mutex::init` and `Condition::init` call it, and the benchmark's `ensure_c` too; `_error_from` is gone, and its test, Expected Behaviour row 14, moved to `error_test` as `from_code_takes_a_returned_error_number`. A grep for `{ <name>, ERRNO }` in `lib/std` finds no other copy. This adds a public declaration to `std::error`, outside the plan's files (pending the user's review).
- **Audit convergence: the advisory fixes taken, as recommended** (pending the user's review). The accuracy fixes of round 1's advisory list: `try_lock`'s false also covers a lock this thread holds; `wait_for`'s timeout of 0 or less "returns at once", not "returns false", since a pending signal may still wake it; `load`'s and `store`'s one instruction is for an integer or a pointer; `fetch_add`'s and `fetch_sub`'s operand items say a floating type rounds; `tests/CLAUDE.md` loses a double comma and names the TSan run among what the sanitizer runtimes serve in CI; the ssot's known gaps say CI's Docker build may SKIP `std-tsan`. Not taken: tying `wait_for`'s clock to `Condition::init`'s in one place rather than through `time::Instant` (the plan reads `Instant` on purpose, so a loop's `budget - start.elapsed()` and the wait agree), and the README rule's `error::message` wording, which `docs/std/error.md` already qualifies for `strerror`.
- **Audit final round: lock-free sizes, fixed after the round cap.** The final round found the guide's "every integer … is lock-free" and `load`'s and `store`'s Cost line ("for an integer or a pointer, one instruction") false for `int128_t` and `uint128_t`, whose atomics call libatomic, which Cove does not link. Invariant: a statement of what is lock-free or one instruction names integers of at most 64 bits. The guide and both Cost lines now say so (the guide names `int128_t` as a larger type); no other line claims it, as every other Cost line holds for the lock-free object its `object` item requires. The audit's three rounds were used, so no reviewer saw this wording fix; checks: `api-docs`, `api/examples`, `docs/std/thread.md`, `fmt/std`, `project/test_vscode`, `std-tsan debug` and the strict site build. Also, `docs/performance/limits.md`'s range for Rust's four-thread mutex now reads 1.71 to 2.42, the clang 22 column's 1.71 included, and the timing run's note below names the commit it ran at; both were advisory items of that round.
- **The timing run** happened at commit 5e5b78b3, the tip audit round 1 reviewed, before that round's fixes, none of which touch a timed path (`from_code` is the same inline expression `ensure_c` had); its rows are in `docs/performance/results.md`, the futex-mutex gap in `docs/performance/limits.md`, the ratios in the rationale page and the roadmap row.
- **CI lowers `vm.mmap_rnd_bits` to 28 before its build** (user decision, 2026-12-23, after the run): Docker's default seccomp filter refuses `personality(ADDR_NO_RANDOMIZE)`, by which ThreadSanitizer's runtime would rerun itself at the runner's default randomization, so without the step std-tsan would be a SKIP line in CI. The step lasts one job, on the runner's own machine; the image and the Dockerfile are unchanged. Not yet seen on CI: the first run after the merge shows whether std-tsan runs.
