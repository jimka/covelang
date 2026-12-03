# std::test

[The standard library](README.md)

`std::test` is what a test calls. A test is an exported `void name()` marked `[[test]]` in a `*_test.cove` file beside
the code it tests (spec 7.8), and [`cove test`](../build.md#testing) runs each in a process of its own. A `[[bench]]`
function in the same files is a benchmark, which `cove test --bench` runs with [`std::bench`](bench.md).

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

    test::expect_abort("score >= 0");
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

A module of helpers that several test files share is itself a test file, such as `source/fixtures_test.cove`, without
tests: the test files import it, and it follows their rules (spec 7.8).

`import std::test;` gives these names as `test::name`, and passes on `size_t` unqualified and as `test::size_t`, and
`Error` and `Str` as `test::Error` and `test::Str`, with their methods (spec 2.2).

## Checks

Every check returns an `Outcome`, and Cove passes every call whose result is an `Outcome` to `report` with the call's
file, line and text, which prints a failure that no report printed yet (spec 7.8): a check through a pointer reports
at its call, and a helper of the test's own that returns a check's `Outcome` reports once, at the check inside it.
Each check is `[[discardable]]`, so it is a plain statement. A check fails the test but lets it go on; `require` and
`succeeded` stop it, so a later step that needs the checked value does not run.

| Function | Passes when | On failure | Cost of a pass |
| --- | --- | --- | --- |
| `check(ok)` | `ok` | counts a failure | inline; one branch |
| `require(ok)` | `ok` | counts a failure and stops the test | inline; one branch |
| `checkf(ok, format, …)` | `ok` | counts a failure and prints the `printf` text under it, such as the row of a table that failed | a call |
| `succeeded(e)` | `!e.failed()` | prints `error::message(e)` and stops the test | a call |
| `equal<T>(got, expected)` | `got == expected`; its arguments take no conversion ([Conversions](#conversions)) | prints both values | a call, inline where the C compiler chooses; the printing is out of line |
| `equal_text(got, expected)` | the bytes of the two `Str`s are equal | prints both texts in quotes, cut after 128 bytes, with their lengths; a literal converts to `Str` (spec 7.7) | a call |
| `equal_c_text(got, expected)` | the two C strings are equal, or both are null | as `equal_text`, with `(null)` for a null pointer | a call |

Helpers:

| Function | Does |
| --- | --- |
| `opaque<T>(x)` | `x`, read back through a `volatile`, so the optimizer cannot compute the result of a call on it at compile time |
| `debug_checks()` | whether the build keeps `assert`: false with `NDEBUG`, as in a release build ([building programs](../build.md#coveproject)) |
| `expect_abort(text)` | from here on the test passes only if it aborts and prints `text` after this call; `""` accepts any abort. Call it just before the statement that must abort. A text over 256 bytes, or a descriptor 2 that is not the file `cove test` opened, fails the test with that reason |
| `skip(reason)` | stops the test and reports it as skipped, with `reason`, or as failed if a check had failed |
| `mock(f, fake)` | replaces `f` until `unmock(f)` or the test's end; under `--release`, skips the test ([Mocks](#mocks)). Costs a hook test per call of a mocked function, in debug test builds only |
| `unmock(f)` | makes `f` itself again |

The checks never follow `NDEBUG`, so a release run still checks. A test of an `assert` passes its condition as written
in Cove, which a failed `assert` prints (`source/score.cove:11: tens: assertion failed: score >= 0`), so another assert
or a sanitizer's abort fails the test with `aborted, but printed no "score >= 0" after expect_abort`. It starts with
`if (!test::debug_checks()) { test::skip(…); }`, as in the example above: where the assert is removed, `expect_abort`
fails with "expected an abort, but the test returned". A check that failed before the abort fails the test.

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

The parameters of `equal`, `equal_text` and `equal_c_text` are `[[exact]]` (spec 7.13), so a check compares its values
as they are: an argument that C would convert first is a Cove error at that argument, where `equal<int>(4294967296UL,
0)` would otherwise pass, the argument converted to `int` before the compare. A constant is judged by its value, so
`equal<size_t>(v.len(), 5)` compiles.

| In a test | Result | Fix |
| --- | --- | --- |
| `equal<int>(n, 5)` for a `size_t n` | error: `unsigned long` converts to `int` | `equal<size_t>(n, 5)` |
| `equal<size_t>(n, 5)` | compiles: 5 fits | |
| `equal<uint8_t>(b, 300)` | error: `unsigned char` does not hold 300 | the value the test means |
| `equal<uint8_t>(b, UINT8_MAX)` | compiles: the macro's value, 255, fits | |
| `equal<unsigned>(u, -1)` | error: `unsigned` does not hold -1 | `equal<unsigned>(u, UINT_MAX)` |
| `equal<bool>(f, 2)` | error: `bool` holds 0 and 1 | `equal<bool>(f, true)` |
| `equal<float>(x, 0.1)` | error: 0.1 is no `float` | `equal<float>(x, 0.1f)` |
| `equal<char>(c, 'a')` | compiles: a character constant is a `char`'s | |
| `equal<const void *>(p, q)` | compiles: an object pointer keeps its address | |
| `equal_c_text(s, NULL)` | error: `NULL` is a `void *` | `equal_c_text(s, nullptr)` |
| `check(i == 1)` | compiles: `check`'s condition converts to `bool` as `if`'s does | |

A constant without a value is an error that says why: C leaves it undefined (`INT_MAX + 1`), C leaves it to the
implementation (`(char)200`), or Cove cannot tell, as for a macro call it cannot type or an enumerator `= sizeof(int)`,
which a cast to the type the argument should have answers.

The rule holds in every module and copy, generic and `inline` ones included, wherever a check is called. Test code
otherwise converts as C does: `int narrow = n;` in a test compiles as it would anywhere else.

## Mocks

A test replaces a function for the rest of its process with `test::mock(f, fake)`, where `fake` has `f`'s type, and
gets it back with `test::unmock(f)`. A test file also reaches every module's `static` names, as `m::name` (spec 7.9).
With this `source/net.cove`:

```cove
import c "time.h";

struct Conn {
    int fd;
}

impl Conn {
    int send(int n) { return self.fd + n; }
}

int send_twice() {
    Conn c = { 3 };

    return c.send(1) + c.send(2);
}

long uptime() { return time(nullptr) - 100; }

static int retries(int failures) { return failures + 1; }
```

and this `source/net_test.cove`:

```cove
import net;
import std::test;
import c "time.h";

static int hundred([[maybe_unused]] net::Conn *c, [[maybe_unused]] int n) { return 100; }
static time_t at_200([[maybe_unused]] time_t *t) { return 200; }

[[test]] void sends_twice() {
    test::mock(net::Conn::send, hundred);    // a method
    test::equal<int>(net::send_twice(), 200);
}

[[test]] void reads_the_clock() {
    test::mock(time, at_200);                // a C function
    test::equal<long>(net::uptime(), 100);
}

[[test]] void white_box() {
    test::equal<int>(net::retries(41), 42);  // a static function
}
```

`cove test` gives `3 passed, 0 failed, 0 skipped`, and `cove test --release`, which has no mocks,
`1 passed, 0 failed, 2 skipped`. A fake of the wrong type is a C compile error at the test's line.

You can mock a function where Cove code calls it; for anything else, put a Cove function in between and mock that. A
mocked Cove function is replaced in every call, through pointers, inline and generic copies, bounds and operators
included. A mocked C function is replaced where Cove code names it, which is why the test file imports its header.

| Target | Names |
|---|---|
| `dep::Conn::send` | `Conn`'s method `send` |
| `dep::Conn::dep::Read::take` | the method `take` of `Conn`'s impl of `Read`; plain `dep::Conn::take` is ambiguous when `Peek` defines `take` too |
| `dep::Box<int>::get`, `dep::Box<char>::get` | the generic impl's copy for `int`; the instance's own function for `char` |
| `CText::width` with `typedef const char *CText;` | the method `width` of `impl const char *` (spec 3.8) |
| `dep::B<long>::conv<int>`, `S::m::Pick::pick<int>` | a method's copy with type arguments of its own |
| `dep::twice<int>`, `dep::hidden`, `dep::version`, `atoi` | a generic's copy, a static, a binding, a C function, also where a body declares it, `int atoi(const char *);` |
| `dep_now`, the C name of `[[export("dep_now")]] long now()` | the Cove function `now`, in every call |

What cannot be mocked is an error, `cannot mock '<name>': ` and a reason, ending `; put a Cove function in between and
mock that (spec 7.9)`:

| Target | Reason |
|---|---|
| a variable, an enumerator | `it is not a function` |
| a C name with a macro of its name, also one optimization makes (`toupper` at `-O2`) | `it is a macro` |
| a C name the file's headers do not declare: a local, a `__builtin_`, a name of a header the file does not import | `Cove sees no C function of that name (is its header imported here?)` |
| a C function that clang reads as not returning, by any attribute or macro (`noreturn`, `_Noreturn`, `[[noreturn]]`, `[[gnu::noreturn]]`) | `it does not return` |
| a C function that a call with a stand-in per parameter is an error for in C | `Cove cannot tell whether it returns: ` and C's error |
| a Cove function with `...` or `...args` | `it takes a variable number of arguments` |
| a Cove function or binding marked `noreturn`, or with `const`, `pure`, `malloc`, `noreturn`, `returns_nonnull`, `unsequenced`, `reproducible`, `leaf`, `alloc_size` or `assume_aligned`, any prefix, also spelled `__name__` | `an attribute tells the C compiler what it does` |
| a generic with type arguments, inside a generic function | `a generic's copy is mocked only outside generic functions` |

Under `--release`, where nothing is replaced, a macro is not an error. A mocked C function in a file-scope, `static` or
`constexpr` initializer is an error, since C requires that value to be constant, and so is one as a `cleanup`
attribute's argument, `[[gnu::cleanup(free)]]`, which the C compiler calls where no hook is: call it in a `defer`
statement instead, `defer free(p);` (spec 7.12), whose call is mocked. The fake of a function with several results
must be the name of a function of exactly its type.

A static that a test file names, as `m::name` or through `import m { name };`, stays static in Cove, so the rules for
`inline` and generic functions see it as before, but has external linkage in the test build's C: it is declared in its
module's header without `static` and without `inline`. Naming a static generic gives every static of its module
external linkage. The module that defines `main` is reached like any other: in a test build its `main` is renamed, so a
test calls it as `m::main(argc, argv)`, and it returns 0 when its body reaches its end. Outside a test build, a
module's statics stay its own.

## Limits

- A reported line is the line where the call starts, so a call over several lines shows its first.
- `expect_abort("")` accepts any abort, also another assert's or a sanitizer's. A test that skips or expects an abort
  ends without LeakSanitizer's check, which runs only at a normal exit.
- `expect_abort` checks descriptor 2, not the `stderr` stream: after `stderr = fopen(…)`, what the abort writes through
  `stderr` goes to that file, and the test fails with `aborted, but printed no "<text>" after expect_abort`.
- A check called from C through a pointer counts but reports no place, as no Cove call wraps it.
- A header or module that a test imports can change the C of the code under test, as `NDEBUG` defined by a header
  would, since the C headers of a program are shared.
- A floating `equal` is `==`, so NaN equals nothing, and `-0.0` equals `0.0`.
- A mock does not replace C calling C, a macro's expansion, or a pointer to a C function saved before `mock` ran. A
  static of anonymous struct type cannot be reached, and `sizeof` of a reached array of unknown size does not compile.
  A reached static is declared in its module's header as written, so one whose declaration names another static, such
  as `static int copy[sizeof table / sizeof table[0]];` or a `constexpr` defined from another, compiles only when a
  test names that static too, and one that uses a macro its `.cove` file defines does not compile.
  A test that mocks `std::test`'s own functions gets what it asked for. A parameter named like the C name that
  `[[export]]` gives a mocked function hides that function from its own hook, and the C compiler reports it.
- The rest of what `std::test` exports (`Case`, `report`, `count_failure`, `print_failure`, `unequal`,
  `unequal_values` and `run`, and the constants `SKIPPED_STATUS`, `USAGE_STATUS`, `SHOWN_MAX`, `QUOTED_MAX`,
  `DETAILS_MAX`, `MESSAGE_MAX` and `RECORD_MAX`) is for the C that `cove test` generates and for `std::test`'s own
  inline functions, not for tests.
