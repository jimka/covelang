# Arrays as slices

An array becomes a `std::slice::Slice`, a pointer and a length, where the compiler sees that a slice is wanted. A `Slice<T>` becomes a `Slice<const T>` there. On a slice, `s[i]` reads element `i`, with its index checked in every build. On a `Str`, std's view of a text, `s[i]` reads byte `i` and `s[a:b]` gives a part, checked in the same way. Rules: [spec 7.14](../spec/7-14-arrays-as-slices.md).

```cove
// sums.cove
import std::io;
import std::slice { Slice };

static const int primes[] = { 2, 3, 5, 7 };

long total(Slice<const int> s) {
    long sum = 0;

    for (size_t i = 0; i < s.len; i++) {
        sum += s[i];
    }

    return sum;
}

int main() {
    int counts[] = { 1, 2, 3 };
    Slice<int> all = counts;

    io::printf("%ld %ld\n", total(primes), total(all));

    return 0;
}
```
```c
// generated C, abridged
static const int sums__primes[] = {2, 3, 5, 7};
long sums__total(struct std__slice__Slice__const_int s) {
    long sum = 0;
    for (size_t i = 0; i < s.len; i++) {
        sum += std__slice__Slice___at__const_int(&s, i, "sums.cove", 11)[0];
    }
    return sum;
}
int main(void) {
    int counts[] = {1, 2, 3};
    struct std__slice__Slice__int all = { counts, 3 };
    std__io__printf("%ld %ld\n", sums__total((struct std__slice__Slice__const_int){ sums__primes, 4 }),
                   sums__total(((union { struct std__slice__Slice__int from; struct std__slice__Slice__const_int to; }){ all }).to));
    return 0;
}
```

`x[a:b]` gives the elements from `a` up to `b` as a slice, on an array or a slice. `x[:b]`, `x[a:]` and `x[:]` leave a bound out. Cove checks the bounds in every build. On an array with constant bounds, `x[a:b]` is a brace list that the compiler checks when compiling: a constant that a static initializer can hold. Otherwise it calls `slice` or `slice_from` with the call's place:

| Cove, in `sums.cove`, with `static int keep[6]`, `int counts[4]` and `size_t n`, on line 30 | Generated C |
| --- | --- |
| `static Slice<int> part = keep[1:3];` | `static struct std__slice__Slice__int sums__part = { (sums__keep) + (1), (3) - (1) };` |
| `Slice<int> mid = counts[1:n];` | `struct std__slice__Slice__int mid = std__slice__Slice___slice__int(&(struct std__slice__Slice__int){ counts, 4 }, 1, n, "sums.cove", 30);` |

std keeps its functions that take a pointer and a length. Beside each one that takes a typed array the caller owns, std adds a version that takes a slice. The new version is a `Slice` method, `a[:].heapsort(compare)`, or has the function's name with `_slice`, `f.read_line_slice(line)`. So no existing call changes.

**Why.** A slice exists to prevent one mistake: an array's length written by hand beside it. Such a length is written as in `{ counts, sizeof(counts) / sizeof(counts[0]) }`, or kept as a count that drifts from the array. The compiler can count it where the slice is made. `*s.at(i)` was the checked form, and it was longer to write than the unchecked `s.data[i]`, so code took the unchecked one. `s[i]` makes the checked form the short one.

Every language with built-in slices turns an array into a slice without its length written: Go, Rust, Zig, D, Odin and C3. Rust, Zig, D and C3 do it implicitly. All of them index a slice with `[]`.

The bounds of a sub-range, `f(a + i, j - i)`, are the second place where a hand-written length goes wrong. `x[:]` gives a slice where no target type is written, as with `auto` or a receiver. `slice` checks in every build, so that the check of `s[i]` can trust a slice's length. Unchecked, `s[0:9]` on four elements would make a slice whose `s[6]` passes its check and reads past the array.

`Str` has the same forms for the same reason: what a reader writes first, `word[0]` and `word[0:3]`, should work and be checked. `Str::slice` checked nothing before. It now does, as `s[a:b]` is `s.slice(a, b)`, and `s[i]` trusts the length that `slice` gave. Where the bounds are proven and a measurement shows the check, `(Str){ s.data + a, b - a }` is the unchecked form.

**Cost.** None for the conversions: the length is a constant, and the `const` conversion is a union read that compiles to nothing. The index check costs this much, as measured in `research/language-slices.md`, section 4:

| Code | Cost of the index check |
| --- | --- |
| A loop up to `s.len` | nothing, since clang removes the check |
| A binary search | about 4 to 5% |
| A gather by data-dependent indices | about 55% |

`s.data[i]` skips the check where the index is already proven. A sub-slice costs two compares and a cold call. Clang removes the compares and the call when it can prove the bounds. On an array with constant bounds, a sub-slice costs nothing at all.

On a `Str`, a loop up to `s.len` over `s[i]` takes as long as one over `s.data[i]`. The check of `slice` is in std's own functions too, which call it. This is their time before and after, in a program built in the release profile on a Ryzen 9 7900 with clang 20.1:

| Work | `slice` unchecked | `slice` checked |
| --- | --- | --- |
| `cut` at each space, per word | 3.68 ns | 3.68 ns |
| `cut` at each comma and `ascii::trim`, per field | 4.62 ns | 3.74 ns |
| `utf8::decode` and `rest.slice(n, rest.len)`, per 2-byte character | 1.09 ns | 1.19 ns |
| `path::file_name`, `extension` and `parent`, per path | 8.3 ns | 8.3 ns |
| `path::normalize`, per path | 10.5 ns | 8.8 ns |
| `utf8::validate` of 60 kB of 2-byte characters | 2.45 µs | 2.45 µs |
| `fmt::parse_int`, per number | 3.18 ns | 3.22 ns |

Where the checked form is faster, the compiler laid the code out differently; the check itself gains nothing. A walk that shortens its text by a few bytes a step pays about 0.1 ns a step.

**Not chosen.**

- New type syntax, `T[]`, `[]T` or `T a[..]`: `Slice<T>` already is the type. And C readers read `T[]` as an array parameter, which is a pointer.
- The check under `asserts`, off in release builds, which the research report recommended: Cove checks a slice's index in every build, as users of slices expect (user decision, 2026-12-10).
- A profile key to turn the check off: `s.data[i]` is the unchecked form, per access, where the index is proven. A key can come later if a real program needs it.
- `as_const()` calls for the `const` conversion at every call: noise for a conversion C itself makes for pointers. `as_const()` stays for other places.
- `ops::Index`, a trait for `[]` on any type: it needs traits with associated types, for the element type (spec 8.7).
- `x[a..b]` for sub-slices: the lexer reads `1..3` as one preprocessing number (`research/language-slices.md`, section 5.5).
- An inclusive end, as C3 has: with an exclusive one, `x[a:b]` holds `b - a` elements and `x[:n]` the first `n`.
- `slice` checked under `asserts` only: a sub-slice longer than its array would make every later `s[i]` check trust a wrong length.
- An unchecked `Str::slice` beside a checked `s[a:b]`: the two would differ on a `Str` and agree on a `Slice`, and a view with a wrong length made by one would pass the other's check.
- `[]` on a `String`: it is an error that names the type. Index `s.as_str()`, taken once before a loop.
- `x[a:b] = s` copying elements, as Python's slice assignment: a sub-slice is a new slice, as in Go, so it is no lvalue, and a copy stays a call.
