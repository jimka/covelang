# Threads

**Why.** `std::thread` starts threads with POSIX's `pthread.h`, not with C11's `threads.h`, and does its atomics with
C's `stdatomic.h`. On glibc 2.39 and clang 20, `pthread.h` keeps two kinds of information that `threads.h` loses:

- **Race detection.** ThreadSanitizer intercepts `pthread_create`, `pthread_join` and `pthread_mutex_lock`, and none
  of `thrd_create`, `thrd_join` or `mtx_lock`. A program that starts threads with `thrd_create` dies under it.
- **Causes of failure.** glibc's `thrd_create` reports most failures of `pthread_create` as `thrd_error`, so the usual
  one, `EAGAIN`, would be unknown.

A thread's work is a `Task`, a trait with `run`. `spawn<T: Task>(T *task)` passes `pthread_create` a start function
of its own per task type, which turns the `void *` back into a `T *` and calls `run` directly. So a spawn allocates
nothing, and no function is called through a pointer of another type, which C leaves undefined. The task holds the
thread's results in its fields, so `join` returns nothing.

A `Mutex` and a `Condition` are futex words of std's own, by the user's decision of 2026-12-23, which puts these two
Linux-only types ahead of the roadmap's POSIX-first order for speed. `Mutex` is Zig's three-state mutex: unlocked,
locked, and locked with threads that may sleep on it. So the uncontended lock is one inlined compare-and-swap and the
unlock one exchange, and only an unlock that finds sleepers makes a `futex` wake call. `Condition` is a sequence
counter, which every signal adds 1 to and a waiter sleeps on, with a count of waiters, so a signal that nobody waits
for makes no system call. Both are ready as `{}`. A `Mutex` is 4 bytes against `pthread_mutex_t`'s 40 on x86-64, and
a `Condition` 8 against `pthread_cond_t`'s 48.

`init` stays, and never fails. `destroy` stays: a debug check for a `Mutex`, and for a `Condition` a wait until every
thread a signal woke has left it, as glibc's does, since a woken waiter counts itself out after its sleep.

A build with ThreadSanitizer gets glibc's `pthread_mutex_t` in the `Mutex`, under `#if
__has_feature(thread_sanitizer)`. TSan follows a futex mutex through its atomics, so it reports every race on the data
the mutex guards, but it cannot see a lock in them. glibc's mutex is one it intercepts. With it, TSan also reports a
lock-order inversion and an unlock by a thread that does not hold the lock. The API, the `{}` rule and the
behaviour are the same in both builds. `Condition` needs no second form: it waits through the mutex's own `unlock`
and `lock`, which TSan sees in a build with it.

`spawn` can fail, so it returns an `Error`. It holds the error number the `pthread_` function returned,
in `ERRNO`; such a function leaves `errno` itself unspecified. The other calls fail only when the caller breaks their
contract, such as joining a thread twice. They return nothing and check the C result with `assert` in debug builds,
as Rust's standard library does with `debug_assert_eq!` over pthreads.

`wait_for` takes a timeout, as Rust's `Condvar::wait_timeout` does, and turns it into an absolute deadline on
`CLOCK_MONOTONIC`, the clock of `time::Instant`, which the `futex` call reads. The deadline is clamped between now and
`INT64_MAX` nanoseconds, so no timeout makes an invalid one.

The atomics are functions over the language's `atomic` types, `thread::load(&n, thread::ACQUIRE)` and the rest, not
an `Atomic<T>` type. An `atomic int` already has sequentially consistent operators, and the functions add only the
other orders. Each takes all five orders and uses the part that applies to it: a load reads `RELEASE` as `RELAXED`
and `ACQ_REL` as `ACQUIRE`, and a store the other way. C leaves the other combinations undefined, and clang maps them
to relaxed without a word when the order is not a constant. A compare-exchange derives its failure order by the same
rule, as C++'s one-order `compare_exchange_strong` does.

`make test` runs std's thread tests once more under ThreadSanitizer, so a race in `std::thread` or its tests fails
the run.

**Cost.** `spawn` is one `pthread_create`: a `clone3` system call, and an `mmap` of the stack unless glibc's cache
of freed stacks holds one. `join` is a futex wait, and `detach` a few stores. `Mutex::lock` and `unlock` are an inlined
atomic compare-and-swap and exchange, with a `futex` call only when threads contend. `Condition::wait` is two atomic
adds and a `futex` wait; `wait_for` adds a `clock_gettime`, usually answered in user space. A signal makes a `futex`
call only when a thread waits. `init` is a store or two. `Mutex::destroy` is nothing in a release build, and
`Condition::destroy` a load when no woken thread is still leaving. The atomic functions are `inline`, and with a
constant order the part of the order folds away: `thread::load(p, thread::ACQUIRE)` compiles to one `mov` on x86-64.

[Results](../performance/results.md) times the mutex and spawn against C, C++, Rust and Zig. Each ratio below is the
contender's time over std's at default flags, so above 1 std is faster:

| Work | C | C++ | Rust | Zig |
| --- | --- | --- | --- | --- |
| Mutex lock and unlock, one thread | 1.2 | 1.26 | 0.996 | 1 |
| Mutex, 4 threads | 1.24 | 1.3 | 2.94 | 0.984 |
| spawn and join | 0.998 | 1.01 | 1.02 | 1.01 |

std's mutex is level with Zig's, in one thread and in four, and faster than glibc's. Rust's is level in one thread and
about three times slower in four, as it spins before it sleeps.

**Not chosen.**

- C11's `threads.h`: it loses race detection and the cause of a failure, as above, and `cnd_timedwait` takes a
  wall-clock deadline, which a change of the date steps.
- A spawn of a function pointer and a `void *`: carrying both to the thread needs either an allocated record or a call
  through a pointer converted to `void *(*)(void *)`, which C leaves undefined and UBSan reports.
- An `Atomic<T>` type: it would be a second spelling of the language's `atomic T`, with methods beside the operators
  the keyword already gives.
- A mutex that holds the data it guards, as Rust's `Mutex<T>`: nothing in Cove keeps a pointer to the data from
  outliving the lock, so the wrapper would promise what it cannot keep. A struct that holds a `Mutex` beside the
  fields it guards says the same.
- An `Error` from `lock`, `unlock` or `join`: none fails on a correct use, and every caller would test a result that
  cannot fail. Aborting in release builds too would cost a test per lock for a misuse.
- A required failure order on `compare_exchange`, as C's `_explicit` form takes: it adds a parameter whose invalid
  values are undefined, for the rare case `std::thread::raw` still covers.
- glibc's mutex outside ThreadSanitizer: `pthread_mutex_lock` is a call into the C library that reads the mutex's
  kind before its compare-and-swap, and a `pthread_mutex_t` is 40 bytes.
- Spinning before sleeping, as Rust's mutex spins up to 100 times: with four threads Rust's mutex took 2.3 times
  glibc's time and Zig's, which does not spin, 0.8 times it.
- A pthreads fallback for other systems under `#if`: Cove has no conditional `import c`, and `make test`, which runs
  on Linux, would never compile it.
- ThreadSanitizer annotations on the futex mutex: TSan's plain-named annotations have no try-lock flag and gave a false
  lock-order report, and its exact ones have names std cannot declare, so a build with TSan takes glibc's mutex.
- A signal that always wakes, as Rust's: it makes a system call with no waiter, where the waiter count costs two
  atomic adds per wait.
- Timed waits on the wall clock: a change of the date would stretch or cut them.
- A deadline form of `wait_for`: it needs arithmetic on `Instant` that `std::time` does not have. A loop passes the
  time left instead.
- A timed mutex lock: `pthread_mutex_timedlock` takes the wall clock, and its monotonic form needs `_GNU_SOURCE` on
  glibc 2.39. Rust's mutex has none either.
