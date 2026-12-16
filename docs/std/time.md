# std::time

[The standard library](README.md)

`std::time` is the monotonic clock and lengths of time: `Instant`, a reading of the clock, `Duration`, a count of
nanoseconds, with its units, and `sleep`. It calls `time.h`'s `clock_gettime` and `nanosleep`, and passes on none of
`time.h`'s names. [The `std::time` reference](../api/std/time.md) gives each declaration with its cost.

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

## Durations

A `Duration` is a signed `int64_t` count of nanoseconds, so it spans ±292 years and a difference of two instants may
be negative. The units `NANOSECOND`, `MICROSECOND`, `MILLISECOND` and `SECOND` multiply in and divide out:
`250 * time::MILLISECOND` is a quarter of a second, and `d / time::MILLISECOND` is `d` in whole milliseconds, since
division truncates toward zero. Overflow is undefined behaviour, which UBSan reports.

A `Duration` is an integer, so `time::sleep(250)` sleeps 250 ns. Write the unit.

## Instants

`Instant::now()` reads the monotonic clock, `CLOCK_MONOTONIC`. The clock never steps back, and on Linux it does not
count time suspended. Its start is unspecified, the boot on Linux, so a reading means nothing in another process or
after a reboot. `b.since(a)` is the time from `a` to `b`, negative when `a` is the later one, and `a.elapsed()` is
`Instant::now().since(a)`. The zero `Instant`, `{}`, is the clock's start, before every reading.

An `Instant` has no addition or comparison. Write a deadline as an elapsed time instead:

```cove
if (stopped.elapsed() >= STOP_GRACE) {
    kill_child();
}
```

## Sleeping

`time::sleep(d)` suspends the thread for at least `d`, and for more when the system is busy. A signal handler that
runs during the sleep does not end it: `sleep` sleeps again for the rest. A duration of zero or less returns at once.

## Limits

Calendar time and ISO 8601 are still to come
([the roadmap](https://github.com/jimka/covelang/blob/main/ROADMAP.md)). A program that needs another clock, such as
`CLOCK_REALTIME` or a process's CPU time, calls `clock_gettime` and the rest of `time.h` through
[`std::libc::time`](libc.md).
