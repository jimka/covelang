# Threads

Your computer can do several things at once, but a program does one at a time until you ask for more. This one looks for prime numbers, and does the two halves of the work at the same time:

```cove
// primes.cove
import std::error { Error };
import std::io;
import std::thread;

bool is_prime(int number) {
    // If two numbers make this one, the smaller is at most its square root.
    for (int i = 2; i * i <= number; i++) {
        if (number % i == 0) {
            return false;
        }
    }

    return number > 1;
}

// Counts the primes from one number up to another, which is left out.
struct Counter {
    int from;
    int to;
    int found;
}

impl thread::Task for Counter {
    void run() {
        for (int number = self.from; number < self.to; number++) {
            if (is_prime(number)) {
                self.found++;
            }
        }
    }
}

int main() {
    Counter low = { .from = 0, .to = 100000 };
    Counter high = { .from = 100000, .to = 200000 };

    thread::Thread helper, Error e = thread::spawn(&low);

    if (e.failed()) {
        stderr.printf("Cannot start: %s\n", error::message(e));

        return 1;
    }

    high.run();
    helper.join();

    io::printf("%d and %d primes\n", low.found, high.found);

    return 0;
}
```

```console
$ cove run primes.cove
9592 and 8392 primes
```

A processor has several **cores**, and each can work on something of its own. A **thread** is a part of your program that runs beside the rest, on another core if one is free. `main` runs in the first thread. This program starts a second one, called `helper` here.

## A task

A thread needs something to do. That is a struct with the trait `thread::Task`, which asks for one method, `run`.

The fields of the struct are how you talk to the thread. `from` and `to` tell it what to do, and `found` is its answer.

## Starting the thread

`thread::spawn(&low)` starts a thread that calls `low.run()`. It doesn't wait for that, and returns at once. Then `main` calls `high.run()` itself, an ordinary call. So both halves are counted at the same time.

Mind the `&`. The thread works on `low` itself, not on a copy, or you would never see the answer. If you forget it, Cove says so:

```text
primes.cove:38:38: error: cannot infer type parameter 'T' of 'spawn': no argument decides it, and it has no default; where the parameter is a pointer, pass '&low' (spec 8.3)
   38 |     thread::Thread helper, Error e = thread::spawn(low);
      |                                      ^
```

## Waiting for the answer

`helper.join()` waits until the thread has ended. Only then is `low.found` complete. Until then, leave `low` alone.

Cove doesn't check any of these rules:

- **Join each thread, and only once.** If `main` returns first, the program ends, and the thread with it, in the middle of its work.
- **Let the task live until the join.** The thread uses it all that time. A task in a function that returns too early is gone, like the variable in [Pointers](pointers.md).

## How much faster?

With 4,000,000 numbers instead of 200,000, one thread took about 0.6 seconds on our machine, and two took 0.37. That isn't half, because the halves aren't equal: a large number takes longer to test. When the helper is done, `main` is still busy.

## Threads and processes

Two processes have separate memory. Two threads of one program share all of it. So they can work together easily, and also get in each other's way. Here they don't, as each has a task of its own. The next chapter is about what happens when they share.

## Exercises

1. Use four threads. Make an array of four tasks, and one of four `thread::Thread`s. The results of `spawn` can go into variables that exist: `threads[i], e = thread::spawn(&tasks[i]);`.
2. Move the border between the two halves until both take equally long. Measure each `run` with a `time::Instant`.

[std::thread](../std/thread.md) has the details. `os::cpu_count()` tells how many cores there are.

Next: [Sharing between threads](sharing-between-threads.md)
