# Errors

You have handled errors that `std` gave you. Your own functions can fail too, and should say so in the same way. This program works out how long a bus trip takes. It gets four times of arrival, and three of them are wrong:

```cove
// bus.cove
import std::error { Error };
import std::fmt;
import std::io;
import std::string { Str };
import std::types { int64_t, size_t };

// Reads a time such as "7:45". Gives the minutes since midnight.
(int64_t, Error) parse_time(Str text) {
    Str before, Str after, bool has_colon = text.cut(":");

    if (!has_colon) {
        return 0, error::from_std(error::INVALID_TIME);
    }

    int64_t hour, Error hour_error = fmt::parse_int(before);

    if (hour_error.failed()) {
        return 0, hour_error;
    }

    int64_t minute, Error minute_error = fmt::parse_int(after);

    if (minute_error.failed()) {
        return 0, minute_error;
    }

    if (hour < 0 || hour > 23 || minute < 0 || minute > 59) {
        return 0, error::from_std(error::OUT_OF_RANGE);
    }

    return hour * 60 + minute, (Error){};
}

// Gives the minutes from one time to a later one on the same day.
(int64_t, Error) minutes_between(Str from, Str to) {
    int64_t start, Error start_error = parse_time(from);

    if (start_error.failed()) {
        return 0, start_error;
    }

    int64_t end, Error end_error = parse_time(to);

    return end - start, end_error;
}

int main() {
    Str arrivals[] = { "8:20", "8.20", "8:2o", "8:75" };

    for (size_t i = 0; i < 4; i++) {
        int64_t minutes, Error e = minutes_between("7:45", arrivals[i]);

        if (e.failed()) {
            io::printf("Trip %zu: %s\n", i + 1, error::message(e));
            continue;
        }

        io::printf("Trip %zu: %lld minutes\n", i + 1, (long long)minutes);
    }

    return 0;
}
```

```console
$ cove run bus.cove
Trip 1: 35 minutes
Trip 2: invalid date or time
Trip 3: invalid number
Trip 4: out of range
```

## Making an error

`std` has a list of codes for what can go wrong, and `error::from_std` makes an error from one of them. `parse_time` needs a colon in the text. If there is none, it returns this:

```cove
return 0, error::from_std(error::INVALID_TIME);
```

The caller must not use the first result when there is an error, so any number will do. By custom it is 0.

If all went well, the error is `(Error){}`. Its code is 0, and `failed()` is false.

[The list of codes](../api/std/error.md#STD) has a few more, such as `error::OUT_OF_RANGE`. A code brings its message along, which `error::message` gives you. The message knows nothing of your program, so print beside it what you were doing, as `Trip 2:` does here.

## Handing an error on

`parse_time` calls `fmt::parse_int`, which can fail as well. `parse_time` can't repair that, so it stops and returns the same error to its own caller. `minutes_between` does so too.

Its last line needs no test. It returns the error of the second time whether that failed or not. If it did, `end - start` is a useless number, but the caller must not use it then.

## Deciding what to do

Only `main` knows what the times are for, so only `main` decides. Here it prints a message, as the answer for that trip, and goes on with the next one. Another program might stop, or ask again. If `parse_time` printed the message itself, no caller could choose.

That is a good division for most programs: the functions at the bottom return the error, and the one at the top decides.

Sometimes the reason matters, and `e.is` tests for one. The system has a list of codes too, so you also say whose list you mean, here `error::STD`:

```cove
if (e.is(error::OUT_OF_RANGE, error::STD)) {
    io::write_line("There is no such time.");
}
```

## An error or a mistake?

An error is something that can happen to a program without a fault in it: a user types nonsense, or a file is missing. Return an `Error` for that.

A position past the end of a list is different. There, the program itself is wrong, and no caller could do anything sensible. So `std` stops the program and names the line.

## What happens underneath

An `Error` is 8 bytes, and returning one costs almost nothing. The price is the `if` after each call, which you can see.

## Exercises

1. Let `minutes_between` fail when the second time is before the first.
2. Print the text that was wrong as well, as in `8.20: invalid date or time`.

[std::error](../std/error.md) says more, also how a library makes a list of codes of its own.

Next: [The command line](the-command-line.md)
