# Building Cove Programs

`cove` builds either a project or a single file. A project is a directory with a `cove.project` file and its sources in `source/`; a single file is a file named on the command line, normally a `.cove` file, together with the modules it imports.

## Creating a project

```console
$ cove init hello
created project 'hello'
$ cd hello
$ cove run
hello cove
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
    c/                   generated C, cove-generated (the files it lists), and cove-c-headers.cache (see The C
                         header cache)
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

The standard library's `std` modules are in the repository's `lib/std/`; [docs/std/](std/README.md) documents them, starting with `std::libc`, the C standard library, and its topic modules such as `std::libc::io`. `make PROFILE=release install` copies `cove` to `/usr/local/bin`, with the profile converter `cove-perf2cpuprofile` ([Profiling](profiling.md)), and `lib/` to `/usr/local/lib/cove`, its default system directory; `PREFIX=DIR` installs under `DIR` instead, and `DESTDIR` is honoured for packaging. A compiler built with `make` and run from the repository finds `lib/` through the link `build/lib/cove`. `cove` reads the headers named by `import c` through libclang, with the same flags it gives the C compiler but its `-g…` ones, so a header that is missing or does not parse is reported by `cove` itself. What it read is kept for the next run (see The C header cache).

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
| `[profile.debug]` | `cflags`, `ldflags` | list | `["-O0"]`, `[]` |
| `[profile.release]` | `cflags`, `ldflags` | list | `["-O2"]`, `[]` |
| `[profile.debug]`, `[profile.release]` | `lto` (compile and link with `-flto=auto`) | `true` or `false` | `false`, `true` |
| `[profile.debug]`, `[profile.release]` | `asserts` (`false` compiles with `-DNDEBUG`) | `true` or `false` | `true`, `false` |
| `[profile.debug]`, `[profile.release]` | `debug_info` (compile and link with debug information) | `true` or `false` | `true`, `true` |
| `[pkg.<name>]` | `cflags`, `ldflags` | lists of flags, as pkg-config prints them | without the table, pkg-config's |

A profile key replaces that profile's default rather than adding to it.

`lto` is separate from `cflags`, so release `cflags` of your own keep link-time optimization. It lets the C compiler inline a call into another module, which compiling one C file per module otherwise prevents: about 1.85 times as fast on small cross-module functions in hot loops, with gcc 13 and clang 18. The cost is a slower link after a change to one module, about twice as long on a 40-module project, since the whole program is optimized again. `lto = false` turns it off. A flag of your own comes after it and wins, so `--cflag -fno-lto` turns it off for one build. A single file never uses it.

`asserts` is separate from `cflags` too, so release `cflags` of your own do not bring asserts back. `asserts = false` defines `NDEBUG`, for the C compiler and for reading the C headers. That removes every `assert` of C's `assert.h`: std's debug checks, such as the one in `List`'s `at` ([std::list](std/list.md)), and your own. As in C, a removed assert's expression is not evaluated, so keep side effects out of it, and a variable or function that only an assert uses is then unused, which `-Wall` warns about. A failed assert in Cove code prints its place, the Cove function and the condition as written, `.../std/list.cove:103: at: assertion failed: i < self._len` for `at` past a `List`'s length, then aborts ([spec 7.4](spec/7-4-lowering.md)). A slice's `s[i]` and `at` are checked in every build, whatever `asserts` says ([spec 7.14](spec/7-14-arrays-as-slices.md)). `asserts = true` keeps them, unless other flags define `NDEBUG`. A flag of your own comes after and wins, so `--cflag -UNDEBUG` keeps the asserts for one build and `--cflag -DNDEBUG` removes them. A single file keeps them unless it is given `--cflag -DNDEBUG`.

`debug_info` includes debug information, in both profiles and for a single file, so gdb, perf and addr2line name the `.cove` file and line of an address, in a release build too. Cove adds `-g -gdwarf-4 -gno-column-info` to the compile command and `-Wl,--compress-debug-sections=zlib` to the link, as clang writes debug information when it compiles, also with `lto`. DWARF 4 is used because binutils 2.42, Ubuntu 24.04's, misreads the file table of DWARF 5, so perf and addr2line would name the wrong files; columns are left out because they would be the generated C's. The program does not load its debug information, so it costs disk space, not speed: on the 5,600 lines of C that std's tests generate, gcc 13 at `-O2` writes an executable of 168 kB without it and 418 kB with it, compressed (1,082 kB uncompressed), and compiling takes about a quarter longer at `-O2` and 5% longer at `-O0`. `debug_info = false` in a profile, or `--no-debug-info` for one build, leaves all of these flags out; the option wins over the key. A flag of your own comes after Cove's and wins, so `--cflag -gdwarf-5` gives DWARF 5. `-g0` in `cflags` turns it off too, as `cflags` come after Cove's flags. Changing `debug_info` compiles every object again but does not read the C headers again, since libclang gets no `-g…` flag.

Every build of an executable, `cove run`'s and `cove test`'s included, writes `<executable>.cove-names` beside it, with or without debug information, since debuggers and perf name functions from the symbol table, which every build has. It holds one tab-separated line for each function the program defines and each copy of one, under its own C name, with its Cove name and the line where its definition starts, and one for each instance's struct, for the debugger scripts ([What the debugger shows](editors.md#what-the-debugger-shows)) and the profile converter ([Profiling](profiling.md)).

`c_visibility` decides what an `import c` header in a module of `source/` makes visible: with `"strict"`, its own declarations and those of its internal sub-headers, but not what other public headers it includes declare (`stdio.h` does not bring `size_t`); with `"transitive"`, everything, as in C. Modules from `COVE_PATH` and the system directory always use `"transitive"`. With `"strict"`, a name that a module's C holds but that its headers do not make visible, as `size_t` after `import c "stdio.h";`, still works, typed, with a warning naming the module that exposes it, or the file that declares it.

`warn_c_names = true` makes cove warn at each use of a C name in a module of `source/`, so you can find where a program still uses C rather than Cove and std. A C name is one that resolves to a declaration or macro of a C header, unqualified (`printf`, `NULL`, `size_t`) or through a module (`libc::printf`). This includes the names of the module's own `import c` headers. Only names a module passes on by an export list stay quiet, such as std::io's `FILE` and `stdout` or std::types' `int32_t` and `size_t`, when any of the file's imports reaches them that way. Test files, and modules from `COVE_PATH` and the system directory, are not checked. Names Cove leaves to the C compiler without a declaration (those a header the module cannot see declares, the arguments a function-like macro does not look up, and the names the C compiler confirms, such as `__builtin_expect`, [spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor)), names on lines an `#if` skips, which Cove does not read, C struct tags and members, attributes and the names inside a macro's expansion never warn. `--warn-c-names` turns the warnings on for one command, and is the only way for a single file. `-Werror` makes them errors. The VS Code extension runs `cove check`, which reads `cove.project`, so it shows them when the project sets the key.

`warn_unused_imports = true` makes cove warn about the imports a module of `source/` does not use: an import nothing in the file uses, else each entry of its list that is never used, and its `{ * }` when no name it brings is used.

```text
source/main.cove:2:20: warning: 'two' is listed but never used (warn_unused_imports)
source/main.cove:6:1: warning: 'math' is imported but never used (warn_unused_imports)
source/main.cove:7:15: warning: no name that '*' brings from 'text' is used (warn_unused_imports)
```

An import is used by what the file's names were resolved to, never by their spelling: a module name before `::` by the import whose binding it is, and a name, or a type or trait before `::` (`T::Tr::f`), by the list entry or `*` that bound it to that declaration, so with `import a { Point }; import b;`, where b declares a `Point` too, using `Point` uses a's entry and not b. An impl's head counts by what it names as written, a typedef or a generic too. A C name or tag its module exposes uses that import, and an entry that lists it. A C name or tag, such as `struct tm`, that the file's C holds but does not make visible uses each import whose module reaches the module whose header brings it, since removing them all would drop it from the file's C; one the file's C does not declare, such as `__func__`, uses none. A macro counts where it expands, by what its expansion references, as libclang reads it: the functions, variables, constants, typedefs and tags it names, `points_count` in `#define COUNT() points_count()` or `struct vec_point` in `VEC(point)`, and the macros it reaches; a type that only an argument gives the call, or that a type argument names, is the argument's, not the expansion's. A call of an impl's function, or an operator on two structs, uses each import whose module holds the impl or passes it on with an export line, and so does a name bound by its C symbol (`[[export]]`, [spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor)). A C declaration of a Cove function's or variable's C name, as a prototype in the file's own header of an `[[export]]` function, uses each import that brings in, at any depth, the module defining it, since the definition links in through it. A trait impl for a built-in, pointer or C struct type outside the trait's module, which a bound finds anywhere in the program ([spec 8.7](spec/8-generics.md#87-bounds)), uses each import reaching its module when a bound anywhere in the program found it, since removing all of them breaks that bound. The file's own `import c` headers count by what they rely on: a declaration or macro their files use that a header of an import brings, as `FILE` for a header that uses it without including `<stdio.h>`, uses each import reaching that header's module. A header the preprocessor enters once per `#include`, as clang's `stddef.h`, counts each time by what that entry uses. What a header relies on only because another header came first counts only where it needs it: a macro it tests in an `#if`, as glibc's `unistd.h` tests `stdio.h`'s `__ssize_t_defined`, and the copy it then uses, `ssize_t`, count only where the header read alone does not compile, or lacks that copy or a name the file's C gives it, a type counting as lacking where the header alone leaves it incomplete. So `import std::io;` beside your own `import c "unistd.h";` is reported when nothing else uses it. The C names in an attribute's arguments, and in the file's `#pragma` lines, whose tokens C expands, count as any C name does, and a Cove function's or variable's C name among them uses the module defining it; an `#error` or `#warning` line counts nothing by itself. The lines the build skips, which another build may compile and nothing resolves, still count by the spelling of their words. Only module imports are judged, never `import c`; an export line uses the import line it names, and a bare entry of an export list the list entry that binds it, while an `m::n` entry uses the import of `m` but no list entry, so a `*` or a list entry that only an export line covers that way is reported. Test files are included; modules from `COVE_PATH` and the system directory are not. The imports are judged only when the check found no error, since a function body that did not check gives no uses. `--warn-unused-imports` turns the warnings on for one command, and is the only way for a single file. `-Werror` makes them errors. The VS Code extension shows the same findings as faded hints whatever the key says ([editors](editors.md#unused-imports)), and with the key also these warnings.

## Packages

`import c "png.h" pkg "libpng";` names a pkg-config package. A package string may also require a version, as pkg-config writes one, its name, a comparison (`>=`, `<=`, `=`, `!=`, `<` or `>`) and a version separated by single spaces: `pkg "simdutf >= 9.5"`. A program that contains the module gets the package's flags, from a `[pkg.<name>]` table in `cove.project` if there is one, else from pkg-config:

| `cove.project` | pkg-config | Flags |
|---|---|---|
| `[pkg.fake]` with `cflags = ["-Iinc"]`, `ldflags = ["-Lclib", "-la"]` | not run | `-Iinc`; `-Lclib -la` |
| `[pkg.fake]` with no keys | not run | none |
| no `[pkg.fake]` | finds `fake.pc` | what `pkg-config --cflags fake` and `--libs fake` print |
| no `[pkg.fake]` | no `fake.pc`, or not installed | error |
| no `[pkg.fake]`, `pkg "fake >= 2"` | finds `fake.pc` at version 1.0 | error |

A table replaces pkg-config for its package; a missing key is `[]`, and a table for a package that no module names is ignored. A table's `ldflags` take the package's place in the link order (after `[build] ldflags` and the profile's, among the `link` libraries), not the place of `[build] ldflags`. A name with `.` or `+` is quoted, as TOML wants it: `[pkg."gtk+-3.0"]`. A single file has no `cove.project`, so it always asks pkg-config. A table is named by the package name, `[pkg.simdutf]`, never with a requirement, and its flags are given by hand, so no version is checked for it.

`$PKG_CONFIG` picks the tool (default `pkg-config`), and `PKG_CONFIG_PATH` is passed through as usual; a relative entry is taken from the project directory, where `cove` runs it. `cove` shows what pkg-config prints on stderr, its warnings included, also when it succeeds. Every requirement the program's imports state for a package goes to the same two runs, as written and in link order, as `pkg-config --cflags -- 'fake >= 1.0' 'fake < 2'`, and pkg-config decides whether the installed version meets them all; `cove` compares no versions. When pkg-config fails, `cove` then prints `cannot get the flags of package 'fake' from pkg-config; install its development files, or give its flags in a [pkg.fake] table in cove.project`, before any module is parsed. When a requirement states a version, the line names each such requirement: `cannot get the flags of package 'fake' from pkg-config for 'fake >= 2'; install its development files in a version that meets it, or give its flags in a [pkg.fake] table in cove.project`, or `for 'fake >= 1.0' and 'fake < 2'` and `that meets them all`; pkg-config's own line above it says whether the package is missing or which version is installed. Each run asks pkg-config twice per package that has no table, once with `--cflags` and once with `--libs`, however many imports name it, and nothing is cached, so a changed `.pc` file changes the commands and the next build compiles everything. pkg-config's output is split into flags as a shell splits words, so a flag with a space that pkg-config escapes, `-I/opt/my\ lib`, is one flag.

[`std::text::simdutf`](std/text.md#stdtextsimdutf) names the package as `simdutf >= 9.5`, so pkg-config refuses an older one with the error above: its C API is new in 8.0, and only from 9.5 does simdutf promise the output sizes the module's functions document, for invalid input too, and do its base64 decoders stay within them on every processor. Ubuntu 24.04 packages no version with the C API. Build it with cmake and install it where pkg-config looks, here from the release the repository pins:

```sh
git clone --depth 1 --branch v9.5.1 https://github.com/simdutf/simdutf.git
cmake -S simdutf -B simdutf/build -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DSIMDUTF_TESTS=OFF -DSIMDUTF_TOOLS=OFF \
    -DSIMDUTF_BENCHMARKS=OFF -DSIMDUTF_ICONV=OFF
cmake --build simdutf/build -j"$(nproc)"
sudo cmake --install simdutf/build
```

In the repository, `make simdutf` does the same into `build/simdutf/`, from `SIMDUTF_REPO`, a local clone if you name one (`make simdutf SIMDUTF_REPO=~/src/simdutf`), else GitHub; it checks that the tag is the pinned commit. `make test` then finds it there and runs `std::text::simdutf`'s tests, and otherwise prints a `SKIP simdutf:` line with `cove`'s error; elsewhere, set `PKG_CONFIG_PATH=$PWD/build/simdutf/lib/pkgconfig`. A static or a shared library both work: the module links the C++ runtime after the package, which a static `libsimdutf.a`, written in C++, needs. The container image holds simdutf 9.5.1.

## Commands

| Command | In a project | With a file |
|---|---|---|
| `cove` | `cove build` | |
| `cove init [DIR]` | create a project | |
| `cove deps` | print the module graph and build order | same |
| `cove emit` | write the C to `build/<profile>/c` | write the C to `cove-out` or `-d DIR` |
| `cove check` | report what `cove emit` would, writing no C ([Checking](#checking)) | same |
| `cove build` | build `build/<profile>/<name>` | build the file's name without `.cove`, or `-o FILE` |
| `cove run [-- args]` | build, then run the program with `args` | |
| `cove run FILE [args]` | | build in the file's cache directory, compiling only what changed, then run the program with `args` in cove's place (see [Scripts](#scripts)) |
| `cove clean` | remove `build/` | |
| `cove test` | build and run the tests of `source/` | error |
| `cove test --bench` | build the tests of `source/` in release and run their benchmarks | error |
| `cove query KIND SUBJECT` | answer a question about the program's names from its index ([Queries](#queries)) | same, the file after the subject |

Without a file argument, a command works on the project found in the current directory or the nearest parent that has a `cove.project`, so it can run from any subdirectory. Naming a file always selects single-file mode, even inside a project. `cove run` runs the program in the directory `cove` was started from.

Options:

| Option | Meaning |
|---|---|
| `--release` | project only: use the release profile instead of debug |
| `--no-debug-info` | leave out debug information, whatever the profile's `debug_info` says |
| `--cflag FLAG` | an extra compile flag; repeatable; the C compiler's target with these flags picks target files (see Finding modules) |
| `--c-visibility V` | `strict` (the default) or `transitive`, overriding the project's `c_visibility`; for a single file, the only way to set it (spec 2.4) |
| `--warn-c-names` | warn at each use of a C name, as `warn_c_names = true` does; for a single file, the only way to turn the warnings on |
| `--warn-unused-imports` | warn about each unused import, list entry or `{ * }`, as `warn_unused_imports = true` does; for a single file, the only way to turn the warnings on |
| `-j N` | `build`, `run` and `test`: compile `N` C files at once (default: one per core) |
| `-Werror` | make cove's warnings errors (for the C compiler's, use `--cflag -Werror`) |
| `--filter TEXT` | `cove test` only: the tests whose `module::name` contains `TEXT`, or just the one named exactly `TEXT` |
| `--timeout N` | `cove test` only: seconds each test may run (default: 10) |
| `--bench` | `cove test` only: run the `[[bench]]` functions instead of the tests, with the release profile, one at a time, with no timeout unless `--timeout` gives one, and print what each prints |
| `--tests` | `cove check` only, in a project: check the test build instead of the program ([Checking](#checking)) |
| `--index` | `cove check` only: also print the editor index on stdout ([The editor index](#the-editor-index)) |
| `--extract K:B:E:FILE` | `cove check` only: print what extracting bytes B to E of FILE as K, `variable` or `function`, needs, instead of the index ([The extract query](#the-extract-query)) |
| `--unsaved` | `cove check` and `cove query` only: read unsaved files from stdin and check them instead of the saved ones ([Checking](#checking)) |
| `--watch` | `build`, `run`, `test` and `check` in a project: run again whenever a watched file changes, until Ctrl+C ([Watching](#watching)) |
| `--root DIR` | single file only: the source root (default: the file's directory) |
| `-d DIR` | single file only: the directory for generated C |
| `-o FILE` | single file only: the executable to write (default: the file's name without `.cove`, in the current directory; a directory of that name, or the source file itself, is an error) |

An option that does nothing for the command is an error, with exit status 2, that names the commands it belongs to, `'-o' belongs to 'cove build'`, or the mode it needs, `'--release' needs a project; a single file has no profiles`; `cove init` and `cove clean` take none. `--` belongs to `cove run` in a project.

With a file, `cove run` takes its own options before the file, and everything after the file is the program's, `--` included: `cove run --cflag -O2 tool.cove -v` gives the program `-v`.

The C compiler is the `clang` of the LLVM installation that the libclang `cove` was built with comes from, `<llvm bindir>/clang` (`/usr/lib/llvm-20/bin/clang` on Ubuntu), so libclang, which answers Cove's questions about C, and the compiler are one implementation ([rationale](rationale.md)). `$CC` is not read. A `cc` key in `cove.project` is an error, and so is `--cc`, each saying why. `$PKG_CONFIG` is split into words as a POSIX shell splits them, without expansions.

## Scripts

A file whose first line is an interpreter line runs as a script ([spec 2.1](spec/2-modules.md#21-placement-rule)):

```sh
#!/usr/bin/env -S cove run
```

`env -S` splits the rest of the line into words, so the line may add options of `cove run`, such as `#!/usr/bin/env -S cove run --cflag -O2`. With a path to `cove` itself, `#!/usr/local/bin/cove run`, Linux passes the rest of the line as one argument, so that line takes no further option. Make the file executable and run it:

```console
$ chmod +x tool
$ ./tool a -v
```

The kernel runs it as `cove run ./tool a -v`, so the program gets `./tool a -v` as its `argv`: `argv[0]` is the path as `cove` received it, the full path when the shell found the script through `PATH`. A file named without `.cove`, such as `tool`, `my-tool` or `backup.sh`, is the module `main` ([spec 2](spec/2-modules.md)), and its directory is the source root, so `import helper;` finds `helper.cove` beside the script. `cove deps tool` and `cove emit tool` work on it as on any file; `cove build tool` would write the executable over the script, so it needs `-o`.

`cove run` on a file keeps its build in a directory of its own, `$XDG_CACHE_HOME/cove/run/`, or `$HOME/.cache/cove/run/` when `XDG_CACHE_HOME` is unset or not absolute, named by a digest of the file's absolute path:

```text
~/.cache/cove/run/
  3f9c…e1.lock      the lock two runs of the same file take turns on
  3f9c…e1/
    c/              generated C, cove-generated and cove-c-headers.cache
    obj/            objects, .d and .sum files, command and objects, as in a project
    bin/tool        the executable, named like the file without .cove
```

It is built as a project is ([Incremental builds](#incremental-builds)), so a second run of an unchanged script runs the Cove frontend but no C compiler: about 20 ms instead of about 90 ms for a hello world with `std::io`. Two runs of one script wait for each other only while building, never while the programs run. Then `cove` replaces itself with the program, so its exit status, a signal that kills it, its standard input and its process ID are what the caller sees. A program that the kernel starts through an interpreter, as QEMU's user mode runs one built for another architecture, also keeps open the descriptor `cove` read it through, which the interpreter reads it from. When the program's dynamic loader or interpreter does not exist, `cove run` says so: `cannot run '<executable>': its dynamic loader or interpreter does not exist`; `cove run` in a project, `--watch` and `cove test` say so too. When neither variable is an absolute path, or the directory cannot be created, as with a `HOME` of `/dev/null`, is on a file system mounted `noexec`, or cannot be locked, on a file system without `flock`, `cove run` builds in a new temporary directory, compiles everything, and removes the directory before the program starts.

A script is compiled without optimization unless its first line adds `--cflag -O2`: a single file has no profiles. Nothing removes a script's directory; deleting `cove/run` is always safe.

Limits: running one script by two spellings of its path (`./tool`, `~/bin/tool`) shares its directory, but the `-I` flag and the `#line` paths follow the spelling, so a change of spelling compiles everything again; a script reached through a symbolic link has the link's directory as its source root.

## Watching

`--watch` keeps `cove build`, `cove run`, `cove test` or `cove check` running on a project: the command runs once, then again each time a watched file changes, until Ctrl+C.

```console
$ cove run --watch -- input.txt
```

| Command line | Each run |
|---|---|
| `cove build --watch --release` | `cove build --release` |
| `cove run --watch -- input.txt` | `cove build`, then the program with `input.txt` |
| `cove test --watch --filter list` | `cove test --filter list` |
| `cove check --watch --tests` | `cove check --tests` |

Only the `--watch` that `cove` reads as the option is left out: one that is an option's value, as in `--cflag --watch`, or a program argument after `--` reaches each run. Any other command with `--watch` is an error, and so are a single file, since `--watch` needs a project, and `--unsaved`, since each run reads the saved files.

The watched files are `cove.project`, every `.cove` and `.h` file under `source/` at any depth, a file or directory whose name starts with `.` skipped with what such a directory holds, and the files the last run read or looked for, which each run writes to `build/watch-files`: every module's file, from `source/`, a `COVE_PATH` entry or the system directory, each path where the import pre-pass looked for a module, found or not, each file a C header's parse read, and each file the C compiler included while it decided the `#if` lines, system headers among them. So `source/ffi/glue.h`, the std modules the program imports, a header found through an `-I` flag and a module created where a failed import looked for it are watched, while `source/notes.txt`, an editor's `source/main.cove~` or `source/.#main.cove`, and a module of a `COVE_PATH` entry that nothing imports are not. A run that writes no list, as one that crashes, leaves the last list in force.

A change is a change of a file's contents, a new file or a removed one: `cove` reads the watched files every 250 ms and starts a run once they differ from what the last run started with and two looks in a row agree, so a run starts 250 to 500 ms after the last save, and a save-all of several files gives one run. Touching a file without changing it starts nothing. Each run is the command alone, in a new `cove` with the same options minus `--watch`, started in the same directory, so the incremental build ([Incremental builds](#incremental-builds)) and the C header cache keep a run after one edit to the Cove frontend and one C compile. Runs never overlap: a change made during a build or a test run to a file the run before it read starts the next run once that one has ended.

`cove run --watch` builds, then runs the program in the directory `cove` was started from, with the arguments after `--`. On a change it stops the program before building again, with `SIGTERM`, then `SIGKILL` if it has not exited 1 s later, and starts the new build of it once that succeeds. The program shares the terminal with `cove`, so it reads standard input as under `cove run`.

After each run, or in `cove run --watch` after a failed build or once the program has exited, `cove` prints `waiting for changes (exit status N)` on stderr, `N` being the run's exit status or the program's (128 plus the signal number for a program a signal ended). `cove` reads the watched files before it prints that line or starts the program, so every change from then on starts a run. Before each run but the first it prints `changed: ` and the files whose change started it, sorted and separated by `, `, named as in diagnostics: relative to the project directory, or absolute outside it, as `changed: source/main.cove`. On a terminal it clears the screen before each run but the first, keeping the scrollback. Ctrl+C ends `cove`, a run in progress and the program together.

Limits: a header that no run read, outside `source/`, such as one added to an `-I` directory, is not seen until a run reads it, and a file a run read for the first time and that was edited during it, before its `waiting for changes` line, is seen only at its next change. A new file in a directory reached through a symbolic link under `source/` is not seen either, as the walk of `source/` does not follow links. A process the program starts is not stopped with it; a program that catches `SIGINT` outlives Ctrl+C; and a `SIGTERM` sent to `cove` alone, rather than to the terminal's process group, leaves the program running. Watching needs Linux, as `cove` starts each run through `/proc/self/exe`.

## Checking

`cove check` reports what `cove emit` would, without writing any C or compiling it, so an editor can run it as you type and on every save. Before anything else, libclang gives the target with the build's flags (see Finding modules). When a file's preprocessor lines hold a conditional or an `#error`, libclang decides first which lines they keep, with the build's flags after the module's headers, and the answers are kept in `cove-c-kept.cache` beside the C header cache while libclang, `cove`, the flags, those lines and every file it included are the same; flags libclang cannot parse stop the check ([spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor)). What a function-like macro's call is, and how it uses each argument, libclang answers in the module's C file, and its answers are kept in `cove-c-macros.cache` while the module's C file and every file it reads are the same. Among what it reports are a name nothing declares and a call with the wrong number of arguments ([spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor), [3.4](spec/3-impl-blocks-and-traits.md#34-calls)). A name no header that Cove reads declares is asked of libclang, after the module's C file, and so is the underlying type of a Cove enum without a fixed one, by its values, when its type is first needed (a header enum's is read with the header, [spec 7.4](spec/7-4-lowering.md)); the answers are kept in `cove-c-macros.cache` too. When libclang cannot read the module's C file, each such name gets a warning that Cove cannot tell whether it is declared, and only what depends on such an enum's type says it cannot tell. It runs the whole frontend: the import pre-pass, the C headers, both parse passes, declaration collection, name resolution, type checking and, when those find no error, the printing of the C, which finds a few errors of its own, such as two structs that contain each other by value. Its diagnostics are those of the other commands, on stderr in the same format, `path:line:col: severity: message` followed by the source line and a caret; in a project, paths are relative to the project directory. It exits with 0 when there was no error (warnings do not count, unless `-Werror` makes them errors), with 1 when there was one, and with 2 for a command line it rejects.

Where a build stops a module at its first syntax error inside a function body, `cove check` parses every function body, then resolves and type-checks the program without the bodies that failed, so a mistake in one function does not hide the errors of the others. Three syntax errors that typing a statement makes stop no function body, in a check or a build: a member name missing after `.`, `->` or `?.`, a name missing after `::`, and a `;` missing before a token on a later line, as in `total = f(x)` followed by a line `return total;`. Each is reported as an error, and parsing goes on as if the missing token were there, so the rest of the body keeps its names in the index. A missing name at the end of a line also ends its statement there, unless a bracket the statement opened is still open, so a next line starting with `(`, `*` or `++` is a statement of its own. A `;` missing between two statements on one line, as in `x = 1 y = 2;`, still stops the body. A syntax error outside a function body, such as in a declaration or a struct, a brace without its partner, or a lexical error such as a string without its closing quote, still ends the check once every module's declarations are parsed, as it ends a build. A function whose body failed counts as having none, so an `[[inline]]` call of it also reports that Cove sees no body for it.

`cove check` works on a project or on a single file, like the other commands. In a project it checks the program that `source/main.cove` starts. `cove check --tests` checks the test build instead, as `cove test` would compile it: every `*_test.cove` file and what they import, with the rules of a test build ([spec 7.8](spec/7-8-tests.md)). A test build does not read `source/main.cove`, so run both to check every file of a project.

The only files `cove check` writes are the C header cache and the caches of libclang's answers, the ones `cove run` would use: in a project the build's own, so that a check and a build each reuse what the other read, and for a single file the one in `$XDG_CACHE_HOME/cove/run/` ([The C header cache](#the-c-header-cache)). It writes no generated C, no list of generated files, no object and no lock, so it can run while `cove build` or `cove test` runs in the same project. It reads the files as saved, unless `--unsaved` gives their text.

`cove check --unsaved` reads stdin before it loads anything, for an editor that checks the text it shows. Stdin holds any number of files, each a line `<bytes> <path>` followed by exactly that many bytes of text, at most 64 MiB, with nothing between files; the byte count lets a text hold any byte without escaping, and the path, last on its line, may hold spaces. A module whose file has the same path, symbolic links resolved, is read from that text instead of the disk, and the file on disk is left as it is:

```text
28 /home/u/geo/source/extra.cove
int f() {
    return g();
}
41 /home/u/geo/source/main.cove
...
```

A path is absolute, or relative to the project directory in a project and to the current directory for a single file. A file the check does not load is ignored, and empty stdin checks the saved files. Input that does not follow the format, such as a count larger than the text that follows or than 64 MiB, is an error, and the check stops before it loads anything.

A text may be a C header's too, which libclang then reads in place of the saved header, and the C header cache is read only while each header has the text it recorded. Module search and test discovery find a file that has a text but is not on disk, so a module or test file the editor has not saved yet is checked. Cove's questions about `#if` lines, enum types and names no header declares are libclang's too, so they read the unsaved text.

## The editor index

`cove check --index` also prints an index of the checked program on stdout, for editors: one line for each name written in a Cove file of the program, with what the name is and where it is declared. Every module the check loads is in it, std's included, and `cove check --tests --index` gives the test build's. The diagnostics stay on stderr, and the exit status is the check's. The index is printed once name resolution has finished without an error, so a type error, or a syntax error inside a function body, still gives one, without what that error left unresolved. An error that stops the check earlier prints none: a syntax error outside a function body, an import that cannot be found, or an error of name resolution, such as an unknown module in `m::name`. A check that prints none then ends stderr with the error that stopped it, once a project's `cove.project` is read, which is not always its first error, since some go on past themselves, as a name containing `__` does:

```console
source/main.cove:1:5: error: identifier 'a__b' contains '__', which Cove reserves for mangled symbol names (spec 3.6)
...
source/main.cove:2:9: error: expected an expression, found ';'
...
cove: note: no index: source/main.cove:2:9: expected an expression, found ';'
```

An error without a place, such as `cannot find entry file`, follows `no index: ` alone, and where Cove cannot tell which error stopped the check, the note says so. The VS Code extension reads the index ([editors](editors.md#navigation-hover-and-colours)).

Each line of a name holds twelve fields, separated by tabs:

| Field | Meaning |
|---|---|
| role | `top`: a declaration at file scope or a function of an impl, which an outline lists; `decl`: any other declaration, of a field, a parameter, a type parameter, a local, a local enum's constant, a trait's function or a label; `use`: any other name |
| file, line, column | where the name is: the file as diagnostics name it, the line from 1 and the column in bytes from 1 |
| length | the name's length in bytes |
| kind | `namespace` (a module), `struct` (also a union), `enum`, `type` (a typedef), `typeParameter`, `interface` (a trait), `function`, `method`, `variable`, `parameter`, `property` (a field), `enumMember`, `macro` or `label` |
| target file, line, column | where the name is declared, written the same way, and a declaration's own place for a declaration; for `self`, which Cove declares ([spec 3.1](spec/3-impl-blocks-and-traits.md#31-methods-and-static-functions)), the `(` of its method's parameter list; an empty file and `0` and `0` when the place is not known |
| detail | for a `use`, the type of what it names, also a method a call calls, as cove's messages spell it, such as `struct Point` or `int (int)`, when it is known; for the name of a function-like macro at its call, the call's type; for a `decl`, the type it declares; for the `top` line of a function, its function type, spelled the same way, with a method's `self` as its first parameter; otherwise empty |
| access | for a `use` of a value (a variable, parameter, field, enumeration constant, function, method or macro), how it is used, by the first row of the table below that applies; otherwise empty |
| container | an impl's function's impl on its `top` line, such as `Point` or `Point::Area`; a field's struct or union, such as `Point`, or a trait function's trait, such as `Area`, on its `decl` line; otherwise empty |

| The name is | Access | Example |
|---|---|---|
| an argument of a function-like macro's call that C reads as a value, after parentheses, which the expansion writes, calls or takes the address of, as libclang reads the call with a stand-in for it ([spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor)) | `write`, `call` (its callee, as for a call) or `address`; one it only reads takes the rows below | `n` in `SET(n, 2)` with `#define SET(a, v) ((a) = (v))`; `f` in `CALL(f)` with `#define CALL(f) (f)(1)` |
| such an argument whose use Cove cannot tell: one written as written, a C name, or a value of a type Cove cannot tell, which have no stand-in, one the expansion leaves out, or one of a call C reports an error for | `macro`: what the expansion does with it is not known | `abs` in `CALL(abs)` |
| what a store writes, after parentheses: a name, or a member's name, or a designator | `write` | `x` in `x = 1` and `(x)++`; `n` in `p.n += 2` (and `p` is `read`); `x` in `{ .x = 2 }` |
| the callee of a call, after parentheses, each `*` and each subscript's array or pointer operand: a name's last segment, or a member's name | `call` | `twice` in `twice(3)`; `sum` in `p.sum()`; `fp` in `fp(1)` and `(*fp)(1)`; `fps` in `fps[0](1)`; `CALL` in `CALL(f)` |
| the operand of unary `&`, after parentheses | `address` | `x` in `&x`; `f` in `&f` |
| a function or method, otherwise | `address` | `f` in `int (*g)(int) = f;` |
| otherwise | `read` | `x` in `return x;` |

The `use` lines below and the `span` and `type` examples after them come from the index of one project, whose `source/calc.h` declares `int twice(int x);` on its line 1:

```cove
// source/geo.cove, lines 1 to 15
/** A point on the grid. */
struct Point {
    int x;
    int y;
}

impl Point {
    int first() const { return self.x; }

    /** The sum of the coordinates. */
    inline
    int sum() const {
        return self.x + self.y;
    }
}
```

```cove
// source/main.cove, lines 1 to 9
import c "calc.h";
import geo { Point };

int main(void) {
    Point p = {1, 2};
    int total = p.sum() + twice(p.x);

    return total;
}
```

For `p.sum() + twice(p.x)` on line 6 of `main.cove`, three of the lines are, with `|` in place of each tab:

```text
use|source/main.cove|6|17|1|variable|source/main.cove|5|11|struct Point|read|
use|source/main.cove|6|19|3|method|source/geo.cove|12|9|int (const struct Point *)|call|
use|source/main.cove|6|27|5|function|source/calc.h|1|5|int (int)|call|
```

The lines come file by file, in the order `cove deps` lists the modules, and within a file in the order of the names; a place has at most one line. A module's file is named as in diagnostics: relative to the project directory in a project, as the command line names it for a single file, and absolute for a module found in `COVE_PATH` or the system directory. A C declaration's file is named as libclang named it when it read the headers, absolute for a system header. Its place is where the header declares the name, or, for a declaration a macro writes, as glibc declares `sqrt` through `__MATHCALL`, where that macro is used. A C struct's members and a C tag have the places their header declares them at, a tag's definition when the headers define it. The header cache keeps these places. Every line starts with its kind, and each kind has the number of fields given here; a reader takes the lines of the kinds below by that first field and skips a line of another kind or another number of fields, which a later version may add.

Each file's names are followed by its `block` lines, a `partial` line for each of its function bodies with a syntax error, and its `dot` lines. After the names of every file come the `binding`, `callable`, `cdecl`, `cname`, `cprivate`, `doc`, `export`, `exported`, `exportstmt`, `hidden`, `impl`, `implements`, `import`, `importentry`, `importstmt`, `item`, `list`, `module`, `qualifier`, `span`, `static`, `tag`, `test`, `type`, `untyped` and `unused` lines below, sorted, then the `member` lines, then the `scope` lines, the `header` lines, the `skip` lines, the `importable` lines, and last the `keyword` lines. An editor reads these lines in place of the text: it parses no source for structure.

A `span` line, seven fields, gives the lines of a declaration: `span`, the place of its name, its first line, the last line of its signature and its last line. A function's first line is that of its declaration's first token, an attribute or `static` included, its signature ends at its declarator's last token, its `)` or `const`, and it ends at its `;` or its body's `}`; a variable's signature ends before its `=`; a struct, union, enum or trait ends at its `}`; a parameter starts at its type. A C declaration that a line names has one from the extent libclang gives it, its signature as long as it is. An editor shows a declaration from its first line to its signature's last, cut where its doc comment, the `doc` line's, starts on that line. For `sum`, with `inline` on the line above its name and its body's `}` two lines below it:

```text
span|source/geo.cove|12|9|11|12|14
```

A `type` line, seven fields, gives where the type a declaration is declared with is declared, through pointers, arrays and a function's result: `type`, the place of the declaration's name, then the place of the type's declaration, a struct's, union's or enum's, a typedef's or a type parameter's, the generic struct for an instance. `auto` and `typeof` take the checked type's struct, union or enum. A declaration of a built-in type, as `int (*fp)(Point)`, whose result is `int`, has none. `self`, which Cove declares, has one at its method's `(`, which its uses target. `Self`, in a type or before `::`, names what its impl's head names, a C typedef for `impl box_t` and the C tag for `impl struct box`, and so does `self`'s line; a name whose declaration has no place takes its checked type's. A macro's use, whose type no declaration gives, has its own `type` line at its place, from the type the checker gives it, a function-like macro's call's included. For `p`, declared by `Point p = {1, 2};`:

```text
type|source/main.cove|5|11|source/geo.cove|2|8
```

A `callable` line, four fields, gives each value that a use names and that can be called, other than a function or method: a variable, parameter or field whose type reaches a function through any number of arrays and pointers, as `int (*fp)(int)`, `int (*fps[2])(int)` and `int (**pp)(int)` do. It holds `callable` and the place of the value's declaration. `cove query callers` lists such a value's address taken, its value read and the macro arguments that name it, as it does a function's. For `int (*fp)(int) = twice;`:

```text
callable|source/main.cove|7|11
```

A `dot` line, five fields, gives the receiver of each `.`, `->` and `?.` whose operand's type is known, a member name not yet typed included: `dot`, the file, the line and column of the operator, and the number of the type whose members it reaches, the operand's for `.` and `?.`, what it points to for `->`. The number stands for one type, without its qualifiers, in this index only: two structs named alike in two modules get two. A `member` line, ten fields, gives a member of a numbered type, in the order completion offers them:

| Field | Meaning |
|---|---|
| `member` | the line's kind |
| type number | the number of the type, as `dot` lines give it |
| name | the member's name |
| kind | `property` (a field), `composed` (a field declared with `compose`, whose struct's members are promoted, [spec 5](spec/5-composition.md)) or `method` |
| file, line, column | where the member is declared, as for a name, in its header for a member of a C struct |
| member type | a field's type, or a method's function type with `self` as its first parameter, as cove's messages spell it |
| rank | how far the member is from the type: at each pointer level, outermost first, one for the level's own members, then one for each depth of composed members (spec 5.2), each struct once |
| scoped | `1` when the impl-scope rule ([spec 3.5](spec/3-impl-blocks-and-traits.md#35-impls-across-modules)) decides whether a file can call the method, else `0` |

A type's own members are its fields when it is a struct, union or instance, and the methods of every impl on it in any module, inherent or trait, and for an instance of a generic struct those of the generic's impls but the ones an impl on the instance hides, with the instance's types; for a type parameter, the methods its bounds declare, with the parameter for `Self`. Static functions are left out. A method's file is its impl's module. For `p.x` with `a::Point p`, `struct Point` declaring `x` and its impl `sum`:

```text
dot|source/main.cove|9|6|3
member|3|sum|method|source/a.cove|4|9|int (const struct Point *)|0|1
member|3|x|property|source/a.cove|1|20|int|0|0
```

An `implements` line, seven fields, links each function of a trait impl to the trait's declaration of it, static functions included: `implements`, the place of the impl's function (file, line and column), then the place of the trait's function. A use of a trait's method through a call points to the impl the call calls, so an editor that looks for the references of the trait's function follows these lines to its impls' functions and their uses. For `area` of `impl Area for Point`, declared by `trait Area` at line 8:

```text
implements|source/geo.cove|18|9|source/geo.cove|8|9
```

An `impl` line, ten fields, gives each impl block: `impl`, the place of its head, the place of its trait's declaration, an empty file and `0` and `0` for an inherent impl, and the place of the declaration of the struct, union or enum it is on, through pointers and typedefs, the generic struct for a generic impl or an instance's, an empty file and `0` and `0` for a built-in type. The head's place is that of its last name segment, `Pair` in `impl<T> Pair<T>` and `box` in `impl struct box`, or of the `impl` keyword for an impl on a type written as a type name, such as `impl char *`. An editor finds a trait's impls, or a type's, through these lines. For `impl Point` and `impl Area for Point` of the first example:

```text
impl|source/geo.cove|11|6||0|0|source/geo.cove|2|8
impl|source/geo.cove|17|15|source/geo.cove|7|7|source/geo.cove|2|8
```

A `static` line, nine fields, gives each static function of an impl on a type that has a declaration: `static`, the place of that declaration, as the impl line gives it, the function's name, its place and its type:

```text
static|source/geo.cove|2|8|make|source/geo.cove|14|12|struct Point (int, int)
```

A `tag` line, seven fields, gives each tag a file can name after `struct`, `union` or `enum`: `tag`, the file, the keyword, the tag's name and its declaration's place. They are its module's Cove tags, those its imports bind and the C tags its module's C file makes visible ([spec 2.2](spec/2-modules.md#22-visibility)):

```text
tag|source/main.cove|struct|tm|/usr/include/x86_64-linux-gnu/bits/types/struct_tm.h|7|8
```

An `untyped` line, five fields, gives each call of a function-like macro whose type Cove cannot tell ([spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor)): `untyped`, the place of the macro's name, and why, as the warning says it. A `hidden` line, five fields, gives each C name or tag that a module's C file declares but does not make visible, or does not declare, for which a module exposes it: `hidden`, the name's place, and that module's name, whose import the warning suggests:

```text
untyped|source/main.cove|9|5|libclang reports "use of undeclared identifier 'ab'" for this call of 'CAT' with stand-ins for its arguments
hidden|source/far.cove|5|5|low
```

A `doc` line, eight fields, gives the doc comment of a declaration: `doc`, the place of its name, then the line and column where the comment starts and the line and the column after its last byte where it ends. One rule, Cove's, finds it in both languages ([editors](editors.md#navigation-hover-and-colours)): the comment that starts and ends on the last line of the declaration's signature, with code before it and nothing after it; else the comment that ends on the line above the declaration's first line and stands alone on its lines, widened for a `//` comment through the `//` comments alone on the lines directly above it. A Cove declaration's comes from its file, and a C declaration's, member's or tag's from its header, read when the headers are read and kept in the header cache. For `int n = 1'000; // thousand` on line 3, and a `/** A point. */` above `struct Point` on line 5:

```text
doc|source/main.cove|3|5|3|16|3|27
doc|source/main.cove|5|8|4|1|4|16
```

A `cdecl` line, four fields, marks the place of a C declaration that a line targets, a header's: `cdecl` and its place. A reader tells a C declaration from a Cove one by these lines, not by its file's name. A `module` line, three fields, gives each module's name: `module`, its file and its name, as in `module|source/geo.cove|geo` and `module|/usr/local/lib/cove/std/io.cove|std::io`.

An `importstmt` line, eighteen fields, gives the places of each import statement, from which an editor removes it or its entries: `importstmt`, the file, the line and column of its `import`, of its path's start and its path's end, of the end of what stands before `{`, its alias or else its path, of its `{` and its `}`, `0` and `0` without a list, and of its `;`, then its path joined by `::` and the name it binds; an `import c` line has `0` and `0` for its path, the path's end and the end before `{`, and an empty path and name. An `importentry` line, nine fields, gives each entry of a list: `importentry`, the file, the place of its statement's first token, the entry's start and its end, its alias included, and its name as written before `as`, or `*`. Each end is the column after the last byte. A `qualifier` line, four fields, marks each name written before `::` outside an import, a module's, a type's, a trait's or `Self`: `qualifier` and its place. For `import geo { Point as P, Size };` on line 1:

```text
importentry|source/main.cove|1|1|1|14|1|24|Point
importentry|source/main.cove|1|1|1|26|1|30|Size
importstmt|source/main.cove|1|1|1|8|1|11|1|11|1|12|1|31|1|32|geo|geo
```

An `exportstmt` line, eleven fields, gives the places of each export line ([spec 2.2](spec/2-modules.md#22-visibility)): `exportstmt`, the file, the line and column of its `export`, of its `;`, of its path's start and of its path's end, `0` and `0` each without a path, and its path joined by `::`, empty without one. Its path's segments have the `use` records of an import's, and an export list's entry its `use` record to what it passes on, after a `use` record and a `qualifier` line for a module name before `::`. For `export geo;` on line 2 and `export { Point };` on line 3:

```text
exportstmt|source/main.cove|2|1|2|11|2|8|2|11|geo
exportstmt|source/main.cove|3|1|3|17|0|0|0|0|
```

An `exported` line, five fields, gives each declaration of a function or variable that has `[[export]]`: `exported`, the place of its name and its C name, as in `exported|source/geo.cove|4|35|area`.

A `list` line, ten fields, gives an argument or parameter list: one for each call whose callee, after parentheses, each `*` and each subscript's array or pointer operand, names a function or method of a module in the source root, and one for each declaration, in a module of the source root, whose own type is a function type, a function, an impl's function or a trait's: `list`, the file, the place of the callee's or the declared name, of its `(` and of its `)`, `1` when its first item is the receiver, as in `Area::area(&p)`, else `0`, and `1` when a `//` comment stands inside it, else `0`. An `item` line, twelve fields, gives each argument or written parameter, `self` left out: `item`, the file, the place of its list's name, its number from 0, its start, after the `(` or `,` before it, and its end, at the `,` or `)` after it, then, for an argument, its effect, and nothing for a parameter, then a parameter's name place, `0` and `0` for an argument and an unnamed parameter. The effect is `effect` when evaluating the argument may do more than give its value: a call, a store, `++`, `--` or a read of a `volatile` object, also in a macro's expansion as libclang reads it, where it is used for a macro its batch probe cannot read, as `#define TICK (abs(-1), 1)` and `#define BUMP (n++)` naming a local `n`; `macro` when it holds a macro whose expansion C cannot read where Cove asks, a call C reports an error for or a macro that is no expression; else `none`, as for `NULL` and a constant macro, and for what C does not evaluate, an operand of `alignof` or `sizeof`, though a `_Generic` in a macro's expansion counts all its associations. Change Signature rewrites these lists ([editors](editors.md#changing-a-signature)). For `take(next_id(), sizeof n)` on line 9, with `take` and `next_id` declared in the program:

```text
item|source/main.cove|9|5|0|9|10|9|19|effect|0|0
item|source/main.cove|9|5|1|9|20|9|29|none|0|0
list|source/main.cove|9|5|9|9|9|29|0|0
```

Then come `scope` lines, three fields each: `scope`, a module's file, and the file of a module whose impls it can call ([spec 3.5](spec/3-impl-blocks-and-traits.md#35-impls-across-modules)): itself, a module it imports, or a module one of those passes on with an export line. A module's lines come together:

```text
scope|source/main.cove|source/main.cove
scope|source/main.cove|source/geo.cove
```

An editor offers a method whose member line is scoped, or a static function, only in a file whose scope lines name its file.

After them, a `skip` line, four fields, names each run of lines an `#if` makes the build skip, which Cove does not read ([spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor)): `skip`, the file, and the run's first and last line. An editor fades them; Rename and Change Signature offer the words on those lines as edits to confirm ([editors](editors.md#renaming)):

```text
skip|source/main.cove|4|5
```

Each module also has lines for what `m::name` reaches when `m` names it ([spec 2.5](spec/2-modules.md#25-qualified-names)): its declarations, what it passes on with its export lines, and the C names and macros it passes on. An `export` line holds eight fields: `export`, the module's file, the name, its kind (or `none`), where it is declared (for a C name, in its header), and `1` for a static declaration, which only a test file reaches, else `0`. A module that passes on another whole, with no list, writes a `passes` line (`passes`, its file, the other's file) right after its names and block lines, and export lines only for the names it resolves differently, with `none` for one it does not reach; its names are its export lines, then those of each module its passes lines name, in their order, the first of a name winning, without `none` names:

```text
passes|source/lib.cove|source/whole.cove
export|source/lib.cove|kept|function|source/part.cove|1|5|0
export|source/lib.cove|whole_helper|none||0|0|0
export|source/whole.cove|whole_fn|function|source/whole.cove|3|5|0
```

Here `lib::` reaches `kept`, which `lib` lists from `part`, and `whole_fn`, from `whole`, but not `whole_helper`, which is static in `whole`. A `cname` line, seven fields, gives each C name a module exposes whose export line names a Cove declaration of the module instead, which its importers still see unqualified: `cname`, the module's file, the name, its kind and its place, as in `cname|source/lib.cove|count|function|source/lib.h|3|5`. A `cprivate` line, seven fields like a `cname` line, gives each C name of a module's own `import c` headers that the module does not pass on, which its own file sees but its importers do not ([spec 2.2](spec/2-modules.md#22-visibility)), as in `cprivate|source/lib.cove|lib_scratch|function|source/lib.h|5|5`. A `test` line (`test` and a file) names each test file of a test build.

A module that nothing imports, such as the module of `main.cove` or a test file, has export lines too: completion reads from them the names a file declares and the C names it passes on, and from its `cprivate` lines the C names of its own headers it keeps.

For completion at a name with nothing before it, three more kinds of line say what a file can name there ([editors](editors.md#completion)). A `block` line, seven fields, gives each scope: `block`, the file, the line and column of the scope's start and of its end, and its kind. A function definition's scope runs from its name to its body's `}` and holds its parameters and type parameters; its kind is `method` for a function with `self`, `impl` for another function of an impl, and `function` otherwise. A compound statement's scope runs from its `{` to its `}`, and a `for`'s from the `for` to the last token of its body; their kind is `block`. A generic struct's scope, from its name to its `}`, and a generic impl's, from `impl` to its `}`, hold their type parameters; their kind is `generic`. Each parameter list but a function definition's, from its `(` to its `)`, holds parameters of prototype scope (C23 6.2.1); its kind is `prototype`. A `decl` line belongs to the innermost scope that holds its place. For `main.cove` of the first example:

```text
block|source/main.cove|4|5|9|1|function
block|source/main.cove|4|12|9|1|block
```

A function body with a syntax error, which `cove check` goes on past, gives no block line for its function and no line for a name in it. A `partial` line, four fields, says so: `partial`, the file, and the line and column of the function's name, as in `partial|source/geo.cove|12|5`. An editor that checks as the user types can keep its earlier index while one is printed, since the function being typed has lost its records in the new one, and say which body does not parse.

A `header` line, two fields, names each file the reading of the C headers read, sorted, as libclang named it: `header` and the file, as in `header|source/calc.h`. An editor checks again each build whose index lists a header when that header's text changes.

A `binding` line, four fields, gives each module name a file binds, which it can put before `::`: `binding`, the file, the name and the module's file. An `import` line, with the fields of an export line, gives each name a file's imports bind unqualified, listed, renamed with `as` or brought by `*` ([spec 2.5](spec/2-modules.md#25-qualified-names)); a name that two `*` imports give has none, since using it is an error. So a file sees unqualified its locals, the names of its own export lines that it declares or that are C names, its own cname and cprivate lines, the names of its import lines, and the C names of the export and cname lines of each module its binding lines name ([spec 2.2](spec/2-modules.md#22-visibility)):

```text
binding|source/main.cove|geo|source/geo.cove
import|source/main.cove|Point|struct|source/geo.cove|2|8|0
```

An `unused` line, five fields, gives each unused import of a module of the source root, as `warn_unused_imports` finds them, whether or not the key is on: `unused`, the file, the line and column of the import's `import` keyword, and what is unused, empty for the whole import, `*` for its `{ * }`, else a listed name as written before `as`. For the imports of the warning example under [cove.project](#coveproject):

```text
unused|source/main.cove|2|1|two
unused|source/main.cove|6|1|
unused|source/main.cove|7|1|*
```

When the check found an error, no import is judged, and one `unused` line of two fields, `unused` and the number of errors, as in `unused|1`, comes before the `keyword` lines instead, so an editor knows that its unused imports are not known.

An `importable` line, four fields, gives each module an import could name in this build: `importable`, the module's file, its module path, and `1` for a test file of a project's source root ([spec 7.8](spec/7-8-tests.md)), which an editor offers only in a test file, else `0`, so a single file's check marks none. They are the modules the program loads, the entry and test files included, and every other module that [Finding modules](#finding-modules) finds in the source root, the `COVE_PATH` directories and the system directory, by its target file where the build's architecture has one ([spec 2.7](spec/2-modules.md#27-target-files)), unsaved files included. A module whose import cannot tell its file while the target is unknown is left out. Where a `module` line names the files the program loads, these name what an import could load. They are sorted by module path, and the check walks the search directories for them, following links as module search does, skipping directories whose names cannot be a module segment and links back to a directory they are in:

```text
importable|source/geo.cove|geo|0
importable|source/geo_test.cove|geo_test|1
importable|source/net/http.cove|net::http|0
importable|/usr/local/lib/cove/std/io.cove|std::io|0
```

Last comes a `keyword` line, two fields, for each keyword of the language, such as `keyword|return`.

Each segment of an import path is a `namespace` name, pointing to the module the path up to it names when the program loads one: `std` in `import std::string;` points nowhere, as `std` is no module. So is the module before `::` of a C name (`io` in `io::printf`, with `std::libc::io` imported as `io`), and a C name in an import's list points to its header, as `m::name` would. A label has a `decl` line and each `goto` a `use` line pointing to the label of that name in the same function.

What the index leaves out: attributes and their arguments, which name no Cove declaration, string pieces a `.cove` file defines, and compiler built-ins such as `__builtin_expect`. The type of an impl on a built-in type or a pointer to one, such as `int` in `impl int`, has a keyword, not a declaration, and so no target.

## The extract query

`cove check --extract <kind>:<begin>:<end>:<file>` answers one question for an editor's Extract variable and Extract function ([editors](editors.md#extracting-a-variable)): can bytes `<begin>` to `<end>` of `<file>` become a variable, and where does its declaration go, or become a function, and what does it need? `<kind>` is `variable` or `function`; the offsets count bytes from 0 in the text the check reads, the `--unsaved` text included; `<file>` is absolute, or relative to the project directory in a project and to the current directory for a single file, as for `--unsaved`, and comes last, so that it may hold `:`. The check runs as usual, its diagnostics on stderr and its exit status the check's, and once name resolution has finished without an error it prints the answer on stdout instead of anything else; `--extract` with `--index` is an error, and so is a request of another form.

The answer is lines of tab-separated fields: a `refuse` line alone, a `variable` line alone, or a `function` line, then a `param` line per parameter in the order of their declarations, then a `use` line per use of a `pointer` parameter, in the order of the text:

| Line | Fields |
|---|---|
| `variable` | the byte offset of the statement the declaration goes before |
| `function` | the byte offsets of the enclosing function's first token; of its `}`; of the first statement selected; of the item after the last one, or of the block's `}` |
| `param` | the name of a variable or parameter the statements name and do not declare; `value` or `pointer`; its declaration as a parameter |
| `use` | the byte offset of a name of a `pointer` parameter in the selection; the name |
| `refuse` | why the selection cannot be extracted, as a message for a person |

For a function, the statements are the items of the innermost block around the selection that start in it; the editor checks that only blanks and comments lie between the selection's start and the first, and between its end and the next item. For the loop of [editors](editors.md#extracting-a-function), with `|` for each tab and made-up offsets:

```text
function|560|1032|612|741
param|p|pointer|Point *p
param|total|pointer|int *total
use|656|total
use|665|p
use|690|total
```

The refusals are messages meant to be shown, not a list to match: [editors](editors.md#extracting-a-variable) and [Extracting a function](editors.md#extracting-a-function) say what each covers. A file the build does not load gets `refuse` with `cove does not load <file> in this build.`

## Queries

`cove query KIND SUBJECT` answers one question about a program's names in a few lines, for AI agents and other tools that would otherwise grep and read whole files: where a name is declared, what it is, who uses or calls it, what it calls and what implements it. In a project it checks the program, when `source/main.cove` exists, and the test build, when a `*_test.cove` file exists, as `cove check --index` and `cove check --tests --index` would, and answers from both indexes ([The editor index](#the-editor-index)); the two checks run side by side, each in a process of its own, so a query takes about as long as the longer one; with a file after the subject it checks that file's program. Nothing is stored: each query checks again, so an answer is never older than the files, and `--unsaved` gives the editor's text as for `cove check`. The diagnostics of each check that counted an error go to stderr before the answer, as that check prints them. After the answer comes a note for each function body with a syntax error, whose calls and uses the index leaves out, as in `note: source/geo.cove:37:5: the body of 'broken' does not parse, so its calls and uses are left out`, then a note for each check that counted an error, naming it as you would run it, with the query's options and its file quoted for the shell:

```text
note: 'cove check' found 2 errors, shown on stderr, so answers may be incomplete
note: 'cove check --tests' stopped before name resolution with 1 error, shown on stderr, so no answer comes from it
```

When no check gives an index, their diagnostics are the output, and when they reported none either, the one line `'cove check' stopped before name resolution and reported nothing, so there is nothing to query`. A test build runs also when `source/` cannot be walked for test files, and then reports why. A check whose process ends otherwise than by sending its results, killed for instance, gives no answer and the error `cove: error: 'cove check' ended with Killed before it sent its results, so there is no answer`, one for each such check, and killing the query ends its checks.

The subject is a name or a place:

| Subject | Names |
|---|---|
| `twice` | every declaration called `twice` at file scope, a function by its first declaration, every impl function, trait function and field of that name, and the C declarations and macros of that name the program uses |
| `geo::twice`, `Point::sum` | those whose scope path ends in `geo` or `Point`: the module's name, as its `module` line gives it, `geo` for `source/geo.cove` and `std::io` for std's `io`, then the container the index gives: the impl, `Point::Area` for `impl Area for Point`, the trait of a trait's function, `Area`, or the struct or union a field belongs to |
| `source/main.cove:10:27` | what the name at line 10, column 27 (in bytes) of that file is declared as |
| `source/main.cove:10` | the first declaration on line 10, else its first name |

A local is found by its place only, and so is a C declaration with a qualifier. A relative file is taken from the directory `cove` was started in. A Cove file that no index holds, as a subject's file or the file of `outline`, is an error that says why, naming the checks that ran: `cove: error: 'source/old.cove' is in no build: neither 'cove check' nor 'cove check --tests' loads it`, as no import reaches it or a target file of another architecture stands for it ([spec 2.7](spec/2-modules.md#27-target-files)); while a build's check stops before name resolution, which might have loaded it, `cove: error: no index holds 'source/old.cove': 'cove check --tests' stopped before name resolution; its errors are shown above`; and for a file that cannot be read, `cove: error: cannot read 'source/none.cove'`.

| Kind | Answer |
|---|---|
| `def` | a declaration line for each declaration the subject names: its place, its kind as the index gives it, its name after its container, and its lines from its first to its signature's last, as the index's `span` line gives them, on one line, the last cut where its doc comment, the `doc` line's, starts; other comments stay as written |
| `show` | for each, its declaration line, then its doc comment, as its `doc` line places it, and its lines, at most 50: a function's definition, also of a function declared before it, else the declaration's lines |
| `refs` | each use of it, with the function it is in: what a change of it can break |
| `callers` | each function that uses it as a function, with the lines of its calls, of its calls through a trait, of its address taken and of a macro call that names it, each a line of its own; such uses outside every function under their file |
| `callees` | for each, the functions and methods its body calls, the pointers and function-like macros it calls, with the lines of those calls, and what can be called, a function, a method or a value of a `callable` line, whose address it takes, that it passes to a macro or whose value it reads, as `callers` words them |
| `impls` | the impls of a trait or on a type, or the impl functions that define a trait's function |
| `outline` | the declarations of the file the subject names |

A file is judged by what a build read: a module's file or a header, `tool` too for a script without `.cove`, and a declaration is a C one where a `cdecl` line marks it. A trait's function stands for the functions of its impls: `refs` and `callers` of it include theirs, and `callers` of an impl's function include the calls through the trait, which may reach it. For a project whose `source/geo.cove` declares `struct Point` and `struct Square`, a trait `Area` with a function `area`, `impl Point` with a method `sum`, `impl Area for Point`, `impl Area for Square` and, at its end, `twice`, and whose `source/main.cove` imports `Point`, `Square` and `twice` from it:

```cove
// source/geo.cove, lines 32 to 35
/** Twice the area of `shape`. */
int twice<T: Area>(const T *shape) {
    return 2 * shape.area();
}
```

```cove
// source/main.cove, lines 3 to 10
int total(const Point *p) {
    return p.sum() + p.area();
}

int main() {
    Point p = { .x = 2, .y = 3 };
    Square s = { .side = 4 };
    int all = total(&p) + twice<Square>(&s);
```

```console
$ cove query def twice
source/geo.cove:33:5: function twice: int twice<T: Area>(const T *shape)
$ cove query refs twice
source/main.cove:1:29: import geo { Point, Square, twice };
source/main.cove:10:27: in main: int all = total(&p) + twice<Square>(&s);
$ cove query callers Point::Area::area
source/main.cove:3:5: function total: calls on line 4
source/geo.cove:33:5: function twice: calls through trait 'Area' on line 34, which may call another impl
$ cove query callees total
source/main.cove:3:5: function total: int total(const Point *p)
  source/geo.cove:15:9: method Point::sum: int sum() const
  source/geo.cove:21:9: method Point::Area::area: int area() const
$ cove query impls Area
source/geo.cove:20:15: impl Area for Point
source/geo.cove:26:15: impl Area for Square
$ cove query show twice
source/geo.cove:33:5: function twice: int twice<T: Area>(const T *shape)
   32 | /** Twice the area of `shape`. */
   33 | int twice<T: Area>(const T *shape) {
   34 |     return 2 * shape.area();
   35 | }
$ cove query outline source/main.cove
source/main.cove:3:5: function total: int total(const Point *p)
source/main.cove:7:5: function main: int main()
```

What an answer cannot follow, it says. For a function `twice` whose address `main` takes, and which a file-scope `int (*g)(int) = twice;` takes too, and a `main` that calls a pointer `fp` and a macro `CALL` of a header `call.h`:

```text
source/main.cove: file scope: takes its address on line 2 (calls through that pointer are not followed)
source/main.cove:4:5: function main: calls on lines 6, 9
source/main.cove:4:5: function main: takes its address on line 7 (calls through that pointer are not followed)
```

```text
source/main.cove:4:5: function main: int main(void)
  source/geo.cove:2:5: function twice: int twice(int x)
  source/geo.cove:2:5: function twice: takes its address on line 7 (calls through that pointer are not followed)
  source/main.cove:7:11: variable fp: calls through it on line 8: the functions it points to are not followed
  source/call.h:1:9: macro CALL: calls on line 9: the calls in its expansion are not followed
```

A function passed to a macro counts as its expansion uses it, as libclang reads the call ([The editor index](#the-editor-index)): `CALL(twice)` with `#define CALL(f) f(1)` calls `twice`, and where Cove cannot tell the use, as for a C name or a call C rejects, the line says `passes it to a macro on line 9 (what the expansion does with it is not followed)`. A pointer to a function can be called too, so `callers fp` lists its calls, `(*fp)(1)` among them, and the same lines as a function's, with `reads it on line 10 (calls through the value read are not followed)` where its value is read, as in `g = fp;` on that line; so can an array of such pointers, `fps[0](1)`, and a pointer to one, `(*pp)(1)`. The callers of a value that cannot be called are `(none)`.

A kind with nothing to answer prints `(none)`. The exit status is 0 for an answer, 1 for a subject that names nothing (`cove: error: no declaration named 'twise' (a local is found by its place, FILE:LINE:COL)`) or for checks that stopped before name resolution, which print no index and show the errors that stopped them as `cove check` does, a missing entry file or malformed `--unsaved` text among them, and 2 for a command line it rejects.

Limits: a qualifier matches the end of the scope path, so `Area::area` names both the trait's function and the impls' functions that define it; a function body with a syntax error, which the index leaves out, has no calls or uses, which the note after the answer says.

### For AI agents

`cove-mcp`, which `make install` installs beside `cove`, offers the seven kinds to an AI agent as tools of the Model Context Protocol (MCP): `cove_def`, `cove_show`, `cove_refs`, `cove_callers`, `cove_callees`, `cove_impls` and `cove_outline`. Each takes `subject`, as `cove query` does, and an optional `path`, the project directory or a `.cove` file, by default the directory the server runs in; a file in the subject is relative to the project directory, or to the `.cove` file's directory, as the answers spell files, or absolute. Each returns the answer's lines, or cove's error with the result marked as an error. A line that is not one JSON-RPC request object, a batch included, gets the error Invalid Request, and a call whose `params`, tool name or `arguments` are not of the shapes above, a missing `subject` included, gets Invalid params; cove runs with no standard input, so it never reads the requests. It is a Python script that needs Python 3.9 or later and only its standard library, and it runs `cove query` for each call: the cove that `COVE` names, else the `cove` beside it, else `cove` on `PATH`. A relative `COVE` with a `/`, as `build/release/cove`, names a cove in each checkout, and several, separated by `:`, name several in order of preference, as this repository's `build/release/cove:build/debug_checked/cove`; a list with an absolute or a bare entry runs its first entry for every call. A call runs one of the checkout that holds its `path`, the nearest directory at or above it with a `.git` entry, so that a git worktree's answers come from its own compiler and std. It runs the first built since the last change of a `.cpp` or `.h` file under the checkout's `src/`, so that an editor's swap file there is no change, else the most recently built, and then the answer ends with `note: /home/u/cove/build/release/cove was built before /home/u/cove/src/main.cpp changed, so the answer may not be the current compiler's; build it again`. When the checkout has none built, the same rule picks among those relative to where the server started, and the answer ends with `note: answered by /home/u/cove/build/release/cove and its std, as /home/u/cove/.worktrees/x has none built`.

A `.mcp.json` at a project's root registers it for Claude Code, which asks once before it starts a project's server:

```json
{"mcpServers": {"cove": {"command": "cove-mcp"}}}
```

Two sentences in an agent's instructions make it use the tools: "For `.cove` files use the `cove_*` tools instead of grep and reading files: `cove_def` and `cove_show` for a declaration, `cove_refs` and `cove_callers` before changing one."

## Testing

A test is a `[[test]]` function in a `*_test.cove` file under `source/`, at any depth, beside the code it tests
([spec 7.8](spec/7-8-tests.md), [std::test](std/test.md)). `cove test` builds every such file, what they import and
`std::test` into one program, `build/debug-test/<name>`, with a generated `main` that holds the table of tests, then
runs each test in a process of its own, up to `-j N` at once, and prints each as it ends. `source/main.cove` is not part
of it, so a library without one can be tested, and no other command reads a test file that `source/main.cove` does not
import.

```text
score/
  cove.project
  source/score.cove        the module under test
  source/score_test.cove   its tests, module score_test
  build/debug-test/        c/ and obj/ as for a profile, the executable score, and the lock file beside it
```

A run with `clamp` of the [std::test](std/test.md) example broken:

```console
$ cove test -j 1
FAIL score_test::clamps_high_scores (1 ms): a check failed
source/score_test.cove:6: check failed: test::equal<int>(score::clamp(250), 100);
       got: 250
  expected: 100
ok   score_test::tens_checks_its_argument (1 ms)
1 passed, 1 failed, 0 skipped
```

A passing test's output is hidden; any other's follows its line. Each test runs as
`<exe> <module::name> --results <file>`, and `std::test` appends a line to that file for each fact the runner needs: a
check failed, the test skipped, an abort is expected with a text from a point of the output on, the test's function
returned. Every process of the test writes to it, a forked child's too. The runner judges the test from that file, how
its process ended and what it printed, by the first row that applies, where `<ending>` is the signal's description as
`strsignal` gives it, such as `Segmentation fault`, or `exit status <n>`:

| What happened | Printed | Counts as |
|---|---|---|
| still running after `--timeout` seconds (default 10), or more than 1 MiB of output | killed; `FAIL …: timed out after <s> s` or `FAIL …: printed more than 1 MiB` | failed |
| `std::test` or the runner found the test written so that it cannot be judged, as an `expect_abort` text over 256 bytes or, at `expect_abort`, a descriptor 2 that is not the log | `FAIL …: <why>` | failed |
| a check failed, in any process of the test | `FAIL …: a check failed` | failed |
| `test::skip` ran, in any process of the test | `skip <name> (<ms> ms)`, then its output | skipped |
| `expect_abort(text)` ran, and the test returned and exited 0 | `FAIL …: expected an abort, but the test returned` | failed |
| `expect_abort(text)` ran, and the process ended otherwise than by `SIGABRT` | `FAIL …: expected an abort, got <ending>` | failed |
| `expect_abort(text)` ran, and the process ended by `SIGABRT` | `ok   <name> (<ms> ms)` if it printed `text` after the call, else `FAIL …: aborted, but printed no "<text>" after expect_abort` | passed or failed |
| the test returned, and the process exited 0 | `ok   <name> (<ms> ms)` | passed |
| the test returned, and the process ended otherwise, as LeakSanitizer's exit 23 or an `atexit` handler's | `FAIL …: <ending> after the test returned` | failed |
| a signal before the test returned, such as a crash or an abort it did not expect | `FAIL …: <ending>`, such as `FAIL …: Segmentation fault` | failed |
| an exit before the test returned, `exit(0)` and `_Exit(96)` included | `FAIL …: exit status <n> before the test returned` | failed |

An exit status alone passes no test, so neither `exit(0)` nor a status of its choosing can fake a pass, and no forked child
can hide a failed check. The results file is removed when the test has been judged.

The last line gives the totals, and the status is 0 only if a test ran and none failed. `--filter TEXT` runs the tests
whose `module::name` contains `TEXT`, or, when one is named exactly `TEXT`, that test alone: with `v_test::push` and
`v_test::push_many`, `--filter push` runs both and `--filter v_test::push` the first. No test files, none with a
`[[test]]`, or a filter that matches nothing is an error, status 1. A test reads end of file on its standard input.

`--release` builds `build/release-test/` with the release profile, whose `asserts` is off by default, so `NDEBUG` is
defined and a test of an `assert` skips. `--cflag -UNDEBUG` keeps them for one run, optimized, as the `asserts`
paragraph above says. `cove test` adds no flag of its own to the profile's.

The executable runs one test without the runner, for a debugger: it exits 0 for a pass, 1 for a failure, also one that
`std::test` finds it cannot judge, and 97 for a skip, and run without a name or with an unknown one, it lists the tests
and exits 2. A test that expects an abort ends by `SIGABRT` when it aborts, whatever it printed and a failed check
before included, as only the runner checks those, and fails with "expected an abort, but the test returned" when it
returns. The process may write a core file there, as the user's limit allows; a test that `cove test` runs writes none,
as it runs with a soft `RLIMIT_CORE` of 0.

```console
$ gdb --args build/debug-test/score score_test::clamps_high_scores
```

- Tests run in the project directory, at once and in no fixed order, so give the files a test writes names of its
  own, or run with `-j 1`.
- A second `cove test` in the same profile waits until the first ends, through `build/debug-test.lock` or
  `build/release-test.lock`.
- A sanitizer goes in both `cflags` and `ldflags`, such as `cflags = ["-fsanitize=undefined"]`. `cove test` runs each
  test with `UBSAN_OPTIONS` set to `halt_on_error=1`, followed by `:` and the user's own `UBSAN_OPTIONS` when set, so
  UBSan's first report ends the test with exit status 1, which fails it, and no `-fno-sanitize-recover` is needed. A
  later option wins, so the user's own `halt_on_error=0` lets the test go on. UBSan's minimal runtime
  (`-fsanitize-minimal-runtime`) reads no options and only prints.
- Under `--release` there are no mocks: a test that calls `test::mock` or `test::unmock` is reported as `skip`, and the
  rest test the code that ships ([std::test](std/test.md#mocks)).
- A file whose name, or the name of a directory it is in under `source/`, starts with `.` is not a test file, so an
  editor's lock file such as `.#score_test.cove` is left alone.
- Only a project has test files. A single file named on the command line, and every module its build loads, is no
  test file whatever its name, so `cove check x_test.cove` reports a `[[test]]` in it with `'x_test.cove' is not a
  test file, as the build is of a single file named on the command line, and only a project's build has test files`,
  also for a file under a project's `source/`, and `cove test` and `cove check --tests` take no file.
- A link under `source/` to a directory outside it is followed, so `source/ext -> ../ext` makes `ext/net_test.cove`
  the test file `ext::net_test`. A link to a directory inside `source/` is not followed, as its files are found under
  their own path, and a directory reached a second time through a link, the source root included, is an error, since its
  modules would get two names.
- `cove test` reads every other `.cove` file under `source/` too, the ones no test file imports, for a misplaced
  `[[test]]` or `[[bench]]`, which is an error; such a file that does not lex fails the run with the lexer's error. A
  file whose text holds a mark is loaded with what it imports, and the C compiler decides its `#if` lines as its own
  build would, so a mark under `#if 0` is no error; when its imports cannot be loaded, the run fails, as Cove cannot
  tell whether the mark is compiled. Every mark's error ends with the condition it fails, as
  `'source/scratch.cove' is not a test file` or `'f' is static`.
- Code that several test files share goes into a helper for tests, a `*_test.cove` file without tests, which gets
  the warning that a test file has no test only when no test file imports it.
- Limits: a process that a test starts and does not wait for keeps running after it, and what it records after the
  test's process ended does not count.

## Benchmarks

A benchmark is a `[[bench]]` function in a test file, under the rules of a test, that measures its code with
[std::bench](std/bench.md). `cove test` compiles the benchmarks but does not run them; `cove test --bench` runs the
benchmarks instead of the tests:

- It builds `build/release-test/`, the same build as `cove test --release`, so `asserts` is off by default and a
  benchmark that calls `test::mock` is skipped. `--release --bench` means the same.
- The benchmarks run one at a time, in source order, each in a process of its own. Each prints as a test does,
  `ok   <name> (<ms> ms)`, followed by the lines it printed, a passing benchmark's too.
- There is no time limit unless `--timeout N` gives one.
- `-j N` sets only how many C files compile at once.
- `--filter TEXT` selects among the benchmarks as among tests. No `[[bench]]` function at all, or a filter that
  matches none, is an error, status 1.

```console
$ cove test --bench --filter memchr
ok   find_test::find_against_memchr (634 ms)
find_byte 4 KiB               1651.95 ns/op  ±1.7%
memchr 4 KiB                    20.10 ns/op  ±4.5%  0.0122x find_byte 4 KiB
1 passed, 0 failed, 0 skipped
```

The debug or release executable runs one benchmark by name, as it runs a test: `build/release-test/find
find_test::find_against_memchr`. Run benchmarks on a quiet machine, and to compare instruction sets, set `-march` flags
in the release profile's `cflags` ([Instruction sets](#instruction-sets)).

`make bench-compare` measures std against C, C++, Rust and Zig ([How std compares](performance.md)).

## Instruction sets

The standard library uses the widest code the build's C flags enable, chosen at compile time, and on x86-64
`utf8::validate`, `utf8::count`, `Str::find`, `Str::rfind`, `Str::find_any`, `crc32::update` and `BitSet::count` ask the processor at run time for wider
code where the flags leave the choice open. Its SIMD code is in small leaf modules: each passes on a `portable` submodule and has target files for
x86-64 and AArch64 where they pay, with the same names ([spec 2.7](spec/2-modules.md#27-target-files)). In a target file, code that needs more
than the architecture's baseline is under `#ifdef` on the macro its flag defines, and calls the portable code otherwise,
except the kernels of those on x86-64, which every build compiles, each for the instructions it names, and which
run only where the processor has them.

| Target and flags | What std uses |
| --- | --- |
| x86-64, any flags | SSE2 for the groups of [std::map](std/map.md) and [std::set](std/set.md), 16 slots each |
| x86-64, any flags | SSE2 for ASCII, and Keiser–Lemire's validator 32 or 16 bytes a lookup as the processor has AVX2 or SSSE3, in [`utf8::validate`](std/text.md), chosen at run time; about 10 times as fast as the decoder on 64 KiB of Cyrillic with AVX2, 6 times with SSSE3 (2026-12-06, Ryzen 9 7900); AVX2 for [`Str::find`](std/string.md)'s pair search when the processor has it, about 1.8 times as fast as its portable vectors on "tehn" in 64 KiB of words (plan `std-text-speed`'s measurements, 2026-12-06, Ryzen 9 7900), and for `Str::rfind`'s and `Str::find_any`'s kernels, 32 to 128 bytes a step; AVX2 for [`utf8::count`](std/text.md) from 32 bytes when the processor has it, 128 bytes a step, about 1.8 times as fast as its portable vectors on 64 KiB of Cyrillic (runs of `make bench-compare` before and after plan `std-utf8-count-speed`, 2026-12-06 and 2026-12-07, Ryzen 9 7900) |
| x86-64 with flags that enable AVX2 (`-march=x86-64-v3` and later) | the AVX2 kernels of `utf8::validate`, `utf8::count`, `Str::find`, `Str::rfind` and `Str::find_any` without asking |
| x86-64, any flags | SSE4.2's `pcmpestri` for [`Str::find_any`](std/string.md) on texts below 32 bytes with sets of up to 16 bytes, when the processor has it |
| x86-64 with flags that enable SSE4.2 (`-march=x86-64-v2` and later) | `find_any`'s `pcmpestri` path without asking |
| x86-64, any flags | carry-less multiplication for [`crc32::update`](std/hash.md), 512, 256 or 128 bits wide as the processor has VPCLMULQDQ with AVX-512, VPCLMULQDQ with AVX2, or PCLMULQDQ, chosen at run time; 12 times as fast as the portable tables at 4 KiB in std's `checksums_4_kib` benchmark (2026-12-06, Ryzen 9 7900) |
| x86-64 with flags that enable VPCLMULQDQ and AVX-512 (`-march=znver4`, `-march=sapphirerapids`, `-march=x86-64-v4 -mvpclmulqdq`) | the 512-bit fold without asking |
| x86-64 without VPOPCNTDQ in the flags (the default, and the `-march=x86-64-vN` levels) | for [`BitSet::count`](std/bitset.md), AVX-512's `vpopcntq` where the processor has it, else Harley–Seal over 32-byte vectors in AVX2 where the flags or the processor allow, else in SSE2; with `COVE_STD_NO_RUNTIME_SIMD`, Harley–Seal in the flags' width |
| x86-64 with flags that enable AVX-512 VPOPCNTDQ (`-march=znver4`, `-march=icelake-server`, `-mavx512vpopcntdq`) | `vpopcntq` for `BitSet::count`, chosen by the flags |
| AArch64, any flags | Neon for the groups of std::map and std::set, 8 slots each, and for Keiser–Lemire's validator in `utf8::validate` |
| AArch64 with `-march=armv8-a+crc`, or `-march=armv8.1-a` and later | the CRC32 instructions for `crc32::update` |
| any other target | the portable code |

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
`std::hash::crc32::portable`, `std::text::utf8::scan::portable`, `std::string::search::portable` or `std::bitset::popcount::portable` itself to get the
portable code on any target, as std's tests do to compare the two. `utf8::count`, `ascii::equals_ignore_case` and
`Str::find` use portable 16-byte vectors, which compile to SSE2 and Neon with any flags; on x86-64, the AVX2 kernels of
`utf8::count` and `Str::find` take the place of their vectors when the processor has AVX2.

A build that defines `COVE_STD_NO_RUNTIME_SIMD` asks the processor nothing: `utf8::validate`, `utf8::count`, `Str::find`,
`rfind` and `find_any`, `crc32::update` and `BitSet::count` run the kernel the flags enable, with SSE2 or the portable code below it, so the program runs the same
code on every processor, and std pulls in none of the runtime library's feature detection. At the default flags,
which enable SSE2 only, that is no UTF-8 kernel, so `validate` decodes every block that is not all ASCII, about ten
times as slowly on Cyrillic text, and `utf8::count`, `Str::find`, `rfind` and `find_any` run their portable kernels. Define it with
`--cflag -DCOVE_STD_NO_RUNTIME_SIMD`, or in `cflags` under `[build]` or a profile:

```toml
[build]
cflags = ["-DCOVE_STD_NO_RUNTIME_SIMD"]
```

On AArch64 and RISC-V 64 it changes nothing, since std asks the processor nothing there.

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

The repository's `make test` runs std's tests this way, for AArch64 in debug, in release with asserts and with
`-march=armv8-a+crc`, and for RISC-V 64 in debug and in release with asserts, leaving out the host's own architecture,
which the native runs test. Where the C compiler cannot build an empty program for a target, or the machine cannot run
it, it prints `SKIP std-<triple>:` with the first line of the tool's message instead.

## The compile commands

A project compiles each generated C file into its own object, then links the objects, all from the project directory:

```text
cc -std=c2x -Wno-psabi -I build/debug/c -I source [-I <dir>…] <cflags> -c build/debug/c/net__greet.c -o build/debug/obj/net__greet.o -MD -MF build/debug/obj/net__greet.d
cc build/debug/obj/main.o build/debug/obj/net__greet.o -o build/debug/hello <ldflags> -lm
```

`-I` follows `-I <c dir>` for the source root, then each other directory that supplied a module. `<cflags>` are `-g -gdwarf-4 -gno-column-info` when debug information is on, then `-flto=auto` when the profile's `lto` is on, then `-DNDEBUG` when its `asserts` is off, then each package's compile flags, then `[build] cflags`, then the profile's `cflags`, then each `--cflag`. `<ldflags>` are `-flto=auto` when the profile's `lto` is on, then `-Wl,--compress-debug-sections=zlib` when debug information is on, then `-Wl,-z,now`, then `[build] ldflags`, then the profile's `ldflags`, then for each library of `import c … link`, `-l<name>`, and for each package of `pkg`, its link flags (importers first, each once, an import's libraries before its packages), then `-l<name>` for each of `libs`. An object is named after its C file, so module `net::greet` gives `net__greet.o`. `-Wno-psabi` silences clang's warning that a vector of 32 bytes or more passed by value without AVX changes the ABI, which matters only between objects built with different flags, which one build does not mix (spec 7.11); a `--cflag -Wpsabi` comes later and wins.

A module that has no definition, `static_assert` or preprocessor line, such as `std::libc::io`, gets its header but no C file and no object; every command that generates C removes a C file of it that an earlier run wrote.

A single file compiles and links as a project does, with the commands above: `cove build` into `obj/` beside its C, in `cove-out/` or `-d DIR`, and `cove run` in its cache directory. Its `<cflags>` are the debug flags (unless `--no-debug-info` is given), the packages' compile flags and then the `--cflag`s, and its `<ldflags>` the compression flag (unless `--no-debug-info` is given), `-Wl,-z,now`, then the `--cflag`s, so that `--cflag -L<dir>` or `--cflag -fsanitize=address` reaches the link, then `-l<name>` for each `link` library and each package's link flags, ordered as in a project, then `-lm`.

`-Wl,-z,now` makes the dynamic loader bind every function a program calls in a shared library, such as the C library's `memcpy`, when the program starts, rather than at each function's first call. The loader can then make the global offset table (GOT), the table of those functions' addresses, read-only (full RELRO), so a bug that writes over memory cannot redirect a call by overwriting an entry. Ubuntu's own programs and those rustc builds are linked the same way. Start-up was unchanged in plan `release-no-plt`'s measurements (2026-12-06, clang 20, AMD Ryzen 9 7900, WSL2): 550 µs a run with it and `-fno-plt` against 557 µs without either, for a hello world started 6,200 times each. A function the libraries present at run time lack now stops the program when it loads rather than when it is first called. `-Wl,-z,lazy` in `[build]`'s or a profile's `ldflags`, or `--cflag -Wl,-z,lazy` for a single file, comes later and restores lazy binding; clang then warns at each compile that a single file's `-Wl,-z,lazy` is unused there. A static executable (`-static`) binds nothing at run time, so the flag changes nothing in it. Cove does not add `-fno-plt`, which calls those functions through the GOT directly: in the same measurements, no benchmark of std's tests got faster with it beyond its run-to-run spread, a loop doing nothing but copy 8 bytes with `memcpy` saved about 0.2 ns a call, and for RISC-V 64 clang 20 ignores it with a warning. A project may still add it to `cflags`.

## Incremental builds

Every build, of a project or a single file, runs the whole Cove frontend, but compiles only the objects that are out of date, up to `-j N` at once. An object is compiled again when:

- it, its dependency file `obj/<module>.d`, which the C compiler writes with `-MD`, or its record `obj/<module>.sum` is missing;
- a file the dependency file lists, such as the module's C file, a generated header or a C header it includes, is missing or its content changed: the record holds a digest of the paths and contents of those files, taken when the object was compiled. Modification times are not compared, so touching a file without changing it compiles nothing, and a clock that steps back cannot hide an edit;
- the compile or link command changed, as when `lto`, `asserts`, `debug_info` or a flag changes, or the compiler did: `obj/command` holds both, with the compiler's path and a digest of the file it runs, `/usr/lib/llvm-20/bin/clang` on Ubuntu, and when they differ from the current ones every object is compiled again, so objects of two compilers are never linked together.

Until every compile of a build succeeds, `obj/command` (after a change of commands) and the records of the objects being compiled are removed, so a build that fails or is interrupted is followed by compiling those objects again.

Since only contents count, editing a function body recompiles only its module, unless the function is `inline` or an `[[inline]]` call names it, so its copy is in its module's header (spec 7.5), or it is generic, so its copies are in the C file of each module that uses it (spec 8.5): editing it recompiles every module that includes the header or holds a copy, the one whose C file changes, while changing a type, or a constant its types header defines, recompiles the modules whose C includes the types header of its import cycle: its own and those that import it, directly or not. The executable is removed and linked again when the commands changed, an object was compiled, it is missing, or the list of objects differs from `obj/objects`, the list of its last link, as when a module gains its first definition or loses its last, so a build that fails while compiling leaves no executable. The compiler output of each object is printed when its compile finishes, so the messages of parallel compiles do not interleave. After a failed compile no new compile starts and nothing is linked.

A build removes the files of modules that are gone. Each run that writes the generated C lists the files it wrote in `cove-generated` in that directory, and removes each file the previous list names and the new one does not, such as the C file and header of a deleted or renamed module, or the C file of a module that no longer has one; a file that does not start with cove's `/* Generated by cove` banner is kept. After each successful link, the objects of the previous link that this one did not use, as `obj/objects` lists them, are removed with their `.d`, `.sum` and `.log` files. Nothing else in `build/` is removed, so a file of your own there stays until `cove clean` removes `build/` as a whole. A single file's C directory, `cove-out/` or `-d DIR`, is pruned the same way, so two files that share it remove each other's C. On a case-insensitive file system, renaming a module only by case (`old` to `Old`) removes its new C file under the old name, so that one build fails and the next succeeds.

A dependency file is read as make reads it, so a path with a space, a `#` or a `$` that the compiler escaped counts as one file. When a compiled object's dependency file, or a file it lists, cannot be read, a warning names it: that object is compiled again on every build.

Limits: a C header edited while a module that includes it is compiling may be missed; files that builds before cove kept these lists left behind, and the files of an object compiled by a build that failed whose module is gone before the next successful link, stay until `cove clean`. `cove clean` forces a full build.

## The C header cache

Reading the headers named by `import c` is the slowest part of `cove` itself: libclang parses them twice for each distinct module C file, the headers of a module and of its imports, which most modules share, about 37 ms with `std::libc` and 0.4 s with `<gtk/gtk.h>`; a header whose files use a macro that another header of the C file defines, as glibc's `unistd.h` tests `stdio.h`'s, is parsed twice more, alone, once a run. `cove` keeps what it read in `cove-c-headers.cache` in the directory of the generated C (`build/<profile>/c/` in a project, `cove-out/` or `-d DIR` for a single file; see below for `cove run`), a section per distinct module C file, and the next command that generates C there reads each module's C file from its section instead of from the headers, when all of these are unchanged:

- the `cove` executable and libclang's version;
- the flags given to libclang, which are the C compiler's except any that starts with `-g`, so `debug_info` does not count: `-Wno-psabi`, every `-I` but the generated C's directory, `-flto=auto` when the profile's `lto` is on, `-DNDEBUG` when its `asserts` is off, the `cflags` of `[build]` and of the profile, each package's compile flags and each `--cflag`;
- the module's list of headers, its imports' and its own, in order, and whether it reads them with strict or transitive visibility;
- the content of every file those headers include, directly or not, as libclang read it, alone too.

A change of the first two makes `cove` read every module's C file again; a change of the others reads again only the C files it reaches, and the cache is written again whenever one was read. A module's C file holds the headers of every module it imports, so `source/main.cove`'s holds every header of the program and is read again at any edit of a header and at a new `import c`, while the C files of the modules that do not import the change, such as `std`'s, come from the cache; a run that fails while reading them leaves it as it was, and a cache file that was edited or cut short is ignored and written again. As for objects, only contents count, not modification times. `cove clean` removes the cache with the rest of `build/`; for a single file, delete it or its directory. `cove run file.cove` keeps its C, and so the cache, in the file's cache directory (see [Scripts](#scripts)). When neither `XDG_CACHE_HOME` nor `HOME` is an absolute path, or that directory cannot be created, as with a `HOME` of `/dev/null`, `cove run` builds in a temporary directory and reads the headers every time. When the directory exists but the file cannot be written, as on a full disk, `cove run` fails with `cannot write`, as a build does. Two files that share `cove-out/` replace each other's cache. `cove check` keeps the cache that `cove run` would: the build's in a project, `build/<profile>-test/c/`'s with `--tests`, and the one in `$XDG_CACHE_HOME/cove/run/` for a single file, or in `cove-out/` or `-d DIR` when neither variable is absolute. A build that reads the cache while a check rewrites it finds it cut short, and reads the headers again. The cache also keeps where each header declares each name, struct member and tag, for the editor index, and how each function-like macro uses its arguments in a call with one per parameter; libclang's answers for other calls are kept in `cove-c-macros.cache`, each under the digest of the C file it is about, so a changed C file asks only its own questions again.

Limits: a header that would now be found where none was before is not noticed, such as one added to a directory searched before the one that supplied it, or one that a `__has_include` tests; neither is a change of variables such as `CPATH` that change the include search. Delete the cache or run `cove clean` after such a change. `cove run` names its cache directory by the source file's absolute path, but the key holds the source root as the command line spells it, so running one file by two spellings, such as `cove run p/main.cove` and `cove run main.cove` inside `p/`, reads the headers again whenever the spelling changes. The cache is off where `/proc/self/exe` cannot be read (outside Linux).

## Container images

Each release publishes a container image that holds `cove` with everything it needs, so a project builds without installing Cove, on your machine or in CI:

| Image | Holds |
|---|---|
| `ghcr.io/jimka/cove:<version>`, `latest` | `cove` and the standard library, the MCP server `cove-mcp` and the profile converter `cove-perf2cpuprofile` with Python 3, clang 20 and libclang 20 with clang's sanitizer runtimes, pkg-config and git, and simdutf 9.5.1's static library for `std::text::simdutf`, on Ubuntu 24.04 |

`<version>` is the release without its `v`, such as `0.1.0`. In CI, name a version, so that a new release does not change your build; `latest` moves with each release. The image is for x86-64 only. It has no entrypoint, its working directory is `/work`, and with no command it starts `bash`. To build the project in the current directory, or to work in a shell there:

```sh
docker run --rm -u "$(id -u):$(id -g)" -v "$PWD:/work" ghcr.io/jimka/cove:0.1.0 cove build
docker run --rm -it -u "$(id -u):$(id -g)" -v "$PWD:/work" ghcr.io/jimka/cove:0.1.0
```

`-v` mounts the project at `/work`, and `-u` makes the files `cove` writes yours instead of root's. `cove run file.cove` keeps its build, header cache included, in the home directory, which does not outlast the container (with `-u`, often one it cannot write), so it compiles everything every time ([Scripts](#scripts)); a project keeps its cache in `build/`.

In CI, the jobs below run as root, and an error, or a warning under `-Werror`, fails the job; once the project has tests, add `cove test` before the build (with none it fails, see [Testing](#testing)). In GitHub Actions, a job runs its steps in the image, in `.github/workflows/build.yml`:

```yaml
on: [push, pull_request]
permissions:
  contents: read
jobs:
  build:
    runs-on: ubuntu-latest
    container: ghcr.io/jimka/cove:0.1.0
    steps:
      - uses: actions/checkout@v7
      - run: cove build --release -Werror
```

In GitLab CI, in `.gitlab-ci.yml`, here for a project named `hello`:

```yaml
build:
  image: ghcr.io/jimka/cove:0.1.0
  script: [cove build --release -Werror]
  artifacts:
    paths: [build/release/hello]
```

The image holds only the C standard library's development files and simdutf's. A project that imports another C library needs that library's: install them in the job, before the build (`apt-get update && apt-get install -y zlib1g-dev`), or derive an image of your own; without them, `cove` reports the missing header, or the package that pkg-config cannot find ([Packages](#packages)):

```dockerfile
FROM ghcr.io/jimka/cove:0.1.0
RUN apt-get update && apt-get install -y --no-install-recommends zlib1g-dev && rm -rf /var/lib/apt/lists/*
```

A program built in the image links glibc 2.39 and needs glibc 2.38 or later wherever it runs, because under C23 glibc binds `strtol`, `scanf` and similar functions to their `__isoc23_` versions, new in 2.38. On Debian 12 or Ubuntu 22.04 it fails with ``version `GLIBC_2.38' not found``. To run a release on older systems, link it statically. A static program needs each library's static archive (`libz.a` is in `zlib1g-dev`), and glibc's functions that load modules at run time, such as `getaddrinfo` and `getpwnam`, still need the shared glibc of the system it runs on; the linker warns about them.

```toml
[profile.release]
ldflags = ["-static"]
```

To build the image from a clone of the repository, the last command checking that the installed `cove-mcp` and `cove-perf2cpuprofile` start and that a program built with `-fsanitize=address,undefined` links and runs, then running the test suite against the installed `cove` as an unprivileged user, as CI does, without the website check:

```sh
docker build -t cove .              # cove with clang 20
docker build --target test .        # runs tests/run.sh against the installed cove
```

The test stage runs std's tests for the architectures other than the host's ([Instruction sets](#instruction-sets)),
AArch64 and RISC-V 64 on an x86-64 host and RISC-V 64 on an Arm one, only where the host registers QEMU with
`binfmt_misc`'s fix-binary flag, as `docker/setup-qemu-action` does in CI; elsewhere it prints a `SKIP` line for each.
