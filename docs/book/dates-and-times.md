# Dates and times

A plane leaves Stockholm at 10:15 and lands in New York at 13:05. That looks like a short flight, but the clocks in the two cities differ. This program finds out how long it takes:

```cove
// flight.cove
import std::error { Error };
import std::io;
import std::string { Str };
import std::time;
import std::types { int64_t };

// Reads a moment such as "2026-06-01T10:15:00+02:00".
(time::Time, Error) parse_moment(Str text) {
    time::DateTime date, Error e = time::DateTime::parse(text);

    if (e.failed()) {
        return (time::Time){}, e;
    }

    return time::Time::from(date);
}

int main() {
    time::Time start, Error start_error =
        parse_moment("2026-06-01T10:15:00+02:00");
    time::Time landing, Error landing_error =
        parse_moment("2026-06-01T13:05:00-04:00");

    if (start_error.failed() || landing_error.failed()) {
        stderr.write_line("That is no date and time.");

        return 1;
    }

    time::Duration flight = landing.unix() - start.unix();
    int64_t minutes = flight / (60 * time::SECOND);
    io::printf("%lld h %lld min in the air\n", (long long)(minutes / 60),
               (long long)(minutes % 60));

    time::DateTime at_home = time::DateTime::from(landing, 2 * 60 * 60);
    char buffer[time::BUFFER_SIZE];
    io::write("At home it is ");
    io::write_line(at_home.format(buffer));

    return 0;
}
```

```console
$ cove run flight.cove
8 h 50 min in the air
At home it is 2026-06-01T19:05:00+02:00
```

## How a moment is written

`2026-06-01T10:15:00+02:00` is the usual way to write a moment for programs. It has a date, a `T`, a time and an **offset**. That is how far the local clock is ahead of the world's common clock, **UTC**. In June, Stockholm is 2 hours ahead and New York 4 behind.

## A moment and a date

There are two types:

- A **`time::DateTime`** is what a calendar and a clock on the wall show: the year, the month, the hour and so on, with the offset.
- A **`time::Time`** is the moment itself. It is one number: the time that has passed since the start of 1970 in UTC.

When the plane lands, the clocks in New York and Stockholm show different times. So there are two `DateTime`s, but only one `Time`.

Calculate with `Time`, and show people a `DateTime`.

## From a text to a moment

`time::DateTime::parse` reads the text. It fails if the text is no date, or if there is no such day, such as February 30. `time::Time::from` turns the date into a moment. It can fail as well, as a `DateTime` can be filled in by hand.

## How long between them

`landing.unix()` is the number inside the moment, in nanoseconds. You met those in [Tests and benchmarks](tests-and-benchmarks.md). The difference of two such numbers is a `time::Duration`, a whole number as well.

`time::SECOND` is one second, so `60 * time::SECOND` is a minute. `flight` divided by that is whole minutes.

## From a moment to a date

`time::DateTime::from(landing, 2 * 60 * 60)` goes the other way. It gives what a clock shows at that moment if it is 2 hours ahead of UTC. The offset is in seconds.

`format` writes the date as a text. As with `read_line`, you bring the room for it, here `time::BUFFER_SIZE` bytes. It returns a view of `buffer`.

## The time now

```cove
time::Time now = time::Time::now();
time::DateTime local = time::DateTime::from(now, now.local_offset());
```

When we printed `local`, we got this. The digits after the point are part of a second:

```text
2026-12-29T08:21:54.796194143+01:00
```

`local_offset` is that of your own computer. `std` doesn't know those of other places.

## Exercises

1. Print the day of the week of the landing. `at_home.weekday()` gives 1 for Monday, up to 7 for Sunday.
2. Print how many whole days are left until New Year. You need a `DateTime` with its `year`, `month`, `day` and `offset`.

[std::time](../std/time.md) lists what else you can do with dates.

Next: [Measuring time](measuring-time.md)
