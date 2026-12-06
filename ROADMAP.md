# Standard library roadmap

This is a rough plan for Cove's standard library: what it should contain, which parts we write ourselves and which parts wrap existing C libraries, and the order to build them in. It is not a specification. Each module gets its own plan in `plans/` before it is implemented, and its page in `docs/std/` when it lands.

Today std holds `std::libc` (the C standard library headers, whole or by topic), `std::posix` (POSIX headers by name, and `std::posix::io`'s additions to `stdio.h`), `std::types` (the type names, their limits and names for vector types), `std::io` (a readable API over `stdio.h`), `std::ops` (the operator traits), `std::string` (byte strings), `std::text` (UTF-8 and ASCII over them, and `std::text::simdutf`, the simdutf binding), `std::error` (the `Error` type and the error convention), `std::mem` (the allocator interface and an arena), `std::list` (containers), `std::pool` (handles and slot pools), `std::hash` (the `Hash` trait, rapidhash, SipHash-1-3, and CRC-32 in `std::hash::crc32`), `std::sort` (an unstable sort and a binary search), `std::map` (hash maps), `std::set` (hash sets), `std::fmt` (formatting and parsing numbers), `std::bench` (measuring for benchmarks) and `std::test` (what unit tests call).

## Principles

1. **Performance first.** A caller pays only for what they use or opt into. A module adds no allocation, locking or checking that the caller did not ask for. Every plan states the cost of each function. A new module starts from the fastest strategy known, not only the textbook one, and aims for parity or better with the common C, C++ and Rust implementations, measured against them as the SIMD pass was (`make bench-compare`, `docs/performance.md`); it has a portable implementation and, where measurements say it pays, faster versions such as SIMD in target files behind the same API (decided 2026-12-06).
2. **Build or bind.** We write a module in Cove when we can match the best C implementation at a reasonable size, or when it is small and central to everything else (strings, containers). We bind a C library when it is faster than anything we would reasonably write (simdutf), when its specification is huge (YAML), or when a mistake would be dangerous (TLS, cryptography).
3. **Every binding gets a facade.** A binding presents readable names, enums for flag arguments, methods, and multiple return values for a result and its error, the way `std::io` presents `io::open_file` instead of `fopen`. The raw C names stay reachable through a module that only imports the header, as `std::libc::io` does for `stdio.h`.
4. **C libraries only.** Cove imports C headers, so a C++ library is a candidate only through a C API.
5. **Explicit allocation.** A module that allocates takes an allocator from the caller. `std::mem` holds the allocator interface; `String` takes a `const Allocator *` of it, null meaning the heap (decided 2026-11-22).
6. **One error convention.** Every std module reports errors in the same way, settled before the modules multiply.

## Before the library: generics

The containers in tier 1, and everything built on them, need generics. Four plans implemented them, in this order:

1. `plans/implemented/generics.md`: generic functions and structs, monomorphized.
2. `plans/implemented/generic-impls.md`: impls on generic structs.
3. `plans/implemented/generic-bounds.md`: trait bounds and `std::ops` (operator traits).
4. `plans/implemented/builtin-impls.md`: impls on built-in and pointer types.

## Tier 1: foundations

Every later module depends on these.

| Module | Contents | Build or bind |
|---|---|---|
| `std::error` | The `Error` type and the convention for returning it, `T value, Error e = f();`. In place (`plans/implemented/std-error.md`): `Error`, a code and a domain, tested by `failed()`, with `from_errno()` and `message()`. | Build |
| `std::mem` | The `Allocator` interface (a context and a table of functions), a heap allocator over `malloc`, an arena allocator with a vector builder. In place (`plans/implemented/std-mem.md`, each block's alignment and size from `plans/implemented/allocator-alignment.md`): `Allocator`, `mem::heap`, and `std::mem::arena`'s `Arena`, one `mmap` reservation with a guard page, and `Builder<T>`. | Build |
| `std::string` | `Str`, a byte view (pointer and length); `String`, an owning byte string with the small-string optimization; comparison, search, `cut`. In place (`plans/implemented/std-strings.md`, `plans/implemented/string-update.md`, `plans/implemented/string-append.md`), with string literals as `Str` (`plans/implemented/str-literals.md`). `String` takes an allocator and returns an `Error` on growth. Number parsing that returns a value and an error is in `std::fmt` | Build, using `memchr` and `memcmp` from libc |
| `std::text::utf8`, `std::text::ascii` | The checked `Utf8` type and `validate`, code-point decoding, encoding and counting; locale-free ASCII classes and case. In place (`plans/implemented/std-strings.md`). | Build |
| simdutf accelerator | Faster validation, UTF-16/32 transcoding, base64 in bulk, with the same function names and signatures as `std::text::utf8` where they overlap. In place as `std::text::simdutf` (`plans/implemented/std-simdutf.md`), which passes on utf8's other names, so one import switches a program; its base64 names (`Base64`, `to_base64`, `from_base64`, `INVALID_BASE64`) are the ones `std::encoding`'s portable base64 keeps. | Bind simdutf (see Strings) |
| `std::fmt` | Formatting integers and floats into a buffer: floats as the shortest string that reads back exactly, from a Schubfach or Dragonbox core (which have correctness proofs and overtook Ryu) with the speed-ups of Żmij and yyjson, checked exhaustively on floats; integers two digits per step, as {fmt} and jeaiii's itoa do. Number parsing that returns a value and an error, after fast_float (Eisel–Lemire). Formatting is in place (`plans/implemented/std-fmt.md`): a port of Żmij, every float checked opt-in, and integers as {fmt} writes them; so is parsing (`plans/implemented/std-number-parsing.md`): a port of fast_float with an exact big-integer path, faster than `strtod` on long texts (`plans/implemented/std-parsing-follow-ups.md`), integers in a base. | Build |
| `std::list`, `std::map`, `std::set` | A growable array, an open-addressing hash map (Swiss-table style, Abseil's control bytes), a set on top of the map; slices are part of completing tier 1 (below). `std::list` has `List<T>` and `SmallList<T, C>` (`plans/implemented/std-vec.md`, renamed from `std::vec` by `plans/implemented/std-list-rename.md`). `std::pool` has `Handle<T>` and `Pool<T>` (`plans/implemented/std-pool.md`). `std::map` and `std::set` are in place (`plans/implemented/std-map.md`): Abseil's control bytes with an 8-wide SWAR group, measured fastest of the three at 10,000 keys and faster than Boost's from 1,000, and since the SIMD pass a 16-wide SSE2 group on x86-64 and an 8-wide Neon group on AArch64 (`plans/implemented/std-simd-pass-leaves.md`); since 2026-12-05 rapidhash's path up to 16 bytes and the probe are inlined into every lookup (`plans/implemented/std-map-speed.md`): at 10,000 keys, in both flag sets of `docs/performance.md`, level with Rust's `HashMap` with foldhash on hits, Rust's taking 6 to 9% less time on misses, and 1.9 to 2.3 times as fast as Abseil's `flat_hash_map` on lookups; no slice type yet: `std::sort` takes a pointer and a length, and the map takes and hands out one key or entry at a time. | Build |
| `std::sort` | An unstable sort after ipnsort (pdqsort's successor in Rust's standard library), a stable one after driftsort if wanted (it needs a buffer, so an allocator and an `Error`), and a branchless binary search, monomorphized so the comparison inlines, which `qsort` cannot do. `sort` and `search` are in `std::sort` (`plans/implemented/std-sort.md`), with ipnsort's sorting networks for short ranges since 2026-12-05 (`plans/implemented/std-sort-speed.md`): on 100,000 `int`s, in both flag sets of `docs/performance.md`, Rust's `sort_unstable` takes 2.4 to 3.4% less time and `qsort` 7.6 times as long. A stable sort and `sort_with`, a sort ordered by a function-pointer comparator, are part of completing tier 1 (below). | Build |
| `std::hash` | rapidhash for byte strings, one folded multiply for integer and pointer keys (as foldhash does), SipHash-1-3 for keys from untrusted input, CRC-32. In place (`plans/implemented/std-hash.md`): the `Hash` trait with a seed, rapidhash V3, the folded multiply, SipHash-1-3, and CRC-32 in the leaf `std::hash::crc32`, run by the CRC32 instructions on AArch64 built with `+crc` (`plans/implemented/std-simd-pass-leaves.md`); since 2026-12-05 by braided tables over three lanes in place of slice-by-8, and on x86-64 by a carry-less-multiply fold 512, 256 or 128 bits wide that `update` chooses at run time, a constant when the flags enable VPCLMULQDQ and AVX-512 (decided 2026-12-05, `plans/implemented/std-crc32-speed.md`). | Build |

`research/tier1-performance.md` surveys the projects and techniques behind these rows. Its first finding: rapidhash, foldhash, Dragonbox, Schubfach and fast_float all need a 64×64→128-bit multiply, which Cove writes with the built-in `uint128_t` (decided 2026-11-26, spec 7.10, `plans/implemented/int128-types.md`); the frontend also accepts C's `__int128`.

## Completing tier 1

Decided on 2026-12-06, after a review of tier 1 against the compiler port's needs: tier 1's design holds (one `Error`, `Allocator` with null meaning the heap, `Str` and `String`, private fields, values then an `Error`), and its gaps are in breadth. Each item below gets a plan, and each new module follows principle 1's standard: the fastest strategy known, measured against common implementations, portable code plus target files where SIMD pays.

Before the port, since changing them afterwards would break the port's code:

- **`std::io` takes `Str`** for its text writes, in place of `const char *`, so a `Str` or `String` is written without `write_bytes(s.data, s.len)` and literals keep working.
- **A string builder with a sticky error**: appends after the first `OUT_OF_MEMORY` do nothing and the builder is checked once at the end, with a formatted append (`...args`). It and `std::io` share one writer interface written by hand as `Allocator` is, a context and a table of functions, so a `File`, a builder, a fixed buffer and a test recorder are interchangeable.
- **`List` and `SmallList` operations**: `insert`, `remove`, `swap_remove`, `truncate` and `resize`, `extend` and `last`.
- **Slices**: `Slice<T>`, a pointer and a length, with `as_slice()` on the containers, before the port settles on pointer and count pairs.
- **std's internal names out of the public namespaces**: `map::Table` and its constants, `sort`'s steps, `list::grow`, `String::append_growing`.
- **Tier 2's conventions settled first**: how a path is passed, since a `Str` is not null-terminated; what a `File` is beside a descriptor-based type; whether `io::remove` and `io::rename` move to `std::fs`.

In tier 1 as well:

- **Strings**: `ops::Ord` for `String`, so `sort<String>` works; `rfind` and finding any of a set of bytes; a `String` copied from a `Str`; `to_str()` for C strings (decided 2026-11-29, not yet written).
- **The arena**: `make_n<T>(n)`, copying a `Str` into it, and a check in release builds that an allocation cannot pass the guard page.
- **Storage with stable addresses**: a segmented list, as Zig's `SegmentedList`, whose elements never move, for objects other structures point to and for containers in an arena; `List` stays the default.
- **Const methods**: `List::at`, `List::data` and `Pool::at` are const but return `T *`; settled before callers depend on it.
- **One iteration convention** across `List`, `Map`, `Set` and `Pool`, and `std::text` brought under the rule that a module passes on the types its API returns.
- **Speed without a plan yet**: ASCII UTF-8 validation at default flags (an SSE2 path in the x86-64 target file) and `Str::find` against `memchr::memmem`.

New modules: slices and the string builder (above), the segmented list (above), a binary heap or priority queue, a ring buffer, a bit set, a stable sort after driftsort, an ordered map with an ordered set beside it, and `sort_with` (custom comparators, reopened on 2026-12-06 from the 2026-12-04 decision that they wait for traits with type parameters).

Recorded, not planned:

- **Intrusive lists** wait for non-copyable types (NOTES.md, item 7): copying a linked element corrupts its list. Elements in a `Pool` linked by `Handle` give the same O(1) removal and no allocation per link today, safely.
- **Trait objects (`dyn Trait`)** wait for evidence from the interfaces written by hand, `Allocator` and the writer: if they keep repeating the same struct, `dyn Trait` would lower to it, a data pointer and a `static const` table of functions per type, and only calls through it would be indirect.

## Strings

Decided on 2026-11-21; `plans/implemented/std-strings.md` has the details.

- **Our own implementation.** rapidstring is unmaintained and its "fastest" claim rests on its author's 2018 micro-benchmarks against `std::string`. Its speed comes from techniques anyone can use: inline storage for short strings, a stored length, geometric growth, `static inline` functions. We write strings in Cove using those techniques, and vendor nothing.
- **Bytes, conventionally UTF-8**, as in Go. There is no string trait over encodings and no string type per encoding: ASCII is a subset of UTF-8, and UTF-16/32 matter only at interop boundaries, where conversion functions into `uint16_t`/`uint32_t` buffers serve (from the simdutf binding). Text-aware operations are functions over `Str` in `std::text::utf8` and `std::text::ascii`.
- **A checked `Utf8` type**, `struct Utf8 { compose Str bytes; }`, made only by functions that check their input or produce valid UTF-8 (`utf8::validate`, simdutf's conversions to UTF-8), so text validated once is not validated again. It has the same layout as `Str` and gets its methods by member promotion.
- **`String` is always null-terminated**, so passing it to C costs nothing. A `Str` is never assumed terminated.
- **Allocators and errors** (decided 2026-11-22). `String` stays 32 bytes on 64-bit targets and keeps a `const Allocator *`, null meaning `mem::heap`, so a zero-initialized `String` still works; its inline capacity is 22 bytes. Growing methods return `std::error`'s `Error`, `OUT_OF_MEMORY` on failure, which the caller must use.
- **The heap default stays** (decided 2026-11-23). Against an arena in whole jobs (`research/string-performance.md`, section 8), the default costs nothing while strings fit inline and for keys allocated once, and 1.2 to 2.1 times where fresh strings past 22 bytes are made per item; `docs/std/string.md` names the fixes, and an arena stays a choice per string, through `String::make`.
- **A failed allocation returns an error the caller must check**: no abort, no hidden policy.
- **`AsStr` and `ToStr` wait for a generic that needs them** (decided 2026-11-29). Std names a conversion by its cost: `as_` reads what the value already holds, in O(1), and `to_` does work that grows with the input. `Str`, `String` and `Utf8` have `as_str()`. A C string has no stored length, so a view of one needs `strlen`: `char *` and `const char *` get `to_str()`, never `as_str()` (not written yet; `string::view(p)` stays for now). The traits follow the methods, and two are needed because the bound tells the generic's reader what the conversion costs:
    - `AsStr` (`as_str()`) is for the string types only, so a generic bounded by it is guaranteed a cheap view;
    - `ToStr` (`to_str()`) is for the string types and C strings, so a bound that accepts a `char *` says that the conversion may scan.

    Either lets a generic function accept any string-like value and work on the view, so each copy is a thin conversion and the code does not multiply. Neither pays off while type arguments are explicit: `greet<const char *>(argv[1])` is longer than `greet(argv[1].to_str())`, so a plain `Str` parameter wins at every call. With type inference (deferred, spec 8), `greet(argv[1])` would work for a `ToStr` generic and keep failing, by design, for an `AsStr` one. Cove has no blanket impl turning every `AsStr` type into a `ToStr` one (spec 8.7 has `impl<T: B> Tr for S<T>` only over a generic struct's instances), so each string type carries both impls by hand. A literal is a `char[N]` array, which is never a type argument, so a function called with literals keeps a `Str` parameter. Add each trait with the first generic function that needs it, not ahead of one, and revisit both when type inference lands (NOTES.md, What is left). Rejected: converting any `char *` to `Str` implicitly (a hidden `strlen` at each call, quadratic in a loop, a crash on a null pointer and a scan past an unterminated buffer; [docs/rationale.md](docs/rationale.md#string-literals-as-str), Not chosen), and `impl AsStr for const char *` (it would hide that scan in every generic bounded by `AsStr`).
- **Accelerators keep the API.** Cove has no conditional imports, so a faster implementation is a separate module with the same function names and signatures as the portable one, and a program picks it by changing one import. A missing accelerator library then breaks only the programs that import it.
- **String literals convert to `Str` where a `Str` is expected** (implemented, spec 7.7). A plain `"…"` stays C's `char` array, so C calls are unchanged, but where the checker sees that a `Str` is the target (an initializer, an argument, a return, an assignment), the literal lowers to `(Str){ "…", n }`, or `{ "…", n }` in a static initializer, with the length counted by the compiler. `line.cut("=")` replaces `line.cut(view("="))`, `static const Str keywords[] = { "if", "else" };` becomes possible, no `strlen` runs even at `-O0`, and embedded `\0` bytes keep their length. The rule applies only to literals, never to `char *` values, and only to std's `Str`, which the checker recognizes as a language item, as Rust's compiler knows `str`. Rejected: a prefix such as `s"…"` (noisier at every use), and exported macros (they would cross the module system). `string::view` stays for C strings. A literal does not convert to `Utf8`, which would skip validation; converting after a compile-time check of its bytes is a future item (NOTES.md, What is left).
- **simdutf** is C++, but has had a C API, `simdutf_c.h`, since version 8.0. A Cove module imports it with `import c "simdutf_c.h" pkg "simdutf";`. Its single-source release cannot be used, since Cove compiles only C, and static linking also needs `-lstdc++`, which `std::text::simdutf::raw` links after the package, on a second `import c` line naming the same header.

## After tier 1: a compiler written in Cove

A goal, decided on 2026-11-25: port the compiler from C++ to Cove once tier 1 is complete, with the parts of tier 2 it uses written alongside the port.

- **What it waits for.** The compiler, about 40,000 lines of C++, rests on containers and strings throughout. The tier 1 modules it uses are in place: `std::map` and `std::set` (symbol, header and module tables), `std::hash` (those maps, and the content digests of incremental builds and the header cache), `std::fmt` (numbers in diagnostics and in the emitted C) and `std::sort`. It waits for the items marked before the port in Completing tier 1. Its ordered maps and sets exist mostly to make output stable, which a port can get by sorting keys where it writes them or from the planned ordered map. simdutf is not needed.
- **Tier 2 alongside.** Cove calls POSIX directly, so the port does not strictly need tier 2, but the compiler walks directories, starts the C compiler, compiles in parallel for `-j` and parses a command line. `std::fs` and `std::path`, `std::os`, `std::thread` and `std::cli` are written as the port reaches them, designed against a real program. Tiers 3 to 5 are not needed: `cove.project` has its own line reader, and libclang, the one C dependency, has a C API (`clang-c/Index.h`).
- **Open: bootstrapping.** Each release would be built by the previous one, the published image (`ghcr.io/jimka/cove`) serving as that compiler in CI, so the compiler's source can use a language feature only once a release has shipped it. Proposals, not decided: check a fixed point (the compiler built by itself emits the same C as the compiler built by that build), and ship the compiler's generated C with each release so Cove builds from source with only a C compiler and libclang, as Nim does. Still to probe: that `clang-c/Index.h` imports cleanly.

## Tier 2: the operating system

These are thin wrappers over libc and POSIX in the style of `std::io`. POSIX comes first, and Linux-only facilities such as `epoll` come later.

| Module | Contents | Build or bind |
|---|---|---|
| `std::fs`, `std::path` | Directories, file metadata, path joining and splitting | Build |
| `std::os` | Environment variables, process exit, spawning a process (`posix_spawn`) | Build |
| `std::time` | A monotonic clock, durations, calendar time, ISO 8601 formatting and parsing | Build |
| `std::random` | A seedable generator (PCG or xoshiro), operating system entropy (`getrandom`) | Build |
| `std::thread` | Threads, mutexes, condition variables, atomics over `threads.h` and `stdatomic.h` | Build |
| `std::cli` | Command-line argument parsing | Build |
| `std::net` | TCP and UDP sockets, address resolution, then readiness polling | Build |

## Terminal interfaces

Added on 2026-11-25. Full-screen terminal programs get a terminal layer written in Cove, in the style of termbox2 and crossterm, not a facade over ncurses.

- **Why build.** Principle 2 favors it: a cell grid that compares each frame with the last and flushes in one `write()` matches ncurses' screen optimization; the part of the specification that matters is small, since nearly every terminal in use understands xterm's escape sequences, and terminfo mostly serves old hardware terminals; and nothing in it is dangerous. ncurses also works against std's conventions: global state (`stdscr`, `LINES`, `COLS`), `ERR` and `OK` without `errno`, much of the API in function-like macros (`getyx`, `getmaxyx`, `COLOR_PAIR`, `attron`), which Cove leaves untyped, 24-bit color that depends on terminfo entries, and a wide-character API that needs `setlocale` and `NCURSES_WIDECHAR` or `_XOPEN_SOURCE_EXTENDED` before the header (gap 3's wrapper header).
- **ncurses already works raw.** `import c "ncursesw/curses.h" pkg "ncursesw";` builds and runs today (tried on 2026-11-25 with ncursesw 6.4): `typedef WINDOW Window;` with an `impl Window`, auto-deref on `stdscr` and `int h, int w = stdscr.size();` over `getmaxyx` all work, so a program that wants curses now can have it without std.

| Module | Contents | Build or bind |
|---|---|---|
| `std::posix::termios` | `termios.h`, and `sys/ioctl.h` for `TIOCGWINSZ`, as header-only modules like `std::posix::mman` | Header only |
| `std::text::width` | Display width of code points, from Unicode's East Asian Width table and its zero-width categories, for terminal layout and any column-aligned output | Build, generating the tables |
| `std::term` | Raw mode on and off, the alternate screen, cursor and size; styles in 16, 256 and 24-bit color, as enums and a struct; `Event e, Error err = term.read_event(timeout_ms);` decoding keys, SGR mouse reports, bracketed paste and resizes (`SIGWINCH`); a `Screen` of cells drawn into, then `flush()`, which compares it with the previous frame and builds the escape sequences in a `String` written with one `write()`. `Str` arguments, `Error` results, an allocator for the cell buffers, no globals | Build |
| Widgets | Boxes, lists, text input and layout on top of `std::term` | Build, probably outside std |
| `ext::ncurses` | ncursesw, with form, menu and panel | Bind, only if terminfo for unusual terminals or those libraries are wanted |

Cove has no destructors, so nothing restores the terminal by itself, and a crash or Ctrl-C would leave the shell in raw mode. `std::term` has an explicit `restore()`; whether it also offers an opt-in that restores the terminal at `atexit` and on fatal signals, and what that opt-in looks like, is for its plan to settle. `std::term` needs `std::string`, `std::list`, `std::text::utf8` and `std::error`, which exist, and `std::posix::signal`, which exists too.

## Tier 3: formats written in Cove

These modules depend on nothing outside std. Each parser has a pull layer that never allocates. Building a tree is an opt-in layer on top of it, allocated from the caller's allocator.

| Module | Contents | Build or bind |
|---|---|---|
| `std::json` | A pull tokenizer, an optional tree in an arena, a writer | Build, then benchmark against yyjson (C), and bind yyjson if we cannot come close |
| `std::csv` | RFC 4180 reading and writing | Build |
| `std::toml` | TOML 1.0 | Build |
| `std::ini` | A small INI reader | Build |
| `std::encoding` | Hex and URL encoding; scalar base64 where simdutf is not wanted | Build |
| `std::xml` | A non-validating pull parser with no DTD and no entity expansion beyond the five predefined entities and character references | Build, or bind expat if we cannot match its speed |

## Tier 4: bindings

Each of these is a facade over a mature C library, imported with `import c … pkg`. A module's libraries are linked only when a program imports it.

| Module | Library | Notes |
|---|---|---|
| `std::db::sqlite` | SQLite | First, because it needs no server |
| `std::compress` | libdeflate, zstd, lz4 | libdeflate is faster than zlib for deflate, gzip and zlib data |
| `std::regex` | PCRE2 | With its JIT |
| `std::db::postgres` | libpq | |
| `std::db::mysql` | libmariadb | |
| `std::yaml` | libfyaml or libyaml | libfyaml supports YAML 1.2; libyaml only 1.1 |
| `std::tls` | OpenSSL | |
| `std::http` | libcurl | A client; a server is a later question |
| `std::crypto` | libsodium | |
| `std::xml` (full) | libxml2 | Only if DTDs, validation or XPath are ever needed |

## Tier 5: media and graphics, in `ext::`

Large third-party libraries for windows, input, audio, graphics, video and physics live in a second namespace, `ext::`, shipped with Cove but outside `std` (decided 2026-11-21). They are big and tied to platforms, some change their API with every major release, and testing them needs development packages and sometimes a display or a GPU. Each follows principle 3: a facade, plus a module that only imports the headers for the raw C names.

| Module | Library | Notes |
|---|---|---|
| `ext::sdl` | SDL3 | Windows, input, events, audio streams, the 2D renderer and the GPU API (SDL_gpu, a portable layer over Vulkan, Metal and Direct3D 12, which may cover most reasons to want Vulkan). Methods on opaque handles through a typedef (`typedef SDL_Window Window; impl Window { … }`), output parameters as multiple returns (`int w, int h = window.size();`), and errors (a `bool` and `SDL_GetError()`) in the `std::error` convention. SDL keeps a stable ABI across 3.x. It has about 1,500 functions, so methods are generated from the headers where the pattern is regular (the handle as first parameter), and output parameters are marked by hand |
| `ext::sdl::ttf`, `ext::sdl::image`, `ext::sdl::mixer` | SDL3_ttf, SDL3_image, SDL3_mixer | Small APIs, facades written by hand. Mixer 3.x is a rewrite (`MIX_Mixer`, tracks) and is designed against as such |
| `ext::gl` | OpenGL, with a loader | Mostly the raw binding: a GL object is a `GLuint`, not a pointer, so methods do not attach naturally, and the API is thousands of mostly legacy functions. The facade stays small (compiling and linking shaders with their logs, debug output). The loader is epoxy, which works unchanged today, or a function table generated from `gl.xml` and loaded with `SDL_GL_GetProcAddress`, which drops the dependency |
| `ext::stb` | stb_image, stb_image_write, stb_image_resize2 | Images without SDL, for asset tools, headless rendering tests and textures uploaded straight to `ext::gl` or `ext::vulkan`: `ext::stb::image` decodes PNG, JPEG, BMP, TGA, GIF, PSD, PNM and HDR (float) images, `ext::stb::image_write` writes PNG, BMP, TGA, JPEG and HDR (screenshots, reference images), and `ext::stb::image_resize` resizes with SIMD and correct sRGB, for mipmaps generated on the CPU and thumbnails. stb_image is not secure against malicious files, as its README says, so the facade documents it for a program's own assets only; in an SDL program `ext::sdl::image` covers decoding, and SDL3_image can be built with stb_image itself. stb_image_write's own deflate is weak, and `STBIW_ZLIB_COMPRESS` plugs in libdeflate from `std::compress`. The headers are vendored beside their modules (public domain or MIT), each implementation in the module's companion C file and its configuration macros in a wrapper header |
| `ext::vulkan` | Vulkan, volk | The facade is generated from `vk.xml`, which describes handles and their parents, output parameters, array lengths and result codes: handle types with methods (`impl struct VkInstance_T`, called on a `VkInstance` through auto-deref), creation as `Instance *inst, VkResult r = Instance::create(&info);`. volk (C) loads device functions straight from the driver, skipping the loader's dispatch; its implementation goes in the module's companion C file |
| `ext::vulkan::vma` | Vulkan Memory Allocator | A C API over a C++ implementation, so it needs a prebuilt library, or a C++ companion file and `-lstdc++` |
| `ext::shader` | shaderc, SPIRV-Reflect | shaderc's C API compiles GLSL and HLSL to SPIR-V; SPIRV-Reflect (one C file, compiled as the companion file) reads descriptor layouts. SDL_shadercross, with a C API, converts shaders between SDL_gpu's backends |
| `ext::ffmpeg` | libavformat, libavcodec, libavutil, libswscale, libswresample | A small facade over the common workflow: open a container, pick a stream, decode packets into frames (`send_packet` and `receive_frame` until `EAGAIN` or end of file), convert pixel formats and resample audio, and the same in reverse to encode. Types such as `Demuxer`, `Decoder`, `Frame`, `Scaler`. FFmpeg removes deprecated API in a major release roughly every year, so the facade supports a stated range of major versions. LGPL, or GPL with some build options; linked dynamically |
| `ext::opus` | libopus | Real-time encoding and decoding of Opus packets, for voice chat and audio sent over `std::net`: `Encoder` and `Decoder` types, creation and each call returning its value, then an `Error` (libopus returns a negative code or fills an error parameter), and typed setters (`set_bitrate`) in place of the variadic `opus_encoder_ctl` calls. Playing `.opus` files needs no binding, since `ext::sdl::mixer` and `ext::ffmpeg` decode them, so opusfile is left out. BSD; through pkg-config (`opus`) |
| `ext::steam_audio` | Steam Audio (`phonon.h`) | Spatial audio beyond the mixer's positioning: HRTF (binaural) rendering, occlusion and transmission, and reflections and reverb from the level's geometry, run on a track's audio through `ext::sdl::mixer`'s callbacks. The handles (`IPLContext`, `IPLBinauralEffect`, `IPLScene`, `IPLSimulator`) get methods, and `IPLerror` follows the `std::error` convention. Steam Audio processes fixed-size, non-interleaved frames, set when the context is created, so the facade buffers between them and the mixer's callbacks. Apache-2.0 since 2024; it ships no pkg-config file and is not in Ubuntu's packages, so it comes from the SDK's release archive or a source build, found through `link` or a `[pkg.phonon]` table |
| `ext::box2d` | Box2D v3 | 2D rigid-body physics, in C17. Worlds, bodies, shapes and joints are small ID structs passed by value (`b2WorldId`, `b2BodyId`), with functions named by the handle (`b2Body_GetPosition(id)`), so methods attach to the ID structs through a typedef (`typedef b2BodyId Body;`), and creation fills a default definition (`b2DefaultBodyDef()`) that the program changes before the call. Contact, sensor and body-move events are read after each step as arrays, which the facade returns as views. Multithreading is the world definition's `workerCount` with `enqueueTask` and `finishTask` callbacks, which the facade can fill from `std::thread` once it exists. MIT; Ubuntu's `libbox2d-dev` is 2.4, the C++ API, so v3 comes from a source build (CMake) |
| `ext::box3d` | Box3D | 3D rigid-body physics by the same author, with Box2D v3's design and the `b3` prefix (`b3WorldId`, `b3DefaultBodyDef()`, `b3World_Step`), so its facade follows `ext::box2d`'s. Hulls, capsules, spheres, triangle meshes and height fields, a character mover, cross-platform determinism. It does not replace Box2D for 2D games: its only planar support is per-body motion locks (`b3MotionLocks`), so a 2D game would pay for 3D contacts and inertia and lose Box2D's 2D shapes, such as chain shapes for terrain. At 0.1, before 1.0, its API may change, so the binding waits for 1.0 or supports a stated version. MIT, C17, 64-bit desktop platforms only; a source build (CMake), with no dependencies beyond `libm` |
| `ext::tess` | libtess2 | Optional: triangulating concave polygons with holes, for vector graphics and font outlines. It is GLU's tessellator as standalone C, with no GL dependency |

Written in Cove beside tier 5, since each is small enough to match its C counterpart (principle 2): **noise** in `std::math`, such as OpenSimplex2, for procedural generation, in place of stb_perlin's classic Perlin noise; and **a rectangle packer** for glyph and sprite atlases, a skyline packer as stb_rect_pack is, in place of binding it (module name open).

Not included: the other stb libraries: stb_truetype, since SDL3_ttf has FreeType's hinting, HarfBuzz's shaping, signed-distance-field fonts and a GPU text engine, and stb_truetype is unsafe with untrusted fonts; stb_vorbis, already inside SDL3_mixer; stb_ds and stb_sprintf, covered by std's containers and `std::fmt`; stb_textedit, configured by macros the program defines; stb_dxt, which writes only BC1 and BC3; FMOD and Wwise, whose main value over `ext::sdl::mixer` is a sound designer's authoring tool, which is out of scope (decided 2026-12-05), and which are proprietary; OpenAL Soft and miniaudio, which do what SDL3's audio streams and `ext::sdl::mixer` already do; SDL_net, which overlaps `std::net` and whose main value is Windows portability; GLU, from OpenGL's fixed-function era, whose matrix functions drive the deprecated matrix stack and whose useful parts are replaced by `std::math` (`project`, `unproject`), `glGenerateMipmap` and libtess2; vk-bootstrap, which is C++ only; and cglm, replaced by built-in vector and matrix types with a `std::math` module written in Cove over them (decided 2026-11-26, `research/vector-types.md`): vectors lower to the C compiler's `vector_size` extension, which gcc and clang already compile to SSE, AVX or NEON, so the binding would add only a facade.

### SDL's main

SDL can redefine `main`: `SDL_main.h` is a single-header library that defines `main` (and `SDL_main`) in the including file when the program asks for its callbacks or the platform needs a wrapped entry point. `ext::sdl` never lets that happen, and a Cove program always keeps an ordinary `main`:

- `ext::sdl` imports `SDL_main.h` through a wrapper header that defines `SDL_MAIN_NOIMPL` first, so the header only declares functions. Macros before a header apply to the whole program (below), and the include guard keeps the implementation out of every other module too.
- POSIX desktops need no wrapped entry point; SDL works from a plain `main`.
- A callback-driven program calls `SDL_EnterAppMainCallbacks(argc, argv, init, iterate, event, quit)` from its own `main` (in the facade, something like `sdl::run_app`) with ordinary Cove functions, which may be `static` and mangled: no `SDL_MAIN_USE_CALLBACKS`, no `[[export]]`. Tested on 2026-11-21 with SDL 3.4 in a two-module project.
- After generics and trait bounds, an `App` trait (init, iterate, event, quit on a typed state) can replace the `void *` state: `sdl::run<Game>(argc, argv)` with generated trampolines.
- Platforms that need SDL's wrapped entry point (the Windows GUI subsystem, iOS, Android) would call `SDL_RunApp` from `main`; out of scope while Cove is POSIX only.

## Other potential libraries

Libraries commonly used in game development that no tier above covers, gathered on 2026-12-05 for later choice; none is planned or ordered yet, and the module names are suggestions. Each has a C API or a C layer Cove can call; a C++ library with a C layer builds as `ext::vulkan::vma` does, from a prebuilt library or a C++ companion file and `-lstdc++`.

| Area | Library | Notes |
|---|---|---|
| Debug UI and tools | Dear ImGui, through Dear Bindings (`dcimgui.h`) | The usual immediate-mode UI for debug panels and editors, with backends for SDL3, SDL_gpu, OpenGL and Vulkan. C++ with a generated C API (`ext::imgui`) |
| 3D models | cgltf | glTF 2.0, the standard interchange format; one C header, MIT. Textures through `ext::stb::image` |
| 3D models | ufbx | FBX, still what many artists export, and OBJ; one C file, MIT or public domain. With cgltf, perhaps one `ext::model` |
| Networking | ENet | Reliable and unreliable channels over UDP, the protocol `std::net`'s sockets lack; C, MIT. Valve's GameNetworkingSockets, C++ with a flat C API and encryption, is the heavier alternative |
| Scripting | Lua | The most common embedded scripting language; C, MIT, through pkg-config (`lua5.4`). Much of its API is function-like macros (`lua_pop`, `lua_tostring`), which Cove's typed macro calls read |
| Profiling | Tracy | A real-time frame profiler with CPU and GPU zones, locks and memory, beside the perf-based sampling of `docs/profiling.md`. C API in `TracyC.h` over a C++ client; a zone is a macro that declares a local, a declaring macro call; BSD |
| Meshes | meshoptimizer | Vertex cache and overdraw optimization, LOD simplification, mesh compression; a C-callable header over C++, MIT |
| GPU textures | libktx | KTX2 files with Basis Universal supercompression, transcoded at load time to BC, ASTC or ETC, for shipping textures beyond what `ext::stb` gives; C API, Apache-2.0 |

Written in Cove instead, as small parts of std or of a game module:

- **A binary heap**, a priority queue among the containers, which pathfinding, event scheduling and timers need; planned in Completing tier 1.
- **A\* search** over grids and graphs, generic over the graph, with `Map` and the heap.
- **A spatial hash or loose grid** for gameplay queries; Box2D and Box3D have their own broadphases, but gameplay code often wants one without physics.

Optional, depending on the game:

- **Recast and Detour** (zlib), the standard for building and querying 3D navigation meshes. C++ only with no C API, so a binding needs a C wrapper in its companion file.
- **flecs** (C99, MIT), the best-known C entity component system. Its API leans on macros that paste tokens (`ECS_COMPONENT`), a test of Cove's macro calls; generics could give a typed facade instead.
- **Clay** (layout, zlib) or **Nuklear** (a complete immediate-mode toolkit, public domain or MIT), in C, for in-game menus and player-facing UI, where Dear ImGui aims at developer tools.
- **pl_mpeg** (one C header, MIT), MPEG-1 video and MP2 audio for cutscenes without FFmpeg.
- **Tiled and LDtk maps**, whose JSON formats need only `std::json`, so no binding.

Not included: raylib, sokol and GLFW, which overlap SDL3; proprietary platform SDKs such as Steamworks; Assimp, large where cgltf and ufbx cover the formats that matter; and msdfgen, since SDL3_ttf has signed-distance-field fonts.

## Compiler work for the bindings

Found on 2026-11-21 by probing against SDL3 3.4, SDL3_ttf, SDL3_image, SDL3_mixer OpenGL through epoxy and Vulkan 1.3.275 (on lavapipe), and against a mock of cglm's struct types. Most of it already works: `import c … pkg`, impls on opaque C handles through a typedef or `struct tag`, multiple returns for output parameters, union members, `[[export("name")]]` for entry points C calls by name, epoxy's function-pointer macros, and a facade on `COVE_PATH`, whose C visibility is transitive, so a strict user module still sees SDL's types through it. A cold parse of SDL3 and its three satellites takes about 0.2 s, then the header cache serves it. Four gaps, each decided on 2026-11-21:

1. **Umbrella headers under strict visibility.** In a module of the source root, `import c "SDL3/SDL.h"` does not make `SDL_Rect` visible, because `SDL_rect.h` is not a private file, so auto-deref, methods and must-use stop at SDL's types; `vulkan/vulkan.h`, whose declarations are in `vulkan/vulkan_core.h`, fails the same way. Decided: when an imported header's path has a directory (`SDL3/SDL.h`, `vulkan/vulkan.h`, `GL/gl.h`), the files in that same directory count as private too (spec 2.4, `is_private` in `src/sema/c_headers.cpp`). `import c "sys/socket.h"` then also makes visible the `sys/*.h` files it reaches through private files.
2. **Headers that define functions or objects.** Every header goes into the shared `cove_types.h`, which every module's C file includes, so a header that defines something (volk and stb-style libraries with their `*_IMPLEMENTATION` macro, `SDL_main.h`, SPIRV-Reflect) is defined once per module and the link fails in a multi-module project. Decided: **companion C files**. A file `foo.c` beside `foo.cove` is compiled as its own translation unit with the module's flags (its packages' compile flags, the module's directory on the include path) and linked whenever `foo` is part of the program, also for library modules and for `cove run` on a single file. The incremental build already compiles objects with dependency files, so it is one more object. Cove does not check that file. It also lets a project mix its own C with Cove.
   - Considered and deferred: including a module's headers only in its own C file. Its headers must still reach importers, whose C uses its prototypes, `inline` copies and, later, generic instantiations; `cove_types.h`, one file sorted across the program so modules' types can form cycles, would need splitting per module; and modules could see different macros, so a struct could be laid out differently in two of them. It may return later for its own benefits: faster C compiles and no macro clashes between unrelated libraries (X11's `None`, `Status`, `Bool`), and the C compiler would then enforce C visibility.
3. **Macros a header needs first** (`VK_NO_PROTOTYPES`, `VK_USE_PLATFORM_*`, `SDL_MAIN_NOIMPL`). A module cannot define a macro before its `import c` lines. Decided: they stay program-wide, through a wrapper header beside the module (`#define VK_NO_PROTOTYPES` then `#include <vulkan/vulkan.h>`), which works today since the directory that supplied a module is on the include path, or `[build] cflags`. Program-wide is the safe meaning, since a macro that changes a struct's layout must agree in every module. To document in `docs/from-c.md`.
4. **Impls on C unions.** An impl attaches only to a struct today ("is not a struct; impl blocks attach functions to structs"), but SDL's `SDL_Event` is a union, as cglm's `vec3s` and `mat4s` were before built-in vectors replaced cglm. Decided: impls attach to C unions as to C structs (spec 3, 3.7).

## Alongside the library

- **`cove test`** and assertion helpers, so std modules and user projects test themselves the same way. Done: `cove test` and `std::test` (`plans/implemented/cove-test.md`), and std's behaviour tests in `tests/std`; mocks and white-box access too, `test::mock` and statics reached from test files (`plans/implemented/test-mocks.md`).
- **A benchmark harness**, because the build-or-bind decisions and the performance claims need measurements. Done: `std::bench` and `cove test --bench` (`plans/implemented/std-bench.md`), and `make bench-compare`, which times std against C, C++ and Rust on the same inputs, with std at `-O3`, std compiled by clang 22 and Rust on LLVM 20 beside them, into `docs/performance.md` (`plans/implemented/std-benchmark-comparisons.md`).
- **Tests on other architectures.** Done: `make test` runs std's tests for AArch64 and RISC-V 64 under QEMU's user mode, a `SKIP` line where the cross tools are missing (`plans/implemented/cross-arch-std-tests.md`), and ends cove by a signal on a sanitizer report, so a crash never reads as an ordinary failure.
- **A check for missing libraries.** Today a missing header is reported at its `import c` line, and a missing pkg-config package before any module is parsed. A missing `link` library is reported only by the linker, after everything has compiled, with nothing pointing at the import. Two proposed parts:
  - `cove build` looks up every `link` library right after the import pre-pass, and reports everything missing at once, each at its import line.
  - A check-only command runs the same checks without compiling, for a project or for every installed module, and exits nonzero if anything is missing, for CI and after an install. It could be `cove doctor` or `cove deps --check`.

  A shared library missing on the machine that runs the program is the dynamic loader's error at startup, which Cove cannot see; static linking or packaging is the answer there.

## Recommended order

0. **Generics**, the four plans above. Done.
1. **`std::error` and `std::mem`**, since every later module uses them. Done (`plans/implemented/std-error.md`, `plans/implemented/std-mem.md`).
2. **`std::string`, `std::text::utf8` and `std::text::ascii`** and **string literals as `Str`**, then **`std::fmt`**, then **the simdutf accelerator**, the first binding, which also tests the facade style on a C library. Done (`plans/implemented/std-strings.md`, `plans/implemented/str-literals.md`, `plans/implemented/std-fmt.md`, `plans/implemented/std-number-parsing.md`, `plans/implemented/std-simdutf.md`).
3. **Containers, `std::sort` and `std::hash`**, done (`plans/implemented/std-vec.md`, `plans/implemented/std-pool.md`, `plans/implemented/std-map.md`, `plans/implemented/std-sort.md`, `plans/implemented/std-hash.md`), then **a SIMD pass over tier 1** (decided 2026-11-26), done: every tier 1 module is written portably first, then vector types (spec 7.11) and target files (spec 2.7) are added where measurements say they pay, behind the same API. Its first part is done (`plans/implemented/std-simd-pass-leaves.md`): the map's group match (SSE2 on x86-64, Neon on AArch64; portable vectors measured slower than SWAR, which the portable group keeps), CRC32 folding with carry-less multiply and AArch64's CRC32 instructions, a std test run with the host's wider flags and an Arm CI job. Sorting networks were adopted in portable code (`plans/implemented/std-sort-speed.md`), and a vector sort for arithmetic keys needs specialisation. Its second part is done too (`plans/implemented/std-simd-pass-text.md`): UTF-8 validation by Keiser–Lemire in the target files of the leaf `std::text::utf8::scan` (SSSE3 and AVX2 under `#ifdef` on x86-64, Neon on AArch64), an 8-byte ASCII test elsewhere, and 16-byte portable vectors for counting code points, comparing ignoring case and `Str::find` once its candidates come close; case conversion has no bulk function to speed up. `std::mem`'s alignment for types above `malloc`'s (32-byte vectors in a `List`) was settled before the pass (`plans/implemented/allocator-alignment.md`). After it, measured against C, C++ and Rust, three plans closed the largest gaps: CRC-32 (`plans/implemented/std-crc32-speed.md`), sort (`plans/implemented/std-sort-speed.md`) and map lookups (`plans/implemented/std-map-speed.md`).
4. **`cove test`**, before the number of modules grows. Done (`plans/implemented/cove-test.md`).
5. **Completing tier 1**, next: the items and modules of Completing tier 1, those marked before the port first.
6. **A compiler written in Cove** (After tier 1), with **the operating system layer** alongside: `std::fs` and `std::path`, `std::os`, `std::thread` and `std::cli` as the port reaches them, then `std::time`, `std::random` and `std::net`.
7. **Terminal interfaces**: `std::posix::termios` and `std::text::width`, then `std::term`, then widgets. They need nothing after tier 1, so they can move earlier or later as demand decides; `ext::ncurses` only if wanted.
8. **Formats**: `std::json` first, then `std::csv`, `std::toml`, `std::ini`, `std::encoding` and `std::xml`.
9. **Bindings**, roughly in order of demand: `std::db::sqlite`, `std::compress`, `std::regex`, `std::db::postgres` and `std::db::mysql`, `std::yaml`, `std::tls` and `std::http`, `std::crypto`.
10. **The compiler work for the bindings**: the four gaps, which can come at any point before tier 5; companion C files also serve tier 4's vendored libraries.
11. **`ext::`**: `ext::sdl` with its satellites first, with built-in vector types (spec 7.11, `plans/implemented/vector-types.md`), then `std::math` over them and matrix types (`research/vector-types.md`) beside it, then `ext::gl` and `ext::stb`, `ext::vulkan` with its loader, VMA and shaders, `ext::ffmpeg`, `ext::opus` and `ext::steam_audio`, `ext::box2d`, then `ext::box3d` when it reaches 1.0, and `ext::tess` if wanted.

## Open questions

- **Where bindings live and where their libraries come from.** Tier 5 lives in `ext::` (decided 2026-11-21); for tier 4 the question stays open. They could be std modules, which cost nothing until imported but need their libraries installed to build and test std; a second namespace shipped with Cove (such as `ext::`); or a separate set of packages on `COVE_PATH`, versioned on their own. A proposed rule: core types such as `String` never depend on an external library, which appears only behind a portable module with the same API. Their libraries could be vendored where a single C source file exists (the SQLite amalgamation) or found through pkg-config. simdutf's single-source release is C++, so it must come from an installed library. A vendored header-only C library can sit next to its module, since the directory that supplied a module is on the C compiler's include path. The tier 1 accelerator is `std::text::simdutf`, a std module (the simdutf plan's choice, accepted 2026-12-04); the question stays open for tier 4.
- **SIMD per architecture** (decided 2026-11-26, `research/simd-selection.md`). Code is chosen at compile time, with no run-time CPU detection in tier 1, except CRC-32 on x86-64, which asks the processor per call unless the flags enable VPCLMULQDQ and AVX-512 (decided 2026-12-05; the rest is decided case by case from measurements): target files hold SSE2 and Neon, portable files 16-byte vector-type code (spec 7.11), and wider x86 paths sit behind `#ifdef __AVX2__` inside the x86-64 file's function bodies, enabled by the user's `-march` flags, which `docs/build.md` documents with the `SIGILL` caveat (Instruction sets); `__SSSE3__` follows the same rule (decided 2026-12-05), as `__PCLMUL__` did until CRC-32's folds moved to run time. SIMD lives in small leaf modules (`std::map::group`, `std::text::utf8::scan`, `std::hash::crc32`), each with a `portable` submodule that the architecture-neutral file re-exports and per-architecture files of the same names and signatures, which may export per-architecture constants such as the group width; hot functions stay `inline`, without target attributes, CRC-32's x86-64 folds apart, which carry `[[gnu::target]]`. A test compares every implementation with the portable one, CI has an Arm job, and `make test` runs std's tests with `-march=x86-64-v2`, with `-march=x86-64-v3 -mpclmul` and with `-march=x86-64-v4 -mvpclmulqdq` (or `-march=armv8-a+crc` on Arm) where the processor has them, and runs them for AArch64 and RISC-V 64 under QEMU. Sorting networks stay in `sort.cove` (decided 2026-12-06); a small-sort leaf waits for a vector sort. Measurements come from `std::bench` and `cove test --bench`. The 128-bit multiply no longer raises this question: std writes it as `uint128_t` (decided 2026-11-26, against a helper header in C and against a portable multiply from 32-bit halves, which gcc and clang leave at four multiplies; `research/tier1-performance.md`, section 7.2).
- **Naming type parameters.** Types are CamelCase and functions, methods, variables and modules snake_case (decided 2026-11-21); enumerators and constants are C's uppercase, as `std::io`'s `READ` and `FROM_START` are (decided 2026-11-22); all in `docs/std/README.md`. Generic type parameters are open: single capitals (`T`), as the spec's examples use, or names.
- **Terminal restore and an ncurses binding.** Whether `std::term` offers an opt-in that restores the terminal at exit and on fatal signals, and, if an ncurses binding is ever wanted, whether it lives in `ext::` or with tier 4 (the question above).
- **A common database interface.** One trait shared by all drivers, or an API per driver.
- **Portability.** POSIX only for now, or Windows too. `std::mem::arena` is POSIX only for now (decided 2026-11-22). Cove and std target 64-bit platforms only for now (decided 2026-11-26), so std may assume a 64-bit `size_t` and a 128-bit integer type; 32-bit or 16-bit support, if wanted later, deals with its issues then.
- **How allocators are passed.** Decided 2026-11-22: a container keeps a `const Allocator *` from its caller and calls it only to grow and to free.
- **Testing `ext::`.** The libraries' development packages must be installed. SDL's dummy video driver (`SDL_VIDEODRIVER=dummy`) runs window code headless; OpenGL and Vulkan need a GPU or a software driver (Mesa's llvmpipe, lavapipe). This machine lacks SDL3_net and FFmpeg's development packages.
- **FFmpeg's version range.** Which major versions `ext::ffmpeg` supports, given yearly removals.
- **simdutf's version.** The C API needs simdutf 8.0 or later, and `std::text::simdutf` needs 9.5 or later, the first that documents its UTF-8 and UTF-16 lengths as safe output sizes for invalid input and whose AArch64 base64 decoder stays within the documented room (fixed in 9.4.0). Ubuntu 24.04 ships none with it, so `make simdutf` builds the pinned tag v9.5.1 into `build/simdutf/`, the container image holds it, and `make test` reports `std::text::simdutf`'s tests as skipped where pkg-config finds none. Check again what later distributions ship.
