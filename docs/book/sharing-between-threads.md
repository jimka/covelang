# Sharing between threads

Two threads can use the same variable, but they must take turns. If they don't, the program goes wrong in a way that is easy to miss. This one counts the visitors of a museum with two doors. Each door has a thread, and 100,000 people come in through each:

```cove
// doors.cove
import std::error { Error };
import std::io;
import std::thread;

struct Museum {
    int visitors;
}

struct Door {
    Museum *museum;
}

impl thread::Task for Door {
    void run() {
        for (int i = 0; i < 100000; i++) {
            self.museum.visitors++;
        }
    }
}

int main() {
    Museum museum = {};
    Door north = { .museum = &museum };
    Door south = { .museum = &museum };

    thread::Thread helper, Error e = thread::spawn(&north);

    if (e.failed()) {
        return 1;
    }

    south.run();
    helper.join();
    io::printf("%d visitors\n", museum.visitors);

    return 0;
}
```

It should print 200000. Here are three runs:

```text
$ cove run doors.cove
167398 visitors
$ cove run doors.cove
162038 visitors
$ cove run doors.cove
184405 visitors
```

## Where the visitors went

`visitors++` looks like one step, but it is three: read the number, add 1, write it back. The threads can do them at the same moment:

```text
north                 south                 visitors
reads 41                                    41
                      reads 41              41
writes 42                                   42
                      writes 42             42
```

Two people came in, and the number went up by one.

This is a **data race**: two threads use the same variable at the same time, and at least one of them changes it. Cove doesn't warn about it. The result depends on which thread is quicker, so a program with a race may work for a year before it fails. With `--cflag -O2`, this one printed 200000 each time.

Threads that only read a value can share it freely.

## Taking turns

A **mutex** is a lock that one thread holds at a time. The name is short for "mutual exclusion". This version has one:

```cove
// safe_doors.cove
import std::error { Error };
import std::io;
import std::thread;

struct Museum {
    thread::Mutex lock;    // guards visitors
    int visitors;
}

impl Museum {
    void enter() {
        self.lock.lock();
        defer self.lock.unlock();
        self.visitors++;
    }
}

struct Door {
    Museum *museum;
}

impl thread::Task for Door {
    void run() {
        for (int i = 0; i < 100000; i++) {
            self.museum.enter();
        }
    }
}

int main() {
    Museum museum = {};
    Door north = { .museum = &museum };
    Door south = { .museum = &museum };

    thread::Thread helper, Error e = thread::spawn(&north);

    if (e.failed()) {
        return 1;
    }

    south.run();
    helper.join();
    io::printf("%d visitors\n", museum.visitors);

    return 0;
}
```

```console
$ cove run safe_doors.cove
200000 visitors
```

`lock()` takes the lock. If the other thread has it, `lock()` waits until it is free. `unlock()` gives it back. So the three steps of one thread are done before the other can begin.

`{}` makes a mutex that is free. `defer` gives the lock back whichever way the function ends. A lock that is never given back stops every thread that waits for it.

Nothing ties the lock to `visitors`. Cove doesn't complain if you forget to take it. Three habits help:

- Keep the mutex in the same struct as what it guards, and say so in a comment.
- Change the fields only in methods that take the lock, and pass a pointer to the struct, never a copy.
- Hold it for as short a time as you can, since the others wait. And never call `lock()` again while you hold it, as you would wait for yourself.

After `join`, `main` is the only thread left, so it can read `visitors` without the lock.

## Finding a race

A tool called **ThreadSanitizer** finds races, as AddressSanitizer finds memory mistakes:

```text
$ cove run --cflag -fsanitize=thread doors.cove
WARNING: ThreadSanitizer: data race …
  Write of size 4 at 0x7fffffffd808 by main thread:
    #0 … doors.cove:17
  Previous write of size 4 at 0x7fffffffd808 by thread T1:
    #0 … doors.cove:17
```

The real report is longer. The first line names the mistake. Then come the two places that met, here line 17 in both threads. `T1` is the helper. With `safe_doors.cove`, the tool prints nothing but the visitors.

It sees only what happens in that run, so give both threads something to do. A program can't be built with both tools at once.

## Exercises

1. Count the children as well, in a second field. Say that every tenth visitor of the museum is one.
2. Take the lock once in `run`, around the whole loop, instead of in `enter`. Is the result right? What does the other door do meanwhile?

[std::thread](../std/thread.md) has the details of a mutex. It also shows `atomic`, which is enough when all you share is one number.

Next: [Waiting for another thread](waiting-for-another-thread.md)
