# `e.message()` and one form of the sorts — Implementation Plan

## Overview

Two changes to std, each in commits of its own, and one rule in the code conventions:

- **Part A.** `error::message(e)` becomes the method `e.message()`, in [lib/std/error.cove](../lib/std/error.cove#L243). The function goes away.
- **Part B.** The nine sort and search methods on `Slice` in [lib/std/sort.cove](../lib/std/sort.cove#L1610) are removed. `sort::sort(values)` and its siblings stay.
- **Part C.** [docs/conventions/functions-and-errors.md](../docs/conventions/functions-and-errors.md#L34) says when a function is a method.

Nothing under `src/` changes. The plan is built on `feature/exists-and-string-numbers`. Line numbers are those of `main` at `783000311`, so find each place by its text.

**Budget:** `lib/` shrinks by at least 30 lines of code, and by at least 300 with comments and blank lines. The prototype shrank it by 33 and 329: part A adds 3 lines of code, part B removes 36.[^prototype]

---

## Architecture Decisions

### What the user decided (2026-12-29)

- `error::message(e)` becomes `e.message()`, and the function goes away.
- "Keep the functions for now, the non-impl ones; sort::sort(values)." So the methods on `Slice` that only call the functions of `std::sort` are removed. "For now" belongs in the record.

The user was told that a rule for "function or method" would be written into the code conventions, and did not object. The rule's wording is this plan's, and so is every other decision below.

### `message` is an `inline` method over an internal function

`message` calls `_message(Error e)`, which holds today's body and takes the `Error` by value. A method gets the address of its receiver. If `message` were not `inline`, a caller would have to store its `Error` in memory, also when nothing failed. With the `inline` method, callers compile to the same instructions as today.[^machine-code]

The precedent for the pair is `sort_stable_scratch` over `_sort_stable_scratch` in `std::sort`.

### The free functions of `std::sort` are the only form

An array converts to a parameter but not to a receiver, so `sort::sort(values)` works on an array, where a method needs `values[:].sort()`. Where a program has a slice expression, the function takes it: `sort::sort(list[1:])`.

`Heap::sort()` is another operation, on a heap, and stays.

### The rule in the conventions

Replace the sentence "A function whose first parameter is the type it works on is a method in that type's impl." with this text, wrapped at 120 columns:

```markdown
- A function that works on one value of a struct type, such as a `String` or an `Error`, is a method of that type:
  `e.message()`. Its impl may stand in another module, as `std::fmt`'s `append_int` for a `String` does.
- Two kinds of function stay functions of their module:
    - A function on text or on a slice, such as `ascii::trim(line)` or `sort::sort(names)`. A literal or an array
      converts to a parameter, but not to a receiver. Only the module that defines such a type gives it methods, as
      `std::string` gives `line.cut(",")`.
    - A function that needs its module's name to say what it does, such as `path::join(&dir, name)` or
      `test::succeeded(e)`.
- Give a new function one of the two forms, not both.
```

The rule was checked against std.[^rule-check]

---

## Public API

```cove
// std::error
const char *_message(Error e);    // internal

impl Error {
    inline const char *message() const;
}
```

Removed:

- `std::error`: `message(Error)`.
- `std::sort`: both `impl … Slice<T>` blocks, with the methods `sort`, `search`, `sort_stable`, `sort_stable_with`, `sort_with`, `search_with`, `sort_stable_scratch`, `heapsort` and `small_sort`, and the internal `_sort_stable_scratch`. The free functions of the same names stay.

---

## Implementation

In `lib/std/error.cove`, `_message` stands where `message` stood, with the same body:

```cove
/**
 * `Error::message`'s work, on an `Error` by value: `message` is `inline` and calls it, so a caller's `Error` stays in a
 * register, where a method that is not `inline` would take its address and so put it in memory.
 *
 * Parameters:
 * - `e`: the error.
 *
 * Returns:
 * - `const char *`: `message`'s result.
 *
 * Cost:
 * `message`'s.
 */
const char *_message(Error e) {
```

The method is the last one in `impl Error`. It takes over the old doc comment, without `Parameters:`:

````cove
    /**
     * The text of the error. std's texts are `"end of file"`, `"out of memory"`, `"unknown error"`,
     * `"invalid encoding"`, `"invalid base64"`, `"invalid number"`, `"out of range"`, `"invalid radix"`,
     * `"null byte in path"`, `"text holds a null byte"`, `"invalid network address"`, `"invalid date or time"` and
     * `"an earlier read or write failed"`.
     *
     * Returns:
     * - `const char *`: `"no error"` for code 0, `strerror`'s for `ERRNO`, std's own for `STD`, `gai_strerror`'s for
     *   `RESOLVE`, else `error <code> in domain <domain>`, which stays valid until the next such text on the same
     *   thread.
     *
     * Cost:
     * A call, then `strerror`, a table read, `gai_strerror`, or `snprintf` into a thread-local buffer.
     *
     * Example:
     * ```cove
     * import std::fmt;
     * import std::io;
     * import std::libc::assert;
     * import std::libc::string { strcmp };
     * import std::types { int64_t };
     *
     * int64_t port, fmt::Error e = fmt::parse_int("80a");
     *
     * if (e.failed()) {
     *     io::stderr.printf("cannot read the port: %s\n", e.message());    // the program says what it was doing
     *     port = 8080;
     * }
     *
     * assert(port == 8080 && strcmp(e.message(), "invalid number") == 0);
     * ```
     */
    inline const char *message() const {
        return _message(*self);
    }
````

---

## Ordered Implementation Steps

### Part A: `e.message()`

1. **Tests first.** In `tests/std/source/` (`error_test`, `io_test`, `list_test`, `pool_test`, `string_test`, `mem/arena_test`), write each `error::message(X)` as `X.message()`. This works for a name, a call and a compound literal: `(Error){ 99, STD }.message()`. Expected values stay.
2. **`tests/project/test_mocks.sh`,** the `runtime` project: `test::mock(error::message, no_message);` becomes `test::mock(error::Error::message, no_message);`, and `no_message` takes `const error::Error *e`, as `succeeds` above it does.
3. **`lib/std/error.cove`:** make the change shown above. In the module's doc comment, "and `message`, an error's text" becomes "and `Error::message`, an error's text". In the comment on std's codes, "`message`'s table" becomes "`_message`'s table".
4. **The rest of `lib/`:**
    - `lib/std/test.cove`: the call in `_print_failure`, and the comment on `succeeded`, become `stopped_by.message()` and `e.message()`. The two `Cost:` paragraphs say `Error::message`.
    - `lib/std/os.cove`, the example of `exec`: `e.message()`, and drop its `import std::error;`.
5. **Calls in `bench/compare/source/` and `docs/`:** list the files with `git grep -l 'error::message(' -- . ':!docs/api' ':!plans' ':!research'`, and rewrite each call as in step 1. One regular expression does all of them:[^rewrite]

    ```python
    re.sub(r'error::message\(((?:[^()]|\([^()]*\))*)\)', r'\1.message()', text)
    ```

6. **Remove the imports that nothing needs any more.** In each file or `cove` block that step 5 changed, delete `import std::error;` if no `error::` name is left in it. `--warn-unused-imports` does not find these, because calling the method counts as a use of the import. In the prototype these 13 lines went:

    | Place | Files |
    | --- | --- |
    | `bench/compare/source/` | `arena_test.cove`, `io_test.cove`, `time_test.cove` |
    | `docs/std/` | `fs.md` (`count_sources.cove`), `heap.md` (`routes.cove`, `deadlines.cove`), `io.md` (`notes.cove`, `lines.cove`), `net.md` (`echo.cove`), `os.md` (`parallel.cove`, `revision.cove`, `stop.cove`), `path.md` (`object_path.cove`) |

    Every `import std::error { Error };` stays, since each file that has one also names `Error`. Step 8 compiles the changed pages.
7. **Prose:**
    - `docs/book/reading-input.md`, "Two things about the imports": the second becomes "And `import std::error { Error };` lets you write `Error` as it is. The module's other names keep its name in front, as in `error::OUT_OF_RANGE`."
    - The same page, "Two results": step 5 gives "`read_error.message()` is a text that says what". Read the sentence once more.
    - `docs/book/errors.md`, "Making an error": "A code brings its message along, which `e.message()` gives you."
    - `docs/std/error.md`, "The convention": "The codes and `message` are not passed on; a caller who names them imports `std::error`" becomes "The codes are not passed on; a caller who names one imports `std::error`". `e.message()` works without that import, as `e.failed()` does.
    - The same page, "Domains": after "A library writes its own message function for its codes and hands any other domain to std's", add "It is a function and not a method, since `Error` already has a method `message`."
    - `docs/std/io.md`, the bullet "Errors follow std::error": "`e.message()` gives the text, and `import std::error;` the codes."
    - `docs/std/string.md`, the bullet on a failed allocation: "so `.failed()` and `.message()` need no other import; the codes need `import std::error;`."
    - `docs/std/net.md`, `docs/std/README.md` ("Threads") and `docs/rationale/networking.md`: `error::message` becomes `Error::message`.
    - `docs/rationale/errors.md`, **Cost**: "`e.message()` is an ordinary call. It is `inline` and passes the `Error` by value to a function, so the `Error` can stay in a register." Add to **Not chosen**: "`message` as a method that is not `inline`: a method takes its receiver's address, so each caller would store its `Error` in memory, also when nothing failed."
8. **`make PROFILE=release api-docs`,** then check:
    - `git grep -n 'error::message' -- . ':!plans' ':!research'` finds only the record in `.agents/ssot/errors.md`.
    - `make test ONLY='std* project/test_mocks docs/std/* docs/book/*'` passes. It compiles the pages' programs and compares the book's transcripts, whose output does not change.
9. **`.agents/ssot/errors.md`:**
    - Decisions, a new paragraph: "`error::message(e)` became the method `e.message()`, and the function went away (user decision, 2026-12-29)." In the paragraph of 2026-11-22, put "(a method since 2026-12-29)" after `error::message(e)`.
    - Plan choices, a new paragraph: `message` is `inline` over `_message`, which takes the `Error` by value, with the reason. A library's own `message` stays a function.
    - `README.md`, the line "Errors": add "its text by `e.message()`".

### Part B: one form of the sorts

10. **`lib/std/sort.cove`:** delete everything from the comment `// Slice<T>'s sorts and search, through the functions above; …` to the end of the file. In the module's doc comment, the sentence "`import std::sort;` also gives `Slice<T>` a method for each." becomes "All take the elements as a `Slice`, to which an array converts."
11. **Examples in `lib/std/`** that call the methods:

    | File | Before | After |
    | --- | --- | --- |
    | `deque.cove`, `make_contiguous` | `all.sort();` | `sort::sort(all);` |
    | `list.cove`, `List::as_slice` | `sizes.as_slice().search(50);    // what works on a Slice works on a list` | `sort::search(sizes.as_slice(), 50);    // what takes a Slice takes a list's` |
    | `list.cove`, `List::as_slice_mut` | `times.as_slice_mut().sort();` | `sort::sort(times.as_slice_mut());` |
    | `list.cove`, `SmallList::as_slice_mut` | `roll.as_slice_mut()[1:].sort();` | `sort::sort(roll.as_slice_mut()[1:]);` |
    | `map.cove`, `iter` | `years.as_slice_mut().sort();` | `sort::sort(years.as_slice_mut());` |
    | `mem/arena.cove`, `as_slice` | `all.search(25);` | `sort::search(all, 25);` |
    | `mem/arena.cove`, `as_slice_mut` | `times.as_slice_mut().sort();` | `sort::sort(times.as_slice_mut());` |

    The example in `heap.cove` with `marks.sort()` calls `Heap::sort` and stays.
12. **`tests/std/source/sort_test.cove`:**
    - Delete the tests `a_slice_sorts_and_searches`, `a_slices_stable_sort_checks_its_scratch` and `a_slice_sorts_stably`. Other tests check the same results through the functions.
    - In `sort_stable_with_defaults_its_allocator_when_compare_is_named`, delete `by_slice` and the array `c`.
    - In `sort_stable_defaults_to_the_heap`, write `sort::sort_stable(v[:])`.
    - Rename `slice_methods_sort_an_array` to `functions_sort_parts_of_an_array`, with these calls: `sort::sort_with(a, descending)`, `sort::heapsort(a[2:], sort::less<int>)`, `sort::small_sort(a[:3], sort::less<int>)`, `sort::sort_stable_scratch(c, scratch, sort::less<int>)` and `sort::search_with(c, 31, ascending)`.
    - Two `test::expect_abort` texts name a line of this file, `sort_test.cove:1018` and `:1025`. Each must name the line just below it. In the prototype they became 991 and 998.
13. **Leave `tests/errors/const_type_argument_sort` as it is.** It defines a `Slice` with a `sort` of its own, which calls `sort::sort<T>`, so it does not use std's methods. It passes unchanged.
14. **Documents:**
    - `docs/std/sort.md`, the introduction: delete from "The same functions are methods of a slice" to the end of the paragraph. Put in its place: "A part of an array or a list is a slice too: `sort::sort(list[1:])`."
    - The same page: `people[:].sort();` becomes `sort::sort(people[:]);`, and "gives each function and method" becomes "gives each function".
    - `docs/std/slice.md`, the introduction: "[std::sort](sort.md) sorts and searches one: `sort::sort(s)` and `sort::search(s, key)`." replaces the sentence that lists the methods.
    - The same page, `totals.cove`: `sort::sort(mine);` and `sort::search(mine, 8)`.
    - The same page, the bullet "Every method of `Slice` but `next`": drop "`std::sort`'s included,".
    - The same page, the bullet "`import std::sort;` adds": replace it with "`std::sort`'s functions take a slice: `sort::sort(v.as_slice_mut())`. Sorting a `Slice<const T>` would write through `const T *`, which Cove reports at the call, naming the line of `std::sort` that writes ([spec 8.4](../spec/8-generics.md#84-checking-generic-bodies))."
    - `docs/std/deque.md`: "`d.make_contiguous().sort()` sorts a deque" becomes "`sort::sort(d.make_contiguous())` sorts a deque".
    - `docs/rationale/sorting.md`, **Not chosen**, a new bullet: "Methods on `Slice` beside the functions, such as `s.sort()`, which std had until 2026-12-29: one operation had two forms. An array does not convert to a receiver, so the method did not work on the most common case, `values.sort()`."
15. **`make PROFILE=release api-docs`,** then check:
    - `git grep -nE '\.(sort|sort_with|sort_stable|sort_stable_with|sort_stable_scratch|search|search_with|heapsort|small_sort)\(' -- '*.cove' '*.md' ':!plans' ':!research'` finds only `Heap::sort`, `std.mem.sort` in Zig, the test and the spec page with their own `Slice`, the bullet of step 14, and the records in `.agents/ssot/`.
    - `make test ONLY='std* errors/const_type_argument_sort project/test_std_sort docs/std/*'` passes.
16. **`.agents/ssot/`:**
    - `sorting.md`, Decisions: "std's sorts and searches are functions only, for now: the nine methods on `Slice` are removed (user decision, 2026-12-29: \"Keep the functions for now, the non-impl ones; sort::sort(values).\")." In Plan choices, the paragraphs of `std-slices`, `std-stable-sort`, `std-slice-apis` and `sort-slices` each name the methods: add "(removed on 2026-12-29)" there.
    - `array-slices.md`, the bullet "Add, don't replace": add that it is also replaced for std::sort's methods on `Slice`, on 2026-12-29, with a link to `sorting.md`.
    - `slices.md`, the summary line, and the line "Slices" in `README.md`: replace "`s.sort()`, `s.search(k)` and a method for each other sort and search function of `std::sort`, whose functions stay" with "`std::sort`'s functions take one, `sort::sort(s)`". In the decision of 2026-12-06 in `slices.md`, "such as `s.sort()` on one" becomes "such as `sort::sort(s)` on one".

### Part C: the rule

17. **`docs/conventions/functions-and-errors.md`:** replace the sentence with the text above.
18. **`.agents/ssot/code-conventions.md`,** Plan choices: the rule for a function or a method, from this plan. It is not the user's wording; the user was told that a rule would be written and did not object (2026-12-29).
19. **The whole of it:** `make test` once.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/error.cove`, `lib/std/test.cove`, `lib/std/os.cove` (A) |
| Modify | `lib/std/sort.cove`, `lib/std/deque.cove`, `lib/std/list.cove`, `lib/std/map.cove`, `lib/std/mem/arena.cove` (B) |
| Modify | `tests/std/source/`: `error_test.cove`, `io_test.cove`, `list_test.cove`, `pool_test.cove`, `string_test.cove`, `mem/arena_test.cove` (A), `sort_test.cove` (B) |
| Modify | `tests/project/test_mocks.sh` (A) |
| Modify | `bench/compare/source/`: `arena_test.cove`, `fs_test.cove`, `io_test.cove`, `os_test.cove`, `thread_test.cove`, `time_test.cove` (A) |
| Modify | `docs/book/`, 26 pages (A): `a-c-library`, `a-key-value-server`, `a-log-analyser`, `a-server-and-a-client`, `a-small-grep`, `a-to-do-list`, `calling-c`, `choosing-a-container`, `directories`, `errors`, `freeing-all-at-once`, `lists`, `maps`, `memory`, `ordered-maps`, `reading-a-whole-file`, `reading-input`, `reading-line-by-line`, `running-other-programs`, `sets`, `sorting-by-a-rule`, `text-that-grows`, `the-release-build`, `threads`, `waiting-for-another-thread`, `writing-files` |
| Modify | `docs/std/` (A): `README`, `deque`, `error`, `fs`, `heap`, `io`, `list`, `map`, `mem`, `net`, `ordered`, `os`, `path`, `pool`, `set`, `string` |
| Modify | `docs/std/` (B): `deque`, `slice`, `sort` |
| Modify | `docs/rationale/errors.md`, `docs/rationale/networking.md` (A), `docs/rationale/sorting.md` (B) |
| Modify | `docs/conventions/functions-and-errors.md` (C) |
| Modify | `.agents/ssot/`: `errors.md` (A), `sorting.md`, `array-slices.md`, `slices.md` (B), `code-conventions.md` (C), `README.md` (A and B) |
| Generated | `docs/api/`, by `make api-docs`, once in part A and once in part B |

---

## Expected Behaviour

| Code | Result |
| --- | --- |
| `e.message()`, with `e` an `fs::Error` and no `import std::error` | the text |
| `e.message()` on a `const Error` | the text |
| `fs::remove("nope").message()` | `No such file or directory` |
| `(Error){}.message()` | `no error` |
| `(Error){ 99, STD }.message()` | `error 99 in domain 2` |
| `test::mock(error::Error::message, no_message)` | the report of a failed `test::succeeded` prints the mock's text |
| `sort::sort(a)`, `sort::sort(a[2:])`, `sort::sort(list[:])` | sorted, as today |

The existing tests cover all rows but the third, which the prototype showed.

---

## Verification

- The checks of steps 8 and 15, then `make test` once at the end. `make test-checked` is not needed, as `src/` does not change.
- `git diff --stat` on `lib/` meets the budget.
- `python3 tools/docs/prose_check.py` on the changed pages of the book and on `functions-and-errors.md`.
- `bench/compare` is not part of `make test`: run `cove check source/<name>_test.cove` in it for the six changed files. The only errors are those that a single file with `[[test]]` always gives.
- Machine code: only if `message` differs from the code above, compare `objdump -d` of a `[[gnu::noinline]]` caller before and after, with `lto = false` under `[profile.release]`.
- Before any build, check that `MemAvailable` is above 6 GB.

---

## Potential Challenges

- **Existing code breaks.** The fix is mechanical in each case, but the errors do not name the new form:

    | Old code | What the user sees | New code |
    | --- | --- | --- |
    | `error::message(e)` | `module 'std::error' has no declaration named 'message'` | `e.message()` |
    | `s.sort()`, on a `Slice<int>` | `'struct Slice<int>' has no member named 'sort'` | `sort::sort(s)` |
    | `s.search(2)` | `'struct Slice<int>' has no member named 'search'` | `sort::search(s, 2)` |

- **A program with its own `message` method on `Error`** now gets `'Error' already has a function named 'message' (spec 3.2)`. A function of its own, as `docs/std/error.md` advises, keeps working.
- **`exists-and-string-numbers` edits some of the same pages** (`fs.md`, `io.md`, `string.md`, `a-key-value-server.md`, `README.md` of the ssot). Its edits are in other sentences. `docs/api/` is written anew by `make api-docs`, never merged by hand.
- **Commits.** Part A's commits come first, then part B's, then part C's. No commit holds two parts, so either change can be undone alone.

---

## Critical Files

- [lib/std/error.cove:243](../lib/std/error.cove#L243), `message`, and [:284](../lib/std/error.cove#L284), `impl Error`.
- [lib/std/sort.cove:1573](../lib/std/sort.cove#L1573), the function `sort_stable_scratch` over `_sort_stable_scratch`: the precedent for `_message`. The methods to delete start at [:1610](../lib/std/sort.cove#L1610).
- [plans/exists-and-string-numbers.md](exists-and-string-numbers.md), the plan below this one.
- [docs/conventions.md](../docs/conventions.md), Doc comments, and [WRITING.md](../WRITING.md).

---

## Non-Goals

- **Errors that name the new form of a removed function or method.** They need a table of renamed names in `src/`, and std has none for the forms it removed before.
- **`string::view(text)` beside `text.to_str()`.** The user kept both (2026-11-29).
- **`io::write(text)` beside `stdout.write(text)`.** The first is the short form for standard output, and nobody asked to change it.
- **Making `--warn-unused-imports` report an import that only a method uses.** It needs `src/`. The import does no harm.

---

## Notes

[^prototype]: Built on 2026-12-29 from `main` at `783000311`. It held the code of parts A and B, the calls and imports in `bench/` and `docs/`, and the API reference, but not the prose edits. These passed: every std run, its target runs included; `test_mocks`, `test_std_sort` and `const_type_argument_sort`; the check of the doc comments' format; the changed examples of `lib/`; and `cove check` of every whole program in the pages of part A. Of `bench/compare`, `arena_test`, `io_test` and `time_test` were checked.

[^machine-code]: Compiled on 2026-12-29 for x86-64 with clang 20, in the release profile, with three `[[gnu::noinline]]` callers: one that parses a number and reports a failure, one that does so in a loop, and one that only returns the text.

    | Form | With link-time optimization (the default) | With `lto = false` |
    | --- | --- | --- |
    | `inline` method over `_message` | the same instructions as today | the same instructions as today, but for the function's name |
    | a method that is not `inline` | about the same size, laid out differently | the caller stores the `Error` on the stack before it tests it, on the success path and in every pass of the loop |

    So the plain method costs one store per call that can fail, where a caller prints the message. The `inline` one costs nothing.

[^rule-check]: Checked on 2026-12-29 against the public functions of `lib/std` outside `std::libc` and `std::posix`. Those whose first parameter is one value of a struct type are `error::message`, the four number appends of `std::fmt`, `path::join`, `test::succeeded` and `os::exec`, which takes the program as an `Fd` and so falls under the second kind. `utf8::count` takes a `Utf8`, which is text. No module but `std::string` and, once part B is done, `std::slice` has an impl of its own on `Str` or `Slice`; impls of traits, such as `Hash`, are not meant.
    The rule does not claim that std has one form of everything, because `string::view` and `io::write` each have a second form.

[^rewrite]: In the prototype it rewrote 98 calls in 56 files. The mentions without a call are those of steps 2, 4, 7 and 9.

---

## Implementation Notes

- **One more page named the methods.** `docs/rationale/arrays-as-slices.md` said that std::sort's functions "are also methods of `Slice`", which the plan did not list. The sentence now says that a part of an array or a list is a slice too, as `docs/std/sort.md` does.
- **More records named them.** The plan choices in `.agents/ssot/array-slices.md` and `slices.md` now say that the methods were removed on 2026-12-29. `ROADMAP.md` names the functions instead. The known gap `mock-below-a-twin` in `.agents/ssot/tests.md` no longer names the method of `sort_stable_scratch`; its case never used it.
- **`docs/std/error.md`, "Domains".** The plan adds a sentence after the one that introduces the example. The new sentence ends with the colon instead, so that the text still leads into the example.
- **Machine code, repeated at `--release`** (2026-12-29, x86-64, clang 20): a caller that parses one number and reports a failure, and one that does so in a loop, before and after. With link-time optimization and with `lto = false`, the instructions are the same but for the name `_message`.
