# The simdutf binding

**Why.** `std::text::simdutf` is std's first binding, after `std::io`'s style: a facade over simdutf's C API. Its `validate` and `count` keep `std::text::utf8`'s names, signatures and results, and it passes on utf8's other names. So `import std::text::simdutf as utf8;` switches a program to it with one line. Its failures are `std::error`'s codes, not simdutf's kinds. Its base64 functions take the `Base64` of `std::encoding`, std's own base64, so a program switches between those two in the same way.

Its raw C names stay reachable through `std::text::simdutf::raw`, a module that only imports the header. That module also links the C++ runtime, on a second `import c` line naming the same header, so that `-lstdc++` comes after `-lsimdutf`. A static `libsimdutf.a` is C++, and simdutf's pkg-config file does not list the runtime. The binding is opt-in, since it needs a library that Ubuntu 24.04 does not package, and nothing else in std imports it.

**Cost.** A call of a `std::text::simdutf` function is its C call, inlined. A program that imports the module links simdutf's one object, about 660 KB of code with a static library, and the shared C++ runtime.

**Not chosen.**

- simdutf as the target files of `std::text::utf8`, so that every program validates with it: every program that touches UTF-8 would need the library and the C++ runtime. The SIMD pass gave `std::text::utf8` Cove's own vector code instead, Keiser–Lemire in the target files of `std::text::utf8::scan`.
- simdutf's own error kinds (`SURROGATE`, `TOO_LARGE`, …) in `std::text::simdutf`'s results: the one-import switch needs the accelerator and its portable partner to report the same errors, and `std::text::simdutf::raw` gives them to the code that acts on them.
