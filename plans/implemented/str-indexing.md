---
depends-on: [book-of-cove-pilot]
---

# `s[i]` and `s[a:b]` on a `Str` — Implementation Plan

## Overview

`Str` gets the two forms that `Slice` has: `text[i]` is byte `i`, and `text[a:b]` the bytes from `a` up to `b`. Both check their bounds in every build. Today both are errors, and what is left, `text.data[i]` and `text.slice(a, b)`, checks nothing. Beginners meet that in [docs/book/text.md](../docs/book/text.md).

The checker already rewrites a slice's `s[i]` into `s.at(i)[0]` and `s[a:b]` into `s.slice(a, b)` ([src/sema/check_expr.cpp:2331](../src/sema/check_expr.cpp#L2331)). A `Str` takes the same path. For that, `Str` gets the methods the path calls, and three places in `src/` that ask "is this a `Slice`?" ask "is this a `Slice` or a `Str`?".

**Budget (hard), net growth, lines added minus lines removed:**

| Part | Code lines | With comments and blank lines |
|---|---|---|
| `src/` | **25** (estimate 12) | **40** |
| `lib/` | **35** (estimate 28) | **200** |

`docs/api/` is generated and not counted. If `src/` passes its limit, stop and report: the design is then wrong.

Line numbers are those of `feature/book-of-cove-pilot` at `bad687a1`. The plan `init-writes-std-io` is implemented first and moves none of the lines cited in `src/` or `lib/`.

---

## Architecture Decisions

The user decided on 2026-12-27 that `word[0]` and `word[0:3]` work with bounds checks. Earlier user decisions in [.agents/ssot/array-slices.md](../.agents/ssot/array-slices.md) also hold: the check runs in every build, release included; `s.data[i]` stays unchecked; `[]` does not auto-deref. The rest are choices of this plan.

### `Str` takes the slice's path

The precedent is `Checker::index_type` and `Checker::sub_slice_type` ([src/sema/check_expr.cpp:2331](../src/sema/check_expr.cpp#L2331) to 2465). They turn the subscript into a call of a std method, and everything after them works on that call. So `?.` chains, `&s[i]`, `sizeof s[i]`, the unused-import check, copies of generics, the editor index, `cove query`, `cove fmt` and the debugger need no change for `Str`.

One new predicate, `is_std_view(type)`, says whether `[]` on a type is checked by std: true for std::slice's `Slice<T>` and std::string's `Str`. Its three readers are every place that relates a subscript to std's methods:

| Place | What it asks |
|---|---|
| `index_type` and `sub_slice_type`, [check_expr.cpp](../src/sema/check_expr.cpp#L2331) | is the subscript a call of a std method |
| `placed_twin`, [src/sema/copies.cpp:1013](../src/sema/copies.cpp#L1013) | does the call get its file and line |
| `for_addresses`, [src/sema/extract.cpp:698](../src/sema/extract.cpp#L698) | is the call one that keeps no address |

The other readers of `slice_element` are about converting to a slice. They stay as they are, since nothing new converts to a `Str`.[^slice-element]

### `Str::slice` becomes checked, as `Slice::slice` did

`Str::slice(a, b)`, the new `Str::slice_from(a)` and `text[a:b]` are one operation, and it checks its bounds in every build. There is no unchecked sibling method. Where bounds are proven and a measurement shows that the check matters, the unchecked form is the brace list `(Str){ s.data + a, b - a }`, as `s.data[i]` is for one byte.

**Why.** The check of `text[i]` compares with `text.len`. A `slice` past the end would make a view with a wrong `len`, and every later `text[i]` would trust it.[^slice-options]

**Effect on the most common case.** A loop `for (size_t i = 0; i < text.len; i++)` over `text[i]` costs nothing, as clang removes the check. A `cut`, a `trim` or a parsed number costs the same as before. A walk that shortens its text by a few bytes per step pays about 0.1 ns a step.[^measured]

**std's own callers keep calling `slice`,** and its `s.data[i]` loops stay as they are.[^callers]

### `Str` gets `at`, `slice_from` and three twins

A twin is the method `_m` that Cove calls in place of `m`, with the call's file and line added, so the message names the user's line. `Slice` has `_at`, `_slice` and `_slice_from`; `Str` gets the same three. `at(i)` is const and returns a `const char *`, by the rule for views in [.agents/ssot/element-access.md](../.agents/ssot/element-access.md).

`Str` shares std::slice's two failure functions, `_index_failed` and `_range_failed`. Each gets a parameter `of`, which says what the length belongs to, so the message is true for both types:

| Program, on line 12 of `main.cove` | Message |
|---|---|
| `s[4]` on a `Slice<int>` of 4 | `main.cove:12: index 4 is past the end of a slice of length 4` (as today) |
| `text[6]` on `"banana"` | `main.cove:12: index 6 is past the end of a Str of length 6` |
| `text[2:9]` on `"banana"` | `main.cove:12: range 2:9 is not within a Str of length 6` |

### `placed_twin` finds twins by the receiver's type

Today it compares the module's name with `std::slice`. It becomes: the receiver is a std view, and the method is declared in that view's own module. That keeps methods that other modules add to `Slice`, such as std::sort's, out as before, and `String`'s and `Builder`'s methods in std::string too.

### The bytes are read-only

`Str` views `const char`. So `text[0] = 'x'` and `text[0]++` get the error that `Slice<const char>` gets today, `'=' cannot write to an object of type 'const char'`, and `&text[i]` is a `const char *`. No code is needed for it.

### `import std::string;` must be in scope

The rewritten call needs std::string's impls in scope, as any method call does (spec 3.5). They are also in scope through a module that passes `Str` on, such as `std::io`. Where they are not, the error names the import, with the quick fix that `Slice` has: `'[]' on 'struct Str' needs 'import std::string;'` and `'[a:b]' needs 'import std::string;'`.

### Messages about an index or a bound name no type

`a slice's index must be an integer` would be wrong for a `Str`. The message becomes `an index must be an integer, …` and `a bound cannot be negative, …` for every type, instead of a word chosen per type.

---

## Public API

In [lib/std/string.cove](../lib/std/string.cove), in `impl Str`, before `starts_with`:

```cove
inline const char *at(size_t i) const;                                                    // new
inline const char *_at(size_t i, const char *file, int line) const;                       // new
inline Str slice(size_t start, size_t end) const;                                         // now checked
inline Str slice_from(size_t start) const;                                                // new
inline Str _slice(size_t start, size_t end, const char *file, int line) const;            // new
inline Str _slice_from(size_t start, const char *file, int line) const;                   // new
```

In [lib/std/slice.cove](../lib/std/slice.cove), `of` is `"a slice"` or `"a Str"`:

```cove
[[noreturn, gnu::cold]] void _index_failed(size_t i, size_t len, const char *of, const char *file, int line);
[[noreturn, gnu::cold]] void _range_failed(size_t start, size_t end, size_t len, const char *of, const char *file,
                                           int line);
```

In [src/sema/types.h](../src/sema/types.h), beside `slice_element`:

```cpp
bool is_std_str(const SemType *type);     // moved from check_internal.h and check_expr.cpp, unchanged
bool is_std_view(const SemType *type);    // new
```

`check_slice_position(position, what)` keeps its signature. `what` is now `"an index"` or `"a bound"`, article included.

---

## Implementation

The bodies in `Str`, tried in a copy of `lib/` with today's compiler:

```cove
inline const char *_at(size_t i, const char *file, int line) const {
    if (i >= self.len) {
        slice::_index_failed(i, self.len, "a Str", file, line);
    }

    return &self.data[i];
}

inline Str _slice(size_t start, size_t end, const char *file, int line) const {
    if (start > end || end > self.len) {
        slice::_range_failed(start, end, self.len, "a Str", file, line);
    }

    // start is 0 when data is null; clang folds the select into the add.
    return (Str){ start == 0 ? self.data : self.data + start, end - start };
}
```

`at(i)` returns `self._at(i, "", 0)`, `slice(a, b)` returns `self._slice(a, b, "", 0)`, `slice_from(a)` returns `self._slice(a, self.len, "", 0)`, and `_slice_from(a, file, line)` returns `self._slice(a, self.len, file, line)`, as in `Slice`.

`sub_slice_type` finds one module, the one whose impls the call needs, and one view type:

```cpp
const SemType *object = check_expr(expr->lhs);
bool array = object->kind == SemKind::Array;
bool takes = array || is_std_view(object);
// An array becomes a Slice; a slice or a Str gives its own type.
std::string home = takes && !array ? object->tag->sym->module->name : "std::slice";
// … `slices` is found by `home` in place of "std::slice"; `element` is an array's only …
const SemType *view = array ? /* the Slice instance, as today */ : _types.without_quals(object);
```

- The first condition of the error, `element == nullptr`, becomes `!takes`, in all three places that test it.
- The message for another type becomes `'[a:b]' takes an array, a slice or a 'Str', not '…' (spec 7.14)`.
- The message about the import, and `offer_import`, use `home`.
- `convert_value(expr->lhs, view, …)` stays for every type. On a `Str` it converts a `?:` with a literal branch, as it does on a slice for one with an array branch.

`placed_twin`:

```cpp
const SemType *type = callee.receiver_type;

if (callee.kind != Callee::Kind::Method || !is_std_view(type) || callee.sym->module != type->tag->sym->module) {
    return nullptr;
}
```

---

## Ordered Implementation Steps

Run only the targeted checks named here. The full runs come once, at the end of the chain (`## Verification`). Each group is one commit.

**A. `Str`'s methods are checked**

1. In [tests/std/source/string_test.cove](../tests/std/source/string_test.cove), add the tests of the "Methods" rows of `## Expected Behaviour`, with `test::expect_abort` as [slice_test.cove:117](../tests/std/source/slice_test.cove#L117) uses it. Check: `make test ONLY='std debug'` fails, as `at` and `slice_from` do not exist. Leave them out for a moment and check that the test of `slice(0, 9)` fails because nothing aborts.
2. In [src/sema/types.h](../src/sema/types.h) and `types.cpp`, move `is_std_str` in from `check_internal.h:98` and `check_expr.cpp:82`, and add `is_std_view`: `is_std_str(type) || slice_element(type) != nullptr`. Both take a null type. Check: `grep -rn 'bool is_std_str' src` shows only `types.h` and `types.cpp`.
3. Change `placed_twin` and its comment in [src/sema/copies.h:131](../src/sema/copies.h#L131). Check: `grep -n '"std::slice"' src/sema/copies.cpp` finds nothing.
4. In `lib/std/slice.cove`, add `of` to the two failure functions, their doc comments and their two callers.
5. In `lib/std/string.cove`, write the six methods with doc comments laid out as `Slice`'s. `at`, `slice` and `slice_from` have an `Example:`. In `slice`'s doc comment, "Nothing is checked" and the two "needs" go. Its cost is `Slice::slice`'s. Extend the module's comment above `impl Str`'s first method if it no longer holds.
6. Run `make PROFILE=release`, then `make PROFILE=release api-docs`. Check: `make test ONLY='std* api* fmt/std errors/* gaps/std*'` passes.

**B. The subscripts**

7. Add the failing tests first:
    - `tests/run/str_subscripts/` with `main.cove` and `expected.txt`, one table-driven program for the grid of `## Expected Behaviour`.
    - `tests/diagnostics/str_subscripts/` for the "Errors" rows.
    - [tests/diagnostics/sub_slices/main.cove](../tests/diagnostics/sub_slices/main.cove): make the parameter `Str text` a `String text` and import it, so that line 28 stays an error.
    - [tests/project/test_slice_scope.sh](../tests/project/test_slice_scope.sh): a module that returns a `Str`, used without the import, once with `[0]` and once with `[0:1]`; with `import std::string;` it builds.
    - [tests/project/test_index_imports.sh](../tests/project/test_index_imports.sh): a row like the one at line 68, for `[]` on a `Str`, whose fix is `Import 'std::string'`. `own.cove` in [fixes.py](../tests/project/fixes.py) gets a function that returns a `Str`.
    - [tests/project/test_query.sh](../tests/project/test_query.sh) and [test_index.sh](../tests/project/test_index.sh): after `main` in both copies of `made.cove`, so that no line number moves, add `int views(Str s)` that uses `s[0]`, `s[1:2]` and `s[1:]`. Add its `made` rows, its `callees` row and a `Str::at|callers` row.
    - [tests/project/test_extract.sh](../tests/project/test_extract.sh): beside the block at line 814, one with a `Str`, whose extracted function gets no note about an address that a call keeps.
8. Change `index_type`: its test becomes `is_std_view(lhs)`, and the import it names and offers is the type's own module's name. Change `sub_slice_type` as `## Implementation` shows. Update both doc comments.
9. Change the texts of `check_slice_position` and its two calls. Update lines 46 and 47 of `tests/diagnostics/slice_conversions/expected.txt`, and lines 3 to 8 of `tests/diagnostics/sub_slices/expected.txt`. Check: `grep -rn "a slice's index\|a slice's bound" src tests docs/spec` finds nothing.
10. In [src/sema/extract.cpp:698](../src/sema/extract.cpp#L698), use `is_std_view(receiver->sem)`, and name `Str` in the comment above it.
11. Run `make PROFILE=release` and the targeted checks of `## Verification`.

**C. Examples in `lib/`**

12. Rewrite the doc-comment examples that take a byte or a part of a `Str`, and nothing else in those files. `x.slice(a, b)` becomes `x[a:b]`, `x.slice(0, b)` `x[:b]`, `x.slice(a, x.len)` `x[a:]`, and `x.data[i]` `x[i]`.
    - `string.cove`: lines 228, 387, 419, 456, 458, 540, 622, 1156, 1629, 1633, 2073, 2074 and 2224. The example of `slice` itself keeps its calls, with a comment `// or stamp[0:10]`.
    - `text/ascii.cove`: 52, 56, 86, 116, 117, 143, 176, 180, 210, 244, 245 and 279.
    - `io.cove`: 154 and 1486. `net.cove`: 1124. `text/utf8.cove`: 138. `text/utf8/scan/portable.cove`: 231. `string/search/portable.cove`: 386 and 478.
13. Run `make PROFILE=release api-docs`. Check: `make test ONLY='api* fmt/std'`, and `git grep -nE '^ *\* .*\.(slice\(|data\[)' lib/std` shows only `Slice`'s and `Str`'s own examples, and values that are no `Str`.

**D. Documents**, as `## Documentation Impact` lists them. **E. Bookkeeping:** `.agents/ssot/`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/types.h`, `types.cpp`, `check_internal.h`, `check_expr.cpp`, `copies.h`, `copies.cpp`, `extract.cpp` |
| Modify | `lib/std/slice.cove`, `lib/std/string.cove` |
| Modify, examples only | `lib/std/io.cove`, `net.cove`, `text/ascii.cove`, `text/utf8.cove`, `text/utf8/scan/portable.cove`, `string/search/portable.cove` |
| Create | `tests/run/str_subscripts/`, `tests/diagnostics/str_subscripts/` |
| Modify | `tests/std/source/string_test.cove`, `tests/diagnostics/sub_slices/`, `tests/diagnostics/slice_conversions/expected.txt` |
| Modify | `tests/project/test_slice_scope.sh`, `test_index_imports.sh`, `fixes.py`, `test_query.sh`, `test_index.sh`, `test_extract.sh` |
| Regenerate | `docs/api/` |
| Modify | the documents of `## Documentation Impact` |

---

## Expected Behaviour

All rows are automatic tests. `s` is `Str s = "banana"`.

**Methods** (`string_test.cove`, so each runs in debug, in release and under UBSan):

| Call | Result |
|---|---|
| `*s.at(0)`, `*s.at(5)` | `'b'`, `'a'` |
| `s.at(6)`; `(Str){}.at(0)` | aborts: `string_test.cove:<line>: index 6 is past the end of a Str of length 6`; `index 0 … of length 0` |
| `s.slice(0, 3)`, `s.slice_from(3)`, `s.slice(6, 6)` | `"ban"`, `"ana"`, empty |
| `s.slice(0, 9)`, `s.slice(3, 2)`, `s.slice_from(7)` | aborts: `range 0:9`, `range 3:2`, `range 7:6 is not within a Str of length 6` |
| `(Str){}.slice(0, 0)`, `(Str){}.slice_from(0)` | empty, `data` null, no undefined behaviour |
| `u.slice(0, 9)` on a `Utf8` of fewer bytes, which has `Str`'s methods by `compose` | aborts, naming the test's line |

**The grid** (`tests/run/str_subscripts`). Aborting cells are tested in `string_test.cove`.

| Written on | `[i]` | `[a:b]`, `[:b]`, `[a:]`, `[:]` |
|---|---|---|
| a `Str` variable | the byte | the parts |
| a `const Str` | the byte | a `Str` |
| a zero-initialized `Str` | aborts | `[:]` and `[0:0]` are empty |
| the result of a call, `name()[0]` | the byte; the call runs once | the part; the call runs once |
| a field, `entry.key[0]`, and `p.key[0]` through a pointer | the byte | the part |
| an element, `names[1][0]`, of a `Str names[2]` | the byte | the part; `names[0:1]` is a `Slice<Str>` |
| a null-safe chain, `p?.key[0] ?? '-'`, `p` null or not | `'-'` or the byte | `p?.key[0:1] ?? s` alike |
| a part of a part, `s[1:5][1]`, `s[1:5][1:3]` | `'n'` | `"na"` |
| `c ? s : "other"`, in parentheses | the error of spec 7.7 for a literal in such a `?:` (in `tests/diagnostics/str_subscripts`) | the part, of either branch |
| a `Str` parameter in the body of a generic function | the byte | the part |
| `sizeof s[i]`, with `i` past the end | 1, nothing evaluated | – |
| an argument of a function-like C macro | the byte | the part |

An index past the end in `[i]` and a wrong range in each form of `[a:b]` abort with the line of the subscript.

**Errors** (`tests/diagnostics/str_subscripts`):

| Program | Message |
|---|---|
| `s[0] = 'x'`, `s[0]++` | `'=' cannot write to an object of type 'const char'`, and the same for `'++'` |
| `char *p = &s[0];` | the conversion drops `const`; `const char *p` works |
| `s[1.5]`, `s[-1]` | `an index must be an integer, but this one has type 'double'`; `an index cannot be negative, but this one is -1` |
| `s[-1:]`, `s[0:1.5]` | the same, for `a bound` |
| `s[0:1] = s`, `&s[0:1]` | not an lvalue, as for a slice |
| `sp[0:1]` with `Str *sp` | `'[a:b]' takes an array, a slice or a 'Str', not 'struct Str *'` |
| `own[0:1]` with `String own` | the same, `not 'struct String'` |

**Unchanged, pinned by a line in `tests/run/str_subscripts`:** `"abc"[0]` is C's subscript of an array, and `sp[0]` with `Str *sp` is the `Str` that `sp` points to.

---

## Verification

1. After step 11: `make test ONLY='std* run/*slice* run/str* run/string* diagnostics/*slice* diagnostics/str* errors/sub_slice* gaps/* project/test_slice_scope project/test_index* project/test_query project/test_extract project/test_vscode fmt/std api*'`.
2. After the documents: `make test ONLY='docs/* site'`, which also runs the book's programs.
3. **Speed.** Repeat the works of the table in `[^measured]` in a throwaway project outside the repository, built in the release profile, with nothing else running. Build it with the new compiler and `lib/`, and with those of the branch's start. Report the numbers, and any work that is more than 10% slower with the caller that would take the brace list; do not change the caller unasked. Put the numbers in the rationale. `make bench-compare` is not needed.
4. Count the budget: `git diff --patience --numstat <start> -- src lib`.
5. By hand, in VS Code: completion after `text.` offers `at` and `slice_from`, hover on them shows their documentation, and a subscript without the import offers the quick fix.
6. At the end of the chain, once: `make test`, and `make test-checked` on the tip.

---

## Documentation Impact

| File | Change |
|---|---|
| [docs/spec/7-14-arrays-as-slices.md](../docs/spec/7-14-arrays-as-slices.md) | A paragraph **`Str`**: `[i]`, `[a:b]`, `at`, `slice` and `slice_from` of std::string's `Str` follow the rules of Indexing and Sub-slices, its element a `const char` and a part a `Str`; the impls needed are std::string's; the messages name `a Str`; constant bounds are checked when the program runs. In Sub-slices, "`Str` and pointers have none" becomes pointers and `String`. The new message texts. In the lowering, `Str`'s twins and two table rows: `text[i]` is `std__string__Str___at(&text, i, "main.cove", 12)[0]`, and `text[1:]` is `std__string__Str___slice_from(&text, 1, "main.cove", 12)`. |
| [docs/spec/4-member-access-and-auto-deref.md](../docs/spec/4-member-access-and-auto-deref.md), line 28 | "a slice's or a `Str`'s own `s[i]`" |
| [docs/rationale/arrays-as-slices.md](../docs/rationale/arrays-as-slices.md) | `Str` in the opening, why `Str::slice` is checked, the costs of `[^measured]`; under "Not chosen", an unchecked `slice` beside a checked `[a:b]`, and `[]` on a `String` |
| [docs/std/string.md](../docs/std/string.md) | An item: `s[i]`, `at`, `s[a:b]`, `slice` and `slice_from` are checked in every build and what they print; `s.data[i]` is not; on a `String`, index `s.as_str()`, taken once before a loop |
| [docs/std/slice.md](../docs/std/slice.md), [docs/std/text.md](../docs/std/text.md) | `Str` has the same forms (the item "`Str` stays std's view"); `rest = rest[n:]` in the example at line 30, and `slice` and `slice_from` at line 59, with `u.bytes[i]` for one byte of a `Utf8` |
| [docs/tour/input-output-and-text.md](../docs/tour/input-output-and-text.md), line 28 | One sentence: `text[0]` and `text[1:4]`, checked |
| [docs/from-c/text-memory-and-containers.md](../docs/from-c/text-memory-and-containers.md) | Two rows in the text table: `p[i]` on a `char *` beside `s[i]`, and `p + i` with a length beside `s[i:]` or `s[i:j]` |
| [docs/conventions/types-and-declarations.md](../docs/conventions/types-and-declarations.md) | After the item on index types: write `s[i]` and `s[a:b]` on a `Str` or a `Slice`; write `s.data[i]` only where the index is proven and a measurement shows the check |
| [docs/conventions/a-module-written-by-these-rules.md](../docs/conventions/a-module-written-by-these-rules.md) | Line 149: `text[i].classify()`. Line 112 keeps `self.data[0]`: `self` is a pointer, so `self[0]` would be the whole `Str`. |
| [docs/build/editor-index.md](../docs/build/editor-index.md) line 294, [docs/build/queries.md](../docs/build/queries.md) line 39 | "on a slice or a `Str`" |
| [docs/editors/checking-and-navigation.md](../docs/editors/checking-and-navigation.md) line 30 | the import is `std::string` for a `Str` |
| [README.md](../README.md) line 87 | `s[i]` and `x[a:b]` on slices and on a `Str` |
| [architecture/4-type-checker.md](../architecture/4-type-checker.md) lines 126 and 127, [architecture/5-backend.md](../architecture/5-backend.md) line 81 | `is_std_view`, and how `placed_twin` finds a twin |
| [.agents/ssot/array-slices.md](../.agents/ssot/array-slices.md) | The user's decision of 2026-12-27; this plan's choices, marked as such |
| [.agents/ssot/strings.md](../.agents/ssot/strings.md), [.agents/ssot/README.md](../.agents/ssot/README.md) | `Str::slice` checks its bounds, with a link to array-slices.md; the index lines of both areas |

**The book.** Only two chapters change:

- [docs/book/text.md](../docs/book/text.md): the program uses `text[i]` and `word[0:3]`, and the text says the same, with `text[i]` read as a position on a slice. "A `Str` does less than you may expect" goes; its sentence about `+` stays. "Stay inside the text" now says what happens past the end, with the message `vowels.cove:23: index 6 is past the end of a Str of length 6` (23 is the subscript's line in the file as it stands). `text.data` is explained only at `%.*s`, which still needs it.
- [docs/book/a-small-grep.md](../docs/book/a-small-grep.md), line 41: `line[start:start + pattern.len]`. The number of lines must not change, since a transcript on the page prints line numbers.

`a-guessing-game.md` and `reading-input.md` hold nothing to change. `(int)word.len` belongs to `%.*s` and stays.

---

## Potential Challenges

- **Older code that passed wrong bounds to `slice` now aborts.** That is the purpose. If a test of std aborts, its caller has a bug: fix it with a test of its own.
- **A subscript needs `Str`, not a type composed of it.** `u[0]` on a `Utf8` stays an error, as on any struct that composes a `Slice`; `u.bytes[0]` works, and `u.slice(a, b)` too.
- **Inside a method of `Str`, `self[0]` is C's subscript of a pointer.** Use `self.data[0]` or `self.at(0)`.

---

## Critical Files

- [src/sema/check_expr.cpp:2270](../src/sema/check_expr.cpp#L2270) to 2465: the path that `Str` joins.
- [lib/std/slice.cove:104](../lib/std/slice.cove#L104): the methods, twins and doc comments to mirror.
- [plans/implemented/language-slices-subslicing.md](implemented/language-slices-subslicing.md): how `Slice::slice` became checked.
- [.agents/ssot/array-slices.md](../.agents/ssot/array-slices.md), [docs/conventions/doc-comments.md](../docs/conventions/doc-comments.md) and [WRITING.md](../WRITING.md).

---

## Non-Goals

- **`[]` on a `String`.** It stays an error that names the type. The user was not asked; the report holds the question.
- **`"abc"[0:2]`.** A literal converts to a `Str` only where a `Str` is wanted (spec 7.7), and today's error says so.
- **Range errors at compile time for a `Str`,** as for a slice, whose length is a run-time value.
- **A subscript in a static initializer.** It is a call, so the C compiler reports it, as it does on a slice.
- **Changing std's own `s.data[i]` loops.** Their bounds are already known.

---

## Notes

[^slice-element]: `slice_element` is used on 21 lines of `src/` besides its declaration and definition. Those
    not named in the table concern conversions (`converts_to_slice`,
    `note_slice_refusal`, `common_slice`, `check_exact.cpp`, `check_compose.cpp`, `check_results.cpp`,
    `c_statements.cpp`), the wait of a `?:` for a slice, or inferring a type argument. Making `slice_element` itself answer
    for `Str` would let an array convert to a `Str`, which the user has ruled out.

[^slice-options]: Two other designs were considered. In the first, `slice` stays unchecked and `[a:b]` calls a new
    checked method. Then `s.slice(a, b)` and `s[a:b]` differ on `Str` and agree on `Slice`, `slice_from` would
    need a side, and the book would still have to warn about `slice`. In the second, `slice` checks and a new
    unchecked method serves std. No measured caller in std gains enough to earn a second public name, and the brace
    list already says it.

[^measured]: Measured for this plan on 2026-12-27 (Ryzen 9 7900, clang 20.1.2, a project's release profile), with a
    copy of `lib/` whose `Str::slice` checks its bounds. Times are the best of 200 or 300 rounds, before and after.

    | Work | Before | After |
    |---|---|---|
    | `cut` at each space, per word | 3.63 ns | 3.63 ns |
    | `cut` at each comma and `ascii::trim`, per field | 4.61 ns | 3.70 ns |
    | `utf8::decode` and `rest.slice(n, rest.len)`, per 2-byte character | 1.08 ns | 1.18 ns |
    | `path::file_name`, `extension` and `parent`, per path | 8.6 ns | 9.0 ns |
    | `path::normalize`, per path | 15.6 ns | 15.6 ns, within the noise |
    | `utf8::validate` of 60 kB of 2-byte characters | 2.41 µs | 2.41 µs |
    | `fmt::parse_int`, per number | 2.99 ns | 2.94 ns |

    The faster `cut` and `trim` is code layout, not a gain of the check. These are one program's numbers,
    which `## Verification` repeats on the finished code. An indexed loop up to `len`, timed on
    a `Slice<const char>`, which has the same check, took as long as one over `data[i]`.

[^callers]: std calls `Str::slice` in `path.cove` (`next_component`, `_trim_end`, `file_name`, `parent`, `extension`,
    `stem`, `without_extension`), `string.cove` (`cut`), `fmt.cove` (integers, and digits of printed floats),
    `net.cove` (addresses), `fs.cove`, `text/ascii.cove` (`trim`), `text/utf8.cove` (`validate`) and the two UTF-8 scan
    target files. The hot ones are `cut`, `trim`, `validate`, `next_component` and the parsing of integers, and
    `[^measured]` covers each.

---

## Implementation Notes

- **`(c ? s : "other")[a:b]` is an error, not a part.** `## Expected Behaviour` wanted the part of either branch, on the premise that `convert_value` converts a `?:` with a literal branch. It cannot: until a `Str` target meets such a `?:`, `branches_type` gives it no type, so `sub_slice_type` does not see a `Str`, where `common_slice` types a slice's `?:` at once. A rule for this one place would be a special case, so `[a:b]` gives spec 7.7's error as `[i]` does, which says to declare a `Str` with the literal. A `?:` with a `Str` in both branches works with both subscripts. `tests/diagnostics/str_subscripts` and `tests/run/str_subscripts` hold the cases.
- **Two more examples changed.** Lines 97 and 98 of `string/search/portable.cove` took a `Str`'s byte with `.data[i]` too, which step 12 did not list.
- **The generated names in the spec's table end in `__inline__`,** `std__string__Str___at__inline__`, as those of every exported inline function do (spec 7.5); the plan's table left it out.
- **The timings** of `## Verification` are in `docs/rationale/arrays-as-slices.md`. No work is more than 10% slower, so no caller is a candidate for the brace list.
- **`make api-docs` and the website's build** ran with the main checkout's `build/simdutf` and `build/docs-venv`, which a new worktree lacks.
- **The look in VS Code by hand (`## Verification`, step 5) was not done.** `project/test_vscode`, `project/test_index` and `project/test_index_imports` pass, which check the index that completion and hover read and the quick fix's edits.
- **Pages beyond `## Documentation Impact` changed.** The audit found statements elsewhere that named only a slice's subscripts: `docs/editors/checking-and-navigation.md` (Call hierarchy), `docs/editors/refactoring.md`, `docs/build/projects.md`, `architecture/4-type-checker-constants-and-c-names.md` and four notes of `.agents/ssot/`. Every round found more of them, since no list says where a rule is restated; a search of all documents for the subscripts, `std::slice` and "every build" settled it.
