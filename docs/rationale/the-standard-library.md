# The standard library

`std` has these modules, each documented in [the reference](../std/README.md):

- `std::libc`: the C standard library.
- `std::types`: the type names and their limits, with names for vector types.
- `std::math`: linear algebra over the vector and matrix types, in `float` and `double`.
- `std::io`: files and streams, as methods on `FILE`.
- `std::fs`: the file system, by path.
- `std::path`: paths as text, split, joined and normalized with no system call.
- `std::os`: processes and the environment.
- `std::net`: TCP and UDP sockets and address resolution.
- `std::cli`: command-line arguments.
- `std::time`: the monotonic clock, lengths of time and sleeping, the wall clock, calendar dates and RFC 3339 text.
- `std::random`: a seedable generator and the operating system's random bytes.
- `std::thread`: threads, mutexes, condition variables and atomics.
- `std::string`: byte strings.
- `std::text`: UTF-8 and ASCII over byte strings, with `std::text::simdutf`, the simdutf binding.
- `std::encoding`: hexadecimal, URL encoding and base64.
- `std::error`: the error type.
- `std::mem`: allocation.
- `std::slice`: typed arrays as a pointer and a length.
- `std::list`: containers.
- `std::pool`: handles and slot pools.
- `std::heap`: priority queues.
- `std::deque`: a double-ended queue in one ring buffer.
- `std::hash`: hashing.
- `std::sort`: sorting and binary search.
- `std::map`: hash maps.
- `std::set`: hash sets.
- `std::ordered`: ordered maps and sets.
- `std::bitset`: bit sets.
- `std::fmt`: numbers as text and back.
- `std::test`: what unit tests call.
- `std::bench`: what benchmarks call.

```cove
// fileio.cove
import std::io;

int main() {
    stdout.write_line("hi");

    return stdout.flush().failed();
}
```
```c
// generated C, abridged
[[maybe_unused]] static inline struct std__error__Error std__io__File__flush__inline__(std__io__File *self) {
    return fflush(self) == EOF ? std__error__from_errno__inline__() : std__io__File___earlier_failure__inline__(self);
}
int main(void) {
    std__io__File__write_line__inline__(stdout, (struct std__string__Str){ "hi", sizeof("hi") - 1 });
    return std__error__Error__failed__inline__((struct std__error__Error[1]){ std__io__File__flush__inline__(stdout) });
}
```

**Why.** The standard library follows one rule: a wrapper is its C call and a test of its result, and checks, locks or allocates nothing more. `File`'s `flush`, `close` and `rewind` ask one thing more, `ferror`: C's `fclose` can succeed after a write that failed, and the program would never hear of the lost data. C's `rewind` returns nothing and clears the stream's error indicator, so Cove's calls `fseek`, which reports its failure, and `clearerr`. A `FileWriter` is a buffer, not a wrapper: it calls stdio, and so locks its stream, only when it drains. The functions of `std::io` are `inline`, so `stdout.flush()` costs what `fflush(stdout)`, `ferror(stdout)` and a test of their results cost.

**Cost.** None beyond the C call and the test of its result that C code makes anyway, from `-O1` up, except one `ferror` in each `flush`, `close` and `rewind`. `errno` is read only after a failure, any other `ferror` only after a read reports end of file or an error, and `open_file`'s `Mode` is one load from a table. At `-O0` a file that calls a wrapper keeps a copy of it. A module you do not import adds nothing. `inline` is a hint, so what to inline is still the C compiler's choice.

`std::math` is inline vector code with no allocation. Its `float` 4×4 inverse has an AArch64 form of its own, and `normalize_fast` uses the processor's reciprocal square root estimate on x86-64 and AArch64. Its whole-array functions, such as `Vec3f::normalize_all`, ask an x86-64 processor for AVX2, since a default build would otherwise take up to twice the time. They leave FMA out, so their results in one build have the same bits on every x86-64 processor. Its sine and cosine, `Mat4d::rotation`'s aside, ask for AVX2 and FMA, as glibc's `sinf` and `sin` do: 31 to 42 % less time for `Vec4f` and `Vec4d` on a processor with both. Their last bits then depend on the processor, within their stated errors, unless the build defines `COVE_STD_NO_RUNTIME_SIMD`.

**Not chosen.**

- A runtime with buffering, locking or allocated error objects of its own: it would make every program pay for what some need. `FileWriter`'s buffer is the caller's, used only by a program that asks for it.
- An option table with callbacks for `std::cli`: Cove has no closures, so each option would need a function of its own and a pointer to the program's state. `std::cli::parser`'s table holds typed pointers instead. `Item::option("-n", &times)` names the variable, whose type says how the text is read, and the compiler checks that it can be. `Args` stays beside it, for a program that needs no table: its `if` chain already says which options take a value.
- A `from_url` that passes a damaged escape through, as browsers do: a program that receives `100%`, or a text cut off inside an escape, would never hear that it is damaged. One that wants the browser's behaviour takes the text as it stands when the call fails.
- SIMD base64 in `std::encoding`: `std::text::simdutf` has it, for more processors than std's target files would cover. The two modules share their names and their answers, so a program that needs the speed changes its import line. SIMD code may come later without a change to the API.
- A profile key for turning run-time SIMD selection off: std's target files already choose by `#if` on the compiler's macros. A build's `cflags` reach both the C compiler and the `#if` lines, so `-DCOVE_STD_NO_RUNTIME_SIMD` needs no compiler change. A key would add driver code only to pass the same `-D` on.
