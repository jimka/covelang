# std::list Rename — Implementation Plan

## Overview

std's growable-array container gets a name that cannot be read as one of the vector types of `std::types::vector` (`Vec2f`…`Vec4u`, `Vec16u8`…`Vec4f64`). `Vec<T>` becomes `List<T>`, `SmallVec<T, C>` becomes `SmallList<T, C>`, and the module `std::vec` ([lib/std/vec.cove](../lib/std/vec.cove)) becomes `std::list` (`lib/std/list.cove`). Its reference page [docs/std/vec.md](../docs/std/vec.md) becomes `docs/std/list.md`. Fields, methods, the capacity types `Cap4`…`Cap32`, `MIN_CAPACITY`, `grow` and all behaviour stay as they are. The vector type names keep theirs.

This is a rename and nothing else: no logic changes, no line of code is added or removed. The edit touches 40 files: 6 move (`git mv`; the diagnostics directory holds two of them), 34 change in place. In those files about 345 spellings of the old names change (`Vec`, `SmallVec`, `std::vec`, `vec::`, `std__vec__Vec__…`, `vec.cove`, `vec.md`, `vec_test`, `std_vec`), plus about 20 uses of the word "vector" that mean the container. Users' own types named `Vec` in tests and examples stay.

Every path and line number below is as on `main` at 1131f03a.

**Size budget (hard), counted by `## Verification`'s size formula (lines added in `git diff -M main`, where a changed line counts once):**[^budget]

- **source** (`lib/std`, `editors/vscode/debugger`, `src`): at most **55 changed lines**, all names, comments and docstrings; **0 lines of logic**;
- **in all**, tests, documents and `.agents/ssot` included: at most **250 changed lines**;
- `lib/std/list.cove` keeps exactly 253 lines, so that `List`'s and `SmallList`'s `at` asserts stay at lines 84 and 179.

---

## Decisions Made by the User

2026-12-04. Step 6 records it in `.agents/ssot/containers.md`.

1. `Vec<T>` is renamed `List<T>`, `SmallVec<T, C>` is renamed `SmallList<T, C>`, and `std::vec` is renamed `std::list`, with `lib/std/list.cove` and `docs/std/list.md`. The reason: avoid confusion with the `Vec…` vector type names of `std::types::vector`, which keep their names. Fields, methods, capacity types and behaviour do not change.

---

## Architecture Decisions

### One name per module, in every file named after it

The module's files and tests keep the shape every std module has, one name throughout. `std::pool` shows it: [lib/std/pool.cove](../lib/std/pool.cove), [docs/std/pool.md](../docs/std/pool.md), [tests/std/source/pool_test.cove](../tests/std/source/pool_test.cove).[^precedent] So all five files named after `vec` move:

| From | To |
| --- | --- |
| `lib/std/vec.cove` | `lib/std/list.cove` |
| `docs/std/vec.md` | `docs/std/list.md` |
| `tests/std/source/vec_test.cove` | `tests/std/source/list_test.cove` |
| `tests/project/test_std_vec.sh` | `tests/project/test_std_list.sh` |
| `tests/diagnostics/std_vec_must_use/` | `tests/diagnostics/std_list_must_use/` |

The test functions whose names say `vec` say `list` too: `a_heap_vec_doubles_and_pops` becomes `a_heap_list_doubles_and_pops`, `a_small_vec_spills_again_after_free` becomes `a_small_list_spills_again_after_free`, and so on.

### The C names follow from the mangling rule, with nothing to add

The compiler has no rule of its own for std's container.[^no-language-item] The module prefix `std__list` and the instance names come from the mangling and generic-name rules (spec 3.6, 8.5), so they change by themselves. Tests and documents that spell the C names are updated to the new spellings:

| Cove | C name |
| --- | --- |
| `std::list::List<int>` | `std__list__List__int` |
| `std::list::SmallList<int, struct Cap4>` | `std__list__SmallList__int__std__list__Cap4` |
| `std::list::List<int>::push` | `std__list__List__push__int` |
| the module's C file in a project build | `c/std__list.c` |

A build's names file (`<executable>.cove-names`) lists the same pairs, for example `type	std__list__List__int	std::list::List<int>	62`. The debugger printers pick the containers out by the Cove-name prefixes `std::list::List<` and `std::list::SmallList<` (`ELEMENTS` in both debugger scripts).[^proto]

### No alias for the old names

There is no `Vec` typedef and no `std::vec` module left behind (plan choice). Cove is pre-release, and this is the smallest design.[^no-alias] A program that still writes `import std::vec;` gets module search's existing error, which names the file it looked for:

```text
old.cove:1:1: error: cannot find module 'std::vec' (looked for '…/lib/cove/std/vec.cove')
```

### "vector" meaning the container becomes "list"

Doc comments and prose that call the container "the vector" say "the list": `/** An empty list that allocates from alloc. */`. Hover and completion show those comments, so they would otherwise bring back the confusion the rename removes.[^vector-prose] "vector" stays wherever it means a vector type: "a 32-byte vector type" (docs/std/vec.md:154) and `/** A vector of 8 floats … */` (tests/std/source/vec_test.cove:466). Rust's `Vec`, named in lib/std/vec.cove:18, stays too.

### A sed script for the files that name only std's container, hand edits for the rest

In 35 of the files, every match of the old names is std's container. They get one sed script (step 2), which the prototype ran on those files with no wrong match.[^proto] Five other files also hold users' own `Vec` types or historical text, and they get hand edits at the lines step 4 lists: `docs/rationale.md`, `docs/spec.md`, `docs/from-c.md`, `NOTES.md` and `tests/profile/hello.cove-names`. `docs/build.md` gets both: the script, and one hand edit.

### Users' own `Vec` types, and history, stay

These are not std's container, so they keep their names:

- Users' own structs and C typedefs named `Vec` in tests and examples: `tests/run/const_methods`, `tests/run/generic_results` (a user module `vec`), `tests/run/c_headers`, `tests/run/c_macros`, `tests/diagnostics/const_methods`, the `VEC(T)` macro headers, `test_const_methods.sh`, `test_generics.sh`, `test_generic_results.sh` and `test_index.sh`.
- The profiling fixtures' `geo::Vec::weight` (`tests/profile/`, `tests/run.sh:245`, `docs/profiling.md:48`).
- The spec's and From C's own examples: `struct [[export("vec")]] Vec<T>` (docs/spec.md:353, docs/from-c.md:112), `pop` of `impl<T> Vec<T>` in module `box` (docs/spec.md:1316), and `size_t vec_len(const Vec *v)` (docs/from-c.md:202).

`plans/implemented/` and `research/` are records kept as written (CLAUDE.md), and so is the `std::vec` row of NOTES.md's merged-plans table (NOTES.md:34). That row names the merged branch `feature/std-vec` and links `plans/implemented/std-vec.md`.

---

## Public API

```cove
// before                                  // after
import std::vec { Vec, SmallVec, Cap8 };   import std::list { List, SmallList, Cap8 };
Vec<int> v = {};                           List<int> v = {};
SmallVec<int, Cap8> s = {};                SmallList<int, Cap8> s = {};
vec::Error e = v.push(1);                  list::Error e = v.push(1);
vec::grow(…);                              list::grow(…);
vec::MIN_CAPACITY                          list::MIN_CAPACITY
```

Every member keeps its name and signature: `make`, `len`, `capacity`, `data`, `at`, `reserve`, `push`, `pop`, `clear` and `free`, the fields `_data`, `_len`, `_cap`, `_alloc`, `_small` and `_heap`, the capacity types `Cap4`, `Cap8`, `Cap16` and `Cap32`, and the passed-on `size_t` and `Error`. `std::pool`'s `Pool<T>` keeps its slots in a `List<Slot<T>>`, and `std::string` calls `list::grow`.

---

## Ordered Implementation Steps

Work in the feature worktree. Every command below runs from its root.

### 1. Move the five files

```sh
git mv lib/std/vec.cove lib/std/list.cove
git mv docs/std/vec.md docs/std/list.md
git mv tests/std/source/vec_test.cove tests/std/source/list_test.cove
git mv tests/project/test_std_vec.sh tests/project/test_std_list.sh
git mv tests/diagnostics/std_vec_must_use tests/diagnostics/std_list_must_use
```

Check: `git status --short | grep -c '^R'` prints 6 (the diagnostics directory holds two files).

### 2. Rename the spellings in the files that name only std's container

Write this script to the scratch directory as `rename.sed` (GNU sed, `-E`):

```text
s/SmallVec/SmallList/g
s/Rust's Vec/Rust's V_E_C/g
s/\bVec\b/List/g
s/\bVec__/List__/g
s/__Vec__/__List__/g
s/Rust's V_E_C/Rust's Vec/g
s/std::vec\b/std::list/g
s/std__vec\b/std__list/g
s/\bvec::/list::/g
s/\bvec\.md/list.md/g
s/\bvec\.cove/list.cove/g
s/\bvec_test\b/list_test/g
s/_vec_/_list_/g
s/_vec\b/_list/g
```

The `\bVec__` and `__Vec__` lines catch the C names, since `\bVec\b` does not match inside `std__vec__Vec__push__int`. The `Rust's` lines keep "Rust's Vec" in lib/std/list.cove:18.

| Before | After |
| --- | --- |
| `import std::vec { Vec, SmallVec, Cap4 };` | `import std::list { List, SmallList, Cap4 };` |
| `'break std__vec__Vec__push__int'` | `'break std__list__List__push__int'` |
| `for function in Vec__push Vec__reserve SmallVec__push SmallVec__reserve; do` | `for function in List__push List__reserve SmallList__push SmallList__reserve; do` |
| `[[test]] void a_counted_small_vec_fails_inline_…()` | `[[test]] void a_counted_small_list_fails_inline_…()` |
| `"/std/vec.cove:84: at: assertion failed: i < self._len"` | `"/std/list.cove:84: at: assertion failed: i < self._len"` |

Run it, with `sed -i -E -f rename.sed`, on exactly these 35 files and no others:

- `lib/std/list.cove`, `lib/std/pool.cove`, `lib/std/string.cove`
- `src/backend/c_statements.cpp` (the comment at line 526)
- `editors/vscode/debugger/cove_gdb.py`, `editors/vscode/debugger/cove_lldb.py`
- `tests/std/source/list_test.cove`, `tests/diagnostics/std_list_must_use/main.cove`, `tests/diagnostics/std_list_must_use/expected.txt`
- `tests/project/test_std_list.sh`, `test_asserts.sh`, `test_debug_info.sh`, `test_mocks.sh`, `test_cove_test.sh`, `test_vscode.sh` (all in `tests/project/`)
- `docs/std/list.md`, `docs/std/README.md`, `docs/std/pool.md`, `docs/std/string.md`, `docs/std/bench.md`, `docs/std/libc.md`
- `docs/tour.md`, `docs/build.md`, `docs/editors.md`, `mkdocs.yml`, `README.md`, `ARCHITECTURE.md`, `CLAUDE.md`, `ROADMAP.md`
- `.agents/ssot/README.md`, `containers.md`, `asserts.md`, `editor-support.md`, `pools.md`, `strings.md` (all in `.agents/ssot/`)

`docs/build.md` is in this list for line 94. Its line 224 gets a hand edit in step 4.

Check: `git diff -M --numstat main | awk '{a += $1} END {print a}'` prints about 190.

### 3. "vector" meaning the container

- `lib/std/list.cove`: every `vector` in the file means the container. Run `sed -i -E 's/\bvector\b/list/g' lib/std/list.cove`. That changes lines 18, 70, 76, 79, 135, 138, 165, 171, 174, 238 and 242.
- `tests/std/source/list_test.cove:413`: "the vector is inline again" → "the list is inline again". Line 466 stays.
- `docs/std/list.md:146`: "a vector that is the arena's latest allocation" → "a list that is …". `:152`: "than a heap vector per list" → "than a `List` on the heap per list". Line 154 stays.
- `tests/project/test_std_list.sh:8`: "the vector's address" → "the list's address".
- `docs/std/bench.md:118`: "a longer vector each" → "a longer list each".
- `editors/vscode/debugger/cove_lldb.py:198`: "A vector always offers children" → "A list always offers children".

Check: `grep -n 'vector' lib/std/list.cove` prints nothing.

### 4. Hand edits in the files that also hold other `Vec`s

Change only the listed lines. The step 2 script applies to the spellings on them. Leave every other `Vec` in these files alone.

- `docs/rationale.md`
    - 1171: `std__vec__Vec__at__int` → `std__list__List__at__int`.
    - 1344: `` `Vec<long>` `` → `` `List<long>` ``.
    - 1384: `` `std::vec` `` → `` `std::list` ``.
    - 1406: `` `std::vec` ``, "the vector's fields", "the vector's address" (twice), `` `Vec` ``, `` `SmallVec` `` and "than a heap vector per list" → `` `std::list` ``, "the list's fields", "the list's address", `` `List` ``, `` `SmallList` ``, "than a `List` on the heap per list". "eight million small vectors" (the arena's measurement) and "a container of 32-byte vectors" stay.
    - 1408: `` `Vec` ``, `` `SmallVec` `` (twice), `` `std::vec` `` (twice) → `` `List` ``, `` `SmallList` ``, `` `std::list` ``.
    - 1426: "takes the vector's address" → "takes the list's address".
    - 1427: "every small vector" → "every small list"; "than heap vectors" → "than lists on the heap".
    - 1429: `` `SmallVec<int, 8>` `` → `` `SmallList<int, 8>` ``.
    - After 1429, add one bullet: ``- `Vec<T>` and `std::vec`, Rust's names for the growable array: `std::types` names its vector types `Vec4f`, `Vec16u8` and the like, so `Vec<T>` read as one of them.``
- `docs/spec.md`: 855 (`` `Vec<T>`'s method `at` ``), 858 (`".../std/vec.cove"`) and 861 (`` an empty `Vec` `` and `.../std/vec.cove:84`) → `List<T>`, `list.cove`, `List`. Lines 353 and 1316 stay.
- `docs/from-c.md`: 191 (`` `Vec<int>` with `push`, `import std::vec;` `` → `` `List<int>` with `push`, `import std::list;` ``), and 240, 242, 244, 251, 255 of the `// fill.cove` example (`import std::list { List };`, `list::Error`, `List<int>`). Lines 95–112, 174, 200–202, 215 and 226–228 stay.
- `docs/build.md:224`: `cove test --watch --filter vec` and `cove test --filter vec` → `--filter list`, which matches the renamed tests.
- `NOTES.md`: 7 (`` `std::vec` has the containers `Vec<T>` and `SmallVec<T, C>` `` → the new names), 63 (`` `SmallVec<T, N>` ``, "a vector with 8 elements inline", "than a heap vector" → `SmallList<T, N>`, "a list with 8 elements inline", "than a list on the heap") and 64 (`` `SmallVec` `` twice → `` `SmallList` ``). Line 34 stays.
- `tests/profile/hello.cove-names:12`: `type	std__vec__Vec__int	std::vec::Vec<int>	40` → `type	std__list__List__int	std::list::List<int>	40`. Line 1 (`geo__Vec__weight`) stays.

Check: `grep -c 'List' tests/profile/hello.cove-names` prints 1.

### 5. Rewrap the four lines that pass 120 columns

The renames lengthen four comment and docstring lines past 120 columns. Rewrap each within its own two lines, so no file's line count changes:

- `lib/std/list.cove:59–60`:

    ```cove
     * A growable array of T from an allocator. A zero-initialized List is empty and allocates from mem::heap; a List
     * has one owner, since a copy shares its block.
    ```

- `editors/vscode/debugger/cove_gdb.py:137–138`: end line 137 after "A SmallList", so line 138 starts "whose `_cap` is 0 keeps its elements inline in `_small`, …".
- `editors/vscode/debugger/cove_lldb.py:132–133`: end line 132 after "the length of", so line 133 starts "`_small`, while its elements are inline.".
- `editors/vscode/debugger/cove_lldb.py:156–157`: end line 156 after "keeps its elements", so line 157 starts "inline in the array `_small`, …".

Check: `wc -l lib/std/list.cove` prints 253, and `sed -n '84p;179p' lib/std/list.cove` prints both `assert(i < self._len);` lines. `awk 'length > 120' lib/std/list.cove editors/vscode/debugger/*.py` prints only line 36 of list.cove (`grow`'s signature) and line 212 of cove_lldb.py, both that long on `main` too.

### 6. Record the decision in `.agents/ssot/`

- `.agents/ssot/containers.md`: after the Decisions paragraph (line 7), add:

    > Names (user decision, 2026-12-04): the growable array is `List<T>` and the one with inline capacity `SmallList<T, C>`, in the module `std::list` (`lib/std/list.cove`, [docs/std/list.md](../../docs/std/list.md)). They were renamed from `Vec<T>`, `SmallVec<T, C>` and `std::vec` so that the container is not confused with the vector types of `std::types::vector` (`Vec2f` to `Vec4u`, `Vec16u8` to `Vec4f64`), which keep their names. Fields, methods, the capacity types and behaviour did not change.

    At the end of the Plan choices paragraph (line 11), add: "From the std-list-rename plan (2026-12-04), not the user's: no alias for the old names; Cove is pre-release, so `import std::vec;` gets module search's `cannot find module 'std::vec'` error."

- `.agents/ssot/containers.md:3` and `.agents/ssot/README.md:38`: after step 2 they read `` `List<T>` and `SmallList<T, C>` with capacity types… ``. Insert, after `` `SmallList<T, C>` ``: `` in `std::list` (renamed from `Vec` 2026-12-04, not to be confused with the `Vec4f` vector types) ``.

### 7. Build and test

Run `make`, then `make test` through the memory-guarded wrapper, as the project's test-run rule says. Then run `make docs` and `make vscode`. See `## Verification`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Move and modify | `lib/std/vec.cove` → `lib/std/list.cove` |
| Move and modify | `docs/std/vec.md` → `docs/std/list.md` |
| Move and modify | `tests/std/source/vec_test.cove` → `tests/std/source/list_test.cove` |
| Move and modify | `tests/project/test_std_vec.sh` → `tests/project/test_std_list.sh` |
| Move and modify | `tests/diagnostics/std_vec_must_use/main.cove` → `tests/diagnostics/std_list_must_use/main.cove` |
| Move and modify | `tests/diagnostics/std_vec_must_use/expected.txt` → `tests/diagnostics/std_list_must_use/expected.txt` |
| Modify | `lib/std/pool.cove` |
| Modify | `lib/std/string.cove` |
| Modify | `src/backend/c_statements.cpp` (comment, line 526) |
| Modify | `editors/vscode/debugger/cove_gdb.py` |
| Modify | `editors/vscode/debugger/cove_lldb.py` |
| Modify | `tests/project/test_asserts.sh` |
| Modify | `tests/project/test_debug_info.sh` |
| Modify | `tests/project/test_mocks.sh` |
| Modify | `tests/project/test_cove_test.sh` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `tests/profile/hello.cove-names` (line 12) |
| Modify | `docs/std/README.md` |
| Modify | `docs/std/pool.md` |
| Modify | `docs/std/string.md` |
| Modify | `docs/std/bench.md` |
| Modify | `docs/std/libc.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/spec.md` |
| Modify | `docs/build.md` |
| Modify | `docs/editors.md` |
| Modify | `mkdocs.yml` |
| Modify | `README.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |
| Modify | `ROADMAP.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/containers.md` |
| Modify | `.agents/ssot/asserts.md` |
| Modify | `.agents/ssot/editor-support.md` |
| Modify | `.agents/ssot/pools.md` |
| Modify | `.agents/ssot/strings.md` |

---

## Expected Behaviour

No logic changes. The renamed tests check the new names. Each case below is covered by a test that already exists, renamed:

- `import std::list { List, SmallList, Cap4 };` compiles, and `tests/std` passes `cove test` in all three runs: debug, `--release`, and `--release --cflag -UNDEBUG` (`tests/std/source/list_test.cove`, `pool_test.cove`, `string_test.cove`).
- `List<int>::make(nullptr);` as a statement warns `result of 'List::make()' is unused`, and `list::grow(…);` warns `result of 'list::grow()' is unused`, at the same lines and columns as before (`tests/diagnostics/std_list_must_use`).
- `at(len())` in a debug build stops with `/std/list.cove:84: at: assertion failed: i < self._len` for `List<int>`, and with `:179` for `SmallList<int, Cap8>` (`test_std_list.sh`, `test_asserts.sh`).
- The names file holds `type	std__list__List__int	std::list::List<int>	<line>` and the `SmallList` line of the table in the C-names decision (`test_debug_info.sh`). gdb shows `std::list::List<int>::push` in a backtrace and prints a `List` as `len 6, cap 8 = {…}` (`test_vscode.sh`).
- Completion after `list::` offers `List`, whose documentation includes "growable array" (`test_vscode.sh:1253`).
- `import std::vec;` fails with `cannot find module 'std::vec' (looked for '…/std/vec.cove')`. This is module search's existing error, and no test is added for it.

---

## Verification

- `make`: the clang-tidy gate. Only a comment changes in `src/`.
- `make test` through the memory-guarded wrapper, once, with no other heavy run alongside. It covers the std tests in three profiles, the diagnostics test, the project scripts (gdb and LLDB in `test_vscode.sh` where they are installed), the profile converter's fixtures and the whole-file `cove` blocks of `docs/std/list.md` (`// neighbours.cove`) and `docs/from-c.md` (`// fill.cove`).
- `make docs`: `mkdocs build --strict` finds `std/list.md` in `nav` and no broken links to `vec.md`.
- `make vscode`: the package still builds. The grammar does not change, since no keyword does.
- Greps, on the worktree:
    - `git grep -nP 'SmallVec|std::vec\b|std__vec|vec\.md|vec\.cove|vec_test|std_vec' -- ':!research' ':!plans'` finds only `NOTES.md:34` and `tests/project/test_generic_results.sh:10,14`. The last two are the user module `vec` of `tests/run/generic_results`.
    - `git grep -lP '\bVec\b' -- ':!research' ':!plans'` lists only files that hold users' own `Vec`s, the vector type scheme, or Rust's `Vec`: `.agents/ssot/type-names.md`, `NOTES.md`, `docs/from-c.md`, `docs/profiling.md`, `docs/spec.md`, `docs/std/types.md`, `lib/std/list.cove`, `lib/std/types/vector.cove`, `src/sema/check_impl.cpp`, `tests/diagnostics/const_methods/main.cove`, `tests/profile/expected.cpuprofile`, `tests/profile/flat.cpuprofile`, `tests/profile/hello.cove-names`, `tests/project/test_generics.sh`, `tests/project/test_index.sh`, and `tests/run/{c_headers,c_macros,const_methods,generic_results}/`.
    - `grep -n 'vec' mkdocs.yml docs/std/README.md` finds nothing.
- Size: `git diff -M --numstat main | awk '{a += $1} END {print a}'` is at most 250. `git diff -M --numstat main -- lib src editors | awk '{a += $1} END {print a}'` is at most 55. `git diff -M main -- src lib editors` shows no change outside names, comments and docstrings.

---

## Documentation Impact

- The module's page moves to `docs/std/list.md` (title `# std::list`). It is linked from `docs/std/README.md:23` (the index line), `docs/std/pool.md:7` and `:149`, `docs/tour.md:476` and `docs/build.md:94`, and listed in `mkdocs.yml:74`'s `nav` at the same place.
- The spec states no rule about std's names. Only its `assert` example (7.4, lines 855–861) names the container.
- The rationale's standard-library section gets one "Not chosen" bullet on the old name (step 4). The tour, From C's C-patterns table row (docs/from-c.md:191) and its `fill.cove` example, and the README's module list (README.md:84) use the new names.
- `CLAUDE.md:19`'s debugger rule reads "a change to the fields of `Str`, `String`, `List`, `SmallList` or `Error` updates `editors/vscode/debugger/`".
- `ARCHITECTURE.md:9` and `:14` name `std::list::List<int>::push` and the `List` and `SmallList` printers.

---

## Potential Challenges

- **The sed script matches users' `Vec`s too.** Run it only on the 35 listed files: in `hello.cove-names`, `geo__Vec__weight` would become `geo__List__weight` and break the profile fixtures.
- **Line numbers in assert messages.** Five tests and four documents expect `list.cove:84` and `:179`. Keep `lib/std/list.cove` at 253 lines and rewrap only within lines 59–60.
- **The main tree's built compiler.** `build/lib/cove` links to `lib/`, so it finds `std/list.cove` once the files move. `cove-mcp` answers about `std::list` after `make` in the worktree.

---

## Critical Files

- [lib/std/vec.cove](../lib/std/vec.cove): the module being renamed. Its asserts are at lines 84 and 179.
- [lib/std/pool.cove](../lib/std/pool.cove) and [docs/std/pool.md](../docs/std/pool.md): the precedent for one name per module, and the main user of the container.
- [editors/vscode/debugger/cove_gdb.py:32](../editors/vscode/debugger/cove_gdb.py#L32) and [cove_lldb.py:29](../editors/vscode/debugger/cove_lldb.py#L29): the `ELEMENTS` prefixes that pick the printers.
- [tests/project/test_vscode.sh:2640](../tests/project/test_vscode.sh#L2640): the debugger test program and its expected output.
- [.agents/ssot/containers.md](../.agents/ssot/containers.md): where the decision is recorded.

---

## Non-Goals

- **An alias or a deprecation message for `Vec`, `SmallVec` or `std::vec`.** Cove is pre-release (see the no-alias decision).
- **Renaming users' own `Vec` types** in tests, the spec's and From C's examples, and the profiling fixtures. They are not std's container, and Cove does not reserve the name.
- **The word "vector" outside std's container.** This covers `std::mem::arena`'s `Builder<T>`, "a vector builder" (NOTES.md:7, lib/std/mem/arena.cove:182), and the arena's "eight million small vectors" measurement (docs/rationale.md:1406). They are not about `std::list`.
- **`plans/implemented/`, `research/` and NOTES.md:34.** They are historical records.
- **Pending plans in `plans/`** (`std-sort.md`, `std-hash.md`, `std-fmt.md`, `std-simdutf.md` and others). They are updated separately.

---

## Implementation Notes

- **Size formula.** `git diff -M` pairs a move only above 50 % similarity, and two of the six moves fall below it (`tests/project/test_std_list.sh`, 11 of 38 lines changed, and `tests/diagnostics/std_list_must_use/main.cove`, 7 of 32), so the formula as written counts them as whole new files (about 50 lines too many). Counted with `git diff -M20%`, which pairs all six moves as `git status` does: 237 lines in all (budget 250) and 51 in `lib`, `src` and `editors` (budget 55), every one a name, comment or docstring; with the default `-M` the total reads 288.
- **Rationale line numbers.** Step 4's lines 1426 and 1427 are 1427 and 1428 on `main` (1426 is the bullet on a caller's buffer for `message`); the edits went to the bullets whose text the step quotes, and the new "Not chosen" bullet follows the `SmallList<int, 8>` one.
- **Verification greps.** Besides the lines the plan lists, the first grep finds the plan's own new text: the decision and plan-choice lines in `.agents/ssot/containers.md` (step 6) and the new rationale bullet (step 4), which name the old names on purpose; the second lists `.agents/ssot/README.md`, `.agents/ssot/containers.md` and `docs/rationale.md` for the same reason. `grep -n 'vec' mkdocs.yml docs/std/README.md` finds `docs/std/README.md:12`, "names for the common vector types", which means `std::types`' vector types and stays.
- **Test-first.** The rename adds no behaviour; its tests are the existing ones, renamed. Before the library was renamed, the renamed `tests/diagnostics/std_list_must_use` was run against the moved but unrenamed `lib/std/list.cove` and failed (`module 'std::list' has no declaration named 'List'`); after the rename it prints its `expected.txt` exactly.
- **Verification run.** `make` (debug_checked, clang-tidy gate) passed, and `make test` through the guarded wrapper passed 519 of 519. `mkdocs build --strict` passed with the main tree's pinned MkDocs (`build/docs-venv`, not installed in the worktree), building `std/list/`; `make vscode` packaged the extension with an unchanged grammar. LLDB is not installed on this machine, so `test_vscode.sh` skipped its LLDB checks: `cove_lldb.py`'s changes (the `ELEMENTS` prefixes, docstrings) were checked by parsing the file and by reading the diff, and gdb's printer test, which picks the containers by the same `std::list::List<` and `std::list::SmallList<` prefixes, ran.

---

## Notes

[^budget]: The prototype's counts: the step 2 script changes 192 lines in its 35 files. Step 3 changes about 8 more, step 4 about 25, step 5 rewraps 3, and step 6 adds 3. That totals about 230. In the source, `lib/std` changes 33 lines (list.cove 28, pool.cove 3, string.cove 2), the debugger scripts about 17, and `src` 1: about 51.

[^precedent]: Every std module with a page follows this: `std::string` (`lib/std/string.cove`, `docs/std/string.md`, `tests/std/source/string_test.cove`), `std::pool`, `std::mem`. Module-specific project scripts and diagnostics tests carry the module's name too: `test_std_vec.sh`, `std_vec_must_use`. Keeping the old file names under a new module would be a new pattern with no reason behind it.

[^no-language-item]: `grep -rn 'std::vec\|std__vec\|SmallVec' src/` finds only the comment at src/backend/c_statements.cpp:526. The compiler has no language item for the container, unlike `Str` for string literals. `src/`'s other `Vec`s are `SemKind::Vector` and the `VectorTemporary` levels, which concern vector types.

[^proto]: The prototype is in the scratch directory: `lib/std` with the renames and `tests/std` renamed. Under `COVE_HOME` pointing at it, the release compiler passed all 101 `tests/std` tests, and `--filter list` ran 17. The renamed diagnostics test printed the expected `'List::make()'`, `'SmallList::make()'` and `'list::grow()'` warnings at unchanged columns. `SmallList<int, Cap8>`'s `at(len())` stopped at `list.cove:179`. A build's names file listed `std__list__List__int`, `std__list__SmallList__int__std__list__Cap4` and `std__list__List__push__int`. Run on the 35 files, the step 2 script made no unwanted change. Run on `hello.cove-names` too, it also changed line 1, `geo__Vec__weight`, which is user code; that is why that file gets a hand edit of line 12 only.

[^no-alias]: An alias would be a second module `std::vec` passing on `std::list`'s names under the old ones. It would need its own page, doc comments and tests, and it would keep the confusing name in completion lists, for names no released program uses.

[^vector-prose]: `docs/std/README.md`'s rules have every std declaration carry a doc comment that hover and completion show. A `List` described as "an empty vector" would show the word the rename takes away, next to `std::types`' vector types in the same completion list.
