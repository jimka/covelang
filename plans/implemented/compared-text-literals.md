# Text literals compared by address — Implementation Plan

## Overview

`ops::compare("b", "a")` infers `T = char *` from the two string literals and compares two addresses. No message says so. The same happens in every generic function whose type parameter has the bound `ops::Eq` or `ops::Ord`. With `bool same<T: ops::Eq>(T a, T b)`, `same("yes", typed)` is false for a `char typed[]` that holds `yes`.

This plan makes such a call an error that shows the call to write, `ops::compare<Str>("b", "a")`. The check is part of type-argument inference, in [src/sema/check_infer.cpp:368](../src/sema/check_infer.cpp#L368). Nothing else in the compiler changes, and the generated C stays the same.

**Budget:** `src/` grows by at most 45 lines of code net, 70 with comments and blank lines. A prototype that passed every case below took 41 and 63.[^prototype]

---

## Architecture Decisions

### What the user decided (2026-12-29)

- The call is an error, not an automatic conversion to `Str`. It applies where a text in quotes makes Cove infer a pointer for a type parameter whose values the generic function compares. The message shows the fix.
- `const char *` variables still compare by address, as in C. Sorting a list of them stays.
- An explicit type argument, `ops::compare<const char *>(…)`, stays valid.

Every other decision below is this plan's.

### The check belongs to the end of inference

`Checker::settle_type_args` already reports every inferred call that cannot stand, and shows the call with its type arguments written. The new check is one more report there, after the one for a type that cannot be a type argument and before the loop over `inferred.fitting`.

An explicit call never reaches inference, so `same<const char *>("a", "b")` needs no exception. `List<const char *>::contains("x")` and other calls that take `T` from the receiver do not reach it either.

The precedent is `InferredTypeArgs::fitting` ([check_infer.cpp:28](../src/sema/check_infer.cpp#L28)): the matching pass records arguments by index, and `settle_type_args` judges them once every type is known. The new field `texts` has the same form.

### The rule

An inferred call is an error when all of these hold:

1. An argument is a string literal, in parentheses or not, or a `?:` with an unprefixed string literal as a branch. `converts_to_str(arg) || strip_parens(arg)->kind == ExprKind::StringLiteral` says so.
2. Its parameter is declared as the type parameter itself, `T` or `const T`, not `T *` or `Slice<T>`.
3. `T` has the bound `ops::Eq` or `ops::Ord`. These are the traits whose `OperatorTrait` row has `compares` set.[^bound]
4. `T` was inferred as a pointer to the literal's character type, qualifiers aside.

The first such argument that the passes meet is reported, once per call.

### A literal beside a `char *` variable is an error too

`same(typed, "yes")` takes `T` from `typed`, not from the literal, since constants decide last (spec 8.3). It is still an error. The address of a literal says nothing about its text, so the comparison has no use, and the reported problem includes such a call.[^beside] Two variables, `same(s, t)`, stay valid.

### The message

It starts with the fact, which is true in every case:

```text
argument 1 of 'compare' passes a text in quotes, but 'T' is 'char *', which 'Ord' compares by address
```

The advice follows only where it compiles: the text converts to `Str`, and every bound of `T` is `Eq` or `Ord`, which `Str` implements. It has one of two forms, and ` (spec 8.3)` ends every message:

| Arguments of the call | Advice |
| --- | --- |
| all are string literals | `; to compare texts, write 'ops::compare<Str>("b", "a")'` |
| anything else | `; to compare texts, write 'same<Str>(…)', with 'string::view(s)' for a C string 's'` |

- The callee is shown as written, `ops::compare` or `p.both`, without parentheses around it. If the call spans lines, the message shows the function's name and `(…)` instead.
- The other type parameters show their inferred types: `three<int, Str>(…)`.
- `string::view(s)` takes a `char *`, a `const char *` and a `char` array. `s.to_str()` does not take an array, so the message does not use it.
- The message does not mention the import of `Str`. Where `Str` is not in scope, the call it advises already gets an error that says `import std::string { Str }`.

### Case by case

| Case | Result | Why |
| --- | --- | --- |
| literal beside a `char *`, `const char *` or `char[]` | error | above |
| literal in parentheses | error | parentheses make no difference (spec 7.7) |
| `c ? "a" : "b"`, `c ? "a" : s` | error | `converts_to_str` covers both |
| `u8"a"`, `u"a"`, `L"a"` | error without advice | they compare by address too, but do not convert to `Str` |
| `"x" PRId64` | error | the parser reads it as one literal |
| a header's macro that is only a literal, `NAME` | no message; known gap | Cove types it as a `char *` value and does not know it was a literal |
| `__func__`, `__FILE__` | as today, the error that Cove cannot tell the type | |
| literal beside a `const void *` | no message; known gap | rule 4 |
| literal beside an `int *` or an `int` | as today, the conversion or clash error | rule 4, and clashes come first |
| methods and trait functions with type parameters of their own | error | they share `settle_type_args` |
| a struct's or impl's type parameter | not affected | a call never infers it (spec 8.3) |
| bound `hash::Hash` beside `ops::Eq` | error without advice | was already an error, `char *` has no `Hash` |
| bound `ops::Key` alone | not affected | no operator of `T` compares |
| arguments of `...`, a parameter left out for its default | not affected | they take no part in inference |

### The plain operators stay as they are

`"b" < "a"`, `s == "a"` and `typed == "a"` are valid for `cove check`. At the build, clang warns with `-Wstring-compare`: `result of comparison against a string literal is unspecified`. The generic call gets no warning at all, which is why it needs this error. The operators need a check in another stage, so they are out of this plan.

---

## Internal Structure

In `src/sema/check_infer.cpp`:

```cpp
// InferredTypeArgs, after `objects`
std::vector<std::pair<size_t, size_t>> texts{};  // per string literal for an own parameter: as `fitting`

/** True if `bound` is one of std::ops' traits whose operators compare two values, `Eq` or `Ord` (spec 8.8). */
static bool compares_values(const NamePath &bound);

/** Why `text` cannot stand for `param`, inferred as `type`, with the call to write; "" where it can. */
static std::string compared_text(const Expr &call, const TypeParam &param, const SemType *type, const Expr *text,
                                 const std::string &name, const std::string &list);
```

- In `compared_text`, the literal's character type is `text->sem->base`, for an array and for a `?:`'s pointer alike. It is null for a literal whose type Cove cannot tell; return `""` then.
- Compare the character types with `same_type(type->base->plain, character->plain)`.
- The call is on one line if `source.find('\n', callee->begin) >= call.end`, with `callee = strip_parens(call.lhs)`. The same test is in `note_element` ([check_expr.cpp:778](../src/sema/check_expr.cpp#L778)).
- The arguments as written are the source from `call.lhs->end` to `call.end`, parentheses included.

`settle_type_args` has a lambda `example` that writes the type arguments. Split it: `list(size_t text)` returns `<…>`, with `Str` for each parameter whose `inferred.by` is `text`, and `example` calls `list(SIZE_MAX)`. The guard `text != SIZE_MAX` is needed, since `by` is `SIZE_MAX` for a parameter that took its default. A parameter that a bound decided from the same argument has the same `by`, so it becomes `Str` as well.

---

## Ordered Implementation Steps

1. **Tests first.** Add `tests/diagnostics/compared_text_literals/` with `main.cove`, `names.h` (`#define NAME "abc"`) and `expected.txt`, from the table in _Expected Behaviour_. Put the valid calls in the same file, so that a wrong error fails it. Run it: every expected error must be missing.
2. **Record the literals.** In `infer_type_args` ([check_infer.cpp:176](../src/sema/check_infer.cpp#L176)), compute `own_index(own, _types.without_quals(params[at]))` once, as `given`. `fitted` is `given` in pass 2, else `SIZE_MAX`. Where `given` is not `SIZE_MAX` and rule 1 holds, add `{i, given}` to `inferred.texts`.
3. **Split `example`** in `settle_type_args` as described above. Run `make test ONLY='diagnostics/type_argument_inference errors/inferred_constant_fit'`: no message may change.
4. **Add `compares_values` and `compared_text`** above `settle_type_args`, and the loop over `inferred.texts` before the loop over `inferred.fitting`. It reports at `call.args[arg]->loc` with `label(arg) + " of '" + name + "' " + why + " (spec 8.3)"` and returns false. Extend the doc comment of `settle_type_args` with the new report.
5. **Run the new test,** and check the budget with `git diff --stat src`.
6. **Test the advised calls.** Add `ops::compare<Str>("b", "a") > 0` and `same<Str>("yes", string::view(typed))`, with a `char typed[]` holding `yes`, to `tests/run/type_argument_inference/`, with their output in its `expected.txt`.
7. **Known gap.** Add the case `compared-text-hidden` to `tests/gaps/bounds-and-operator-traits.txt`: a file that calls `same(NAME, NAME)`, and `same(any, "abc")` with a `const void *any`. `cove check main.cove` prints nothing for it.
8. **Documentation,** as listed in _Documentation Impact_. Then run `make PROFILE=release api-docs`.
9. **Verify,** as listed in _Verification_.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/sema/check_infer.cpp` |
| Create | `tests/diagnostics/compared_text_literals/main.cove`, `names.h`, `expected.txt` |
| Modify | `tests/run/type_argument_inference/main.cove`, `expected.txt` |
| Modify | `tests/gaps/bounds-and-operator-traits.txt` |
| Modify | `docs/spec/8-generics.md` |
| Modify | `docs/rationale/generics.md` |
| Modify | `docs/std/ops.md`, `docs/std/sort.md` |
| Modify | `lib/std/ops.cove` |
| Modify | `docs/api/` (generated) |
| Modify | `architecture/4-type-checker-generics-and-vectors.md` |
| Modify | `.agents/ssot/bounds-and-operator-traits.md` |

---

## Expected Behaviour

The bug: `ops::compare("b", "a")` compiles today without a message and compares addresses. It must be an error.

All cases are automatic tests. The declarations are:

```cove
bool same<T: ops::Eq>(T a, T b) { return a == b; }
bool three<A, T: ops::Eq>(A n, T a, T b) { return a == b; }
bool has<T: ops::Eq>(Slice<const T> items, T b) { return items[0] == b; }
bool kv<K: hash::Hash + ops::Eq>(K a, K b) { return a == b; }
bool either<T>(T a, T b, bool first) { return first; }
```

The variables are `char typed[]`, `const char *s`, `const char *names[2]`, `int *ip`, `Str t` and `bool c`. `p` is a struct with a method `bool both<U: ops::Ord>(U a, U b) const`.

| Call | Error at | Advice |
| --- | --- | --- |
| `ops::compare("b", "a")` | argument 1 | `ops::compare<Str>("b", "a")` |
| `(ops::compare)("b", "a")` | argument 1 | the same |
| the same call over two lines | argument 1 | `compare<Str>(…)` |
| `same(("yes"), ("no"))` | argument 1 | `same<Str>(("yes"), ("no"))` |
| `same(.b = "x", .a = "y")` | argument `.b` | `same<Str>(.b = "x", .a = "y")` |
| `p.both("a", "b")` | argument 1 | `p.both<Str>("a", "b")` |
| `three("n", "a", "b")` | argument 2 | `three<char *, Str>("n", "a", "b")` |
| `three(1, "a", "b")` | argument 2 | `three<int, Str>(…)`, `string::view(s)` |
| `same("yes", typed)` | argument 1 | `same<Str>(…)`, `string::view(s)` |
| `same(s, "yes")` | argument 2 | the same |
| `same(c ? "a" : s, s)` | argument 1 | the same |
| `has(names, "a")` | argument 2 | `has<Str>(…)`, `string::view(s)` |
| `sort::search(names, "a")` | argument 2 | `sort::search<Str>(…)`, `string::view(s)` |
| `same(L"a", L"b")`, `same(u8"a", u8"b")` | argument 1 | none |
| `kv("a", "b")`, `test::equal(s, "a")` | the literal | none |
| `same(ip, "x")` | argument 2 | today's error of spec 7.13, unchanged |

These stay valid, with no message:

- `same(s, s)` and `sort::sort(names)`
- `same<const char *>(s, "a")` and `same<const char *>("a", "b")`
- `same(t, "a")` and `same("yes", string::view(typed))`, which infer `Str`
- `ops::compare<Str>("b", "a")`
- `either("a", "b", true)`, whose `T` has no bound

---

## Verification

- `make PROFILE=release`, then `make test ONLY='diagnostics/compared_text_literals diagnostics/type_argument_inference run/type_argument_inference errors/inferred_constant_fit gaps/names gaps/bounds-and-operator-traits project/test_generic* std* api-docs api/examples docs/spec/* docs/rationale/generics.md docs/std/ops.md docs/std/sort.md docs/tour/generics.md site'`.
- One full `make test` at the very end, through the memory guard. `make test-checked` once on the stack's tip.
- `make lint` passes.
- By hand: `grep -rn "Two string literals\|Two literals are two" lib docs .agents` finds no text that still says such a call compiles.

---

## Documentation Impact

- **`docs/spec/8-generics.md`, 8.3:** a bullet **Compared texts** after **Constants decide last**, with the four conditions of _The rule_ and three valid calls: `same(s, t)`, `same<const char *>(s, "a")` and `same<Str>("a", "b")`. Add a row to the table under **Errors**, after line 151, with the message of `compare("b", "a")`. State there that the advice is left out where a bound other than `Eq` and `Ord`, or a prefixed literal, rules it out.
- **`docs/rationale/generics.md`:** a short paragraph after the one on constants (why: the literal's address says nothing about its text). Two entries under **Not chosen**: converting the literals to `Str` (the user's choice, 2026-12-29), and an error for every `char *` compared, since C code orders pointers on purpose.
- **`lib/std/ops.cove:148`:** the doc comment of `compare` says that two string literals are an error, and to write `compare<Str>`. It wrongly says that they infer `const char *`; they infer `char *`. Then `make PROFILE=release api-docs`.
- **`docs/std/ops.md:110`:** the same correction. **`docs/std/sort.md:174`:** add that `sort::search` with a literal key among `const char *` elements is an error.
- **`architecture/4-type-checker-generics-and-vectors.md:12`:** `settle_type_args` also reports `InferredTypeArgs::texts`, through `compared_text`.
- **`.agents/ssot/bounds-and-operator-traits.md`:** the user's three decisions under Decisions, dated 2026-12-29. Under Details, this plan's choices, marked open to change: a literal beside a variable, prefixed literals, when the advice is left out. Correct line 36, which says that two literals compare by address. Add the gap `gap:compared-text-hidden`.
- **No change:** the README, the tour, `docs/from-c/`, `docs/conventions.md` and the book. None shows or describes such a call.

---

## Potential Challenges

- **A changed message where the call was already an error.** `kv("a", "b")` and `test::equal("a", "a")` now get this error instead of the one for the missing `Hash` or `Show`. Both are true, and one error per call is the rule there.
- **Order of the reports.** The new loop must come after the clash and undecided reports, or `ops::compare(1, "b")` would lose its better message.
- **A literal without a known type** has a null `sem->base`. Test it before use.

---

## Critical Files

- [src/sema/check_infer.cpp](../src/sema/check_infer.cpp): `InferredTypeArgs`, `infer_type_args`, `settle_type_args`; `fitting` is the precedent.
- [src/sema/check_expr.cpp:90](../src/sema/check_expr.cpp#L90): `converts_to_str`.
- [src/sema/impls.h:319](../src/sema/impls.h#L319): `OperatorTrait::compares` and `find_operator_trait`.
- [docs/spec/8-generics.md](../docs/spec/8-generics.md): 8.3, 8.7, 8.8.
- `tests/diagnostics/type_argument_inference/`: the form of the new test.

---

## Non-Goals

- **Plain operators on literals:** clang warns about them at the build.
- **Macros that expand to a literal, and `const void *`:** recorded as a known gap. Closing the first needs the C header reader to say that a macro's value was a literal.
- **A `?:` of two prefixed literals,** `c ? L"a" : L"b"`: `converts_to_str` does not cover it. Name it in the same gap entry.
- **A quick fix in the editor:** the message already shows the call.
- **Generics without a bound:** their bodies cannot compare a `T`.

---

## Notes

[^prototype]: The prototype was built on `main` at 9cf7d220d and then discarded. `cove check` with it found no such call in `tests/run`, `tests/diagnostics`, `tests/errors`, `tests/std` with std itself, or the 182 whole files in the README and `docs/`, the generated `docs/api/` left out. For the doc examples of `lib/`, `tests/project`, `tests/gaps` and `bench/`, only a text search was made, which found none either. The full test suite was not run.

[^bound]: A generic body is checked once against its bounds, so it can compare two `T`s only through `Eq` or `Ord` (spec 8.7). A bound cannot include another one, since traits do not inherit in Cove. A function might have the bound and only pass the value on. Its call is then an error as well, and the explicit type argument keeps it.

[^beside]: The user's decision speaks of a text that makes Cove infer the pointer, and keeps `const char *` variables comparing by address. Read strictly, the variable decides in `same(s, "yes")`. The reported call `same("yes", typed)` is the same case, though, as the array decides there. Clang also calls `s == "yes"` unspecified. Reporting only calls where the literal decides would leave the most likely mistake silent.

## Implementation Notes

- **The advice is left out in more cases than planned,** since every advised call must compile and compare the texts (asked for by the coordinator). It is left out where a parameter's type holds `T` inside another type, so for `has(names, "a")`, `sort::search(names, "a")` and `Slice<const T>` in general, whose elements would have to be `Str` too. It is also left out where another type parameter is no built-in type, type parameter or pointer to one, as a struct's name may need its module; where another type parameter has a bound, since this error comes before the check of bounds; where the callee spans lines; and in a module where `Str` means something else than std::string's, a C name included, or is ambiguous.
- **Every type parameter that compares a literal becomes `Str`,** not only the reported one. With the plan's rule, `two("a", "b", "c", "d")` would advise `two<Str, char *>(…)`, which still compares two addresses.
- **The advice's wording:** `with 'string::view(s)' for a C string 's' given as a 'Str'`. A call can also have C strings for parameters that stay pointers, as in `two("a", "b", s, t)`.
- **The advised arguments start at the first `(` after the callee.** `call.lhs->end`, which the plan names, lies inside the parentheses of `(p.both)("a", "b")`, so the advice would show `p.both<Str>)("a", "b")`.
- **A call over several lines** shows its callee as written and `(…)`, not the function's name alone, which may not compile without its module.
- **The structure is smaller than planned.** `InferredTypeArgs::texts` holds one argument per type parameter, `compares_literal` judges it, and `text_fix` writes its own list, so `example` is unchanged. The reported literal is the first one of the first such type parameter.
- **A `?:` of a literal and a `void *`** is no error, as the plan's fourth condition says; its type is a `void *`.
- **The plan's `same(.b = "x", .a = "y")`** is no valid call, since named arguments follow the parameters' order. The test uses `same("x", .b = "y")`.
- **One more known gap:** `compared-text-nearer-str`, for a type parameter or local type named `Str` and other rare places where the advised call is wrong.
- **Size:** `src/` grows by 45 lines of code, 65 with comments and blank lines.
- **Checks:** the full `make test` and `make test-checked` are left out here. The coordinator runs them on the branch's tip.
