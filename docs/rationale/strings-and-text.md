# Strings and text

**Why.** `std::string` and `std::text` treat strings as bytes, conventionally UTF-8, with a checked `Utf8` made only by validation or by a conversion whose output is valid UTF-8. A `String` is always null-terminated, keeps short contents inline and takes its blocks from a `std::mem` allocator. A failed allocation returns `OUT_OF_MEMORY` from `std::error`, which must-use makes the caller check.

`append`'s body is small, and its growth is a call of an out-of-line function. `String` keeps its inline bytes inside the struct. With it, an `inline` growth path or an inline copy of short data made gcc 13 stop inlining `append` in measured C versions. Those versions then ran up to 1.7 times slower, in plan `string-update`'s measurements (2026-11-23, gcc 13.3 and clang 18.1).

`append` tests the heap bit once and stores the terminator before `memcpy`. It does so because a `char` store may alias the bit's word, and a terminator stored after the copy had its address loaded again after the call. With both changes, building a long string got 1.5 times faster with gcc 13.3 and clang 18.1, in plan `string-append`'s measurements (2026-11-24, Ryzen 9 7900). Growth rounds the capacity up to fill glibc's `malloc` chunk. So strings built from pieces took 4 to 9% less memory in the research report `string-performance` (2026-11-23, Ryzen 9 7900).

`utf8::validate` asks the leaf `std::text::utf8::scan` for a prefix it knows valid, and decodes the rest. On x86-64 the leaf tests whole 64-byte blocks for ASCII with SSE2. From the first block that is not all ASCII, it runs John Keiser's and Daniel Lemire's validator, simdutf's lookup algorithm, with AVX2 or SSSE3, the widest the processor runs. Each kernel skips an ASCII run in a loop of its own.

No `-march=x86-64-vN` level below v3 enables AVX2, so a default build asks the processor per call. The user decided this on 2026-12-06: compile time where the flags decide, run time where they cannot, and `COVE_STD_NO_RUNTIME_SIMD` to turn the asking off ([Instruction sets](../build/compiling.md#instruction-sets)). On AArch64 the leaf runs the validator in Neon. Elsewhere it tests ASCII in 8-byte words, 32 bytes a step, the last word overlapping.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| validating 64 KiB of ASCII with an é every 1 KiB | 542.14 ns | simdutf: 762.57 | [How std compares](../performance/results.md), default flags, each pair together |
| the same | 542.19 ns | `str::from_utf8`: 1,983.66 | the same |
| the same, before the plan | 1,960 to 1,981 ns | | plan `std-text-speed`'s measurements, 2026-12-06, Ryzen 9 7900 |
| validating 64 KiB of Cyrillic | the AVX2 kernel: 2,730 to 3,300 ns | std before the plan: 32,600 | the same |

The 1,983.66 of `str::from_utf8` is the higher of the two levels it takes between runs: 1,251.16 and 1,265.87 in its other runs at default flags. A loop of 64 bytes a step also ends a code-layout swing: the old 8-byte loop ran at half speed in builds where it crossed a 64-byte line.

`utf8::count` counts in the same leaf. On x86-64 from 32 bytes, it counts 128 bytes a step in AVX2 where the validator's kernel is AVX2, chosen in the same way, its last bytes one masked register that ends at the text's end. Elsewhere, and below 32 bytes, it counts 16 bytes a step in portable vectors, then 8-byte words with a masked last word. SSSE3 adds nothing to a count, so a processor without AVX2 runs the portable code.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| counting 64 KiB of Cyrillic | 446 to 456 ns | simdutf: 463 to 477 | [How std compares](../performance.md) |
| the same | 446 to 456 ns | Rust's `chars().count()`: 1,778 to 1,799 | the same |
| the same, by the portable vectors alone | 805 to 852 ns | | before plan `std-utf8-count-speed`, 2026-12-06, Ryzen 9 7900 |

Texts from 7 bytes up count at or close to simdutf's time, in plan `std-utf8-count-speed`'s measurements (2026-12-06). `ascii::equals_ignore_case` takes 16 bytes a step in portable vectors. On 4 KiB that takes 0.06 times the time of its byte loop, in plan `std-simd-pass-text`'s measurements (2026-12-05, Ryzen 9 7900).

`Str::find` works in three stages:

- It tests the needle's first and last bytes at its first candidate.
- It lets `memchr` skip on the rarer byte of the pair that the Rust crate `memchr`'s rank table rates rarest.
- Once candidates come closer than 512 bytes apart on average, it hands the rest to a pair search of 64 starts a step, in AVX2 when the processor has it. There, that search starts to beat `memchr` restarting at each one.

The search lives in the leaf `std::string::search`, written in vector types. On x86-64 the leaf reads `nmmintrin.h`, SSE4.2's header, for `find_any`'s byte shuffles and `pcmpestri`, which vector types cannot write. It does not read `immintrin.h`, nine times its size. A check that finds the header cache warm takes 0.05 s either way (2026-12-07, Ryzen 9 7900). A first `cove check` of a file importing `std::string`, with the release `cove`, takes:

| Header | First check |
| --- | --- |
| none | 0.31 s |
| `nmmintrin.h` | 0.59 s |
| `immintrin.h` | 2.7 to 4.8 s |

`Str::rfind` runs the same stages from the end, with a pair search of its own. `Str::find_any` compares a set of up to 3 bytes byte by byte. It looks larger ones up in Wojciech Muła's nibble tables, 32 to 128 bytes a step with AVX2, and a text below 32 bytes with SSE4.2's `pcmpestri`.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| `find`: "tehn", whose rarest bytes are frequent, nowhere in 64 KiB of words | 721.96 ns | `memchr::memmem`: 862.40 | [How std compares](../performance/results.md), default flags, each pair together |
| `find`: "the zebra" | 5,582 to 5,813 ns before the plan, 415 to 428 after it | `memchr::memmem`: 815 to 831 | plan `std-text-speed`'s measurements |
| `rfind`: "tehn" nowhere in 64 KiB of words | 725.81 ns | `memchr::memmem::rfind`: 25,762.88 | [How std compares](../performance/results.md), default flags, each pair together |
| the same | 730.97 ns | `str::rfind`: 22,768.60 | the same |
| `find_any`: none of "xyz" | 706.94 ns | `memchr::memchr3`: 633.94 | the same |
| `find_any`: none of 8 bytes | 1,461.61 ns | `strcspn`: 2,611.70 | the same |

`String`'s `compare` picks each string's layout with masks and compares 8-byte words. Plan `std-string-additions` measured `sort::sort<String>` against Rust's `sort_unstable`:

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| `sort::sort<String>`, 100,000 random strings | 5.25 ms | Rust's `sort_unstable`: 5.96 | plan `std-string-additions`'s measurements, 2026-12-06, Ryzen 9 7900 |
| the same, identifiers that share prefixes | 7.38 ms | Rust's `sort_unstable`: 6.66 | the same |

Comparisons work between any two string types and literals, in either order, by one rule: a type with an impl of `AsStr` is a string type, and a comparison of string types compares the `Str`s their `as_str()` gives ([spec 8.8](../spec/8-generics.md#88-operator-traits)). `s == "quit"` compiles to the C of `s.as_str() == "quit"`, so it costs a view and `Str`'s compare, nothing more. Two `String`s keep `String`'s own `compare`, which reads words with masks.

A value of a string type passes where a `Str` parameter is declared, by the same trait ([spec 7.7](../spec/7-7-string-literals-as-str.md)). `width(s)` with a `String s` compiles to the C of `width(s.as_str())`, `m__width(std__string__String__std__string__AsStr__as_str__inline__(&s))`: a view read by address, with no copy of the 32-byte struct. Only an argument converts, as the caller cannot free the value while the call runs. A parameter declared with a type parameter does not, so a `List<Str>` or `Map<Str, V>` never keeps a view of a `String` unless `as_str()` is written.

Bytes to write, send or hash are a `Str` too, as the same call then serves text and binary data. A literal brings its own length, so `fd.write("ping")` counts no bytes by hand. A `Slice<const char>` would name bytes as well, but a literal converts to a `Str` only. For an array of another type, `bytes_of` views the elements as the bytes they are in memory. It copies nothing: `bytes_of(numbers)` compiles to a cast and a multiply by the element's size, which is a constant.

**Cost.** A `String` is 32 bytes on 64-bit targets, with 22 inline. A program that imports `std::string` also holds the C files of `std::error`, `std::mem` and `std::list`, whose growth function its `reserve` calls.

`utf8::validate` below 64 bytes does no block work, so a short text costs the portable words. On x86-64, a text with a block that is not all ASCII costs a test of the processor's features per call of the kernel, unless the flags enable AVX2 or the build defines `COVE_STD_NO_RUNTIME_SIMD`. So does each `utf8::count` from 32 bytes, and each pair search of `Str::find`. Unless one of those holds, a program that imports `std::string` or `std::text::utf8` holds libgcc's `__cpu_indicator_init` and runs it at startup, as one that calls `crc32::update` does.

`Str::find` ranks the needle only after its first candidate fails, about 0.4 to 0.5 ns per needle byte. A program that imports `std::string` holds memchr's 256-byte rank table. Both are from plan `std-text-speed`'s measurements (2026-12-06, Ryzen 9 7900). `Str::rfind` costs what `find` does, from the end. `Str::find_any` builds its set at every call, about 1 to 4 ns. On x86-64 a text below 32 bytes costs a test of SSE4.2 per call, unless the flags enable it, as `-march=x86-64-v2` and above do, or the build defines `COVE_STD_NO_RUNTIME_SIMD`. `String`'s `compare` picks each string's layout with masks rather than a branch and compares 8 bytes a step.

**Not chosen.**

- A string type per encoding, or a trait over encodings: strings are bytes, and other encodings are handled by conversion functions.
- Aborting on a failed allocation, as rapidstring's unchecked growth effectively does: the caller gets a result it must check.
- A 40-byte `String`, the allocator pointer beside a 30-byte inline buffer: 25% larger. It is faster on strings of 23 to 30 bytes, which it keeps inline, and slower over large collections of short strings. Sorting a million short `String`s took 1.3 times as long in plan `string-update`'s measurements (2026-11-23, gcc 13.3 and clang 18.1).
- Inline compares and copies of short strings before `memcmp` and `memcpy`, as Goose does: in plan `string-update`'s measurements (2026-11-23, gcc 13.3 and clang 18.1), equality gained at most 9% with clang and 2% with gcc at `-O2`. A short copy inside `append` cost gcc its inlining.
- A 16-byte vector test for ASCII in `utf8::validate`'s portable path: it was faster on long ASCII, but it tests 16 bytes before every character. On Cyrillic it measured 1.9 times as slow as the old `validate` in plan `std-simd-pass-text`'s measurements (2026-12-05, Ryzen 9 7900). The portable path now tests words 32 bytes a step instead, and only where its first word is ASCII, which costs a non-ASCII character one 8-byte test, as before.
- An SSE2 Keiser–Lemire validator for x86-64 processors without SSSE3: SSE2 has no byte shuffle, which the lookups need, and simdutf has no such kernel either. With run-time choice, only processors from before 2006 would run it, and the SSE2 ASCII blocks already serve them for ASCII. On them, mixed text is estimated to validate up to half again as slowly, since the decoder asks `valid_prefix` at each ASCII byte and that call now tests the processor's features. It could not be measured here.
- Keiser–Lemire in portable vectors, with no target file: its three tables are looked up by an index known only at run time, which portable vector types cannot express. So it needs `pshufb` or `tbl`.
- Vectors alone for `Str::find`: 5.4 times slower than `memchr` when the needle's first byte is rare, in plan `std-simd-pass-text`'s measurements (2026-12-05, Ryzen 9 7900), as glibc's `memchr` reads 32 or 64 bytes a step.
- Two-Way for `Str::find`, which memchr's `memmem` uses for needles above 32 bytes and when its prefilter stops paying: it bounds the worst case to linear time, but it is about 150 lines. No measured row needs it, so `find`'s worst case stays `len * needle.len` (deferred by the user, 2026-12-06).
- Two-Way or Rabin–Karp for `Str::rfind`, as memchr's reverse finder `FinderRev` runs them: it has no prefilter, and took 15 to 68 times `rfind`'s time on the needles measured in plan `std-string-additions`'s measurements (2026-12-06, Ryzen 9 7900).
- `pcmpistri` for `Str::find_any`, as glibc's `strcspn` uses it: it stops at a zero byte, so it needs a terminated text, which a `Str` is not. `pcmpestri` past 31 bytes of text or 16 bytes of set: it reads 16 bytes a step where the nibble tables read 32 to 128, and holds no more than 16 bytes of set.
- `find_any`'s nibble tables written to an array and loaded as vectors: byte stores read back by one 16-byte load cannot be forwarded, so the load waits for the cache. A call on a 72-byte text took 41 cycles against about 10 with the tables built in four 64-bit integers, in the same measurements.
- A keyed `string::sort` for `String` arrays, sorting 8-byte prefixes with views and indexes and then moving the strings: in the same measurements, it was 2.3 times as fast as Rust's `sort_unstable` on random strings with its buffers reused. But it ran at 0.86 of its speed on identifiers that share prefixes with a fresh allocation per call, whose 5.6 MB cost about 2 ms in page faults. It cost about 45 more lines.
- `impl Eq<Str> for String` and an impl per pair of types, as Rust's `PartialEq<str> for String`: Cove's traits take type parameters but a type implements a trait once whatever its arguments (user decision, 2026-12-20), and the pairs grow as the square of the string types.
- Converting a `String` to `Str` wherever a `Str` is wanted, as C++'s `std::string` converts to `std::string_view`. Then `Str v = make();` and `return s;` would keep a view of a string that is freed or gone, with no borrow checker to report it. A view is written `as_str()` there, and an error's note names it.
- Converting for a parameter that a type argument makes `Str`, as a literal converts: a container's `push` or `put` would keep views of `String`s the caller frees.
