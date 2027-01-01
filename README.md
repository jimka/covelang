<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/logo/cove-dark.svg">
  <img src="docs/logo/cove.svg" alt="" width="200">
</picture>

# Cove

Cove is a fixed list of C23 with modules, methods and traits, `.` through pointers, struct composition, multiple return values, must-use results and generics. Every feature lowers to plain C you could have written by hand: no runtime, no hidden allocation, the same ABI, and C headers imported as they are.

## Why Cove

C is still the language of systems, libraries and ABIs, and its pain points are well known: headers that repeat declarations, name prefixes instead of namespaces, `->` beside `.`, out-parameters for a second result, error codes that are easy to drop. Languages that fix these also replace C's toolchain, ABI or memory model. Cove fixes these and keeps the rest of C23, compiling to readable C that clang builds, so your headers, libraries, debugger and optimizer keep working.

## A first look

```cove
// counter.cove
import std::io;

struct Counter {
    int hits;
    int misses;
}

impl Counter {
    void hit() {
        self.hits++;    // self is a Counter *, and . dereferences it
    }

    void miss() {
        self.misses++;
    }

    (int, int) totals() {
        return self.hits, self.misses;
    }
}

int main() {
    Counter c = {};
    Counter *p = &c;
    p.hit();                             // a method call through a pointer
    c.miss();

    int hits, int misses = c.totals();    // two results, no out-parameters
    io::printf("%d hits, %d misses\n", hits, misses);
}
```

It compiles to this C:

```c
// generated C, abridged
int main(void) {
    struct counter__Counter c = {};
    struct counter__Counter *p = &c;
    counter__Counter__hit(p);
    counter__Counter__miss(&c);
    auto cove_r19_5__ = counter__Counter__totals(&c); int hits = cove_r19_5__._0; int misses = cove_r19_5__._1;
    std__io__printf("%d hits, %d misses\n", hits, misses);
}
```

```console
$ cove run counter.cove
1 hits, 1 misses
```

## Features

- Modules: one file is one module, with generated headers and no name prefixes ([why](docs/rationale/modules.md)); export lines pass on what a module imports, a module, a C header or names ([why](docs/rationale/export-lines.md)).
- Methods: `impl` blocks attach functions to a struct, a built-in type such as `int` or a pointer type such as `char *`, and `x.m()` calls them, and `T::f()` a static function, also through a typedef such as `size_t` or `Vec3` ([why](docs/rationale/methods-and-impl-blocks.md)).
- Traits: compile-time contracts, which may take type parameters, `trait Matrix<T>`, checked by the compiler ([why](docs/rationale/traits.md)).
- Const methods: `int len() const` takes `self` as a pointer to `const`, so it works on `const` values ([why](docs/rationale/const-methods.md)).
- Dot through pointers: `.` works on values and pointers at any depth ([why](docs/rationale/dot-through-pointers.md)).
- Null-safe access: `p?.next?.count ?? 0` tests each pointer once, with no runtime ([why](docs/rationale/null-safe-access.md)).
- Composition: `compose` promotes a struct's members and methods ([why](docs/rationale/composition.md)).
- Must-use results: ignoring a result is a warning by default ([why](docs/rationale/must-use-results.md)).
- Multiple return values: `(int, Error) f()` instead of out-parameters ([why](docs/rationale/multiple-return-values.md)).
- Deferred statements: `defer free(p);` runs when the block is left, at its end or by `return`, `break`, `continue` or `goto`, copied to each exit with no runtime ([why](docs/rationale/deferred-statements.md)).
- C headers: `import c "stdio.h";` reads a header, with typed macros, function-like ones included, whose arguments are checked as C uses them, and methods on C structs ([why](docs/rationale/c-headers.md)).
- No macros of your own: a Cove file has no `#define`; `constexpr`, `enum`, `inline` functions, generics and `typedef` do its jobs, and a macro that has to stay one lives in a C header ([why](docs/rationale/no-macros-of-your-own.md)).
- Checked names and calls: `cove check`, and so the editor, reports a name nothing declares and a wrong number of arguments, asking the C compiler about builtins such as `__builtin_expect` ([why](docs/rationale/checked-names-and-calls.md)).
- Target files: `group.x86_64.cove` replaces `group.cove` when the build targets x86-64, so a module can use one architecture's intrinsics and still build elsewhere ([why](docs/rationale/target-files.md)).
- Documented C names: `[[doc(memcpy)]];` under a doc comment gives a C name Cove's own text in hover and the API reference ([why](docs/rationale/documenting-c-names.md)).
- Inlining: `inline` and `[[inline]]` place bodies for the C compiler to inline ([why](docs/rationale/inlining.md)).
- Copies per instruction set: `[[cpu("avx2")]]` compiles a function for AVX2 too and picks the copy when the program runs ([why](docs/rationale/copies-per-instruction-set.md)).
- Named variadic parameters: `...args` forwards variable arguments without writing a `v` twin, and the arguments of a `printf` call are checked against its format, whose `%s` takes a `Str` or a `String` too ([why](docs/rationale/named-variadic-parameters.md)).
- Default arguments: `int indent(int depth, int width = 8)` lets a call leave out trailing arguments, filled in where it is compiled, so `String::from("name")` needs no `nullptr` allocator ([why](docs/rationale/default-arguments.md)).
- Named arguments: `indent(2, .tabs = true)` names an argument and leaves the defaults before it out, so `sort_stable_with(people, .compare = by_name)` takes no allocator ([why](docs/rationale/named-arguments.md)).
- String literals as `Str`: `"…"` becomes a pointer and a length where a `Str` is wanted, and a `String` or `Utf8` passes to a `Str` parameter as its view ([why](docs/rationale/string-literals-as-str.md)).
- Arrays as slices: an array converts to a `Slice<T>` where one is wanted, and a `List` where it is an argument; `x[a:b]` gives a sub-slice, also of a `List` and of every type that gives a slice, and `s[i]` is an element of a slice, a `Str` or one of std's lists or deques, both checked in every build ([why](docs/rationale/arrays-as-slices.md)).
- 128-bit integers: `int128_t` and `uint128_t` are built in, and C's `__int128` works, so a 64×64→128-bit multiply is one instruction ([why](docs/rationale/128-bit-integers.md)).
- Vector types: `float<4>` is a SIMD vector with C's operators, `v.xyz` swizzles, `(float<4>){ v.xyz, 1 }` and one `bool` from `==`, lowered to the C compiler's vector extension ([why](docs/rationale/vector-types.md)).
- Matrix types: `float<4,4>` is four columns of `float<4>` with GLSL's layout and indexing, `*` the matrix product, a vector on either side, lowered to a struct of column vectors ([why](docs/rationale/matrix-types.md)).
- Generics: `struct Stack<T>`, `max<T>(…)` and `impl<T> Stack<T>`, one copy per type, with no `void *`, trait bounds such as `T: ops::Ord`, whose operators work on structs through an impl, operators between two types, `price * 3` through `impl ops::Mul<long> for Money`, one body for `float` and `double` over `T: ops::Float`, impls on every `float` and `double` vector or matrix of one shape, `impl<T: ops::Float> T<3>`, which an impl on one of them overrides function by function, impl parameters a bound decides, `impl<K: Elem<E>, V, E> Shelf<K, V>`, key forms through `ops::Key`, so a map of `String` keys is looked up by a `Str`, a literal or a `String`, defaults for trailing type parameters, `Pool<T, I = uint32_t>`, and calls that leave out the type arguments their arguments decide, `max(a, b)` ([why](docs/rationale/generics.md)).
- Supported C: a fixed list of C23, and an error naming the form to write for everything else, so every construct a file holds is one Cove's checks read, and C's `_Atomic`, `_Complex` and `_BitInt(N)` are spelled `atomic`, `complex` and `bitint(N)` ([why](docs/rationale/supported-c.md)).
- Syntax changes: a few C forms are rejected so the rest parses without guessing ([why](docs/rationale/syntax-changes.md)).
- Inner braces: each nested struct, union, array or vector in a brace list has its own braces, and leaving them out is an error that shows them ([why](docs/rationale/inner-braces.md)).
- Tests: `[[test]]` functions beside the code, run by `cove test` ([why](docs/rationale/tests.md)), and benchmarks beside them, run by `cove test --bench` ([why](docs/rationale/benchmarks.md)), with no framework and no cost to a normal build, mocks of any function, C ones included, and access to statics ([why](docs/rationale/mocks.md)).
- Exact parameters: `[[exact]]` makes a call that would convert an argument an error, so `test::equal<int>` of a `size_t` does not compile, while `test::equal<uint8_t>(b, UINT8_MAX)` does ([why](docs/rationale/exact-parameters.md)).
- Scripts: a file whose first line is `#!/usr/bin/env -S cove run` runs as `./tool`, and runs again without the C compiler until it changes ([why](docs/rationale/scripts.md)).
- Watching: `cove run --watch` builds and restarts the program, and `cove test --watch` runs the tests, each time a source file changes ([how](docs/build/commands.md#watching)).
- Queries: `cove query callers Point::sum` answers where a name is declared, who uses or calls it, what it calls and what implements it in a few lines, for AI agents that would otherwise grep and read files ([how](docs/build/queries.md)).
- Formatting: `cove fmt` lays out spaces, indentation, braces, blank lines and end-of-line comments by the code conventions, one statement per line, and VS Code's Format Document runs it ([how](docs/build/commands.md#formatting)). On request it sorts the imports too ([how](docs/build/commands.md#sorting-imports)).
- A standard library that costs what its C calls cost: `std::libc`, `std::types`, `std::math`, `std::io`, `std::fs`, `std::path`, `std::os`, `std::net`, `std::cli`, `std::time`, `std::random`, `std::thread`, `std::string`, `std::text` with its simdutf binding, `std::encoding`, `std::error`, `std::mem`, `std::slice`, `std::list`, `std::pool`, `std::heap`, `std::deque`, `std::hash`, `std::sort`, `std::map`, `std::set`, `std::ordered`, `std::bitset`, `std::fmt`, `std::json`, `std::csv`, `std::toml`, `std::ini`, `std::xml`, `std::protobuf` with `protoc-gen-cove`, a plugin of `protoc`, `std::bench` and `std::test` ([why](docs/rationale/the-standard-library.md)).

## Documentation

The documents below are also a website with search, at [covelang.org](https://covelang.org/).

| I want to | Read |
| --- | --- |
| Learn Cove from the beginning | [The Book of Cove](docs/book.md) |
| Learn Cove quickly, knowing C | [A Tour of Cove](docs/tour.md) |
| See small, complete programs | [Example programs](docs/examples.md) |
| Port C code, or mix C and Cove | [From C to Cove](docs/from-c.md) |
| Write Cove code the way std is written | [Code conventions](docs/conventions.md) |
| Understand a design choice | [Design rationale](docs/rationale.md) |
| Look up a language rule | [Language specification](docs/spec.md) |
| Choose and use a standard library module | [The standard library](docs/std/README.md) |
| Look up a standard library function, type or constant | [The API reference](docs/api/README.md) |
| Look up a command or a `cove.project` key | [Building Cove programs](docs/build.md) |
| Let an AI agent ask about a program's names | [Queries](docs/build/queries.md) |
| Set up VS Code, or debug a program | [Editors and debugging](docs/editors.md) |
| Find where a program spends its time | [Profiling Cove programs](docs/profiling.md) |
| See how std's speed compares with C, C++, Rust and Zig | [How std compares](docs/performance.md) |
| See what changed between releases | [Release notes](docs/releases.md) |

The source is on GitHub, at [github.com/jimka/covelang](https://github.com/jimka/covelang). Report a bug or ask a question in its [issues](https://github.com/jimka/covelang/issues).

## Status

Early: the latest release is 0.3.0, and the language is still changing ([Release notes](docs/releases.md)). Developed on Linux; elsewhere, set `COVE_HOME` ([docs/build.md](docs/build.md)).

## Install

```sh
make                          # builds build/debug_checked/cove, nproc / 2 + 1 jobs at a time unless given -j
make test                     # runs tests/run.sh on build/release/cove, reusing passes whose inputs did not change
make test FRESH=1             # the same, running every check
make test-checked             # the same on build/debug_checked/cove, under ASan and UBSan, and std's tests in every configuration
make lint                     # checks cove's sources with clang-tidy, again only those changed since its last pass
make PROFILE=release install  # installs /usr/local/bin/cove, cove-perf2cpuprofile, cove-mcp, protoc-gen-cove and the standard library; set PREFIX to change
make docs                     # builds the website into build/site; the first run downloads MkDocs
make vscode                   # writes build/cove.vsix, the VS Code extension (docs/editors.md)
make simdutf                  # builds simdutf into build/simdutf for std::text::simdutf's tests; the first run downloads it
build/debug_checked/cove run tests/run/shapes/main.cove
```

Building needs clang 20 (Debian and Ubuntu: `clang-20`), which builds `cove` itself, and libclang 20 with its headers (`libclang-20-dev`); `make lint` also needs clang-tidy 20 (`clang-tidy-20`), which checks it. `make test` also needs clang 20's sanitizer runtime (`libclang-rt-20-dev`), as it runs std's tests under UndefinedBehaviorSanitizer. `make test-checked` also runs std's tests for AArch64 and RISC-V 64 under QEMU's user mode (`make test` where `ONLY` names those runs) where `qemu-user-binfmt` and each target's cross linker, C library and libgcc are installed, and prints a `SKIP` line otherwise ([Instruction sets](docs/build/compiling.md#instruction-sets)). `make LLVM_CONFIG=llvm-config-NN` uses another LLVM version, whose clang++ and clang-tidy then build and check `cove` and whose clang builds the output. The built `cove` loads that libclang when it runs and compiles with that LLVM's `clang`, so an installed `cove` needs both (Debian and Ubuntu: `libclang1-20` and `clang-20`), and `llvm-20`, whose `llvm-objdump` reads a release build's `[[cpu]]` copies for the gain warning ([spec 7.18](docs/spec/7-18-copies-per-instruction-set.md)).

The container image `ghcr.io/jimka/cove` holds `cove` with everything it needs, to build Cove projects without installing it and in CI ([Container images](docs/build/container-images.md)).

A program with several files is a project, and `cove test` runs its tests ([Building Cove programs](docs/build.md)):

```sh
export PATH="$PWD/build/debug_checked:$PATH"
cove init hello && cd hello && cove run
```

## License

Cove is licensed under the [Apache License v2.0 with LLVM Exceptions](https://github.com/jimka/covelang/blob/main/LICENSE). The exceptions mean that the parts of the standard library that compiling places in your programs carry no notice or attribution requirement of Cove's. Two ports in it come under the MIT license, whose notice asks to be kept in copies: rapidhash, in `std::hash::rapidhash`, and the tables of `std::text::utf8`'s validation, from simdutf. Their notices are in [lib/std/hash.cove](https://github.com/jimka/covelang/blob/main/lib/std/hash.cove) and [lib/std/text/utf8/scan/portable.cove](https://github.com/jimka/covelang/blob/main/lib/std/text/utf8/scan/portable.cove). `std::hash`'s hash of `Str` keys is a port of foldhash under the zlib license, which asks for its notice in source copies only, kept in the same file.
