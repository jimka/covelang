# The Cove standard library

Each module of `std` is a `.cove` file in the repository's `lib/std/`, named `std::<path>`: `lib/std/io.cove` is
`std::io`, and `lib/std/libc/io.cove` is `std::libc::io`, a module of its own beside `std::libc` (spec 2.6). `std`
modules are found only in the system directory, installed as `<prefix>/lib/cove/` with `cove`. `make` links
`build/lib/cove` to `lib/`, so the compiler built in this repo finds them without `COVE_HOME`.

## Modules

- [`std::libc`](libc.md), the C standard library, whole or in twelve `std::libc::<topic>` modules by header.
- [`std::types`](types.md), the type names of `stdint.h` and `stddef.h` with the integer and floating limits, and
  names for the common vector types and every matrix shape.
- [`std::math`](math.md), linear algebra over the vector and matrix types in `float` and `double`: vector and matrix
  functions, camera matrices and the quaternions `Quatf` and `Quatd`, in place of cglm.
- [`std::io`](io.md), files and the standard streams, a readable API of its own over `stdio.h` that takes text as a
  `Str` and returns `std::error`'s `Error`, `FileWriter`, many small writes through a buffer of the caller's,
  descriptors, `LineReader`, the lines that come over one, and `poll`, which waits until they are ready.
- [`std::fs`](fs.md), the file system by path: metadata, directories, whole files, descriptors, temporary files, and
  removing and renaming.
- [`std::path`](path.md), paths as text: splitting, joining and normalizing, with no system call.
- [`std::os`](os.md), processes and the environment: starting programs, waiting for them and taking what they print,
  signals, environment variables and the processor count.
- [`std::net`](net.md), TCP and UDP sockets over `io::Fd`, non-blocking or blocking, IPv4 and IPv6 addresses held by
  value, and host names resolved into an array of the caller's.
- [`std::cli`](cli.md), command-line arguments: `Args`, a walk over `main`'s `argv` that tells options from other
  arguments and takes their values; and `std::cli::parser`'s `Parser`, which reads the options, arguments and
  subcommands that the program declares, and writes the messages and the help.
- [`std::time`](time.md), clocks and calendar time: `Instant`, `Duration` in nanoseconds and `sleep`; the wall clock's
  `Time`, `DateTime` fields and RFC 3339 text.
- [`std::random`](random.md), random numbers: `Rng`, a seedable xoshiro256++ generator with unbiased bounded
  integers, fractions, bytes and shuffles, and `fill_entropy`, the operating system's random bytes.
- [`std::thread`](thread.md), threads, mutexes, condition variables and atomic operations with explicit memory orders,
  over POSIX's `pthread.h`, Linux's `futex` and C's `stdatomic.h`.
- [`std::ops`](ops.md), the operator traits `Eq`, `Ord`, `Add`, `Sub`, `Mul` and `Div` for bounds and structs, and
  `compare`, the order of two values of any type with `Ord`.
- [`std::string`](string.md), byte strings: the view `Str`, the owning, null-terminated `String`, `Builder`, text
  built by appending that keeps its first failure, and `Writer`, the interface bytes are written through.
- [`std::text`](text.md), text over byte strings: `std::text::utf8`, `std::text::ascii` and `std::text::simdutf`,
  the simdutf binding.
- [`std::encoding`](encoding.md), bytes as text and back: hexadecimal, URL encoding and base64, into a buffer of the
  caller's or onto a `Builder`.
- [`std::error`](error.md), the `Error` type, a code and a domain, and the error convention std modules follow.
- [`std::mem`](mem.md), allocation: the `Allocator` interface for containers, `mem::heap`, and `std::mem::arena`'s
  `Arena`, `Builder<T>` and the link `Ref<T>`.
- [`std::posix`](posix.md), POSIX headers by name, such as `std::posix::mman` for `sys/mman.h`.
- [`std::slice`](slice.md), `Slice<T>`, a pointer and a length, the way std passes typed arrays, and its read-only form
  `Slice<const T>`.
- [`std::list`](list.md), containers: the growable array `List<T>`, `SmallList<T, C>` with inline capacity, and
  `SegmentedList<T>`, whose elements never move.
- [`std::pool`](pool.md), typed handles of 32 or 64 bits and `Pool<T>`, a slot pool with a free list, for linked
  structures with 4-byte links by default.
- [`std::heap`](heap.md), priority queues: `Heap<T>`, a 4-ary heap that gives the least element by `ops::Ord` first,
  and the same steps over a `Slice`, by `ops::Ord` or by a comparator.
- [`std::deque`](deque.md), a double-ended queue: `Deque<T>`, one ring buffer with a power-of-two capacity, pushed
  and popped at both ends.
- [`std::hash`](hash.md), hashing: the `Hash` trait that map keys implement, rapidhash for bytes, SipHash-1-3 for
  untrusted keys, and CRC-32 in `std::hash::crc32`.
- [`std::sort`](sort.md), an unstable sort after ipnsort, a stable one after driftsort and a branchless binary search,
  for any type with `ops::Ord` or by a comparator, with the comparison inlined, a comparator's in the calling module or with link-time optimization.
- [`std::map`](map.md), hash maps: `Map<K, V>`, open addressing in the Swiss-table style, for keys with `hash::Hash`
  and `ops::Eq`.
- [`std::set`](set.md), hash sets: `Set<K>`, std::map's table without values.
- [`std::ordered`](ordered.md), ordered maps and sets: `OrderedMap<K, V>` and `OrderedSet<K>`, one B-tree, for keys
  with `ops::Ord`, walked in key order or from a key.
- [`std::bitset`](bitset.md), bit sets: `BitSet`, a set of the integers below its size in 64-bit words, with a
  vectorized count.
- [`std::fmt`](fmt.md), numbers as text: integers and the shortest round-trip text of floats, into a buffer or a
  `String`, and back from a `Str`: integers in a base, floats correctly rounded.
- [`std::json`](json.md), JSON: `Reader`, which steps through a text without memory, `Writer`, and
  `std::json::tree`'s `Document`, a whole document as a tree.
- [`std::csv`](csv.md), comma-separated values: `Reader`, which reads a row at a time from a text or a descriptor without
  memory of its own, and `Writer`.
- [`std::toml`](toml.md), TOML 1.1, the format of configuration files: `Document`, a tree whose values know their places
  in the text.
- [`std::ini`](ini.md), INI files that already exist: `Reader`, which steps through sections and entries without memory,
  in the dialect that its arguments say.
- [`std::xml`](xml.md), XML 1.0: `Reader`, which steps through a text without memory, and `Writer`.
- [`std::protobuf`](protobuf.md), the binary format of Protocol Buffers: `Reader`, which steps through a message without
  a schema or memory, `Writer`, and `std::protobuf::message`, the runtime for the messages that `protoc-gen-cove`
  generates from a `.proto` file.
- [`std::test`](test.md), what unit tests call: checks that `cove test` reports with their file, line and text.
- [`std::bench`](bench.md), measuring for `[[bench]]` functions, which `cove test --bench` runs: calibration, the median
  of 21 samples and its spread, two variants compared sample by sample, and `keep`.

[How std compares](../performance.md) measures std against C, C++, Rust and Zig doing the same work.
[Example programs](../examples.md) shows several modules working together in small, complete tools.

These pages are guides: each shows how to choose and use its module. [The API reference](../api/README.md) lists every
public declaration of each module, with its signature, its doc comment and its cost.

## Rules for every module

- Zero cost: a wrapper is its C call and a test of the C result, which turns a failure into an `Error`; it checks,
  locks or allocates nothing more, and you import only what you use. Some do more, which their `Cost:` states,
  such as a wrapper that takes a path, which copies it (Paths, below), and a file's `flush`, `close` and `rewind`, which
  also ask `ferror` ([why](../rationale/the-standard-library.md)).
- Names: as [the naming rules](../conventions/names-and-files.md#names) give them. A C name keeps C's spelling (`FILE`, `size_t`),
  and a wrapper is named for what it does, not for the C call it makes.
- Internal names: a name that programs are not meant to use is `static` where Cove allows it, and a constant is a
  `static constexpr` object, which copies may use (spec 7.5). Otherwise it starts with `_`: a function, method or
  variable that a copy of the module's `inline` or generic code, another std module or a target file uses, every
  internal type, and the enumerators of an internal enum; a `_` type's fields and methods keep their names. A leaf
  module's interface to the module that imports it keeps its names. Completion offers a `_` name only in its own file,
  `import m { * };` does not bring it, and the API reference leaves it out; it may change in any release.
- C headers are private to their module (spec 2.2), so a std module that wraps one passes it on with `export c`, and
  only to direct importers: import the module in each module that uses its C names. `std` modules read their headers
  with C's transitive meaning, so one that exports a C header passes on every name it brings.
- Module names live apart from C's names (spec 2.5), so a C name or a local may share a module's name. An `m::name`
  for a C name, inside the scope of a local named `name`, prints as `name` and reaches the local (a known gap).
- Errors: a function that can fail returns its values, then `std::error`'s `Error`
  ([the convention](error.md#the-convention)), which its module passes on, as `io::Error`, as it passes on every type
  its API returns; end of file is not an error for a plain read. A sink that keeps its first failure, a `Builder` or a
  writer, has writes that return nothing or a discardable `Error`, and its owner reads the failure once.
- Allocators: a function that allocates takes a `const Allocator *` from [std::mem](mem.md), last where it can be,
  defaulting to `nullptr`; null or left out means `mem::heap`
  ([spec 7.15](../spec/7-15-default-arguments.md)). `sort_stable_with` takes it before its comparator and defaults it
  too, left out by naming the comparator: `.compare = by_name` ([spec 7.16](../spec/7-16-named-arguments.md)).
  The `decode` of a [generated message](protobuf.md#memory-and-lifetime) takes an `Arena *` instead, since a message is
  many allocations that end together.
- Threads: std's types lock nothing. A value that one thread changes while another reads or changes it needs a
  [`thread::Mutex`](thread.md) or atomic operations; a value only read may be shared. `mem::heap` may be called from
  any thread, as `malloc` may; an `Arena`, a container, a `String` and a `Builder` belong to one thread at a time.
  `Error::message`'s text is per thread, and `std::io`'s streams lock as C's do.
- Walks: a container's elements are walked with `iter()`, which gives read-only elements, or `iter_mut()`, which gives
  writable ones. Each returns a walk, a small value that holds what the loop needs. Its `next()` gives each element's
  address, then null: `auto it = m.iter(); for (const Entry<Str, int> *e = it.next(); e != nullptr; e = it.next())`.
  A walk is valid as long as the element addresses its container gives are. At `-O2` it compiles to the loop written
  by hand. `List` and `SmallList` give their `Slice`, and a `Slice` is its own walk. `Heap` gives its `Slice<const T>`
  in heap order and has no `iter_mut()`, since a write could break its order. `Deque` gives a walk over its two runs,
  front to back. `OrderedMap` and `OrderedSet` walk in key order, and their `iter_from(k)` starts at the first key not
  less than `k`. A `BitSet`'s elements are integers with no address, so its walk's `next(&i)` writes each one to `i` and
  returns true, then false: `size_t i; while (it.next(&i))`, and it has no `iter_mut()`. `Pool` has none. `fs::Dir` is
  its own walk: `next(&entry)` writes each entry and returns true, then false, and `close()` gives a failure that ended
  it.
- Typed arrays: a function that takes or gives an array of `T` uses [`Slice<T>`](slice.md), or `Slice<const T>`
  when it only reads. An array converts to one where it is wanted, and a caller with a pointer writes
  `(Slice<T>){ p, n }`. `FileWriter::make`, which can also be given no buffer, takes a pointer and a size, and
  `FileWriter::over` the slice. Text is a `Str`, and so are bytes to write, send or hash, from `bytes_of` for an array.
  A buffer to read bytes into is a `Slice<char>`, from [`room_of`](../api/std/string.md#room_of) for an array of another
  type. A function that writes text into a buffer takes a `Slice<char>` too, and checks its length in every build. It
  names the least size as a constant, such as `fmt::BUFFER_SIZE`, or, where the size depends on the input, says how to
  work it out, as `encoding::to_base64_length` does.
- Empty views: a `Str` or `Utf8` of length 0 may have a null `data`, as a zero-initialized one (`{}`) has, and every
  std function that takes one accepts it ([std::string](string.md)).
- Paths: a function that takes a path takes a `Str` and copies it with a null byte into an `io::PathBuffer` on its
  own stack for the C call, failing with `ENAMETOOLONG` at 4,096 bytes or more and with `error::INVALID_PATH` for a
  path that holds a null byte ([std::io](io.md#paths)). A path std gives back is a `String` the caller owns, from the
  allocator passed in, or a `Str` view whose lifetime the function states, such as a directory entry's name until the
  walk's next step. A function that passes other text to C, `std::os`'s arguments and environment variables, copies it
  with null bytes into one block from the caller's allocator, and fails with `error::NULL_BYTE` for a text that holds
  one. `std::net`'s `resolve` copies a host name with a null byte into a buffer of `NI_MAXHOST` bytes on its own
  stack, failing with `error::INVALID_ADDRESS` for a longer one.
- A method that only reads its receiver is const (spec 3.1), so it works on a `const` value; one that passes `self` to
  a C function taking a pointer to non-const, as `std::io`'s do, is not.
- A container's accessor that gives the address of its elements is const and returns a read-only pointer under the plain
  name: `at`, `at_unchecked`, `data`, `get`, `as_slice` and `last` give `const T *` or `Slice<const T>`. Its writable
  twin is not const and adds `_mut`: `at_mut`, `at_unchecked_mut`, `data_mut`, `get_mut`, `as_slice_mut` and `last_mut`
  give `T *` or `Slice<T>`. So a function that takes a `const List<T> *v` cannot change the elements: `*v.at(0) = 1` is
  an error, and so is `(*v)[0] = 1`. Calling a `_mut` twin on a `const` receiver is an error too, which
  names the plain accessor to call instead. A view, `Str` or `Slice<T>`, does not own its elements: its accessors are
  const and give the pointer its element type gives, so `Slice<const T>` is the read-only slice.
- SIMD code is chosen at compile time wherever the build's flags decide, and at run time otherwise: on x86-64,
  `utf8::validate`, `Str::find`, `crc32::update`, `BitSet::count` and `std::math`'s [whole-array
  functions](math.md#whole-arrays) compile their wider kernels into every build and ask the processor for one wider than
  the flags enable, unless the build defines `COVE_STD_NO_RUNTIME_SIMD`. So do the [sine and
  cosine](math.md#sine-and-cosine) of `std::math`, `Mat4d::rotation`'s aside, with AVX2 and FMA, whose fused
  multiply-adds make their last bits depend on the processor, within their stated errors. The code is in
  leaf modules such as `std::map::group` that pass on a `portable` submodule and have target files of the same names;
  import the `portable` submodule to get the portable code on any target, and see [Instruction
  sets](../build/compiling.md#instruction-sets) for the flags and the macro. The sine kernels use `[[cpu]]` in
  `math.cove` instead ([spec 7.18](../spec/7-18-copies-per-instruction-set.md)).
- Every module is one more header context to read when the header cache misses, and a module with nothing to
  compile adds no C file.
- Doc comments: every module opens with a [module doc comment](../conventions/documenting-modules-and-types.md#modules-types-and-traits), and every
  declaration has one, module-level declarations, impl functions, trait functions, fields and enumerators, statics and
  `_` fields included, except a function of a trait impl that adds nothing to its trait function's, whose doc comment is
  shown for it. They are written by [the doc-comment rules](../conventions/doc-comments.md), the function layout
  included; `tests/project/test_vscode.sh` checks that each declaration has one. Every function, struct and trait that
  declares type parameters itself, internal ones too, has a `Type parameters:` section. A doc comment is Markdown, which the
  API reference and hover render: a code span that names a declaration links to it there. A function's cost is its
  `Cost:` section; any other declaration's cost ends its comment, as its own sentence. A public function, type or
  variable has an [`Example:`](../conventions/examples-and-markdown.md), and so has each C function, variable,
  struct, union and typedef that is no plain number type of `std::libc` and `std::posix`, one for a family such as
  `sin`, `sinf` and `sinl`. `make test` compiles each and runs it unless its label is `Example (not run):`. Two
  functions that glibc declares but does not define have none, nor have `nullptr_t` and `caddr_t`, which programs do not
  write.
