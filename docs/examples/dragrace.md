# dragrace: count sieve passes

`dragrace` is an entry for [Dave Plummer's language drag race](https://github.com/PlummersSoftwareLLC/Primes), which compares programming languages by one task. Each program finds the prime numbers up to 1000000 with the sieve of Eratosthenes, again and again for five seconds. The one that makes the most passes wins.

```cove
// dragrace.cove
import std::cli { Arg, Args };
import std::error { Error };
import std::fmt;
import std::io;
import std::list { List };
import std::slice { Slice };
import std::time;
import std::types { int64_t, size_t, uint8_t };

// What the rules of the race ask for.
static constexpr int64_t RACE_SECONDS = 5;
static constexpr size_t RACE_LIMIT = 1000000;

// So many primes there are up to the limit.
static constexpr size_t RACE_PRIMES = 78498;

// An hour is more than anyone waits for.
static constexpr int64_t MAX_SECONDS = 3600;

// The numbers in one byte of the wheel sieve. Only the 8 in RESIDUES can be
// prime, as 2, 3 and 5 divide the others.
static constexpr size_t WHEEL = 30;
static const uint8_t RESIDUES[8] = { 1, 7, 11, 13, 17, 19, 23, 29 };

// The bit of each residue, and 0 for the numbers that have none.
static const uint8_t WHEEL_BITS[WHEEL] = {
    [1] = 1, [7] = 2, [11] = 4, [13] = 8,
    [17] = 16, [19] = 32, [23] = 64, [29] = 128,
};

// The multiples of a prime below this are crossed off as a pattern, in
// steps of as many bytes as an AVX2 register holds.
static constexpr size_t PATTERN_PRIMES = 128;
static constexpr size_t VECTOR = 32;

// What the race needs of a sieve.
trait Racer {
    const char *algorithm() const;
    Error prepare(size_t limit);    // on a sieve that is {}
    void run();
    bool is_prime(size_t number) const;
    void free();
}

// Eight multiples of a prime that follow each other, each with its byte in
// the sieve and its bit there.
struct Multiples {
    size_t at[8];
    uint8_t masks[8];
}

// Crosses off multiples of a prime up to the end, from the first eight on.
// The next eight are prime bytes further on, with the same bits.
static void cross_off_steps(Slice<uint8_t> bytes, Multiples first,
                            size_t prime) {
    size_t step = 0;

    for (; first.at[7] + step < bytes.len; step += prime) {
        for (size_t i = 0; i < 8; i++) {
            bytes.data[first.at[i] + step] |= first.masks[i];
        }
    }

    for (size_t i = 0; i < 8 && first.at[i] + step < bytes.len; i++) {
        bytes[first.at[i] + step] |= first.masks[i];
    }
}

// Bit i stands for the odd number 2 * i + 1, in byte i / 8. It is set once
// the number is crossed off, so a new sieve is all zeros.
struct OddSieve {
    List<uint8_t> bytes;
    size_t limit;
}

impl Racer for OddSieve {
    const char *algorithm() const {
        return "base";
    }

    Error prepare(size_t limit) {
        self.limit = limit;

        return self.bytes.resize(limit / 16 + 1, 0);    // 8 odd numbers each
    }

    void run() {
        for (size_t n = 3; n * n <= self.limit; n += 2) {
            if (!self.is_prime(n)) {
                continue;
            }

            Multiples first = {};

            // From the square on, the odd multiples are n bits apart.
            for (size_t i = 0; i < 8; i++) {
                size_t bit = n * n / 2 + i * n;
                first.at[i] = bit / 8;
                first.masks[i] = (uint8_t)(1 << (bit % 8));
            }

            cross_off_steps(self.bytes, first, n);
        }
    }

    bool is_prime(size_t number) const {
        size_t i = number / 2;
        bool left = (self.bytes[i / 8] >> (i % 8) & 1) == 0;

        return number == 2 || (number > 2 && number % 2 == 1 && left);
    }

    void free() {
        self.bytes.free();
    }
}

// Byte i stands for the numbers from WHEEL * i on, with a bit for each that
// 2, 3 and 5 do not divide. A bit is set once its number is crossed off.
struct WheelSieve {
    List<uint8_t> bytes;
    size_t limit;
}

// Crosses off the multiples of a small prime, and the prime itself. They
// repeat after prime bytes, so a pattern of prime vectors fits everywhere.
[[cpu("x86-64-v3")]]
static void cross_off_pattern(Slice<uint8_t> bytes, size_t prime) {
    uint8_t space[PATTERN_PRIMES * VECTOR] = {};
    Slice<uint8_t> pattern = space[:prime * VECTOR];

    for (size_t r = 0; r < 8; r++) {
        size_t multiple = prime * RESIDUES[r];

        for (size_t i = multiple / WHEEL; i < pattern.len; i += prime) {
            pattern[i] |= WHEEL_BITS[multiple % WHEEL];
        }
    }

    for (size_t begin = 0; begin < bytes.len; begin += pattern.len) {
        size_t left = bytes.len - begin;
        size_t size = left < pattern.len ? left : pattern.len;

        for (size_t i = 0; i < size; i++) {
            bytes.data[begin + i] |= pattern.data[i];
        }
    }
}

// Eight multiples of a prime that have a bit in the wheel sieve, to start
// with. Some may lie below its square, and are crossed off already.
static Multiples first_in_wheel(size_t prime) {
    Multiples first = {};

    for (size_t r = 0; r < 8; r++) {
        size_t multiple = prime * (prime / WHEEL * WHEEL + RESIDUES[r]);
        first.at[r] = multiple / WHEEL;
        first.masks[r] = WHEEL_BITS[multiple % WHEEL];
    }

    return first;
}

impl Racer for WheelSieve {
    const char *algorithm() const {
        return "wheel";
    }

    Error prepare(size_t limit) {
        self.limit = limit;

        return self.bytes.resize(limit / WHEEL + 1, 0);
    }

    void run() {
        auto bytes = self.bytes.as_slice_mut();

        for (size_t n = 7; n * n <= self.limit; n += 2) {
            if (!self.is_prime(n)) {
                continue;
            }

            if (n < PATTERN_PRIMES) {
                cross_off_pattern(bytes, n);
                bytes[n / WHEEL] ^= WHEEL_BITS[n % WHEEL];    // put it back
            } else {
                cross_off_steps(bytes, first_in_wheel(n), n);
            }
        }
    }

    bool is_prime(size_t number) const {
        uint8_t bit = WHEEL_BITS[number % WHEEL];
        bool left = bit != 0 && (self.bytes[number / WHEEL] & bit) == 0;

        return number == 2 || number == 3 || number == 5 ||
               (number > 1 && left);
    }

    void free() {
        self.bytes.free();
    }
}

// Makes new sieves until the time is up, and prints the line of the race.
// Returns false, after a message, when the last sieve is wrong.
static (bool, Error) race<S: Racer>(time::Duration duration) {
    S sieve = {};
    defer sieve.free();
    int passes = 0;
    time::Duration taken = 0;
    time::Instant start = time::Instant::now();

    do {
        sieve.free();
        sieve = (S){};
        Error e = sieve.prepare(RACE_LIMIT);

        if (e.failed()) {
            return false, e;
        }

        sieve.run();
        passes++;
        taken = start.elapsed();
    } while (taken < duration);

    size_t primes = 0;

    for (size_t n = 2; n <= RACE_LIMIT; n++) {
        primes += sieve.is_prime(n) ? 1 : 0;
    }

    stderr.printf("dragrace: %s: %zu primes up to %zu\n",
                  sieve.algorithm(), primes, RACE_LIMIT);

    if (primes != RACE_PRIMES) {
        stderr.printf("dragrace: there are %zu\n", RACE_PRIMES);

        return false, (Error){};
    }

    io::printf("cove_%s;%d;%.6f;1;algorithm=%s,faithful=yes,bits=1\n",
               sieve.algorithm(), passes, (double)taken / time::SECOND,
               sieve.algorithm());

    return true, stdout.flush();
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};
    int64_t seconds = RACE_SECONDS;
    bool good = true;

    if (args.next(&arg)) {
        int64_t number, Error e = fmt::parse_int(arg.text);
        good = !e.failed() && number >= 0 && number <= MAX_SECONDS;
        seconds = number;
    }

    if (!good || args.next(&arg)) {
        stderr.write_line("usage: dragrace [seconds]");

        return 2;
    }

    bool done, Error e = race<OddSieve>(seconds * time::SECOND);

    if (done && !e.failed()) {
        done, e = race<WheelSieve>(seconds * time::SECOND);
    }

    if (e.failed()) {
        stderr.printf("dragrace: %s\n", e.message());
    }

    return done && !e.failed() ? 0 : 1;
}
```

## Running it

The race allows optimization, so build the program with `-O3`:

```text
$ cove run --cflag -O3 dragrace.cove
dragrace: base: 78498 primes up to 1000000
cove_base;27357;5.000129;1;algorithm=base,faithful=yes,bits=1
dragrace: wheel: 78498 primes up to 1000000
cove_wheel;153531;5.000045;1;algorithm=wheel,faithful=yes,bits=1
```

`dragrace` has two sieves, and each races for five seconds. Their lines have the form that the race asks for: a label, the passes, the seconds they took, the number of threads and three tags. Your numbers of passes will differ.

An argument changes the seconds. With 0, each sieve makes a single pass:

```console
$ cove run dragrace.cove 0 | cut -d ';' -f 1,2,4,5
dragrace: base: 78498 primes up to 1000000
dragrace: wheel: 78498 primes up to 1000000
cove_base;1;1;algorithm=base,faithful=yes,bits=1
cove_wheel;1;1;algorithm=wheel,faithful=yes,bits=1
$ cove run dragrace.cove 0 > /dev/full; echo $?
dragrace: base: 78498 primes up to 1000000
dragrace: No space left on device
1
```

`/dev/full` acts like a full disk: `dragrace` fails and says why, instead of losing its result in silence.

## Why it is built this way

- **Two sieves, as the race has two kinds of rules.** `algorithm=base` must find every prime from 3 on in the sieve, and cross off its multiples one by one. `algorithm=wheel` may know the smallest primes in advance. Both are `faithful`: every pass makes a new sieve, whose memory is allocated while the program runs.
- **Each step crosses off eight multiples.** A loop that crosses off one multiple at a time spends much of its work on counting and jumping. Eight multiples of a prime further on, the bits have the same place in their bytes. So `cross_off_steps` works out eight bytes and eight masks once, and then moves them all on by as many bytes as the prime. In the base sieve, that gave about a third more passes on our machine. Both sieves share the function.
- **The wheel sieve stores fewer numbers.** Of every 30 numbers, only 8 are not divisible by 2, 3 or 5. They fit in one byte, so the whole sieve takes 33 KB instead of 63 KB, and there is less to cross off.
- **Small primes become patterns.** The multiples of a prime repeat after as many bytes as the prime. `cross_off_pattern` builds the pattern once and lays it over the sieve, many bytes at a time. That gave about 30% more passes. [`[[cpu]]`](../spec/7-18-copies-per-instruction-set.md) compiles the function for AVX2 too, and the program uses that copy where the processor can. So it needs no `-march` flag.
- **A trait joins the two.** `race` is generic over `Racer`, so both sieves are timed and checked by the same code, and the C compiler still sees which sieve it calls.
- **The answer is checked, outside the timed part.** A fast sieve that is wrong is worth nothing. `race` counts the primes of the last sieve after it has read the clock.

The ideas of the wheel sieve come from msubra's [C entry](https://github.com/PlummersSoftwareLLC/Primes/tree/drag-race/PrimeC/solution_2), which made about as many passes as ours on the same machine.

## Main modules used

- [std::list](../std/list.md): the memory of the sieves.
- [std::slice](../std/slice.md): the bytes and patterns.
- [std::time](../std/time.md): `Instant`, for a clock that only goes forward.
- [std::fmt](../std/fmt.md#parsing-numbers): reading the seconds.
- [std::cli](../std/cli.md): the argument.
