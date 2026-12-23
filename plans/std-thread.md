# std::thread — Implementation Plan

## Overview

A new tier 2 module, `std::thread` ([lib/std/thread.cove](lib/std/thread.cove), new), with threads, mutexes, condition variables and atomic operations with explicit memory orders. It is a facade in Cove over C's `threads.h` and `stdatomic.h`, the roadmap's row ([ROADMAP.md:110](ROADMAP.md#L110)). The raw C names of both headers are reachable through `std::thread::raw` ([lib/std/thread/raw.cove](lib/std/thread/raw.cove), new), a module that only imports and passes on the two headers, as `std::text::simdutf::raw` does for simdutf ([lib/std/text/simdutf/raw.cove](lib/std/text/simdutf/raw.cove)).

The API is a `Task` trait whose `run()` a new thread calls, `spawn` of a `T *` whose `T` implements `Task`, `Thread` with `join` and `detach`, `Mutex`, `Condition`, and eleven generic functions over the language's `atomic` types (`load` to `fence`) taking an `Order`. The change also adds std's tests (`tests/std/source/thread_test.cove`), three `bench/compare` works against C, C++, Rust and Zig, the guide page, a rationale page, the API reference, the ssot area, and the roadmap row's status. Nothing under `src/` changes.

**Budget: 190 lines of code** in `lib/std/thread.cove` and `lib/std/thread/raw.cove`, counted by the formula of `## Verification` (lines that are not blank and not only a comment, closing braces included); about 900 lines with doc comments and blank lines, since every declaration carries the sectioned doc comment of [docs/conventions.md:365](docs/conventions.md#L365). The estimate is about 165 lines: imports and exports 8, `Task` 3, `Thread` with `_error_from`, `_run_task`, `spawn`, `join` and `detach` 40, `Mutex` 27, `Condition` 27, `Order` with its two helpers 16, the eleven atomic functions 40, `raw.cove` 4. Tests and the benchmark are outside the budget: about 300 lines of tests, and about 350 lines of benchmark across five files.

## Decisions Made by the User

1. The roadmap row: threads, mutexes, condition variables and atomics, built in Cove as a facade.
2. The report's questions, answered with its recommendations (2026-12-23):
    - **pthreads, not `threads.h`.** The C calls are `pthread.h`'s, as `## Addendum: threads.h on glibc 2.39 and clang 20` lists: `raw.cove` imports `pthread.h` in place of `threads.h`, each C call is its `pthread_` counterpart, `_error_from` gives errno's `(Error){ result, error::ERRNO }`, and `make test` gains a ThreadSanitizer copy of std's thread tests beside `std-ubsan`. This replaces the body's `threads.h` wherever the two differ.
    - The raw C names stay in `std::thread::raw`, with no doc text per name.

---

## Architecture Decisions

### A facade over threads.h and stdatomic.h, shaped as std::os

`std::thread` follows `std::os` ([lib/std/os.cove](lib/std/os.cove)), the closest sibling: a struct per kernel object with a private field (`Child` holds `_pid`, [os.cove:126](lib/std/os.cove#L126)), small methods that are their C call and a test of its result, values then an `Error`, and `export { Error };` ([os.cove:46](lib/std/os.cove#L46)). The C calls are `threads.h`'s, as the user decided for this row; the question whether pthreads would serve better is in the report, not in this plan.[^threads-h]

### std::thread::raw passes on the two headers, with no doc text per name

`std::thread::raw` holds `import c` and `export c` lines for `threads.h` and `stdatomic.h` and nothing else, as `std::text::simdutf::raw` does. `std::thread` imports it and calls the C names unqualified. Hover on a raw name shows the header's own comment.[^raw-placement]

### A typed spawn through a trait bound

`spawn<T: Task>(T *task)` starts a thread that calls `task.run()`. The function passed to `thrd_create` is `_run_task<T>`, a generic copy per task type, which converts the `void *` back to `T *` and calls `run()`. The task's type picks the function, so nothing is allocated and no function is called through a pointer of another type.[^typed-spawn] `_run_task` and `_error_from` start with `_` and are not `static`, since the copies of `spawn` in other modules call them (spec 8.4; [docs/std/README.md:66](docs/std/README.md#L66), internal names).

A thread returns nothing: `Task::run()` is `void`, and a task leaves its results in its own fields, which the spawning thread reads after `join`.[^no-result]

### Setup can fail; a misuse is a debug assert

`Mutex::init`, `Condition::init` and `spawn` return an `Error`, since C23 and POSIX let the library fail for want of memory or resources there. `lock`, `try_lock`, `unlock`, `Condition::wait`, `signal`, `broadcast`, `join` and `detach` return no `Error`: on an initialized object they fail only when the caller breaks their contract, such as joining a thread twice. Each checks its C result with `assert` in debug builds, as Rust's standard library does over pthreads.[^asserts] The result variable is `[[maybe_unused]]`, since `NDEBUG` removes the `assert`.

`threads.h` reports `thrd_success`, `thrd_nomem`, `thrd_busy`, `thrd_timedout` or `thrd_error`, never errno. `_error_from(int result)` maps them:

| C result | `Error` |
| --- | --- |
| `thrd_success` | success, `{}` |
| `thrd_nomem` | `OUT_OF_MEMORY` in `error::STD` |
| `thrd_error`, `thrd_busy`, `thrd_timedout` | `UNKNOWN` in `error::STD`, "a failure whose reason is not known" ([lib/std/error.cove:56](lib/std/error.cove#L56)) |

`UNKNOWN` is the truth: `threads.h` does not say why a call failed, and the doc comments say so.[^thrd-errors]

### Mutexes and conditions are initialized in place

A `Mutex` or `Condition` is a struct holding the C object; `init()` initializes it where it lies and `destroy()` ends it. The zero value is not ready. Nothing returns one by value after its `init`, since POSIX leaves a copy of an initialized mutex undefined, and the doc comments tell the caller never to copy or move one.[^in-place]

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

### Benchmarks of the mutex and the thread, not of the atomics

`bench/compare` gets three works, after `os_test.cove`'s shape ([bench/compare/source/os_test.cove](bench/compare/source/os_test.cove)): a lock and unlock in one thread, four threads sharing one lock, and a spawn and join. The atomic functions compile to the instruction each language's atomics compile to, so they get a machine-code check instead of a work.[^bench-scope]

---

## Public API

All in `std::thread` unless noted. Costs are what each doc comment's `Cost:` states, on glibc 2.39.

```cove
// lib/std/thread.cove
import std::error { Error };
import std::ops;
import std::libc::assert;
import std::thread::raw;    // threads.h and stdatomic.h

export { Error };

trait Task {
    void run();
}

struct Thread {
    thrd_t _thrd;    // the C thread; not a thread in the zero value
}

(Thread, Error) spawn<T: Task>(T *task);

impl Thread {
    inline void join() const;
    inline void detach() const;
}

struct Mutex {
    mtx_t _mtx;    // the C mutex; ready only after init()
}

impl Mutex {
    Error init();
    void destroy();
    inline void lock();
    inline bool try_lock();
    inline void unlock();
}

struct Condition {
    cnd_t _cnd;    // the C condition variable; ready only after init()
}

impl Condition {
    Error init();
    void destroy();
    inline void wait(Mutex *mutex);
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
int _run_task<T: Task>(void *task);
inline Order _acquire_part(Order order);
inline Order _release_part(Order order);
```

```cove
// lib/std/thread/raw.cove
import c "threads.h";
import c "stdatomic.h";

export c "threads.h";
export c "stdatomic.h";
```

| Declaration | What it does | Cost (each doc comment's `Cost:`) |
| --- | --- | --- |
| `Task::run` | the thread's work; the impl writes it | the impl's |
| `spawn` | starts a thread running `task.run()`; `task` must stay valid until the thread ends | `thrd_create`, which glibc runs as `pthread_create`: a `clone3` system call, and an `mmap` of the default 8 MiB stack unless glibc's cache of freed stacks holds one; the C library and the kernel decide |
| `Thread::join` | waits for the thread to end; once per thread | `thrd_join`: a futex wait until the thread ends, none when it has ended |
| `Thread::detach` | lets the thread end on its own; then never join it | `thrd_detach`: a few stores, no system call |
| `Mutex::init` | makes the mutex ready, unlocked | `mtx_init` with `mtx_plain`: a few stores, no system call |
| `Mutex::destroy` | ends the mutex, which must be unlocked | `mtx_destroy`: a few instructions |
| `Mutex::lock` | waits for and takes the lock | `mtx_lock`, a call into the C library: one atomic compare-and-swap when the lock is free; a futex system call while another thread holds it |
| `Mutex::try_lock` | takes the lock if free; true when taken | `mtx_trylock`: one atomic compare-and-swap |
| `Mutex::unlock` | releases the lock, held by this thread | `mtx_unlock`: one atomic exchange; a futex wake when a thread waits |
| `Condition::init` / `destroy` | as `Mutex`'s | a few stores / a few instructions |
| `Condition::wait` | releases `mutex`, waits for a signal, takes `mutex` again; may wake without a signal | `cnd_wait`: a futex wait, with the unlock and lock of `mutex` |
| `Condition::signal` / `broadcast` | wakes one / every waiting thread | an atomic operation; a futex wake system call when a thread waits |
| `load` … `fence` | the `_explicit` operation with the applicable part of `order` | what the C compiler emits for the operation and order: for a lock-free type, one instruction or a short loop of them on x86-64 and AArch64; a type that is not lock-free calls libatomic, which Cove does not link |

---

## Internal Structure

`_run_task` and `spawn`; the start is `thrd_create`'s, so the C library's thread start synchronizes the task's earlier writes with `run()`:

```cove
int _run_task<T: Task>(void *task) {
    T *typed = task;

    typed.run();

    return 0;    // the thread's result, which join does not read
}

(Thread, Error) spawn<T: Task>(T *task) {
    Thread thread = {};
    Error e = _error_from(thrd_create(&thread._thrd, _run_task<T>, task));

    if (e.failed()) {
        return (Thread){}, e;
    }

    return thread, e;
}
```

A method whose C call fails only on misuse, here `lock` (the others follow it):

```cove
inline void lock() {
    [[maybe_unused]] int result = mtx_lock(&self._mtx);

    assert(result == thrd_success);    // fails only for a mutex that init did not make ready; debug builds only
}
```

`try_lock` asserts `result == thrd_success || result == thrd_busy` and returns `result == thrd_success`.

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

1. **Create `lib/std/thread/raw.cove`.** The license header, then a module doc comment shaped as `simdutf::raw`'s: one sentence ("`threads.h`'s and `stdatomic.h`'s C names, for code that needs more than `std::thread` offers, such as `thrd_sleep`, `call_once`, `tss_create` or `atomic_flag`"), an `Example:` of at most 12 lines (such as a function returning `raw::thrd_equal(raw::thrd_current(), other)`), and `See:` links to `https://covelang.org/std/thread/` and `https://covelang.org/api/std/thread/raw/`. Then the four lines of `## Public API`. Check: `build/release/cove check` of a scratch file importing it and calling `raw::thrd_yield();` prints nothing.

2. **Create `lib/std/thread.cove`: header, module doc comment, imports, `Task`, `Thread`.** The module doc comment (at most 60 words, then `Example:`, then `See:` to the guide and `https://covelang.org/api/std/thread/`) names `Task`, `spawn`, `Thread`, `Mutex`, `Condition`, `Order` and the atomic functions. A suggested example of 10 lines: a `static long total;` and `static thread::Mutex total_lock;` with a function `add(long n)` that locks, `defer`s the unlock and adds. Then the imports and export of `## Public API`; `Task` with a trait doc comment and an `Example:` impl for a small struct; `Thread`; `_error_from` (the table in Architecture Decisions); `_run_task`; `spawn`; `Thread::join` and `Thread::detach`, each `inline`, `const`, an assert-checked call of `thrd_join(self._thrd, nullptr)` or `thrd_detach(self._thrd)`. Every declaration gets its doc comment by [docs/conventions.md:365](docs/conventions.md#L365): `spawn`'s `task` item says it must stay valid, and unwritten by other threads, until `join` returns, or for a detached thread until the thread ends; its `Returns:` items say `{}` and `OUT_OF_MEMORY` or `UNKNOWN` on failure, the latter because `threads.h` does not say why. `Thread`'s doc comment says the zero value is no thread and that a join or detach of it, or a second one of a thread, is undefined, as in C, and asserted in debug builds where the C library reports it. Check: `python3 tools/docs/gen_api.py --doc-format build/release/cove std::thread` prints no fault.

3. **Add `Mutex` to `lib/std/thread.cove`.** The struct, then `init` (`return _error_from(mtx_init(&self._mtx, mtx_plain));`), `destroy` (`mtx_destroy(&self._mtx);`), and the inline `lock`, `try_lock` and `unlock` of `## Internal Structure`. The struct's doc comment: the zero value is not ready, `init` once before any thread uses it, never copy or move it after `init`, `destroy` once no thread uses it; a lock taken by this thread again deadlocks; `unlock` only by the thread that locked. `init`'s `Returns:` item: success on glibc always, `UNKNOWN` if the C library fails. Check: step 2's `gen_api.py` command.

4. **Add `Condition` to `lib/std/thread.cove`.** The struct; `init` (`cnd_init`, through `_error_from`), `destroy` (`cnd_destroy`), inline `wait(Mutex *mutex)` (`cnd_wait(&self._cnd, &mutex._mtx)`, asserted), `signal` (`cnd_signal`) and `broadcast` (`cnd_broadcast`), both asserted. `wait`'s `mutex` item: locked by this thread; `wait` returns with it locked again. Its description: it may return without a signal, so the caller waits in a loop on its own condition, as the guide shows. Check: step 2's command.

5. **Add `Order`, the two helpers and the eleven atomic functions.** `Order` with an enumerator comment each (what it orders, one line). `_acquire_part` and `_release_part` as in `## Internal Structure`, each with the function layout and the table's column in prose. The eleven functions in the order of `## Public API`, each `inline`, one call of `atomic_<name>_explicit` (`atomic_thread_fence` for `fence`), with `order` or its part as the decision table gives. Each `order` item states which part it uses ("its acquire part: `RELEASE` reads as `RELAXED`, `ACQ_REL` as `ACQUIRE`"). `compare_exchange`'s `Returns:` items: `T`, the value found, which is `expected` when it swapped, and `bool`, whether it swapped; `compare_exchange_weak` adds that it may fail while the value equals `expected`, so it belongs in a loop. The description of each says `object` points to an `atomic` object, and that a type that is not lock-free needs libatomic, which Cove does not link. Check: `grep -cvE '^\s*(//.*|/\*\*.*|\*.*|\*/)?$' lib/std/thread.cove lib/std/thread/raw.cove` sums to at most 190; step 2's command.

6. **Format and look at the machine code.** Run `build/release/cove fmt` on the two new files. Then a scratch project with `void put(atomic int *p, int v) { thread::store(p, v, thread::RELEASE); }` and `int get(const atomic int *p) { return thread::load(p, thread::ACQUIRE); }`, built with `--release`; `objdump -d` of its executable shows each function as one `mov` and a `ret` on x86-64, with no branch on the order. Check: as stated.

7. **Create `tests/std/source/thread_test.cove`** with one `[[test]]` per row of `## Expected Behaviour` marked unit-testable. A test file has no license header. Each task is a small struct with `impl thread::Task for …`. Every check runs on the main thread after `join`, so a failure prints at the test's own line. Keep each test short: four threads of 10,000 steps at most, so it ends in well under a second under QEMU. The table-driven tests loop over `Order orders[] = { thread::RELAXED, thread::ACQUIRE, thread::RELEASE, thread::ACQ_REL, thread::SEQ_CST };`. Check: in `tests/std`, `build/release/cove test --filter thread -Werror` passes, then `--release` too; then `build/release/cove fmt` on the file.

8. **Thread facts in `std::mem`'s doc comments.** In [lib/std/mem.cove:237](lib/std/mem.cove#L237), `heap`'s doc comment gains: "Any thread may call it at any time, as it may call `malloc`." In [lib/std/mem/arena.cove:67](lib/std/mem/arena.cove#L67), `Arena`'s gains: "One thread at a time uses an `Arena`; it takes no lock." Check: `grep -n "Any thread may call it" lib/std/mem.cove` gives one line.

9. **Write the API reference.** `make PROFILE=release api-docs`. Check: `docs/api/std/thread.md` and `docs/api/std/thread/raw.md` exist, and `git status docs/api` lists them with the changed `mem` pages.

10. **Benchmark: `bench/compare/source/thread_test.cove`** (new, license header, shaped as `os_test.cove`), with `import std::thread;` and `import c "pthread.h";`. Three works, each a std loop and a C loop in this file, and a `[[bench]]` that measures std against each contender, plus a `[[test]]` that runs every loop at n 1 and 3 and checks `harness::inputs.result == n`:
    - `"Mutex lock and unlock"`: n times lock, add 1 to a counter, unlock, in one thread; result: the counter. Contenders: `pthread_mutex_lock` (C), `std::mutex` (C++), `std::sync::Mutex<u64>` (Rust), `std.Io.Mutex` (Zig).
    - `"Mutex, 4 threads"`: four threads share n steps (n / 4 each, the first n % 4 one more), each step the lock, add and unlock of one counter; result: the counter. Contenders: the same mutexes with `pthread_create` (C), `std::thread` (C++), `std::thread::scope` (Rust), `std.Thread.spawn` (Zig).
    - `"spawn and join"`: n times spawn a thread whose work adds 1 to a counter, then join it; result: the counter. Contenders: `pthread_create` and `pthread_join` (C), `std::thread` and `join` (C++), `std::thread::spawn` and `join` (Rust), `std.Thread.spawn` and `join` (Zig).
    Declare the C++, Rust and Zig loops in [bench/compare/source/foreign.h](bench/compare/source/foreign.h) beside `cxx_fork_execv` (line 181), `rust_command_status` (244) and `zig_spawn_wait` (296); write them in [bench/compare/cxx/compare.cpp](bench/compare/cxx/compare.cpp) (after `cxx_fork_execv`, line 1214), [bench/compare/rust/src/lib.rs](bench/compare/rust/src/lib.rs) (after `rust_command_status`, line 1541) and [bench/compare/zig/compare.zig](bench/compare/zig/compare.zig) (after `zig_spawn_wait`, line 1353). Zig 0.17.1's mutex is `std.Io.Mutex` (`lib/std/Io.zig`, `pub const Mutex`), locked by `lockUncancelable(io)` and released by `unlock(io)`, with the `io` of a `std.Io.Threaded` that the loop makes by `std.Io.Threaded.init(std.heap.c_allocator, .{})` and ends with `deinit()`. Check: in `bench/compare`, `cove test --filter thread` passes (the same-answer test).

11. **Run the comparison and record it.** Run `make PROFILE=release bench-compare` alone on the machine, as [docs/performance.md:28](docs/performance.md#L28) shows. Copy the twelve thread rows of each table into [docs/performance/results.md](docs/performance/results.md), and add a header line beside the `os::run` one (line 4): "The `Mutex` and `spawn and join` rows come from a later run of their own, on <date>, with the same machine and tools." Add the contenders to the libstdc++, Rust std and Zig std rows of [docs/performance/contenders.md](docs/performance/contenders.md) and a row for glibc's `pthread_mutex_lock` and `pthread_create`. Where std is slower than a contender beyond both spreads, such as against a futex mutex of Rust's or Zig's, add a line to [docs/performance/limits.md](docs/performance/limits.md) naming the cause: glibc's mutex is a call into the C library, and a futex mutex of std's own is Linux-only, later work. Check: `grep -c "Mutex lock and unlock" docs/performance/results.md` is at least 8.

12. **Guide page `docs/std/thread.md`** (new), shaped as [docs/std/time.md](docs/std/time.md): `# std::thread`, the back link, a paragraph naming what the module is and that it calls `threads.h` and `stdatomic.h` and passes on none of their names, a link to the reference, and a whole-file example `// counter.cove` (four tasks adding to one `long` under a `Mutex` and to an `atomic long` with `fetch_add` at `RELAXED`, then printing both). Sections: `## Threads` (`Task`, `spawn`, the task's lifetime, what `join` makes visible, `detach`, results in the task's fields, `thread_local` for per-thread data, why a failed spawn is `UNKNOWN`); `## Mutexes` (`init` in place, `lock` with `defer unlock`, `try_lock`, no copies, `destroy`); `## Condition variables` (the wait loop as a code fragment, `signal`, `broadcast`); `## Atomics` (the `atomic` keyword's sequentially consistent operators, the functions for other orders, the order table of Architecture Decisions, `compare_exchange`'s two results, the address of an `atomic` object only, lock-free types only); `## Threads and the rest of std` (a link to the new rule of step 13); `## Raw C names` (`std::thread::raw`); `## Limits` (no timed waits, thread names, stack sizes, read-write locks, `call_once` or thread-specific storage: `std::thread::raw` has the C names; ThreadSanitizer cannot follow `threads.h` (the ssot gap); every `cove` block other than `counter.cove` is a fragment). Check: `make test ONLY='docs/std/thread.md'` passes.

13. **`docs/std/README.md`.** After the `std::time` line ([docs/std/README.md:24](docs/std/README.md#L24)) add: "- [`std::thread`](thread.md), threads, mutexes, condition variables and atomic operations with explicit memory orders, over C's `threads.h` and `stdatomic.h`." After the Allocators rule (line 88 to 91) add a rule: "- Threads: std's types lock nothing. A value that one thread changes while another reads or changes it needs a [`thread::Mutex`](thread.md) or atomic operations; a value only read may be shared. `mem::heap` may be called from any thread, as `malloc` may; an `Arena`, a container, a `String` and a `Builder` belong to one thread at a time. `error::message`'s text is per thread, and `std::io`'s streams lock as C's do." Check: `grep -n "std's types lock nothing" docs/std/README.md`.

14. **`mkdocs.yml`.** Add `- std/thread.md` after `- std/time.md` (line 176) and `- rationale/threads.md` after `- rationale/processes.md` (line 137). Check: `make docs` passes with `--strict`.

15. **Rationale page `docs/rationale/threads.md`** (new), shaped as [docs/rationale/processes.md](docs/rationale/processes.md): `**Why.**` (a facade over `threads.h`, the typed spawn by a trait, initialization in place, debug asserts for misuse, atomics as functions on the language's types with the order parts), `**Cost.**` (the table of `## Public API` in prose, and the benchmark's results with a link to [Results](../performance/results.md)), `**Not chosen.**` (the alternatives in this plan's footnotes: a spawn by function pointer, an `Atomic<T>` type, a mutex that guards data, an `Error` from `lock`, a required failure order, a futex mutex of std's own, timed waits on the wall clock). Add `    - [Threads](rationale/threads.md)` after [docs/rationale.md:73](docs/rationale.md#L73), and `- \`std::thread\`: threads, mutexes, condition variables and atomics.` after [docs/rationale/the-standard-library.md:13](docs/rationale/the-standard-library.md#L13). Check: `make test ONLY='docs/rationale/threads.md'`.

16. **Other documents that name the module or the atomics.**
    - [README.md:101](README.md#L101): add `` `std::thread` `` after `` `std::time` ``.
    - [docs/from-c.md](docs/from-c.md), the table of `## C patterns and their Cove form`, after the `nanosleep` row (line 213): `| \`pthread_create\` or \`thrd_create\` with a \`void *\` argument | \`thread::Thread t, thread::Error e = thread::spawn(&task);\` with \`impl thread::Task for Job\`, then \`t.join()\`, with \`import std::thread;\` | [Threads](rationale/threads.md) |` and `| \`atomic_load_explicit(&n, memory_order_acquire)\` | \`thread::load(&n, thread::ACQUIRE)\`, with \`import std::thread;\` | [Threads](rationale/threads.md) |`.
    - [docs/spec/7-1-supported-c.md:117](docs/spec/7-1-supported-c.md#L117): "another memory order is a call of the `_explicit` functions of `stdatomic.h`" becomes "another memory order is a call of `std::thread`'s functions, such as `thread::load(&n, thread::ACQUIRE)` ([std::thread](../std/thread.md)), or of the `_explicit` functions of `stdatomic.h`".
    - [docs/rationale/supported-c.md:60](docs/rationale/supported-c.md#L60): "explicit orders belong to std's planned atomics over `stdatomic.h`" becomes "explicit orders are `std::thread`'s functions, such as `thread::load(&n, thread::ACQUIRE)`".
    Check: `grep -rn "planned atomics" docs/` prints nothing.

17. **The ssot.** Create `.agents/ssot/std-thread.md` ("# Threads"), shaped as [.agents/ssot/std-os.md](.agents/ssot/std-os.md): a summary line; `## Decisions` (the roadmap row and its build-or-bind, the principles the brief lists, and the 2026-12-18 decision on explicit orders, each with its date); `## Plan choices` (from plan `std-thread`, not the user's: every decision of this plan's Architecture Decisions in one sentence each, and the benchmark's works); `## Known gaps` (ThreadSanitizer, in LLVM 20, intercepts `pthread_create`, `pthread_mutex_lock` and `pthread_cond_wait` but not `thrd_create`, `mtx_lock` or `cnd_wait`, so a program using `std::thread` crashes under it; a failed spawn or `init` reports `UNKNOWN`, as `threads.h` gives no cause; `fetch_and`, `fetch_or` and `fetch_xor` of a type C rejects are the C compiler's error inside std's body; no timed waits, since `cnd_timedwait` takes a `TIME_UTC` time and `std::time` has only the monotonic clock). Add an index line after `Time` ([.agents/ssot/README.md:42](.agents/ssot/README.md#L42)): "- [Threads](std-thread.md): `std::thread`, a facade over `threads.h`; `spawn` of a `T: Task`; `Mutex` and `Condition` initialized in place; misuse asserted in debug builds; failures `OUT_OF_MEMORY` or `UNKNOWN`; atomics as `load` to `fence` over the `atomic` types with an `Order`, each operation using its part of the order; raw names in `std::thread::raw`." In [.agents/ssot/supported-c.md:47](.agents/ssot/supported-c.md#L47), append: "Plan `std-thread` gave them functions instead, `thread::load` to `thread::fence` ([std-thread.md](std-thread.md))." Check: `grep -n "std-thread.md" .agents/ssot/README.md`.

18. **ROADMAP.md.** In the opening paragraph's list ([ROADMAP.md:5](ROADMAP.md#L5)) add "`std::thread` (threads, mutexes, condition variables and atomics)" after `std::time`'s entry. In the Status table's tier 2 row (line 22) drop `` `std::thread` `` from "What is left". The tier 2 row (line 110) becomes `| \`std::thread\` | Done | Threads, mutexes, condition variables, atomics over \`threads.h\` and \`stdatomic.h\`. In place (\`plans/implemented/std-thread.md\`): \`spawn\` of a \`Task\`, \`Thread\`, \`Mutex\`, \`Condition\`, and \`load\` to \`fence\` over the \`atomic\` types with an \`Order\`; the raw names in \`std::thread::raw\`. | Build |`. Check: `grep -n "std::thread" ROADMAP.md`.

19. **Targeted checks, then one full run.** `make PROFILE=release`, then `make test ONLY='std* fmt/std api-docs api/examples project/test_vscode docs/std/thread.md docs/std/README.md docs/rationale/threads.md docs/from-c.md site tools'`, which includes std's target runs under QEMU. Then one `make test`. Nothing under `src/` changes, so no `make test-checked`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/thread.cove` |
| Create | `lib/std/thread/raw.cove` |
| Create | `tests/std/source/thread_test.cove` |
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

All unit-testable in `tests/std/source/thread_test.cove` unless marked manual.

1. **Spawn and join.** A task whose `run()` sets its field `answer` to 42: after `spawn` succeeds and `join` returns, `answer` is 42.
2. **Shared counter under a mutex.** Four tasks share one `long` and one initialized `Mutex`; each adds 1 ten thousand times, locking and unlocking around each add: after the four joins the counter is 40,000.
3. **Atomic counter.** Four tasks each call `thread::fetch_add(&n, 1, thread::RELAXED)` on one `atomic int` ten thousand times: 40,000 after the joins.
4. **`try_lock`.** With the main thread holding the lock, a task's `try_lock()` returns false; after the main thread unlocks, a second task's returns true (and it unlocks).
5. **Condition handoff.** A task locks, waits on the `Condition` in a loop until a shared `ready` is true, notes `woke = true` and unlocks. The main thread sets `ready` under the lock and calls `signal()`. After `join`, `woke` is true.
6. **Broadcast.** Three tasks wait as in 5 for `go`; the main thread sets `go` under the lock and calls `broadcast()`; all three joins return and all three note `woke`.
7. **Detach.** A task in static storage sets an `atomic int` flag with `thread::store(&flag, 1, thread::RELEASE)`; the main thread detaches it and polls `thread::load(&flag, thread::ACQUIRE)` with `time::sleep(time::MILLISECOND)` for up to 5 seconds: the flag becomes 1.
8. **Message passing.** A task writes 99 to a plain `int` and then stores 1 to an `atomic int` at `RELEASE`; the main thread loads the flag at `ACQUIRE` until 1, then reads 99. (This checks the values, not the ordering, which no test can observe.)
9. **Values under every order** (table-driven over the five orders, on an `atomic int` set to 5 before each):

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
10. **Other types.** On an `atomic uint64_t` set to `UINT64_MAX`, `fetch_add(&u, 1, SEQ_CST)` returns `UINT64_MAX` and leaves 0. On an `atomic(Node *)` holding null, `compare_exchange(&p, nullptr, &node, ACQ_REL)` returns null and true and leaves `&node`; `exchange(&p, nullptr, RELAXED)` returns `&node`. On an `atomic float` set to 1.5, `fetch_add(&f, 2.0f, RELAXED)` returns 1.5 and leaves 3.5.
11. **Order parts** (table-driven, the decision table's columns):

    | `order` | `_acquire_part(order)` | `_release_part(order)` |
    | --- | --- | --- |
    | `RELAXED` | `RELAXED` | `RELAXED` |
    | `ACQUIRE` | `ACQUIRE` | `RELAXED` |
    | `RELEASE` | `RELAXED` | `RELEASE` |
    | `ACQ_REL` | `ACQUIRE` | `RELEASE` |
    | `SEQ_CST` | `SEQ_CST` | `SEQ_CST` |

12. **Error mapping.** `_error_from(thrd_success)` has not failed; `_error_from(thrd_nomem)` is `{ OUT_OF_MEMORY, STD }`; `_error_from(thrd_error)`, `_error_from(thrd_busy)` and `_error_from(thrd_timedout)` are `{ UNKNOWN, STD }`. The test imports `std::thread::raw` for the constants.
13. **Initialization.** `Mutex::init` and `Condition::init` of zero-initialized structs succeed, and `destroy` after them returns.
14. **A pointer to `fetch_add`.** `thread::fetch_add(&p, q, thread::RELAXED)` with `atomic(Node *) p` is Cove's error `'struct Node *' does not satisfy the bound 'Add' of type parameter 'T' of 'fetch_add' (spec 8.7)`, at the call. Manual: a scratch file and `cove check` (generic bounds already have their tests).
15. **A failed spawn** returns `{}` and `OUT_OF_MEMORY` or `UNKNOWN`. Manual and review only: no test can make `thrd_create` fail reliably without changing the user's process limits; row 12 covers the mapping.
16. **Inlined orders.** Step 6's machine-code check. Manual.

---

## Verification

- Size: `grep -cvE '^\s*(//.*|/\*\*.*|\*.*|\*/)?$' lib/std/thread.cove lib/std/thread/raw.cove` sums to at most 190.
- Doc layouts: `python3 tools/docs/gen_api.py --doc-format build/release/cove std::thread std::thread::raw std::mem std::mem::arena` prints no fault.
- Tests: in `tests/std`, `build/release/cove test --filter thread -Werror` and the same with `--release`; then step 19's `make test ONLY=…`, which runs std's tests in debug, release, release with asserts, under UBSan and in the target runs (wider instruction sets, `COVE_STD_NO_RUNTIME_SIMD`, AArch64 and RISC-V 64 under QEMU), and the doc-comment check of `test_vscode.sh`.
- Formatting: `fmt/std` passes.
- Docs: `make docs` passes; `make test ONLY='docs/std/thread.md'` compiles `counter.cove`.
- Machine code: step 6.
- Benchmark: `cove test --filter thread` in `bench/compare`, then step 11's run.
- Greps: `grep -rn "planned atomics" docs/` prints nothing; `grep -n "std::thread" ROADMAP.md README.md docs/std/README.md mkdocs.yml` shows each new line.
- Last: one full `make test`.

---

## Documentation Impact

- New top-level module: `docs/std/thread.md`, its index line in `docs/std/README.md`, its `nav` entry in `mkdocs.yml`, and `docs/api/` by `make api-docs` (steps 9 and 12 to 14).
- A rule shared by every module, threads, in `docs/std/README.md`'s `## Rules for every module` (step 13); `docs/std/mem.md` already says one thread uses an arena at a time (line 134) and needs no change.
- Rationale: `docs/rationale/threads.md` with its index line and `nav` entry, and the module list of `docs/rationale/the-standard-library.md` (step 15).
- The C-patterns table of `docs/from-c.md`, the README's feature list, spec 7.1's sentence on memory orders and `docs/rationale/supported-c.md`'s "planned atomics" (step 16).
- The tour and `docs/conventions.md` need no change: neither covers threads.
- The ssot area and the roadmap row (steps 17 and 18).

---

## Potential Challenges

- **A test that hangs** in a condition wait blocks until cove's timeout (10 s, 60 s under QEMU): every waiter loops on a flag set under the lock before the signal, so a lost signal cannot hang it.
- **The release run's unused results**: `NDEBUG` removes each `assert`, so the result variable is `[[maybe_unused]]`, as in `## Internal Structure`; without it the strict flags fail the release build (seen while drafting).
- **A generic that calls a `static` function** is an error (spec 8.4), so `_run_task`, `_error_from` and the order helpers are exported `_` names, not `static` (seen while drafting).
- **A plain `int *` passed where `atomic T *` is wanted** gets the C compiler's incompatible-pointer warning at the call, an error under `-Werror`, as for a non-generic function; the guide says to pass the address of an `atomic` object.
- **The four-thread benchmark is noisy** on a loaded machine: run step 11 alone, as every comparison run is.
- **Zig 0.17.1's mutex takes an `Io`**: use `std.Io.Threaded.init`, not `global_single_threaded`, whose comment says it supports no concurrency.

---

## Critical Files

- [lib/std/os.cove](lib/std/os.cove): the precedent for structure, `Child`'s private field, the `Error` returns and the export line.
- [lib/std/text/simdutf/raw.cove](lib/std/text/simdutf/raw.cove) and [lib/std/text/simdutf.cove:36](lib/std/text/simdutf.cove#L36): the raw module and its import.
- [lib/std/sort.cove:547](lib/std/sort.cove#L547): a generic std function with its doc layout.
- [lib/std/error.cove:47](lib/std/error.cove#L47): the `STD` codes `OUT_OF_MEMORY` and `UNKNOWN`.
- [lib/std/mem/arena.cove](lib/std/mem/arena.cove): `assert` in std and its import.
- [docs/conventions.md](docs/conventions.md), sections Doc comments and Libraries shipped with Cove.
- [docs/std/README.md](docs/std/README.md): the rules for every module.
- [docs/spec/8-generics.md](docs/spec/8-generics.md): bounds (8.7), copies and their static rule (8.4, 8.5).
- [bench/compare/source/os_test.cove](bench/compare/source/os_test.cove) and [bench/CLAUDE.md](bench/CLAUDE.md): the benchmark's shape.
- [.agents/ssot/std-os.md](.agents/ssot/std-os.md), [.agents/ssot/errors.md](.agents/ssot/errors.md), [.agents/ssot/supported-c.md](.agents/ssot/supported-c.md).

---

## Non-Goals

- **Timed waits** (`mtx_timedlock`, `cnd_timedwait`): `threads.h` takes a `TIME_UTC` time, which a change of the date steps, and `std::time` has only the monotonic clock; the raw names stay reachable.
- **Thread names, stack sizes, read-write locks, `call_once`, thread-specific storage, `yield` and `sleep`**: not in the roadmap row; `std::thread::raw` has `threads.h`'s, `thread_local` gives per-thread data, and `time::sleep` sleeps.
- **A ThreadSanitizer run** in `make test`: it cannot follow `threads.h` (the ssot gap); see the report's question.
- **A mutex of std's own over futexes**: Linux-only, and the roadmap puts Linux-only facilities after POSIX.
- **`atomic`'s hover text in `src/lex/words.h`** keeps naming `stdatomic.h`'s `_explicit` functions, which stays true; it can name `std::thread` when the compiler next changes there.
- **Atomic operations on types that are not lock-free**: they need libatomic, which Cove does not link.

---

## Addendum: threads.h on glibc 2.39 and clang 20

Checked while drafting, for the report's question on pthreads:

- glibc 2.39 has `threads.h`, and clang 20 has `stdatomic.h`; a Cove program using both compiles clean under std's strict flags and runs, in debug and release.
- ThreadSanitizer (`libclang_rt.tsan-x86_64.a` of LLVM 20) intercepts `pthread_create`, `pthread_mutex_lock` and `pthread_cond_wait` and none of `thrd_create`, `mtx_lock` or `cnd_wait`. A Cove program that starts threads with `thrd_create` dies under it with a SEGV in the new thread. The same program over `pthread_create` and `pthread_mutex_lock` runs, and TSan reports a planted race at its Cove line (`main.cove:23 in main__race`).
- glibc's `thrd_create` returns `thrd_error` for every `pthread_create` failure but `ENOMEM`, `EBUSY` and `ETIMEDOUT`; the usual failure, `EAGAIN` for the thread limit or a stack that cannot be mapped, becomes `thrd_error`.
- `cnd_timedwait` and `mtx_timedlock` take a `TIME_UTC` deadline. POSIX.1-2024's `pthread_cond_clockwait` takes `CLOCK_MONOTONIC`; glibc 2.39 declares it only under `_GNU_SOURCE`, so std would declare it itself, as `std::os` declares `environ`.
- Over pthreads the API of this plan stays the same. What changes: `raw.cove` imports `pthread.h` in place of `threads.h`, each C call is its `pthread_` counterpart, `_error_from` becomes errno's `(Error){ result, error::ERRNO }`, and `make test` gains a ThreadSanitizer copy of std's thread tests beside `std-ubsan` ([tests/run.sh:1061](tests/run.sh#L1061)).

---

## Notes

[^threads-h]: The brief fixes the row as "over `threads.h` and `stdatomic.h`". The drafting found three ways in which `threads.h` loses information that pthreads keep: ThreadSanitizer cannot follow it, its errors lose their cause, and its timed calls take the wall clock. The evidence is in `## Addendum: threads.h on glibc 2.39 and clang 20`. Since the user's decision binds this plan, it goes to the user as a question rather than into the body.

[^raw-placement]: `std::libc`'s topics give every C name Cove's own text, checked by `tests/project/test_vscode.sh` over `import std::libc`, and the user chose the twelve topics of the umbrella (2026-11-18, 2026-12-15; `.agents/ssot/c-standard-library.md`). Topics `std::libc::threads` and `std::libc::stdatomic` would add about 125 names of doc text (40 of `threads.h`; 40 macros, 38 typedefs and the `memory_order` enum of `stdatomic.h`), `Returns:` sample arguments for `stdatomic.h`'s generic macros in the label check, whose result type is the object's value type and which the check's labels cannot yet express, and a change to the user's umbrella. A raw submodule follows the simdutf binding's precedent and leaves `std::libc` as decided. Which one the user wants is a question in the report.

[^typed-spawn]: A spawn of `int (*run)(T *)` with a `T *` argument cannot reach the thread without either allocating a record of the two, which principle 5 forbids without an allocator, or calling `run` through a pointer converted to `int (*)(void *)`, which C leaves undefined and UBSan's `-fsanitize=function` reports in C since clang 17. A trait bound gives the C compiler one `_run_task<T>` per task type, whose body calls `run()` directly. Prototyped while drafting across three modules (a raw module, a facade and a program), in debug and release under std's strict flags. The function pointer form of `inline` parameters (spec 8.1) does not help: it specializes `spawn`, not the function `thrd_create` calls.

[^no-result]: C's thread result is an `int` and Rust's `JoinHandle<T>` returns a value; a `Task` already holds the thread's state, so a field carries a result of any type and `join` needs no return value. A program that wants the `int` uses `std::thread::raw`.

[^asserts]: Rust's `std` over pthreads checks `pthread_mutex_lock` and `pthread_mutex_unlock` with `debug_assert_eq!(r, 0)`. glibc's mutex of `mtx_plain` returns 0 from lock and unlock on an initialized mutex, and its `pthread_cond_wait`, `signal` and `broadcast` always return 0; POSIX's errors for `pthread_join` and `pthread_detach` are `EDEADLK`, `EINVAL` and `ESRCH`, each a misuse. An `Error` return would make every caller test a result that cannot fail in a correct program. Aborting in release too would cost a test and a call per lock for nothing glibc reports.

[^thrd-errors]: Reading `errno` after a failed `thrd_create` would be a guess: `pthread_create` returns its error and leaves `errno` unspecified. `UNKNOWN` exists for exactly this, a failure whose reason is not known.

[^in-place]: POSIX: "Only mutex itself may be used for performing synchronization. The result of referring to copies of mutex in calls to `pthread_mutex_lock()` … is undefined." A `static (Mutex, Error) make()` returning the value would copy it after initialization. A zero value that works without `init` holds on glibc and musl, whose initializers are all zeros, but C23 does not promise it.

[^no-wrapper]: An `Atomic<T>` struct, the example name in `.agents/ssot/supported-c.md`'s plan choices, would be a second spelling of the language's `atomic T`, with its own methods beside the operators the keyword already gives. Functions over `atomic T *` add the orders and nothing else; inference reads `T` from `atomic int *` (checked while drafting). The brief's proposal said to decide by what is simplest.

[^order-parts]: C leaves a load at `release` or `acq_rel`, a store at `acquire` or `acq_rel`, and a compare-exchange failure at `release` or `acq_rel` undefined. With the order a parameter of an inline copy, clang does not see a constant when checking it, and its code for a non-constant order maps an invalid one to relaxed, silently. Taking the applicable part makes every call defined and documented, and matches the rule C++ uses to derive the failure order of its one-order `compare_exchange_strong`. A separate failure order, as C's `_explicit` takes, was not chosen: it adds a parameter whose invalid values are undefined, for the rare case where the failure order is stronger than the success's part, which `std::thread::raw` still covers.

[^bench-scope]: Every contender's atomic `fetch_add` on x86-64 is `lock xadd`, so a work would measure the processor. The mutex works compare glibc's mutex, which C++'s `std::mutex` also calls, with Rust's and Zig's futex mutexes, whose lock is inlined; the spawn work compares thread starts. A condition variable ping-pong mostly measures the kernel's context switch, and was left out.
