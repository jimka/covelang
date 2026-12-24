# 7.18 Copies per instruction set

`[[cpu("set", …)]]` before a function definition compiles the function once for each instruction set it lists and once for the build's C flags. Each call runs the copy of the first listed set the processor has, else the flags' copy.

```cove
[[cpu("avx2")]] inline void scale(float *v, size_t n, float k) {
    for (size_t i = 0; i < n; i++) {
        v[i] *= k;
    }
}
```

- **Where.** `[[cpu]]` goes among the specifiers of a function definition at file scope or in an impl, `static` and `inline` ones included. It is an error anywhere else. It is also an error on a declaration without a body, on a generic function (8.1) and on a function of a generic impl (8.6). It is an error on a function with `...` or a named variadic parameter (7.6), and on one with a parameter without a name. A function takes one `[[cpu]]`, which lists every set; a second one is an error.
- **Sets.** Each argument is a string that names one set. A set is an x86-64 feature, or several joined by commas, as `"avx512f,avx512vl"`; a processor has the set when it has each of them. The features are `adx`, `aes`, `avx`, `avx2`, `avx512bf16`, `avx512bitalg`, `avx512bw`, `avx512cd`, `avx512dq`, `avx512f`, `avx512ifma`, `avx512vbmi`, `avx512vbmi2`, `avx512vl`, `avx512vnni`, `avx512vpopcntdq`, `bmi`, `bmi2`, `f16c`, `fma`, `gfni`, `lzcnt`, `mmx`, `movbe`, `pclmul`, `popcnt`, `rdrnd`, `rdseed`, `sha`, `sse`, `sse2`, `sse3`, `sse4.1`, `sse4.2`, `sse4a`, `ssse3` and `vpclmulqdq`. A set may also name one of the levels `x86-64-v2`, `x86-64-v3` and `x86-64-v4`, at most one. Any other name is an error. So are a set listed twice, an argument that is not a string, and `[[cpu]]` without one. The order inside a set does not matter, and neither does a name repeated in it; the order of the sets does.
- **Choice.** A chooser under the function's own name tests the sets in the order written. It calls the copy of the first set the processor has, else the flags' copy. The C compiler's runtime library reads the processor's features once, before `main`. List the widest set first: `[[cpu("avx2", "avx512f")]]` runs the AVX2 copy on a processor with both.
- **No copy.** A set has no copy and no test in three cases. The first is where the build's flags already enable all of it, as `-march=x86-64-v3` enables `avx2`, since the flags' copy then has its instructions. The second is where the build defines `COVE_STD_NO_RUNTIME_SIMD`, which turns off the standard library's run-time choices too. The third is a target other than x86-64. So on AArch64 and RISC-V 64 a marked function compiles as it would unmarked.
- **Calls between copies.** A call runs the copy that the callee's chooser would pick. Where the copy the call is in makes that sure, the call goes to that copy directly, and the C compiler may inline it:
    - in the copy for set S, a call of a function that lists S, and lists before S only sets the caller lists before S, goes to the callee's copy for S;
    - in the flags' copy, a call of a function whose every set the caller lists goes to the callee's flags' copy.

    Any other call runs the chooser, as does a call from a function without `[[cpu]]`, through a pointer or from C; `&f` is the chooser. A function without `[[cpu]]` is compiled once, and the C compiler may inline it into a copy, compiling it there for the copy's set.

- **Gain warning.** A project's build of the release profile for x86-64 reads each set's copy of its modules outside the standard library from the program it links, with the `llvm-objdump` of clang's LLVM installation. It warns at the attribute when the copy holds no instruction that the flags' copy lacks. The copy stays. Two instructions are the same when they have the same key:

    - the mnemonic with its prefixes, without a VEX `v`;
    - the set of its operands' kinds: an immediate, memory or an address, a decoration that stands as an operand of its own, as `{%k1}`, a general register, or the class of a vector, mask, MMX or x87 register, as `%ymm`;
    - and EVEX, where it uses a 512-bit register, a mask register, a register numbered 16 to 31 or a `{…}` decoration.

    Kinds form a set, so the operand VEX adds counts for nothing. Padding has no key. So that both copies can be read, such a build keeps each copy it checks as a function of its own, also where the C compiler inlines it or the linker removes unused sections. A set without a copy has nothing to check. Where Cove cannot read the program, as when its symbols are stripped or `llvm-objdump` is missing, it warns once that it cannot tell. Other builds, `cove check` and the editor check nothing. `-Werror` makes both warnings errors. The standard library's copies are neither kept nor checked: the program cannot change their markings.

- **`inline` and `[[inline]]`.** An exported `inline` function's header holds a copy of its chooser and of each of its copies (7.5). `[[inline]]` cannot force a call of a `[[cpu]]` function, as the copy the call runs is chosen when it runs: such a call is an error.
- **What the body may not have.** Each copy is a function of its own, so the body may not define a `static` local that is not `const`. No parameter or result may be a vector of 32 bytes or more (7.11): a copy with AVX passes it in a register where the chooser passes it in memory. Pass a pointer to it instead.

**Lowering.** The chooser keeps the function's C name. A copy for a set is named `<C name>__cpu_<set>__`, the set's names sorted, joined by `_`, with `.` and `-` written `_`. The flags' copy is `<C name>__cpu__`, and a header copy (7.5) appends `inline__`. Each copy is declared and defined with the function's storage class, `inline` and attributes. Each set's copy, its prototype and its test stand under the set's condition, an `#if` that the preprocessor decides. `geo::scale` above, without `inline`, lowers to

```c
void geo__scale(float *v, size_t n, float k) {
#if defined(__x86_64__) && !defined(COVE_STD_NO_RUNTIME_SIMD) && !(defined(__AVX2__))
if (__builtin_cpu_supports("avx2")) { geo__scale__cpu_avx2__(v, n, k); return; }
#endif
geo__scale__cpu__(v, n, k); return; }
#if defined(__x86_64__) && !defined(COVE_STD_NO_RUNTIME_SIMD) && !(defined(__AVX2__))
[[gnu::target("avx2")]] void geo__scale__cpu_avx2__(float *v, size_t n, float k) {
    for (size_t i = 0; i < n; i++) {
        v[i] *= k;
    }
}
#endif
void geo__scale__cpu__(float *v, size_t n, float k) {
    for (size_t i = 0; i < n; i++) {
        v[i] *= k;
    }
}
```

and `geo.cove.h` declares all three, the set's copy under the same `#if`. A function that returns a value prints `if (…) { return geo__f__cpu_avx2__(…); }` and `return geo__f__cpu__(…); }`. One with a return type list (6.2) takes its copy's results into a temporary and returns them.

| Function, C name | Set | Copy's C name |
| --- | --- | --- |
| `geo::scale`, `geo__scale` | `"avx2"` | `geo__scale__cpu_avx2__` |
| `geo::scale` | `"avx512vl,avx512f"` | `geo__scale__cpu_avx512f_avx512vl__` |
| `geo::scale` | the build's flags | `geo__scale__cpu__` |
| `geo::scale`, exported `inline`, its header copy for a set | `"avx2"` | `geo__scale__cpu_avx2__inline__` |
| `geo::scale`, exported `inline`, its header copy of the chooser | — | `geo__scale__inline__`, as in 7.5 |
| method `Vec::norm`, `geo__Vec__norm` | `"x86-64-v3"` | `geo__Vec__norm__cpu_x86_64_v3__` |

A set's condition holds where the target is x86-64, the build does not define `COVE_STD_NO_RUNTIME_SIMD`, and the flags do not define every macro of the set. A feature's macro is its name in capitals, with `.` written `_`, between two underscores on each side: `sse4.1` gives `__SSE4_1__`. A level's macros are those `-march=x86-64-vN` adds to `-march=x86-64`. A set's `gnu::target` text is its names joined by commas, a level written `arch=x86-64-v3`, and its test calls `__builtin_cpu_supports` once per name, joined by `&&`.
