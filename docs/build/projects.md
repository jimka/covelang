# Projects and packages

## Creating a project

```console
$ cove init hello
created project 'hello'
$ cd hello
$ cove run
Hello, Cove
```

`cove init [DIR]` creates a project in `DIR`, or in the current directory without one. The project's name is the directory's name. It writes `cove.project` and `source/main.cove`, adds `/build/` to `.gitignore`, and runs `git init` unless the directory is already inside a git repository or git is not installed. It never overwrites an existing `cove.project` or `source/main.cove`.

A project name uses letters, digits, `_` and `-`, and is not `c` or `obj`.

## Layout

```text
hello/
  cove.project           settings
  source/main.cove       the entry module, main
  source/net/greet.cove  module net::greet
  build/debug/           output of the debug profile
    c/                   generated C and cove-generated (the files it lists); the C header cache is shared by
                         every project (see The C header cache)
    obj/                 one object per module that has a C file, with its .d and .sum files, the command stamp,
                         and the list of linked objects
    hello                the executable
  build/release/         output of the release profile
  build/debug-test/      output of `cove test` (see Testing), and build/release-test/ with --release
```

Module names are paths relative to `source/`, or to the `COVE_PATH` or system directory a module is found in (see Finding modules). The entry is always `source/main.cove`.

## Finding modules

`import foo;` looks for `foo.cove` in `source/`, then in each directory of the colon-separated environment variable `COVE_PATH`, then in the system directory, and the first match wins. The system directory is `COVE_HOME` if set, else `../lib/cove` beside the `cove` executable (found through `/proc/self/exe`, so other systems need `COVE_HOME`). The top-level name `std` is reserved: `import std::text;` looks only in the system directory. A relative `COVE_PATH` entry means a directory under where `cove` was started.

A module may have a target file per architecture beside its file: when the build targets x86-64, `import group;` takes `group.x86_64.cove` instead of `group.cove` from the directory where it finds either (spec 2.7). The target is the first part of the triple libclang gives with the C flags (`[build] cflags`, the profile's `cflags`, then each `--cflag`), so `--target=<triple>` among them counts, and libclang reads the headers for that triple. It is asked on every run, which takes a few milliseconds. `cove deps` shows the file each module comes from. A change of target changes the commands or the generated C, so incremental builds and the header cache follow it, and the C file names stay the same. Where libclang gives no triple, as for flags it cannot parse, such as `--target=nonsense`, an import of a module with a target file is an error that says why, and other imports work, so `cove check` still reports what it can; when a package's compile flags (see Packages) change the triple, the build stops with an error saying so: give the target in `cflags`.

The standard library's `std` modules are in the repository's `lib/std/`; [docs/std/](../std/README.md) documents them, starting with `std::libc`, the C standard library, and its topic modules such as `std::libc::io`. `make PROFILE=release install` copies `cove` to `/usr/local/bin`, with the profile converter `cove-perf2cpuprofile` ([Profiling](../profiling.md)), and `lib/` to `/usr/local/lib/cove`, its default system directory; `PREFIX=DIR` installs under `DIR` instead, and `DESTDIR` is honoured for packaging. A compiler built with `make` and run from the repository finds `lib/` through the link `build/lib/cove`. `cove` reads the headers named by `import c` through libclang, with the same flags it gives the C compiler but its `-g…` ones, so a header that is missing or does not parse is reported by `cove` itself. What it read is kept for the next run (see The C header cache).

A binding module wraps a C library. With `~/covelib/zlib.cove` holding the two lines `import c "zlib.h" link "z";` and `export c "zlib.h";`, which passes the header on, and `COVE_PATH=~/covelib`, a program that does `import zlib;` links `-lz` and sees zlib's names. A library that ships a pkg-config file is named by its package instead: `import c "png.h" pkg "libpng";` (see Packages). See spec 2.6 and 2.4.

## cove.project

```toml
[project]
name = "hello"

[build]
cflags = ["-Wall"]            # compile flags for every profile
ldflags = []                  # link flags for every profile
libs = ["pthread"]            # linked as -lpthread, after the `import c … link` libraries and `pkg` packages
c_visibility = "transitive"   # what a C header makes visible (spec 2.4); default "strict"
warn_c_names = true           # warn at each use of a C name (default false)
warn_unused_imports = true    # warn about unused imports (default false)
warn_missing_docs = false     # no warnings at functions without a doc comment (default true)

[profile.release]
cflags = ["-O2"]
lto = true                    # link-time optimization, the default; false turns it off
asserts = false               # -DNDEBUG removes asserts, the default; true keeps them
debug_info = true             # debug information, the default; false leaves it out

# [pkg.libpng]                # flags of the package libpng, instead of pkg-config's
# cflags = ["-I/opt/png/include"]
# ldflags = ["-L/opt/png/lib", "-lpng16"]
```

The file is a small subset of TOML, read line by line. A line is blank, a `# comment`, a `[section]` header, or `key = value`, and a comment may follow a header or a value. A value is a `"string"`, in which `\"` and `\\` are the only escapes, a list of strings on one line, which may end with a comma, or the bare word `true` or `false`. Unknown sections and keys are errors, so that a misspelled key does not silently do nothing. A repeated key replaces the earlier value.

| Section | Key | Value | Default |
|---|---|---|---|
| `[project]` | `name` | string, required | |
| `[build]` | `cflags`, `ldflags` | list | `[]` |
| `[build]` | `libs` (linked after the libraries of `import c … link` and the link flags of its `pkg` packages) | list of library names | `[]` |
| `[build]` | `c_visibility` (applies to the modules in `source/`) | `"strict"` or `"transitive"` | `"strict"` |
| `[build]` | `warn_c_names` (applies to the modules in `source/`) | `true` or `false` | `false` |
| `[build]` | `warn_unused_imports` (applies to the modules in `source/`) | `true` or `false` | `false` |
| `[build]` | `warn_missing_docs` (`cove check` only; applies to the modules in `source/`) | `true` or `false` | `true` |
| `[profile.debug]` | `cflags`, `ldflags` | list | `["-O0"]`, `[]` |
| `[profile.release]` | `cflags`, `ldflags` | list | `["-O2"]`, `[]` |
| `[profile.debug]`, `[profile.release]` | `lto` (compile and link with `-flto=auto`) | `true` or `false` | `false`, `true` |
| `[profile.debug]`, `[profile.release]` | `asserts` (`false` compiles with `-DNDEBUG`) | `true` or `false` | `true`, `false` |
| `[profile.debug]`, `[profile.release]` | `debug_info` (compile and link with debug information) | `true` or `false` | `true`, `true` |
| `[pkg.<name>]` | `cflags`, `ldflags` | lists of flags, as pkg-config prints them | without the table, pkg-config's |

A profile key replaces that profile's default rather than adding to it.

`lto` is separate from `cflags`, so release `cflags` of your own keep link-time optimization. It lets the C compiler inline a call into another module, which compiling one C file per module otherwise prevents: about 1.85 times as fast on small cross-module functions in hot loops, with gcc 13 and clang 18. The cost is a slower link after a change to one module, about twice as long on a 40-module project, since the whole program is optimized again. `lto = false` turns it off. A flag of your own comes after it and wins, so `--cflag -fno-lto` turns it off for one build. A single file never uses it.

`asserts` is separate from `cflags` too, so release `cflags` of your own do not bring asserts back. `asserts = false` defines `NDEBUG`, for the C compiler and for reading the C headers. That removes every `assert` of C's `assert.h`: std's debug checks, such as the one for an `Rng` without a seed ([std::random](../std/random.md)), and your own. As in C, a removed assert's expression is not evaluated, so keep side effects out of it, and a variable or function that only an assert uses is then unused, which `-Wall` warns about. A failed assert in Cove code prints its place, the Cove function and the condition as written, `main.cove:9: at: assertion failed: i < self.len` for `assert(i < self.len);` in a method `at`, then aborts ([spec 7.4](../spec/7-4-lowering.md)). The index and the bounds of `s[i]`, `s[a:b]`, `at`, `slice` and `slice_from` on a slice or a `Str` are checked in every build, whatever `asserts` says. So is the index of `c[i]`, `at` and `at_mut` on a `List`, a `SmallList`, a `SegmentedList` or a `Deque`. So are the bounds of `c[a:b]` and the index of `insert`, `remove` and `swap_remove` on a `List` or a `SmallList` ([spec 7.14](../spec/7-14-arrays-as-slices.md)). So are the integers and the sizes that a [`BitSet`](../std/bitset.md) takes, the slice of [`heap::push_last` and `pop_to_last`](../std/heap.md), and the scratch of [`sort_stable_scratch`](../std/sort.md). So are the lengths that `set_len` of a [`String`](../std/string.md) and `commit` of a [`Builder`](../std/string.md#builder) take. So are the lengths of the buffers that the `format_` functions of [std::fmt](../std/fmt.md#the-buffer), `format` of an [`Address`](../std/net.md#addresses) and of a [`DateTime`](../std/time.md#rfc-3339-text), and [`utf8::encode`](../std/text.md) write into. `asserts = true` keeps them, unless other flags define `NDEBUG`. A flag of your own comes after and wins, so `--cflag -UNDEBUG` keeps the asserts for one build and `--cflag -DNDEBUG` removes them. A single file keeps them unless it is given `--cflag -DNDEBUG`.

`debug_info` includes debug information, in both profiles and for a single file, so gdb, perf and addr2line name the `.cove` file and line of an address, in a release build too. Cove adds `-g -gdwarf-4 -gno-column-info` to the compile command and `-Wl,--compress-debug-sections=zlib` to the link, as clang writes debug information when it compiles, also with `lto`. DWARF 4 is used because binutils 2.42, Ubuntu 24.04's, misreads the file table of DWARF 5, so perf and addr2line would name the wrong files; columns are left out because they would be the generated C's. The program does not load its debug information, so it costs disk space, not speed: on the 5,600 lines of C that std's tests generate, gcc 13 at `-O2` writes an executable of 168 kB without it and 418 kB with it, compressed (1,082 kB uncompressed), and compiling takes about a quarter longer at `-O2` and 5% longer at `-O0`. `debug_info = false` in a profile, or `--no-debug-info` for one build, leaves all of these flags out; the option wins over the key. A flag of your own comes after Cove's and wins, so `--cflag -gdwarf-5` gives DWARF 5. `-g0` in `cflags` turns it off too, as `cflags` come after Cove's flags. Changing `debug_info` compiles every object again but does not read the C headers again, since libclang gets no `-g…` flag.

Every build of an executable, `cove run`'s and `cove test`'s included, writes `<executable>.cove-names` beside it, with or without debug information, since debuggers and perf name functions from the symbol table, which every build has. It holds one tab-separated line for each function the program defines and each copy of one, under its own C name, with its Cove name and the line where its definition starts, and one for each instance's struct, for the debugger scripts ([What the debugger shows](../editors/debugging.md#what-the-debugger-shows)) and the profile converter ([Profiling](../profiling.md)).

`c_visibility` decides what an `import c` header in a module of `source/` makes visible: with `"strict"`, its own declarations and those of its internal sub-headers, but not what other public headers it includes declare (`stdio.h` does not bring `size_t`); with `"transitive"`, everything, as in C. Modules from `COVE_PATH` and the system directory always use `"transitive"`. With `"strict"`, a name that a module's C holds but that its headers do not make visible, as `size_t` after `import c "stdio.h";`, still works, typed, with a warning naming the module that exposes it, or the file that declares it.

`warn_c_names = true` makes cove warn at each use of a C name in a module of `source/`, so you can find where a program still uses C rather than Cove and std. A C name is one that resolves to a declaration or macro of a C header, unqualified (`printf`, `NULL`, `size_t`) or through a module (`libc::printf`). This includes the names of the module's own `import c` headers. Only names a module passes on by an export list stay quiet, such as std::io's `FILE` and `stdout` or std::types' `int32_t` and `size_t`, when any of the file's imports reaches them that way. Test files, and modules from `COVE_PATH` and the system directory, are not checked. Names Cove leaves to the C compiler without a declaration (those a header the module cannot see declares, the arguments a function-like macro does not look up, and the names the C compiler confirms, such as `__builtin_expect`, [spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor)), names on lines an `#if` skips, which Cove does not read, C struct tags and members, attributes and the names inside a macro's expansion never warn. `--warn-c-names` turns the warnings on for one command, and is the only way for a single file. `-Werror` makes them errors. The VS Code extension runs `cove check`, which reads `cove.project`, so it shows them when the project sets the key.

`warn_unused_imports = true` makes cove warn about the imports a module of `source/` does not use: an import nothing in the file uses, else each entry of its list that is never used, and its `{ * }` when no name it brings is used.

```text
source/main.cove:2:20: warning: 'two' is listed but never used (warn_unused_imports)
source/main.cove:6:1: warning: 'math' is imported but never used (warn_unused_imports)
source/main.cove:7:15: warning: no name that '*' brings from 'text' is used (warn_unused_imports)
```

An import is used by what the file's names were resolved to, never by their spelling: a module name before `::` by the import whose binding it is, and a name, or a type or trait before `::` (`T::Tr::f`), by the list entry or `*` that bound it to that declaration, so with `import a { Point }; import b;`, where b declares a `Point` too, using `Point` uses a's entry and not b. An impl's head counts by what it names as written, a typedef or a generic too. A C name or tag its module exposes uses that import, and an entry that lists it. A C name or tag, such as `struct tm`, that the file's C holds but does not make visible uses each import whose module reaches the module whose header brings it, since removing them all would drop it from the file's C; one the file's C does not declare, such as `__func__`, uses none. A macro counts where it expands, by what its expansion references, as libclang reads it: the functions, variables, constants, typedefs and tags it names, `points_count` in `#define COUNT() points_count()` or `struct vec_point` in `VEC(point)`, and the macros it reaches; a type that only an argument gives the call, or that a type argument names, is the argument's, not the expansion's. A call of an impl's function, or an operator with a struct operand, uses each import whose module holds the impl or passes it on with an export line, and so does a name bound by its C symbol (`[[export]]`, [spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor)). A C declaration of a Cove function's or variable's C name, as a prototype in the file's own header of an `[[export]]` function, uses each import that brings in, at any depth, the module defining it, since the definition links in through it. A trait impl for a built-in, pointer or C struct type outside the trait's module, which a bound finds anywhere in the program ([spec 8.7](../spec/8-generics.md#87-bounds)), uses each import reaching its module when a bound anywhere in the program found it, since removing all of them breaks that bound. The file's own `import c` headers count by what they rely on: a declaration or macro their files use that a header of an import brings, as `FILE` for a header that uses it without including `<stdio.h>`, uses each import reaching that header's module. A header the preprocessor enters once per `#include`, as clang's `stddef.h`, counts each time by what that entry uses. What a header relies on only because another header came first counts only where it needs it: a macro it tests in an `#if`, as glibc's `unistd.h` tests `stdio.h`'s `__ssize_t_defined`, and the copy it then uses, `ssize_t`, count only where the header read alone does not compile, or lacks that copy or a name the file's C gives it, a type counting as lacking where the header alone leaves it incomplete. So `import std::io;` beside your own `import c "unistd.h";` is reported when nothing else uses it. The C names in an attribute's arguments, and in the file's `#pragma` lines, whose tokens C expands, count as any C name does, and a Cove function's or variable's C name among them uses the module defining it; an `#error` or `#warning` line counts nothing by itself. The lines the build skips, which another build may compile and nothing resolves, still count by the spelling of their words. Only module imports are judged, never `import c`; an export line uses the import line it names, and a bare entry of an export list the list entry that binds it, while an `m::n` entry uses the import of `m` but no list entry, so a `*` or a list entry that only an export line covers that way is reported. Test files are included; modules from `COVE_PATH` and the system directory are not. The imports are judged only when the check found no error, since a function body that did not check gives no uses. `--warn-unused-imports` turns the warnings on for one command, and is the only way for a single file. `-Werror` makes them errors. The VS Code extension shows the same findings as faded hints whatever the key says ([editors](../editors/imports-and-completion.md#unused-imports)), and with the key also these warnings.

`cove check`, which the editor runs, warns at each function of `source/` that has no doc comment, methods, a trait's functions, `static` functions and the helpers of test files included:

```text
source/main.cove:8:12: warning: 'find' has no doc comment (warn_missing_docs)
```

Three kinds of function need none, as the [code conventions](../conventions/doc-comments.md) say: `main`, which does what the program does; a `[[test]]` or `[[bench]]` function, whose name says what it does; and a function of a trait impl, which has the trait's. A doc comment is what hover shows: a comment directly above the function, or one at the end of its signature's line. The warnings come whether or not the program has other errors, but not for a function on a line that an `#if` skips. In the editor, [Ctrl+. on the warning](../editors/refactoring.md#adding-a-doc-comment) writes the comment's layout.

No other command gives these warnings, so a build or a run prints none. `warn_missing_docs = false` turns them off for the project, and `--no-warn-missing-docs` for one check, which is the only way for a single file. `-Werror` makes them errors.

## Packages

`import c "png.h" pkg "libpng";` names a pkg-config package. A package string may also require a version, as pkg-config writes one, its name, a comparison (`>=`, `<=`, `=`, `!=`, `<` or `>`) and a version separated by single spaces: `pkg "simdutf >= 9.5"`. A program that contains the module gets the package's flags, from a `[pkg.<name>]` table in `cove.project` if there is one, else from pkg-config:

| `cove.project` | pkg-config | Flags |
|---|---|---|
| `[pkg.fake]` with `cflags = ["-Iinc"]`, `ldflags = ["-Lclib", "-la"]` | not run | `-Iinc`; `-Lclib -la` |
| `[pkg.fake]` with no keys | not run | none |
| no `[pkg.fake]` | finds `fake.pc` | what `pkg-config --cflags fake` and `--libs fake` print |
| no `[pkg.fake]` | no `fake.pc`, or not installed | error |
| no `[pkg.fake]`, `pkg "fake >= 2"` | finds `fake.pc` at version 1.0 | error |

A table replaces pkg-config for its package; a missing key is `[]`, and a table for a package that no module names is ignored. A table's `ldflags` take the package's place in the link order (after `[build] ldflags`, the profile's and the `--cflag`s, among the `link` libraries), not the place of `[build] ldflags`. A name with `.` or `+` is quoted, as TOML wants it: `[pkg."gtk+-3.0"]`. A single file has no `cove.project`, so it always asks pkg-config. A table is named by the package name, `[pkg.simdutf]`, never with a requirement, and its flags are given by hand, so no version is checked for it.

`$PKG_CONFIG` picks the tool (default `pkg-config`), and `PKG_CONFIG_PATH` is passed through as usual; a relative entry is taken from the project directory, where `cove` runs it. `cove` shows what pkg-config prints on stderr, its warnings included, also when it succeeds. Every requirement the program's imports state for a package goes to the same two runs, as written and in link order, as `pkg-config --cflags -- 'fake >= 1.0' 'fake < 2'`, and pkg-config decides whether the installed version meets them all; `cove` compares no versions. When pkg-config fails, `cove` then prints `cannot get the flags of package 'fake' from pkg-config; install its development files, or give its flags in a [pkg.fake] table in cove.project`, before any module is parsed. When a requirement states a version, the line names each such requirement: `cannot get the flags of package 'fake' from pkg-config for 'fake >= 2'; install its development files in a version that meets it, or give its flags in a [pkg.fake] table in cove.project`, or `for 'fake >= 1.0' and 'fake < 2'` and `that meets them all`; pkg-config's own line above it says whether the package is missing or which version is installed. Each run asks pkg-config twice per package that has no table, once with `--cflags` and once with `--libs`, however many imports name it, and nothing is cached, so a changed `.pc` file changes the commands and the next build compiles everything. pkg-config's output is split into flags as a shell splits words, so a flag with a space that pkg-config escapes, `-I/opt/my\ lib`, is one flag.

[`std::text::simdutf`](../std/text.md#stdtextsimdutf) names the package as `simdutf >= 9.5`, so pkg-config refuses an older one with the error above: its C API is new in 8.0, and only from 9.5 does simdutf promise the output sizes the module's functions document, for invalid input too, and do its base64 decoders stay within them on every processor. Ubuntu 24.04 packages no version with the C API. Build it with cmake and install it where pkg-config looks, here from the release the repository pins:

```sh
git clone --depth 1 --branch v9.5.1 https://github.com/simdutf/simdutf.git
cmake -S simdutf -B simdutf/build -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DSIMDUTF_TESTS=OFF -DSIMDUTF_TOOLS=OFF \
    -DSIMDUTF_BENCHMARKS=OFF -DSIMDUTF_ICONV=OFF
cmake --build simdutf/build -j"$(nproc)"
sudo cmake --install simdutf/build
```

In the repository, `make simdutf` does the same into `build/simdutf/`, from `SIMDUTF_REPO`, a local clone if you name one (`make simdutf SIMDUTF_REPO=~/src/simdutf`), else GitHub; it checks that the tag is the pinned commit. `make test` then finds it there and runs `std::text::simdutf`'s tests, and otherwise prints a `SKIP simdutf` line with `cove`'s error, and a `SKIP api-docs` line for the check of the API reference, which reads every module, and a `SKIP api/examples` line for the build of `lib/`'s examples, found the same way; elsewhere, set `PKG_CONFIG_PATH=$PWD/build/simdutf/lib/pkgconfig`. A static or a shared library both work: the module links the C++ runtime after the package, which a static `libsimdutf.a`, written in C++, needs. The container image holds simdutf 9.5.1.
