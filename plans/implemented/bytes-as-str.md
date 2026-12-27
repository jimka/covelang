---
depends-on: [std-slice-parameters]
---

# Bytes to Write, Send or Hash as a Str — Implementation Plan

## Overview

The functions of std that write, send or hash bytes take a `Str` where they took a pointer and a size. A string literal then brings its own length: `fd.write("ping")` in place of `fd.write_bytes("ping", 4)`. A new function in `std::string`, `bytes_of`, gives the bytes of any array as a `Str`.

| Place | Before | After |
|---|---|---|
| [io.cove:1002](../lib/std/io.cove#L1002) | `Fd::write_some(data, size)` | `Fd::write_some(Str text)` |
| [io.cove:1056](../lib/std/io.cove#L1056) | `Fd::write_bytes(data, size)` | `Fd::write(Str text)` |
| [io.cove:1619](../lib/std/io.cove#L1619) | `File::write_bytes(data, size)` | removed: `File::write(Str text)` exists |
| [net.cove:1137](../lib/std/net.cove#L1137) | `TcpStream::write_some(data, size)` | `TcpStream::write_some(Str text)` |
| [net.cove:1198](../lib/std/net.cove#L1198) | `TcpStream::write_bytes(data, size)` | `TcpStream::write(Str text)` |
| [net.cove:1387](../lib/std/net.cove#L1387) | `UdpSocket::send_to(data, size, to)` | `UdpSocket::send_to(Str bytes, Address to)` |
| [hash.cove:509](../lib/std/hash.cove#L509) | `rapidhash(data, size, seed)` | `rapidhash(Str bytes, seed)` |
| [hash.cove:941](../lib/std/hash.cove#L941) | `siphash13(data, size, key)` | `siphash13(Str bytes, key)` |
| [portable.cove:694](../lib/std/hash/crc32/portable.cove#L694), [crc32.x86_64.cove:440](../lib/std/hash/crc32.x86_64.cove#L440), [crc32.aarch64.cove:42, 76](../lib/std/hash/crc32.aarch64.cove#L42) | `crc32::update(crc, data, size)` | `crc32::update(crc, Str bytes)` |
| [string.cove:1697](../lib/std/string.cove#L1697) | `WriterFunctions::write(context, data, len)` | `WriterFunctions::write(context, Str text)` |

The change is in `lib/`, its tests, `bench/` and the documents. It rests on groups 2 and 5 of [research/std-slice-parameters.md](../research/std-slice-parameters.md).

**Budget (hard), net growth, lines added minus lines removed.** `lib/`: at most **+10** code lines (the trial: +4) and at most **+10** lines with comments and blank lines (the trial: −8). `src/`: **0**. `docs/api/` is generated and not counted. If a limit is missed, stop and report.[^trial]

Line numbers are those of `feature/std-slice-parameters` at `e60282439`. Search by name if they have moved.

---

## Architecture Decisions

### Bytes going out are a `Str`

The user approved this, with the removal of `File::write_bytes`, on 2026-12-27. The precedents are `File::write` ([io.cove:1500](../lib/std/io.cove#L1500)) and `fs::write_file(path, Str bytes)`, which already take any bytes as a `Str`. There is no alias and no deprecation period, as in plan `std-slice-parameters`.

A parameter is named `text` in the functions that write to a stream, as in `File::write`, and `bytes` in `send_to` and the hashes, as in `fs::write_file`. The names matter, since a call may name its arguments (`.text = …`).

### What a caller writes

| The caller has | Old call | New call |
|---|---|---|
| a literal | `fd.write_bytes("ping", 4)` | `fd.write("ping")` |
| a `Str` or `String` | `hash::rapidhash(s.data, s.len, 0)` | `hash::rapidhash(s, 0)` |
| an array of any type | `file.write_bytes(numbers, sizeof(numbers))` | `file.write(bytes_of(numbers))` |
| a part of an array or a list | `crc32::update(0, data, n)` | `crc32::update(0, bytes_of(data[:n]))` |
| a `char` pointer and a size | `fd.write_some(p, n)` | `fd.write_some((Str){ p, n })` |
| another pointer and a count | `hash::rapidhash(p, n, 0)` | `hash::rapidhash(bytes_of((Slice<const uint8_t>){ p, n }), 0)` |
| one object | `file.write_bytes(&taken, sizeof(taken))` | `file.write(bytes_of((Slice<const Sample>){ &taken, 1 }))` |
| nothing | `crc32::update(0, nullptr, 0)` | `crc32::update(0, (Str){})` |

`bytes_of` needs `import std::string { bytes_of };`. A part whose bound is known only at run time needs `import std::slice;`, and a written `Slice` needs `import std::slice { Slice };`.

### `bytes_of` lives in `std::string`

`bytes_of<T>(Slice<const T> items)` stands beside `view` in `lib/std/string.cove`, just before `impl AsStr for Str`. `std::string` owns `Str` and already imports `Slice`. In `std::slice` the function would make the two modules import each other.

- **Padding.** A struct's bytes include its padding, whose values C leaves open. The doc comment says so, and says to hash or compare such structs field by field. Writing them to a file is what `write_bytes` did too.
- **One object.** There is no second helper. One call in the repository passed a single object, in the doc comment that goes away.
- **`uint8_t` arrays** work like any other: an element is one byte, so the call is a cast.
- **No check.** `items.len * sizeof(T)` cannot overflow for a slice of memory that exists, since no object is larger than `SIZE_MAX` bytes. A wrong length written by hand is wrong before `bytes_of` sees it.
- **An empty slice** gives a `Str` of length 0 whose `data` may be null, which every std function that takes one accepts.

### `write` writes everything, `write_some` may not

After the change, `File`, `Fd`, `TcpStream`, `FileWriter` and `Writer` all have `write(Str)`, with one meaning: every byte is written, or the call fails. `write_some`, on `Fd` and `TcpStream`, makes one system call and returns how many bytes it took. This follows rule 7, "Same name, same meaning", in [.agents/ssot/paths-and-files.md](../.agents/ssot/paths-and-files.md).

| | `write` | `write_some` |
|---|---|---|
| Result | `Error`, may be dropped | `(size_t, Error)`, must be used |
| Takes fewer bytes than given | no: it repeats with the rest | yes: the caller keeps `text[n:]` |
| `EAGAIN` on a non-blocking descriptor | says nothing of how many bytes went | nothing went |

`TcpStream::write` still hides the promoted `Fd::write`, so that it sends with `MSG_NOSIGNAL`.

### Errors stay the same, and one small bug ends

`File::write` returns what `write_bytes` returned: errno's `Error` when `fwrite` takes fewer bytes than given, else success.

The one difference is empty input. `write_bytes(nullptr, 0)` passed null to `fwrite`, which C23 7.1.4 does not allow. `File::write` tests the length first, so the bug ends with the function. `File::read_bytes` and `File::read_exact` pass a null pointer to `fread` in the same way. They belong to the report's group 3 and stay as they are.

### The hashes compute the same values

Seeds, keys and results do not change, and the published vectors in `hash_test.cove` and `crc32_test.cove` keep their expected values. The internal functions keep a pointer and a size: `_rapidhash_long`, `siphash_rounds`, `_fold_long`, `fold_128`, `fold_256`, `fold_512` and `finish`. The maps hash a `Str` key through `impl Hash for Str`, which calls none of the changed functions.

### `std::hash::crc32` now imports `std::string`

`crc32::update`'s signature names `Str`, so a program that only checksums now also compiles `std::string`. This replaces a plan choice of `std-hash`. The linked release program keeps its size, and a clean build takes under 0.1 s longer.[^crc-only] Three documents say the opposite today and change (`## Documentation Impact`).

### No measurable cost

Built in release, the machine code of hashing, `crc32`'s folds, `FileWriter::write`, `Writer::write`, `Builder`'s writer and `Map::get` is the same, instruction for instruction. Three functions differ:

- `crc32::portable::update` is 16 instructions shorter, and takes the same time.
- `Fd::write` is 6 longer, for the bounds check of `text[n:]`, beside a system call of about 400 ns.
- `File::write` tests for an empty text, which `write_bytes` did not: about 0.3 ns of 8, up to 0.4 in one build.[^timing]

### What the old calls report

No compiler change is part of this plan. Every old call is an error; none changes its meaning in silence, since each loses a parameter.

| Old call | What the user sees |
|---|---|
| `file.write_bytes("ping", 4)` | `'struct _IO_FILE' has no member named 'write_bytes'`, with the note `did you mean 'write_byte'?` |
| `fd.write_bytes("ping", 4)` | `'struct Fd' has no member named 'write_bytes'` |
| `fd.write_some(p, n)` | `'write_some' takes 1 argument, but 2 were given`, and that a `const char *` does not convert to `Str` |
| `crc32::update(crc, "abc", 3)` | `'crc32::update' takes 2 arguments, but 3 were given` |
| `hash::rapidhash(p, n, seed)` | `'hash::rapidhash' takes 2 arguments, but 3 were given`, and the conversion |
| `udp.send_to("hi", 2, to)` | `'send_to' takes 2 arguments, but 3 were given`, and that `int` does not convert to `Address` |
| a table entry with the old parameters | an error of the C compiler; with plan `wrong-pointer-type-error`, an error of Cove at the entry |

Two notes can mislead. `write_byte` writes one byte and is no replacement. For a `char` pointer, Cove suggests `to_str()`, which finds the length with `strlen`; for bytes that may hold a null byte, `(Str){ p, n }` is right. The guide of `std::io` says both.

---

## Public API

```cove
// std::string
inline Str bytes_of<T>(Slice<const T> items);

struct WriterFunctions {
    Error (*write)(void *context, Str text);
}

// std::io, impl Fd
(size_t, Error) write_some(Str text) const;
[[discardable]] Error write(Str text) const;

// std::net, impl TcpStream
(size_t, Error) write_some(Str text) const;
[[discardable]] Error write(Str text) const;

// std::net, impl UdpSocket
[[discardable]] Error send_to(Str bytes, Address to) const;

// std::hash
inline uint64_t rapidhash(Str bytes, uint64_t seed);
uint64_t siphash13(Str bytes, SipKey key);

// std::hash::crc32 and std::hash::crc32::portable
uint32_t update(uint32_t crc, Str bytes);
```

---

## Implementation

`bytes_of`, with its doc comment:

```cove
/**
 * The bytes of an array's or a slice's elements as they lie in memory, viewed as a `Str`: what a function that writes,
 * sends or hashes bytes takes. Nothing is copied, so the view is valid as long as the elements are.
 *
 * The bytes follow the target's byte order. Those of a struct include its padding, whose values C leaves open, so two
 * equal structs may give different bytes: hash or compare such structs field by field.
 *
 * Type parameters:
 * - `T`: an element.
 *
 * Parameters:
 * - `items`: the elements; one object `x` is `(Slice<const T>){ &x, 1 }`.
 *
 * Returns:
 * - `Str`: the `items.len * sizeof(T)` bytes at `items.data`, whose `data` is null when that of `items` is.
 *
 * Cost:
 * A multiply by the element's size, a constant.
 *
 * Example:
 * ```cove
 * import std::io;
 * import std::libc::assert;
 * import std::string { bytes_of };
 *
 * io::File *file, io::Error e = io::temp_file();
 * assert(!e.failed());
 * defer (void)file.close();    // which removes it
 *
 * int scores[] = { 3, 5, 8 };
 * file.write(bytes_of(scores));    // 12 bytes, in this machine's byte order
 *
 * file.rewind();
 * int back[3];
 * e = file.read_exact(back, sizeof(back));
 * assert(!e.failed());
 * assert(back[0] == 3 && back[2] == 8);
 * ```
 */
inline Str bytes_of<T>(Slice<const T> items) {
    return (Str){ (const char *)items.data, items.len * sizeof(T) };
}
```

The loop of `Fd::write` and of `TcpStream::write`:

```cove
while (text.len != 0) {
    size_t n, Error e = self.write_some(text);

    // … the two failures as today …

    text = text[n:];
}
```

The start of `rapidhash`, of `portable::update` and of the first `update` in `crc32.aarch64.cove`. The rest of each body stays, since it uses `p` and `size`:

```cove
const unsigned char *p = (const unsigned char *)bytes.data;
size_t size = bytes.len;
```

In `rapidhash`, `size` comes first and `p` stays after the long path. In `crc32.x86_64.cove`, `update` starts with the same two lines and a blank one, passes `p, size` to the folds and `bytes` to `portable::update`. `finish` ends with `portable::update(…, (Str){ (const char *)p, size })`.

---

## Ordered Implementation Steps

Run only the targeted checks named here. Each of steps 1 to 3 ends with `make PROFILE=release api-docs` and its own commit, `docs/api/` included. Start with `make PROFILE=release`.

1. **`bytes_of`** (first commit). Add it to `lib/std/string.cove` with the text above. Add the test of `## Expected Behaviour` at the end of `tests/std/source/string_test.cove`. That file holds its own line numbers as text, so add `bytes_of` to an import line that is there and add no line above the last test.
2. **Bytes as a `Str`** (second commit).
    1. **`lib/std/io.cove`.** Change `Fd::write_some`. Change `Fd::write_bytes` to `Fd::write`. Delete `File::write_bytes` with its doc comment. In the doc comments:
        - the parameters become "`text`: the bytes, which need not be text; an empty `Str` makes no call", and "for `size` 0" becomes "for an empty `Str`" (also in `Cost:`);
        - the examples lose their lengths;
        - in the example of `write_some`, `io::Str left = bytes_of(block);` and `left = left[n:];` replace `sent`;
        - the examples of `Fd::write` (`row`) and `temp_file` (`numbers`) use `bytes_of`.
    2. **`lib/std/net.cove`.** The same for `TcpStream`; `send_to` takes `Str bytes`. The comment of `struct TcpStream` names `write` for `write_bytes`.
    3. **`lib/std/fs.cove`.** `write_file` calls `fd.write(bytes)`; five examples change.
    4. **`lib/std/hash.cove`, `lib/std/hash/crc32.cove`, `crc32/portable.cove`, `crc32.x86_64.cove`, `crc32.aarch64.cove`.** Change the functions as `## Implementation` shows, and their examples. `portable.cove` and both target files import `std::string { Str }`. In `crc32.aarch64.cove`, `import std::libc::string;` becomes `import std::libc::string as cstring;`, as `net.cove` has it, since `std::string` binds the same name. The doc comments describe `bytes` where they describe `data` and `size`, and "O(n) in `size`" becomes "O(n) in the length" for the three `update` functions that say it. "zlib's `crc32(crc, data, size)`" becomes "as zlib's `crc32` does".
    5. **Callers in tests and `bench/`**, as `## Files to Create / Modify / Delete` lists them. `fill_bytes` in `hash_test.cove` and `crc32_test.cove` returns `const char *`, so its callers write `(Str){ b, n }`. `crc32_test.cove` imports `std::slice` and passes `bytes_of(data[offset:offset + n])`. `bench/compare/source/hash_test.cove` gets a `static inline Str bytes_in(const Inputs *in, size_t size)`.
    6. The code blocks of `docs/std/hash.md` and `docs/std/net.md` that `make test` compiles change in this commit too.
    7. Check: `git grep -nE 'write_bytes' lib tests bench` finds nothing.
3. **The writer's table** (third commit). In `lib/std/string.cove`: the member, its doc comment and example (`count_write(void *context, Str text)`), `Writer::write` (passes `text`), `Writer::write_byte` (passes `(Str){ &c, 1 }`) and `builder_write` (calls `b.append(text)`). In `lib/std/io.cove`: `file_write` returns `w.write(text)`. "A writer's function, in C's convention for the bytes." becomes "A writer's function, which a program writes for a sink of its own."
4. **Documents**, as `## Documentation Impact` lists them. Fourth commit.
5. **`.agents/ssot/`**, as listed there. Fifth commit.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `lib/std/string.cove`, `lib/std/io.cove`, `lib/std/net.cove`, `lib/std/fs.cove`, `lib/std/hash.cove` |
| Modify | `lib/std/hash/crc32.cove`, `lib/std/hash/crc32.x86_64.cove`, `lib/std/hash/crc32.aarch64.cove`, `lib/std/hash/crc32/portable.cove` |
| Modify | `tests/std/source/`: `string_test.cove`, `io_test.cove`, `fs_test.cove`, `net_test.cove`, `hash_test.cove`, `hash/crc32_test.cove` |
| Modify | `tests/run/std_io/main.cove`, `tests/diagnostics/std_io_must_use/main.cove`, `tests/project/test_transparent_unions.sh`, `bench/compare/source/hash_test.cove` |
| Regenerate | `docs/api/` |
| Modify | the documents and `.agents/ssot/` files of `## Documentation Impact` |

118 calls change: 43 in `lib/` (nearly all in doc examples), 54 in `tests/`, 4 in `bench/`, and 17 calls or mentions in `docs/`. Two functions implement the table in `lib/`, one in a doc example and one in a guide. No test mocks one of these functions.

---

## Expected Behaviour

All rows are unit tests, but the last.

| Case | Expected |
|---|---|
| `bytes_of` of `const uint8_t raw[] = { 1, 2, 3 }` | equals `"\1\2\3"`, and `data` is the array's address |
| `bytes_of` of an `int` array of 3, of its part `[1:]`, and of a `List<int>` as `list[:]` | lengths 12, 8 and `4 * list.len()` |
| `bytes_of((Slice<const long>){ &one, 1 })` | `sizeof(long)` bytes, equal to those `memcpy` gives |
| `bytes_of((Slice<const int>){})` | length 0, `data` null |
| `file.write((Str){})` | success, nothing written (a test exists) |
| `(io::Fd){}.write((Str){})`, `(io::Fd){}.write_some((Str){})` | success, as no call is made; new |
| `(io::Fd){}.write("x")` | `EBADF` |
| `write_some(bytes_of(block))` of 128 KiB to a non-blocking pipe | fewer bytes than given, then `EAGAIN` from `write_some` and `write` |
| `rapidhash`, `siphash13`, `crc32::update` on every length tested today, and on `(Str){}` | the same values as today |
| `crc32::update(crc32::update(0, a), b)` | the CRC-32 of `a` followed by `b` |
| a program's own `WriterFunctions` | its function gets the same bytes, also from `write_byte` |
| by hand: the old calls of the table above | the errors shown there |

---

## Verification

1. After steps 1 to 3: `make test ONLY='std* api* fmt/std run/std_io diagnostics/std_io_must_use gaps/std-io project/test_std_io project/test_transparent_unions project/test_vscode'`. `std*` includes the runs for wider instruction sets, AArch64 and RISC-V 64, which this change needs, as it edits target files. The lines `api*` must be `ok`, not `SKIP`; if they are `SKIP`, run `make simdutf` first.
2. After step 4: `make test ONLY='docs/* site tools'`.
3. `git grep -nE 'write_bytes' -- lib tests bench docs README.md editors` finds nothing.
4. `make bench-compare` need not run. In `bench/compare`, `cove check --root source source/hash_test.cove`, with the cove just built, reports nothing about `rapidhash`, `siphash13` or `update`.
5. The size of `lib/` against the budget: `git diff --numstat <base> -- lib` for all lines. For code lines, count the added and removed lines that are neither blank nor part of a comment.

---

## Documentation Impact

| File | Change |
|---|---|
| `docs/std/hash.md` | the example's calls lose their lengths (41, 43, 58, 135). Line 76: "The bytes may be an empty `Str`, whose `data` may be null, in all three byte functions." Line 77: `crc32::update(crc32::update(0, a), b)`; the CRC comes first, as in zlib, and the seed or key last, as in the references, with a `Str` for the pointer and the size. The item on what `std::hash::crc32` holds: it holds `std::string`'s C files too. Add how to hash an array: `bytes_of(values)`, and that a struct's padding makes its hash vary |
| `docs/std/io.md` | the table and text of `Fd` (232 to 250): `fd.write_some(text)`, `fd.write(text)`; the three methods that `File` has too keep its rules. Add a paragraph on bytes: a literal or a `Str` as it is, `bytes_of(numbers)`, and `(Str){ p, n }` for a pointer, not `to_str()`, which stops at a null byte |
| `docs/std/net.md` | 56 (example), 189, 196, 197, 204 to 206, 217, 237, 238: `write` for `write_bytes`, `write_some(text)`, `send_to(bytes, to)` |
| `docs/std/string.md` | `bytes_of` beside `view`; `counting_write(void *context, Str text)` with `c.bytes += text.len` (261); "takes C's pointer and length, so it needs no Cove type but `Error`" (269 to 271) becomes "takes the bytes as a `Str`, as `Writer`'s methods do" |
| `docs/std/slice.md:113` | functions that take untyped bytes take a `Str`, which `bytes_of(slice)` gives; `std::io`'s reads keep `void *` and a size |
| `docs/std/README.md:116` | "bytes stay `const void *` and a size" → "bytes to write, send or hash are a `Str`, from `bytes_of` for an array; a buffer to read into stays `void *` and a size" |
| `docs/from-c/text-memory-and-containers.md:66` | `crc32::update(0, bytes_of(buf))`, `hash::rapidhash(bytes_of(buf), 0)`; `(Str){ p, n }` for a `char` pointer |
| `docs/from-c/files-processes-and-networking.md:19` | add `fwrite(a, sizeof a[0], n, f)` → `f.write(bytes_of(a[:n]))` |
| `docs/tour/memory-containers-and-algorithms.md:12` | `hash::rapidhash(bytes, seed)`, `crc32::update(crc, bytes)` |
| `docs/rationale/networking.md:53, 54, 73` | `write` for `write_bytes` |
| `docs/rationale/hashing-and-checksums.md:28` | drop "A program that only checksums holds no `std::string`." |
| `docs/rationale/strings-and-text.md` | a paragraph: why outgoing bytes are a `Str` and not a `Slice<const char>` (a literal converts to `Str` only), what `bytes_of` does, and its cost, none |

The spec, the book, `docs/conventions/`, the README, `ROADMAP.md`'s history and `editors/` name none of the old forms as current and need no change. `research/` stays as written.

**`.agents/ssot/`:**

- `array-slices.md`, Decisions: "Bytes to write, send or hash are a `Str` (user decision, 2026-12-27, answering `research/std-slice-parameters.md`'s groups 2 and 5): the functions of the table in plan `bytes-as-str` take a `Str`, `WriterFunctions::write` too, `bytes_of` gives an array's bytes, and `File::write_bytes` is removed." In the plan choice of `std-slice-apis` on which functions get a slice version, add that outgoing bytes and the writer's table take a `Str` since then.
- `array-slices.md`, Plan choices, "From plan `bytes-as-str`, not the user's and open to change": `write` as the name on `Fd` and `TcpStream`; `bytes_of` in `std::string`, unchecked, with no helper for one object; the parameter names; internal kernels keep a pointer and a size; no alias.
- `std-io.md:15, 19`, `std-net.md:23, 25, 34`, `paths-and-files.md:45`: `write` for `write_bytes`. `writers.md:11`: `write(context, text)`.
- `hashing.md:17`: `crc32::update(crc, bytes)`; `std::hash::crc32` imports `std::string` for `Str` since plan `bytes-as-str`.

---

## Potential Challenges

- **`fill_bytes` in two test files returns `unsigned char`.** Change its return type and all callers together.
- **`crc32.aarch64.cove` is not compiled on x86-64.** Only the `std-aarch64…` runs test it; they need QEMU and the cross headers.
- **Two plans touch the same paragraphs.** The change of std::sort's functions edits `docs/std/README.md`, `docs/std/slice.md:113`, `docs/rationale/arrays-as-slices.md` and `array-slices.md` too. Whichever comes second keeps both changes.
- **Plan `wrong-pointer-type-error`** makes a `const char *` where a `const unsigned char *` is wanted an error. The casts of `## Implementation` are written for that; do not leave them out.

---

## Critical Files

- [lib/std/io.cove:1500](../lib/std/io.cove#L1500), `File::write`: the precedent.
- [docs/spec/7-7-string-literals-as-str.md](../docs/spec/7-7-string-literals-as-str.md): what converts to a `Str`.
- [docs/spec/7-14-arrays-as-slices.md](../docs/spec/7-14-arrays-as-slices.md): what converts to a slice.
- [docs/conventions/doc-comments.md](../docs/conventions/doc-comments.md): the layout of doc comments, which `make test` checks.
- [plans/implemented/std-slice-parameters.md](implemented/std-slice-parameters.md): the plan before this one.

---

## Non-Goals

- **Reading into a buffer** (`read_bytes`, `read_some`, `read_exact`, `receive_from`, `fill`, `fill_entropy`), the report's group 3, with its null pointer to `fread`.
- **`FileWriter::write_out` and the hashes' internal functions**, which keep a pointer and a size.
- **A helper for one object**, and `write_line` on `Fd` or `TcpStream`.
- **Better notes for the old calls.** That is a change of the compiler.

---

## Notes

[^trial]: Every change of steps 1 to 3 was made in a worktree of `e60282439` and discarded. `lib/`: 178 lines added, 186 removed; of code, 56 added, 52 removed. These passed on it: std's 846 tests in debug on x86-64, in release with x86-64-v4 and with run-time selection off, and in three AArch64 runs under QEMU; the doc examples of the whole library; `fmt/std`, `api-docs`, `test_vscode`, `test_std_io`, `test_transparent_unions`, and `docs/std/`'s programs. RISC-V 64, UBSan and ThreadSanitizer were not run. The compiler of plan `wrong-pointer-type-error` accepts the changed `lib/` and tests too. `bench/` was edited but not compiled. The documents of step 4 were not written.

[^crc-only]: A program that calls `crc32::update` once and prints with C's `printf`, built from nothing three times in each form. Release: 0.40 to 0.51 s before, 0.49 to 0.58 s after. Debug: 0.43 and 0.44 s before, 0.52 s after, without the first run of each. `size` gave the same 14,815 bytes of code for both release programs. The load average was about 11 on 24 threads, so the times are rough.

[^timing]: One program against each `lib/`, release profile (`-O2`, link-time optimization), clang 20, Ryzen 9 7900 under WSL2. Each function was kept out of line, and `objdump`'s output was compared with addresses removed. For the times, the program was pinned to one core, and each figure is the lowest of 400 rounds in each of 5 runs, for four builds that differ in how clang aligns functions and loops. The load average was 10.6 to 11.5 on 24 threads. Each cell is the range over the three builds with an alignment given:

    | Work | Before | After |
    |---|---|---|
    | `rapidhash`, 8 bytes | 2.20 to 2.21 ns | 2.20 to 2.23 ns |
    | `rapidhash`, 64 bytes | 3.94 to 3.95 | 3.93 to 3.95 |
    | `siphash13`, 8 bytes | 5.73 to 5.74 | 5.72 to 5.74 |
    | `crc32::update`, 8 bytes | 3.52 to 3.75 | 3.52 to 3.53 |
    | `crc32::update`, 64 bytes | 5.94 to 6.12 | 5.91 to 5.94 |
    | `File::write_bytes`, then `File::write`, 8 bytes to `/dev/null` | 8.37 to 8.62 | 8.61 to 8.63 |
    | `Fd::write_bytes`, then `Fd::write`, the same | 435 to 439 | 437 to 438 |
    | `FileWriter::write`, 8 bytes | 3.75 to 3.96 | 3.75 to 3.97 |
    | a file's `Writer`, 8 bytes | 4.62 to 4.66 | 4.62 to 4.66 |
    | a builder's `Writer`, 8 bytes | 4.85 to 4.88 | 4.85 to 4.86 |
    | `Map<Str, int>::get`, a hit of 8 bytes | 4.99 to 5.22 | 5.00 to 5.20 |

    In the fourth build, with clang's default alignment, some rows were up to 0.65 ns slower after the change, `Writer::write` most (3.68 against 4.31 ns). Its instructions are the same in both programs, and the difference is gone in the other three builds, so it comes from where the code lies. Single runs were up to 86% slower than the lowest, when they met other work.

---

## Implementation Notes

- **Tests of `write`'s loop were added.** No test made `write` go round its loop a second time and checked the bytes, and the loop's step changed to `text = text[n:]`. `fd_write_goes_on_with_the_rest` in `io_test.cove` and `stream_write_goes_on_with_the_rest` in `net_test.cove` have a signal end the call after part of the bytes, and compare what arrives. `an_empty_send_is_an_empty_datagram` tests what `send_to`'s doc comment now says of an empty `Str`. The audit found that its first form failed under QEMU, whose user mode refuses a null pointer with length 0; the test now asks C's `sendto` first, and `.agents/ssot/std-net.md` records the difference.
- **Four comments on export lines changed.** Those of `hash.cove`, `crc32/portable.cove` and the two target files said that `size_t` is the type of a parameter, which no longer holds. What they export is unchanged.
- **One more line of the ssot** named `write_bytes`, in `paths-and-files.md`'s plan choices of `std-path-and-fs`, and was changed with the others.
- **One more line of `docs/std/string.md`** (234) gave the writer's function its old signature, which `## Documentation Impact` does not list. The final review found it.
- **The check of `bench/`** in `## Verification` step 4 does not work on one file, as `[[bench]]` needs a project's test build. A copy of `bench/compare` without the two test files that need `cglm` and `simdutf` passed `cove check --tests`.
