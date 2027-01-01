# Compiling

## Instruction sets

The standard library uses the widest code the build's C flags enable, chosen at compile time, and on x86-64
`utf8::validate`, `utf8::count`, `Str::find`, `Str::rfind`, `Str::find_any`, `crc32::update`, `BitSet::count` and the
[whole-array functions](../std/math.md#whole-arrays) of `std::math` ask the processor at run time for wider code where
the flags leave the choice open, and so do the sine and cosine of `std::math`, `Mat4d::rotation`'s aside. Its SIMD code
is in small leaf modules: each passes on a `portable` submodule and has target files for x86-64 and AArch64 where they
pay, with the same names ([spec 2.7](../spec/2-modules.md#27-target-files)). In a target file, code that needs more than
the architecture's baseline is under `#ifdef` on the macro its flag defines, and calls the portable code otherwise,
except the kernels of those on x86-64, which every build compiles, each for the instructions it names, and which run
only where the processor has them. The sine kernels of `std::math` use `[[cpu]]` in `math.cove` instead ([spec
7.18](../spec/7-18-copies-per-instruction-set.md)).

| Target and flags | What std uses |
| --- | --- |
| x86-64, any flags | SSE2 for the groups of [std::map](../std/map.md) and [std::set](../std/set.md), 16 slots each |
| x86-64, any flags | SSE2 for ASCII, and Keiser–Lemire's validator 32 or 16 bytes a lookup as the processor has AVX2 or SSSE3, in [`utf8::validate`](../std/text.md), chosen at run time; about 10 times as fast as the decoder on 64 KiB of Cyrillic with AVX2, 6 times with SSSE3 (2026-12-06, Ryzen 9 7900); AVX2 for [`Str::find`](../std/string.md)'s pair search when the processor has it, about 1.8 times as fast as its portable vectors on "tehn" in 64 KiB of words (plan `std-text-speed`'s measurements, 2026-12-06, Ryzen 9 7900), and for `Str::rfind`'s and `Str::find_any`'s kernels, 32 to 128 bytes a step; AVX2 for [`utf8::count`](../std/text.md) from 32 bytes when the processor has it, 128 bytes a step, about 1.8 times as fast as its portable vectors on 64 KiB of Cyrillic (runs of `make bench-compare` before and after plan `std-utf8-count-speed`, 2026-12-06 and 2026-12-07, Ryzen 9 7900) |
| x86-64 with flags that enable AVX2 (`-march=x86-64-v3` and later) | the AVX2 kernels of `utf8::validate`, `utf8::count`, `Str::find`, `Str::rfind` and `Str::find_any` without asking |
| x86-64, any flags | SSE4.2's `pcmpestri` for [`Str::find_any`](../std/string.md) on texts below 32 bytes with sets of up to 16 bytes, when the processor has it |
| x86-64 with flags that enable SSE4.2 (`-march=x86-64-v2` and later) | `find_any`'s `pcmpestri` path without asking |
| x86-64, any flags | carry-less multiplication for [`crc32::update`](../std/hash.md), 512, 256 or 128 bits wide as the processor has VPCLMULQDQ with AVX-512, VPCLMULQDQ with AVX2, or PCLMULQDQ with SSE4.1, chosen at run time; 12 times as fast as the portable tables at 4 KiB in std's `checksums_4_kib` benchmark (2026-12-06, Ryzen 9 7900) |
| x86-64 with flags that enable VPCLMULQDQ and AVX-512 (`-march=znver4`, `-march=sapphirerapids`, `-march=x86-64-v4 -mvpclmulqdq`) | the 512-bit fold without asking |
| x86-64 without VPOPCNTDQ in the flags (the default, and the `-march=x86-64-vN` levels) | for [`BitSet::count`](../std/bitset.md), AVX-512's `vpopcntq` where the processor has it, else Harley–Seal over 32-byte vectors in AVX2 where the flags or the processor allow, else in SSE2; with `COVE_STD_NO_RUNTIME_SIMD`, Harley–Seal in the flags' width |
| x86-64 with flags that enable AVX-512 VPOPCNTDQ (`-march=znver4`, `-march=icelake-server`, `-mavx512vpopcntdq`) | `vpopcntq` for `BitSet::count`, chosen by the flags |
| x86-64, any flags | AVX2 for the [whole-array functions](../std/math.md#whole-arrays) of `std::math`, `translate_all` and `scale_all` aside, when the processor has it, 1.3 to 2 times as fast as in SSE2 over 1,024 elements (2026-12-20, Ryzen 9 7900) |
| x86-64, any flags | AVX2 and FMA for the [sine and cosine](../std/math.md#sine-and-cosine) of `std::math`'s vectors and quaternions, `Mat4d::rotation`'s aside, when the processor has both: `Vec4f`'s `sincos` 1.4 times as fast as in SSE2, `Vec4d`'s 1.6 times and `Mat4f::rotation` 1.3 times (2026-12-24, Ryzen 9 7900) |
| AArch64, any flags | Neon for the groups of std::map and std::set, 8 slots each, and for Keiser–Lemire's validator in `utf8::validate` |
| AArch64 with `-march=armv8-a+crc`, or `-march=armv8.1-a` and later | the CRC32 instructions for `crc32::update` |
| x86-64, any flags | SSE's `rsqrtss` for [`normalize_fast`](../std/math.md) |
| AArch64, any flags | Neon's `frsqrte` for `normalize_fast`, and the `float` 4×4 inverse in cglm's NEON order |
| any other target | the portable code |

The language's own matrix products follow the flags too ([spec 7.17](../spec/7-17-matrix-types.md)). An optimized x86-64 build computes a product of 2-row `float` matrices two columns to a 128-bit register. With AVX (`-mavx`, or `-march=x86-64-v3`), it does the same for 3- and 4-row `float` and 2-row `double` matrices in 256-bit registers. A `float<4,4>` product then takes 1.3 ns, against 2.1 without AVX.

No `-march=x86-64-vN` level enables VPCLMULQDQ or VPOPCNTDQ, so only flags such as those in the 512-bit fold's row make
CRC-32's choice a constant without the macro below, and only those in `vpopcntq`'s row the bit set's. Set the flags in a profile; its `cflags` replace the default, so keep `-O2`:

```toml
[profile.release]
cflags = ["-O2", "-march=x86-64-v3"]
```

A program built with such flags runs those instructions wherever it runs, and dies with `SIGILL` on a processor without
them, so give the flags of the oldest processor it must run on, or `-march=native` for the machine that builds it. The
kernel `utf8::validate` runs is the widest the processor runs, unless the flags enable AVX2, the widest; so is
the kernel of `utf8::count`, `Str::find`, `rfind` and `find_any`, whose `pcmpestri` path for short texts is chosen the same way, at
compile time from `-march=x86-64-v2`, which enables SSE4.2; the fold `crc32::update` runs is the widest the processor runs, unless the flags enable VPCLMULQDQ and
AVX-512, which make it the 512-bit fold; and the kernel of `BitSet::count` is the widest the processor runs, unless the
flags enable AVX-512 VPOPCNTDQ, which make it `vpopcntq`. A program may import `std::map::group::portable`,
`std::hash::crc32::portable`, `std::text::utf8::scan::portable`, `std::string::search::portable`,
`std::bitset::popcount::portable` or `std::math::arrays::portable` itself to get the portable code on any target, as
std's tests do to compare the two. `utf8::count`, `ascii::equals_ignore_case` and `Str::find` use portable 16-byte
vectors, which compile to SSE2 and Neon with any flags; on x86-64, the AVX2 kernels of `utf8::count` and `Str::find`
take the place of their vectors when the processor has AVX2.

A build that defines `COVE_STD_NO_RUNTIME_SIMD` asks the processor nothing: `utf8::validate`, `utf8::count`,
`Str::find`, `rfind` and `find_any`, `crc32::update`, `BitSet::count`, `std::math`'s whole-array functions and its sine
and cosine run the kernel the flags enable, with SSE2 or the portable code below it, so the program runs the same code
on every processor. At the default flags, which enable SSE2 only, that is no UTF-8 kernel, so `validate` decodes every
block that is not all ASCII, about ten times as slowly on Cyrillic text, `utf8::count`, `Str::find`, `rfind` and
`find_any` run their portable kernels, and the whole-array functions run in SSE2, as do the sine and cosine. Define it
with `--cflag -DCOVE_STD_NO_RUNTIME_SIMD`, or in `cflags` under `[build]` or a profile:

```toml
[build]
cflags = ["-DCOVE_STD_NO_RUNTIME_SIMD"]
```

On AArch64 and RISC-V 64 it changes nothing, since std asks the processor nothing there.

A function of your own marked `[[cpu]]` asks the processor the same way ([spec
7.18](../spec/7-18-copies-per-instruction-set.md)). Its copy for a set is compiled only where the target is x86-64, the
build does not define `COVE_STD_NO_RUNTIME_SIMD`, and the flags do not enable the set already.

A release build warns where a set's copy gains nothing over the flags' copy ([spec
7.18](../spec/7-18-copies-per-instruction-set.md)). To read the copies, it keeps each one as a function of its own and
runs the `llvm-objdump` of clang's LLVM installation over the program (Debian and Ubuntu: `llvm-20`). A stripped
program, with `-s` in `ldflags`, gives a warning that Cove cannot tell, which `-Werror` makes an error, so strip the
program after the build instead. The standard library's copies are neither kept nor checked, since the program cannot
change their markings.

The macro also makes a small program smaller. Asking the processor needs the C compiler's runtime library, whose
detection of Intel's and AMD's processors adds 5,270 bytes to an x86-64 release build (2026-12-20, clang 20 with GCC
13's libgcc):

- It is there once, however many modules ask, and even when the program calls nothing that asks. It runs before `main`,
  and the linker removes unused functions but keeps code that runs then.
- Importing `std::string`, `std::text::utf8`, `std::hash::crc32`, `std::bitset` or `std::math` brings it in, and so does
  a module that imports one of them, such as `std::io`, `std::fmt` or `std::map`. `std::list`, `std::slice` and
  `std::mem` do not. A function of your own marked `[[cpu]]` brings it in too, where the flags leave one of its sets
  open.
- `COVE_STD_NO_RUNTIME_SIMD` leaves it out. So does `-march=x86-64-v3`, except with `std::hash::crc32` and
  `std::bitset`, which still ask for wider instructions.

To test a project for another 64-bit architecture on this machine, put `--target=<triple>` in `[build]`'s `cflags` and
`ldflags`, `ldflags` because the target must also reach the link:

```toml
[build]
cflags = ["--target=aarch64-linux-gnu"]
ldflags = ["--target=aarch64-linux-gnu"]
```

Then `QEMU_LD_PREFIX=/usr/aarch64-linux-gnu QEMU_CPU=max cove test` builds the tests with that architecture's target
files and runs each executable under QEMU's user mode, which the kernel's `binfmt_misc` starts for a program of another
architecture. `QEMU_LD_PREFIX` names the directory that holds the target's dynamic loader and C library, without which
every executable fails with `Could not open '/lib/ld-linux-aarch64.so.1'`, and `QEMU_CPU=max` turns on every optional
instruction QEMU emulates, the CRC32 ones included. On Debian and Ubuntu it needs `qemu-user-binfmt` and the target's
`binutils-<triple>`, `libc6-dev-<arch>-cross` and `libgcc-13-dev-<arch>-cross`, where `<arch>` is `arm64` for
`aarch64-linux-gnu` and `riscv64` for `riscv64-linux-gnu`. `-fsanitize` needs clang's runtime for the target, which
those packages do not hold. QEMU's timings say nothing about real hardware, so this checks correctness, not speed.
An emulated test runs several times slower than a native one, so a long test may need more than `cove test`'s default
of 10 seconds: `--timeout 60` gives each 60. For one run without the `cove.project`
entries, add `--cflag --target=aarch64-linux-gnu` to the command.

The repository's `make test-checked` and its container image's test stage run std's tests this way, for AArch64 in debug, in release with asserts and with
`-march=armv8-a+crc`, and for RISC-V 64 in debug and in release with asserts, leaving out the host's own architecture,
which the native runs test, and gives each emulated test 60 seconds. Where the C compiler cannot build an empty program
for a target, or the machine cannot run it, it prints a `SKIP` line for each of that target's runs with the first line of
the tool's message instead. `make test` runs these runs, and the runs with wider instruction sets, only where `ONLY`
names them, as in `make test ONLY='std*'`.

## The compile commands

A project compiles each generated C file into its own object, then links the objects, all from the project directory:

```text
cc -std=c2x -D_DEFAULT_SOURCE -Wno-psabi -fno-builtin-fmaximum_num … -I build/debug/c -I source [-I <dir>…] <cflags> -c build/debug/c/net__greet.c -o build/debug/obj/net__greet.o -MD -MF build/debug/obj/net__greet.d
cc build/debug/obj/main.o build/debug/obj/net__greet.o -o build/debug/hello <ldflags> -lm
```

`-I` follows `-I <c dir>` for the source root, then each other directory that supplied a module, in [search order](projects.md#finding-modules). `<cflags>` are `-g -gdwarf-4 -gno-column-info` when debug information is on, then `-flto=auto` when the profile's `lto` is on, then `-DNDEBUG` when its `asserts` is off, then each package's compile flags, then `[build] cflags`, then the profile's `cflags`, then each `--cflag`. `<ldflags>` are `-flto=auto` when the profile's `lto` is on, then `-Wl,--compress-debug-sections=zlib` when debug information is on, then `-Wl,-z,now`, then `[build] ldflags`, then the profile's `ldflags`, then each `--cflag`, then for each library of `import c … link`, `-l<name>`, and for each package of `pkg`, its link flags (importers first, each once, an import's libraries before its packages), then `-l<name>` for each of `libs`. An object is named after its C file, so module `net::greet` gives `net__greet.o`. `-Wno-psabi` silences clang's warning that a vector of 32 bytes or more passed by value without AVX changes the ABI, which matters only between objects built with different flags, which one build does not mix (spec 7.11); a `--cflag -Wpsabi` comes later and wins. `-fno-builtin-fmaximum_num` and the five flags after it, for `fminimum_num` and the `f` and `l` forms of both, make clang call the C library's functions. Without them, clang 20 uses code of its own, which on x86-64 returns the wrong one of two numbers and crashes the compiler on the `long double` forms. `-D_DEFAULT_SOURCE` makes glibc's headers declare POSIX.1-2008's names and glibc's default BSD and System V additions, which `-std=c2x` hides, such as `clock_gettime`, `O_CLOEXEC` and `fileno`. GNU's own names, such as `memrchr` and `pipe2`, still need `-D_GNU_SOURCE` in `cflags`. `-U_DEFAULT_SOURCE` in `cflags` removes it for C that must not see those names; std's modules that use them, such as `std::io`, then fail to compile.

So `--cflag` goes to both commands, and the keys of `cove.project` go where their names say: `cflags` to the compile, `ldflags` to the link. clang takes most compile options at the link without a word. It warns about some flags that only one of the commands uses: `-L<dir>` and `-Wl,…` at each compile, `-Wa,…`, `-mllvm …` and `-x c` at the link. `--cflag -Werror` makes the warning an error. Put such a flag in `ldflags` or `cflags` instead. An option can also mean something at the link: `--cflag -ffast-math` makes the whole program round subnormal numbers to zero, which it does not do from `cflags`.

A module that has no definition, `static_assert` or preprocessor line, such as `std::libc::io`, gets its header but no C file and no object; every command that generates C removes a C file of it that an earlier run wrote.

A single file compiles and links as a project does, with the commands above: `cove build` into `obj/` beside its C, in `cove-out/` or `-d DIR`, and `cove run` in its cache directory. Its `<cflags>` are the debug flags (unless `--no-debug-info` is given), the packages' compile flags and then the `--cflag`s, and its `<ldflags>` the compression flag (unless `--no-debug-info` is given), `-Wl,-z,now`, then the `--cflag`s, then `-l<name>` for each `link` library and each package's link flags, ordered as in a project, then `-lm`.

`-Wl,-z,now` makes the dynamic loader bind every function a program calls in a shared library, such as the C library's `memcpy`, when the program starts, rather than at each function's first call. The loader can then make the global offset table (GOT), the table of those functions' addresses, read-only (full RELRO), so a bug that writes over memory cannot redirect a call by overwriting an entry. Ubuntu's own programs and those rustc builds are linked the same way. Start-up was unchanged in plan `release-no-plt`'s measurements (2026-12-06, clang 20, AMD Ryzen 9 7900, WSL2): 550 µs a run with it and `-fno-plt` against 557 µs without either, for a hello world started 6,200 times each. A function the libraries present at run time lack now stops the program when it loads rather than when it is first called. `-Wl,-z,lazy` in `[build]`'s or a profile's `ldflags`, or `--cflag -Wl,-z,lazy`, comes later and restores lazy binding; with `--cflag`, clang warns at each compile that it is unused there. A static executable (`-static`) binds nothing at run time, so the flag changes nothing in it. Cove does not add `-fno-plt`, which calls those functions through the GOT directly: in the same measurements, no benchmark of std's tests got faster with it beyond its run-to-run spread, a loop doing nothing but copy 8 bytes with `memcpy` saved about 0.2 ns a call, and for RISC-V 64 clang 20 ignores it with a warning. A project may still add it to `cflags`.

## Incremental builds

Every build, of a project or a single file, runs the whole Cove frontend, but compiles only the objects that are out of date, up to `-j N` at once. An object is compiled again when:

- it, its dependency file `obj/<module>.d`, which the C compiler writes with `-MD`, or its record `obj/<module>.sum` is missing;
- a file the dependency file lists, such as the module's C file, a generated header or a C header it includes, is missing or its content changed: the record holds a digest of the paths and contents of those files, as cove read them before the object was compiled, so a header saved while its program compiles is compiled by the next build. Modification times are not compared, so touching a file without changing it compiles nothing, and a clock that steps back cannot hide an edit;
- the compile or link command changed, as when `lto`, `asserts`, `debug_info` or a flag changes, or the compiler did: `obj/command` holds both, with the compiler's path and a digest of the file it runs, `/usr/lib/llvm-20/bin/clang` on Ubuntu, and when they differ from the current ones every object is compiled again, so objects of two compilers are never linked together.

Until every compile of a build succeeds, `obj/command` (after a change of commands) and the records of the objects being compiled are removed, so a build that fails or is interrupted is followed by compiling those objects again.

Since only contents count, editing a function body recompiles only its module, unless the function is `inline` or an `[[inline]]` call names it, so its copy is in its module's header (spec 7.5), or it is generic, so its copies are in the C file of each module that uses it (spec 8.5): editing it recompiles every module that includes the header or holds a copy, the one whose C file changes. Changing the length of an exported array recompiles the modules that include its module's header, which declares the array with its length (spec 7.4), and changing only its values does not. Changing a type, or a constant its types header defines, recompiles the modules whose C includes the types header of its import cycle: its own and those that import it, directly or not. The executable is removed and linked again when the commands changed, an object was compiled, it is missing, or the list of objects differs from `obj/objects`, the list of its last link, as when a module gains its first definition or loses its last, so a build that fails while compiling leaves no executable. The compiler output of each object is printed when its compile finishes, so the messages of parallel compiles do not interleave. After a failed compile no new compile starts and nothing is linked.

A build removes the files of modules that are gone. Each run that writes the generated C lists the files it wrote in `cove-generated` in that directory, and removes each file the previous list names and the new one does not, such as the C file and header of a deleted or renamed module, or the C file of a module that no longer has one; a file that does not start with cove's `/* Generated by cove` banner is kept. After each successful link, the objects of the previous link that this one did not use, as `obj/objects` lists them, are removed with their `.d`, `.sum` and `.log` files. Nothing else in `build/` is removed, so a file of your own there stays until `cove clean` removes `build/` as a whole. A single file's C directory, `cove-out/` or `-d DIR`, is pruned the same way, so two files that share it remove each other's C. On a case-insensitive file system, renaming a module only by case (`old` to `Old`) removes its new C file under the old name, so that one build fails and the next succeeds.

### Builds at once

A second build in the same directory waits for the first, and says so on stderr: `cove: note: waiting for another cove that builds here, which holds 'build/debug.lock'`. It then reads the sources as they are at that moment, with the `cove.project` it read before it waited.

| Command | Lock |
|---|---|
| `cove build`, `cove run` and `cove emit` in a project | `build/<profile>.lock` |
| `cove test` | `build/<profile>-test.lock`, also while its tests run |
| `cove build FILE` and `cove emit FILE` | `cove-lock` in `cove-out/` or `-d DIR` |
| `cove run FILE` | the lock of the file's cache directory ([Scripts](commands.md#scripts)), without the note |

So debug and release builds do not wait for each other, and `cove check` never waits. `cove run` gives up the lock once the program has started. Nothing has to be removed after a build that was killed: the system frees the lock when `cove` and the C compilers it started have ended. A directory whose file system has no `flock` cannot be built in, which is an error that names the lock.

### Dependency files

A dependency file is read as make reads it, so a path with a space, a `#` or a `$` that the compiler escaped counts as one file. When a compiled object's dependency file, or a file it lists, cannot be read, a warning names it: that object is compiled again on every build.

Limits: a file that only the C compiler reads, such as one a header names with `#embed`, may be missed when it is saved while the first object that reads it compiles; files that builds before cove kept these lists left behind, and the files of an object compiled by a build that failed whose module is gone before the next successful link, stay until `cove clean`. `cove clean` forces a full build.

## The C header cache

Reading the headers named by `import c` is the slowest part of `cove` itself. libclang parses them twice for each distinct module C file, the headers of a module and of its imports, which most modules share: about 320 ms with `std::libc` (2026-12-26) and 0.4 s with `<gtk/gtk.h>`. A header whose files use a macro that another header of the C file defines, as glibc's `unistd.h` tests `stdio.h`'s, is parsed twice more, alone, once a run.

`cove` keeps what it read in one directory that every program, project and check of the user shares: `$XDG_CACHE_HOME/cove/c-headers/`, else `$HOME/.cache/cove/c-headers/`. It holds three kinds of files:

- a part file, `<digest>.part`, with the names one header declares, one file for all module C files that read the header alike;
- a section file, `<digest>.section`, per distinct module C file, with what else libclang read from it and the list of its parts;
- an answers file, `<digest>.answers`, per distinct module C file, with libclang's answers to the questions Cove asked about it. One more per set of C flags, shared by every program, holds the answers that no header can change, such as what `__builtin_clzll` is.

A header has a part for each meaning it has in some C file. A header that declares `W` as `long` after `#define WIDE` and as `int` without it has two. The parts, sections and answers of all of std's tests hold about 12 MB.

It also holds a `<digest>.names` file, of about 2 MB with std, for each set of modules whose names Cove looked for an undeclared name in ([Names](editor-index.md#names)). Each project and each directory of single files has its own when its modules or C flags differ. A `<digest>.target` file per set of C flags holds the target and the limits of its number types.

Cove loads libclang when it first asks it something, so a command whose every answer the cache holds runs without it.

A later command reads a module's C file from its section instead of from the headers when all of these are unchanged:

- the `cove` executable, and the path, size and time of libclang's library file;
- the flags given to libclang, which are the C compiler's but the `-I` ones and any that starts with `-g`, so `debug_info` does not count: `-D_DEFAULT_SOURCE`, `-Wno-psabi`, the six `-fno-builtin-…`, `-flto=auto` when the profile's `lto` is on, `-DNDEBUG` when its `asserts` is off, the `cflags` of `[build]` and of the profile, each package's compile flags and each `--cflag`;
- the value of `C_INCLUDE_PATH`, whose directories, as `-isystem` ones, make the headers found there system headers, whose errors clang drops;
- the module's list of headers, its imports' and its own, in order, and whether it reads them with strict or transitive visibility;
- the content of every file those headers include, directly or not, as libclang read it, alone too;
- what each name that those files `#include` or test with `__has_include` finds: the files of that name in the directory of the file that names it, and then in each `-I` directory and each directory of `CPATH` and `C_INCLUDE_PATH`, in order.

The last check replaces the `-I` and `CPATH` directories, which differ from program to program. Two programs that import the same headers thus share their sections: a program that imports `std::io` emits in about 0.04 s with the sections another program wrote, against 1.1 s when it reads the headers itself (2026-12-26). A program's own headers are shared only between programs that spell their paths the same, since a section holds the paths as libclang spells them: `source/x.h` and `./x.h` differ.

A change of the first three makes `cove` read every module's C file again. A change of the others reads again only the C files it reaches, and writes their sections again, and a new part for each header that now declares something else. The parts of the other headers stay as they are. A module's C file holds the headers of every module it imports, so `source/main.cove`'s holds every header of the program. It is read again at any edit of a header and at a new `import c`, while the C files of the modules that do not import the change, such as `std`'s, come from the cache. As for objects, only contents count, not modification times.

Cove reads those tests from the text of each header, once the lines a `\` joins are joined. It keeps a C file only when the text of every file it reads tells all the files that file makes clang look up besides its `#include` lines:

- each `__has_include` or `__has_include_next` is a plain test on an `#if` or `#elif` line, after no macro call and no `*/`, `$`, `\`, control or non-ASCII character on that line, as in `#if __has_include("foo.h")` or `__has_include_next(<stddef.h>)`, with a name that holds no `'`, `"`, `\`, `?`, `//` or `/*` and does not start with `/`; or it only asks whether the test exists, on an `#ifdef` line or after `defined` on an `#if` or `#elif` line, after no macro call;
- the text spells none of the words `embed`, `__has_embed`, `dependency` and `include_alias`, which `#embed`, `#pragma GCC dependency` and `#pragma include_alias` use to look up files, nor `??/`, the trigraph that joins lines under a standard before C23, nor a part of `__has_include` or `__has_embed` that one `##` can complete, as `__has_`.

The words count anywhere, in comments and strings too. glibc's and clang's own C headers mostly test names plainly, so most C programs and `std` keep their sections. A header that tests a name through a macro, as in `#define HAVE_FOO __has_include("foo.h")` or `__has_include(CONFIG_HEADER)`, or whose comment mentions a dependency, as glibc's `dlfcn.h` and `elf.h` and GLib's headers do, is not kept, nor is any C file that reads it; neither is `sys/stat.h` under `_GNU_SOURCE`, whose `bits/statx.h` names `__has_include` in a comment. When the flags, `-D` ones included, spell such a test or word, or name a configuration file (`--config`), a VFS overlay, modules or MSVC's rules (`-fms-compatibility` or a Windows target, under which a quoted name is looked up from every file of the include stack), no C file is kept. `cove` reads such a C file every time, and keeps its answers for the run only.

Each file is written under a name of its own and then renamed into place, so parallel runs never see half a file being written, and one that a full disk cuts short is removed. Two runs that write one answers file at once keep the answers of one of them, and a later run asks the others again. The cache never fails a run: a run that fails while reading the headers leaves the cache as it was, and a file that cannot be read or written is skipped without a message. A file that was edited or cut short is ignored and written again. A section with a part that is missing or damaged is not used: the run reads that C file's headers and writes both again.

The directory is pruned after a run that wrote to it, once its files hold more than 1 GiB: the files written longest ago go first, until they hold at most 768 MiB. Reading a file does not count as writing it. A run that writes a section writes all its parts just before it, also those that are there already, so a part goes about when the last section that lists it does. `cove clean` leaves the shared cache alone; `rm -rf ~/.cache/cove/c-headers` clears it.

When neither `XDG_CACHE_HOME` nor `HOME` is an absolute path, or the directory cannot be created, as with a `HOME` of `/dev/null`, the cache goes with the generated C: `build/<profile>/c/` in a project, `cove-out/` or `-d DIR` for a single file. `cove run` on a file then builds in a temporary directory and reads the headers every time (see [Scripts](commands.md#scripts)). `cove check` uses the same cache as the build.

While libclang answers one of Cove's questions about a module's C file, an empty file `cove-c-headers.c` stands in the generated C's directory, as libclang keeps the headers it parsed for the next question only for a file it finds on disk. `cove` removes it after each question; one that a killed run left is empty and does no harm.

Before 2026-12-22, `cove` kept this cache with the generated C, in `cove-c-headers.cache` and `cove-c-macros.cache`, and until 2026-12-25 the lines each `#if` keeps, in `cove-c-kept.cache`. It no longer reads those files; `cove clean` removes them with the rest of `build/`.

The parts and sections also keep where each header declares each name, struct member and tag, for the editor index. The parts keep how each function-like macro uses its arguments in a call with one per parameter too. libclang's answers for other calls, and which lines a module's own `#if`s keep, are kept in the answers files, each under the digest of the C file it is about and what its names find, so a changed C file asks only its own questions again. A module whose own `#if` lines test for a file with `__has_include` or `__has_embed`, or read `__LINE__`, is asked in every run instead, as no digest holds what they depend on.

Limits: the names a header includes or tests are looked up in the `-I`, `CPATH` and `C_INCLUDE_PATH` directories and the including file's directory, but not in the C compiler's own system directories, nor in `-isystem`, `-iquote` or `-idirafter` ones. A header newly installed in one of those, ahead of the one that supplied a name, is not noticed until a file the section lists or the header list changes; delete the cache after such an install. A test or pragma word that a macro's expansion forms is not seen: one that `##` pastes together, as `CAT(__has_, include)("foo.h")` with `#define CAT(a, b) a ## b`, or `CAT(depend, ency)` in a `_Pragma`, or a `<…>` one, or one after `defined`, in the arguments of a call that a macro's expansion opens, whose words the preprocessor expands. A header newly made for such a test is not noticed until a file the section lists changes, or the cache is deleted. The cache is off where `/proc/self/exe` cannot be read (outside Linux).
