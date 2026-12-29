# A duration needs a unit — Implementation Plan

**Not to be implemented without the user's word.** On 2026-12-29 the user chose `plans/sleep-takes-a-unit.md` instead; this plan is kept as an idea. Its text describes `time::sleep` as it was before that change, with one parameter.

## Overview

`time::sleep(250)` compiles and sleeps 250 ns, because `time::Duration` is `typedef int64_t Duration;` ([lib/std/time.cove:43](../lib/std/time.cove#L43)). This plan makes a plain number for a `Duration` an error that shows the fix.

It adds one attribute to the language. `[[units]]` on an enum with a fixed underlying type makes the enum a **quantity**: a value measured in units, whose units are its enumerators. `Duration` becomes such an enum:

```cove
enum [[units]] Duration : int64_t { NANOSECOND = 1, MICROSECOND = 1000, … }

time::sleep(250);                        // before: sleeps 250 ns; after: an error
time::sleep(250 * time::MILLISECOND);    // unchanged
```

**This is a language rule that users see beyond `std::time`, and it needs more than 60 lines. Do not implement it before the user has agreed to it.**

**Budget:** `src/` grows by at most 125 lines of code net, 185 with comments and blank lines. A prototype took 113 and 169, of which 23 are the hover text and example in `src/lex/words.h`.[^prototype] `lib/` grows by about 5 lines, not counting doc comments.

---

## Architecture Decisions

### What the user decided (2026-12-29)

"time::sleep(250) should be an error right now. I don't like implicit conversions for most cases. We might change this in the future."

So it is an error, not a warning. Every other decision below is this plan's.

### A `Duration` is an enum with a fixed underlying type

Cove already treats an enum as a type of its own: `[[exact]]`, generic copies, C names and the editor index all keep it apart from its underlying type. C counts it as compatible with that type (C23 6.7.3.3), so the generated C stays plain integer code with no run-time cost.[^enum] Two things are missing today, and `[[units]]` adds them:

1. A plain number does not convert to it.
2. `250 * MILLISECOND` has the enum's type instead of `long`.

A typedef cannot carry this, because Cove's semantic types see through typedefs.[^alternatives]

### Which results are quantities

`d` and `e` are values of one enum marked `[[units]]`, `n` is an integer.

| Expression | Type |
|---|---|
| `d + e`, `d - e`, `d % e`, `+d`, `-d`, `c ? d : e` | the enum |
| `n * d`, `d * n`, `d / n` | the enum |
| `d / e` | a plain number, as C computes it |
| `(double)d / e`, `1.5 * d` | `double`, as C computes it |
| anything else, such as `d * e`, `n / d`, `d + 1`, `d % 3`, `d << 1` | a plain number, as C computes it |

The constant 0 counts as a value of the enum beside `+`, `-`, `%`, `?:` and a comparison, as in `c ? d : 0`.

**The result is the enum only where C computes in the enum's underlying type.** With a `size_t n`, C computes `n * time::SECOND` in `unsigned long`, so the result is a plain number, and the count needs a cast: `(int64_t)n * time::SECOND`. The same holds for a `long long`.[^same-type]

### What is an error

- **A conversion as if by assignment** of a plain number to the enum. That covers an argument, an initializer, a brace list item, `=`, `return`, a default argument and a call through a function pointer.
- **A comparison** of the enum with a plain number.
- **`+=`, `-=`, `*=`, `/=`, `%=`** on the enum where the operator written out would give a plain number, and **`++`** and **`--`**, which add a plain 1.

`d + 1` needs no error of its own. Its result is a plain number, so using it as a `Duration` is the error.

### Each case, decided

| Case | Result | Why |
|---|---|---|
| Constant 0: `time::sleep(0)`, `since < 0`, `{ 0 }`, `{}` | allowed | zero is the same length in every unit |
| `-1`, `INT_MAX`, `'a'`, `true`, `enum` constants of another type | error | a plain number |
| An `int` or `int64_t` variable, a function's result | error | its unit is just as unknown as a literal's; the user's remark on implicit conversions leans this way |
| `(time::Duration)n` | allowed, `n` nanoseconds | a cast is explicit; C's way in |
| `d > 250`, `d + 1` used as a `Duration` | error | the same mistake as `sleep(250)` |
| `int64_t ns = d;`, a `Duration` for an `int64_t` parameter, `%ld` | allowed, as C does for an enum | the user's decision is about numbers that become durations |
| `[[exact]] int64_t` given a `Duration` | error | spec 7.13 already keeps an enum apart; write `d / time::NANOSECOND` |
| `[[exact]]` `Duration` parameter | takes a `Duration` or the constant 0 | |
| `ops::compare`, `List<Duration>`, `ops::Eq`, `ops::Ord` | work | enums satisfy them today |
| `Map<Duration, V>`, `test::equal<Duration>` | no longer compile | `Hash` and `Show` have impls for `long`, not for the enum; see `## Non-Goals` |
| `io::poll(entries, time::FOREVER)` and `0` | work | |
| `io::poll(entries, -1)` | error; write `time::FOREVER` | today it returns at once, where C's `poll` waits for ever |
| A macro's result, as `TWICE(time::SECOND)` | a plain number | C gives its type; a cast makes it a duration again |
| A value whose type Cove cannot tell | the existing "Cove cannot tell" warning | |

### `FOREVER` is an enumerator of `Duration`

A file-scope `constexpr` object is static in its module, so another module could not read it. An enumerator is what conventions ask for.

`250 * time::FOREVER` makes no sense, so the error text must not offer it. The text lists the enumerators whose value the underlying type can hold twice. `INT64_MAX` fails that test, and every real unit passes.

### The rule's place in the checker

- **`Checker::check_conversion`** ([check_expr.cpp:556](../src/sema/check_expr.cpp#L556)) judges every conversion as if by assignment, so the conversion rule goes there once.
- **`Checker::operands_type`** ([check_operands.cpp:570](../src/sema/check_operands.cpp#L570)) gives every operator's type, and **`Checker::branches_type`** ([check_expr.cpp:1873](../src/sema/check_expr.cpp#L1873)) gives that of `?:`. Both ask one new function, `units_type`, for the table above.
- The new functions stand in `src/sema/check_units.cpp`. The precedent is [check_exact.cpp](../src/sema/check_exact.cpp#L128), a file of its own for one attribute's rule.

No existing rule changes for an enum without the attribute. No path goes away in `src/`; in `std::time`, the separate anonymous enums of units and of `FOREVER` do.

The new check in `check_conversion` must come before the question `as_c_reads`. C accepts every one of these conversions, so asking C would silence the error beside any macro.

### The error text

| Source | Message |
|---|---|
| `time::sleep(250)` | `cannot convert 'int' to 'enum Duration': a number needs a unit, as in '250 * U' with U one of 'time::NANOSECOND', 'time::MICROSECOND', 'time::MILLISECOND', 'time::SECOND' (spec 7.19)` |
| `time::sleep(n)`, `int n` | the same with `'n * U'` |
| `time::sleep(z)`, `size_t z` | the same with `'(long)n * U'` |
| `time::sleep(1.5)` | the same with `'(time::Duration)(1.5 * U)'` |
| `d > 250` | `'>' on 'enum Duration' does not take 'int': a number needs a unit, as in …` |
| `d /= e` | `'/=' on 'enum Duration' does not take 'enum Duration': the result is a plain number, not a quantity (spec 7.19)` |
| `d == other_unit` | `… does not take 'enum Size': each enum marked '[[units]]' is a quantity of its own (spec 7.19)` |

All units are listed, since only the author knows which one was meant. No editor fix is offered for the same reason.

### Where `[[units]]` may stand

It stands between `enum` and the enum's name. The enum must have a name, enumerators, and a fixed underlying type that C does not promote, so `int` or wider. C computes a narrower type as `int`, and the result would then not have the enum's type.

---

## Public API

```cove
enum [[units]] Duration : int64_t { NANOSECOND, MICROSECOND, MILLISECOND, SECOND, FOREVER }    // values as today
struct Instant { Duration _ns; }    // was int64_t
struct Time { Duration _ns; }       // was int64_t
```

No function signature of `std::time`, `std::io` or `std::thread` changes.

---

## Internal Structure

```cpp
// types.h, defined beside is_pointer in types.cpp (is_enum is in an anonymous namespace earlier in the file)
bool has_units(const SemType *type);    // an enum marked `[[units]]` (spec 7.19)

// Checker, check_units.cpp
bool is_zero(const Expr *value);        // constant_value is Known and 0
const SemType *units_type(std::string_view op, const Expr *left, const Expr *right);    // right null: a prefix operator
void report_unitless(const std::string &problem, const SemType *units, const SemType *number, const Expr *written,
                     const Loc &loc);
```

The core of `units_type`, with `a` and `b` the operands' types after decay and without qualifiers (`b` is `a` for a prefix operator), and `units` the one that has units:

```cpp
bool both = has_units(a) && has_units(b);
bool scaled = op == "*" ? !both : op == "/" && !has_units(b);
bool alike = same_type(a, b) || (!both && is_zero(units == a ? right : left));
// `added`: op is + - % ?: or one of the six comparisons, not a shift
bool kept = scaled || (alike && added);

return kept && _types.common_arithmetic(a, b) == units->tag->underlying ? units : nullptr;
```

---

## Ordered Implementation Steps

1. **Tests first.** Add `tests/diagnostics/enum_units/` (`main.cove`, `expected.txt`) with every error of `## Expected Behaviour`, using an enum of its own beside `time::Duration`, and `tests/run/enum_units/` with every valid row. Both fail today, as `[[units]]` is unknown.
2. **Parser.** Add `AttributePlace::Enum` to `src/parse/parser_internal.h`. In `Parser::parse_tag_specifier` (`src/parse/parse_decl.cpp`), pass it for an enum. In `Parser::parse_attribute` (`src/parse/parser.cpp`), report `units` at any other place, beside the check for `cpu`, and add it to the list in the unknown-attribute error. Run `grep -rn "exact and cpu" src tests` and update what it finds.
3. **Attribute text.** Add the `CoveAttribute` entry `units` to `WORDS` in `src/lex/words.h`, after `cpu`, with an example that compiles and a `See:` link to `https://covelang.org/spec/7-19-enums-of-units/`. The attribute never reaches the C, since `attributes_text` leaves out Cove's.
4. **`has_units`** in `src/sema/types.h` and `types.cpp`.
5. **Definition check.** In `Checker::check_tag` (`src/sema/check.cpp:418`), report `[[units]]` on an enum without a name, enumerators or a fixed underlying type equal to its own promotion (`TypeTable::promoted`).
6. **`src/sema/check_units.cpp`**, with the three functions above, declared in `src/sema/check_internal.h`. `report_unitless` spells the units with the path `source_type` gives the enum in the module, `time::` for `time::Duration`, and by their bare names where it gives none.
7. **Conversions.** In `check_conversion`, right after the `ShapeRule::Matrix` block: when `to` has units, `from` is arithmetic and another type, neither is a type parameter, and `written` is null or not `is_zero`, call `report_unitless` and return true. Add `has_units(to)` to `judged`, so that a value Cove cannot tell gets the existing warning.
8. **Operators.** In `operands_type`, just before `switch (taken->result)`: when an operand has units and the other is arithmetic, ask `units_type`. Take the other operand as `int` for `++` and `--`. Where it gives null, report a comparison, and also a compound assignment, `++` or `--` whose target has units. Where it gives the enum and the operator is no comparison, return it. Otherwise go on to the switch.
9. **`?:`.** In `branches_type`, where both branches are arithmetic, return `units_type("?:", …)` if not null.
10. **Exact arguments.** In `check_exact_argument`, pass a leaf that `is_zero` for a parameter with units. In `check_exact_branches`, take `integer_type_of` of the common type, which can now be an enum. In `src/sema/check_infer.cpp:516`, leave out "write '…' to convert it as C does" where the inferred type has units, since C's conversion is an error there too.
11. **`lib/std/time.cove`:**
    - Replace the typedef and the enums of units and `FOREVER` by the enum. Give its doc comment an `Example:`, which `make api-docs` requires of an enum.
    - Make both `_ns` fields `Duration`.
    - In both `now()`, write `t.tv_nsec * NANOSECOND`.
    - In `is_valid`, write `d.nanosecond * NANOSECOND < SECOND`.
    - In `Time::from`, write `(Time){ (Duration)ns }`.
    - In the example of `from_unix`, declare `modified` as `int64_t`, with `import std::types { int64_t };`.
12. **`lib/std/thread.cove:972`:** make `now` and `deadline` `time::Duration`, with `time::FOREVER` for `INT64_MAX`.
13. **`lib/std/bench.cove:42`:** replace `SAMPLE_NS` by `static constexpr time::Duration SAMPLE_TIME = 10 * time::MILLISECOND;`, in its two uses and two comments. `lib/std/io.cove` needs no change.
14. **Existing tests:**
    - `tests/std/source/time_test.cove`, lines 55, 81, 84, 106, 230, 359, 369 and 372: use `test::check(a.since(b) == -b.since(a))`, `Duration` variables, `ns * time::NANOSECOND` in `at`, and `… / time::NANOSECOND` where an `int64_t` is compared.
    - `tests/std/source/thread_test.cove:289`: `time::FOREVER`.
    - `tests/std/source/io_test.cove:957`: `time::NANOSECOND`.
    - `tests/project/test_bench.sh`: `spin(20 * time::MILLISECOND)` and `spin(time::MILLISECOND)`.
    - `bench/compare/source/harness.cove:268` and `time_test.cove:36`: `* time::NANOSECOND`.
15. **Documents**, as `## Documentation Impact` lists. Then run `make PROFILE=release api-docs`.
16. **`.agents/ssot/`:** as `## Documentation Impact` says.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `src/sema/check_units.cpp` |
| Modify | `src/lex/words.h`, `src/parse/parser_internal.h`, `src/parse/parser.cpp`, `src/parse/parse_decl.cpp` |
| Modify | `src/sema/types.h`, `src/sema/types.cpp`, `src/sema/check.cpp`, `src/sema/check_internal.h`, `src/sema/check_expr.cpp`, `src/sema/check_operands.cpp`, `src/sema/check_exact.cpp`, `src/sema/check_infer.cpp` |
| Modify | `lib/std/time.cove`, `lib/std/thread.cove`, `lib/std/bench.cove` |
| Create | `tests/diagnostics/enum_units/main.cove`, `tests/diagnostics/enum_units/expected.txt`, `tests/run/enum_units/` (files as its neighbours have) |
| Modify | `tests/std/source/time_test.cove`, `tests/std/source/thread_test.cove`, `tests/std/source/io_test.cove`, `tests/project/test_bench.sh` |
| Modify | `bench/compare/source/harness.cove`, `bench/compare/source/time_test.cove` |
| Create | `docs/spec/7-19-enums-of-units.md`, `docs/rationale/enums-of-units.md` |
| Modify | `mkdocs.yml`, `docs/spec.md`, `docs/rationale.md`, `docs/spec/7-1-supported-c.md`, `docs/spec/7-4-lowering.md`, `docs/spec/7-13-exact-parameters.md` |
| Modify | `docs/std/time.md`, `docs/book/measuring-time.md`, `docs/book/dates-and-times.md`, `docs/from-c/c-that-cove-rejects.md`, `docs/conventions/types-and-declarations.md`, `docs/tour/structs-and-methods.md`, `README.md` |
| Modify | `docs/api/std/time.md`, `docs/api/std/thread.md` (written by `make api-docs`) |
| Modify | `architecture/4-type-checker.md`, `architecture/2-parser.md` |
| Modify | `.agents/ssot/time.md`, `.agents/ssot/enum-types.md`, `.agents/ssot/exact-parameters.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

All rows are testable without a person. `d` and `e` are `time::Duration`, `n` is an `int`, `z` a `size_t`, `x` a `double`.

**How a value reaches a `Duration`.** The first two columns are errors.

| Reached by | `250` | `n` | `0` | `250 * time::MILLISECOND` |
|---|---|---|---|---|
| argument, also through a function pointer | error | error | ok | ok |
| initializer, `=`, `return`, `return a, b;` | error | error | ok | ok |
| `{ .d = … }`, array item | error | error | ok | ok |
| default argument | error | error | ok | ok |
| `[[exact]]` argument | error (7.13) | error (7.13) | ok | ok |
| `List<Duration>::push` | error | error | ok | ok |
| `d > …`, `… == d` | error | error | ok | ok |
| `d += …` | error | error | ok | ok |
| `c ? d : …`, used as a `Duration` | error | error | ok | ok |

**Operators:**

- Valid: `2 * d`, `d * 2`, `d / 2`, `d - e`, `-time::SECOND`, `d *= 2`, `d /= 2`, `d -= e`, `d %= e`, `time::sleep((time::Duration)(x * time::SECOND))`.
- Valid as plain numbers: `d / time::MILLISECOND` to an `int64_t`, `(double)d / time::SECOND`, `int64_t ns = d;`.
- Valid as constants: `constexpr time::Duration LIMIT = 500 * time::MILLISECOND;`, `static time::Duration table[] = { time::SECOND, 0 };` and `static_assert(LIMIT / time::MILLISECOND == 500)`.
- Errors: `d++`, `d *= 1.5`, `d /= e`, `d *= e`, `d %= 3`, `time::sleep(z * time::SECOND)`, `time::sleep(x * time::SECOND)`, `time::sleep(d + 1)`, `d >= x`.
- Two enums marked `[[units]]`: `d == KIB` and `time::sleep(5 * KIB)` are errors.
- `auto t = 2 * d;` and `typeof(2 * d) t`, then `&t` for a `time::Duration *` parameter, compile without a C warning.

**Placement errors:** `[[units]] typedef int64_t A;`, `struct [[units]] S { … }`, `enum [[units]] B { X = 1 }`, `enum [[units]] C : int8_t { Y = 1 }`, `typedef enum [[units]] : int64_t { Z = 1 } T;`, `enum [[units]] E : int64_t;`.

**Unchanged:** every enum without the attribute, and every run-time result of `std::time`.

---

## Verification

- `make PROFILE=release`, then `make test ONLY='diagnostics/* errors/* run/* gaps* std* api* fmt/* site docs/* project/test_bench project/test_vscode project/test_extract project/test_index'`.
- `cd bench/compare`, and build it as [bench/CLAUDE.md](../bench/CLAUDE.md) says. `make test` does not.
- One full `make test` at the very end, through the memory guard. `make test-checked` once on the stack's tip.
- `make lint` passes.
- Size: `git diff --numstat main -- src` for the total. For code, leave out blank lines and lines that start with `//`, `/*` or `*`.
- `grep -rn "SAMPLE_NS\|sleeps 250 ns\|doesn't warn about it" lib docs` finds nothing.
- By hand: in VS Code, hover on `time::Duration`, `time::SECOND` and `[[units]]`, and look at a `Duration` variable in the debugger, which now shows as an enum.

---

## Documentation Impact

- **`docs/spec/7-19-enums-of-units.md`:** the rules, the two tables of operators and cases, placement, and that a macro's result has C's type. Add it to `mkdocs.yml` and `docs/spec.md`. The hover text links to it, and `project/test_vscode` checks the link.
- **`docs/spec/7-1-supported-c.md`:** `units` in the list of Cove's attributes. **7.4:** the paragraph on an enum's arithmetic points to 7.19 for the exception. **7.13:** the constant 0 for a parameter with units.
- **`docs/rationale/enums-of-units.md`:** what, Cove beside its C, why, cost (none at run time), not chosen. Add it to `mkdocs.yml` and `docs/rationale.md`.
- **`docs/std/time.md:28`:** rewrite "Durations": a number is an error, 0 is allowed, how to go to and from plain numbers. Delete "A `Duration` is an integer, so `time::sleep(250)` sleeps 250 ns."
- **`docs/book/measuring-time.md:82`:** the paragraph says that `time::sleep(250)` is an error, and why. The programs and transcripts stay as they are. The plan `exists-and-string-numbers` changes other lines of this page, so expect a simple merge.
- **`docs/book/dates-and-times.md:77`:** "a whole number as well" becomes a length of time, which divided by a unit gives a whole number.
- **`docs/from-c/c-that-cove-rejects.md`:** a row for a plain number as a `Duration`.
- **`docs/conventions/types-and-declarations.md`:** use `[[units]]` for an integer quantity with units of its own. **Tour:** one bullet. **`README.md`:** one line in the feature list.
- **`architecture/`:** a paragraph in "Conversions" and one in "Operands of operators"; `AttributePlace::Enum` in the parser's page.
- **`.agents/ssot/time.md`:** the user's decision, quoted with its date, which replaces the part of the 2026-12-15 decision that kept a plain typedef and accepted `time::sleep(250)`. Under plan choices, everything else in `## Architecture Decisions`. Under known gaps, no `Hash` and no `Show` for `Duration`. **`enum-types.md`:** `[[units]]`. **`exact-parameters.md`:** the constant 0. Update the lines of all three in the index.

---

## Potential Challenges

- **A number on the left, as in `2 * time::SECOND`:** the operand with units is then the right one. The prototype first missed this and reported valid code, so test both orders.
- **The C type and Cove's type must agree.** Generated C uses `auto`, so a result Cove calls a `Duration` must be `long` in C. That is why `units_type` compares with the underlying type.
- **`INT64_MAX * NANOSECOND` in the enum** would warn, as `INT64_MAX` pastes tokens (spec 8.5). Keep the number spelled out.
- **`case 5:` in a `switch` over a `Duration`** gets no Cove error. The C compiler warns at the Cove line that the value is not in the enum.

---

## Critical Files

- [src/sema/check_exact.cpp](../src/sema/check_exact.cpp) — the precedent, one attribute's rule in its own file.
- [src/sema/check_operands.cpp](../src/sema/check_operands.cpp) — `operands_type`.
- [src/sema/check_expr.cpp](../src/sema/check_expr.cpp) — `check_conversion`, `branches_type`, `assign_type`.
- [src/sema/types.cpp:1305](../src/sema/types.cpp#L1305) — an enum is compatible with its underlying type.
- [lib/std/time.cove](../lib/std/time.cove), [docs/spec/7-13-exact-parameters.md](../docs/spec/7-13-exact-parameters.md), [.agents/ssot/time.md](../.agents/ssot/time.md).

---

## Non-Goals

- **An error where a `Duration` becomes a plain number.** The user decided about the other direction. See the open choice in the report.
- **`Hash` and `Show` impls for `Duration`.** Nothing in the repository needs them. A test compares with `test::check(a == b)` or divides by a unit.
- **`ops::Add` and the other arithmetic traits for these enums.** No enum satisfies them today.
- **Units for floating-point quantities**, such as angles. C has no enum over a floating type.
- **More units**, such as `MINUTE`. Nobody asked for them.

---

## Notes

[^prototype]: Written against `3c46e6fc2` in a scratch clone, together with the changes to `lib/`, the tests and `bench/`. These targeted checks passed: all of `diagnostics/`, `errors/` and `gaps/`, the documents under `docs/book` and `docs/std`, std's tests in debug and release, `project/test_bench`, `project/test_vscode` and `project/test_extract`. In `api/examples`, only the example of `Time::from_unix` failed, on its `long long`; step 11 changes it, and the changed program ran alone. `diagnostics/` and `errors/` ran before the small change to `check_infer.cpp` in step 10. Not run: the full `make test`, `make test-checked`, `make lint`, the website's build and the benchmarks.

[^enum]: clang 20 with `-std=c23 -Wall -Wextra` takes all of this without a warning: `constexpr enum D LIMIT = 500 * SEC;`, `auto x = 2 * LIMIT; put(&x);` with a `put(enum D *)`, a prototype with the enum and a definition with `int64_t`, and `printf("%ld", d)`. `_Generic(2 * LIMIT, …)` picks `int64_t`. `%lld` for a `Duration` warns, as it does for an `int64_t` today, so the documents' cast to `long long` stays.

[^same-type]: Taking any 64-bit signed type would also be right for the values. But `auto t = n * time::SECOND;` with a `long long n` is a `long long` in C, and `&t` is then no `enum Duration *` there. For a `size_t`, C's result is unsigned, so `n * time::SECOND > d` would compare a negative `d` as a huge number.

[^alternatives]: The other designs, and why each lost:

    - **`[[exact]]` parameters as they are.** Typedefs are seen through and constants pass by value, so `[[exact]] time::Duration` takes 250 and refuses an `int` variable: the wrong half. It also covers only arguments.
    - **The smallest alternative, a parameter attribute** that refuses an integer constant other than 0 whose expression names no constant. It would take about 35 lines (an estimate, not a prototype) and make `time::sleep(250)` an error. `time::Duration d = 250;`, `d > 250` and `time::sleep(n)` would stay silent.
    - **`Duration` as a struct** with impls of `std::ops`, no change to the compiler. `250 * MILLISECOND` is an error, as both operands must be the struct, so it needs functions such as `time::milliseconds(250)`. A file-scope `constexpr time::Duration LIMIT = time::milliseconds(500);` does not compile, as a call is no constant in C. The user kept the typedef over a struct for that reason on 2026-12-15.
    - **The attribute on a typedef.** It needs a new kind of semantic type, with its own identity in C names, compatibility, generic arguments and the index. An enum has all of these.
    - **A rule for `std::time` in the compiler.** It would need the same code in the same places, keyed on a module's name instead of an attribute, and a user's own quantity could not have it.
    - **The rule for every enum with a fixed underlying type.** It would refuse flags and codes that are computed with plain integers.
