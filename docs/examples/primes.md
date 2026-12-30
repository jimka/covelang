# primes: list prime numbers

`primes` prints the prime numbers between two numbers, or only counts them. The range can start anywhere up to 9223372036854775807, and both ends belong to it.

```cove
// primes.cove
import std::bitset { BitSet };
import std::cli { Arg, Args };
import std::error { Error };
import std::fmt;
import std::io;
import std::libc::math { sqrt };
import std::types { int64_t, size_t, uint64_t };

// The odd numbers in one part of the sieve. Their bits take 32 KiB, which
// stay close to the processor while they are crossed off.
static constexpr size_t PART = (size_t)1 << 18;

// Takes many numbers before it is written to the output.
static constexpr size_t BUFFER_SIZE = (size_t)1 << 16;

// Bit i stands for the number 2 * i + 1 in small, and for low + 2 * i in part.
struct Sieve {
    BitSet small;    // the odd primes up to the square root of the last number
    BitSet all;      // every bit set, to begin a part with
    BitSet part;
}

// Removes every step-th bit, from a first one on.
static void cross_off(BitSet *numbers, size_t first, size_t step) {
    for (size_t i = first; i < numbers.size(); i += step) {
        numbers.remove(i);
    }
}

impl Sieve {
    // Finds the small primes, which are enough to sieve up to a number.
    Error prepare(uint64_t to) {
        // The last bit stands for the root, or for the odd number after it.
        size_t size = (size_t)sqrt((double)to) / 2 + 1;
        Error e = self.small.resize(size);

        if (!e.failed()) {
            e = self.all.resize(PART);
        }

        if (!e.failed()) {
            e = self.part.resize(PART);
        }

        if (e.failed()) {
            return e;
        }

        for (size_t i = 0; i < PART; i++) {
            self.all.insert(i);
        }

        for (size_t i = 1; i < size; i++) {
            self.small.insert(i);
        }

        // The square of 2 * i + 1 is the number of this bit.
        for (size_t i = 1; 2 * i * (i + 1) < size; i++) {
            if (self.small.contains(i)) {
                cross_off(&self.small, 2 * i * (i + 1), 2 * i + 1);
            }
        }

        return e;
    }

    void free() {
        self.small.free();
        self.all.free();
        self.part.free();
    }

    // Finds the primes among some odd numbers, of which low is the first.
    Error fill(uint64_t low, size_t size) {
        Error e = self.all.resize(size);

        if (!e.failed()) {
            e = self.part.resize(size);
        }

        if (e.failed()) {
            return e;
        }

        self.part.union_with(&self.all);
        uint64_t high = low + 2 * (uint64_t)size;
        auto walk = self.small.iter();
        size_t i = 0;

        while (walk.next(&i)) {
            uint64_t prime = 2 * (uint64_t)i + 1;
            uint64_t first = prime * prime;

            if (first >= high) {
                break;
            }

            // Smaller multiples have a smaller prime factor too.
            if (first < low) {
                first = (low + prime - 1) / prime * prime;
                first += first % 2 == 0 ? prime : 0;
            }

            cross_off(&self.part, (first - low) / 2, prime);
        }

        return e;
    }
}

// Prints the primes from one number to another, or only counts them.
static Error run(uint64_t from, uint64_t to, bool count_only) {
    Sieve sieve = {};
    defer sieve.free();
    Error e = sieve.prepare(to);
    char buffer[BUFFER_SIZE];
    io::FileWriter file = io::FileWriter::over(stdout, buffer);
    io::Writer out = file.writer();
    size_t count = 0;

    // The only even prime
    if (from <= 2 && to >= 2) {
        count = 1;

        if (!count_only) {
            out.write("2\n");
        }
    }

    uint64_t low = from < 3 ? 3 : from | 1;

    while (low <= to && !e.failed()) {
        uint64_t left = (to - low) / 2 + 1;
        size_t size = left < PART ? left : PART;
        e = sieve.fill(low, size);

        if (count_only) {
            count += sieve.part.count();
        } else {
            auto walk = sieve.part.iter();
            size_t i = 0;

            while (walk.next(&i)) {
                out.write_uint(low + 2 * i);
                out.write_byte('\n');
            }
        }

        low += 2 * (uint64_t)size;
    }

    if (count_only) {
        out.write_uint(count);
        out.write_byte('\n');
    }

    return e.failed() ? e : file.flush();
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};
    uint64_t limits[2] = {};
    size_t given = 0;
    bool count_only = false;
    bool good = true;

    while (good && args.next(&arg)) {
        if (arg.text == "-c") {
            count_only = true;
        } else if (given < 2) {
            // parse_int leaves room to add to the largest number.
            int64_t number, Error e = fmt::parse_int(arg.text);
            good = !e.failed() && number >= 0;
            limits[given] = (uint64_t)number;
            given++;
        } else {
            good = false;
        }
    }

    if (!good || given != 2) {
        stderr.write_line("usage: primes [-c] from to");

        return 2;
    }

    Error e = run(limits[0], limits[1], count_only);

    if (e.failed()) {
        stderr.printf("primes: %s\n", e.message());

        return 1;
    }

    return 0;
}
```

## Running it

```console
$ cove run primes.cove 1000000000000 1000000000100
1000000000039
1000000000061
1000000000063
1000000000091
$ cove run primes.cove -c 1 1000000
78498
```

With `-c`, `primes` prints how many there are.

## Why it is built this way

- **Small primes are enough.** A number that is not prime has a prime factor no larger than its square root. So `primes` first finds the primes up to the square root of the last number, and crosses off their multiples in the range. What is left is prime.
- **The range is sieved in parts.** The bits of one part take 32 KiB, which stay in the processor's fast memory. Counting the primes up to 1000000000 took 1.1 seconds of processor time on our machine, built with `--cflag -O2`. With one part for all numbers, it took 2.8 seconds. Parts also keep the memory small, however long the range is.
- **Only odd numbers have a bit.** That halves the work and the memory. The number 2, the only even prime, is handled alone.
- **The bits are handled many at a time.** Each part starts with every bit set. `union_with` copies them from a full set, 64 bits at a time or more. `count` and the walk through the set read whole words too.
- **The output has a buffer of its own.** `FileWriter` collects 64 KiB before it writes, so a long list needs few system calls. It also keeps the first failure. So the program tests only the result of `flush`, at the end.

## Main modules used

- [std::bitset](../std/bitset.md): the sieve.
- [std::io](../std/io.md#buffered-writes-filewriter): `FileWriter`, for the output.
- [std::fmt](../std/fmt.md#parsing-numbers): reading the two numbers.
- [std::cli](../std/cli.md): the option and the numbers.
- [std::libc::math](../std/libc.md): `sqrt`, for the last small prime.
