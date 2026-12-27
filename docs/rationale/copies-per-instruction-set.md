# Copies per instruction set

`[[cpu("avx2")]]` before a function compiles it once more for AVX2. Each call then runs that copy where the processor has AVX2, and the copy for the build's flags elsewhere. Rules: [spec 7.18](../spec/7-18-copies-per-instruction-set.md).

```cove
// fast.cove
import std::libc::stddef { size_t };

[[cpu("avx2")]] void scale(float *v, size_t n, float k) {
    for (size_t i = 0; i < n; i++) {
        v[i] *= k;
    }
}

[[cpu("avx2")]] float scaled_sum(float *v, size_t n, float k) {
    scale(v, n, k);
    float total = 0;

    for (size_t i = 0; i < n; i++) {
        total += v[i];
    }

    return total;
}
```
```c
// generated C, abridged
void fast__scale(float *v, size_t n, float k) {
#if defined(__x86_64__) && !defined(COVE_STD_NO_RUNTIME_SIMD) && !(defined(__AVX2__))
if (__builtin_cpu_supports("avx2")) { fast__scale__cpu_avx2__(v, n, k); return; }
#endif
fast__scale__cpu__(v, n, k); return; }
#if defined(__x86_64__) && !defined(COVE_STD_NO_RUNTIME_SIMD) && !(defined(__AVX2__))
[[gnu::target("avx2")]] void fast__scale__cpu_avx2__(float *v, size_t n, float k) { … }
#endif
void fast__scale__cpu__(float *v, size_t n, float k) { … }
float fast__scaled_sum(float *v, size_t n, float k) {
#if defined(__x86_64__) && !defined(COVE_STD_NO_RUNTIME_SIMD) && !(defined(__AVX2__))
if (__builtin_cpu_supports("avx2")) { return fast__scaled_sum__cpu_avx2__(v, n, k); }
#endif
return fast__scaled_sum__cpu__(v, n, k); }
#if defined(__x86_64__) && !defined(COVE_STD_NO_RUNTIME_SIMD) && !(defined(__AVX2__))
[[gnu::target("avx2")]] float fast__scaled_sum__cpu_avx2__(float *v, size_t n, float k) {
    fast__scale__cpu_avx2__(v, n, k);
    …
}
#endif
float fast__scaled_sum__cpu__(float *v, size_t n, float k) {
    fast__scale__cpu__(v, n, k);
    …
}
```

**Why.** Wider instructions pay only when the whole loop runs in them. A test of the processor before each small call costs about what the wider instructions save (`research/simd-selection.md`, section 1.2). Building the whole program for AVX2 makes it crash on older processors. Writing the copies and the test by hand, as the standard library does, takes a page of code per function.

One attribute writes the copies and the chooser. A call between marked functions skips the chooser, as `scaled_sum`'s copies call `scale`'s above. So a marked loop that calls marked code runs as if the program were built for the set. The preprocessor decides which copies exist, so Cove needs to know nothing about the target or the flags.

**Cost.**

- Code size and compile time grow by one copy per listed set.
- A call from unmarked code, through a pointer or from C runs the chooser: a load and a predicted branch.
- The set's copy cannot be inlined into an unmarked caller, so a small marked helper loses inlining there.
- On x86-64, a program links the runtime library's processor detection, 5,270 bytes, and runs it before `main` ([Instruction sets](../build/compiling.md#instruction-sets)).

None of this applies where the flags enable the set, under `COVE_STD_NO_RUNTIME_SIMD`, or off x86-64, where the function compiles as if unmarked.

Where the function's logic cannot use the set, the result is the same and the copy runs no faster. Measured with clang 20 on a Ryzen 9 7900 (2026-12-20), a small scalar helper, marked and called per element from an unmarked loop, took 1,265 ns over 1,024 elements. The same helper unmarked and inlined took 53 ns, so each call cost about 1.2 ns.

A release build for x86-64 warns where a set's copy uses no instruction that the flags' copy lacks ([spec 7.18](../spec/7-18-copies-per-instruction-set.md)). In a loop scaling floats, the AVX2 copy uses 256-bit multiplies and gains. In `return x * 0.5f + 1;`, an FNV-1a hash and an unvectorized float sum, the AVX2 copy holds only the flags' copy's instructions in VEX encoding, so the build warns. To read both copies, such a build keeps each one as a function of its own. With LTO, that added 514 bytes of code for the scaling loop and the hash together. The standard library's copies are neither kept nor checked: a warning at a line of `lib/std` would name no line the program can change, and keeping the copies of `std::math`'s sine kernels would add 6.5 KB to every release program that imports `std::math`, even one that calls no sine. Reading the copies takes one run of `llvm-objdump`, about 0.1 s over a 3.5 MB program (clang 20, Ryzen 9 7900, 2026-12-20).

Marking every function compiles every function once per set more. Calls between functions with the same sets go copy to copy, so after the first choice the program runs as if built for the set. A marked loop calling a marked helper took 26 ns over 1,024 floats, against 52 ns unmarked. A check around the loop alone, with the helper unmarked and inlined into each copy, took the same 26 ns. So mark the loop, not its helpers ([conventions](../conventions/functions-and-errors.md#functions)).

**Not chosen.**

- `target_clones`: clang refuses it on Cove's inline and generic copies, which carry `[[maybe_unused]]`. Its resolver runs through `ifunc`, which needs glibc, not musl. A clone cannot call another function's clone directly, so nothing inlines across them.
- A function pointer chosen at startup: an indirect call each time, and no inlining.
- `[[arch]]`: "arch" already names the architecture of target files ([spec 2.7](../spec/2-modules.md#27-target-files)).
- A written `"default"`: the flags' copy always exists.
- Ordering the sets by width: Cove does not know which set implies which, so the order written decides.
- Dropping a copy that gains nothing: the program would differ from its source without saying so. Cove warns instead ([spec 7.18](../spec/7-18-copies-per-instruction-set.md)).
- Checking a second compile of each marked module without LTO: with LTO, the release default, the link can inline another module's function into a copy, so that compile can show no gain where the program has one.
- Checking debug builds: without optimization every copy differs from the flags' copy only in encoding, so each would warn.
