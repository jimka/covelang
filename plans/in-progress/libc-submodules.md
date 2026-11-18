---
depends-on: [c-header-cache]
---

# C Standard Library Topic Modules — Implementation Plan

## Overview

Add twelve topic modules, `std::libc::<topic>`, beside the all-in-one `std::libc` ([lib/std/libc.cove:1](lib/std/libc.cove#L1)). Each is a binding module (a `.cove` file holding only `import c` lines) in the new directory `lib/std/libc/`, and imports one or two of the headers `std::libc` imports. `std::libc` itself does not change: it still imports all fourteen headers, so `libc::printf` keeps working. A module that needs only `stdio.h` writes `import std::libc::io;` and gets `printf`, `FILE`, `size_t` and `NULL`, qualified as `io::printf` where needed.

The compiler needs no change: a module `a::b` and a module `a::b::c` already coexist, module names have their own namespace (spec 2.5), and each library module reads its headers on its own.[^checked] The change is twelve library files, three tests, `lib/std/README.md`, one sentence each in `docs/spec.md` 2.6, `docs/tour.md` and `docs/build.md`, and one decision bullet in `CLAUDE.md`. **It builds on the unmerged stack `feature/c-header-macros` → `feature/c-struct-features` → `feature/c-header-cache`**: start the branch from `feature/c-header-cache`, or from `main` once the stack is merged.

**Budget: 0 lines of `src/`.** Outside `src/`: `lib/std/libc/*.cove` 26 lines, `lib/std/README.md` about 30 lines changed, tests about 95 lines, docs and `CLAUDE.md` about 8 lines.

---

## Architecture Decisions

### Topic modules are binding modules beside `std::libc`

Each topic is a `.cove` file in `lib/std/libc/` holding a comment line and its `import c` lines, the shape of `std::libc` itself ([lib/std/libc.cove:1](lib/std/libc.cove#L1)) and of the binding module in spec 2.4 ([docs/spec.md:60](docs/spec.md#L60)). The topic names and header groups are the user's:

| Module | File | Headers |
|---|---|---|
| `std::libc::assert` | `lib/std/libc/assert.cove` | `assert.h` |
| `std::libc::ctype` | `lib/std/libc/ctype.cove` | `ctype.h` |
| `std::libc::errno` | `lib/std/libc/errno.cove` | `errno.h` |
| `std::libc::io` | `lib/std/libc/io.cove` | `stdio.h` |
| `std::libc::limits` | `lib/std/libc/limits.cove` | `limits.h`, `float.h` |
| `std::libc::math` | `lib/std/libc/math.cove` | `math.h` with `link "m"` |
| `std::libc::stddef` | `lib/std/libc/stddef.cove` | `stddef.h` |
| `std::libc::stdint` | `lib/std/libc/stdint.cove` | `stdint.h`, `inttypes.h` |
| `std::libc::stdlib` | `lib/std/libc/stdlib.cove` | `stdlib.h` |
| `std::libc::string` | `lib/std/libc/string.cove` | `string.h` |
| `std::libc::time` | `lib/std/libc/time.cove` | `time.h` |
| `std::libc::varargs` | `lib/std/libc/varargs.cove` | `stdarg.h` |

`math.cove` says `link "m"` as `std::libc` does; the driver's own `-lm` ([src/main.cpp:271](src/main.cpp#L271)) stays, so the link line may hold `-lm` twice, which the linker accepts. In the two-header topics, the header the other includes comes first (`stdint.h` before `inttypes.h`); both lines are the module's own, so the order changes nothing a user sees.

### A topic module imports no other module

Each topic file holds `import c` lines only, never `import std::…`. A topic that imported another would lose to it every name both reach through a shared sub-header: with `std::libc::io` importing `std::libc::stddef`, `io::size_t` and `io::NULL` stop resolving.[^no-nesting] This is the transitive-visibility gap that `CLAUDE.md`'s known gaps describe. `lib/std/README.md` states the rule for whoever adds a topic later.

### `std::libc` stays as it is

`lib/std/libc.cove` keeps its fourteen `import c` lines and does not import the topics (user decision). A program may import `std::libc` and any topics together; the same C name is then reached bare, as `libc::name`, and as `<topic>::name`.[^mixed]

### No spec change beyond one clarifying sentence

The library's contents are documented in `lib/std/README.md`, not the spec, as for `std::libc`. Spec 2.6 gains one sentence saying that a module and a directory may share a name, because `std::libc` beside `std::libc::io` is the first place the repository relies on it and the spec does not say so.

### `std::libc::io` is the base for the planned `std::io`

The later std-io plan re-exports `std::libc::io` from `std::io` and adds `impl FILE` methods there. That already works over this module: a `std/io.cove` holding `import std::libc::io;` and `impl FILE { int puts(const char *s) { return fputs(s, self); } }` lets a program call `stdout.puts("…")`.[^std-io] `std::io` must not add an `import c "stdio.h";` line of its own, for the reason in "A topic module imports no other module" above.

---

## Internal Structure

Each topic file is one comment line naming its headers, then its `import c` lines. `lib/std/libc/io.cove`, in full:

```
// stdio.h, one topic of std::libc; see ../README.md.
import c "stdio.h";
```

The two-header topics and `math`:

```
// limits.h and float.h, one topic of std::libc; see ../README.md.
import c "limits.h";
import c "float.h";
```

```
// stdint.h and inttypes.h, one topic of std::libc; see ../README.md.
import c "stdint.h";
import c "inttypes.h";
```

```
// math.h, linking libm, one topic of std::libc; see ../README.md.
import c "math.h" link "m";
```

The other eight follow `io.cove` with their header from the table above: `// assert.h, one topic of std::libc; see ../README.md.` then `import c "assert.h";`, and so on (`varargs.cove` names `stdarg.h`).

---

## Ordered Implementation Steps

1. **Check the base.** `feature/c-header-cache` must be an ancestor of `HEAD`: `git merge-base --is-ancestor feature/c-header-cache HEAD && echo ok` prints `ok`. Run `make`; `readlink build/lib/cove` prints `../../lib`.

2. **Create the twelve files in `lib/std/libc/`** with the contents in `## Internal Structure` and the table in the first decision. Check: `ls lib/std/libc | wc -l` prints `12`; `grep -h '^import' lib/std/libc/*.cove | wc -l` prints `14`; `grep -l 'import std' lib/std/libc/*.cove` prints nothing; `diff <(grep -h '^import c' lib/std/libc/*.cove | sort) <(grep '^import c' lib/std/libc.cove | sort)` prints nothing.

3. **Create `tests/run/std_libc_topics/`** with `main.cove` and `expected.txt` exactly as in `## Expected Behaviour`. Check: `build/debug_checked/cove run tests/run/std_libc_topics/main.cove --cflag -pedantic-errors --cflag -Werror` prints the expected text (prefix `env -u COVE_HOME -u COVE_PATH` if either is set in your shell). Run it again with `--cc clang` and `--cc gcc`.

4. **Create `tests/run/std_libc_mixed/`** with `main.cove` and `expected.txt` exactly as in `## Expected Behaviour`. Same check as step 3.

5. **Create `tests/errors/std_libc_topic_name/`** with `main.cove` and `expect` exactly as in `## Expected Behaviour`. Check: `build/debug_checked/cove emit tests/errors/std_libc_topic_name/main.cove -d /tmp/x` fails with the `expect` text.

6. **Update `lib/std/README.md`.**
   - First paragraph ([lib/std/README.md:3](lib/std/README.md#L3)): after "`lib/std/io.cove` is `std::io`", add ", and `lib/std/libc/io.cove` is `std::libc::io`, a module of its own beside `std::libc`".
   - Under `## Modules`, after the `std::libc` entry and its sub-bullets ([lib/std/README.md:10-17](lib/std/README.md#L10)), add this entry:

     ```
     - **`std::libc::<topic>`**, the same headers by topic, for a module that needs only a few of them:

       | Module | Headers |
       | --- | --- |
       | `std::libc::assert` | `assert.h` |
       | `std::libc::ctype` | `ctype.h` |
       | `std::libc::errno` | `errno.h` |
       | `std::libc::io` | `stdio.h` |
       | `std::libc::limits` | `limits.h`, `float.h` |
       | `std::libc::math` | `math.h`, and links `libm` |
       | `std::libc::stddef` | `stddef.h` |
       | `std::libc::stdint` | `stdint.h`, `inttypes.h` |
       | `std::libc::stdlib` | `stdlib.h` |
       | `std::libc::string` | `string.h` |
       | `std::libc::time` | `time.h` |
       | `std::libc::varargs` | `stdarg.h` |

       A topic gives every name its headers bring, also those they take from other headers: `std::libc::io` gives
       `size_t` and `NULL` as well as `printf`. Its last segment qualifies them: `io::printf`, `string::strlen`,
       `errno::ENOENT`. Module names live apart from C's names (spec 2.5), so `errno = 0;`, `assert(x)`,
       `time(NULL)` and a local named `string` work as before; a `time::name` inside the scope of a local named
       `time` prints as `name` and reaches the local (a known gap). Topics and `std::libc` may be imported
       together. When the importing file already binds a module of the topic's name, import the topic under
       another: `import std::libc::io as cio;`.
       - Cost: each topic is one more module. When the header cache misses, libclang reads each topic's headers
         on its own (about 14 ms for `std::libc::io`, 87 ms for all twelve, against 35 ms for `std::libc`), and a
         single-file build compiles one more, empty, C file per topic (all twelve: 0.31 s against 0.09 s). A few
         topics are lighter than `std::libc`; for most of libc, import `std::libc`.
       - A topic imports no other module. A header that a module below already included gives its names to that
         module, so a topic importing another would stop exporting them (`std::libc::io` importing
         `std::libc::stddef` would lose `size_t` and `NULL`).
     ```

   Check: `grep -c 'std::libc::' lib/std/README.md` prints at least `13`.

7. **Update `docs/spec.md` 2.6** ([docs/spec.md:104](docs/spec.md#L104)). After "…so it is mangled as if it were in the source root.", add: "A module and a directory may share a name: `net.cove` and `net/http.cove` are the modules `net` and `net::http`, and importing one does not import the other." Check: `grep -n 'may share a name' docs/spec.md` shows one line.

8. **Update `docs/tour.md`.**
   - The bullet "**The C standard library:**" ([docs/tour.md:332](docs/tour.md#L332)): append " For fewer names, import a topic instead, such as `import std::libc::io;` for `stdio.h` or `import std::libc::string;` for `string.h`; its names are then also reachable as `io::printf`."
   - Cheat sheet ([docs/tour.md:395](docs/tour.md#L395)): after the `import std::libc;` row add `` | `#include <string.h>` alone | `import std::libc::string;` | ``.
   - Check: `grep -c 'std::libc::' docs/tour.md` prints `2`.

9. **Update `docs/build.md`** ([docs/build.md:39](docs/build.md#L39)). Change "starting with `std::libc`, the C standard library." to "starting with `std::libc`, the C standard library, and its topic modules such as `std::libc::io`." Check: `grep -n 'std::libc::io' docs/build.md` shows one line.

10. **Add a decision to `CLAUDE.md`**, a bullet after the "C header visibility" bullet ([CLAUDE.md:42](CLAUDE.md#L42)): "- The C standard library: `std::libc` imports the fourteen common headers; `std::libc::<topic>` modules in `lib/std/libc/` import them by topic (`io` = `stdio.h`, `string`, `stdlib`, `math` with `libm`, `time`, `ctype`, `errno`, `assert`, `varargs` = `stdarg.h`, `stddef`, `stdint` = `stdint.h` + `inttypes.h`, `limits` = `limits.h` + `float.h`) and import no other module, and `std::libc` does not import them (user decision, 2026-11-18)."

11. **Run `make test`.** All tests pass, including `run/std_libc_topics`, `run/std_libc_mixed` and `errors/std_libc_topic_name`. `git diff --stat feature/c-header-cache -- src` prints nothing.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `lib/std/libc/assert.cove` |
| Create | `lib/std/libc/ctype.cove` |
| Create | `lib/std/libc/errno.cove` |
| Create | `lib/std/libc/io.cove` |
| Create | `lib/std/libc/limits.cove` |
| Create | `lib/std/libc/math.cove` |
| Create | `lib/std/libc/stddef.cove` |
| Create | `lib/std/libc/stdint.cove` |
| Create | `lib/std/libc/stdlib.cove` |
| Create | `lib/std/libc/string.cove` |
| Create | `lib/std/libc/time.cove` |
| Create | `lib/std/libc/varargs.cove` |
| Create | `tests/run/std_libc_topics/main.cove` |
| Create | `tests/run/std_libc_topics/expected.txt` |
| Create | `tests/run/std_libc_mixed/main.cove` |
| Create | `tests/run/std_libc_mixed/expected.txt` |
| Create | `tests/errors/std_libc_topic_name/main.cove` |
| Create | `tests/errors/std_libc_topic_name/expect` |
| Modify | `lib/std/README.md` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/build.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

All three tests were run with a scratch system directory holding exactly the files of `## Internal Structure`, with gcc 13 and clang 18 under `-pedantic-errors -Werror`, and with the ASan build.

### Every topic, without `std::libc`

`tests/run/std_libc_topics/main.cove`:

```
// The topic modules std::libc::<topic>, without std::libc: each brings its own headers, and C names stay unqualified.
import std::libc::assert;
import std::libc::ctype;
import std::libc::errno;
import std::libc::io;
import std::libc::limits;
import std::libc::math;
import std::libc::stddef;
import std::libc::stdint;
import std::libc::stdlib;
import std::libc::string;
import std::libc::time;
import std::libc::varargs;

void say(const char *format, ...) {
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
}

int main() {
    // Each topic is enough on its own for its names, also those its header takes from another (size_t, NULL).
    size_t length = strlen("cove");
    char *copy = malloc(length + 1);
    printf("%zu %d\n", length, copy != NULL);
    free(copy);

    printf("%c %.1f\n", toupper('q'), sqrt(16.0));
    int64_t big = INT64_C(1) << 40;
    printf("%" PRId64 " %d %d\n", big, INT_MAX > 0, DBL_MAX > 1.0);
    printf("%d %d\n", offsetof(struct tm, tm_year) > 0, sizeof(ptrdiff_t) > 0);
    say("%s\n", "say");

    // A module name lives apart from C's names (spec 2.5): errno, assert, time and string still work bare.
    errno = 0;
    long parsed = strtol("42", NULL, 10);
    printf("%ld %d %d\n", parsed, errno, errno::ENOENT > 0);
    time_t now = time(NULL);
    assert(now > 0);

    // Locals may share a module's name; inside their scope, time::time would print as time and call the local.
    {
        const char *string = "local";
        int time = 5;
        printf("%s %d\n", string, time);
    }

    // Each topic qualifies the names of its own headers (spec 2.5).
    io::size_t size = string::strlen("ab");
    io::printf("%zu %d %d\n", size, io::EOF < 0, ctype::isdigit('7') != 0);
    assert::assert(time::time(NULL) > 0);

    return stdlib::EXIT_SUCCESS;
}
```

`tests/run/std_libc_topics/expected.txt`:

```
4 1
Q 4.0
1099511627776 1 1
1 1
say
42 0 1
local 5
2 1 1
```

### `std::libc` beside topics

`tests/run/std_libc_mixed/main.cove`:

```
// std::libc beside its topic modules: the same C names are reached bare and through either module.
import std::libc;
import std::libc::io;
import std::libc::string;

int main() {
    // size_t comes through stdio.h, string.h and std::libc's headers alike, and is one type.
    libc::size_t a = strlen("cove");
    io::size_t b = string::strlen("ab");
    string::size_t c = a + b;
    printf("%zu\n", c);

    libc::printf("%d\n", libc::EOF == io::EOF);
    io::fputs("io\n", io::stdout);

    return EXIT_SUCCESS;
}
```

`tests/run/std_libc_mixed/expected.txt`:

```
6
1
io
```

### A topic qualifies only its own headers' names

`tests/errors/std_libc_topic_name/main.cove`:

```
// A topic module qualifies only the names of its own headers: strlen is string.h's, not stdio.h's (spec 2.5).
import std::libc::io;
import std::libc::string;

int main() { return (int)io::strlen("ab"); }
```

`tests/errors/std_libc_topic_name/expect`:

```
module 'std::libc::io' has no declaration named 'strlen'
```

### Further cases, checked by hand (not added as tests)

| Program | Result |
|---|---|
| `import std::libc;` then `import std::libc::io as libc;` | error: `'libc' is already bound by another import in this file` (existing rule) |
| `import std::libc::io;` only, then `strlen("ab")` | `cove` passes `strlen` to C unresolved; the C compiler reports the implicit declaration (an error under `-pedantic-errors`) |
| `import std::libc::time;`, a local `int time = 5;`, then `time::time(NULL)` in its scope | the C compiler reports "called object 'time' is not a function" (known gap: `m::name` prints as `name`) |
| `cove deps` on `std_libc_mixed` | lists `std::libc`, `std::libc::io` and `std::libc::string` as three modules, each with its own `import c` lines |

---

## Verification

- `make test` passes, with the three new cases among the passed tests.
- `make PROFILE=release test` passes.
- `git diff --stat feature/c-header-cache -- src` prints nothing (or `main`, once the stack is merged).
- `make PROFILE=release install PREFIX=<scratch dir>`, then `<scratch dir>/bin/cove run tests/run/std_libc_topics/main.cove` prints the expected text (manual; checks that `cp -R` in the `install` rule copies `lib/std/libc/`).

---

## Documentation Impact

- `lib/std/README.md` lists the topics, how they qualify names, their cost and the no-import rule (step 6).
- `docs/spec.md` 2.6: one sentence on a module beside a directory of the same name (step 7).
- `docs/tour.md` section 7 and the cheat sheet (step 8), `docs/build.md` "Finding modules" (step 9).
- `CLAUDE.md` decisions (step 10).

---

## Potential Challenges

- **Running `tests/run.sh` with a compiler that has no `../lib/cove` beside it** fails the two run tests with "cannot find module". Run the suite through `make test`, which creates the link.
- **A local named like a topic hides the topic's qualified C names in the generated C**: `time::time(NULL)` inside the scope of `int time` prints as `time(NULL)`. The test keeps such locals in their own block; the README names the gap.
- **The later `std::io` and `std::libc::io` both bind `io`**, so a file importing both must rename one (`as cio`). `std::io` re-exports `std::libc::io`, so a user rarely needs both.
- **The header cache grows with each topic** (all twelve: 150 KB against 100 KB for `std::libc`), since each topic is its own header context. Nothing to do; the README gives the time cost.

---

## Critical Files

- [lib/std/libc.cove](lib/std/libc.cove) — the precedent binding module; the topics repeat its lines.
- [lib/std/README.md](lib/std/README.md) — where the library is documented.
- [docs/spec.md:56](docs/spec.md#L56) (2.4), [:69](docs/spec.md#L69) (2.5), [:96](docs/spec.md#L96) (2.6) — header visibility in library modules, module names apart from C names, module lookup.
- [src/sema/c_headers.cpp:607](src/sema/c_headers.cpp#L607) (`HeaderReader::read_exports`) — why a topic must not import another.
- [tests/run/std_libc/main.cove](tests/run/std_libc/main.cove) — the existing `std::libc` test the new ones follow.
- [tests/run.sh](tests/run.sh) — how run and error tests are executed.

---

## Non-Goals

- **Rewriting `std::libc` to import the topics**: the user chose to keep it importing every header itself.
- **More topics** (`signal.h`, `locale.h`, `wchar.h` …): the user's list is the twelve above; other headers keep working through `import c "h";`.
- **Skipping the empty C file of a binding module**: a compiler change that would cut the build cost of many topics; the user deferred it to a plan of its own.
- **A `tests/project/` case**: project mode compiles each module the same way as `cove run`, and the fixture's system directory is not the repository's `lib/`, so a project test would cover nothing the run tests do not.[^no-project-test]
- **A `tests/deps/` case**: `cove deps` prints the system directory's absolute path, which differs per checkout.
- **`std::io`, `export import` and `impl FILE` methods**: the later std-io plan.

---

## Decisions Made by the User

- **Should a module with no declarations stop producing a C file?** Later, in a plan of its own (user decision, 2026-11-18); this plan documents the cost. Today each topic adds an empty translation unit that includes every header of the program, so a single-file build that imports all twelve topics takes 0.31 s against 0.09 s for `std::libc` (gcc 13).[^cost] A compiler change could skip compiling, and maybe emitting, the `.c` of such a module. This plan leaves it out and documents the cost.

---

## Addendum: Measured Cost

Release build of `cove` from `feature/c-header-cache`, best of five, a program with an empty `main` and only the imports shown; a program with no imports takes 12 ms. "Cold" deletes `cove-c-headers.cache` before each run of `cove emit`; "warm" keeps it. "Build" is `cove build` of a single file with gcc 13.

| Imports | Cold `emit` | Warm `emit` | Cache file | Build |
|---|---|---|---|---|
| `std::libc` | 47 ms | 15 ms | 100 KB | 0.09 s |
| `std::libc::io` | 26 ms | 14 ms | 27 KB | 0.06 s |
| `io`, `string`, `stdlib` | 36 ms | 14 ms | 43 KB | 0.09 s |
| all twelve topics | 99 ms | 18 ms | 151 KB | 0.31 s |
| `std::libc` and all twelve | 128 ms | 18 ms | 222 KB | — |

The README's figures subtract the 12 ms baseline: about 35 ms for `std::libc`, 14 ms for `io`, 87 ms for all twelve. The build column grows faster than the header reading because a single-file build passes every module's `.c` to one compiler call, and each of those files includes `cove_types.h`, which holds every header of the program. In a project the objects compile in parallel and only when out of date.

---

## Notes

[^checked]: Checked with the compiler built from `feature/c-header-cache` (commit 567cf73) and a scratch `COVE_HOME` holding `std/libc.cove` and the twelve topic files. Every topic works alone and together, unqualified and qualified, with gcc 13 and clang 18 under `-pedantic-errors -Werror`. Module names that are also C names (`errno`, `assert`, `time`, `string`) no longer clash with them: the `std-c-bindings` plan rejected per-header modules because `import std::c::time;` blocked `time(NULL)`, but the module-namespace change since then looks module names up only before `::` (spec 2.5), so `time(NULL)`, `errno = 0;`, `assert(x)` and `const char *string` all work, and so do `errno::ENOENT` and `assert::assert(x)`. Topic segments are all valid module segments (`is_valid_module_segment`, [src/modules/module_graph.cpp:29](src/modules/module_graph.cpp#L29)).

[^no-nesting]: A module's own headers are read after the headers of every module it imports, and with transitive visibility (every library module) each declaration belongs to the `#include` line that first brought its file (`HeaderReader::read_exports`, [src/sema/c_headers.cpp:607](src/sema/c_headers.cpp#L607)). With `io.cove` holding `import std::libc::stddef; import c "stdio.h";`, `stddef.h`'s files are already included when `stdio.h` asks for `size_t`, so they belong to `std::libc::stddef`, and a program with only `import std::libc::io;` gets "module 'std::libc::io' has no declaration named 'size_t'" (and likewise for `NULL`). With no imports, every topic reads its headers in a C file of its own, so two topics that share a sub-header (`stdio.h` and `string.h` both bring `size_t`) each export it.

[^mixed]: Checked: with `import std::libc; import std::libc::io; import std::libc::string;`, `libc::size_t`, `io::size_t` and `string::size_t` are one type, `libc::EOF == io::EOF`, and unqualified names resolve once. Each library module computes its exports in its own header context, and the importing file sees the union of its direct imports' exports, which name the same C declarations.

[^std-io]: Checked with a scratch `std/io.cove` holding `import std::libc::io;` and `impl FILE { int puts(const char *s) { return fputs(s, self); } }`: a program importing `std::io` and `std::libc::io as cio` runs `stdout.puts(…)` and `cio::stdout.puts(…)`. If `std::io` also wrote `import c "stdio.h";`, the `stdio.h` names would belong to `std::libc::io`, the module below, as in [^no-nesting]; with no header of its own, `std::io` reads nothing.

[^cost]: Measured with a release build; the full table is in `## Addendum: Measured Cost`.

[^no-project-test]: The project tests run in a copy of `tests/project/fixture/` with `COVE_HOME=home`, the fixture's own system directory, so a topic test there would need copies of the library files. Module search for `std` is already covered by `tests/project/test_module_search_path.sh`, and the run tests reach the repository's `lib/` through `build/lib/cove`.

---

## Implementation Notes

- `tests/run/std_libc_topics/main.cove` has one statement more than `## Expected Behaviour` gives, at the audit's request: `stdint::int64_t`, `stddef::ptrdiff_t`, `math::sqrt`, `limits::DBL_MAX` and `varargs::va_list` qualified, so the test pins which topic holds which header for the five topics the plan's text used only unqualified; `expected.txt` gains the line `3 2 3.0 1 1`.
