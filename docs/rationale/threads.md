# Threads

**Why.** `std::thread` is a facade over POSIX's `pthread.h` and C's `stdatomic.h`, not over C11's `threads.h`. On
glibc 2.39 and clang 20, `pthread.h` keeps three kinds of information that `threads.h` loses:

- **Race detection.** ThreadSanitizer intercepts `pthread_create`, `pthread_mutex_lock` and `pthread_cond_wait`, and
  none of `thrd_create`, `mtx_lock` or `cnd_wait`. A program that starts threads with `thrd_create` dies under it.
- **Causes of failure.** glibc's `thrd_create` reports most failures of `pthread_create` as `thrd_error`, so the usual
  one, `EAGAIN`, would be unknown.
- **Clocks.** `cnd_timedwait` takes a wall-clock deadline, which a change of the date steps. A pthreads condition can
  wait on the monotonic clock.

A thread's work is a `Task`, a trait with `run`. `spawn<T: Task>(T *task)` passes `pthread_create` a start function
of its own per task type, which turns the `void *` back into a `T *` and calls `run` directly. So a spawn allocates
nothing, and no function is called through a pointer of another type, which C leaves undefined. The task holds the
thread's results in its fields, so `join` returns nothing.

A `Mutex` and a `Condition` are initialized in place by `init`, since POSIX leaves a copy of an initialized mutex
undefined. Their zero value is not ready: glibc's happens to be, but POSIX does not promise it, and a condition on the
monotonic clock never is.

Setup can fail, so `init` and `spawn` return an `Error`. It holds the error number the `pthread_` function returned,
in `ERRNO`; such a function leaves `errno` itself unspecified. The other calls fail only when the caller breaks their
contract, such as joining a thread twice. They return nothing and check the C result with `assert` in debug builds,
as Rust's standard library does with `debug_assert_eq!` over pthreads.

`Condition::init` puts the condition on `CLOCK_MONOTONIC`, the clock of `time::Instant`. `wait_for` takes a timeout,
as Rust's `Condvar::wait_timeout` does, and turns it into the absolute deadline `pthread_cond_timedwait` reads. The
deadline is clamped between now and `INT64_MAX` nanoseconds, so no timeout makes an invalid one.

The atomics are functions over the language's `atomic` types, `thread::load(&n, thread::ACQUIRE)` and the rest, not
an `Atomic<T>` type. An `atomic int` already has sequentially consistent operators, and the functions add only the
other orders. Each takes all five orders and uses the part that applies to it: a load reads `RELEASE` as `RELAXED`
and `ACQ_REL` as `ACQUIRE`, and a store the other way. C leaves the other combinations undefined, and clang maps them
to relaxed without a word when the order is not a constant. A compare-exchange derives its failure order by the same
rule, as C++'s one-order `compare_exchange_strong` does.

`make test` runs std's thread tests once more under ThreadSanitizer, so a race in `std::thread` or its tests fails
the run.

**Cost.** `spawn` is one `pthread_create`: a `clone3` system call, and an `mmap` of the stack unless glibc's cache
of freed stacks holds one. `join` is a futex wait, and `detach` a few stores. `Mutex::lock` and `unlock` are one call
each into glibc: an atomic compare-and-swap or exchange, and a futex system call only when threads contend.
`Condition::wait` is a futex wait; `wait_for` adds a `clock_gettime`, usually answered in user space. `init` and
`destroy` are a few stores. The atomic functions are `inline`, and with a constant order the part of the order folds
away: `thread::load(p, thread::ACQUIRE)` compiles to one `mov` on x86-64.

[Results](../performance/results.md) times the mutex and spawn against C, C++, Rust and Zig. Each ratio below is the
contender's time over std's at default flags, so above 1 std is faster:

| Work | C | C++ | Rust | Zig |
| --- | --- | --- | --- | --- |
| Mutex lock and unlock, one thread | 0.97 | 1 | 0.802 | 0.799 |
| Mutex, 4 threads | 0.992 | 0.931 | 2.29 | 0.719 |
| spawn and join | 0.998 | 1.01 | 1.02 | 1.01 |

std matches C, whose calls it makes. Rust's and Zig's mutexes are futex mutexes of their own, whose uncontended lock
is inlined ([Limits](../performance/limits.md)).

**Not chosen.**

- C11's `threads.h`: it loses race detection, the cause of a failure and the monotonic clock, as above.
- A spawn of a function pointer and a `void *`: carrying both to the thread needs either an allocated record or a call
  through a pointer converted to `void *(*)(void *)`, which C leaves undefined and UBSan reports.
- An `Atomic<T>` type: it would be a second spelling of the language's `atomic T`, with methods beside the operators
  the keyword already gives.
- A mutex that holds the data it guards, as Rust's `Mutex<T>`: nothing in Cove keeps a pointer to the data from
  outliving the lock, so the wrapper would promise what it cannot keep. A struct that holds a `Mutex` beside the
  fields it guards says the same.
- An `Error` from `lock`, `unlock` or `join`: glibc returns 0 there on every correct use, and every caller would test
  a result that cannot fail. Aborting in release builds too would cost a test per lock for nothing glibc reports.
- A required failure order on `compare_exchange`, as C's `_explicit` form takes: it adds a parameter whose invalid
  values are undefined, for the rare case `std::thread::raw` still covers.
- A futex mutex of std's own, as Rust's and Zig's: it is Linux-only, and the roadmap puts Linux-only facilities after
  POSIX's.
- Timed waits on the wall clock: a change of the date would stretch or cut them.
- A deadline form of `wait_for`: it needs arithmetic on `Instant` that `std::time` does not have. A loop passes the
  time left instead.
- A timed mutex lock: `pthread_mutex_timedlock` takes the wall clock, and its monotonic form needs `_GNU_SOURCE` on
  glibc 2.39. Rust's mutex has none either.
