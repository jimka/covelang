# std::random

[The standard library](README.md)

`std::random` is random numbers: `Rng`, a seedable generator with unbiased bounded integers, fractions, bytes and
shuffles, and `fill_entropy`, the operating system's random bytes. It calls `getrandom` from `sys/random.h` and passes
on none of its names. [The `std::random` reference](../api/std/random.md) gives each declaration with its cost.

```cove
// dice.cove
import std::io;
import std::random;

int main() {
    random::Rng rng, random::Error e = random::Rng::from_entropy();

    if (e.failed()) {
        return 1;
    }

    int faces[] = { 1, 2, 3, 4, 5, 6 };

    rng.shuffle(faces);
    io::printf("rolled %d, then %d\n", (int)(1 + rng.below(6)), faces[0]);

    return 0;
}
```

## Generators

An `Rng` is a xoshiro256++ generator: 256 bits of state, with a period of 2^256 − 1. Make one of two ways:

- `random::Rng::make(seed)` for a repeatable sequence: the same seed gives the same numbers in every run, so a seeded
  test or simulation can be run again.
- `random::Rng::from_entropy()` for a different sequence each run, seeded from `fill_entropy`. It returns an `Error`
  too, which fails only when the operating system gives no random bytes.

The zero value, `{}`, is not seeded: debug builds stop at its first use, and release builds give 0 forever. A seed's
numbers are fixed, from every method, on every target and in every Cove version. For the same seed, `bits` and `fill`
give the words and bytes of Rust's `SmallRng::seed_from_u64` and Zig's `DefaultPrng.init`, `below` the integers of
Zig's `uintLessThan`, and `fraction` the fractions of Rust's `random::<f64>`; shuffles differ from both.

Every method steps the state, so pass an `Rng *` to a function that draws numbers, and keep one generator per thread:
an `Rng` takes no lock. A copy of an `Rng` continues the same sequence by itself.

## Numbers

- `rng.bits()` gives 64 random bits, for the whole range of `uint64_t`.
- `rng.below(n)` gives an integer from 0 to `n - 1`, each value exactly equally likely, by Lemire's method: one
  multiply, and a second draw with odds of at most `n / 2^64`. `n` must be above 0. Unlike `rand() % n`, it has no
  bias.
- `rng.fraction()` gives a `double` in [0, 1): 53 random bits times 2^-53, so 0 can occur and 1 cannot.
  `rng.fraction_float()` does the same for `float`, with 24 bits.

A range is a line of arithmetic over these. A signed range from `low` to `high`, both included, for `high - low` below
`INT64_MAX`, and a `double` from `a` to `b`:

```cove
int64_t roll = low + (int64_t)rng.below((uint64_t)(high - low) + 1);
double x = a + (b - a) * rng.fraction();
```

## Bytes and shuffles

`rng.fill(items)` fills an array or a slice of any type with random bytes: each 8 bytes are the next `bits()` in
little-endian order, and a tail of 1 to 7 bytes takes the low bytes of one more. Fill only a type for which any bytes
are a value, such as an integer: not a `bool` or a pointer.

`rng.shuffle(items)` puts the elements in a random order, each order equally likely, by Fisher–Yates. It takes a
`Slice<T>`, so an array, a `Slice` and a container's `as_slice_mut()` all convert:

```cove
int cards[52];
List<Card> deck = {};

rng.shuffle(cards);
rng.shuffle(deck.as_slice_mut());
```

## Entropy

`random::fill_entropy(items)` fills an array or a slice with random bytes from the operating system, good for keys,
tokens and seeds, where `Rng`'s numbers are not. The elements are of the types that `fill` takes. It calls `getrandom`
until the array is full, again after a signal and after a short read. It blocks only before the kernel's pool is first
initialized after boot. It returns errno's `Error` when `getrandom` fails, such as `ENOSYS` on a kernel older than Linux
3.17.

## Limits

- `Rng` is not cryptographic: a few of its outputs predict the rest. Use `fill_entropy` for secrets.
- There is no global generator. A program makes its own and passes it on.
- There is no jump-ahead for parallel streams. Seed each thread with `from_entropy` or with a seed of its own.
- There are no distributions other than uniform.
- `getrandom` comes from the C libraries of Linux and the BSDs, not from POSIX.
- `fill`'s bytes assume a little-endian target, as every target std builds for is.
