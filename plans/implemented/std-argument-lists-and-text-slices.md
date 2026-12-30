# Argument Lists and Text Slices in std — Implementation Plan

## Overview

Two small additions to `std` remove code that programs now write by hand:

- `extend_args`, a method that `std::cli` adds to `List<Str>` ([lib/std/cli.cove](lib/std/cli.cove)). It appends the arguments that `Args::rest()` or `Item::rest` gives, so that a program can pass a command on to `os::run`.
- `String::as_slice_mut()` ([lib/std/string.cove:1152](lib/std/string.cove#L1152)), which gives the text as a `Slice<char>`, to change it in place.

The example programs `timeit` and `topwords` use them, and so does the `repeat` example in the guide to `std::cli`, which then really runs its command. The guide to `std::hash` gets one sentence.

**Budget.** `src/`: 0 lines. `lib/`: at most 15 net lines of code (the steps need 14), and at most 80 net lines with comments and blank lines. Tests: at most 60 lines.

---

## Architecture Decisions

### What the user decided (2026-12-30)

- `std::cli` gets one function that appends a `Slice<char *>` to a `List<Str>`. `rest()` stays a view of `argv`, and the trait `ToStr` stays deferred.
- `String` gets `as_slice_mut()`, named as the method of `List` and `SmallList`. `String` still has no `[]` (2026-12-27).
- The guide to `std::hash` says that only `crc32::update` goes block by block.
- `timeit` and `topwords` use the two additions.

The other decisions below are plan choices, open to change.

### `extend_args` is a method on `List<Str>`

It stands in an `impl List<Str>` at the end of `lib/std/cli.cove`. The code conventions ask for this form: a function that works on one value of a struct type is a method of that type, and its impl may stand in another module ([docs/conventions/functions-and-errors.md:34](docs/conventions/functions-and-errors.md#L34)). The precedent is `String::append_int` in [lib/std/fmt.cove:1034](lib/std/fmt.cove#L1034). The name follows `List::extend`, which appends a slice of the list's own element type.[^free-function]

The parameter is a `Slice<char *const>`, the read-only form, since the function changes no argument. A `Slice<char *>` converts to it at the call.

### It reserves once, then pushes

`extend_args` calls `reserve` for all the arguments, then `push` for each. A failure can come only from `reserve`, before anything is appended. So the list stays unchanged on failure, as with every growth in `std`.

### `std::cli` imports `std::list`

This makes no import cycle, and no program gets a new module: `std::string`, which `std::cli` already imports, imports `std::list`.[^cost] `std::cli` also passes on `Error`, since a function of its now returns one.

### `as_slice_mut()` has no read-only twin on `String`

`as_str()` is already the read-only view. The new method is `inline` and built from `data_mut()` and `len()`, as `List::as_slice_mut` is built from its pointer and length ([lib/std/list.cove:428](lib/std/list.cove#L428)).

### The `repeat` example runs its command

Its help says "Runs a program several times", but today it only prints the command. It now runs it, which shows `extend_args` with `Item::rest`. `launch.cove` on the same page stays as it is.

---

## Public API

```cove
// lib/std/cli.cove
export { Str, Slice, Error, size_t };

impl List<Str> {
    Error extend_args(Slice<char *const> args);
}

// lib/std/string.cove, in impl String
inline Slice<char> as_slice_mut();
```

---

## Ordered Implementation Steps

Line numbers are those of `main` at `031a0fa67`. The plan `examples-report-lost-output` changes other lines of `timeit.md` and `topwords.md`, and either plan may come first. Find the places by their text.

1. **Add the tests.** They fail to compile until steps 2 and 3.

    In `tests/std/source/cli_test.cove`, change the imports (lines 7 to 9) to:

    ```cove
    import std::types { size_t, SIZE_MAX };
    import std::test;
    import std::cli { Args, Arg, Str, Slice };
    import std::error { Error, OUT_OF_MEMORY, STD };
    import std::list { List };
    ```

    Add before the doc comment of `check_walks_nothing` (line 182):

    ```cove
    [[test]] void extend_args_appends_each_argument_as_a_view() {
        char words[] = "p\0-v\0\0--\0x y";
        char *argv[MAX_ARGS + 1];
        Args args = Args::make(split(words, sizeof(words), argv), argv);
        List<Str> command = {};
        defer command.free();

        test::succeeded(command.push("tool"));
        test::succeeded(command.extend_args(args.rest()));
        test::require(command.len() == 5);
        test::equal_text(command[0], "tool");
        test::equal_text(command[1], "-v");
        test::check(command[1].data == argv[1]);
        test::equal_text(command[2], "");
        test::equal_text(command[3], "--");
        test::equal_text(command[4], "x y");

        test::succeeded(command.extend_args(args.rest()));    // nothing is left: the empty slice, whose data is null
        test::equal<size_t>(command.len(), 5);
    }

    [[test]] void extend_args_that_cannot_grow_leaves_the_list_unchanged() {
        char *argv[] = { nullptr };
        List<Str> command = {};
        defer command.free();
        test::succeeded(command.push("tool"));

        // Too many to make room for, so that no argument is read.
        Error e = command.extend_args((Slice<char *const>){ argv, SIZE_MAX / 2 });
        test::check(e.is(OUT_OF_MEMORY, STD));
        test::equal<size_t>(command.len(), 1);
        test::equal_text(command[0], "tool");
    }
    ```

    In `tests/std/source/string_test.cove`, add before the comment "The read-only methods are const" (line 1295). Do not put it higher: tests up to line 679 name their own line numbers.

    ```cove
    [[test]] void as_slice_mut_is_the_bytes_in_use() {
        String s = {};
        defer s.free();
        test::equal<size_t>(s.as_slice_mut().len, 0);

        // Inline first, then in a block, with room to spare in both.
        for (size_t capacity = 0; capacity <= 40; capacity += 40) {
            s.clear();
            test::succeeded(s.reserve(capacity));
            test::succeeded(s.append("a/b/c"));
            Slice<char> bytes = s.as_slice_mut();
            test::check(bytes.data == s.data());
            test::require(bytes.len == 5);
            bytes[1] = '-';
            bytes[3] = '-';
            test::equal_c_text(s.data(), "a-b-c");
        }
    }
    ```

2. **Add `extend_args`** to `lib/std/cli.cove`.

    After `import std::libc::stddef { size_t };` (line 29), add:

    ```cove
    import std::error { Error };
    import std::list { List };
    ```

    Replace the comment and the export line (lines 33 and 34) by:

    ```cove
    // Importers get Str, the text of each argument, Slice, what rest returns, Error, what extend_args returns, and size_t,
    // an argument's index.
    export { Str, Slice, Error, size_t };
    ```

    Add at the end of the file, after a blank line:

    ````cove
    impl List<Str> {
        /**
         * Appends arguments as `Str`s, such as those that `Args::rest()` or `std::cli::parser`'s `Item::rest` gives, for
         * `os::run`, whose arguments are `Str`s. Each `Str` is a view of its argument, so it lives as long as `argv` does.
         *
         * Parameters:
         * - `args`: the arguments to append; may be empty. None may be null.
         *
         * Returns:
         * - `Error`: the failure to grow, with the list unchanged.
         *
         * Cost:
         * O(n) in the bytes of `args`: a `strlen` and a `push` of each argument, after one `reserve` for all of them.
         *
         * Example:
         * ```cove
         * import std::cli { Arg, Args };
         * import std::libc::assert;
         * import std::list { List };
         * import std::string { Str };
         *
         * // `run tool -v`: the command to run is `tool -v`.
         * char *argv[] = { (char[]){ "run" }, (char[]){ "tool" }, (char[]){ "-v" } };
         * Args args = Args::make(3, argv);
         * List<Str> command = {};
         * defer command.free();
         *
         * list::Error e = command.extend_args(args.rest());
         * assert(!e.failed());
         * assert(command.len() == 2);
         * assert(command[0] == "tool" && command[1] == "-v");    // os::run(command[:]) would run it
         * ```
         */
        Error extend_args(Slice<char *const> args) {
            Error e = self.reserve(self.len() + args.len);

            for (size_t i = 0; i < args.len && !e.failed(); i++) {
                e = self.push(args[i].to_str());
            }

            return e;
        }
    }
    ````

3. **Add `as_slice_mut`** to `lib/std/string.cove`, directly after `data_mut` (line 1154), with a blank line between. `Slice` is already imported.

    ````cove
        /**
         * The bytes in use as a writable `Slice`, without the terminator: for changing them in place.
         *
         * Returns:
         * - `Slice<char>`: the bytes in use; valid as `data()` is.
         *
         * Cost:
         * As much as `data()` and `len()`.
         *
         * Example:
         * ```cove
         * import std::libc::assert;
         * import std::slice { Slice };
         * import std::string { String };
         *
         * String date, string::Error e = String::from("2026/12/30");
         * defer date.free();
         * assert(!e.failed());
         *
         * Slice<char> bytes = date.as_slice_mut();
         * bytes[4] = '-';    // checked, as every index of a slice is
         * bytes[7] = '-';
         * assert(date == "2026-12-30");
         * ```
         */
        inline Slice<char> as_slice_mut() {
            return (Slice<char>){ self.data_mut(), self.len() };
        }
    ````

    Check: `make test ONLY='std*'` passes.

4. **Write the API reference anew:** `make PROFILE=release api-docs`. It changes `docs/api/std/cli.md`, `docs/api/std/list.md` (one line, which now lists `impl List<Str>`) and `docs/api/std/string.md`. If it reports that simdutf's package is missing, run `make simdutf` first.

5. **Use the additions in the example programs.**

    In `docs/examples/timeit.md`, replace lines 132 to 137, from `Error e = command.push(arg.text);` to the end of the loop, by:

    ```cove
        Error e = command.push(arg.text);

        if (!e.failed()) {
            e = command.extend_args(args.rest());
        }
    ```

    In `docs/examples/topwords.md`, replace lines 150 and 151 by:

    ```cove
        Error e = count_words(text.as_slice_mut(), &counts);
    ```

    The imports of both programs stay as they are, since both still use `Slice`.

6. **Change the `repeat` example** in `docs/std/cli.md` (lines 154 to 198).

    - The imports become:

        ```cove
        import std::cli;
        import std::cli::parser { Error, Item, Parser, Slice, Str };
        import std::io;
        import std::list { List };
        import std::os;
        import std::types { int64_t };
        ```

    - The help of `--quiet` (line 166) becomes `.help = "print only the program's output"`, and line 196 of the printed help becomes `  -q, --quiet       print only the program's output`. Leave `"print nothing"` in `tool.cove` (line 258).
    - The block `if (!quiet) { … }` and the `return 0;` after it (lines 176 to 180) become:

        ```cove
            List<Str> command = {};
            defer command.free();
            Error e = command.extend_args(program);

            for (int64_t i = 1; i <= times && !e.failed(); i++) {
                if (!quiet) {
                    io::printf("run %lld\n", (long long)i);
                }

                _, e = os::run(command[:]);    // how the program ended does not matter here
            }

            if (e.failed()) {
                stderr.printf("repeat: %s: %s\n", program[0], e.message());

                return 1;
            }

            return 0;
        ```

    - Line 184 becomes: "`repeat -n 3 make -j 4 all` runs `make -j 4 all` three times, and prints `run 1`, `run 2` and `run 3` before the runs. `repeat --help` prints this:"

7. **Update the guides.** Wrap the lines like their neighbours.

    - `docs/std/cli.md`, a new paragraph after the one that begins "`rest()` returns the arguments not yet walked" (line 126):

        > To run what `rest()` gives with [`os::run`](os.md), append it to a `List<Str>`: `Error e = command.extend_args(args.rest());`. The `Str`s still point into `argv`. `extend_args` is a method that `std::cli` adds to `List<Str>`. It also takes the slice that `Item::rest` sets, as `repeat.cove` [below](#stdcliparser) shows.

    - `docs/std/string.md`, line 98, at the end of the item "A `String` has no `[]`": "To change its bytes in place, take `name.as_slice_mut()`, a [`Slice<char>`](slice.md), whose `[]` is checked too."
    - `docs/std/string.md`, line 100: replace "`data_mut()` is not, since it returns a `char *` through which the bytes can change, nor are the methods" by "`data_mut()` and `as_slice_mut()` are not, since the bytes can change through what they return, nor are the methods".
    - `docs/std/string.md`, line 115: replace "`as_str()`, `data()` and `data_mut()` point into" by "`as_str()`, `data()`, `data_mut()` and `as_slice_mut()` point into".
    - `docs/std/slice.md`, after the sentence that begins "These two and an arena's" (line 11): "A [`String`](string.md) gives its bytes as a `Slice<char>` with `as_slice_mut()`."
    - `docs/std/hash.md`, line 81, after "is the CRC of `a` followed by `b`.": "Only `crc32::update` can go through data block by block: `rapidhash` and `siphash13` need all the bytes at once."

8. **Add the release note** to `docs/releases.md`, under Unreleased, New in the standard library, after the item on `std::cli::parser` (line 27):

    > - `command.extend_args(args.rest())` appends a program's arguments to a `List<Str>`, ready for [`os::run`](std/os.md), and `text.as_slice_mut()` gives a `String`'s bytes as a `Slice<char>`, to change them in place.

9. **Record the decisions.**

    - `.agents/ssot/std-cli.md`, at the end of `## Decisions`: "`std::cli` has one function that appends the arguments `rest()` gives to a `List<Str>`, for `os::run`; `rest()` stays a view of `argv`, and `ToStr` stays deferred (user decision, 2026-12-30)."
    - `.agents/ssot/std-cli.md`, at the end of `## Plan choices`: "From plan std-argument-lists-and-text-slices, not the user's and open to change: the function is the method `extend_args` in an `impl List<Str>` of `std::cli`, by the rule for methods in [Code conventions](code-conventions.md), and not a free function; it takes a `Slice<char *const>`, reserves once and leaves the list unchanged on failure; `std::cli` passes on `Error`; the guide's `repeat` runs its command."
    - `.agents/ssot/strings.md`, after the paragraph that ends `## Decisions` (line 17): "`String::as_slice_mut()` gives the bytes in use as a `Slice<char>`, named as the method of `List` and `SmallList`; `String` still has no `[]` (user decision, 2026-12-30). It has no `as_slice()`, as `as_str()` is the read-only view (a choice of plan `std-argument-lists-and-text-slices`)."
    - `.agents/ssot/hashing.md`, at the end of `## Decisions`: "`rapidhash` and `siphash13` have no form that takes the data block by block, and the guide says so (user decision, 2026-12-30)."

10. **Run the checks** in Verification.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/cli.cove` |
| Modify | `lib/std/string.cove` |
| Modify | `tests/std/source/cli_test.cove` |
| Modify | `tests/std/source/string_test.cove` |
| Modify (generated) | `docs/api/std/cli.md`, `docs/api/std/list.md`, `docs/api/std/string.md` |
| Modify | `docs/examples/timeit.md`, `docs/examples/topwords.md` |
| Modify | `docs/std/cli.md`, `docs/std/string.md`, `docs/std/slice.md`, `docs/std/hash.md` |
| Modify | `docs/releases.md` |
| Modify | `.agents/ssot/std-cli.md`, `.agents/ssot/strings.md`, `.agents/ssot/hashing.md` |

---

## Expected Behaviour

| Case | Result | Tested by |
| --- | --- | --- |
| `extend_args` with `-v`, an empty argument, `--` and `x y`, on a list that holds `tool` | five elements in order, each a view into `argv` | `cli_test` |
| `extend_args` with the empty slice that `rest()` gives at the end, its `data` null | success, the list unchanged | `cli_test` |
| `extend_args` that cannot make room | `OUT_OF_MEMORY`, the list unchanged | `cli_test` |
| `as_slice_mut()` on an empty `String` | length 0 | `string_test` |
| `as_slice_mut()` on inline text and on text in a block | the bytes in use, without the terminator; writes change the `String` | `string_test` |
| `as_slice_mut()` on a `const String` | Cove's error: `method 'as_slice_mut' is not const, so it cannot be called on a const receiver (spec 3.1)` | the general rule, already tested |
| `timeit` and `topwords` | their transcripts, unchanged | `docs/examples/*` |
| `repeat -n 2 echo hi` | `run 1`, `hi`, `run 2`, `hi`; with `-q`, `hi` twice | by hand |
| `repeat nosuch` | `run 1`, then `repeat: nosuch: No such file or directory` on the standard error, status 1 | by hand |

---

## Verification

- `make test ONLY='std* api-docs api/* fmt/std docs/std/* docs/examples/* site'` passes. `api/*` compiles and runs the two new doc examples, and finds API pages that are not up to date.
- One full `make test` at the end. `make test-checked` is not needed, since nothing under `src/` changes.
- The two rows marked "by hand", with the program of `docs/std/cli.md` saved as `repeat.cove`.
- `git diff --numstat main -- lib` shows at most 80 net lines, and `git diff --stat main -- src` prints nothing.
- `python3 tools/docs/prose_check.py docs/std/cli.md docs/std/string.md docs/std/slice.md docs/std/hash.md docs/releases.md` lists no new paragraph over 150 words and no new sentence over 40.

---

## Documentation Impact

Steps 4 to 9 hold every change. These need none:

- `README.md` and `docs/std/README.md` list modules, not functions.
- The tour gives the walk over the arguments and links the guide for the rest.
- `docs/from-c/` has rows for `getopt_long`, `fork` and `execvp`, which stay right.
- The spec and the rationale: no rule of the language changes.

---

## Critical Files

- [lib/std/fmt.cove:1034](lib/std/fmt.cove#L1034): the precedent, an impl of a `std` type in another module.
- [lib/std/list.cove:428](lib/std/list.cove#L428): `as_slice_mut`; `reserve` is at line 719 and `extend` at line 850.
- [lib/std/cli.cove:266](lib/std/cli.cove#L266): `rest()`.
- [docs/conventions/doc-comments.md](docs/conventions/doc-comments.md): the layout of the two doc comments.

---

## Non-Goals

- A conversion of `Slice<char *>` where a `Slice<const Str>` is wanted, or an implementation of `ToStr`. The user keeps `ToStr` deferred.
- `[]` on `String`, by the user's decision, and an `as_slice()` on it.
- Hashing block by block with `rapidhash` or `siphash13`, an `insert_all` for `BitSet`, a scalar `sqrt` in `std::math`, another result for `Set::insert`, and a `Str` conversion for `printf`: all rejected in the request for this plan.
- Reporting lost output in the example programs, which the plan `examples-report-lost-output` does.

---

## Notes

[^free-function]: A free function, `append_args(&command, args.rest())`, was tried and works as well.
    It goes against the convention, whose exceptions are functions on text or on a slice, and functions that need their module's name. The method also needs no name in the import list: `timeit` keeps `import std::cli { Arg, Args };`. Like every method, its name is taken on `List<Str>` in each program that contains `std::cli`, and `extend_args` is unlikely to clash.

[^cost]: Measured with a program that only walks `Args`: a `cove build` at `-O2` gets 456 bytes of code more, the unused method, and the same 10 C files. A `cove build --release` gets the same size as before, since link-time optimization removes what nothing calls.
