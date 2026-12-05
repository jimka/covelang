# An empty Str may have a null data — Implementation Plan

## Overview

Drop the rule that a `Str`'s `data` is never null ([lib/std/string.cove:20](lib/std/string.cove#L20)). The new rule is that `data` may be null when `len` is 0, as it is in a zero-initialized `Str` (`Str s = {};`, a zeroed struct, the key of the `Entry` that a map's failed `remove` returns), and that every std function taking a `Str` (or a `Utf8`, which composes one) accepts that. Today such a view reaches `memcmp`, `memchr` and `memcpy` with a null pointer and 0 bytes, and null + 0 pointer arithmetic. Both are undefined in C23, and glibc declares the mem functions `nonnull`, so clang may delete a later null check.

The fix is a length test at each place that passes `data` on, in `std::string` (`Str`'s methods and `String::append`), `std::test`, `std::fmt`'s decimal scanner and `std::text::simdutf`. Every other std function that takes a `Str` was checked and needs no change; the table in Decision 6 says why for each. The same change rewords the `Utf8` decision to what the code already does: a `Utf8` is made only by functions that check their input or produce valid UTF-8, today `validate` and simdutf's conversions to UTF-8. That rewording changes no code. New tests send a zero `Str` through each `Str` method, sort, map lookup, append, hashing, parsing, `std::text` and the simdutf binding.

**Budget (hard):** 40 added lines of code in `lib/std` (diff lines starting with `+` that are neither blank nor only a comment; lines holding only a brace count). The estimate is 36: `string.cove` 13, `test.cove` 4, `fmt.cove` 3, `text/simdutf.cove` 16. About 16 old lines go, so the net growth is about 20 lines. With comments it is about 50 added lines. Tests and documents are outside the budget.

---

## Architecture Decisions

### 1. The guard is a length test beside the length test already there

Each fix tests `len == 0` (or `len != 0`) next to an existing length test, so an empty view never reaches the call. The precedents are [lib/std/test.cove:80](lib/std/test.cove#L80) (`a.len == b.len && (a.len == 0 || memcmp(...) == 0)`), [lib/std/list.cove:51](lib/std/list.cove#L51) (`len != 0` before `memcpy`) and [lib/std/map.cove:214](lib/std/map.cove#L214) (`cap != 0` before `memset`). The rule holds for empty views with non-null `data` too, so the code never asks whether `data` is null.[^why-guard]

| Call | Today | After |
| --- | --- | --- |
| `((Str){}).equals("")` | `memcmp(NULL, "", 0)`: undefined | `true`, no `memcmp` |
| `((Str){}).find_byte('a')` | `memchr(NULL, 'a', 0)`: undefined | `NOT_FOUND`, no `memchr` |
| `((Str){}).slice(0, 0)` | `NULL + 0`: undefined in C23 | `{ NULL, 0 }`, no arithmetic on null |
| `s.append((Str){})` | `memcpy(p, NULL, 0)`: undefined | returns success at once, `s` unchanged |

### 2. `slice` adds `start` only when it is not 0

`slice` returns `(Str){ start == 0 ? self.data : self.data + start, end - start }`. A view whose `data` is null has `len` 0, so `start` is 0 there and nothing is added to null. clang folds the select into the plain add at `-O1` and above, so the cost stays an add and a subtract.[^slice-fold] `cut` and `std::text::ascii::trim` get their fix through `slice`.

### 3. `String::append` returns at once for an empty text

`append` starts with `if (text.len == 0) { return (Error){}; }`. An empty append changes nothing (the terminator is already there), so returning first is the same result with no `memcpy`. After that test, `append_growing` is reached only with `text.len > room >= 0`, so its `memcpy` always gets a non-empty view; its doc comment says so, and it gets no test of its own.[^append-growing]

### 4. `std::fmt`'s decimal scanner returns at once for an empty text

`scan_decimal` ([lib/std/fmt.cove:691](lib/std/fmt.cove#L691)) computes `text.data + text.len` and `p - start_digits` before it reads a byte. It gets `if (text.len == 0) { return (DecimalText){}, false; }` first. `parse_bits` then takes its `!valid` path: `text.slice(0, 0)` (fixed by Decision 2) and two `equals` that fail on the length, so `parse_double` and `parse_float` return `INVALID_NUMBER`, as they do today for `""`.

### 5. The simdutf binding tests the length before calling simdutf

Each function of [lib/std/text/simdutf.cove](lib/std/text/simdutf.cove) that takes a `Str` or `Utf8` returns its empty result for a view of length 0 without calling simdutf. That covers `validate`, `count`, `to_utf16_length`, `to_utf16`, `to_utf32`, `to_base64`, `from_base64_length` and `from_base64`. simdutf's C API does not say that it accepts a null pointer.[^simdutf-null] Each test is a `?:` in the existing `return` or initializer, so most functions stay one statement. The results are the ones simdutf gives for empty input: `validate` gives `({ s.data, 0 }, true)`, `from_base64` gives `(0, success)`, and every other function gives 0.

### 6. The places that need no change

| Place | Why it needs no change |
| --- | --- |
| `Str::find` ([string.cove:99](lib/std/string.cove#L99)) | an empty needle returns 0 first; otherwise the loop runs only while `self.len - i >= needle.len >= 1`, so both views have bytes and non-null `data` |
| `Str::contains`, `Str::cut`, `Str::as_str`, `impl ops::Ord`, `impl ops::Eq` | they call `find`, `slice`, `compare` or `equals`, or copy the view |
| `view(text)` | takes a C string, which `strlen` already needs non-null |
| `String::as_str`, `impl ops::Eq for String` | a `String`'s bytes are `_small` or `_ptr`, never null |
| `String::append_growing` | reached only with a non-empty text (Decision 3) |
| `impl Hash for Str` ([hash.cove:109](lib/std/hash.cove#L109)) | `rapidhash` documents and handles null at size 0 ([hash.cove:192-195](lib/std/hash.cove#L192)), tested at [hash_test.cove:165](tests/std/source/hash_test.cove#L165); `siphash13` reads nothing at size 0, tested at [hash_test.cove:222](tests/std/source/hash_test.cove#L222) |
| `std::text::utf8`'s `decode`, `validate`, `count` | `decode` tests `s.len == 0` before reading; `validate` and `count` loop only while `i < len`, and `validate` returns `s` itself when empty |
| `std::text::ascii::equals_ignore_case` | compares lengths, then loops only while `i < a.len` |
| `std::fmt`'s `parse_digits`, `parse_uint`, `parse_int` | `parse_digits` loops to `len` and reports `INVALID_NUMBER` for `len == 0`; `parse_int` reads `data[0]` only when `len > 0`, then calls `slice` |
| `std::fmt`'s `digit_at`, `truncate_mantissa`, appenders | they read a `DecimalText` that `scan_decimal` built from a non-empty text, or views of stack buffers |
| `std::test`'s `same_bytes`, `record` | `same_bytes` already guards ([test.cove:80](lib/std/test.cove#L80)); `record`'s callers pass literals and stack buffers |
| `std::map`, `std::set`, `std::sort` | they reach a `Str` only through its `Hash`, `Eq` and `Ord`, fixed above |
| `std::list` | takes no `Str`; its `grow` already guards `memcpy` ([list.cove:51](lib/std/list.cove#L51)) |
| `std::io` | takes no `Str`: its `write_bytes` and `read_bytes` take a pointer and a size, as `fwrite` and `fread` do (Non-Goals) |
| the debugger scripts (`editors/vscode/debugger/`) | `quoted` in `cove_gdb.py` and `cove_lldb.py` reads no memory for length 0, so a zero `Str` shows as `""`; no field of `Str` changes |
| the spec | it never states the rule; [spec.md:987](docs/spec.md#L987) says a `""` literal's `data` points at its null character, which stays true |

### 7. `std::test` guards its two copies of a caller's text

`quote` ([test.cove:283](lib/std/test.cove#L283)) passes `text.data ?? ""` to `%.*s`, since `%s` needs an array even with precision 0. `expect_abort` ([test.cove:390](lib/std/test.cove#L390)) wraps its `memcpy` in `if (text.len != 0)`, as `list::grow` does.[^quote]

### 8. The `Utf8` decision is reworded, and the code stays as it is

The decision becomes: a `Utf8` is made only by functions that check their input or produce valid UTF-8, today `validate` and `std::text::simdutf`'s conversions to UTF-8. This wording describes what the code already does, so no code changes. The API stays as easy to use: the old wording would have made `from_utf16` and `from_utf32` return a `Str`, which a caller then had to validate again before `count` or `to_utf16`.[^utf8-usage] "Pending the user's review" goes from `.agents/ssot/strings.md` and `.agents/ssot/std-simdutf.md`, and the documents that state the old rule follow.

---

## Internal Structure

The edits in [lib/std/string.cove](lib/std/string.cove), as they will read:

```cove
struct Str {
    const char *data;    // may be null when len is 0, as in a zero-initialized Str; see the comment on Str's methods
    size_t len;          // the number of bytes at `data`
}

// memcmp, memchr and memcpy need non-null pointers even for 0 bytes, and C23 leaves null + 0 undefined, so each method
// tests a length before it passes `data` on or adds to it.
impl Str {
    inline bool equals(Str other) const {
        return self.len == other.len && (self.len == 0 || memcmp(self.data, other.data, self.len) == 0);
    }

    inline int compare(Str other) const {
        size_t common = self.len < other.len ? self.len : other.len;
        int order = common == 0 ? 0 : memcmp(self.data, other.data, common);
        …                                                     // unchanged
    }

    inline Str slice(size_t start, size_t end) const {
        // start is 0 when data is null; clang folds the select into the add.
        return (Str){ start == 0 ? self.data : self.data + start, end - start };
    }

    inline bool starts_with(Str prefix) const {
        return prefix.len <= self.len && (prefix.len == 0 || memcmp(self.data, prefix.data, prefix.len) == 0);
    }

    inline bool ends_with(Str suffix) const {
        return suffix.len <= self.len &&
               (suffix.len == 0 || memcmp(self.data + self.len - suffix.len, suffix.data, suffix.len) == 0);
    }

    inline size_t find_byte(char c) const {
        const char *at = self.len == 0 ? nullptr : memchr(self.data, c, self.len);
        …                                                     // unchanged
    }
}
```

The `//` comment above `impl Str` must be followed by a blank line or sit inside the impl, so that it does not become the impl's doc comment (docs/std/README.md, Doc comments). Put it as the first lines inside `impl Str {`, followed by a blank line, before `as_str`'s doc comment.

`String::append` gets, as its first statement:

```cove
        if (text.len == 0) {    // nothing to add, and an empty view's data may be null, which memcpy does not take
            return (Error){};
        }
```

The simdutf binding's pattern, shown on three of its functions:

```cove
inline (Utf8, bool) validate(Str s) {
    simdutf_result r = s.len == 0 ? (simdutf_result){} : simdutf_validate_utf8_with_errors(s.data, s.len);
    …                                                         // unchanged
}

inline size_t count(Utf8 text) { return text.len == 0 ? 0 : simdutf_count_utf8(text.data, text.len); }

inline size_t from_base64_length(Str text) {
    return text.len == 0 ? 0 : simdutf_maximal_binary_length_from_base64(text.data, text.len);
}
```

`(simdutf_result){}` is `{ SIMDUTF_ERROR_SUCCESS, 0 }`, since `SIMDUTF_ERROR_SUCCESS` is 0 in `simdutf_c.h`. A struct `?:` and a `nullptr`-or-`memchr` `?:` both compile with the stack's cove (checked on scratch files).

---

## Ordered Implementation Steps

1. **Tests first.** Add the tests of `## Expected Behaviour` (each test's name contains `zero_str`, so `--filter zero_str` selects them all):
    - `tests/std/source/string_test.cove`: `a_zero_str_through_every_str_method`, `a_zero_str_appends_nothing`, `expect_abort_takes_a_zero_str`.
    - `tests/std/source/sort_test.cove`: `zero_strs_sort_and_search_as_empty_views`.
    - `tests/std/source/map_test.cove`: `a_zero_str_key_is_the_empty_key`.
    - `tests/std/source/hash_test.cove`: `a_zero_str_hashes_as_the_empty_view`.
    - `tests/std/source/fmt_test.cove`: `parsing_a_zero_str_is_invalid`.
    - `tests/std/source/text/ascii_test.cove`: `ascii_takes_a_zero_str`.
    - `tests/std/source/text/utf8_test.cove`: `utf8_takes_a_zero_str`.
    - `tests/simdutf/source/simdutf_test.cove`: `simdutf_takes_a_zero_str`.

    Check that they catch the bug: run the UBSan check of `## Verification` now. It must fail, with UBSan reports at the `memcmp`, `memchr` and `memcpy` lines of `string.cove` (63, 69, 83, 88, 93, 239 before the edits).

2. **`lib/std/string.cove`.** Apply `## Internal Structure`: the field comment at line 20, the comment inside `impl Str`, `equals`, `compare`, `slice`, `starts_with`, `ends_with`, `find_byte`, and the first statement of `append`. Add to `append_growing`'s doc comment, after "so call `append` instead.": "`text` is never empty, since `append` returns before growing for an empty one." Check: `grep -n 'memcmp\|memchr\|memcpy' lib/std/string.cove` shows each call behind a length test, except `find`'s (Decision 6) and `append_growing`'s.

3. **`lib/std/test.cove`.** In `quote`, pass `text.data ?? ""` for `%.*s`. In `expect_abort`, wrap the `memcpy` at line 390 in `if (text.len != 0) { … }` with the comment `// memcpy needs a non-null source even for 0 bytes`.

4. **`lib/std/fmt.cove`.** Make `if (text.len == 0) { return (DecimalText){}, false; }` the first statement of `scan_decimal`, before `const char *p`, with the comment `// null + 0 and null - null are undefined in C23, and an empty view's data may be null`. Leave a blank line after it, as the conventions want after a multi-line statement.

5. **`lib/std/text/simdutf.cove`.** Apply Decision 5 to the eight functions, as `## Internal Structure` shows. `to_utf16_length` and `from_base64_length` no longer fit one 120-column line, so their bodies go on their own lines; `from_base64` keeps its `simdutf_result r = …;` shape with the `?:` inside, broken after `:`. In the module comment (lines 5-9), change "so a call is the C call;" to "so a call is the C call, which a function given an empty `Str` or `Utf8` skips, since simdutf's C API does not say that it takes the null pointer such a view may hold;". Check: `grep -c 'len == 0 ?' lib/std/text/simdutf.cove` prints 8.

6. **`lib/std/text/utf8.cove`.** Reword `Utf8`'s doc comment (lines 13-16) to: "Bytes known to be valid UTF-8, made only by functions that check their input or produce valid UTF-8: validate, and std::text::simdutf's conversions to UTF-8. A zero-initialized Utf8 is the empty text. Every Str method works on it, promoted."

7. **Documents for rule 1.**
    - `docs/std/string.md`: in the `Str` row (line 44) add "; `data` may be null when `len` is 0". Replace the bullet at lines 102-103 with: "`data` may be null when `len` is 0, as in a zero-initialized `Str` (`{}`), a zeroed struct or the key of the `Entry` a failed `remove` returns. Every function and method of std that takes a `Str` accepts it as the empty view, equal to `""`. Each one tests a length before it passes `data` to `memcmp`, `memchr` or `memcpy`, which need non-null pointers even for 0 bytes." Update the cost cells: `equals` (line 63) "a length compare, then `memcmp` when the length is not 0"; `compare` (64) "`memcmp` of the shorter length, when it is not 0"; `starts_with`/`ends_with` (66) "a compare, then `memcmp` when `p` is not empty"; `find_byte` (67) "a test of the length, then `memchr`"; `append` (86) starts "a test of `t`'s length, a test of bit 0 of `_alloc`, …"; in `append_growing`'s Does cell (87) add "never with an empty `t`". `slice` (65) keeps "an add and a subtract".
    - `docs/std/README.md`, Rules for every module: add after the Errors bullet: "Empty views: a `Str` or `Utf8` of length 0 may have a null `data`, as a zero-initialized one (`{}`) has, and every std function that takes one accepts it ([std::string](string.md))."
    - `docs/std/text.md`, std::text::simdutf: add a bullet after the room bullet: "A function given an empty `Str` or `Utf8` returns its empty result, `0` or a `Utf8` of length 0 that is valid, without calling simdutf, since simdutf's C API does not say that it takes a null pointer."

8. **Documents for rule 2.**
    - `docs/std/text.md` line 47: "bytes known to be valid UTF-8, from `validate` or a conversion to UTF-8 of `std::text::simdutf`: …". Lines 57-58: "Only functions that check their input or produce valid UTF-8 make a `Utf8`: today `validate`, and `std::text::simdutf`'s `from_utf16` and `from_utf32`, whose output is valid by construction. Cove cannot stop other code from writing `(Utf8){ … }`, so do not."
    - `docs/rationale.md:1406`: "with a checked `Utf8` made by validation" becomes "with a checked `Utf8` made only by validation or by a conversion whose output is valid UTF-8".
    - `ROADMAP.md:49`: "made only by `utf8::validate`" becomes "made only by functions that check their input or produce valid UTF-8 (`utf8::validate`, simdutf's conversions to UTF-8)".

9. **Decisions.**
    - `.agents/ssot/strings.md`: in the summary line (line 3), after "`Str` is a view", add "whose `data` may be null when empty". In Decisions (line 7), replace the parenthesis after "made only by `validate`" so the sentence reads "`std::text::utf8` has `Utf8` (`compose Str bytes;`), made only by functions that check their input or produce valid UTF-8, today `validate` and `std::text::simdutf`'s conversions to UTF-8 (user decision, 2026-12-05; [the simdutf binding](std-simdutf.md)), and `std::text::ascii` locale-free ASCII classes." Append to Decisions: "A `Str`'s `data` may be null when its `len` is 0, as in a zero-initialized `Str`, and every std function taking a `Str` handles that (user decision, 2026-12-05). It replaces the rule that `data` is never null, which `{}`, zeroed structs and a map's empty results broke, reaching `memcmp`, `memchr` and `memcpy` with null and null + 0 arithmetic, all undefined in C23." Append to Plan choices: "From plan `str-empty-null`: each function tests a length beside its existing one; `slice` adds `start` only when it is not 0, which clang folds into the add; `append` returns at once for an empty text, so `append_growing` never gets one and has no test; `std::test`'s `quote` passes `text.data ?? \"\"` to `%.*s`; `std::fmt`'s `scan_decimal` returns at once for an empty text."
    - `.agents/ssot/std-simdutf.md`: add to Decisions: "User decision (2026-12-05): `from_utf16` and `from_utf32` return a `Utf8`, since [strings](strings.md) lets a function that produces valid UTF-8 make one." In Plan choices, cut "so they make a `Utf8` from output valid by construction, beside `validate`, which [strings](strings.md) records as its only maker by user decision (this choice pending the user's review)" down to "so they make a `Utf8` from output valid by construction", and add "a function given an empty `Str` or `Utf8` returns without calling simdutf, whose C API does not say that it takes a null pointer (plan `str-empty-null`)".
    - `.agents/ssot/README.md` line 36: after "`Str` is a view", add "whose `data` may be null when empty".

    Check: `grep -rn "pending the user" .agents/ssot/strings.md .agents/ssot/std-simdutf.md` prints nothing; `grep -rn "never null" lib/std docs/std .agents/ssot` prints nothing about `Str`.

10. **Verification.** Run everything in `## Verification`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/string.cove` |
| Modify | `lib/std/test.cove` |
| Modify | `lib/std/fmt.cove` |
| Modify | `lib/std/text/simdutf.cove` |
| Modify | `lib/std/text/utf8.cove` |
| Modify | `tests/std/source/string_test.cove` |
| Modify | `tests/std/source/sort_test.cove` |
| Modify | `tests/std/source/map_test.cove` |
| Modify | `tests/std/source/hash_test.cove` |
| Modify | `tests/std/source/fmt_test.cove` |
| Modify | `tests/std/source/text/ascii_test.cove` |
| Modify | `tests/std/source/text/utf8_test.cove` |
| Modify | `tests/simdutf/source/simdutf_test.cove` |
| Modify | `docs/std/string.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/std/text.md` |
| Modify | `docs/rationale.md` |
| Modify | `ROADMAP.md` |
| Modify | `.agents/ssot/strings.md` |
| Modify | `.agents/ssot/std-simdutf.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

`z` is `(Str){}` (null `data`, `len` 0) and `e` is `""`. Every row is a unit test in the file named in step 1; each also passes under UBSan once the fix is in.

| Call | Result |
| --- | --- |
| `z.equals(e)`, `e.equals(z)`, `z == e`, `z.equals(z)` | `true` |
| `z.equals("a")` | `false` |
| `z.compare(e)`, `z.compare(z)` | `0` |
| `z.compare("a")`; `view("a").compare(z)` | `-1`; `1` |
| `z < view("a")` | `true` |
| `z.as_str().len`, `z.slice(0, 0).len` | `0` |
| `z.starts_with(e)`, `z.ends_with(z)`, `view("abc").starts_with(z)`, `view("abc").ends_with(z)` | `true` |
| `z.starts_with("a")`, `z.ends_with("a")` | `false` |
| `z.find_byte('a')`, `z.find_byte('\0')` | `NOT_FOUND` |
| `z.find(e)`, `view("abc").find(z)` | `0` |
| `z.find("a")` | `NOT_FOUND` |
| `z.contains(z)` | `true` |
| `z.cut("=")` | `(len 0, len 0, false)` |
| `view("a=b").cut(z)` | `("", "a=b", true)` |
| `test::equal_text(z, "")` | passes |
| `String s = {}; s.append(z)` | success; `s.len() == 0`, `s.data()[0] == '\0'` |
| `s` holding `"ab"`, then `s.append(z)`; the same with 40 bytes on the heap | success; `s` unchanged, still null-terminated |
| `sort::sort<Str>({ "b", z, "a", "" }, 4)` | lengths 0 and 0 first, then `"a"`, `"b"` |
| then `sort::search<Str>(words, 4, z)` | `(0, true)` |
| `Map<Str, int> m = {}`: `m.get(z)` | `nullptr` |
| `m.put("", 1)`, then `m.get(z)` | points to `1` |
| `m.put(z, 2)`, then `m.len()`, `*m.get("")` | `1`, `2` |
| `m.remove(z)` | found, value `2` |
| `z.hash(0)` | equals `e.hash(0)` and `hash::rapidhash(nullptr, 0, 0)` |
| `fmt::parse_int(z, 10)`, `fmt::parse_uint(z, 10)` | `0`, `INVALID_NUMBER` |
| `fmt::parse_double(z)`, `fmt::parse_float(z)` | `0`, `INVALID_NUMBER` |
| `ascii::trim(z).len` | `0` |
| `ascii::equals_ignore_case(z, "")`; `ascii::equals_ignore_case(z, "a")` | `true`; `false` |
| `utf8::validate(z)` | `(len 0, true)` |
| `utf8::decode(z)` | `(REPLACEMENT, 0)` |
| `utf8::count((utf8::Utf8){})` | `0` |
| `test::expect_abort(z)`, then `abort()` | the test passes, in debug and both release runs |
| `simdutf::validate(z)` | `(len 0, true)` |
| `simdutf::count`, `to_utf16_length` of `(simdutf::Utf8){}` | `0` |
| `simdutf::to_utf16`, `to_utf32` of `(simdutf::Utf8){}` into a one-element buffer holding `0xFFFF` | `0`, the buffer still `0xFFFF` |
| `simdutf::to_base64(z, out, simdutf::BASE64)`, `simdutf::from_base64_length(z)` | `0` |
| `simdutf::from_base64(z, out, simdutf::BASE64)` | `0`, success |

Manual only: none of the null + 0 cases (`slice`, `ends_with`, `scan_decimal`) shows in a test result or under clang 20's UBSan, so they are checked by reading the diff against Decisions 2 and 4.[^ubsan]

---

## Verification

- `make` builds.
- `make test`, only through the memory-guarded wrapper of the user's memory notes, one heavy run at a time: everything passes, the three std runs and both simdutf runs included.
- **UBSan check** (step 1 before the fix, and again after it), also through the guard: copy `tests/std` to a scratch directory, append to its `cove.project`

    ```toml
    [build]
    cflags = ["-fsanitize=undefined"]
    ldflags = ["-fsanitize=undefined"]
    ```

    and run `cove test --filter zero_str` there. Before the fix it fails, with `runtime error: null pointer passed as argument` at `string.cove`'s `memcmp`, `memchr` and `memcpy` lines. After the fix it passes with no `runtime error` line. `--cflag` alone does not reach a project's link ([docs/build.md:785](docs/build.md#L785)), which is why the flags go in `cove.project`. Repeat the after-fix run on a copy of `tests/simdutf` when pkg-config finds simdutf.
- Size: `git diff <start point> -- lib/std | grep '^+[^+]' | grep -vE '^\+\s*($|//|/\*\*|\*)' | wc -l` prints at most 40. The start point is `feature/std-number-parsing`, or `main` once that stack is merged.
- `tests/project/test_vscode.sh`, inside `make test`, passes: every declaration keeps its doc comment.
- `make docs` builds with `--strict` when the venv exists.

---

## Documentation Impact

No public API is added or removed. The documents that state either rule change in steps 7 to 9: `docs/std/string.md`, `docs/std/README.md`, `docs/std/text.md`, `docs/rationale.md`, `ROADMAP.md` and three files under `.agents/ssot/`. The spec, the tour, `docs/from-c.md` and the README need no change: none of them states either rule.

---

## Potential Challenges

- The `//` comment for `impl Str` could turn into the impl's doc comment. Put it inside the impl, followed by a blank line (Internal Structure).
- Lines over 120 columns in `simdutf.cove`. Break as step 5 says; `ends_with` in `string.cove` is already shown broken.
- The new tests pass before the fix as well as after: the undefined calls return the right values on glibc. Only the UBSan check shows the bug, so run it before step 2 and after.

---

## Critical Files

- [lib/std/string.cove](lib/std/string.cove): `Str`'s methods and `String::append`, the main subject.
- [lib/std/test.cove:79-81](lib/std/test.cove#L79): the precedent guard; also `quote` and `expect_abort`.
- [lib/std/list.cove:51](lib/std/list.cove#L51): the precedent `len != 0` before `memcpy`.
- [lib/std/fmt.cove:691](lib/std/fmt.cove#L691) and [1057](lib/std/fmt.cove#L1057): `scan_decimal` and its caller `parse_bits`.
- [lib/std/text/simdutf.cove](lib/std/text/simdutf.cove): the binding.
- [lib/std/hash.cove:192](lib/std/hash.cove#L192): `rapidhash`'s doc comment, the wording model for "may be null when ... is 0".
- [docs/std/README.md](docs/std/README.md), Rules for every module: the doc-comment rules the edits must keep.
- [.agents/ssot/strings.md](.agents/ssot/strings.md) and [.agents/ssot/std-simdutf.md](.agents/ssot/std-simdutf.md).

---

## Non-Goals

- **A permanent UBSan run in `make test`.** The user decided for one (2026-12-05); it is the separate plan `plans/std-ubsan-tests.md`, which follows this one, so this plan keeps only its manual UBSan check before and after the fix.[^ubsan]
- **Pointer-and-size functions that take no `Str`.** `std::io`'s `write_bytes` and `read_bytes`, and simdutf's `from_utf16_length`, `from_utf16` and `from_utf32`, take a pointer and a count, as C does. The rule here is about `Str`.
- **A test of `quote`'s output for a zero `Str`.** It shows only in a failed check's report, which `tests/project/test_cove_test.sh` tests with fixed pass and fail counts. The `quote` change is one expression.

---

## Notes

[^why-guard]: The rule could also have been kept and enforced, with `Str s = {};` made an error or every producer of a `Str` fixed. A zero-initialized struct is the normal empty value in C and in this std (`String`, `List`, `Map` are all usable zeroed), and a zero `Str` reaches std from places that cannot be enforced: zeroed memory, a map's failed `remove`, a user's struct. Testing the length costs a compare at places that already compare lengths, and a constant length (a literal) folds it away.

[^slice-fold]: Checked with clang 20 at `-O2` on a C copy of `slice`: the function compiles to `lea`, `sub`, `mov`, `ret`, the same as the plain add. At `-O0` it is a select, which only debug builds pay.

[^append-growing]: `append` calls `append_growing` only when `text.len > room`, and `room` is unsigned, so `text.len >= 1` there. `append_growing` is public only because `append` is `inline` (spec 7.5), and its doc comment already says to call `append` instead. A test of its own would cover only a call its documentation rules out.

[^simdutf-null]: `simdutf_c.h` declares no `nonnull` attributes, so a null argument is no undefined behaviour in Cove's own C. Whether simdutf accepts one is up to simdutf. v9.5.1's generic UTF-8 validator says that an empty input's "pointer may be null" (`src/generic/utf8_validation/utf8_validator.h:33` of the pinned clone), and its block reader skips `memcpy` for an empty tail (`src/generic/buf_block_reader.h:58-60`). No such statement was found for counting, conversion or base64, across simdutf's several kernels. Its C tests pass `nullptr, 0` only to other functions. Testing the length in the binding is exact and costs a compare before a call that does a whole pass.

[^quote]: `text.data ?? ""` is used there rather than a length test because the call needs a valid pointer, not a skipped call: `snprintf` must still write the quotes and `(0 bytes)`. A null `data` implies `len` 0, so the replacement never shows.

[^utf8-usage]: Every caller of `from_utf16` and `from_utf32` in the tree (`tests/simdutf/source/simdutf_test.cove:120-171` and `:285-299`) reads the result as a `Utf8`, and `docs/std/text.md`'s example passes a `Utf8` on to `to_utf16_length`. Under the old wording these functions would return a `Str`, and each such caller would add a `validate` pass to get the `Utf8` back.

[^ubsan]: Measured on the stack's compiler with a scratch program sending a zero `Str` through each method, built with `cove run --cflag -fsanitize=undefined`: UBSan's `nonnull-attribute` check, part of `-fsanitize=undefined`, reported `null pointer passed as argument` at `string.cove:63, 69, 83, 88, 93` (`equals`, `compare`, `starts_with`, `ends_with`, `find_byte`) and `239` (`append`), all through glibc's `nonnull` declarations. A plain C program with `p + n`, `p` null and `n` 0, built with clang 20 and `-fsanitize=pointer-overflow -std=c23`, reported nothing, so clang 20's UBSan does not catch null + 0 in C. simdutf's own code is not built with the sanitizer, so nothing inside it is checked. `cove test` sets `halt_on_error=1` (docs/build.md:721-725), so one report fails a test. The flags must go in a project's `cove.project`, `[build]` `cflags` and `ldflags`, since `--cflag` reaches only the compile in a project.

---

## Implementation Notes

- No deviation from the steps. The budget measures 33 added lines of code in `lib/std` against the start point `f18fa4ac` (the tip of `feature/std-parsing-follow-ups`), with 17 removed.
- The UBSan check before the fix failed five of the nine `zero_str` tests with `null pointer passed as argument` at `string.cove:63`, `:69` and `:239` and at `test.cove:390` (`expect_abort`'s `memcpy`), each test stopping at its first report; after the fix all nine pass with no `runtime error` line. The simdutf project, against simdutf v9.5.1 built by `make simdutf` from the local clone, passes all 12 tests under the same flags.
- The commit of documents holds `ROADMAP.md` with `docs/`, as step 8 groups them; the decision files have their own commit.
