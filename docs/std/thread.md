# std::thread

[The standard library](README.md)

`std::thread` is threads and their synchronization: `spawn` starts a thread that runs a `Task`, a `Mutex` locks, a
`Condition` waits for a signal, and `load` to `fence` are atomic operations with an explicit memory order. It starts
threads with POSIX's `pthread.h`, locks and waits with Linux's `futex` system call, and does its atomics with C's
`stdatomic.h`, passing on none of their names.
[The `std::thread` reference](../api/std/thread.md) gives each declaration with its cost.

```cove
// counter.cove
import std::io;
import std::thread;

struct Totals {
    thread::Mutex lock;     // guards `locked`
    long locked;            // added to under the lock
    atomic long counted;    // added to by fetch_add
}

struct Worker {
    Totals *totals;
}

impl thread::Task for Worker {
    void run() {
        for (int i = 0; i < 1000; i++) {
            self.totals.lock.lock();
            defer self.totals.lock.unlock();
            self.totals.locked++;
            (void)thread::fetch_add(&self.totals.counted, 1, thread::RELAXED);    // the total is read after the joins
        }
    }
}

int main() {
    Totals totals = {};
    Worker workers[4] = {};
    thread::Thread threads[4] = {};

    if (totals.lock.init().failed()) {
        return 1;
    }

    for (size_t i = 0; i < 4; i++) {
        workers[i] = (Worker){ &totals };
        thread::Error e = {};
        threads[i], e = thread::spawn(&workers[i]);

        if (e.failed()) {
            return 1;
        }
    }

    for (size_t i = 0; i < 4; i++) {
        threads[i].join();
    }

    totals.lock.destroy();
    io::printf("%ld under the lock, %ld by fetch_add\n", totals.locked, (long)totals.counted);

    return 0;
}
```

## Threads

A thread's work is a type that implements `thread::Task`, whose `run` the new thread calls once. The task holds the
thread's input in its fields and leaves its results there too.

- `thread::spawn(&task)` starts the thread and returns a `Thread` and an `Error`. The task's type picks the function
  the thread starts in, so `spawn` allocates nothing.
- The task must stay valid until `join` returns. No other thread writes it meanwhile.
- `t.join()` waits until the thread ends. Everything the thread wrote is then visible, so the spawning thread reads
  the task's results after it.
- `t.detach()` lets the thread end on its own. A detached thread's task must outlive the thread, as a task in static
  storage does. Join a thread once or detach it once, never both.
- A `thread_local` variable has one copy per thread, for data each thread keeps to itself.

`spawn` fails when the system cannot start another thread. Its `Error` then holds `pthread_create`'s error number:
`EAGAIN` when the system lacks the resources or a limit on threads is reached.

## Mutexes

A `Mutex` is a lock that one thread holds at a time, in 4 bytes. `lock` is one inlined compare-and-swap when the mutex
is free, and sleeps in the kernel while another thread holds it.

- The zero value, `{}`, is unlocked and ready. `m.init()` makes a mutex unlocked again; it is optional and never
  fails.
- `m.lock()` waits for the lock and takes it. Pair it with `defer m.unlock();`, so every way out of the block releases
  it.
- `m.try_lock()` takes the lock only if it is free, and says whether it did.
- `m.unlock()` releases it. Only the thread that locked it unlocks it, and a thread that locks it twice deadlocks.
- `m.destroy()` ends it once no thread uses it.

Never copy or move a `Mutex` while a thread uses it. Keep it in the struct it guards, or in static storage, and pass a
pointer. Debug builds assert an unlock of an unlocked mutex and a destroy of a held one.

## Condition variables

A `Condition` lets threads wait, holding a `Mutex`, until another thread signals it. It is 8 bytes, and a signal or
broadcast with no waiter makes no system call. `init` works as a `Mutex`'s does. `destroy` waits until every thread
that a signal or broadcast woke has left the condition, as glibc's does, so call it once no thread sleeps on it and
before the condition's memory is freed, reused or goes out of scope. A wait may end without a signal, so a waiter tests
its own condition in a loop:

```cove
gate.lock.lock();

while (!gate.open) {
    gate.opened.wait(&gate.lock);
}

gate.lock.unlock();
```

The thread that opens the gate sets `open` under the lock, then calls `gate.opened.signal()`, which wakes one waiter,
or `broadcast()`, which wakes them all.

`wait_for(&lock, timeout)` waits as `wait` does, for at most `timeout`, on the monotonic clock: a change of the date
does not stretch or cut it. It returns false once the timeout has passed. To wait up to a total time over a loop,
pass the time left on each round:

```cove
time::Instant start = time::Instant::now();

gate.lock.lock();

while (!gate.open && start.elapsed() < budget) {
    (void)gate.opened.wait_for(&gate.lock, budget - start.elapsed());    // the loop tests the time itself
}

gate.lock.unlock();
```

## Atomics

An operator on an `atomic` object is already atomic and sequentially consistent (spec 7.1): `n++` on an `atomic int`
needs no function. `std::thread`'s functions name another order: `thread::load(&n, thread::ACQUIRE)`,
`thread::fetch_add(&n, 1, thread::RELAXED)`, and `store`, `exchange`, `compare_exchange`, `compare_exchange_weak`,
`fetch_sub`, `fetch_and`, `fetch_or`, `fetch_xor` and `fence`. Each compiles to the C operation, which is one
instruction or a short loop of them.

Every operation takes all five orders. Each uses the part of the order that applies to it:

| `Order` | `load`, and `compare_exchange`'s failure | `store` | `exchange`, `fetch_*`, `compare_exchange`'s success, `fence` |
| --- | --- | --- | --- |
| `RELAXED` | relaxed | relaxed | relaxed |
| `ACQUIRE` | acquire | relaxed | acquire |
| `RELEASE` | relaxed | release | release |
| `ACQ_REL` | acquire | release | acquire and release |
| `SEQ_CST` | sequentially consistent | sequentially consistent | sequentially consistent |

`compare_exchange(&n, expected, desired, order)` returns two values: the value it found, and whether it wrote
`desired`. The weak form may fail while the value equals `expected`, so it belongs in a loop.

Pass the address of an `atomic` object. A plain `int *` gets the C compiler's warning, an error under `-Werror`. The
type must be lock-free, as every integer of at most 64 bits, pointer, `float` and `double` is on x86-64 and AArch64:
a larger type, `int128_t` among them, needs libatomic, which Cove does not link. `fetch_add` and `fetch_sub` take a
type with `+` and `-`; `fetch_and`, `fetch_or` and `fetch_xor` take an integer type.

## Finding data races

ThreadSanitizer finds data races: two threads touching one object, at least one writing, with nothing ordering them.
Build with `--cflag -fsanitize=thread`, or put it in both `cflags` and `ldflags` to use it in every build:

```toml
[build]
cflags = ["-fsanitize=thread"]
ldflags = ["-fsanitize=thread"]
```

It follows `std::thread`'s threads, since they are pthreads', and its atomics, which are C's. A build with it gets
glibc's mutex in place of the futex mutex, which TSan intercepts, so it also reports a lock-order inversion (a potential
deadlock) and an unlock by a thread that does not hold the lock. A `Condition` is the same in both builds: it waits
through the mutex's own unlock and lock. A race prints its report with the `.cove` lines of both accesses, and a test
that raced fails at its end ([Testing](../build/testing.md#testing)).

## Threads and the rest of std

std's types lock nothing. The rule for sharing them across threads is one of
[the rules for every module](README.md#rules-for-every-module).

## Raw C names

[`std::thread::raw`](../api/std/thread/raw.md) passes on every name of `pthread.h` and `stdatomic.h`, for what
`std::thread` leaves out, such as a thread's stack size.

## Limits

- A mutex has no timed lock, and `wait_for` takes a timeout, not a deadline.
- There are no thread names, stack sizes, read-write locks, `pthread_once` or thread-specific keys:
  `std::thread::raw` has their C names.
- The atomics cover lock-free types only.
- `Mutex` and `Condition` need Linux, whose `futex` call they sleep and wake through, and work within one process.
- Every `cove` block on this page but `counter.cove` is a fragment.
