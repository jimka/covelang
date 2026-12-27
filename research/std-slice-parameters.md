# Slices instead of pointers in std's functions

Date: 2026-12-27. Scope: every public function of `lib/std` that takes or returns a pointer with a length, a count or a documented size. `std::libc`, `std::posix` and other plain C declarations are left out, as their signatures are C's. The user's question: which other functions should take slices instead of raw pointers, and how would that affect performance?

## Answer

**Performance is no reason to keep the pointers, with one exception.** A `Slice` or a `Str` travels in the same two registers as a pointer and a length. For the sorts, searches, hashes, fills, reads and writes timed here, the two forms took the same time within the noise. The exception is a function whose arguments no longer fit in the six integer registers of x86-64. A slice that goes to the stack cost about 5 ns a call. That concerns std::math's array kernels, which should keep their pointers.

**33 of 86 functions should change**, in five groups that can each be a small branch:

| Group | Functions | Takes | Uses to rewrite | Measured cost |
| --- | --- | --- | --- | --- |
| 1. Sorting and searching | 9 | `Slice<T>` | 99 | none |
| 2. Bytes to write, send or hash | 9 | `Str` | 128 | none |
| 3. Buffers to fill | 7 | `Slice<char>`, or `Slice<T>` where all of it is filled | 80 | none |
| 4. Buffers of a fixed least size | 7 | `Slice<char>`, checked | 83 | about 0.2 ns a call; none for an array when the check is inlined |
| 5. The writer's function table | 1 | `Str` | 5 | none |

"Uses" are calls in `lib/`, its doc examples, `docs/`, `tests/` and `bench/`, counted by text. A row of a guide's table counts too.

**Bytes going out should be a `Str`, not a slice.** 45 of the 63 calls that write or send bytes pass a string literal with its length counted by hand: `fd.write_bytes("ping", 4)`. A literal converts to `Str` and never to a slice (spec 7.14), so `Slice<const char>` would make these calls impossible.

**One rule for new functions**: at most six words of integer arguments on x86-64, `self` included and a slice counted as two. Beyond that, keep the kernel on pointers behind an `inline` function that takes the slices, as `std::math` does today.

## Already decided

These are planned separately and only listed here: `File::read_line`, `Builder::over`, `from_utf16`, `from_utf16_length` and `from_utf32` take a `Slice` and lose their `_slice` twins. `FileWriter::make` and `over` are proposed to stay.

One thing in that plan is worth deciding now. `from_utf16` and `from_utf32` also have a `char *out` with a documented least size. See [The simdutf output buffers](#the-simdutf-output-buffers).

## Survey

### How the functions were found

A script read each signature of `lib/std` outside comments. The list was compared with the signatures in `docs/api/`. It gave 86 public functions with a raw pointer, the seven decided ones included. Another 61 already take or return a slice. The count of 2026-12-09, 57 pairs in 12 files, does not say what it counted, so the two numbers are not comparable.

Function-table members and trait methods count as functions. A function with one body per target file counts once.

Callers were found by text, since doc examples and documents are not in the compiler's index. `cove query callers` was run for eight of the functions, over `tests/std`.

### Group 1: sorting and searching

All in `lib/std/sort.cove`. Each has a twin, a method on `Slice`: `a[:].sort()`.

| Line | Signature today | Uses |
| --- | --- | --- |
| 158 | `heapsort<T>(T *data, size_t n, compare)` | 5 |
| 537 | `small_sort<T>(T *data, size_t n, compare)` | 3 |
| 646 | `sort_with<T>(T *data, size_t n, compare)` | 16 |
| 741 | `sort<T>(T *data, size_t n)` | 30 |
| 783 | `search<T>(const T *data, size_t n, T key)` | 12 |
| 847 | `search_with<T, K>(const T *data, size_t n, K key, compare)` | 5 |
| 1485 | `sort_stable_with<T>(T *data, size_t n, alloc, compare)` | 9 |
| 1542 | `sort_stable<T>(T *data, size_t n, alloc)` | 13 |
| 1586 | `sort_stable_scratch<T>(T *data, size_t n, T *scratch, size_t scratch_n, compare)` | 6 |

- **Recommendation: take `Slice<T>`, or `Slice<const T>` for the searches.** `sort::sort(values)` then needs no length. It matches `heap::heapify(items)` and `Rng::shuffle(items)`, which already take slices.
- **What callers hold.** Mostly arrays, some with a shorter count, which becomes `output[:n]`. The one caller in `lib/` is `Heap::sort`, which holds a `List`.
- **The methods stay.** `list[:].sort()` reads well after an expression, and the method becomes a call of the function. There are then two spellings, but only one kind of argument.
- **Null with 0** is tested today (`sort::sort<int>(nullptr, 0)`). It becomes `sort::sort((Slice<int>){})`.
- **A plan touches the same code.** `std-release-checks` gives `sort_stable_scratch` a twin with the caller's file and line. Two slices, a file and a line are exactly six registers. Whichever branch comes second has to follow the other's signature.

### Group 2: bytes to write, send or hash

| Place | Signature today | Uses | What callers hold |
| --- | --- | --- | --- |
| `io.cove:1002` | `Fd::write_some(const void *data, size_t size)` | 12, with `TcpStream`'s | char arrays, 2 literals, a `Str` |
| `io.cove:1056` | `Fd::write_bytes(const void *data, size_t size)` | 41, with the two below | 34 literals |
| `io.cove:1619` | `File::write_bytes(const void *data, size_t size)` | above | literals, an `int` array, a `long` |
| `net.cove:1137` | `TcpStream::write_some(const void *data, size_t size)` | above | a `Str` |
| `net.cove:1198` | `TcpStream::write_bytes(const void *data, size_t size)` | above | literals |
| `net.cove:1387` | `UdpSocket::send_to(const void *data, size_t size, Address to)` | 10 | 9 literals |
| `hash.cove:509` | `rapidhash(const void *data, size_t size, uint64_t seed)` | 14 | literals, `Str`, byte arrays |
| `hash.cove:941` | `siphash13(const void *data, size_t size, SipKey key)` | 8 | `Str`, literals, byte arrays |
| `hash/crc32/portable.cove:694`, and the x86-64 and AArch64 files | `crc32::update(uint32_t crc, const void *data, size_t size)` | 43 | `Str`, byte arrays |

No twin exists. **Recommendation: take a `Str`.**

- `File` already has `write(Str)`. `Fd` and `TcpStream` have nothing for text, which is why their callers count by hand. Their `write_bytes` should become `write(Str)`, the name `File` has.
- `std::string` gets one helper that views any array as bytes:

    ```cove
    inline Str bytes_of<T>(Slice<const T> items) {
        return (Str){ (const char *)items.data, items.len * sizeof(T) };
    }
    ```

    `out(bytes_of(numbers))` compiled for an `int` array, a `uint8_t` array, `buffer[:3]` and `list[:]`, with `T` inferred. `File::write_bytes(x, size)` then says nothing that `File::write(bytes_of(x))` does not, so it can go.
- A `char` array does not convert to a `Str`, and nor does a `Slice<char>`. Those callers write `bytes_of(buffer[:n])` or `(Str){ buffer, n }`.
- The 51 lengths counted by hand beside a literal in today's calls are all right. The change prevents a mistake; it fixes none.
- **The cost to readability is one object.** `file.write_bytes(&taken, sizeof(taken))` becomes `file.write(bytes_of((Slice<const long>){ &taken, 1 }))`. One call in the repository does this.

### Group 3: buffers to fill

| Place | Signature today | Uses | What callers hold | Take |
| --- | --- | --- | --- | --- |
| `io.cove:878` | `Fd::read_bytes(void *buffer, size_t size)` | 24, with `File`'s | char arrays, 2 pointers | `Slice<char>` |
| `io.cove:938` | `Fd::read_some(void *buffer, size_t size)` | 21 | char arrays, a single `char` twice | `Slice<char>` |
| `io.cove:1794` | `File::read_bytes(void *buffer, size_t size)` | above | char arrays | `Slice<char>` |
| `net.cove:1439` | `UdpSocket::receive_from(void *buffer, size_t size)` | 8 | char arrays | `Slice<char>` |
| `io.cove:1831` | `File::read_exact(void *buffer, size_t size)` | 10 | char arrays, an `int` array, a `long` | `Slice<T>` |
| `random.cove:328` | `Rng::fill(void *dest, size_t len)` | 8 | `uint8_t` arrays, a pointer to `uint64_t` | `Slice<T>` |
| `random.cove:434` | `fill_entropy(void *dest, size_t len)` | 9 | `uint8_t` arrays, a `uint64_t` array, a struct | `Slice<T>` |

No twin exists. The 2026-12-10 plan left the `void *` functions out, because a slice "would need a cast at every call". The callers do not bear that out: 41 of the 46 calls of the first four functions whose argument could be resolved pass an array of `char`.

- **The first four return how many bytes came**, which may end inside an element. So their type is `Slice<char>`, and `n` is then a valid bound for `buffer[:n]`.
- **The last three fill everything or fail.** They can take a slice of any type, as an `inline` generic method over today's function, made private: `rng.fill(words)` instead of `rng.fill(words, len * sizeof(uint64_t))`.
- **A `uint8_t` buffer does not convert to `Slice<char>`.** No reader in the repository has one, but binary protocols will. A twin of `bytes_of` for writing, `room_of(Slice<T>)`, covers it.
- **An empty slice's `data` may be null.** `Rng::fill` and `fill_entropy` accept that today. `File::read_bytes` and `read_exact` need the test described under [A small bug](#a-small-bug).

### Group 4: buffers of a fixed least size

| Place | Signature today | Room asked for in the doc comment | Uses |
| --- | --- | --- | --- |
| `fmt.cove:173` | `format_uint(char *out, uint64_t value)` | `fmt::BUFFER_SIZE`, 32 | 11 |
| `fmt.cove:207` | `format_int(char *out, int64_t value)` | the same | 12 |
| `fmt.cove:827` | `format_double(char *out, double value)` | the same | 23 |
| `fmt.cove:863` | `format_float(char *out, float value)` | the same | 12 |
| `net.cove:408` | `Address::format(char *out)` | `net::ADDRESS_BUFFER_SIZE` | 20, with the next |
| `time.cove:734` | `DateTime::format(char *out)` | `time::BUFFER_SIZE` | above |
| `text/utf8.cove:305` | `encode(uint32_t c, char *out)` | 4 bytes | 5 |

These have no length parameter at all. A buffer that is too small is overrun silently in every build. **Recommendation: take `Slice<char>` and check its length in every build**, by the standard that std accepts a check where a wrong argument would touch memory outside its data.

- An `inline` function that checks and calls the pointer version makes the check free for an array, since clang knows its length. A small C trial gave the same instructions with and without the slice.
- 23 of the 58 uses of the `format_` functions are in `lib/` itself, on buffers of the right size. They should call the pointer version, under a `_` name.
- This group changes behaviour, not only a signature. It has the lowest priority of the first four.

### Group 5: the writer's function table

`WriterFunctions::write(void *context, const char *data, size_t len)` (`string.cove:1658`) is a table entry that programs implement. `Writer::write(Str)` takes a `Str` apart to call it. **Recommendation: `write(void *context, Str text)`.** The implementers are `file_write` and `builder_write` in std, a doc example and a guide.

### The simdutf output buffers

`to_utf16`, `to_utf32`, `to_base64` and `from_base64` (`text/simdutf.cove:201`, 233, 511, 596) take an `out` with no size, and 24 uses pass one. The room needed depends on the text.

| Function | What a check needs |
| --- | --- |
| `to_base64`, `from_base64`, `from_utf32` | arithmetic on the input's length |
| `to_utf16`, `to_utf32`, `from_utf16` | a pass over the text, or a looser bound |

**Recommendation: leave the four out of the groups, but settle `out` in the plan that is changing `from_utf16` and `from_utf32` now.** Otherwise their callers change twice. A looser bound that needs no pass is one unit per input byte for `to_utf16` and `to_utf32`, and three bytes per unit for `from_utf16`. It would refuse buffers sized by the `_length` functions, so the exact length is computed only when the looser bound fails. None of this was compiled or timed.

### Functions to leave alone

| Functions | Place | Why |
| --- | --- | --- |
| `normalize_f`, `length_f`, `transform_f`, `affine_f`, and their `_d` forms (8) | `math/arrays*.cove` | One count for several arrays, and slices would go to the stack: 5 ns a call. The public functions, `Mat4f::affine_all` and its siblings, already take slices. |
| `find_pair`, `rfind_pair`, `find_any`, `rare_pair`, `same_bytes`, `memrchr` (6) | `string/search*.cove` | Kernels that `Str`'s methods call. Their other conditions, such as a needle of two bytes or more, are not ones a slice can carry. `same_bytes` has one length for two pointers. A `Str` form of `find_pair` cost nothing, so nothing speaks against a change either. |
| `group::load` | `map/group*.cove` | Reads a fixed 16 bytes. |
| `Allocator::allocate`, `resize`, `free`, and the three of its table (6) | `mem.cove:92` to 557 | The size of an allocation of no type. |
| `Arena::alloc`, `alloc_aligned`, `grow_top` (3) | `mem/arena.cove:219`, 266, 629 | The same. |
| `Arena::make_n<T>(n)` | `mem/arena.cove:363` | Could return `Slice<T>`. The caller knows `n`, and a struct that keeps the pointer would write `.data`. An open question, not a recommendation. |
| `Builder::spare(n)` | `string.cove:2315` | Promises `n` bytes and one more for a terminator, which its doc example uses with `strftime`. A slice of `n` would hide that byte. |
| `data()`, `data_mut()` of `List`, `SmallList`, `String` and the two builders (9) | | For C calls. `as_slice()`, `as_str()` and `list[:]` stand beside them. |
| `Args::make(argc, argv)` | `cli.cove:139` | The two parameters of C's `main`. |
| `Address::from_raw`, `raw` | `net.cove:276`, 319 | C's `sockaddr` and its size. |
| `test::run(argc, argv, cases, count)` | `test.cove:1083` | Only generated C calls it. |
| `Show::show_value(char *out, size_t size)` | `test.cove:520` | Its bodies pass both on to `snprintf`, and only `test::equal` calls it. |
| `load_packed`, `store_packed` | `math.cove:2230`, 2257 | Take `T[3][3]`, whose element is an array. A slice's element cannot be inferred from it. |

### Already right

61 functions: 36 take a slice, 8 are sort methods on one, and 17 return one. They are `heap`'s six steps, `math`'s 20 whole-array functions, `List::extend` and `SmallList::extend`, `io::poll`, `FileWriter::over`, `net::resolve`, `os::spawn`, `run` and `exec`, `Rng::shuffle`, `popcount::count`, and the containers' `as_slice`, `iter` and their kin. The methods of `Slice` itself are not counted.

## What converts and what does not

Each line was compiled with `build/release/cove`, built from `9aa418a64`.

| Call | Result |
| --- | --- |
| `f(array)`, `f(array[a:b])`, `f(list[:])`, with `f<T>(Slice<T> s)` | works, `T` inferred |
| `g(array)` and `g(const_array)`, with `g<T>(Slice<const T> s)` | works, `T` inferred without the `const` |
| `search(words, "b")`, with `search<T>(Slice<const T> s, T key)` and `Str words[3]` | works, the literal becomes a `Str` |
| `sort(const_array)` | an error that names the assignment to a `const int` in `sort` |
| `sort(p)` with a pointer | `cannot infer type parameter 'T' of 'sort'`, with no word on the missing length |
| `f(list)` | the same error; a `List` does not convert, `list[:]` does |
| `f(grid)` with `int grid[2][3]` | an error: an array type cannot be a type argument |
| `Slice<char> s = u8_array` | an error, with a note that the element types must agree |
| `Slice<const char> s = "abc"` | an error, with a note that a literal converts to `Str` |
| `Str s = char_array`, `Str s = chars[:3]` | errors |
| a `Slice` where `void *` is wanted | an error |
| `f({ p, n })` | a parse error; C has no brace list as an argument |

So the fear that a generic function cannot infer its type from an array is unfounded, for arrays of one dimension.

## Performance

### How a slice is passed

Checked in clang 20.1.2's assembly at `-O2`.

| Case | x86-64 | AArch64 |
| --- | --- | --- |
| One slice, against a pointer and a length | the same instructions | the same instructions |
| Registers for integer arguments | 6, so three slices | 8, so four slices |
| A slice that no longer fits | all 16 bytes on the stack, even with one register free | on the stack |
| `(size_t, Error)` returned | two registers | two registers |
| `(Slice<T>, Error)` returned | through memory, 24 bytes | through memory |
| `len * sizeof(T)` | one shift for a power of two, two instructions for 12 or 40 bytes | the same |
| Bytes to elements, by 12 | a multiplication and a shift | the same |

RISC-V 64 was compiled but its assembly not read.

### Measurements

All times are from a Ryzen 9 7900 under WSL2, clang 20.1.2, in the release profile (`-O2`, link-time optimization). The program was pinned to one core. Each figure is the lowest of 200 rounds in each of five runs. The columns give the range over three builds that differ only in how clang aligns functions and loops. Load average was 5.2 to 6.6 on 24 hardware threads, since other sessions were compiling.

Every row also timed a second, identical copy of the pointer version. The difference between the two copies is the noise. It was at most 2% in most rows, and larger in these:

- 5% in `format_double` and in `sort_stable_scratch` of 4 `int`s;
- 8% in the sum of two arrays of 8, and 14% in the sum of one;
- 31% in `find_pair`, where one build placed a loop badly.

A difference that does not appear in all three builds is therefore noise. Between runs of one build, the lowest time mostly varied by 1 to 20%. A few rows varied by 30 to 80%, and one by 161%, where a run met other work. The lowest of the five runs is what the tables show.

**No measurable cost:**

| Work | Pointer and length | Slice or `Str` |
| --- | --- | --- |
| `sort` of 4 `int`s | 4.87 to 5.12 ns | 4.96 to 5.14 ns |
| `sort` of 100 `int`s | 304 to 305 ns | 304 to 305 ns |
| `sort` of 4,096 `int`s | 22.7 to 22.8 µs | 22.7 to 22.8 µs |
| `sort_stable_scratch` of 4 `int`s, two slices | 2.29 to 2.30 ns | 2.29 to 2.30 ns |
| `sort_stable_scratch` of 4,096 `int`s | 26.5 to 26.7 µs | 26.6 to 26.8 µs |
| `search` in 16 `int`s | 2.27 to 2.29 ns | 2.26 to 2.27 ns |
| `search` in 4,096 `int`s | 7.93 ns | 7.93 to 7.94 ns |
| `siphash13` of 8 bytes | 5.01 to 5.03 ns | 5.01 to 5.03 ns |
| `crc32::update` of 8 bytes | 3.59 to 3.63 ns | 3.59 to 3.63 ns |
| `find_pair` in 64 bytes, two `Str` and two indices | 22.9 to 23.1 ns | 23.0 to 23.1 ns |
| `Rng::fill` of 8 bytes, through an `inline` generic | 2.01 to 2.02 ns | 2.01 to 2.02 ns |
| `File::write_bytes` of 8 bytes to `/dev/null`, the same | 6.48 to 6.54 ns | 6.48 to 6.52 ns |
| `read` of 64 bytes from `/dev/zero` | 400 to 401 ns | 401 ns |
| A call through a writer's table | 0.99 to 1.00 ns | 1.00 ns |
| Returning `(Slice, Error)` instead of `(size_t, Error)` | 1.00 to 1.01 ns | 1.00 to 1.01 ns |

The `read` and writer rows come from a separate program, one build and three runs. The functions under test were kept from being inlined unless the row says so, except the sorts and `search`, which were left to clang. The sorts are copies of `sort.cove` in which only the public functions' signatures differ, `heapsort` and `small_sort` included, which `sort` calls inside its recursion.

**A real cost:**

| Work | Pointers | Slices | Slices, lengths checked |
| --- | --- | --- | --- |
| `affine_f` of 1 matrix, four slices | 2.22 to 2.24 ns | **7.19 to 7.36 ns** | 7.38 to 7.55 ns |
| `affine_f` of 8 | 15.7 to 15.8 ns | **21.5 ns** | 21.3 to 21.7 ns |
| `affine_f` of 1,000 | 1.94 to 1.95 µs | 1.94 to 1.95 µs | 1.94 to 1.95 µs |
| `transform_f` of 1 vector, three arguments and two slices | 1.40 to 1.41 ns | **7.04 to 7.27 ns** | not measured |
| `transform_f` of 8 | 5.66 to 5.69 ns | **9.43 to 9.56 ns** | not measured |
| `format_int`, not inlined | 2.97 to 3.02 ns | not measured | 3.17 to 3.22 ns |
| `format_double`, not inlined | 15.3 to 15.4 ns | not measured | 15.7 to 15.9 ns, a difference as large as this row's noise |
| `utf8::encode` in a loop, into `bytes[at:]` | 0.85 to 0.86 ns | not measured | 0.87 to 0.88 ns |

The stack itself is not what costs 5 ns. The caller writes the slice as two 8-byte stores and copies it to its place with one 16-byte load. The likely cause is that the processor cannot forward two stores to one load, and waits. That reading rests on the assembly and on this trial: with the last slice already in a variable, the same call cost 0.6 ns more than pointers instead of 5. No hardware counter was read.

An `inline` function that takes the slices, checks their lengths and calls the pointer kernel cost 0.4 to 0.6 ns. That is the form `Mat4f::affine_all` has.

### Checks in the function's own loop

The figures above hold when the body reads `s.data[i]` or takes `data` and `len` out first. With `s[i]` in the body:

| Work | Unchecked | `s[i]` |
| --- | --- | --- |
| Sum up to `s.len`, 4,096 elements | 107 to 209 ns | 107 to 209 ns |
| `c[i] = a[i] + b[i]` up to `a.len`, 4,096 elements | 326 to 329 ns | 327 to 330 ns |
| The same, 8 elements | 2.39 to 2.41 ns | 3.58 to 4.41 ns |
| The same, 8 elements, after `b[:a.len]` and `c[:a.len]` | 2.39 to 2.41 ns | 2.58 to 2.61 ns |
| `search` in 16 `int`s | 2.26 to 2.27 ns | 2.80 to 2.82 ns |
| `search` in 4,096 `int`s | 7.93 to 7.94 ns | 11.15 ns |

- With one slice, clang removes the check and vectorizes. The sum's range is a difference between builds, the same for both forms.
- With several slices, the long loop costs nothing. The short one costs half as much again, unless the slices are cut to one length first.
- **A search must not check inside its loop: 23 to 41%.** So the bodies in group 1 keep `s.data[i]`, as they do through their pointers today.

### Aliasing

Nothing is lost. No function of `lib/std` outside the C declarations uses `restrict`. A slice in registers gives clang the same pointer as before, and the loop over three slices with `.data[i]` took the pointer loop's time.

### Debug builds

One run at `-O0`, so only a rough guide. A `sort` of 4 `int`s took 32.3 ns with pointers and 34.5 ns with a slice. `Rng::fill` of 8 bytes took 10.1 against 11.4 ns. Checked indexing in an inner loop is what hurts there: 11.5 against 39.0 ns for the sum of two arrays of 8.

## For a caller that holds only a pointer

It names the element type, in a literal or a variable:

```cove
sort::sort((Slice<int>){ p, n });

Slice<int> all = { p, n };
sort::sort(all);
```

It also has to import `Slice`. Few callers are in this position: C code being ported, a few benchmarks, and one object passed by its address. The rest hold an array, a `List`, a `Str` or a literal.

**An idea only: `p[:n]` on a pointer**, an error today, giving a `Slice` of `n` elements. It would be shorter, need no type name, and serve a single object as `(&x)[:1]`.

Its downside is that it looks exactly like the checked `x[:n]` on an array or a slice, while nobody can check `n` against a pointer. Every later `s[i]` would then trust that length. It would also work against the plan `pointer-subscript-notes`, which explains `p[a:b]` on a `List<int> *` as a mistake. With so few callers in need of it, this survey gives no reason to add it. A better error for `sort(p)`, one that says a pointer has no length, would help more. The note exists already for functions that are not generic.

## A small bug

`File::write_bytes`, `read_bytes` and `read_exact` pass their pointer straight to `fwrite` or `fread`. With null and 0, C23 7.1.4 does not allow that. `File::write(Str)` tests for an empty text for this very reason (`io.cove:1500`). glibc accepts the call, so nothing fails today. An empty `Slice` has a null `data`, so groups 2 and 3 make the case more common and should add the test.

## Order of work

1. Group 1, together with or after `std-release-checks`.
2. Group 2, with `bytes_of`. It removes the most hand-written lengths.
3. Group 3, with `room_of` if a `uint8_t` buffer should be easy.
4. Group 5, a few lines, on its own or with group 2.
5. Group 4, which adds checks and so deserves its own review.

Each group also changes `docs/std/`, `docs/api/`, and `docs/from-c/` where it shows the calls. These statements would no longer hold:

- `docs/std/slice.md`: functions of untyped bytes "keep `const void *` and a size".
- `docs/rationale/arrays-as-slices.md`: "std keeps its functions that take a pointer and a length".
- `docs/rationale/sorting.md`: the "not chosen" entry for `sort::sort` taking a `Slice`.
- `.agents/ssot/array-slices.md`: the decision "add, don't replace" of 2026-12-10.

## Open questions

| Question | Recommendation |
| --- | --- |
| Do the `Slice` methods of std::sort stay beside functions that take slices? | Yes. They are another spelling, not another kind of argument. |
| Does `File::write_bytes` go, or stay for one object? | It goes. If `write(bytes_of(…))` feels heavy for one object, let `write_bytes<T>` take a `Slice<const T>` on `File`, `Fd` and `TcpStream` instead. |
| Should `fmt::format_int` and its siblings check in every build? | Yes, in an `inline` function, so that an array pays nothing. |
| Should the simdutf functions' `out` be a slice? | Decide it in the plan that changes `from_utf16` now, so that callers change once. |
| Should `Arena::make_n` return a `Slice`? | Only if you want checked indexing by default there. It breaks 12 uses for no measured gain. |

## Not measured or verified

- AArch64 and RISC-V timings. Only AArch64's assembly was read.
- The changes themselves: the group 1 functions ran as copies, and the others as thin functions over std's own code. No std test was run against a changed std.
- `rapidhash`, `format_uint`, `format_float`, `Address::format`, `DateTime::format`, `send_to` and `receive_from` were not timed. Their shapes match functions that were.
- The simdutf bounds and their cost.
- Compile time and code size. A generic `inline` method adds a copy per element type and module.
- Counts of uses are from a text search. A call written in an unusual way could be missed.

The programs are in the session's scratchpad, `/tmp/claude-1000/s/982065166068/scratchpad/slice-survey/`, which a reboot clears.
