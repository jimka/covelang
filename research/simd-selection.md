# SIMD in the standard library: choosing, testing and measuring code per instruction set

Date: 2026-11-26. Scope: research for the SIMD pass over tier 1 (`ROADMAP.md`, Recommended order item 3, and the open
question "SIMD per architecture"). It answers five questions: how std should choose code per instruction-set level when
target files (spec 2.7) choose by architecture only; what Cove can express today; how every path gets tested when
`make test` compiles only the host's target files; how std should measure; and how SIMD code should be split into
modules. Section 1 surveys how other projects choose. Section 2 reports probes of the Cove compiler. Sections 3 to 5
cover testing, measuring and granularity, and the last section gives recommendations for the user to decide.

The probes used the debug compiler of `main` at `c65c208`, gcc 13.3 and clang 18.1.3, under `tests/run.sh`'s strict C
flags (`STRICT_C` and `-Werror`) unless stated, on an AMD Ryzen 9 7900 (Zen 4, which has AVX-512) under WSL2. Every
timing is the best of 15 repetitions on data in L1, and repeated runs agreed within 3%. The timings show what code
the compilers generate. They are not the speed std's modules will reach. The probe files were in the session's
scratchpad and were not kept; the code they ran is quoted where it matters.

## Summary

- **Hash maps choose at compile time; bulk functions dispatch at run time.** Abseil, hashbrown and Go's maps use
  SSE2 on x86-64, Neon on AArch64 and SWAR elsewhere. simdutf, Highway and glibc dispatch around functions that
  process whole buffers. Go and Zig let the build's flags raise the level.
- **Dispatching per small call loses the gain.** A 32-byte group match chosen per call ran at 1.01 ns per 32 bytes,
  against 0.63–0.75 ns for inlined SSE2 and 0.31–0.42 ns for AVX2 chosen once around the loop (section 1.2).
- **Cove expresses most of it today**: `[[gnu::target]]` with intrinsics, `__builtin_cpu_supports`, `target_clones`,
  `ifunc`, and `#ifdef __AVX2__` inside function bodies, inline and generic copies included. Gaps: clang rejects
  `target_clones` on Cove's copies, `ifunc("name")` is not mangled, GNU `asm` is not Cove syntax (section 2).
- **gcc keeps a vector wider than its registers in memory**, 5 times slower than a 16-byte vector; std's portable
  vector code should be 16 bytes wide. Vector types give no movemask (section 2.2).
- **Testing the portable path needs no compiler change** if it lives in a submodule that the architecture-neutral
  file re-exports (section 3.3). The AArch64 files need an arm runner or qemu-user.
- **Measuring** needs a runner mode, since `cove test` hides output, runs in parallel and times out at 10 s; a barrier
  against dead-code elimination works in plain Cove with `atomic_signal_fence` (section 4).

## 1. Choosing code per instruction-set level

### 1.1 How others choose

| Project | How it chooses | When | What it chooses between | How a path is forced |
| --- | --- | --- | --- | --- |
| hashbrown 0.17.2 (Rust's `HashMap`) | `cfg_select!` on `target_feature` | compile time | SSE2 group of 16; Neon group of 8 (little endian, since 0.14.0, 2023); LoongArch LSX (nightly); SWAR on `u64` | by target: CI tests `i586` (no SSE2) and `armv7` under cross-rs and qemu |
| Rust std | `cfg(target_feature)`, and `is_x86_feature_detected!` for users | compile time; run time for users | baseline x86-64 v1 unless `-C target-cpu` | `RUST_STD_DETECT_UNSTABLE` with an optional feature |
| Abseil LTS 20260817.0 | `ABSL_INTERNAL_HAVE_SSE2` from `__SSE2__`, SSSE3 from `__SSSE3__`, `__ARM_NEON` | compile time | SSE2 group of 16; AArch64 group of 8; portable group of 8 | by target |
| Go 1.27 runtime | `GOAMD64` v1–v4 (Go 1.18), `GOARM64` (Go 1.23) at build time; `internal/cpu` at startup | both | assembly with a runtime check such as `X86HasAVX2`, compiled out when `GOAMD64=v3` guarantees it | `GODEBUG=cpu.avx2=off`, `cpu.all=off`; `purego` build tag |
| Go maps (Go 1.24+) | compiler intrinsics replace the SWAR match on amd64 | compile time | SWAR over 8 control bytes; `pcmpeqb` and `pmovmskb` on amd64, with a broadcast chosen by `GOAMD64` | by architecture |
| Zig 0.17.1 | `builtin.cpu.has(.x86, .avx2)`, `std.simd.suggestVectorLength` | compile time | whatever the target CPU has; no runtime detection in std | `-mcpu=baseline`; a native build targets the host CPU |
| simdutf 9.5.0 | an atomic pointer to an implementation object, set on first use | run time | icelake, haswell, westmere, arm64, ppc64, rvv, lsx, lasx, fallback | `SIMDUTF_FORCE_IMPLEMENTATION`; `SIMDUTF_IMPLEMENTATION_<NAME>=0` leaves one out |
| Highway 1.4.0 | static: `HWY_STATIC_TARGET` from the flags; dynamic: `foreach_target.h`, `HWY_EXPORT`, `HWY_DYNAMIC_DISPATCH` | either | every target in `HWY_TARGETS` | `SetSupportedTargetsForTest`; tests build every attainable target |
| glibc 2.44 | `ifunc` resolvers, run at relocation (also `IRELATIVE` in static binaries) | load time | per-function variants (SSE2, AVX2, EVEX…) | `GLIBC_TUNABLES=glibc.cpu.hwcaps=-AVX2,-AVX512F` |
| gcc and clang | `target_clones("avx2", "default")` (gcc 6.1, clang 14); `target` multiversioning (C++ only in gcc) | load time | one clone per listed target, plus a resolver | none built in |

Hash maps choose at compile time: a lookup runs one or two group matches inlined into a monomorphized probe loop, and
hashbrown's source says AVX "would require runtime dispatch". Run-time dispatch (simdutf, Highway's dynamic mode,
glibc) wraps functions that process whole buffers; Highway advises that a dispatched function take pointers to arrays
and be long enough "such that call overhead does not matter". Go's `GOAMD64=v3`, Zig's `-mcpu` and Highway's static
dispatch raise the level through the build's flags, and Zig targets the host CPU by default.

### 1.2 What dispatch costs

| Mechanism | Per call | Inlining | Size | Startup |
| --- | --- | --- | --- | --- |
| Compile time (target files, `#ifdef __AVX2__`, flags) | nothing | kept | one path | nothing |
| A branch on a cached flag (`__builtin_cpu_supports`) | a load and a predicted branch | the target function is not inlined into a caller without its target | both paths | libgcc's constructor reads `cpuid` |
| A function pointer or object chosen on first use (simdutf, Highway) | an indirect call (simdutf: an atomic load and a virtual call) | lost | every compiled path | detection on the first call |
| `ifunc` (glibc, `target_clones`) | a call through the PLT and GOT | lost | every clone | the resolver runs at load time; needs glibc, not musl |

The probe measured the cost of choosing per call. A 32-byte group match ran over a 16 KiB buffer, summing the masks:

| Variant | gcc | clang |
| --- | --- | --- |
| SSE2, inlined: two 16-byte matches per 32 bytes | 0.75 ns | 0.63 ns |
| AVX2, one `[[gnu::target("avx2")]]` function around the whole loop | 0.41 ns | 0.31 ns |
| per call, `__builtin_cpu_supports("avx2") ? m32_avx2(…) : m32_sse2(…)` | 1.01 ns | 1.01 ns |
| per call, through a function pointer chosen at startup | 1.01 ns | 1.01 ns |
| SSE2, not inlined | 1.21 ns | 1.01 ns |
| SSE2 inlined, whole program built with `-march=x86-64-v3` | 0.99 ns | 0.61 ns |

Choosing per call through a branch or a pointer cost the same as not inlining. Both were slower than plain SSE2,
although the AVX2 function does half the work per byte. AVX2 paid only when the whole loop sat inside the AVX2
function, which then ran 1.8 to 2 times as fast as inlined SSE2. Building with `-march=x86-64-v3` did not widen
intrinsics written for 16 bytes. The code must be written for 32 bytes, behind `#ifdef __AVX2__` or a target
attribute.

### 1.3 Baselines

The x86-64 microarchitecture levels were added to the x86-64 psABI in 2020, after a proposal by Florian Weimer (Red
Hat) on 2020-07-10. gcc 11 and clang 12 accept `-march=x86-64-v2`, `v3` and `v4`.

| Level | Adds | Distributions that require it |
| --- | --- | --- |
| v1 | SSE, SSE2 (the x86-64 baseline) | Debian, Fedora, Arch, Ubuntu's default images |
| v2 | SSE3, SSSE3, SSE4.1, SSE4.2, POPCNT, CMPXCHG16B, LAHF-SAHF | RHEL 9; SUSE Linux 16 (with v3 libraries where the CPU has them); AlmaLinux 10's extra x86_64_v2 architecture |
| v3 | AVX, AVX2, BMI1, BMI2, F16C, FMA, LZCNT, MOVBE, OSXSAVE | RHEL 10 and CentOS Stream 10; Ubuntu's opt-in `amd64v3` variant (25.10 experimental, whole archive in 26.04 LTS); openSUSE Tumbleweed's optional hwcaps packages; CachyOS |
| v4 | AVX512F, BW, CD, DQ, VL | CachyOS's v4 repositories; ALHP (unofficial, Arch) |

On AArch64, gcc enables Advanced SIMD (Neon) for every `-march` value, and SVE is optional. RHEL 10 and SUSE 16 stay at
Armv8.0-A on AArch64. glibc 2.33 (2021) added `glibc-hwcaps/x86-64-v2`, `v3` and `v4` directories, so a distribution
can install a shared library per level. Static linking, Cove's normal output for std, does not benefit from that.

So std's portable baseline is SSE2 and Neon, as the user's 64-bit rule already says. A program built for one machine
or for RHEL 10 can assume v3, but a program for Debian or Fedora cannot.

### 1.4 The options

- **(a) The user's C flags.** `[profile.release] cflags = ["-O2", "-march=x86-64-v3"]` in `cove.project`. It helps
  vector-type code and auto-vectorized loops at once (section 2.2), and costs nothing at run time. A binary built this
  way dies with `SIGILL` on an older CPU, and the choice is the user's. Intrinsic code gains nothing unless it is
  written for the wider level, behind `#ifdef __AVX2__` in its body (option d).
- **(b) `[[gnu::target("avx2")]]` with a run-time check.** It works in Cove today (section 2.1), and suits a bulk
  function, where the work covers the check. It is wrong for a group match or a hash: per call it lost to inlined SSE2
  (section 1.2). It also doubles the code to test, needs `[[inline]]` callers to carry the same target, and breaks
  pay-only-for-what-you-use for a program that never runs on AVX2.
- **(c) SSE2 and Neon only in std.** This is what Abseil, hashbrown and Go's maps do. Vector-type code still widens
  under the user's flags. It leaves out AVX2 for intrinsic code even when the user asks for it.
- **(d) A fourth option: intrinsics chosen by the flags inside the target file.** The x86-64 target file writes its
  16-byte SSE2 path and a 32-byte AVX2 path in one function body, under `#ifdef __AVX2__`. This is Highway's static
  dispatch and Go's `GOAMD64`, and costs nothing at run time. It works in Cove today, inline and generic copies included
  (section 2.1). The cost is that Cove's frontend checks both branches, so both must be valid Cove, and both must be
  tested.

Options (a), (c) and (d) together keep the rule of paying only for what you use: the baseline build gets SSE2 or Neon,
and a build that asks for v3 or v4 gets the wider paths. Option (b) fits only where a bulk function's work hides the
check.

## 2. What Cove expresses today

### 2.1 Probes

| Construct | gcc 13 | clang 18 | Note |
| --- | --- | --- | --- |
| `[[gnu::target("avx2")]]` on a Cove function calling `_mm256_*` (`import c "immintrin.h" { __m256i };`) | works | works | the attribute is printed on the prototype and the definition |
| `__builtin_cpu_init()`, `__builtin_cpu_supports("avx2")` | works | works | an unresolved name, left to C |
| `[[gnu::target_clones("avx2", "default")]]` on an ordinary function | works | works | three symbols: two clones and a resolver |
| the same on an `inline` function or a generic | works | **error** | clang: "'target_clones' multiversioning cannot be combined with attribute 'maybe_unused'"; Cove adds `[[maybe_unused]]` to every inline and generic copy |
| `[[gnu::ifunc("resolve_sum")]] int sum(…);` with the resolver in Cove | **error** | **error** | the string is not mangled: "aliased to undefined symbol 'resolve_sum'" |
| the same with `[[export("probe_resolve_sum")]]` on the resolver | works | works | the function is an `i` symbol |
| `inline` function with `target("avx2")`: the `__inline__` and `__always_inline__` copies | keep it | keep it | |
| generic function with `target("avx2")`: its copies | keep it | keep it | |
| `[[inline]]` call of a `target("avx2")` function from a function without it | C error | C error | "target specific option mismatch"; Cove does not check |
| `-mavx2` in the C flags, a `float [[vector(8)]]` loop | ymm | ymm | without it, two xmm halves (section 2.2) |
| `#ifdef __AVX2__ … #else … #endif` around two definitions at file scope | **error** | **error** | Cove: "redefinition of 'width'", since the frontend ignores `#if` around declarations |
| the same inside a function body | works | works | follows `-mavx2`; also in an exported `inline` function's header copy and a generic's copy, with intrinsics in both branches |
| `__asm__ volatile("" : : "r"(p) : "memory");` | **parse error** | **parse error** | "expected ';' after expression, found 'volatile'" |
| the same through `#define KEEP(p) __asm__ volatile(…)` in the `.cove` file | works | works | only in that module's `.c`; copies printed elsewhere do not see the macro |

The body-level form that works across levels within x86-64:

```cove
import c "immintrin.h" { __m128i, __m256i };
import c "stdint.h";

inline uint32_t match(const uint8_t *ctrl, uint8_t h2) {
#ifdef __AVX2__
    __m256i g = _mm256_loadu_si256((const __m256i *)ctrl);
    return (uint32_t)_mm256_movemask_epi8(_mm256_cmpeq_epi8(g, _mm256_set1_epi8((char)h2)));
#else
    __m128i g = _mm_loadu_si128((const __m128i *)ctrl);
    return (uint32_t)_mm_movemask_epi8(_mm_cmpeq_epi8(g, _mm_set1_epi8((char)h2)));
#endif
}
```

It printed the 16-lane mask `a` by default and the 32-lane mask `8000000a` with `--cflag -mavx2`, with both compilers.
Both branches type-check in Cove, because gcc's and clang's `immintrin.h` declare every intrinsic whatever the flags.
A function with `[[gnu::target("avx2")]]` does not see `__AVX2__`, which only the command line defines.

### 2.2 Vector types and flags

The flags widen vector-type code, as spec 7.11 promises. An `axpy` over `float [[vector(8)]]` used xmm registers only by
default (gcc 34 instructions, clang 44) and ymm with `-mavx2` (gcc 17, clang 30).

The width of the vector in the source matters more than the flags with gcc. The probe OR-reduced a 16 KiB buffer
written as `uint64_t` words (SWAR) and as vector types of 16, 32 and 64 bytes, in bytes per ns:

| Loop | gcc v1 | gcc v3 | gcc v4 | clang v1 | clang v3 | clang v4 |
| --- | --- | --- | --- | --- | --- | --- |
| `uint64_t` words | 40 | 140 | 286 | 126 | 240 | 242 |
| `uint8_t [[vector(16)]]` | 78 | 78 | 78 | 84 | 84 | 94 |
| `uint8_t [[vector(32)]]` | **16** | 152 | 162 | 157 | 178 | 204 |
| `uint8_t [[vector(64)]]` | **31** | **28** | 225 | 157 | 307 | 242 |

- **gcc keeps a vector wider than its registers in memory.** Without AVX, the 32-byte loop's accumulator went through
  the stack on every iteration (`por 0x188(%rsp),%xmm1` and a store back). The same happened to the 64-byte vector
  with AVX2. clang split both into registers.
- **A 16-byte vector does not widen.** One accumulator ran at one `por` per cycle whatever the flags.
- **The word loop measures the auto-vectorizer.** Both compilers vectorized it, gcc only with the wider levels.

So std's portable vector code should be written 16 bytes wide, the SSE2 and Neon width. A wider vector belongs only
behind `#ifdef __AVX2__` in an x86-64 target file. A loop needs several independent accumulators to go faster than one
operation per cycle.

**No movemask.** The group match needs a bit per lane. Written with vector types, the comparison was one `pcmpeqb`
with both compilers. A loop of `bits |= (m[i] & 1) << i` then cost gcc a pass through memory (21 instructions) and
clang 78 instructions with a `pmovmskb` among them. A form that keeps `0x80` per matching byte in two words,
`(U64x2)m & 0x8080808080808080`, took 9 to 10 instructions (the counts include padding), about what the SSE2
intrinsics take (`movd`, the broadcast, `pcmpeqb`, `pmovmskb`). It gives two words with 8 bits per lane where SSE2
gives one 16-bit mask, so the map's probe loop would differ. Abseil's and hashbrown's Neon groups also avoid a
movemask: Abseil narrows the comparison to 4 bits per lane with `vshrn`. Whether portable vectors can stand in for
target files in the map is for the map's measurements to decide.

### 2.3 Gaps found

1. **clang rejects `target_clones` on inline and generic copies**, because Cove prints `[[maybe_unused]]` on every
   copy. A plain C file confirmed the clash, and gcc accepts it. Cove could leave `maybe_unused` off such a copy, but
   only if std uses `target_clones`, which the recommendations do not.
2. **Attribute strings that name functions are not mangled** (`ifunc`, `alias`), so a resolver needs `[[export]]`,
   which a test file refuses in a test build.
3. **No GNU `asm` statement.** A macro defined in the `.cove` file is the detour, and copies printed elsewhere do not
   see it. A benchmark barrier does not need it (section 4.2).
4. **`[[inline]]` across targets** is reported by the C compiler, at the right line through `#line`, though Cove could
   see the mismatch from the attributes.
5. **Known gaps confirmed**: `#if` around declarations, and target files that nothing compares and `make test` compiles
   only for the host (section 3).

## 3. Testing every path

### 3.1 How others test

| Project | Fallback on an x86-64 host | Other architectures |
| --- | --- | --- |
| hashbrown | no switch; `cross test` on `i586` (no SSE2) and `armv7`; Miri and clippy once per group implementation | cross-rs with qemu |
| simdutf | its test driver loops over every implementation the CPU supports; CI compiles the fallback in (`SIMDUTF_ALWAYS_INCLUDE_FALLBACK=ON`) | qemu in Docker (aarch64, ppc64le, s390x); `qemu-user-static` for RISC-V vectors |
| Highway | tests are built with every attainable target, scalar included, and each runs once per target | native `ubuntu-24.04-arm`; qemu-user elsewhere; no Intel SDE, so AVX-512 depends on the runner |
| Go crypto | `TestAllImplementations` runs each test per implementation, then on the generic code; `purego` is only built and vetted | an exec wrapper `go_$GOOS_$GOARCH_exec`, or qemu binfmt |

Two patterns emerge. When every implementation is in one binary, a test loops over them. When the choice is made at
compile time, CI builds for a target that lacks the features. GitHub's `ubuntu-24.04-arm` runners have been free for
public repositories since 2025-01-16 (generally available 2025-08-07), and for private ones since 2026-01-29. Ubuntu
24.04 packages `qemu-user`, `gcc-aarch64-linux-gnu` and `libc6-dev-arm64-cross`, and with them
`qemu-aarch64 -L /usr/aarch64-linux-gnu ./a.out` runs an AArch64 binary.

### 3.2 Cross target in Cove

With `grp.cove` (SWAR), `grp.x86_64.cove` (SSE2) and `grp.aarch64.cove` (Neon) beside a `main.cove`:

- `cove deps` named `grp (grp.x86_64.cove)` by default and `grp (grp.aarch64.cove)` with
  `--cflag --target=aarch64-linux-gnu`.
- `cove emit --cc clang --cflag --target=aarch64-linux-gnu` failed in `stdio.h`: "'bits/libc-header-start.h' file not
  found". This machine has no AArch64 C library headers.
- With a main that imports only `grp` and `stdint.h`, adding `--cflag -ffreestanding` emitted the C. Cove typed
  `arm_neon.h`'s `uint8x16_t` and its intrinsics, and clang compiled `grp.c` under the strict flags to the expected
  five instructions: `dup`, `ldr`, `cmeq`, `shrn` and `fmov`.
- qemu-user is not installed (`qemu-aarch64` and `qemu-aarch64-static` are absent), nor is an AArch64 gcc, so nothing
  was linked or run. Nothing was installed.

### 3.3 Testing the portable path on any host

**A convention, which works today.** The portable code is a module of its own, and the architecture-neutral file only
re-exports it:

```text
source/grp.cove              export import grp::portable;
source/grp/portable.cove     the SWAR implementation
source/grp.x86_64.cove       the SSE2 implementation, the same names and signatures
source/grp_test.cove         imports grp and grp::portable and compares them
```

```cove
[[test]]
void match_agrees() {
    uint8_t ctrl[16] = {};
    for (int seed = 0; seed < 256; seed++) {
        for (int i = 0; i < 16; i++) {
            ctrl[i] = (uint8_t)((seed * 31 + i * 7) & 0xff);
        }
        for (int h = 0; h < 256; h++) {
            test::require(grp::match(ctrl, (uint8_t)h) == portable::match(ctrl, (uint8_t)h));
        }
    }
}
```

`cove test` passed on x86-64, comparing SSE2 against SWAR. With `grp.x86_64.cove` removed it passed again, `grp::match`
reaching the portable code through the re-export. The cost is one extra module per accelerated unit and a one-line
file. A user may import `grp::portable` directly, which gives a static form of simdutf's forced implementation. On
AArch64 the same test compares Neon against SWAR. A test needs no AVX2 machine to check an `#ifdef __AVX2__` branch:
the same test run with `--cflag -mavx2` (or `-march=x86-64-v4`) on a capable host covers it.

**A compiler option, the alternative.** An option such as `cove test --no-target-files` would leave
`Program::target_arch` empty, which `ModuleLoader::module_file` already treats as "no target files". It is about ten
lines with its help text and a line of `docs/build.md`. It tests the portable file in a second run, not side by side,
and it cannot compare two implementations in one test.

Neither covers the AArch64 files on an x86-64 host. That needs an arm runner in CI or qemu-user with a cross C library,
as hashbrown, simdutf and Highway do. Cove's part already works: `--target=` picks the files and the flags reach
libclang.

## 4. Measuring

### 4.1 What harnesses do

| Harness | Iterations | Warm-up and repetitions | Keeping the work | Reporting |
| --- | --- | --- | --- | --- |
| Go `testing.B` | `b.N` grows until `-benchtime` (1 s); `b.Loop()` (Go 1.24) runs setup once | `-count`; benchstat compares runs | `b.Loop()` keeps arguments and results alive | benchstat: median, 95% interval, Mann-Whitney U |
| Rust `#[bench]` | nightly only | | `std::hint::black_box` (stable since 1.66) | |
| criterion 0.8.2 | linear regression of time against iterations | warm-up 3 s, measurement 5 s, 100 samples | `black_box` | bootstrap intervals, Tukey outliers, a t-test against the last run |
| divan 0.1.21 | sample size scaled automatically | 100 samples | `divan::black_box` | fastest, slowest, median, mean |
| Zig 0.17.1 | none built in; std's benchmarks are programs | | `std.mem.doNotOptimizeAway`, an empty `asm volatile` | |
| Google Benchmark 1.10.0 | until 0.5 s of CPU time (`--benchmark_min_time`) | `--benchmark_repetitions`; warm-up 0 by default | `DoNotOptimize` (`asm volatile` with `"r,m"` and a memory clobber); `ClobberMemory`, now `atomic_signal_fence` | mean, median, stddev, cv |
| nanobench 4.6.0 | epochs of 1–100 ms, 11 by default | warm-up optional | `doNotOptimizeAway` (Google Benchmark's asm) | median and `err%`; perf counters on Linux; warns about frequency scaling and turbo; `compare()` interleaves alternatives |

What carries over:

- **Calibrate the iteration count** to a time per sample.
- **Report the median of several samples with a spread,** and compare two variants interleaved in one run.
  nanobench 4.6.0 added interleaving after two identical workloads once measured 38% apart on CI.
- **Keep the work** with a barrier on the inputs and the results.
- **Measure the optimized build,** one benchmark at a time on a quiet machine.

### 4.2 Cove today

- **`cove test`** hides a passing test's output, runs tests in parallel (one per core by default), kills a test at
  10 s, and builds the debug profile unless given `--release`. A benchmark written as a test would have to run
  `--release -j 1 --timeout N` and report through `test::skip` to be seen, so it is not a benchmark runner as it
  stands.
- **Barriers without `asm`.** A loop of 10⁶ FNV hashes of a 64-byte buffer, at `-O2`, gave:

  | Barrier | gcc | clang |
  | --- | --- | --- |
  | none | 38.6 ns per call | 0.01 ns (removed) |
  | address stored into a `static const void *volatile sink`, then `atomic_signal_fence(memory_order_seq_cst)` | 39.6 ns | 37.4 ns |
  | `KEEP(p)`, the inline-assembly macro | 39.1 ns | 37.6 ns |

  The fence form is plain Cove (`import c "stdatomic.h";`) and works in inline and generic copies, so `std::bench` can
  offer `keep` without the `asm` gap. It costs a store per call, which is negligible beside any work worth measuring.
  The probes for sections 1.2 and 2.2 needed about 30 lines of timing scaffolding each: `clock_gettime` (which needs
  `_POSIX_C_SOURCE` under `-std=c2x`), best-of-15 loops and printing. That scaffolding is what a module would save.

### 4.3 The smallest thing

1. **A convention on `cove test`.** No compiler lines. Benchmarks would be `[[test]]` functions calling a
   `std::bench`, which skips them unless `__OPTIMIZE__` is defined (body-level `#ifndef` works) and reports through
   `skip`. It is awkward: results come out marked as skipped, and the user must remember `-j 1`, a long `--timeout`
   and `--release`.
2. **`std::bench` and `cove test --bench`.** Benchmarks are functions marked `[[bench]]` in the test files, under
   `[[test]]`'s rules, as Go keeps them in `_test.go` files. `--bench` runs those instead of the tests, under the
   release profile, one at a time, without the timeout, printing their output. `std::bench` gives calibration, samples,
   the median and spread, `keep`, and one line per benchmark. Rough size: 60 to 100 lines in `src/` (the attribute
   beside `[[test]]` in `collect_tests`, selection, and the runner's three switches), and 150 to 250 lines of Cove.
3. **A `cove bench` command with `*_bench.cove` files.** The same, with its own file suffix and command: perhaps 50
   lines more, and a second set of rules for which files belong to which build.

## 5. Granularity

A target file replaces a whole module, so an accelerated module should be small and hold only what differs per
architecture:

- **Leaf modules with a narrow API.** Examples are `std::map::group` (load a group, match a byte, match empty, iterate
  a mask), a bulk scan module under `std::text` (the ASCII prefix, case conversion, counting code points), a CRC32
  folding module under `std::hash`, and a small-sort module under `std::sort`. The map, the text functions, the hash
  and the sort stay in one portable file each and import the leaf. Generic code then never needs a target file. That
  matters because a generic's copy is printed where it is used, and the leaf's `inline` functions inline into it.
- **Three files and a test per leaf.** `group.cove` holds `export import std::map::group::portable;`,
  `group/portable.cove` the SWAR or vector-type code, and `group.x86_64.cove` and `group.aarch64.cove` the intrinsics.
  Wider x86 paths go behind `#ifdef __AVX2__` inside the x86-64 file's bodies, and a test compares each
  implementation with the portable one (section 3.3).
- **What "the same API" means.** The same names and signatures, which the accelerator rule already asks for. The
  compiler does not check them (spec 2.7), so the comparison test is the check, and each architecture's CI compiles its
  own file against it. The leaf may export constants whose values differ per file, such as the group width (16 with
  SSE2, 8 with Neon in Abseil and hashbrown) and the mask's bits per lane. The caller is written against them, as
  Abseil's `raw_hash_set` is written against `Group::kWidth`, so the map's code stays single.
- **No target attribute on the leaf's hot functions.** A function with `[[gnu::target]]` does not inline into a caller
  without it, and per-call dispatch lost to plain SSE2 (section 1.2). Run-time dispatch, if a bulk function earns it,
  goes around the bulk loop, inside the x86-64 target file.
- **Vector types first, intrinsics where they measure faster.** Portable 16-byte vector code needs no target file at
  all, and compiles to SSE2 or Neon. The leaves need target files only for operations vector types lack, such as
  movemask, carry-less multiply, and shuffles by a run-time index.

## Recommendations

These are recommendations for the user to decide, not decisions.

**1. Choosing code per instruction-set level.** Recommended: compile time only, with no run-time dispatch in tier 1,
which combines options (a), (c) and (d) of section 1.4. The target files hold SSE2 and Neon as the baseline. The
portable files hold vector-type code, 16 bytes wide. The x86-64 file holds wider paths behind `#ifdef __AVX2__` (or
`__AVX512BW__`) inside its function bodies. `docs/build.md` documents `-march=x86-64-v3` (or `-march=native`) in a
profile's `cflags`, with the `SIGILL` caveat. Cost: no compiler code. The baseline pays nothing, and each wider path
is one more branch to test. Alternatives:

- (b) `[[gnu::target]]` with `__builtin_cpu_supports`. Keep it for a later bulk function that measures at least about
  twice as fast, with the check around the loop. It costs both paths in every binary.
- `target_clones` or `ifunc`. Not recommended: a PLT call with no inlining, no musl support, and two Cove gaps.
- SSE2 and Neon only. The smallest choice; it leaves AVX2 to vector-type code.

**3. Testing every path.** Recommended: the convention of section 3.3. Each accelerated leaf gets a `portable`
submodule, which the architecture-neutral file re-exports, and a test that compares every implementation with it. CI
adds an `ubuntu-24.04-arm` job, or qemu-user with `libc6-dev-arm64-cross`, plus a run with
`--cflag -march=x86-64-v3`. Cost: no compiler change, one module and one file per leaf, and CI time. Alternatives:

- `cove test --no-target-files`. About ten lines. It tests the portable file in a second run, not side by side.
- A compiler check that target files declare what the portable file does. More work, and redundant beside the tests.

**4. Measuring.** Recommended: option 2 of section 4.3, `std::bench` plus `cove test --bench`. `std::bench` has
calibration, samples, the median with its spread, interleaved comparison of two variants, and a `keep` written with
`atomic_signal_fence`. Cost: 60 to 100 lines in `src/` and 150 to 250 lines of Cove. Alternatives:

- A convention on `cove test`, with no compiler change but awkward output.
- A `cove bench` command, about 50 lines more.
- GNU `asm` in the parser, which benchmarks do not need.

**5. Granularity.** Recommended: small leaf modules, as section 5 describes: `std::map::group`, a bulk scan module
for `std::text`, a CRC32 module for `std::hash` and a small-sort module for `std::sort`. Each has a portable submodule
and per-architecture files with the same names and signatures, and may export per-architecture constants. Its hot
functions stay `inline`, without target attributes. Cost: a few more modules in std. The alternative, target files
for whole modules such as `std::map`, repeats the generic code in each architecture's file.

## Sources

Checked on 2026-11-26 unless stated. Versions are the current releases on that date.

- hashbrown 0.17.2 (2026-11-22): https://github.com/rust-lang/hashbrown, files `src/control/group/mod.rs`,
  `CHANGELOG.md`, `ci/run.sh`, `ci/miri.sh`, `.github/workflows/rust.yml`
- Rust 1.86.0 release notes (2025-04-03), target_feature 1.1: https://blog.rust-lang.org/2025/04/03/Rust-1.86.0/;
  `std_detect` cache: https://github.com/rust-lang/rust/blob/main/library/std_detect/src/detect/cache.rs; target
  baseline: https://github.com/rust-lang/rust/blob/main/compiler/rustc_target/src/spec/targets/x86_64_unknown_linux_gnu.rs;
  `black_box`: https://doc.rust-lang.org/std/hint/fn.black_box.html
- Abseil LTS 20260817.0: https://github.com/abseil/abseil-cpp/blob/20260817.0/absl/container/internal/hashtable_control_bytes.h,
  https://github.com/abseil/abseil-cpp/blob/20260817.0/absl/base/config.h
- Go: https://go.dev/doc/go1.18 (GOAMD64), https://go.dev/doc/go1.23 (GOARM64), https://go.dev/doc/go1.24 (Swiss
  maps, `b.Loop`), https://go.dev/doc/go1.26 and https://go.dev/doc/go1.27 (`simd/archsimd`);
  https://github.com/golang/go/blob/go1.24.0/src/cmd/compile/internal/ssagen/intrinsics.go (map match intrinsics);
  https://github.com/golang/go/blob/go1.27.4/src/internal/bytealg/indexbyte_amd64.s; `src/crypto/internal/cryptotest/implementations.go`,
  `src/cmd/dist/test.go`, `src/testing/benchmark.go`; benchstat: https://github.com/golang/perf
- Zig 0.17.1 (2026-11-02): https://codeberg.org/ziglang/zig/src/tag/0.17.1/lib/std/Target/Query.zig, `lib/std/simd.zig`,
  `lib/std/mem.zig`; zBench v0.14.1: https://github.com/hendriknielaender/zBench
- simdutf 9.5.0 (2026-11-24; C API since 8.0.0, 2026-01-13): https://github.com/simdutf/simdutf, files
  `src/implementation.cpp`, `tests/helpers/test.cpp`, `.github/workflows/`
- Highway 1.4.0 (2026-04-23): https://github.com/google/highway, files `README.md`, `g3doc/quick_reference.md`,
  `g3doc/impl_details.md`, `hwy/tests/hwy_gtest.h`, `hwy/detect_targets.h`, `.github/workflows/multiarch.yml`
- glibc: `manual/tunables.texi`, `NEWS` (2.33, glibc-hwcaps), https://sourceware.org/pipermail/libc-announce/2021/000030.html;
  musl and ifunc: https://openwall.com/lists/musl/2024/05/09/2
- GCC: https://gcc.gnu.org/onlinedocs/gcc/Function-Multiversioning.html, https://gcc.gnu.org/onlinedocs/gcc/Common-Attributes.html,
  https://gcc.gnu.org/onlinedocs/gcc/x86-Built-in-Functions.html, https://gcc.gnu.org/gcc-11/changes.html,
  https://gcc.gnu.org/onlinedocs/gcc/AArch64-Options.html; Clang: https://clang.llvm.org/docs/AttributeReference.html,
  https://releases.llvm.org/16.0.0/tools/clang/docs/ReleaseNotes.html
- x86-64 levels: https://gitlab.com/x86-psABIs/x86-64-ABI (`low-level-sys-info.tex`),
  https://gcc.gnu.org/pipermail/gcc/2020-July/233088.html
- Distributions: https://developers.redhat.com/articles/2024/01/02/exploring-x86-64-v3-red-hat-enterprise-linux-10,
  https://docs.redhat.com/en/documentation/red_hat_enterprise_linux/10/html/considerations_in_adopting_rhel_10/architectures,
  https://almalinux.org/blog/2025-05-27-welcoming-almalinux-10/, https://fedoraproject.org/wiki/Changes/Build_x86-64-v3_Packages,
  https://discourse.ubuntu.com/t/introducing-architecture-variants-amd64v3-now-available-in-ubuntu-25-10/71312,
  https://discourse.ubuntu.com/t/from-lts-to-lts-two-years-of-foundations-work-on-ubuntu/81259 (2026-04-28),
  https://lwn.net/Articles/1046319/, https://documentation.suse.com/sles/16.0/html/SLE-comparison/,
  https://news.opensuse.org/2023/03/02/tw-gains-optional-optimizations/, https://wiki.cachyos.org/features/optimized_repos/
- GitHub arm64 runners: https://github.blog/changelog/2025-01-16-linux-arm64-hosted-runners-now-available-for-free-in-public-repositories-public-preview/,
  https://github.blog/changelog/2025-08-07-arm64-hosted-runners-for-public-repositories-are-now-generally-available/,
  https://github.blog/changelog/2026-01-29-arm64-standard-runners-are-now-available-in-private-repositories
- Ubuntu 24.04 packages: https://packages.ubuntu.com/noble/qemu-user, `qemu-user-static`, `gcc-aarch64-linux-gnu`,
  `libc6-dev-arm64-cross`; qemu user mode: https://www.qemu.org/docs/master/user/main.html
- criterion 0.8.2: https://github.com/criterion-rs/criterion.rs; divan 0.1.21: https://github.com/nvzqz/divan; Google
  Benchmark 1.10.0: https://github.com/google/benchmark (`include/benchmark/utils.h`, `docs/user_guide.md`);
  nanobench 4.6.0: https://github.com/martinus/nanobench

Not checked:

- clang's version for x86 `target_clones` (14, inferred from the commit date, since the release notes do not say).
- SUSE's part in defining the x86-64 levels.
- Fedora's final decision on v3 packages (stalled at FESCo on 2026-05-05).
- The RHEL 10 release notes' own wording, which could not be fetched.
- Highway's dispatch advice in the words "per loop, not per element"; section 1.1 quotes what it does say.
- Whether Go's builders use qemu.
- How GitHub's runner hardware is spread across AVX-512 and SVE.
- AArch64 runs of any probe, which this machine cannot do.
