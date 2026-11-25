# std::test

[The standard library](README.md)

`std::test` is what a test calls. A test is an exported `void name()` marked `[[test]]` in a `*_test.cove` file beside
the code it tests (spec 7.8), and [`cove test`](../build.md#testing) runs each in a process of its own.

```cove
// score.cove
import std::libc::assert;

/** score, at most 100. */
int clamp(int score) {
    return score > 100 ? 100 : score;
}

/** The whole tens in score, which must not be negative. */
int tens(int score) {
    assert(score >= 0);

    return score / 10;
}
```

```cove
// score_test.cove
import score;
import std::test;

[[test]] void clamps_high_scores() {
    test::equal<int>(score::clamp(250), 100);
}

[[test]] void tens_checks_its_argument() {
    if (!test::debug_checks()) {
        test::skip("built without asserts");
    }

    test::expect_abort();
    (void)score::tens(test::opaque<int>(-1));
}
```

`cove test` then gives `2 passed, 0 failed, 0 skipped`, and `cove test --release`, whose asserts are off,
`1 passed, 0 failed, 1 skipped`. A failed check prints its file, line and text, then what it knows of the values; with
`clamp` broken to return `score`:

```console
source/score_test.cove:6: check failed: test::equal<int>(score::clamp(250), 100);
       got: 250
  expected: 100
```

`import std::test;` gives these names as `test::name`, and passes on `size_t` unqualified and as `test::size_t`, and
`Error` and `Str` as `test::Error` and `test::Str`, with their methods (spec 2.2).

## Checks

Every check returns an `Outcome`, and Cove passes it to `report` with the call's file, line and text, which prints a
failure (spec 7.8). Each is `[[discardable]]`, so a check is a plain statement. A check fails the test but lets it go
on; `require` and `succeeded` stop it, so a later step that needs the checked value does not run.

| Function | Passes when | On failure | Cost of a pass |
| --- | --- | --- | --- |
| `check(ok)` | `ok` | counts a failure | inline; one branch |
| `require(ok)` | `ok` | counts a failure and stops the test | inline; one branch |
| `checkf(ok, format, …)` | `ok` | counts a failure and prints the `printf` text under it, such as the row of a table that failed | a call |
| `succeeded(e)` | `!e.failed()` | prints `error::message(e)` and stops the test | a call |
| `equal<T>(got, expected)` | `got == expected` | prints both values | a call, inline where the C compiler chooses; the printing is out of line |
| `equal_text(got, expected)` | the bytes of the two `Str`s are equal | prints both texts in quotes, cut after 128 bytes, with their lengths; a literal converts to `Str` (spec 7.7) | a call |
| `equal_c_text(got, expected)` | the two C strings are equal, or both are null | as `equal_text`, with `(null)` for a null pointer | a call |

Helpers:

| Function | Does |
| --- | --- |
| `opaque<T>(x)` | `x`, read back through a `volatile`, so the optimizer cannot compute the result of a call on it at compile time |
| `debug_checks()` | whether the build keeps `assert`: false with `NDEBUG`, as in a release build ([building programs](../build.md#coveproject)) |
| `expect_abort()` | from here on the test passes only if it aborts; call it just before the statement that must abort, after every check |
| `skip(reason)` | stops the test and reports it as skipped, with `reason`, or as failed if a check had failed |

The checks never follow `NDEBUG`, so a release run still checks. A test of an `assert` starts with
`if (!test::debug_checks()) { test::skip(…); }`, as in the example above: where the assert is removed, `expect_abort`
fails with "expected an abort, but the test returned".

## The values equal prints

`equal<T>` takes a `T` that satisfies `ops::Eq` (spec 8.8) and `Show`, a trait with one impl per built-in arithmetic
type, `long double` and `bool` included, and for `void *` and `const void *`. A typedef of one of them, such as
`size_t` or `int32_t`, is that type. For the others:

- a struct: compare what matters with `check`, or its fields with `equal`;
- a `Str` or a `String`: `equal_text(s.as_str(), "text")`;
- a C string: `equal_c_text`; `equal<char *>` does not compile, since it would compare addresses;
- another pointer: `equal<const void *>(p, q)`, to which an object pointer converts; `equal<int *>` does not compile.

`Show` is replaced when std has formatting (`std::fmt`).

## Conversions

In a test build a narrowing conversion in a test file's own code is an error (spec 7.8), so a value is compared as the
type it has: `equal<int>(4294967296UL, 0)` would otherwise pass, the argument converted to `int` before the compare.

| In a test file | Result |
| --- | --- |
| `test::equal<int>(opaque_ulong, 0)`, `test::equal<int>(3.9, 3)` | a C compile error at the test's line |
| `test::equal<size_t>(v.len(), 5)` | compiles |
| `test::equal<int>(v.len(), 5)` | error: write `equal<size_t>` |
| `test::equal<bool>(2, true)` | passes: any scalar converts to `bool` (a known gap) |
| `test::equal<unsigned>(-1, 4294967295U)` | passes: signedness is not checked (a known gap) |

The rule covers the test file's own functions, not the copies of generic and `inline` functions it uses, which compile
as in any build, nor helper modules.

## Limits

- A reported line is the line where the call starts, so a call over several lines shows its first.
- Any abort satisfies `expect_abort`, also another `assert` or a sanitizer's abort, so a test of an assert cannot
  tell which assert fired: call `expect_abort` just before the one statement that must abort.
- A failed check in a forked child does not fail the test. A check called through a function pointer, or through a name
  in parentheses, counts but reports no place, and `require` there does not stop the test.
- A header or module that a test imports can change the C of the code under test, as `NDEBUG` defined by a header
  would, since the C headers of a program are shared.
- A floating `equal` is `==`, so NaN equals nothing, and `-0.0` equals `0.0`.
- The rest of what `std::test` exports (`Case`, `report`, `count_failure`, `print_failure`, `unequal`,
  `unequal_values` and `run`, and the constants `PASSED_STATUS`, `SKIPPED_STATUS`, `USAGE_STATUS`, `SHOWN_MAX`,
  `QUOTED_MAX` and `DETAILS_MAX`) is for the C that `cove test` generates and for `std::test`'s own inline functions,
  not for tests.
