# std::time, calendar time and RFC 3339 — Implementation Plan

## Overview

`std::time` ([lib/std/time.cove](lib/std/time.cove)) has the monotonic clock, durations and `sleep` (`plans/implemented/std-time-clock.md`). This plan completes its tier 2 row ([ROADMAP.md:108](ROADMAP.md#L108)) with calendar time and the ISO 8601 profile that the Internet uses, RFC 3339:

- `Time`, a reading of the wall clock (`CLOCK_REALTIME`): nanoseconds since 1970-01-01T00:00:00Z, leap seconds not counted, which is Unix time. `Time::now()`, `Time::from_unix` and `unix()` read and convert it, and `local_offset()` asks the C library for the system's UTC offset at that time.
- `DateTime`, the calendar fields of a moment at a UTC offset: year, month, day, hour, minute, second, nanosecond and offset. `DateTime::from(t, offset)` and `Time::from(d)` convert between the two by Neri and Schneider's calendar arithmetic, with no libc call. `weekday()` gives the ISO day of the week.
- RFC 3339 text: `DateTime::format` writes a `DateTime` into a caller's `BUFFER_SIZE`-byte buffer, and `DateTime::parse` reads one from a `Str`.

The change adds one std error code, `INVALID_TIME`, in [lib/std/error.cove](lib/std/error.cove). It also adds tests to `tests/std/source/time_test.cove`, two works to `make bench-compare` (formatting and parsing, against C, C++ and Rust), and the documents the feature-change rule asks for.

**Budget: at most 230 added code lines in `lib/std/`, and at most 650 added lines in all**, by the formulas in Verification. Code lines are lines that are neither blank nor only a comment, closing braces included. The estimate is 220 code lines and about 590 in all.[^budget] Tests, benchmarks and documents are outside the budget.

---

## Decisions Made by the User

Binding, not open:

1. The roadmap's principles ([ROADMAP.md:32](ROADMAP.md#L32)): performance first (a caller pays only for what they use; each function's cost stated; a new module starts from the fastest strategy known and aims for parity with the common C, C++ and Rust implementations, measured with `make bench-compare`), explicit allocation, one error convention (values, then an `Error`), POSIX and 64-bit only.
2. `time::Duration` stays a plain `int64_t` typedef (2026-12-15).
3. Tier 2 modules are thin wrappers over libc and POSIX where a libc facility fits, and built in Cove otherwise.
4. The compiler port is deferred (2026-12-23): `std::time` is designed for general use, not against the C++ compiler's uses.
5. The design stays minimal under a hard source-line budget.
6. The report's questions, answered with its recommendations (2026-12-23):
    - Local time is only `Time::local_offset()`, the system zone's offset through `localtime_r`; named time zones from the tz database are left for a later plan.
    - `Time` counts nanoseconds in an `int64_t`, so it covers 1677-09-21 to 2262-04-11; a `DateTime` outside that range converts with `OUT_OF_RANGE`.
    - Error code 11 is also claimed by plan `std-net` (`INVALID_ADDRESS`): whichever plan is implemented second takes the next free code, and moves `codes_outside_the_table_get_the_generic_text` past it.

---

## Architecture Decisions

### Time follows Instant, and the text functions follow std::fmt

`Time` is a struct with one private field, `_ns`, as `Instant` is ([lib/std/time.cove:49](lib/std/time.cove#L49)), so a wall-clock reading stays apart from a `Duration` and from an `Instant`. `Time::now()` reads `clock_gettime` as `Instant::now()` does, with no `Error`, since `CLOCK_REALTIME` cannot fail either. `DateTime::format` writes into a caller's buffer of a public `BUFFER_SIZE` and returns the length, as `fmt::format_int` does ([lib/std/fmt.cove:181](lib/std/fmt.cove#L181)), and `DateTime::parse` returns the value, then an `Error`, as `fmt::parse_int` does ([lib/std/fmt.cove:1553](lib/std/fmt.cove#L1553)).

### A Time counts nanoseconds in an int64_t

`Time` holds signed nanoseconds since 1970, like `Duration` and `Instant`. Its span is 1677-09-21T00:12:43.145224192Z to 2262-04-11T23:47:16.854775807Z, as libstdc++'s `system_clock` has. `b.unix() - a.unix()` is a `Duration`, a plain subtraction.[^span]

### DateTime holds the fields; text is read and written through it

`DateTime` has eight public `int32_t` fields. It holds the years RFC 3339 writes, 0 to 9999, and a leap second's `:60`, which a `Time` cannot hold. `format` and `parse` work on `DateTime`, so every valid RFC 3339 text parses, and the offset it names is kept. Converting to a `Time` is a separate call, `Time::from`, which reports what a `Time` cannot hold.[^datetime-text]

The zero `DateTime`, `{}`, is not a valid date (month 0). A `DateTime` is built by `DateTime::from`, `DateTime::parse` or a designated initializer.[^zero-value]

### One rule says which DateTime is valid

The internal `is_valid(const DateTime *d)` is the one place that states the rule:

| Field | Valid values |
|---|---|
| `year` | 0 to 9999 |
| `month` | 1 to 12 |
| `day` | 1 to the month's length, February 29 only in a leap year |
| `hour` | 0 to 23 |
| `minute` | 0 to 59 |
| `second` | 0 to 60; 60 is a leap second |
| `nanosecond` | 0 to 999,999,999 |
| `offset` | -86,399 to 86,399 seconds east of UTC |

`Time::from` returns `INVALID_TIME` when `is_valid` fails. `DateTime::parse` returns `INVALID_TIME` when the text's syntax is wrong or the fields it read fail `is_valid`. `format` and `weekday` take a valid `DateTime` as their precondition, and debug builds `assert(is_valid(self))`.

### Two error codes: INVALID_TIME for no such date, OUT_OF_RANGE for no such Time

`INVALID_TIME` (11) joins std's codes in domain `STD`, with the text `"invalid date or time"`. It means a text that is not RFC 3339, or fields that name no date and time: February 30, hour 24, month 13. `OUT_OF_RANGE` (7), which `std::fmt` already gives for "a number the type cannot hold", means a real date and time that a `Time` cannot hold: one outside its span, or a leap second.[^invalid-time]

| Input to `Time::from` | Result |
|---|---|
| `2026-02-29T00:00:00Z` | `INVALID_TIME`: 2026 is not a leap year |
| `2026-12-23T24:00:00Z` | `INVALID_TIME`: hour 24 |
| `10000-01-01T00:00:00Z` (hand-built) | `INVALID_TIME`: year outside 0 to 9999 |
| `9999-12-31T23:59:59Z` | `OUT_OF_RANGE`: after 2262 |
| `2016-12-31T23:59:60Z` | `OUT_OF_RANGE`: a leap second |
| `1677-09-21T00:12:43.145224191Z` | `OUT_OF_RANGE`: one nanosecond before the span |
| `1677-09-21T00:12:43.145224192Z` | `Time::from_unix(INT64_MIN)` |

### Calendar arithmetic by Neri and Schneider, in Cove

`DateTime::from` and `Time::from` convert between days since 1970 and year, month and day by the 32-bit algorithms of Neri and Schneider's paper, written in Cove from the paper, not ported from code.[^neri-schneider] They make no libc call, so they take no lock.[^no-gmtime] Each function's doc comment cites the paper in a `See:` note.

The algorithms run on unsigned 32-bit day numbers shifted by 82 cycles of 400 years, so every date of a `Time` is positive. `DateTime::from` adds the same shift, in seconds, before it divides, so no floor division by days needs a branch for times before 1970.

### The offset is in seconds

`DateTime::offset` and `local_offset()` count seconds east of UTC, as C's `tm_gmtoff` does. `format` writes `±hh:mm`, or `±hh:mm:ss` when the offset is not a whole minute, and `parse` reads both forms.[^offset-seconds]

| Offset | Text |
|---|---|
| 0 | `Z` |
| 3600 | `+01:00` |
| -2670 | `-00:44:30` |

### format writes the shortest fraction

`format` writes no fraction for a zero nanosecond, else nine digits with the trailing zeros removed, so `parse` reads back the same `DateTime`.[^fraction] It writes `T` and, for offset 0, `Z`.

| `nanosecond` | Fraction |
|---|---|
| 0 | none |
| 500,000,000 | `.5` |
| 123,000,000 | `.123` |
| 1 | `.000000001` |

### parse reads RFC 3339's date-time

`DateTime::parse` reads the whole `Str`: `YYYY-MM-DD`, then `T`, `t` or a space, then `hh:mm:ss`, then an optional `.` and at least one digit, then `Z`, `z` or `±hh:mm`, optionally followed by `:ss`. RFC 3339 allows the lowercase letters and the space. Digits past the ninth are read and dropped, since a `DateTime` counts whole nanoseconds. Anything else, before or after, is `INVALID_TIME`.

| Text | Result |
|---|---|
| `2026-12-23T11:00:00.123+01:00` | 2026-12-23 11:00:00, nanosecond 123,000,000, offset 3600 |
| `2026-12-23t10:00:00z` | 2026-12-23 10:00:00, offset 0 |
| `2026-12-23 10:00:00Z` | the same |
| `2026-12-23T10:00:00-00:00` | the same: offset 0 |
| `2026-12-23T10:00:00.1234567891Z` | nanosecond 123,456,789 |
| `2026-12-23T10:00:00-00:44:30` | offset -2670 |
| `2016-12-31T23:59:60Z` | second 60, no error; `Time::from` gives `OUT_OF_RANGE` |
| `2026-12-23T10:00:00` | `INVALID_TIME`: no offset |
| `2026-12-23T10:00:00.Z` | `INVALID_TIME`: no digit after `.` |
| `2026-12-23T10:00:00+01:60` | `INVALID_TIME`: minute 60 in the offset |
| `2026-12-23T10:00:00+24:00` | `INVALID_TIME`: hour 24 in the offset |
| `2026-12-23T10:00:00Z ` | `INVALID_TIME`: a byte after the offset |
| `20261223T100000Z` | `INVALID_TIME`: ISO 8601's basic format |

### local_offset wraps localtime_r

`Time::local_offset()` calls `localtime_r` and returns `tm_gmtoff`, the offset of the system's time zone at that time. The C library reads the zone from `TZ`, else `/etc/localtime`, once per process. A program that changes `TZ` calls `tzset` before the next call. Named zones, the tz database read by std itself, are left out.[^local]

### No appends on Builder or Writer

`std::time` adds no `Builder::append_` or `Writer::write_` function. A caller appends the formatted text with `b.append((Str){ text, len })`.[^no-builder]

### The error code changes one existing rule's reader

`lib/std/error.cove` keeps std's codes "numbered from 1 without gaps: each has an entry in `message`'s table" ([lib/std/error.cove:52](lib/std/error.cove#L52)). `INVALID_TIME` keeps that rule. One reader assumes the table ends at 10: `codes_outside_the_table_get_the_generic_text` in [tests/std/source/error_test.cove:100](tests/std/source/error_test.cove#L100), which checks code 11 and becomes code 12. No other file lists the codes' count: `grep -rn 'NULL_BYTE' lib tests editors tools src` finds only `error.cove`, `os.cove`, `os_test.cove` and `error_test.cove`.

---

## Public API

In `lib/std/time.cove`, after today's declarations. `import std::time;` passes on `size_t`, `int32_t`, `Error` and `Str`, the types the new functions take and return, as `time::size_t` and the rest.

```cove
export { size_t, int32_t, Error, Str };

enum : size_t {
    BUFFER_SIZE = 40,    // the bytes `DateTime::format` may write: at most 38 of text and a null, rounded up to 8
};

struct Time {
    int64_t _ns;    // nanoseconds since 1970-01-01T00:00:00Z, leap seconds not counted
}

struct DateTime {
    int32_t year;          // 0 to 9999
    int32_t month;         // 1 to 12
    int32_t day;           // 1 to the month's length
    int32_t hour;          // 0 to 23
    int32_t minute;        // 0 to 59
    int32_t second;        // 0 to 60; 60 is a leap second, which a `Time` cannot hold
    int32_t nanosecond;    // 0 to 999,999,999
    int32_t offset;        // seconds east of UTC that the other fields are in: 3600 for +01:00
}

impl DateTime {
    static DateTime from(Time t, int32_t offset = 0);
    static (DateTime, Error) parse(Str text);
    size_t format(char *out) const;
    int32_t weekday() const;    // 1 for Monday to 7 for Sunday, as ISO 8601 numbers them
}

impl Time {
    static inline Time now();
    static inline Time from_unix(Duration since_epoch);
    inline Duration unix() const;
    static (Time, Error) from(DateTime d);
    int32_t local_offset() const;
}
```

In `lib/std/error.cove`, after `NULL_BYTE`:

```cove
    INVALID_TIME = 11,       // a text that is not RFC 3339, or fields that name no date and time; std::time gives it
```

---

## Implementation

### Internal declarations

These sit in `time.cove` in the conventions' order ([docs/conventions.md:236](docs/conventions.md#L236)): the public `BUFFER_SIZE` enum after the units' enum, then the `static constexpr` constants, then `Time` and `DateTime`, then the helpers, then `impl DateTime`, then `impl Time`. `impl DateTime` comes first because `Time::from` calls nothing of it, while `DateTime::from` takes a `Time`, whose struct is declared above both. Every helper is `static`, has a doc comment with `Cost:`, and comes before its first caller.

```cove
static constexpr int64_t SECONDS_PER_DAY = 86400;
static constexpr uint32_t SHIFT_DAYS = 719468 + 146097 * 82;    // Neri–Schneider's K: 1970-01-01's day number, plus 82 cycles
static constexpr uint32_t SHIFT_YEARS = 400 * 82;               // their L: the years of those 82 cycles
static constexpr int64_t SHIFT_SECONDS = (int64_t)SHIFT_DAYS * SECONDS_PER_DAY;
```

The comments on the constants say why each number has its value, as [docs/conventions.md:330](docs/conventions.md#L330) asks: 719,468 is the days from 0000-03-01, where the paper's count starts, to 1970-01-01; 146,097 the days of 400 years; 82 the cycles that keep every year from -32,800 up positive.

| Helper | Signature | Does |
|---|---|---|
| `whole_seconds` | `static inline (int64_t, int32_t) whole_seconds(int64_t ns)` | the whole seconds of `ns`, rounded toward the past, and the nanoseconds left, 0 to 999,999,999 |
| `is_leap_year` | `static inline bool is_leap_year(int32_t year)` | the Gregorian rule |
| `days_in_month` | `static inline int32_t days_in_month(int32_t year, int32_t month)` | for `month` 1 to 12: February by `is_leap_year`, else `30 + ((month + month / 8) & 1)` |
| `civil_from_days` | `static inline (int32_t, int32_t, int32_t) civil_from_days(uint32_t days)` | the paper's `to_date` on a shifted day number |
| `days_from_civil` | `static inline uint32_t days_from_civil(int32_t year, int32_t month, int32_t day)` | the paper's `to_rata_die`, returning the shifted day number |
| `write_digits` | `static inline void write_digits(char *p, uint32_t v, int count)` | `count` decimal digits of `v`, leading zeros included |
| `read_digits` | `static inline int32_t read_digits(const char *p, int count)` | `count` decimal digits, or -1 when one byte is no digit |
| `write_offset` | `static inline char *write_offset(char *p, int32_t offset)` | `Z`, `±hh:mm` or `±hh:mm:ss`; returns the end |
| `read_offset` | `static (int32_t, size_t) read_offset(const char *p, size_t len)` | the offset at `p` and the bytes it took, 0 bytes when there is none |
| `is_valid` | `static bool is_valid(const DateTime *d)` | the table of "One rule says which DateTime is valid" |

`civil_from_days` and `days_from_civil`, exactly; the plan's arithmetic was checked against Python's `datetime` for every day of the years 1 to 9999:

```cove
static inline (int32_t, int32_t, int32_t) civil_from_days(uint32_t days) {
    uint32_t n1 = 4 * days + 3;
    uint32_t century = n1 / 146097;
    uint32_t n2 = n1 % 146097 / 4 * 4 + 3;
    uint64_t p2 = (uint64_t)2939745 * n2;
    uint32_t year_of_century = (uint32_t)(p2 >> 32);
    uint32_t day_of_year = (uint32_t)p2 / 2939745 / 4;    // counted from March 1
    uint32_t n3 = 2141 * day_of_year + 197913;
    uint32_t month = n3 >> 16;                            // 3 to 14: March to the next February
    uint32_t day = (n3 & 0xFFFF) / 2141;
    bool january_or_february = day_of_year >= 306;

    return (int32_t)(100 * century + year_of_century - SHIFT_YEARS) + january_or_february,
           (int32_t)(january_or_february ? month - 12 : month), (int32_t)day + 1;
}

static inline uint32_t days_from_civil(int32_t year, int32_t month, int32_t day) {
    bool january_or_february = month <= 2;
    uint32_t y = (uint32_t)year + SHIFT_YEARS - january_or_february;
    uint32_t m = january_or_february ? (uint32_t)month + 12 : (uint32_t)month;
    uint32_t century = y / 100;

    return 1461 * y / 4 - century + century / 4 + (979 * m - 2919) / 32 + (uint32_t)day - 1;
}
```

### DateTime::from and Time::from

```cove
static DateTime from(Time t, int32_t offset = 0) {
    assert(offset > -SECONDS_PER_DAY && offset < SECONDS_PER_DAY);    // debug builds only
    int64_t seconds, int32_t nanosecond = whole_seconds(t._ns);
    // Shifted, so the divisions below need no branch for times before 1970: positive for every Time and offset.
    uint64_t shifted = (uint64_t)(seconds + offset + SHIFT_SECONDS);
    uint32_t days = (uint32_t)(shifted / SECONDS_PER_DAY);
    uint32_t rest = (uint32_t)(shifted % SECONDS_PER_DAY);
    int32_t year, int32_t month, int32_t day = civil_from_days(days);

    return (DateTime){ year, month, day, (int32_t)(rest / 3600), (int32_t)(rest / 60 % 60), (int32_t)(rest % 60),
                       nanosecond, offset };
}
```

```cove
static (Time, Error) from(DateTime d) {
    if (!is_valid(&d)) {
        return (Time){}, (Error){ error::INVALID_TIME, error::STD };
    }

    int64_t days = (int64_t)days_from_civil(d.year, d.month, d.day) - SHIFT_DAYS;
    int64_t seconds = days * SECONDS_PER_DAY + d.hour * 3600 + d.minute * 60 + d.second - d.offset;
    int128_t ns = (int128_t)seconds * SECOND + d.nanosecond;    // years 0 to 9999 fit; int64_t's ends may not

    if (d.second == 60 || ns < INT64_MIN || ns > INT64_MAX) {
        return (Time){}, (Error){ error::OUT_OF_RANGE, error::STD };
    }

    return (Time){ (int64_t)ns }, (Error){};
}
```

`int128_t` is a built-in type (spec 7.10); the multiply is one 64×64→128-bit instruction on x86-64 and AArch64.

### DateTime::parse

`parse` reads the fixed part at fixed positions, then the fraction, then the offset, and leaves the field checks to `is_valid`. `read_digits` returns -1 for a non-digit, which `is_valid` rejects in every field, so `parse` tests no field itself.

```cove
static (DateTime, Error) parse(Str text) {
    const char *p = text.data;
    size_t n = text.len;
    bool separators = n >= 20 && p[4] == '-' && p[7] == '-' && (p[10] == 'T' || p[10] == 't' || p[10] == ' ')
        && p[13] == ':' && p[16] == ':';

    if (!separators) {
        return (DateTime){}, (Error){ error::INVALID_TIME, error::STD };
    }

    DateTime d = { read_digits(p, 4), read_digits(p + 5, 2), read_digits(p + 8, 2), read_digits(p + 11, 2),
                   read_digits(p + 14, 2), read_digits(p + 17, 2) };
    size_t i = 19;
    bool fraction_ok = true;

    if (p[i] == '.') {
        int32_t scale = 100000000;    // the first digit's nanoseconds; 0 after the ninth, so later digits add nothing
        size_t first = ++i;

        for (; i < n && (uint32_t)(p[i] - '0') <= 9; i++) {
            d.nanosecond += (p[i] - '0') * scale;
            scale /= 10;
        }

        fraction_ok = i > first;
    }

    int32_t offset, size_t used = read_offset(p + i, n - i);
    d.offset = offset;

    if (!fraction_ok || used == 0 || i + used != n || !is_valid(&d)) {
        return (DateTime){}, (Error){ error::INVALID_TIME, error::STD };
    }

    return d, (Error){};
}
```

`read_offset` returns `0, 1` for `Z` or `z`; for `+` or `-` it needs `hh:mm` (6 bytes) and takes `:ss` too when byte 6 is `:` and 9 bytes are left. It checks hours 0 to 23, minutes and seconds 0 to 59, which `is_valid` cannot see once they are summed, and returns `0, 0` otherwise.

### DateTime::format

`format` asserts `is_valid(self)`, then writes `YYYY-MM-DDThh:mm:ss` by `write_digits` and the separators at fixed positions 4, 7, 10, 13 and 16. For a nonzero `nanosecond` it writes `.` and nine digits, then steps back over trailing `0`s. Then `write_offset`, then a null byte. It returns the length without the null.

### Doc comments

Every declaration gets a doc comment in the layouts of [docs/conventions.md:352](docs/conventions.md#L352), with `Cost:` on every function, internal ones included. The struct comments say what a value is and what its zero value means. These are the facts each must state:

| Declaration | Description and contract | Cost |
|---|---|---|
| module | rewrite the description, at most 60 words: `Instant`, `Duration` and its units, `sleep`; `Time`, a reading of the wall clock; `DateTime`, its fields at a UTC offset; RFC 3339 text by `DateTime::format` and `DateTime::parse`. Keep the `time_it` example. | — |
| `BUFFER_SIZE` | the `//` comment of Public API | — |
| `Time` | a reading of the wall clock, Unix time in nanoseconds, leap seconds not counted; the span 1677-09-21T00:12:43.145224192Z to 2262-04-11T23:47:16.854775807Z; the clock can step when the system's time is set, so measure with `Instant`; the zero value, `{}`, is 1970-01-01T00:00:00Z | — |
| `DateTime` | the calendar fields of a moment in the proleptic Gregorian calendar, in local time at `offset`; the fields' rule, by reference to `Time::from`; the zero value is no valid date | — |
| `Time::now` | reads `CLOCK_REALTIME` | one `clock_gettime`, usually answered in user space through the vDSO, which the C library and the kernel decide; a multiply and an add |
| `Time::from_unix` | `since_epoch`: the time since 1970-01-01T00:00:00Z, negative before | none: the value is the field |
| `Time::unix` | returns the time since 1970-01-01T00:00:00Z; `b.unix() - a.unix()` is the time from `a` to `b` | a load |
| `Time::from` | Returns: `Time`, the zero `Time` on failure; `Error`: `INVALID_TIME` when a field breaks the rule (list it), `OUT_OF_RANGE` for a leap second or a moment outside a `Time`'s span | `days_from_civil`'s arithmetic, a handful of multiplies and adds, one 64×64→128-bit multiply and two compares; no libc call |
| `Time::local_offset` | the offset of the system's time zone at this time, in seconds east of UTC; the C library reads `TZ`, else `/etc/localtime`, at its first use in the process; call `tzset` after changing `TZ` | one `localtime_r`, whose cost glibc decides: a lock and a search of the zone's transitions, and reading the zone file at the first call |
| `DateTime::from` | `t`; `offset`: seconds east of UTC, 0 (its default) for UTC; above -86,400 and below 86,400, debug builds assert it | two divisions by constants, done as multiplies, and `civil_from_days`'s: about ten multiplies and shifts; no libc call, lock or branch |
| `DateTime::parse` | the grammar, the lowercase letters and the space; digits past the ninth dropped; Returns: `DateTime`, the zero `DateTime` on failure; `Error`: `INVALID_TIME` for any other text or fields that break the rule | one pass over `text`; a compare, a multiply and an add per digit; no allocation or locale |
| `DateTime::format` | `out`: room for `BUFFER_SIZE` bytes; the text, then a null; the fraction rule; the offset forms; this `DateTime` must be valid, debug builds assert it; Returns: `size_t`, the length without the null | per digit, a division by 10 done as a multiply; at most eight compares for trailing zeros; no allocation or locale |
| `DateTime::weekday` | Returns: `int32_t`, 1 for Monday to 7 for Sunday; must be valid, debug builds assert it | `days_from_civil`'s arithmetic and a remainder by 7 |

`civil_from_days` and `days_from_civil` end with `See: written from Neri and Schneider, "Euclidean affine functions and their application to calendar algorithms", Software: Practice and Experience 53 (2023), the 32-bit to_date (to_rata_die).` as a plain-text note, with the arXiv address, `https://arxiv.org/abs/2102.06959`.

---

## Ordered Implementation Steps

Work in the worktree `.worktrees/std-time-calendar` on `feature/std-time-calendar`, with absolute paths. Build it first: `make PROFILE=release`.

1. **Error code.** In `lib/std/error.cove`, add `INVALID_TIME = 11` after `NULL_BYTE` ([:63](lib/std/error.cove#L63)) with the comment of Public API; add `[INVALID_TIME] = "invalid date or time",` after `[NULL_BYTE]` ([:108](lib/std/error.cove#L108)); in `message`'s doc comment ([:83](lib/std/error.cove#L83)), add `"invalid date or time"` as the last text. In `tests/std/source/error_test.cove`, add `INVALID_TIME` to the import list ([:9-12](tests/std/source/error_test.cove#L9)), a line `test::equal_c_text(error::message((Error){ INVALID_TIME, STD }), "invalid date or time");` after the `NULL_BYTE` one ([:94](tests/std/source/error_test.cove#L94)), and in `codes_outside_the_table_get_the_generic_text` change code 11 and its text to 12 ([:100](tests/std/source/error_test.cove#L100)).
    - Check: in `tests/std`, `build/release/cove test --filter error_test` (by the worktree's absolute path) passes.

2. **Declarations.** In `lib/std/time.cove`: change the `std::libc::stdint` import ([:25](lib/std/time.cove#L25)) to the list `{ int32_t, int64_t, uint32_t, uint64_t, INT64_MIN, INT64_MAX }`; extend the `std::libc::time` import's comment with `struct tm, localtime_r and CLOCK_REALTIME`; add `import std::libc::stddef { size_t };`, `import std::libc::assert;`, `import std::error { Error };` and `import std::string { Str };`; then a blank line and the export line of Public API with the comment `// Importers get size_t, int32_t, time::Error and Str, the types the calendar functions take and return.` Add the `BUFFER_SIZE` enum after the units' enum, the constants of Implementation, then `Time` and `DateTime` after `sleep`, each with its doc comment.
    - Check: in `tests/std`, `cove check` with the worktree's `build/release/cove` reports nothing.

3. **Helpers and conversions.** Add the helpers of Implementation in the table's order, then `impl DateTime` with `from` and `weekday`, then `impl Time` with `now`, `from_unix`, `unix`, `from` and `local_offset`. Rewrite the module doc comment as the doc-comment table says.

4. **Text.** Add `read_offset` and `write_offset` among the helpers, and `parse` and `format` to `impl DateTime`, after `from`.
    - Check: `wc -l lib/std/time.cove` grows by about 590 lines; Verification 1's formulas give at most 230 and 650.

5. **Tests.** Add the tests of Expected Behaviour to `tests/std/source/time_test.cove`, after the existing ones. Add imports: `std::libc::stdlib` (`setenv`), `std::string { Str }`, `std::error`, and the C names `gmtime_r`, `timegm`, `tzset` and `struct tm`, which `std::libc::time as libc_time` already gives.
    - Check: in `tests/std`, `cove test --filter time_test` passes, then `cove test --release --cflag -UNDEBUG --filter time_test`.

6. **API reference.** `make PROFILE=release api-docs`, which rewrites `docs/api/std/time.md` and `docs/api/std/error.md`.
    - Check: `python3 tools/docs/gen_api.py --doc-format build/release/cove std::time std::error` prints nothing.

7. **Documents.** Make every change of Documentation Impact, the decision files included.
    - Check: `make docs` builds with `--strict`; `make test ONLY='docs/std/time.md*'` compiles `docs/std/time.md`'s whole-file blocks.

8. **Benchmark inputs.** In `bench/compare/source/foreign.h`, add to the enum ([:16](bench/compare/source/foreign.h#L16)) `TIME_TEXT_STRIDE = 40, // room for a time's RFC 3339 text and a null byte: time::BUFFER_SIZE`, and to `Inputs`, right after `text_stride` ([:52](bench/compare/source/foreign.h#L52)):

    ```c
    const int64_t *times;             // time: number_count Times, nanoseconds from 1970 to 2100, each nanosecond odd
    const char *time_texts;           // time: the UTC RFC 3339 text of times[i], null-terminated, at i * TIME_TEXT_STRIDE
    const size_t *time_lengths;
    ```

    Add the same three fields at the same place to Rust's `Inputs` ([bench/compare/rust/src/lib.rs:72](bench/compare/rust/src/lib.rs#L72)) and Zig's ([bench/compare/zig/compare.zig:40](bench/compare/zig/compare.zig#L40)). In `bench/compare/source/harness.cove`, add `static int64_t times[NUMBER_COUNT];`, `static char time_texts[NUMBER_COUNT][TIME_TEXT_STRIDE];` and `static size_t time_lengths[NUMBER_COUNT];` after `double_lengths` ([:91](bench/compare/source/harness.cove#L91)); fill them in `make_numbers` ([:232](bench/compare/source/harness.cove#L232)): `times[i] = (int64_t)(random_bits(i + 2 * NUMBER_COUNT) % TIME_SPAN) | 1;`, where the new `static constexpr uint64_t TIME_SPAN` is 130 years of 365.25 days in nanoseconds, then `time_lengths[i] = time::DateTime::from(time::Time::from_unix(times[i])).format(time_texts[i]);`; and point `inputs` at them after `.text_stride` ([:433](bench/compare/source/harness.cove#L433)). Every time's text is then 30 bytes, its fraction nine digits, since the last is odd, so every contender writes the same text.

9. **Benchmark contenders.** Declare the three foreign loops in `foreign.h` beside their kinds: `cxx_format_rfc3339`, `rust_format_rfc3339`, `rust_parse_rfc3339`. Then:
    - `bench/compare/source/time_test.cove` (create, license header, a `//` comment naming the works and contenders as `fmt_test.cove`'s does): `std_format_rfc3339` (`DateTime::from(Time::from_unix(in.times[i % in.number_count])).format(text)` into a local `char text[TIME_TEXT_STRIDE]`, `bench::keep` of the text and the length each iteration, the last text copied into `in.out` with its length in `in.out_len`); `c_format_rfc3339` (`gmtime_r` of the whole seconds, then one `snprintf` of `"%04d-%02d-%02dT%02d:%02d:%02d.%09dZ"`, the same way); `std_parse_rfc3339` (`DateTime::parse` of text `i % number_count`, then `Time::from`, summing `unix()` into `in.result`, ending the process through an `ensure` as `os_test.cove`'s does on an `Error`); `c_parse_rfc3339` (`sscanf` with `"%4d-%2d-%2dT%2d:%2d:%2d.%9d%c"` into a `struct tm`, the year less 1900, the month less 1, then `timegm`, checking 8 conversions and `'Z'`, summing the nanoseconds the same way). `[[bench]] void formats_rfc3339()` and `[[bench]] void parses_rfc3339()` each call `harness::measure` once per contender, with the work names `DateTime::format, RFC 3339` and `DateTime::parse, RFC 3339`. `[[test]] void rfc3339_works_alike()` runs every loop for n = 1 and 3 and checks that each format loop leaves std's text and each parse loop std's sum, as `processes_work_alike` does.
    - `bench/compare/cxx/compare.cpp`: `extern "C" void cxx_format_rfc3339(Inputs *in, size_t n)`: `std::format_to_n(text, TIME_TEXT_STRIDE - 1, "{:%FT%TZ}", std::chrono::sys_time<std::chrono::nanoseconds>{std::chrono::nanoseconds{t}})`, a null after it, then `keep` and the copy into `in->out` as the others. Add `#include <chrono>` and `<format>`. No C++ parse contender.[^bench-contenders]
    - `bench/compare/rust/Cargo.toml`: `jiff = { version = "=0.2.37", default-features = false, features = ["std"] }` among the dependencies, in name order; then `cargo +1.89 build --offline --release` in `bench/compare/rust` once, which adds jiff and jiff-core to `Cargo.lock` from cargo's cache, and keep that `Cargo.lock`. In `lib.rs`: `rust_format_rfc3339` (`jiff::Timestamp::from_nanosecond(t as i128)`, then `write!` of its `Display` into a `&mut [u8]` over a 40-byte stack array) and `rust_parse_rfc3339` (`str::from_utf8_unchecked` of the text, `.parse::<jiff::Timestamp>()`, `as_nanosecond() as i64` summed), in the style of the neighbouring `fmt` loops.
    - No Zig contender: Zig 0.17.1's standard library has no RFC 3339 text.[^bench-contenders]
    - Check: build the archives as `run.py`'s `build_foreign` does, then in `bench/compare`, `cove test --filter rfc3339` passes.

10. **Measure.** Run the two benchmarks and the same-answer test in every variant of `make bench-compare` (std at `-O2`, at `-O3`, compiled by clang 22, and the contenders, in both flag sets), by the method of `plans/implemented/std-path-normalize-speed.md`'s Implementation Notes: a scratch script imports `bench/compare/run.py` and runs its `main()` with `--filter rfc3339` added to each `cove test`, alone on a quiet machine, under the session's heavy-work lock if one is in use. Add the printed rows of the two works to each table of `docs/performance/results.md`, after the `fmt` rows, and a header line saying that they come from a later run of their own, with its date. Record every figure in `## Implementation Notes`. If a ratio is below 1 beyond the spreads at the default flags, record it there and in `docs/performance/limits.md`, and report it; do not change the design to chase it.

11. **Full test.** One `make test` at the very end, through the guard, as the user's guarded-test-runs rule says. `make test-checked` is not run: nothing under `src/` changes.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `lib/std/time.cove` |
| Modify | `lib/std/error.cove` |
| Modify | `tests/std/source/time_test.cove` |
| Modify | `tests/std/source/error_test.cove` |
| Modify | `docs/api/std/time.md` (generated) |
| Modify | `docs/api/std/error.md` (generated) |
| Modify | `docs/std/time.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/rationale/the-standard-library.md` |
| Modify | `docs/performance/results.md` |
| Modify | `docs/performance/contenders.md` |
| Modify, only if step 10 finds a ratio below 1 | `docs/performance/limits.md` |
| Modify | `ROADMAP.md` |
| Modify | `.agents/ssot/time.md` |
| Modify | `.agents/ssot/errors.md` |
| Modify | `.agents/ssot/benchmarks.md` |
| Modify | `.agents/ssot/README.md` |
| Create | `bench/compare/source/time_test.cove` |
| Modify | `bench/compare/source/foreign.h` |
| Modify | `bench/compare/source/harness.cove` |
| Modify | `bench/compare/cxx/compare.cpp` |
| Modify | `bench/compare/rust/Cargo.toml` |
| Modify | `bench/compare/rust/Cargo.lock` |
| Modify | `bench/compare/rust/src/lib.rs` |
| Modify | `bench/compare/zig/compare.zig` |

---

## Expected Behaviour

All unit-testable in `tests/std/source/time_test.cove`, but the benchmark figures. Each table is one table-driven test. Times are written as RFC 3339 for reading; the tests build them with `Time::from_unix`.

**Conversions, `DateTime::from(t, offset)`:**

| `t.unix()` | `offset` | Fields | `weekday()` |
|---|---|---|---|
| 0 | 0 | 1970-01-01 00:00:00.000000000, offset 0 | 4 (Thursday) |
| -1 | 0 | 1969-12-31 23:59:59.999999999 | 3 |
| 1798020000123000000 | 3600 | 2026-12-23 11:00:00.123000000, offset 3600 | 3 (Wednesday) |
| 1798020000123000000 | -2670 | 2026-12-23 09:15:30.123000000, offset -2670 | 3 |
| `INT64_MIN` | 0 | 1677-09-21 00:12:43.145224192 | 2 |
| `INT64_MAX` | 0 | 2262-04-11 23:47:16.854775807 | 5 |
| `INT64_MAX` | 86399 | 2262-04-12 23:47:15.854775807 | 6 |

**Against glibc, every day:** for each day `k` from -106,751 (1677-09-22) to 106,750 (2262-04-10), the second `k * 86400 + (k * 7919 mod 86400)` and the nanosecond `(k mod 1000) * 1000003`: `DateTime::from` gives `gmtime_r`'s year, month, day, hour, minute and second; `weekday()` is `tm_wday`, with Sunday 7; `Time::from` gives the `Time` back; and `timegm` of the `struct tm` gives the second back. Name the test `conversions_match_gmtime_on_every_day`.

**`Time::from` errors:** the table of "Two error codes", plus: the zero `DateTime` `{}` gives `INVALID_TIME`; `nanosecond` 1,000,000,000 gives `INVALID_TIME`; `offset` 86,400 gives `INVALID_TIME`; `0000-01-01T00:00:00Z` gives `OUT_OF_RANGE`; `2262-04-11T23:47:16.854775807Z` gives `INT64_MAX`, and one nanosecond later `OUT_OF_RANGE`. On every failure the `Time` is the zero `Time`.

**`format`:**

| `t.unix()`, `offset` | Text | Length |
|---|---|---|
| 0, 0 | `1970-01-01T00:00:00Z` | 20 |
| -1, 0 | `1969-12-31T23:59:59.999999999Z` | 30 |
| 1798020000500000000, 0 | `2026-12-23T10:00:00.5Z` | 22 |
| 1798020000123000000, 3600 | `2026-12-23T11:00:00.123+01:00` | 29 |
| 1798020000000000001, -2670 | `2026-12-23T09:15:30.000000001-00:44:30` | 38 |
| `INT64_MIN`, 0 | `1677-09-21T00:12:43.145224192Z` | 30 |

`format` of a hand-built `DateTime` with second 60, `2016-12-31T23:59:60Z`, writes that text. The byte after the text is a null.

**`parse`:** the table of "parse reads RFC 3339's date-time", with each successful row's fields checked and each failure's zero `DateTime`; plus `""`, `"2026-12-23"`, `"2026-12-23T10:00:00+01"`, `"+2026-12-23T10:00:00Z"` and `"2026-13-01T00:00:00Z"`, each `INVALID_TIME`.

**Round trip:** for 1,000 `Time`s from the splitmix64 of `fmt_test.cove` over the whole span, at offsets 0, 3600, -2670, 50,400 (+14:00) and -43,200: `parse` of `format`'s text gives the same fields, and `Time::from` of them the same `Time`.

**Wall clock:** `Time::now().unix()` is within one second of `timespec_get`'s `TIME_UTC`, read just before; `Time::from_unix(x).unix() == x` for 0, -1, `INT64_MIN` and `INT64_MAX`.

**Local offset** (each test runs in its own process, so `setenv` touches no other test): after `setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1)` and `tzset()`, `local_offset()` is 3600 at 2026-01-15T12:00:00Z (`Time::from_unix(1768478400 * time::SECOND)`) and 7200 at 2026-07-15T12:00:00Z (1784116800); after `setenv("TZ", "LMT0:44:30", 1)` and `tzset()`, it is -2670, and `format` of `DateTime::from(t, t.local_offset())` ends in `-00:44:30`. A POSIX `TZ` rule needs no tz database on the machine.

**Errors:** `error::message` of `INVALID_TIME` is `"invalid date or time"`; code 12 in `STD` gets the generic text.

**Benchmark (manual, step 10):** `rfc3339_works_alike` passes in every variant; the rows exist in every table of `docs/performance/results.md`.

---

## Verification

1. **Size:** `git diff --numstat main -- lib/std` gives at most 650 added lines. `git diff -U0 main -- lib/std | grep '^+[^+]' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` gives at most 230.
2. **Layouts:** `python3 tools/docs/gen_api.py --doc-format build/release/cove std::time std::error` prints nothing, with `PKG_CONFIG_PATH` as `make test` sets it.
3. **No libc calendar calls in the conversions:** `grep -n 'gmtime\|timegm\|mktime\|strftime\|strptime' lib/std/time.cove` finds nothing; `grep -n 'localtime_r' lib/std/time.cove` finds the one call in `local_offset`.
4. **Tests:** steps 1 and 5's runs, then step 11's `make test`, which runs std's tests in every configuration, UBSan and QEMU included, compiles the documents' whole-file blocks and every `Example:` block, checks `docs/api/` and builds the website strictly.
5. **The guide's example, by hand:** `stamp.cove` from `docs/std/time.md`, run with `cove run stamp.cove` in a scratch directory, prints the local time in RFC 3339 and the minutes to the meeting.
6. **Greps:** `grep -n 'Calendar time and ISO 8601 are still to come' docs/std/time.md` finds nothing; `grep -n 'calendar time' ROADMAP.md` finds no "to come" or "Left" mention of it.

---

## Documentation Impact

- **`docs/std/time.md`**: the opening paragraph names the new parts and says the module passes on `size_t`, `int32_t`, `Error` and `Str`. New sections after "Sleeping", in this order:
    - **Wall-clock time:** `Time`, Unix time in nanoseconds, its span and zero value; `now`, `from_unix` and `unix`; the clock steps when the system's time is set, so a duration is measured with `Instant`, and `b.unix() - a.unix()` is a `Duration`.
    - **Dates and times:** `DateTime`'s fields and their rule (the table of "One rule says which DateTime is valid"); `DateTime::from` and `Time::from`, the two error codes with three rows of their table; `weekday`; the zero `DateTime` is no date.
    - **RFC 3339 text:** `format` with three rows of the format table and `BUFFER_SIZE`; `parse`'s grammar with four rows of its table; then this example:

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
            size_t len = time::DateTime::from(now, now.local_offset()).format(text);

            io::printf("now %.*s, the meeting in %lld minutes\n", (int)len, text,
                       (long long)((start.unix() - now.unix()) / (60 * time::SECOND)));

            return 0;
        }
        ```

    - **Local time:** `local_offset`, `TZ` and `/etc/localtime`, `tzset` after a change of `TZ`.
    - **Limits** (replacing the first sentence of today's): a `Time` spans 1677 to 2262; a leap second parses but has no `Time`; `-00:00` reads as `Z`; digits past the ninth are dropped; no named time zones; no other ISO 8601 forms (basic format, dates or times alone, week dates, durations). Keep the paragraph on other clocks through `std::libc::time`.
- **`docs/std/README.md`** ([:24](docs/std/README.md#L24)): `` - [`std::time`](time.md), clocks and calendar time: `Instant`, `Duration` in nanoseconds and `sleep`; the wall clock's `Time`, `DateTime` fields and RFC 3339 text. ``
- **`docs/from-c.md`**, after the `nanosleep` row ([:213](docs/from-c.md#L213)), three rows in the table's form, linking `rationale/the-standard-library.md`: `clock_gettime(CLOCK_REALTIME, &t)` → `time::Time::now()`; `gmtime_r` and `strftime`, or `snprintf` for the fraction → `time::DateTime::from(t).format(text)`; `strptime` or `sscanf`, then `timegm` → `time::DateTime::parse(text)`, then `time::Time::from(d)`.
- **`docs/rationale/the-standard-library.md`** ([:13](docs/rationale/the-standard-library.md#L13)): `` - `std::time`: the monotonic clock, lengths of time and sleeping, the wall clock, calendar dates and RFC 3339 text. ``
- **API reference:** `make PROFILE=release api-docs` (step 6).
- **`docs/performance/contenders.md`**: add glibc's `gmtime_r`, `snprintf`, `sscanf` and `timegm` to the glibc row; a row for libstdc++ 13's `std::format` of a `sys_time` (compiled with the run's flags); a row for the crate jiff 0.2.37, `Timestamp`'s `Display` and `FromStr`, with no default features.
- **`docs/performance/results.md`**: step 10.
- **`ROADMAP.md`**:
    - the intro list ([:5](ROADMAP.md#L5)): `` `std::time` (clocks, durations, calendar time and RFC 3339 text) ``;
    - the status table's Tier 2 row ([:22](ROADMAP.md#L22)), What is left: `` `std::random`, `std::thread`, `std::net` ``;
    - the `std::time` row ([:108](ROADMAP.md#L108)): Status `Done`; Contents: "A monotonic clock, durations, calendar time, ISO 8601 formatting and parsing. Built: the monotonic clock and durations (`plans/implemented/std-time-clock.md`); the wall clock's `Time`, `DateTime` and RFC 3339 text, the ISO 8601 profile in common use (`plans/implemented/std-time-calendar.md`).";
    - the order list ([:327](ROADMAP.md#L327)): move `std::time`'s calendar time from Left to Done, naming the plan.
- **`.agents/ssot/time.md`**: the summary line adds `Time` on `CLOCK_REALTIME`, `DateTime`, RFC 3339 text and `INVALID_TIME`, and drops "calendar time later". Decisions: add the user's decisions 1, 3 and 4 above, with their dates (2026-12-23 for 4). Plan choices: a paragraph "Plan choices of `plans/implemented/std-time-calendar.md` (2026-12-23), not the user's and open to change:" with each Architecture Decision in one sentence. Known gaps, replacing "None of its own …": the span; leap seconds have no `Time`; `-00:00` reads as offset 0; no named zones; `local_offset` reads the zone once per process unless `tzset` runs.
- **`.agents/ssot/errors.md`**: after the `NULL_BYTE` sentence, "`INVALID_TIME` (11) in `STD`, from plan `std-time-calendar` (2026-12-23), a plan choice: a text that is not RFC 3339 or fields that name no date and time, with the text `"invalid date or time"`; a real moment a `Time` cannot hold is `OUT_OF_RANGE` ([Time](time.md))."
- **`.agents/ssot/benchmarks.md`**: a sentence in the plan choices: the two RFC 3339 works over 1,024 times from 1970 to 2100, odd nanoseconds so every side writes nine digits, against `gmtime_r` and `snprintf`, `sscanf` and `timegm`, libstdc++'s `std::format` and jiff 0.2.37; no C++ parse row (libstdc++ 13), no Zig row (no RFC 3339 text in its standard library); jiff joins the pinned crates.
- **`.agents/ssot/README.md`**: the Time line takes the new summary line.
- **Not changed:** the spec, the tour and `docs/conventions.md`, which cover the language and how Cove is written; the README's feature list, which names `std::time` already; `ARCHITECTURE.md`, as no compiler stage changes; `mkdocs.yml`, as no page is added.

---

## Potential Challenges

- **Two modules end in `time`.** Inside `std::time`, C's names stay unqualified. `time_test.cove` already imports `std::libc::time as libc_time`; the new tests call `gmtime_r` and the rest unqualified through it.
- **`strptime` is hidden.** Under `-D_DEFAULT_SOURCE`, glibc declares `strptime` only with `_XOPEN_SOURCE`, so neither the tests nor the C contender use it; `sscanf`, `timegm`, `gmtime_r` and `tm_gmtoff` are visible (checked with the main tree's cove, 2026-12-23).
- **The same-answer test needs equal texts.** Every input's nanosecond is odd, so no contender trims a trailing zero; jiff and `std::format` were checked to print `2026-12-23T10:00:00.123456789Z` for 1798020000123456789.
- **`Cargo.lock` must change offline.** Cargo's cache holds jiff 0.2.37 and jiff-core 0.1.1; `cargo build --offline` adds them without the network. `run.py` lists crates from `Cargo.lock`, so the results header names jiff with no code change.
- **`Inputs` is repeated by hand.** The three new fields go after `text_stride` in `foreign.h`, `lib.rs` and `compare.zig` alike; Zig's size check catches a miss there, and the same-answer test a miss in Rust.
- **`TZ` in tests.** `cove test` runs each test in its own process, so `setenv` and `tzset` in one test leave the others alone.

---

## Critical Files

- [lib/std/time.cove](lib/std/time.cove): `Instant`, the precedent for `Time`, and the module this plan extends.
- [lib/std/fmt.cove:160-190](lib/std/fmt.cove#L160) and [:1533-1565](lib/std/fmt.cove#L1533): the buffer and parse precedents, with their doc comments.
- [lib/std/error.cove:52-109](lib/std/error.cove#L52): std's codes and `message`'s table.
- [docs/conventions.md](docs/conventions.md): names, the order of a file's parts, doc-comment layouts, numbers.
- [tests/std/source/time_test.cove](tests/std/source/time_test.cove) and [tests/std/source/fmt_test.cove](tests/std/source/fmt_test.cove): the test file to extend and the splitmix64 the round trip reuses.
- [bench/compare/source/fmt_test.cove](bench/compare/source/fmt_test.cove) and [bench/compare/source/os_test.cove](bench/compare/source/os_test.cove): the shapes of a benchmark file, its loops and its same-answer test.
- `plans/implemented/std-path-normalize-speed.md`, Implementation Notes: how to run only some works in every variant.
- [docs/std/fs.md](docs/std/fs.md) and [docs/std/time.md](docs/std/time.md): the guide pages' layout.
- [.agents/ssot/time.md](.agents/ssot/time.md) and [.agents/ssot/errors.md](.agents/ssot/errors.md): the decision files to extend.

---

## Non-Goals

- **Named time zones** (the tz database, `America/New_York`): a reader of `/usr/share/zoneinfo` is a module of its own size; `local_offset` covers the system's zone.[^local]
- **Other ISO 8601 forms**: the basic format (`20261223T100000Z`), a date or a time alone, week and ordinal dates, ISO 8601 durations (`PT5M`), years past 9999. RFC 3339 is the form protocols and data formats use.
- **Other text formats**: HTTP's IMF-fixdate, RFC 2822, `strftime` patterns. `weekday` gives what IMF-fixdate needs when a later plan adds it.
- **Calendar arithmetic** such as adding a month, or days between dates: `Time` plus a `Duration` covers fixed lengths, `Time::from_unix(t.unix() + d)`.
- **File times in `std::fs`**: plan std-path-and-fs decided `fs::Metadata` has no modification time; a later plan can add one as a `Time`.
- **`Builder` and `Writer` appends** for times.[^no-builder]
- **SWAR or SIMD parsing**: the fixed positions take one compare per byte; a faster parser waits for step 10's figures.

---

## Notes

[^budget]: The estimate, from a draft of the code: imports, the export line and constants 14; the two structs 14; `whole_seconds`, `is_leap_year` and `days_in_month` 18; the two calendar functions 25; `write_digits`, `read_digits`, `write_offset` and `read_offset` 50; `is_valid` 6; `DateTime::from`, `parse`, `format` and `weekday` 60; `Time`'s five functions 33; `error.cove` 2. That is 222 code lines. Doc comments for 19 functions, the structs and the module add about 300 lines, and blank lines about 70.

[^span]: A wider `Time`, seconds and nanoseconds in two fields as Rust's `SystemTime` and Go's `time.Time` hold them, would reach past 9999, but a difference would no longer be one subtraction giving a `Duration`, and every function would carry the pair. libstdc++'s `system_clock::time_point` is the same 64-bit nanosecond count, with the same span. Texts outside the span still parse into a `DateTime`.

[^datetime-text]: A `Time::parse` returning a `Time` and the offset would fail on texts that are valid RFC 3339, such as the `9999-12-31T23:59:59Z` many databases use for "no end", and on leap seconds. Reading into `DateTime` keeps every valid text exact, and `Time::from` then says plainly that a `Time` cannot hold it. The common case costs one more call.

[^zero-value]: The conventions ask for a valid zero value or a static `make` ([docs/conventions.md:550](docs/conventions.md#L550)). A valid zero `DateTime` would need months and days counted from 0, which no reader of a date expects. `DateTime::from` and `DateTime::parse` are its builders, and a designated initializer names every field, so `{}` is never the way one is made.

[^invalid-time]: `INVALID_NUMBER` means "a text that is not a number"; a timestamp with a bad separator or February 30 is not that, and `message` would print a wrong reason. `OUT_OF_RANGE` already means "a number the type cannot hold", which is exactly a moment outside a `Time`'s span; a leap second is a moment Unix time cannot hold either.

[^neri-schneider]: Cassio Neri and Lorenz Schneider, "Euclidean affine functions and their application to calendar algorithms", Software: Practice and Experience 53 (2023), arXiv 2102.06959. Their algorithms take fewer operations than Howard Hinnant's `civil_from_days` and `days_from_civil`, which the brief proposed, and replace their divisions by multiplies and shifts; libstdc++'s `<chrono>` (from GCC 12) and the Linux kernel's `time64_to_tm` (2021) use them. Ben Joffe's 2025 algorithm claims a faster `to_date`; it is newer and no major library uses it yet, so step 10 measures this choice against libstdc++ and jiff instead. Writing from the paper's equations copies no project's code, so no licence notice is needed; the `See:` notes name the paper.

[^no-gmtime]: glibc's `gmtime_r` and `timegm` lock the time-zone lock on every call, work in whole seconds and `struct tm`, and `timegm` normalizes fields out of range instead of reporting them. The arithmetic is about 25 lines, so the conversions are built in Cove, as decision 3 allows when no libc facility fits.

[^offset-seconds]: Local mean time offsets have seconds, and some lasted into a `Time`'s span: Liberia kept -00:44:30 until 1972. Minutes would make `DateTime::from(t, t.local_offset())` wrong by up to 30 seconds there. RFC 3339 has no seconds in an offset; Python's `isoformat` and JavaScript's Temporal write `±hh:mm:ss` for them, and every whole-minute offset, which is every offset in use today, stays RFC 3339.

[^fraction]: The shortest text that reads back is the rule `std::fmt` follows for floats. jiff and Go's `RFC3339Nano` also trim trailing zeros. A fixed precision would need a parameter on every call.

[^local]: glibc's `localtime_r` initializes the zone at its first call in the process and not again, as POSIX allows; `localtime` calls `tzset` every time, which reads `TZ` again. `tm_gmtoff` is in POSIX.1-2024 and in glibc under `_DEFAULT_SOURCE`. Reading the tz database in Cove, as Go and jiff do, would give named zones and conversions in both directions; it is a module of several hundred lines with its own file format, outside this plan.

[^no-builder]: `std::fmt` has appends because numbers are written in many places in a line. A time is usually written once per line, and the buffer and one `append` cost the same as an inherent impl on `Builder` would, with no code in std.

[^bench-contenders]: libstdc++ 13, the C++ library of `docs/performance/results.md`, has no `std::chrono::parse`, which GCC 14 adds; libstdc++ 13's `std::format` of a `sys_time` compiles under clang 20 and prints the same text (checked 2026-12-23). Zig 0.17.1's `std.time.epoch` gives the fields of a day by a loop per year and writes no text, so there is no Zig counterpart. C's `strptime` is hidden under `-D_DEFAULT_SOURCE`, so the C parse contender is the common `sscanf` and `timegm`.

---

## Implementation Notes

- **Drift from the plan's base (adapting, not redesign).** The plan was drafted against main 914027c7; the branch starts at 3114e644, where std::net, std::random, std::thread and the std::posix socket modules had landed. `INVALID_ADDRESS` took code 11, so by user decision 6 `INVALID_TIME` is 12, and `codes_outside_the_table_get_the_generic_text` checks code 13 (it already checked 12, past `INVALID_ADDRESS`). `message`'s doc comment, its table and the error test add the code after `INVALID_ADDRESS`. The bench files (`foreign.h`, `lib.rs`, `compare.zig`, `compare.cpp`, `Cargo.toml`, `Cargo.lock`, `harness.cove`) and the documents' module lists carry std::random's and std::thread's lines; the new lines sit beside them. `.agents/ssot/errors.md` and `time.md` say 12, and why.
- **`DateTime::parse` builds its fields with a designated initializer** (`{ .year = read_digits(p, 4), … }`) where the plan's code listed them in order: a single-file build, as `make test` compiles the guide's `stamp.cove`, passes `-Wextra`, whose `-Wmissing-field-initializers` rejects the positional form that leaves `nanosecond` and `offset` out. The conventions prefer the designated form anyway.
- **`is_leap_year`** is written `(year & (year % 100 == 0 ? 15 : 3)) == 0`, one remainder by 100 and a mask, the plan leaving its form open ("the Gregorian rule"); it equals the rule for every year of 0 to 9999, as the test against glibc on every day of a `Time`'s span shows. `read_digits` accumulates in `uint32_t`, so a non-digit byte, which wraps far above 9, never overflows a signed value before `-1` is returned.
- **Precondition sentences** of `format` and `weekday` stand in their descriptions, the conventions' place for a contract on `self`; the plan's table listed them among the facts each comment states without placing them.
- **Tests.** Every row of Expected Behaviour is a test in `tests/std/source/time_test.cove`, with a few rows more: Feb 29 of a leap year, offsets ±86,400, a negative second, a `-05:00` format row, `+23:59` parsing at 9999-12-31, `…+01:00:` (a colon with no seconds), `2026-02-30`, a non-digit in the hour, and a wrong `T`. `offset_defaults_to_utc` checks the default argument. `cove check` of a single test file cannot run (a `[[test]]` file needs its project), so step 2's check became the test runs. All 19 tests of `time_test` pass in debug, `--release` and `--release --cflag -UNDEBUG`, written before the code and first failing to compile; `error_test` passes 10 of 10. `fmt/std`, `tools/style_check.py lib/`, `api-docs`, `api/examples`, `api/posix-gnu`, `docs/std/time.md`'s two whole-file blocks and `make docs` pass; `gen_api.py --doc-format build/release/cove std::time std::error` prints nothing; `stamp.cove` run by hand printed `now 2026-12-23T10:00:31.965346439+01:00, the meeting in 0 minutes`.
- **Size** (Verification 1, against the start point 3114e644, as `main` has moved): 590 added lines in `lib/std` (587 in `time.cove`, 3 in `error.cove`), within 650; 229 code lines, within 230.
- **`Cargo.lock`** gained 182 lines, not only jiff and jiff-core: cargo locks every optional and target-specific dependency of jiff (jiff-static, portable-atomic, serde_core, defmt, syn and the rest), though the build with `features = ["std"]` compiles only jiff and jiff-core. `cargo +1.89 build --offline --release` resolved them from the cache, and `run.py`'s `--offline --locked` builds pass.
- **Benchmark environment.** The worktree has no `build/bench-deps` or `build/simdutf`, so the runs used `ZIG=/opt/zig/build/stage3/bin/zig`, simdutf from the main tree's `build/simdutf` and cglm and glm from the std-thread worktree's `build/bench-deps`, the Makefile's pinned releases; the clang 22 cove was built in the worktree's `build/compare-clang22` as `make bench-compare` builds it.
- **docs/performance/results.md** gains the rows in the two tables `run.py` prints, after the `fmt` rows; the third table, default-no-runtime-simd, holds the whole-array math works alone, so it gets none.
- **ROADMAP.md's tier 2 order** also lists `std::thread` as done: its sentence still named it among what is left, though its row says done, and the edit to that sentence would otherwise have kept the error.
- **Measurement (step 10).** One run on 2026-12-23 at 864b56f1 (the branch's code and benchmark, before the notes and results), every variant of `make bench-compare` (std at `-O2`, at `-O3`, compiled by clang 22, the contenders, and Rust on LLVM 20, in both flag sets), but only the two RFC 3339 benchmarks and `rfc3339_works_alike`: a scratch script imported `bench/compare/run.py` and ran its `main()` with `--filter rfc3339` added to each `cove test`, under the exclusive benchmark lock, with no other make, cove, clang, cargo or zig job running at its start. `rfc3339_works_alike` passed in all eight variant runs. Figures in ns per time (std, std -O3, std clang 22; contender; Rust LLVM 20; ratio, contender over std):
    - default: format 23.54 / 23.67 / 19.12 against `gmtime_r` and `snprintf` 140.91 (5.98); `std::format` 185.28 (7.89, std 23.49); jiff `Display` 30.37, LLVM 20 30.30 (1.29, std 23.56). parse 20.93 / 20.59 / 20.51 against `sscanf` and `timegm` 200.62 (9.58); jiff `FromStr` 28.43, LLVM 20 25.49 (1.36, std 20.90).
    - x86-64-v3: format 23.44 / 23.97 / 19.95 against 141.20 (6.02); `std::format` 184.03 (7.89); jiff 31.25, LLVM 20 31.69 (1.31). parse 21.97 / 21.93 / 21.32 against 201.96 (9.19); jiff 27.71, LLVM 20 25.47 (1.28).
    - **Again after the audit's fix (the figures `results.md` and ROADMAP.md quote),** the same way, on 2026-12-23 at f60ec377 with the round-2 doc and style changes uncommitted, which change no code; `rfc3339_works_alike` passed in all eight runs:
        - default: format 23.70 / 23.69 / 19.30 against `gmtime_r` and `snprintf` 144.85 (6.11); `std::format` 183.36 (7.76, std 23.62); jiff `Display` 30.18, LLVM 20 29.98 (1.28, std 23.52). parse 21.81 / 21.35 / 20.77 against `sscanf` and `timegm` 200.15 (9.18); jiff `FromStr` 27.88, LLVM 20 25.79 (1.31, std 21.35).
        - x86-64-v3: format 23.43 / 23.69 / 19.85 against 139.23 (5.94); `std::format` 181.43 (7.76); jiff 30.74, LLVM 20 32.00 (1.31). parse 19.73 / 20.34 / 19.38 against 204.70 (10.4); jiff 28.20, LLVM 20 25.17 (1.44).
    - Every ratio is above 1 in both runs, so `docs/performance/limits.md` is unchanged. The plan's Non-Goals left SWAR parsing and faster digit writing until these figures; std is already the fastest of every contender, so neither was tried.
- **Pending the user's review: `run.py`'s crate list.** `describe_setup` lists every crate of `Cargo.lock`, and jiff's lock entries bring crates the build never compiles (defmt, serde_core, syn, thiserror and the rest), so the printed header of this run names them as libraries of the comparison. `results.md` keeps its 2026-12-10 header and names only jiff and jiff-core in the line for these rows, but the next full refresh would print the longer list. The structural fix is for `run.py` to list the crates the build resolves, from `cargo tree --offline --edges normal` or `cargo metadata`'s resolve for the build's features, rather than from `Cargo.lock`; it is outside this plan's files, so it is left for the user.
- **Audit round 1, BLOCKING 1 (fixed): a second of 60 anywhere.** The plan's rule table allowed second 60 at any minute, so `parse` took `2026-06-15T10:20:60Z`, which RFC 3339 rejects, and `Time::from` then said `OUT_OF_RANGE`, "a real moment a `Time` cannot hold", the wrong cause. Invariant restored: `is_valid` remains the one statement of which fields name a moment, and a second of 60 names one only where UTC puts a leap second, after 23:59:59 UTC on a month's last day. Its readers are `Time::from` (which then gives `INVALID_TIME` for a misplaced 60 and `OUT_OF_RANGE` only for a real leap second), `parse`, and the debug asserts of `format` and `weekday`; `DateTime::from` never makes a 60, so `format` of what it gives is unaffected. The fix adds `shifted_seconds`, the UTC seconds of a `DateTime` on the shifted day count, which `Time::from` now calls in place of its own two lines, so the one sum serves both, and `is_leap_second`, which asks of the second before it that it ends a UTC day and that the next day is a 1st. Tests first: six `Time::from` rows (2016-12-31T23:59:60Z and 2017-01-01T00:59:60+01:00 and 2016-06-30 give `OUT_OF_RANGE`; 10:20:60Z, 2026-06-15T23:59:60Z, 23:59:60+01:00 and 23:15:60 at -00:44:30 give `INVALID_TIME`) and three `parse` rows failed before the fix and pass after it, in debug and `--release --cflag -UNDEBUG`. The doc comments of `second`, `Time::from`, `parse` and `format`, the guide's field table and the time decision file say where a 60 is valid. The same round's factual corrections in doc comments: `Time::from`'s Cost says three compares, not two, and the shift makes day numbers positive from March of -32,800 on, not from its January.
- **Pending the user's review: size.** With the fix, Verification 1 gives 237 code lines, 7 past the budget of 230, and 627 lines in all, within 650. The 8 lines are `shifted_seconds` and `is_leap_second`, less the two lines of `Time::from` that `shifted_seconds` replaced; the alternative, checking only the minute of the day, would fit the budget but still call 23:59:60Z on a day that ends no month `OUT_OF_RANGE`.
- **Audit round 2: converged, no BLOCKING finding.** Two of its advisories were factual or convention faults and were fixed with the derived artefacts: `is_valid`'s Cost says seventeen compares, which it makes, not sixteen; and the multi-line statements of `tests/std/source/time_test.cove` and `bench/compare/source/time_test.cove` get the blank lines `docs/conventions.md` asks for (`tools/style_check.py` now finds nothing in either). `docs/api/` was regenerated and the benchmark measured again, as above.
- **Audit final round: no BLOCKING finding.** Three of its advisories were factual faults and were fixed: `format`'s Cost says at most nine compares for the trailing zeros, which a nanosecond of 100,000,000 makes, not eight; `DateTime::from`'s Cost says divisions and remainders by constants, not two divisions, as it also splits the second of the day; `parse`'s doc comment now says that `±hh:mm:ss` is read past RFC 3339 rather than presenting it as part of RFC 3339's grammar; and `cxx_format_rfc3339` takes the length from `format_to_n`'s `out`, the bytes written, not its `size`, the length before truncation. The plan's cost table carries the first two miscounts; it is left as drafted. Its other advisories are left for the user: the precedent of `std::net`, which reads text with a module function `parse_address` where `std::time` has a static `DateTime::parse`; a `docs/rationale/` page for `std::time`, which `std::random` has none of either; `-00:00` read as offset 0, which RFC 3339 gives the meaning of an unknown local offset; and no test of `DateTime::from` at `INT64_MIN` with offset -86,399.
- **`run.py` lists the crates the build compiles** (user decision, 2026-12-23, after the run): `cargo tree --offline --locked -e normal` replaces reading every `name` of `Cargo.lock`, whose jiff entries list optional crates the build never compiles (defmt, serde_core, syn and others).
