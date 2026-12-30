# std::time

[The standard library](README.md)

`std::time` is clocks and calendar time. `Instant` is a reading of the monotonic clock, `Duration` a count of
nanoseconds, with its units, and `sleep` waits. `Time` is a reading of the wall clock, and `DateTime` its calendar
fields at a UTC offset, which `DateTime::format` and `DateTime::parse` write and read as RFC 3339 text. The module calls
`time.h`'s `clock_gettime`, `nanosleep` and `localtime_r`, and passes on none of `time.h`'s names.

`import std::time;` passes on `size_t`, `int32_t`, `Error` and `Str`, the types the calendar functions take and return,
as `time::size_t` and the rest. [The `std::time` reference](../api/std/time.md) gives each declaration with its cost.

```cove
// pause.cove
import std::io;
import std::time;

int main() {
    time::Instant start = time::Instant::now();

    time::sleep(250, time::MILLISECOND);
    io::printf("slept for %lld ms\n", (long long)(start.elapsed() / time::MILLISECOND));

    return 0;
}
```

## Durations

A `Duration` is a signed `int64_t` count of nanoseconds, so it spans ±292 years and a difference of two instants may
be negative. The units `NANOSECOND`, `MICROSECOND`, `MILLISECOND` and `SECOND` multiply in and divide out:
`250 * time::MILLISECOND` is a quarter of a second, and `d / time::MILLISECOND` is `d` in whole milliseconds, since
division truncates toward zero. Overflow is undefined behaviour, which UBSan reports. `time::FOREVER` is the longest
`Duration`, `INT64_MAX` nanoseconds, which [`io::poll`](io.md#readiness-poll) takes as no timeout.

A `Duration` is an integer, so a plain number beside one counts nanoseconds: `d > 250` compares with 250 ns, and
`io::poll(entries, 250)` waits 1 ms. Write the unit.

## Instants

`Instant::now()` reads the monotonic clock, `CLOCK_MONOTONIC`. The clock never steps back, and on Linux it does not
count time suspended. Its start is unspecified, the boot on Linux, so a reading means nothing in another process or
after a reboot. `b - a` is the time from `a` to `b`, negative when `a` is the later one, and `a.elapsed()` is
`Instant::now() - a`. The zero `Instant`, `{}`, is the clock's start, before every reading.

An `Instant` has no comparison, and no addition: a `Duration` is a plain integer, so `start + 250` would mean 250 ns
without saying so. Write a deadline as an elapsed time instead:

```cove
if (stopped.elapsed() >= STOP_GRACE) {
    kill_child();
}
```

## Sleeping

`time::sleep(count, unit)` suspends the thread for at least `count` units, and for more when the system is busy:
`time::sleep(250, time::MILLISECOND)` sleeps a quarter of a second. The unit is required, so `time::sleep(250)` is a
compile error. A signal handler that runs during the sleep does not end it: `sleep` sleeps again for the rest. A count
of zero or less returns at once.

A `Duration` is a count of nanoseconds, so sleep one with `time::sleep(pause, time::NANOSECOND)`. Any other unit
multiplies it once more, and no message says so: with a `pause` of 250 ms, `time::sleep(pause, time::MILLISECOND)`
sleeps almost three days.

## Wall-clock time

A `Time` is a reading of the wall clock, `CLOCK_REALTIME`: Unix time in nanoseconds, counted from
1970-01-01T00:00:00Z without leap seconds. It holds them in an `int64_t`, so it spans 1677-09-21T00:12:43.145224192Z
to 2262-04-11T23:47:16.854775807Z. The zero `Time`, `{}`, is 1970-01-01T00:00:00Z.

`Time::now()` reads the clock. `Time::from_unix(d)` is the `Time` a `Duration` after 1970, and `t.unix()` gives that
`Duration` back. `b - a` is the time from `a` to `b`, as with an `Instant`. The wall clock steps when the system's time is
set, so measure a duration with an `Instant`.

## Dates and times

A `DateTime` holds the calendar fields of a moment, in the proleptic Gregorian calendar, at a UTC offset. Each field is
an `int32_t` with a fixed range:

| Field | Valid values |
| --- | --- |
| `year` | 0 to 9999 |
| `month` | 1 to 12 |
| `day` | 1 to the month's length, February 29 only in a leap year |
| `hour` | 0 to 23 |
| `minute` | 0 to 59 |
| `second` | 0 to 59, or 60 for a leap second: 23:59:60 UTC on a month's last day |
| `nanosecond` | 0 to 999,999,999 |
| `offset` | -86,399 to 86,399 seconds east of UTC: 3600 for +01:00 |

`DateTime::from(t, offset)` gives the fields of a `Time` at an offset, UTC when the offset is left out.
`Time::from(d)` converts back. It returns the `Time`, then an `Error` with one of two codes:

| Fields | Result |
| --- | --- |
| `2026-02-29T00:00:00Z` | `INVALID_TIME`: 2026 is not a leap year |
| `9999-12-31T23:59:59Z` | `OUT_OF_RANGE`: after 2262 |
| `2016-12-31T23:59:60Z` | `OUT_OF_RANGE`: a leap second |

`INVALID_TIME` means fields that name no date and time. `OUT_OF_RANGE` means a real moment that a `Time` cannot hold.
Both conversions are arithmetic by Neri and Schneider's algorithms, with no call to the C library.

`d.weekday()` gives the day of the week as ISO 8601 numbers it: 1 for Monday to 7 for Sunday.

The zero `DateTime`, `{}`, is no valid date, since its month and day are 0. Build one with `DateTime::from`,
`DateTime::parse` or a designated initializer.

## RFC 3339 text

`d.format(text)` writes a `DateTime` as RFC 3339 text, then a null byte, and returns the text as a `Str`,
a view of `text`, so `io::write_line(d.format(text))` prints it. `text` is a `Slice<char>` of at least
`time::BUFFER_SIZE` bytes, to which a `char` array converts. A shorter buffer prints the line of the call and aborts, in
every build. The fraction has the fewest digits that read back the same, and none for a zero nanosecond. The offset is
`Z` for UTC, else `±hh:mm`:

| `Time`, offset | Text |
| --- | --- |
| 1970 exactly, 0 | `1970-01-01T00:00:00Z` |
| half a second past 2026-12-23T10:00:00Z, 0 | `2026-12-23T10:00:00.5Z` |
| 2026-12-23T10:00:00.123Z, 3600 | `2026-12-23T11:00:00.123+01:00` |

An offset that is no whole minute, as some local mean times were, is written `±hh:mm:ss`, a form RFC 3339 lacks.

`DateTime::parse(text)` reads the whole of a `Str`: `YYYY-MM-DD`, then `T`, `t` or a space, then `hh:mm:ss`, then an
optional `.` and at least one digit, then `Z`, `z`, `±hh:mm` or `±hh:mm:ss`. Digits past the ninth are dropped. Any
other text, and fields outside the table above, give `INVALID_TIME`:

| Text | Result |
| --- | --- |
| `2026-12-23T11:00:00.123+01:00` | 11:00:00.123 on 2026-12-23, offset 3600 |
| `2026-12-23 10:00:00z` | 10:00:00 on 2026-12-23, offset 0 |
| `2026-12-23T10:00:00` | `INVALID_TIME`: no offset |
| `2026-02-30T00:00:00Z` | `INVALID_TIME`: no February 30 |

`parse` keeps the offset the text names, and reads a leap second. `Time::from` then gives the moment, or says plainly
that a `Time` cannot hold it.

```cove
// stamp.cove
import std::io;
import std::time;

int main() {
    time::DateTime meeting, time::Error parsed = time::DateTime::parse("2026-12-23T10:00:00+01:00");
    time::Time start, time::Error converted = time::Time::from(meeting);

    if (parsed.failed() || converted.failed()) {
        return 1;
    }

    time::Time now = time::Time::now();
    char text[time::BUFFER_SIZE];
    io::write("now ");
    io::write_line(time::DateTime::from(now, now.local_offset()).format(text));
    io::printf("the meeting in %lld minutes\n", (long long)((start - now) / (60 * time::SECOND)));

    return 0;
}
```

## Local time

`t.local_offset()` gives the offset of the system's time zone at `t`, in seconds east of UTC, through the C library's
`localtime_r`. Pass it to `DateTime::from` for local time. The C library reads the zone from `TZ`, else from
`/etc/localtime`, once per process. A program that changes `TZ` calls `tzset` before the next call.

## Limits

- A `Time` spans 1677 to 2262. Texts outside that span still parse into a `DateTime`.
- A leap second parses, but has no `Time`.
- An offset of `-00:00` reads as `Z`.
- A fraction's digits past the ninth are dropped.
- There are no named time zones, such as `Europe/Stockholm`: only the system zone's offset.
- There are no other ISO 8601 forms: the basic format (`20261223T100000Z`), a date or a time alone, week dates and
  durations.

A program that needs another clock, such as a process's CPU time, calls `clock_gettime` and the rest of `time.h`
through [`std::libc::time`](libc.md).
