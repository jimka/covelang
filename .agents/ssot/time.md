# Time

`std::time`'s `Instant` on `CLOCK_MONOTONIC`, `Duration` a signed 64-bit `int64_t` typedef counting nanoseconds, with unit constants; `sleep` over `nanosleep`, again after a signal; `time.h`'s names through `std::libc::time`; `std::bench` on `Instant`; calendar time later.

## Decisions

The tier 2 modules the compiler port needs, `std::time`'s clock and durations among them, are written before the port and designed against the C++ compiler's uses (user decision, 2026-12-15, ROADMAP.md). `time::Duration` is a plain `int64_t` typedef, as plan std-time-clock proposed (user decision, 2026-12-15), not a struct: the typedef gives C's operators, file-scope constants such as `250 * time::MILLISECOND` and comparisons with no code, at the cost that `time::sleep(250)` sleeps 250 ns. Earlier decisions this rests on: Cove passes `-D_DEFAULT_SOURCE`, so `time.h` declares POSIX's clock names, and std uses the real headers rather than declaring them in Cove ([C standard library](c-standard-library.md)); every std module returns its values, then an `Error` ([Errors](errors.md)); 64-bit targets only.

## Plan choices

Plan choices of `plans/implemented/std-time-clock.md` (2026-12-15), not the user's and open to change: `Duration` counts nanoseconds and is signed, so a difference may be negative and overflow is undefined behaviour that UBSan reports, ±292 years; the units `NANOSECOND`, `MICROSECOND`, `MILLISECOND` and `SECOND` are public enumerators of type `int64_t`, and a duration is built and converted with C's operators, division truncating toward zero; `Instant` is a struct with one private field, `_ns`, so a reading stays apart from a `Duration` and from a later wall-clock type, its zero value the clock's start; `Instant::now()` is a static function, not a module function `time::now`, which would be ambiguous once calendar time arrives; `b.since(a)` is `b - a`, `a.elapsed()` is `Instant::now().since(a)`, and `Instant` has no addition or comparison, since a deadline is written as an elapsed time; `now` reads `clock_gettime(CLOCK_MONOTONIC, …)`, libstdc++'s `steady_clock` and Rust's `Instant`, and returns no `Error`, since that call cannot fail on Linux; `sleep(Duration)` returns at once for zero or less, else calls `nanosleep` and, while it fails with `EINTR`, again with the time left, as libstdc++'s `sleep_for` does, returning nothing; `std::time` imports `std::libc::time` and calls `clock_gettime`, `nanosleep` and `CLOCK_MONOTONIC` unqualified, declares no C name of its own and passes on none, and std gains no `std::posix` module for `time.h`; `std::bench` reads `Instant::now()` in place of its own wall clock over `timespec_get` with `TIME_UTC` ([Benchmarks](benchmarks.md)).

## Known gaps

None of its own. Calendar time, the wall clock and ISO 8601 formatting and parsing are still to come (ROADMAP.md's `std::time` row).
