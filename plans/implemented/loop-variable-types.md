# Loop Variable Types — Implementation Plan

## Overview

Many loops in std, and most loops in the examples of its doc comments, index an array with an `int`. Cove's own convention says "`size_t` for sizes and indexes" ([docs/conventions.md:669](../docs/conventions.md#L669)). This plan brings the loops of `lib/`, of its doc comments' examples and of the guide pages in line, and writes the rule for loops into the conventions page.

`lib/` has 160 loops of the form `for (int i = …`. 65 become `size_t`: 18 in code and 47 in examples. 95 stay `int`. In the guide pages 9 of 32 change. Eleven other index variables, limits and declarations change with them. Nothing changes in behaviour, and no function gets slower.[^measured]

**Size budget (hard), added lines**, a changed line counting as one, by the commands in Verification:

| | Lines |
|---|---|
| `lib/`, code | **21** |
| `lib/`, code and doc comments together | **91** |
| `docs/std/`, `docs/build/` | **11** |
| `docs/conventions.md` | **12** |
| `.agents/ssot/` | **8** |

`docs/api/` is generated and has no budget. `src/`, `tests/` and `tools/` do not change. A prototype of every edit in `lib/` and the guide pages has exactly the first three counts.

---

## Architecture Decisions

The user decided:

- `size_t` where the variable is an index;
- `int` for loops that count attempts, days or ids, and for loops whose limit is an `int` from C;
- `for (size_t i = n; i-- > 0;)` for counting down;
- the rule goes into the conventions page.

Everything else below is a choice of this plan.

### The rule

Ask these questions in order. The first that answers decides.

1. Does the loop use the variable in a subscript, or pass it as a `size_t`, be it an index or a size? If not, it stays `int`.
2. Does the code need the variable as an `int`? It does when it stores or passes the variable as one, when the variable can be negative, or when the limit is an `int` that other code gives. Then it stays `int`, without a cast.
3. Otherwise it is a `size_t`.

| Loop | Type | Why |
|---|---|---|
| `for (… i < 3; i++) { sum += readings[i]; }` | `size_t` | only picks elements |
| `… printf("page %d is %s", i, …resident[i]…)` | `size_t` | printing needs no `int`: write `%zu` |
| `… width <= 3; width++) { line.resize(width, 7); }` | `size_t` | a size, passed as a `size_t` |
| `… squares[i] = i * i;`, an array of `int` | `int` | the value is stored as an `int` |
| `… i < argc; i++) { … argv[i] … }` | `int` | the limit is an `int` that C gives |
| `… stdlib::free(found[i]);`, up to `scandir`'s result | `int` | the same |
| `… i < 1000; i++) { out.write("tick\n"); }` | `int` | picks nothing, counts repetitions |
| `… size <= 64; size *= 2) { printf(" %d", size); }` | `int` | only printed |
| `… day <= 30; day++) { visits.push(day); }` | `int` | picks nothing, a value |

An `int` limit that exists only to count elements is not "given by other code". It becomes a `size_t` with its loop: the parameter `count` of `write_digits` and `read_digits`, the field `count` of an example's `Sum`, and the example variable `days`.

The same rule holds for an index declared outside a `for` loop, such as `nearest` or `count` in `words[count++]`.

### Imports: only where the compiler asks for one

An example that changes gets `import std::types { size_t };`, as the first of its imports, only where `size_t` is not visible already. Many modules pass `size_t` on when they are imported whole, such as `std::io`, `std::string`, `std::list` and `std::libc::io`. The precedent is the example of `open_memstream` ([lib/std/libc/io.cove:2145](../lib/std/libc/io.cove#L2145)), which uses `size_t` with no import of its own.[^imports]

14 of the examples need the import. The tables below mark them **import**. An example's limit of 12 lines counts the lines after the imports, so the import costs no room there.

### No check in `make test`

No check keeps the rule. Question 2 is a judgement about what the code means, and the compiler's index does not record the type of a subscript. A check would need a list of exceptions as long as the keep tables below. One part is checked already: `api/examples` compiles every example with `-Wextra -Werror`, so a `size_t` compared with an `int` variable fails there.[^check]

---

## Ordered Implementation Steps

Line numbers are those of `main` at `0beb03dc`. The branch `feature/size-zero-elements` moves some of them, so find each place by its function and variable. In a file, work from the last line to the first. "Loop" in a table means: replace `for (int` by `for (size_t`, and nothing else.

### 1. Build std's tests before the change

Do this first, for step 7. Build the release compiler with `make PROFILE=release`, then:

```sh
export S=$(mktemp -d)
mkdir $S/tests && cp -r tests/std/cove.project tests/std/source $S/tests/
COVE=$PWD/build/release/cove
(cd $S/tests && $COVE test --release --no-debug-info --cflag -fno-lto | tail -1)
cp $S/tests/build/release-test/std-tests $S/before
```

### 2. Code of `lib/std`: 18 loops, 3 declarations

| File | Function | Lines | Change |
|---|---|---|---|
| `hash.cove` | `mix_blocks` | 413 | loop |
| `hash.cove` | `_fold_long` | 652, 665 | loop, twice |
| `hash/crc32/portable.cove` | `step` | 646 | loop |
| `hash/crc32/portable.cove` | `update` | 708 | loop |
| `map/group/portable.cove` | `load` | 104 | loop |
| `math.cove` | `_sincos_libm` | 397 | loop |
| `math.cove` | `sincos` of `T<4>` | 1504 | loop |
| `math.cove` | `_quat_of_rotation` | 2144, 2146 | `size_t biggest = 3;`, and the loop |
| `math.cove` | `store_packed` | 2256, 2257 | loop, twice |
| `math.cove` | `slerp_fast` of `Quat<T>`, of `Quatd` | 3853, 4115 | `for (size_t i = 8; i-- > 0;) {`, twice |
| `math/arrays/portable.cove` | `normalize_f`, `normalize_d` | 103, 238 | loop, twice |
| `random.cove` | `Rng::make` | 99 | loop |
| `time.cove` | `write_digits` | 415, 416 | parameter `size_t count`; `for (size_t i = count; i-- > 0;) {` |
| `time.cove` | `read_digits` | 435, 439 | parameter `size_t count`, and the loop |

Every caller of `write_digits` and `read_digits` in `time.cove` passes a literal, so none changes. No file needs a new import.

Check: `build/release/cove check` of a file that holds `import std::math; import std::hash; import std::time; import std::random; import std::map; int main() {}` prints nothing.

### 3. Examples in the doc comments of `lib/std`: 47 loops

| File | Example of | Lines | Change |
|---|---|---|---|
| `bench.cove` | `keep` | 407 | loop |
| `fmt.cove` | `append_double`, `Builder::append_int`, `Builder::append_float` | 965, 1240, 1375 | loop, in each |
| `hash/crc32/portable.cove` | `update` | 687 | loop |
| `io.cove` | `Fd::close` | 822 | loop |
| `libc/ctype.cove` | `isprint` | 273 | loop |
| `libc/io.cove` | `fputs`, `putc_unlocked` | 745, 983 | loop, in each |
| `libc/math.cove` | `roundeven`, `nan`, `fmax`, `fmaximum`, `fmaximum_mag`, `fminimum_mag_num`, `isgreater` | 1435, 1757, 1978, 2042, 2106, 2266, 2848 | loop and **import**, in each |
| `libc/stdlib.cove` | `random` | 1546 | loop (the second; the first, over `long i`, stays) |
| `libc/stdlib.cove` | `srandom` | 1573, 1576, 1581 | loop, three times |
| `libc/stdlib.cove` | `drand48_r` | 1905 | loop |
| `libc/time.cove` | `asctime_r` | 361 | loop |
| `list.cove` | `List::clear` | 1079 | loop, over `width` |
| `math.cove` | `Vector::min` | 814 | loop, **import** |
| `math.cove` | `Vec3f::length_all` | 1753, 1757 | `size_t nearest = 0;`, loop, **import** |
| `math.cove` | `identity` of `T<4,4>` | 2430 | loop, **import** |
| `math/arrays/portable.cove` | `length_f` | 148 | loop |
| `mem/arena.cove` | `Arena::make_n` | 350 to 353 | `size_t days = 31;`, `arena.make_n<double>(days)` without its cast, loop |
| `posix/mman.cove` | `mincore` | 575, 576 | loop, and `"page %zu is %s memory\n"` |
| `posix/netdb.cove` | `gethostent`, `getaddrinfo_a` | 501, 2794 | loop, in each |
| `posix/socket.cove` | `sendmsg`, `isfdtype`, `recvmmsg`, `sendmmsg` | 877, 1365, 1406, 1461 | loop, in each |
| `posix/socket.cove` | `sendto` | 914, 925 | loop, twice |
| `random.cove` | `Rng::fraction_float` | 290 | loop |
| `string.cove` | `String::append`, `String::clear`, `Builder::len` | 1052, 1206, 1814 | loop, in each |
| `string/search/portable.cove` | `find_pair` | 243 | loop |
| `test.cove` | `checkf` | 414 | loop |
| `thread.cove` | `Task::run` | 87 | loop, **import** |
| `thread.cove` | `Thread` | 122 to 145 | field `size_t count;` of `Sum`, three loops, **import** |

### 4. Index variables of examples outside a `for` loop

| File | Example of | Line | Change |
|---|---|---|---|
| `libc/ctype.cove` | `isxdigit` | 408 | `size_t digits = 0;`, **import** |
| `libc/string.cove` | `strtok` | 802 | `size_t count = 0;` |
| `posix/unistd.cove` | `execv` | 657 | `size_t count = 4;` |
| `thread.cove` | `Mutex::unlock` | 656 | field `size_t count;` of `Jobs`, **import** |

Check after steps 2 to 4: `grep -rnE 'for \(int \w+ = ' lib --include='*.cove' | grep -vc 'walk.next'` prints 95. If an example's compile names a missing `size_t` that this plan does not mark **import**, add the import and note it.

### 5. Guide pages

| File | Lines | Change |
|---|---|---|
| `docs/std/deque.md` | 43, 44, 63 | loops over `y`, `x` and `m`. The later `int y = cell / WIDTH;` and `int x` stay: a step from them can reach -1 |
| `docs/std/error.md` | 49 | loop |
| `docs/std/heap.md` | 82 | loop |
| `docs/std/thread.md` | 46, 56 | loop, twice |
| `docs/build/commands.md` | 149, 153 | in the unformatted fence: `int sum(Point *ps,size_t n) {` and `for(size_t i=0;i<n;i++)` |
| `docs/build/commands.md` | 163, 166 | in the formatted fence: `int sum(Point *ps, size_t n) {` and the loop |

No page needs an import.

### 6. The rule in the conventions, the record, the API pages

1. In `docs/conventions.md`, section "Types and declarations", add after the bullet that starts "Use C's integer types":

    ```text
    - Give a loop's variable the type of what it holds. The same goes for an index declared outside a loop:
        - `size_t` for a variable used in a subscript, or passed as a `size_t`, be it an index or a size:
          `for (size_t i = 0; i < 3; i++) { total += prices[i]; }`. Print it with `%zu`.
        - `int` for any other small count, such as one of days, ids, attempts or repetitions.
        - `int` also for an index that the code needs as an `int`, and write no cast to make it a `size_t`. The variable is
          stored or passed as an `int`, as in `squares[i] = i * i`; or it can be negative; or its limit is an `int` that
          other code gives, such as `argc` or the result of `scandir`.
    - Count a `size_t` down with `for (size_t i = n; i-- > 0;)`, whose body sees `n - 1` first and 0 last. `i >= 0` is
      always true of a `size_t`, so a loop with that condition never ends.
    ```

2. In `.agents/ssot/code-conventions.md`, record the user's decisions, with the date, as the first paragraph of Architecture Decisions gives them. Record as this plan's choices: the order of the three questions, imports only where needed, and no check, with the reason. Then add "loop variables" to the list in the file's line of `.agents/ssot/README.md`.
3. Run `make PROFILE=release api-docs`.

### 7. Show that nothing got slower

Build the tests again and compare the machine code:

```sh
(cd $S/tests && $COVE test --release --no-debug-info --cflag -fno-lto | tail -1)
asm() {
    objdump -d --no-show-raw-insn --no-addresses "$1" |
        sed -E 's/ *#.*//; s/-?0x[0-9a-f]+\(%rip\)/X(%rip)/; s/[0-9a-f]+ <([^+>]+)[^>]*>/<\1>/' |
        awk -v RS= '!/<math_test__to_quat_round_trips/'
}
diff <(asm $S/before) <(asm $S/tests/build/release-test/std-tests) | grep '^[<>]' | grep -v 'file format'
```

Expect only lines `mov $0x…,%r8d`. They hold the line numbers that `math.cove`'s failed checks print, which move with the added imports. The two functions left out hold the inlined `_quat_of_rotation`, the one function whose machine code changes. It gets faster.[^quat]

If another instruction differs, compare that function with `std::bench` before going on. Keep `int` in it when `size_t` is slower, with a comment that says so.

---

## What stays `int`

The worker changes none of these. The lists are complete for `lib/` and the guide pages.

### In `lib/std`: the variable picks no element (76 loops)

| File | Function or example |
|---|---|
| `hash.cove` | `sip_rounds` (code; `count` is a number of rounds) |
| `deque.cove`, `heap.cove`, `set.cove` | `Deque::reserve`; `Heap::reserve`; `Set::reserve` |
| `fs.cove`, `net.cove`, `ops.cove`, `os.cove`, `pool.cove` | `open`; `TcpListener`; `Mul::mul`; `wait_any`; `Pool::at` |
| `io.cove` | `Mode`, `FileWriter`, `File::write_byte`, `File::rewind` |
| `libc/io.cove` | `fflush_unlocked`, `setvbuf`, `putchar`, `putchar_unlocked`, `ferror`, `flockfile`, `open_memstream` (lines 321, 399, 1017, 1050, 1602, 2067, 2145) |
| `libc/math.cove`, `libc/time.cove` | `fabs`, `jn`; `clock`, `clock_nanosleep` |
| `libc/stdlib.cove` | `rand`, `drand48`, `mrand48` |
| `libc/varargs.cove` | all five loops: the limit is a C variadic function's `int` count |
| `list.cove` | the other 14: `List::reserve`, `List::push`; `SmallList`'s `make`, `len`, `push`, `last_mut`; `SegmentedList` itself, its `len`, `at`, `at_mut`, `push`, `clear`, `iter`; `SegmentedIter` |
| `map.cove`, `ordered.cove` | `Map::capacity`, `Map::reserve`; `OrderedMap::iter_from`, `OrderedSet::remove` |
| `math.cove` | `Vector::sin_fast`, `identity` of `T<2,2>`, `Quat::normalize` |
| `mem.cove`, `mem/arena.cove` | `Allocator`; `Arena`, `Arena::release`, `Arena::make`, `Builder` (two), `Builder::data_mut`, `Builder::len`, `Builder::push`, `Ref` |
| `posix/signal.cove` | `sigqueue` |
| `random.cove` | the examples of `Rng::make`, `bits`, `below`, `fraction` |
| `string.cove` | `String::reserve`, `Builder::reserve` |
| `thread.cove`, `time.cove` | `Mutex`, `Condition::wait`, `Condition::signal`, `load`, `fetch_sub`; `sleep` |

### In `lib/std`: an index that the code needs as an `int` (19 loops)

| Place | Why |
|---|---|
| `bench.cove`, `print_result` (code) | a variant's number is an `int` in all of the module: -1 before the first, and `variant()` returns it |
| `os.cove`, `add_file_actions` (code) | the index is also the descriptor passed to `posix_spawn_file_actions_adddup2` |
| `libc/io.cove`, `ftello` | the number is written to the file and read back into an `int` |
| `libc/math.cove`, `isless` | the loop's value goes to `best`, which starts at -1 |
| `mem/arena.cove`, the module's example; `posix/mman.cove`, `mprotect`; `thread.cove`, `Thread::join` | `squares[i] = i * i`, or the same with `table` |
| `random.cove`, `Rng::shuffle` (two) | `deck[i] = i`, and `deck[i] != i` |
| `sort.cove`, `sort_stable_scratch`; `thread.cove`, `fence` | `samples[i] = 59 - i`; `self.rows[i] = i * 10` |
| `posix/dirent.cove`, five loops: `alphasort`, `scandir`, `scandirat`, `versionsort`, `alphasort64` | the limit is `scandir`'s `int` result |
| `posix/unistd.cove`, `getgroups`, `group_member` | the limit is `getgroups`' `int` result |
| `posix/in.cove`, `inet6_rth_getaddr` | C's limit and C's parameter are both `int` |

### In `lib/std`: indexes that are no `int` loop

| Place | Why |
|---|---|
| `fmt.cove`: `n`, `k`, `t`, `bcd_size`, `exp10`, `len`, `chunk_len` | digit counts and exponents of the ported algorithms, some negative |
| `list.cove`, shelf numbers `t` and `b`; `string/search/portable.cove`, `bit` | bit positions, computed from `__builtin_clzll` |
| `bench.cove`, `v` in `next` | the variant's number, as above |
| `libc/stdlib.cove`, `random`, `long i` and `long j` | computed with `random`'s `long` |
| `libc/io.cove`, `counts[c]`; `posix/unistd.cove`, `target[length]` | the value C returns, `int` and `ssize_t` |
| `posix/unistd.cove`, `profil`, `unsigned i` | picks no element, a value |

### In the guide pages (23 loops)

| Page | Why |
|---|---|
| `docs/editors/refactoring.md` (4), `docs/rationale/supported-c.md` (2), `docs/spec/7-6-named-variadic-parameters.md`, `docs/tour.md`, `docs/std/io.md:383`, `docs/std/math.md`, `docs/std/mem.md` (3), `docs/std/slice.md`, `docs/std/thread.md:28`, `docs/from-c.md:334` | the variable picks no element |
| `docs/rationale/deferred-statements.md` (2) | `squares[i] = (long)i * i`; the second fence is the C generated from the first |
| `docs/std/io.md:113` | the limit is `argc` |
| `docs/std/list.md:51`, `:239` | pushed into a `List<int>`; stored as a node's `int id` |
| `docs/from-c.md:140`, `docs/spec/7-3-one-declarator-per-declaration.md:17` | they quote C that Cove rejects |

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `lib/std/bench.cove`, `fmt.cove`, `hash.cove`, `io.cove`, `list.cove`, `math.cove`, `random.cove`, `string.cove`, `test.cove`, `thread.cove`, `time.cove` |
| Modify | `lib/std/hash/crc32/portable.cove`, `map/group/portable.cove`, `math/arrays/portable.cove`, `mem/arena.cove`, `string/search/portable.cove` |
| Modify | `lib/std/libc/ctype.cove`, `libc/io.cove`, `libc/math.cove`, `libc/stdlib.cove`, `libc/string.cove`, `libc/time.cove` |
| Modify | `lib/std/posix/mman.cove`, `posix/netdb.cove`, `posix/socket.cove`, `posix/unistd.cove` |
| Modify | `docs/std/deque.md`, `error.md`, `heap.md`, `thread.md`; `docs/build/commands.md` |
| Modify | `docs/conventions.md` |
| Modify | `.agents/ssot/code-conventions.md`, `.agents/ssot/README.md` |
| Generate | `docs/api/` |

## Expected Behaviour

No program behaves differently, so no test is added. The existing tests cover each change:

| Changed | Covered by |
|---|---|
| hashes, CRC-32, the map's portable group | `tests/std/source/hash_test.cove`, `hash/crc32_test.cove`, `map_test.cove` |
| `slerp_fast`, `store_packed`, `to_quat`, `sincos`, `normalize_all` | `math_test.cove` |
| `write_digits`, `read_digits`, both directions | `time_test.cove` |
| every example, compiled with `-Wextra -Werror` and run | `api/examples` |
| the whole programs of the guide pages | the documents' check |

## Verification

1. `make test ONLY='std* api* fmt/std tools docs/*'` passes. `docs/*` names the checks of the documents' `cove` blocks.
2. The `grep` after step 4 prints 95.
3. `grep -rnE 'for \(size_t [^;]*; *[a-z]+ >= 0' lib docs --include='*.cove' --include='*.md' | grep -v '^docs/api'` prints nothing: no `size_t` loop tests `>= 0`.
4. `git diff <base> --numstat -- lib` adds up to at most 91 added lines, and `git diff <base> -U0 -- lib | grep '^+[^+]' | grep -vcE '^\+ *\*'` prints 21.
5. The comparison of step 7 prints only line numbers.
6. `python3 tools/docs/prose_check.py docs/conventions.md` names no new sentence over 40 words.

## Documentation Impact

`docs/conventions.md` states the rule, `docs/api/` is generated again, and five guide pages change their code. The spec, the tour, the rationale and the README state nothing about loop variables.

## Potential Challenges

- **`feature/size-zero-elements` edits `list.cove` and `mem/arena.cove` too**, in other lines. Both branches generate `docs/api/`, so after a rebase run `make PROFILE=release api-docs` rather than merging those pages.
- **`biggest` in `_quat_of_rotation` is also a `switch`'s value.** A `switch` takes a `size_t`, so its cases stay as they are.
- **The last index of `slerp_fast` was 7 and the new start is 8.** 8 is the length of `EBERLY_U_F` and the other tables, and the body still sees 7 first.

## Critical Files

- [docs/conventions.md](../docs/conventions.md), "Types and declarations" and "Examples and Markdown".
- [lib/std/heap.cove:186](../lib/std/heap.cove#L186) and [lib/std/sort.cove:160](../lib/std/sort.cove#L160): std's existing `size_t` loops that count down, the precedent for `i-- > 0`.
- [.agents/ssot/code-conventions.md](../.agents/ssot/code-conventions.md).

## Non-Goals

- **`tests/` and `bench/`.** The request is about std as an example to readers. New code there follows the conventions page.
- **The examples of keywords and builtins in `src/lex/words.h`,** which hover shows. They are part of the compiler, not of std. The report asks the user about two of them.
- **A compiler warning for an `int` index.** It would warn about the 19 loops that are right as they are.

## Notes

[^measured]: Every edit was made in a throwaway worktree and std's tests were built before and after, with clang 20 at the release flags (`-O2`, `-DNDEBUG`), link-time optimization off so that functions stay apart. That was repeated with `-march=x86-64-v3` and with `-DCOVE_STD_NO_RUNTIME_SIMD`. Each time the hashes, the CRC-32, the map's group, the time functions, `slerp_fast` and the random seeding came out as the same instructions. All the loops over a fixed count are unrolled, so the variable's type leaves no trace. The tests, and all 1,463 examples, passed.

[^imports]: Adding the import to every changed example was the other choice. It would add about 26 imports that the compiler does not need. The prototype was built without imports, and the 14 are those the compiler asked for.

[^check]: The index of `cove check --index` has a declaration's type and each use of its name, but not whether a use is inside a subscript. Recording that for a check with 19 hand-kept exceptions is not worth its cost.

[^quat]: `Mat3f::to_quat` on random rotations, best of 60 passes, five runs each, on this machine. Over 262,144 matrices: 16.0 to 17.6 ns before, 14.1 to 14.3 ns after; with `x86-64-v3` 14.9 to 15.9 and 13.4 to 14.2 ns. Over 4,096 matrices, whose order the processor learns: 15.0 and 4.5 ns. With an `int`, clang picks the biggest component by conditional moves; with a `size_t`, by branches. Changing only the loop's variable and leaving `biggest` an `int` keeps the old code and speed.

## Implementation Notes

- **Two hover examples joined the scope** (user decision, 2026-12-25, after the plan was written): the examples of the `for` keyword and of `__builtin_unpredictable` in `src/lex/words.h` index with `size_t` and import it, 4 added lines outside the budget. The `goto` example, found by the audit, follows the same rule: 1 added and 2 changed lines, not named by the user. `api/word-examples` covers them. The Non-Goals and the budget's "`src/` does not change" hold for the rest of `src/`.
- **Step 7's comparison** gave 45 lines `mov $0x…,%r8d` on each side and nothing else. Its build, with `-fno-lto`, fails one test before and after the change alike, `math_test::the_sine_kernels_run_their_fma_copy_where_the_processor_has_it`; the same test passes in every std run of `make test`, which keep link-time optimization.
