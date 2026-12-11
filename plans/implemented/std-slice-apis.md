---
depends-on: [language-slices-subslicing]
---

# Slice Versions Beside std's Pointer-and-Length APIs — Implementation Plan

## Overview

With plans [language-slices](language-slices.md) and [language-slices-subslicing](language-slices-subslicing.md), an array converts to a `Slice` where one is the target, `Slice<T>` converts to `Slice<const T>`, and `x[a:b]` gives a sub-slice. This plan reviews std's public functions that take a pointer and a length. Where the pointer is a typed array the caller owns, it adds a version that takes one `Slice` beside the existing function, which stays as it is. A caller can then pass an array, a sub-slice or a container's slice as one value, and cannot pass a length that does not match its pointer.

```cove
int a[] = { 5, 3, 8, 1 };
sort::sort<int>(a, 4);                         // unchanged
a[:].sort_with(by_age);                        // new: std::sort's method beside sort::sort_with
Str got, io::Error e = f.read_line_slice(line);   // new, beside f.read_line(line, sizeof line)
```

Eleven versions are added, in four modules:

- five methods on `Slice` in `std::sort`, beside the four it already has;
- `File::read_line_slice`, `FileWriter::over` and `Builder::over_slice`;
- three functions in `std::text::simdutf`.

Each is a one-line `inline` forwarder to the existing function. Every pair the review keeps has its reason (`### The review`). Nothing that compiles today changes, and there is no change in `src/`.

**Budget (hard): at most 70 added lines in `lib/std`, at most 40 of them code,** by the formulas in `## Verification`; no line is removed. A prototype of this plan, on top of the two earlier plans' prototypes, came to 58 added lines, 30 of them code.[^prototype] Tests add about 80 lines and documents about 40. If the implementation passes a limit, stop and report.

---

## Decisions Made by the User

1. The slice feature lands with a review of std's pointer-and-length APIs, for where taking a slice gives std an edge or cleans up code (2026-12-10, on `research/language-slices.md`, [.agents/ssot/array-slices.md](../.agents/ssot/array-slices.md)).
2. **Add, don't replace** (2026-12-10, answering this plan's first draft): every existing pointer-and-length function stays as it is. The slice versions are added beside them, under new names, or as methods where one already fits, such as std::sort's `s.sort()` and `s.search(k)` on `Slice`. The names follow the project's naming convention. Nothing that compiles today breaks. The rationale's "not chosen" entry for `sort::sort` taking a `Slice` stays.
3. **`FileWriter::over`** (2026-12-10, answering this plan's second draft): `FileWriter::make`'s slice version is named `over`, an exception to the `_slice` rule, since `make_slice` reads as if it made a slice.
4. Standing rules: a hard budget and the simplest design; the std pages and the rationale updated in the same change; no rows added to `docs/performance.md`.

---

## Architecture Decisions

### Which pairs get a slice version

A public std function gets a slice version when its pointer and length are a **typed array the caller owns**. A pair gets none when it is one of these:

- **Bytes of any object** (`const void *`, `void *`): a slice of `void` does not exist, and a `Slice<const unsigned char>` would need a cast at every call that hashes or writes a struct.
- **The size of an allocation** in bytes, not a count of elements.
- **A table entry** (a function pointer field) or **a trait method** that programs implement: only std calls them.
- **A call that generated C makes**, or **an internal kernel** of a leaf module that std's own files call with a pointer they already hold.

### The review

Every public pair in `lib/std` on `main` at ec27e642:

| Function | Pair | Outcome | Reason |
| --- | --- | --- | --- |
| `sort::sort`, `sort::search`, `sort::sort_stable`, `sort::sort_stable_with` | `T *data, size_t n` | the existing `s.sort()`, `s.search(key)`, `s.sort_stable(alloc)`, `s.sort_stable_with(alloc, compare)` | typed array, already covered |
| `sort::sort_with`, `sort::search_with`, `sort::heapsort`, `sort::small_sort` | `T *data, size_t n` | adds `s.sort_with(compare)`, `s.search_with<K>(key, compare)`, `s.heapsort(compare)`, `s.small_sort(compare)` | typed array |
| `sort::sort_stable_scratch` | `T *data, size_t n, T *scratch, size_t scratch_n` | adds `s.sort_stable_scratch(scratch, compare)`, `scratch` a `Slice<T>` | two typed arrays |
| `io::File::read_line` | `char *buffer, size_t size` | adds `read_line_slice(Slice<char> buffer)` | the caller's array |
| `io::FileWriter::make` | `char *buffer, size_t size` | adds `FileWriter::over(file, Slice<char> buffer)` | the caller's array |
| `string::Builder::over` | `char *buffer, size_t size` | adds `Builder::over_slice(Slice<char> buffer, alloc)` | the caller's array |
| `simdutf::from_utf16_length`, `from_utf16` | `const uint16_t *units, size_t n` | adds `from_utf16_length_slice(units)`, `from_utf16_slice(units, out)`, `units` a `Slice<const uint16_t>` | typed array |
| `simdutf::from_utf32` | `const uint32_t *units, size_t n` | adds `from_utf32_slice(units, out)`, `units` a `Slice<const uint32_t>` | typed array |
| `hash::rapidhash`, `hash::siphash13`, `crc32::update` | `const void *data, size_t size` | none | bytes of any object |
| `io::File::write_bytes`, `read_bytes`, `read_exact` | `const void *` or `void *`, `size_t size` | none | bytes of any object |
| `Allocator::resize`, `Allocator::free`, `Arena::grow_top` | `void *p, size_t size` | none | the size of an allocation |
| `Allocator`'s `allocate`, `resize` and `free` fields; `string::Writer`'s `write` field | pointer and size | none | table entries |
| `test::Show::show_value` | `char *out, size_t size` | none | a trait method programs implement |
| `test::run` | `const Case *cases, size_t count` | none | the C that `cove test` generates calls it |
| `find_pair`, `rfind_pair`, `find_any`, `rare_pair`, `same_bytes` and `memrchr` of `string::search` and `search::portable` | `const char *`, `size_t` | none | internal kernels of a leaf module; `Str` is their public face |
| the `out` of `simdutf::to_utf16`, `to_utf32`, `to_base64` and `from_base64` | `char *` or `uint16_t *` alone | none | an output whose room the matching `_length` function gives; no length is passed |

`Map::insert`'s `size_t size, size_t align` and the `_` functions of `std::list`, `std::deque` and `std::ordered` are not pairs of a pointer and its length.

### How the names are chosen

The naming convention (snake_case for functions and methods) leaves the choice of words open, so the names follow two rules taken from std's own precedents:

1. **A method on `Slice`, named as the function, where the slice is what the function works on** and its module already gives `Slice` methods: std::sort's `impl Slice<T>` has `sort`, `search`, `sort_stable` and `sort_stable_with`, each named as the function it calls. The five new methods follow them. An array reaches them through `x[:]`, since a receiver does not convert: `a[:].heapsort(sort::less<int>)`.
2. **Otherwise, the existing name with `_slice` appended**, naming the type the version takes in place of the pointer and length. The precedents are a suffix naming what a twin takes (`Arena::copy_str` takes a `Str`) and suffixes naming what a twin differs in (`at` and `at_mut`, `as_slice` and `as_slice_mut`, [.agents/ssot/element-access.md](../.agents/ssot/element-access.md)). The new names are `read_line_slice`, `FileWriter::over`, `Builder::over_slice`, `from_utf16_length_slice`, `from_utf16_slice` and `from_utf32_slice`.

Rule 2 is one rule for every module, so a reader who knows one version can guess the others. It has one exception, the user's: `FileWriter::make`'s version is `FileWriter::over`, as `make_slice` would read as making a slice, and `over` says what it is, a writer over the caller's buffer, as `Builder::over`'s documentation does.

### Each version forwards

Each version is `inline`, and its body calls the existing function with `s.data, s.len`, or the scratch's two fields as well. The existing functions and their doc comments are unchanged. A new version's doc comment names the function it forwards to and the rule it adds ("the caller's array `buffer`, its length the size"). `std::io`, `std::string` and `std::text::simdutf` import `std::slice { Slice }`. None of them passes `Slice` on: a caller converts an array, or names `Slice` through its own import.

---

## Public API

```cove
// std::sort, in its existing `impl<T> Slice<T>`
inline void sort_with(inline int (*compare)(const T *, const T *)) const;
inline (size_t, bool) search_with<K>(K key, inline int (*compare)(const T *, const K *)) const;
inline void sort_stable_scratch(Slice<T> scratch, inline int (*compare)(const T *, const T *)) const;
inline void heapsort(inline int (*compare)(const T *, const T *)) const;
inline void small_sort(inline int (*compare)(const T *, const T *)) const;

// std::io
impl File { inline (Str, Error) read_line_slice(Slice<char> buffer); }
impl FileWriter { static inline Self over(File *file, Slice<char> buffer); }

// std::string
impl Builder { static inline Self over_slice(Slice<char> buffer, const Allocator *alloc); }

// std::text::simdutf
inline size_t from_utf16_length_slice(Slice<const uint16_t> units);
inline (Utf8, Error) from_utf16_slice(Slice<const uint16_t> units, char *out);
inline (Utf8, Error) from_utf32_slice(Slice<const uint32_t> units, char *out);
```

---

## Internal Structure

The prototype's code, which the implementation copies. In [lib/std/sort.cove](../lib/std/sort.cove), after `sort_stable_with` in `impl<T> Slice<T>`:

```cove
    /** Sorts the elements ascending by `compare`, as `sort::sort_with` does. */
    inline void sort_with(inline int (*compare)(const T *, const T *)) const {
        sort_with<T>(self.data, self.len, compare);
    }

    /**
     * `sort::search_with` on the elements, which must be sorted by `compare`: the first index it does not order before
     * `key`, and a match.
     */
    inline (size_t, bool) search_with<K>(K key, inline int (*compare)(const T *, const K *)) const {
        return search_with<T, K>(self.data, self.len, key, compare);
    }

    /**
     * Sorts as `sort::sort_stable_scratch` does, through the caller's `scratch`, of at least `len - len / 2` and
     * `STABLE_SCRATCH` elements.
     */
    inline void sort_stable_scratch(Slice<T> scratch, inline int (*compare)(const T *, const T *)) const {
        sort_stable_scratch<T>(self.data, self.len, scratch.data, scratch.len, compare);
    }

    /** Sorts the elements ascending by `compare` in O(n log n) comparisons in every case, as `sort::heapsort` does. */
    inline void heapsort(inline int (*compare)(const T *, const T *)) const {
        heapsort<T>(self.data, self.len, compare);
    }

    /** Sorts the elements ascending by `compare` by `sort::small_sort`'s networks and insertion, for short slices. */
    inline void small_sort(inline int (*compare)(const T *, const T *)) const {
        small_sort<T>(self.data, self.len, compare);
    }
```

In [lib/std/io.cove](../lib/std/io.cove), after `FileWriter::make` and after `File::read_line`:

```cove
    /** `make` behind the caller's array `buffer`, its length the size: `FileWriter::over(file, buffer)`. */
    static inline Self over(File *file, Slice<char> buffer) { return Self::make(file, buffer.data, buffer.len); }

    /** `read_line` into the caller's array `buffer`, its length the size: `f.read_line_slice(line)`. */
    inline (Str, Error) read_line_slice(Slice<char> buffer) { return self.read_line(buffer.data, buffer.len); }
```

In [lib/std/string.cove](../lib/std/string.cove), after `Builder::over`:

```cove
    /** `over` the caller's array `buffer`, its length the size: `Builder::over_slice(local, alloc)`. */
    static inline Self over_slice(Slice<char> buffer, const Allocator *alloc) {
        return Self::over(buffer.data, buffer.len, alloc);
    }
```

In [lib/std/text/simdutf.cove](../lib/std/text/simdutf.cove), after `from_utf32`:

```cove
/** `from_utf16_length` of the code units `units`. */
inline size_t from_utf16_length_slice(Slice<const uint16_t> units) { return from_utf16_length(units.data, units.len); }

/** `from_utf16` of the code units `units`. */
inline (Utf8, Error) from_utf16_slice(Slice<const uint16_t> units, char *out) {
    return from_utf16(units.data, units.len, out);
}

/** `from_utf32` of the code points `units`. */
inline (Utf8, Error) from_utf32_slice(Slice<const uint32_t> units, char *out) {
    return from_utf32(units.data, units.len, out);
}
```

---

## Ordered Implementation Steps

1. **std::sort.** Add the five methods. Check: `cove check --tests` in `tests/std` passes.
2. **std::io and std::string.** Add `over`, `read_line_slice` and `over_slice`, and `import std::slice { Slice };` in both modules.
3. **simdutf.** Add the three functions and the import.
4. **Tests.** `## Expected Behaviour`.
5. **Documents.** `## Documentation Impact`.
6. **Measure.** `## Verification`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/sort.cove`, `lib/std/io.cove`, `lib/std/string.cove`, `lib/std/text/simdutf.cove` |
| Modify | `tests/std/source/sort_test.cove`, `tests/std/source/io_test.cove`, `tests/std/source/string_test.cove`, `tests/simdutf/source/simdutf_test.cove` |
| Modify | `docs/std/sort.md`, `docs/std/io.md`, `docs/std/string.md`, `docs/std/text.md`, `docs/std/slice.md`, `docs/from-c.md`, `docs/rationale.md` |
| Modify | `.agents/ssot/array-slices.md`, `sorting.md`, `slices.md`, `std-io.md`, `writers.md`, `std-simdutf.md` |

---

## Expected Behaviour

Every existing test passes unchanged. New tests, with the values the prototype printed:

- `tests/std/source/sort_test.cove`, `slice_methods_sort_an_array`: `int a[] = { 5, 3, 8, 1, 9, 2 };` then `a[:].sort_with(descending)` gives `{ 9, 8, 5, 3, 2, 1 }`, `a[2:].heapsort(sort::less<int>)` then `{ 9, 8, 1, 2, 3, 5 }`, and `a[:3].small_sort(sort::less<int>)` then `{ 1, 8, 9, 2, 3, 5 }`. For `int c[40]` holding `(i * 17) % 40` and `int scratch[48]`, `c[:].sort_stable_scratch(scratch, sort::less<int>)` gives 0 to 39 in order, and `c[:].search_with<int>(31, key_is)` gives `(31, true)`.
- `tests/std/source/io_test.cove`, `read_line_slice_fills_an_array`: a file holding `hello\n`, read with `char line[64]` and `f.read_line_slice(line)`, gives the `Str` `"hello\n"` and success. `file_writer_over_an_array`: `io::FileWriter::over(file, wbuf)` with `char wbuf[8]` writes `"hi "` and `"built"` to the file after `flush()`.
- `tests/std/source/string_test.cove`, `builder_over_an_array`: `Builder::over_slice(line, &mem::failing)` with `char line[16]` appends `"built"` into `line`, and an append past 15 bytes fails with `OUT_OF_MEMORY`.
- `tests/simdutf/source/simdutf_test.cove`, `slice_versions`: for `const uint16_t units[] = { 0x68, 0x69 }` and `const uint32_t points[] = { 0x48, 0xE9 }`, `from_utf16_length_slice(units)` is 2, `from_utf16_slice(units, out)` gives a `Utf8` of 2 bytes and success, and `from_utf32_slice(points, out)` one of 3 bytes and success.

---

## Verification

- `make` and `make PROFILE=release` build (nothing in `src/` changes).
- **Size:** `git diff <base> -- lib/std | grep '^+' | grep -v '^+++' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` prints at most 40, and `git diff <base> -- lib/std | grep '^+' | grep -v '^+++' | wc -l` at most 70, `<base>` being the tip of plan language-slices-subslicing's branch. `git diff <base> -- lib/std | grep '^-' | grep -v '^---'` prints nothing.
- `make test` through the guard (`guarded-test.sh`), never directly: every check passes, `test_vscode.sh`'s doc-comment check included, and the `SKIP simdutf:` line appears only where simdutf is not built.

---

## Documentation Impact

Line numbers are those of `main` at ec27e642; the two earlier plans shift some of them.

- **`docs/std/sort.md`:** the method table gains rows for `s.sort_with(compare)`, `s.search_with<K>(key, compare)`, `s.sort_stable_scratch(scratch, compare)`, `s.heapsort(compare)` and `s.small_sort(compare)`, each "as `sort::…`, on the elements of `s`", with that function's cost. The paragraph on the `Slice` methods says that `x[:]` gives an array's slice for them.
- **`docs/std/io.md`:** rows for `read_line_slice(buffer)` beside `read_line(buffer, size)` (line 84) and `io::FileWriter::over(file, buffer)` beside `make` (line 298), each "as …, with the length of the caller's array".
- **`docs/std/string.md`:** a row for `Builder::over_slice(buffer, alloc)` beside `over` (line 213).
- **`docs/std/text.md`:** rows for the three `_slice` functions beside lines 129 to 131.
- **`docs/std/slice.md`:** the `import std::sort;` paragraph lists the five new methods with the four.
- **`docs/from-c.md`:** line 188 adds "or `f.read_line_slice(buf)`"; line 189 adds "or `io::FileWriter::over(f, buf)`"; line 210 adds "or, on an array, `a[:].sort()`".
- **`docs/rationale.md`:** the "not chosen" bullet on `sort::sort` taking a `Slice` (line 1493) stays. In plan language-slices' `## Arrays as slices`, one sentence: std keeps its pointer-and-length functions and adds a slice version beside each that takes a caller's typed array, as a `Slice` method or under the name with `_slice`, so no existing call changes.
- **`.agents/ssot/array-slices.md`:** in Decisions, "Add, don't replace" (user decision, 2026-12-10) as worded in `## Decisions Made by the User`. In Plan choices (plan std-slice-apis), the rule for which pairs get a version, its four reasons for none, and the two naming rules.
- **`.agents/ssot/sorting.md`:** a plan-choices sentence: std::sort's `Slice` methods cover every public function, `sort_with`, `search_with`, `sort_stable_scratch`, `heapsort` and `small_sort` added by plan std-slice-apis; the functions keep their pointer and length.
- **`.agents/ssot/slices.md`:** the list of `std::sort`'s methods on `Slice` gains the five.
- **`.agents/ssot/std-io.md`**, **`.agents/ssot/writers.md`** and **`.agents/ssot/std-simdutf.md`:** one sentence each naming the added `_slice` versions.

---

## Potential Challenges

- **`x[:n]` and `x[:]` need `std::slice` in scope.** A test file that imports only `std::sort` gets `'[a:b]' needs 'import std::slice;' (spec 7.14)` at its first `a[:]`; add `import std::slice;`.
- **A method's type parameter.** `search_with<K>` is a method with a type parameter of its own (spec 8.6, generic impls); call it as `c[:].search_with<int>(31, key_is)`, the type argument written.

---

## Critical Files

- [lib/std/sort.cove:168-187](../lib/std/sort.cove#L168): the existing `Slice` methods.
- [lib/std/io.cove:101-112, 355-372](../lib/std/io.cove#L101), [lib/std/string.cove:572-580](../lib/std/string.cove#L572), [lib/std/text/simdutf.cove:66-105](../lib/std/text/simdutf.cove#L66).
- `.agents/ssot/element-access.md` (the `_mut` twins), `.agents/ssot/std-internal-names.md` (`heapsort` and `small_sort` are public).

---

## Non-Goals

- **Changing or removing an existing function:** the user's decision 2.
- **Text as `Slice<const char>`:** `Str` stays the type of text; `string::Writer`'s `write` and the search kernels keep their pointers.
- **Byte functions on `Slice<const unsigned char>`:** they keep `const void *`, by the rule.
- **New container methods:** `List::extend` already takes a slice; no other container gains one here.

---

## Notes

[^prototype]: Built in a worktree of `main` at ec27e642 on top of the two earlier plans' prototypes, and discarded. It made every library change of this plan; measured with `## Verification`'s formulas on `lib/std`: 58 added lines, 30 code, none removed, across `sort.cove` (5 methods), `io.cove`, `string.cove` and `simdutf.cove`. `cove check --tests` in `tests/std` passed. A program calling the five methods on an array through `x[:]`, `read_line_slice` into a `char[64]`, `Builder::over_slice` and `FileWriter::over` over arrays, and the three `simdutf` functions on `uint16_t` and `uint32_t` arrays, with pkg-config pointed at `build/simdutf`, printed the values of `## Expected Behaviour`.

## Implementation Notes

The library code is the plan's `## Internal Structure` as written; the deviations are in the tests and documents:

- **`search_with` is tested with a comparator of the test's own.** The plan's `c[:].search_with<int>(31, key_is)` cannot compile: `sort_test.cove`'s `key_is` compares a `Pair` with an `int`. The test adds `ascending`, the three-way order of two `int`s, and checks `(31, true)` as the plan expects.
- **`builder_over_an_array` reads the text through `b.data()`.** A builder writes its terminator only in `data()` and `finish()` (`.agents/ssot/writers.md`), so `line` itself holds no null byte after `append`; the plan's "appends `"built"` into `line`" is checked by `b.as_str().data == line` and `equal_c_text(b.data(), "built")`. The append past 15 bytes fails with `OUT_OF_MEMORY`, as planned.
- **`read_line_slice_fills_an_array` also checks that the `Str` views `line`,** and `slice_versions` checks the texts, `"hi"` and `"H\xC3\xA9"`, beside the planned lengths.
- **The cost column of the new rows** follows the rows beside them: "an inline call of it" for the `Slice` methods, as std::sort's four existing method rows say, and "as `read_line`", "as `make`", "as `over`" and "as those" elsewhere.
- **The import sentences of `docs/std/io.md` and `docs/std/string.md`** now name `std::slice`, since both pages list what their module imports; the ssot index lines of Slices and Arrays as slices name the versions.
- The behaviour the plan's text assumes about `x[:]` holds as implemented: `a[:]` is `a[0:]`, a constant sub-slice of an array, which converts as a receiver of the new methods.

Size, by `## Verification`'s formulas against 85ea3e95: 58 added lines in `lib/std`, 30 of them code (budget 70 and 40), none removed.
