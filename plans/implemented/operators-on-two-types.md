# Operators Between Two Types — Implementation Plan

## Overview

A struct can have `+`, `-`, `*`, `/` and comparisons today, but only between two values of its own type. This plan lets an impl name another type for the right operand:

```cove
impl ops::Mul<int64_t> for Money {
    [[commutative]] Money mul(const int64_t *count) const {
        return (Money){ self.cents * *count };
    }
}

Money total = price * 3;     // Money__…__mul__long(&price, (long[1]){ 3 })
Money same = 3 * price;      // the same call; without [[commutative]] an error
price * 2.5;                 // an error: 2.5 is no int64_t; a cast converts it
```

`std::time` and `std::math` use it at once: `landing - start` is a `Duration`, and `turn * point` rotates a point.

The change is in the compiler's impl collection ([src/sema/collect_impls.cpp:462](../src/sema/collect_impls.cpp#L462)) and its operator check ([src/sema/check_impl.cpp:873](../src/sema/check_impl.cpp#L873)), then in `lib/std/ops.cove`, `time.cove` and `math.cove`. The study behind it is [research/operators-on-two-types.md](../research/operators-on-two-types.md).

**Base:** `feature/name-the-missing-import` and `feature/error-message-and-sort-forms`, both merged. Line numbers of `src/` and `lib/` below are those of that merged state.

**Size budget (hard):** `src/` grows by at most 270 lines of code, and by at most 410 lines with comments and blanks.[^size] `lib/` grows by about 15 lines of code.

---

## Architecture Decisions

### What the user decided (2026-12-29)

- Operators of `std::ops` between two types, in ordinary code, written `impl ops::Mul<int64_t> for Money`.
- One impl of `+` or `*` serves both orders only when its function says `[[commutative]]`. Without it, the other order is an error.
- A `[[commutative]]` impl beside an impl for the other order is an error.
- `price * 3` works. `price * 2.5` with an `int64_t` impl is an error.
- `price *= 3` and use in generic functions may come later.

Every other decision below is this plan's choice, not the user's, and open to change.

### The operator traits get type parameters with defaults

`Add`, `Sub`, `Mul` and `Div` become `trait Mul<Other = Self, Result = Self>`. `Eq` and `Ord` become `trait Eq<Other = Self>`. A parameter that an impl leaves out is `Self`, so `impl ops::Mul for Quatf` means what it means today.

| Impl | Operator | Result |
|---|---|---|
| `impl ops::Add for Money` | `Money + Money` | `Money` |
| `impl ops::Mul<int64_t> for Money` | `Money * int64_t` | `Money` |
| `impl ops::Sub<Instant, Duration> for Instant` | `Instant - Instant` | `Duration` |
| `impl ops::Mul<Money, Money> for double` | `double * Money` | `Money` |
| `impl ops::Eq<Str> for Tag` | `Tag == Str`, `Str == Tag` | `int` |

The precedent is Rust's `Mul<Rhs = Self>`, with the result a second parameter instead of an associated type, which Cove does not have. Only `std::ops`' traits may have such defaults: a default on any other trait keeps today's error.[^defaults]

### Where the feature belongs, and the rule it changes

**The rule today:** a type has at most one impl of a trait, and that impl answers the operator, a bound and a call by name. An impl for two types breaks "at most one": `Money` may have `Mul<int64_t>` and `Mul<Rate>`.

**Who reads it:** 23 places outside collection, in `impls.cpp` (11), `check_infer.cpp` (4), `check_impl.cpp` (3), `check_type.cpp` (2), `check_expr.cpp` (2) and `resolve.cpp` (1). All read `TypeFunctions::traits` or `TypeFunctions::impls`. The editor index and `cove query` read `ImplTable::all`, in two loops of `index.cpp`.[^readers]

**The change:** an impl for two types goes into a list of its own, `TypeFunctions::operators` ([src/sema/impls.h:86](../src/sema/impls.h#L86)), and never into `traits` or `impls`. So the rule stays true for the existing readers. Two functions of `impls.cpp` handle the new kind (step 3): `add_unhidden` also merges the new list, and `replaced_trait`, which starts from an impl, answers that this kind replaces none. `Checker::two_type_operator` picks an impl from the new list, and errors read it to say why a bound or a name does not work.

The list is on both operands' types when both are structs. An operator therefore finds its impls with one lookup of the operand's struct, not a search of the program. A check of a program with 300 such impls and 3000 operators took 0.04 s in the prototype.

**What goes away:** nothing in the compiler, as no workaround exists there. In std, `since` goes away (step 7).

### An impl for two types serves its operator only

It satisfies no bound, and its function cannot be called by name. `price.mul(3)` and `twice(price)` with `T: ops::Mul` are errors that say so:

```text
'struct Money' has no member named 'mul': its impl of 'Mul' for two types serves the operator only, no bound and no call by name
```

One function, `operator_only`, writes that text for all five errors that can meet such an impl: a missing member, a bound, `ops::Mul::mul(&p, 3)`, `Money::ops::Mul::mul`, and a missing impl for a call. The operators find impls anywhere in the program, as today; no import is needed.

### How an operator picks its impl

1. If exactly one impl takes exactly the two operands' types, qualifiers aside, it is called.
2. Else, if exactly one impl takes them after a number converted without loss, or a string literal became a `Str`, it is called.
3. Else, the impl for two values of one struct is tried as today, if both operands have one type or the operator is a comparison.
4. Else, it is an error.

"Without loss" is the rule that vectors already have (`fits_lanes`, spec 7.11). With `Mul<int64_t>` and `Mul<Rate>` on `Money`, and `Add<int>` and `Add<float>` on `Rate`:

| Operator | Picks | Why |
|---|---|---|
| `price * 3`, `price * n` with `int n` | `Mul<int64_t>` | every `int` is an `int64_t` |
| `price * 2.5` | error | a `double` may lose its value |
| `price * big` with `uint64_t big` | error | some values do not fit |
| `price * rate` | `Mul<Rate>` | exact |
| `rate + 2` | `Add<int>` | exact beats converting to `float` |
| `rate + (short)2` | error | `short` fits both; a cast picks one |

### Which impls serve both orders

| Impl | Order as written | Other order |
|---|---|---|
| `Add`, `Mul` with `[[commutative]]` | yes | yes |
| `Add`, `Mul` without it | yes | error, with a quick fix that adds the word |
| `Sub`, `Div` | yes | error |
| `Eq`, `Ord` | yes | yes, always |

A comparison always serves both orders, because `a == b` and `b == a` ask one question, and so do `a < b` and `b > a`. For `5 < price` the compiler calls `price.compare(5)` and tests it with `>`.

A program where two impls serve the same operands is rejected at the second impl, so no operator can have two answers.

### `[[commutative]]` is an error anywhere else

It is valid only on `add` or `mul` in an impl of `Add` or `Mul` for two different types. On `sub`, a comparison, an impl for one type, another trait's function, a plain function or a struct, one error text says where it goes. The parser reports the places that are no trait impl; collection reports the rest.

### Where an impl may stand, and for which types

- One of the two types must be a struct. C defines the operators of the others.
- The impl must be in the module that declares one of the two types. A C struct counts as declared everywhere, as today.
- C structs, instances of generic structs (`impl ops::Add<int> for Pair<int>`), enums, vectors and pointers work as the other type.
- A generic impl, `impl<T> ops::Add<T> for Pair<T>`, is an error for now.
- Arguments that say only what the defaults say, `impl ops::Add<Money> for Money`, are an error: it is written `impl ops::Add for Money`. This keeps one spelling per meaning.

### The C name ends in the other type

`Money`'s two `mul` functions need two C names: `m__Money__std__ops__Mul__mul__long` and `m__Money__std__ops__Mul__mul__m__Rate`. The ending is the type's mangled form (spec 3.6). To know it when names are made, collection reads the trait arguments with `impl_head_type`, which reads an impl's head types already.

### What std gets now

| New | Is |
|---|---|
| `Instant - Instant`, `Time - Time` | a `Duration`, negative if the right one is later |
| `Quatf * Vec3f`, `Quatd * Vec3d` | `q.rotate(v)` |

- **No `Time + Duration` or `Instant + Duration`.** `Duration` is a plain `int64_t`, so `start + 250` would silently mean 250 nanoseconds. The user made `time::sleep(250)` an error for that reason. These operators can come once `Duration` is a type of its own ([duration-needs-a-unit.md](duration-needs-a-unit.md)).
- **`rotate` stays.** Generic code over `Quat<T>` needs it, as an impl for two types cannot be generic yet.
- **`unix()` stays.** It gives Unix seconds to protocols, which `-` does not.
- **`since` goes** (user decision, 2026-12-29). `b.since(a)` and `b - a` would be two ways to write one thing. The removal is step 7, on its own.
- The quaternion impls are not `[[commutative]]`: `v * q` is not how rotation is written.

### A constant at file scope stays an error of the C compiler

`Money g = price * 3;` outside a function calls a function, which C does not allow there. The C compiler reports it at the Cove line, as it does today for `price + price`: `initializer element is not a compile-time constant`. This plan does not change that.

### No existing program changes meaning

Today every impl of an operator trait with type arguments is an error, and `[[commutative]]` is an unknown attribute. So `operators` is empty in every program that compiles today, and `two_type_operator` returns at its first test. The conversion of the other operand (spec 8.8) and the comparisons of string types follow after it, unchanged.

In a new program, a struct with an impl of `AsStr` and one of `Eq<Str>` uses `Eq<Str>` beside a `Str`, before the view comparison.

One message changes: the error for a wrong signature names the real types instead of `Self` and `Other`, for every trait:

```text
before: 'area' does not match trait 'Shape': the trait declares 'int (const Self *)', this impl defines …
after:  'area' does not match trait 'Shape': the trait declares 'int (const struct P *)', this impl defines …
```

---

## Public API

```cove
// lib/std/ops.cove; Sub, Mul and Div as Add, Ord as Eq
trait Eq<Other = Self> {
    bool equals(const Other *other) const;
}

trait Add<Other = Self, Result = Self> {
    Result add(const Other *other) const;
}

// lib/std/time.cove
impl ops::Sub<Instant, Duration> for Instant { inline Duration sub(const Instant *other) const; }
impl ops::Sub<Time, Duration> for Time { inline Duration sub(const Time *other) const; }

// lib/std/math.cove
impl ops::Mul<Vec3f, Vec3f> for Quatf { inline Vec3f mul(const Vec3f *point) const; }
impl ops::Mul<Vec3d, Vec3d> for Quatd { inline Vec3d mul(const Vec3d *point) const; }
```

### Error texts

`N` below stands for a place. Each error of an operator is followed by one note per impl of the trait: `this one takes 'struct Money' and 'long'`.

| Case | Text |
|---|---|
| no impl for the pair | `'*' takes no 'struct Money' and 'struct Weight': no impl of 'Mul' is for them (spec 8.8)` |
| a number that may lose its value | `'*' does not convert the 'double' to 'long' by itself, as its value may change; a cast converts it, as in '(long)2.5' (spec 8.8)` |
| other order, can be marked | `'*' takes no 'struct Rate' and 'struct Money': the impl of 'Mul' takes them in the other order; '[[commutative]]' before its 'mul' makes it serve both (spec 8.8)`, with the fix `Write [[commutative]] before 'mul'` |
| other order of `-` or `/`, or an impl outside the project | the same up to `in the other order (spec 8.8)`, no fix |
| two that fit | `'+' has more than one impl of 'Add' that fits 'struct Rate' and 'short'; a cast picks one (spec 8.8)` |
| used as a bound's or by name | `…: its impl of 'Mul' for two types serves the operator only, no bound and no call by name` |

| Case at an impl | Text |
|---|---|
| contradicting orders | `'Mul<struct A>' for 'struct B' and 'Mul<struct B>' for 'struct A' serve the same operands: a '[[commutative]]' one serves both orders (spec 8.8)`; for a comparison `: a comparison serves both orders`; note `previous impl is here` |
| the same impl twice | `'A' already implements trait 'Mul<struct B>' (spec 3.3)`, same note |
| `Add` and `Add<A, int>` on `A` | `'Add<struct A>' for 'struct A' and 'Add' for 'struct A' serve the same operands (spec 8.8)`, same note |
| wrong signature | `'add' does not match trait 'Add': the trait declares 'struct A (const struct A *, const int *)', this impl defines 'struct A (const struct A *, int)' (spec 3.3)` |
| only defaults written | `'Add<struct A>' for 'struct A' is written 'Add', without type arguments (spec 8.8)` |
| no struct | `'Mul<int>' for 'double' needs a struct among its two types: C defines the operators of the others (spec 8.8)` |
| wrong module | `impl of trait 'Mul<int>' for 'struct Money' must be in the module that declares one of the two types (spec 3.5)` |
| generic | `an impl of 'Add' for two types cannot be generic yet: write one for each instance, such as 'Pair<int>' (spec 8.8)` |
| a bound with arguments | `a bound on 'Mul' from std::ops takes no type arguments yet: its operator takes two values of one type (spec 8.7)` |
| `[[commutative]]` elsewhere | `'[[commutative]]' goes before 'add' or 'mul' in an impl of 'Add' or 'Mul' from std::ops for two types, as in 'impl ops::Mul<int> for Money' (spec 8.8)` |

---

## Internal Structure

```cpp
// src/sema/impls.h
struct ImplInfo {
    …
    const SemType *other = nullptr;  // the right operand's type of an operator between two types, else null
    bool both_orders = false;        // [[commutative]], or a comparison
};
struct TypeFunctions {
    …
    std::vector<const ImplInfo *> operators;  // the impls between this type and another, on either of the two
};
std::string_view turned_operator(std::string_view op);  // `>` for `<`; `op` itself for `+ * == !=`
std::vector<const ImplInfo *> operator_impls(const ImplTable &, const SemType *type, std::string_view trait);
std::string operator_only(const TypeFunctions &functions, const Symbol &trait);
std::string why_lacking(const ImplTable &, const SemType *type, const Symbol *trait);  // gets the table

// src/parse/ast.h, struct Callee
const SemType *other_type = nullptr;  // the type the function's parameter points to, else null
bool turned = false;                  // the right operand is the receiver

// src/sema/check_internal.h
enum class Fit : uint8_t { Exact, Lossless, AnyNumber };
struct TurnedImpl { const ImplInfo *impl = nullptr; bool turned = false; };
```

`AnyNumber` serves the error only: it finds the one impl that would fit after a cast, so that the message can name the cast.

---

## Ordered Implementation Steps

A prototype of steps 1 to 3 and 6 is the patch `/tmp/claude-1000/s/982065166068/scratchpad/operators-keep/4-plan-prototype.patch`, against the base.[^prototype] Use it if it still exists. The steps are complete without it.

**Compiler (first commits)**

1. **Traits with defaults.**
    - `lib/std/ops.cove`: the six trait heads and functions of _Public API_. Each doc comment gets a `Type parameters:` section for `Other` and `Result`, and its `Returns:` names `Result`; `make api-docs` fails without them.
    - `src/parse/parser_internal.h`, `parser.cpp`: a field `_is_std_ops`, true for the module `std::ops`.
    - [src/parse/parse_decl.cpp:694](../src/parse/parse_decl.cpp#L694): `parse_type_params(bool of_operators)`, which allows a default on the first parameter. `parse_trait` (line 912) passes `_is_std_ops`, skips `reject_type_defaults` for it, and sets `_self_scope` and `_trait` before it reads the parameters, so that `= Self` parses.
    - `bind_trait_params` ([src/sema/types.cpp:1729](../src/sema/types.cpp#L1729)): each parameter past the given arguments is `self`.
    - [src/sema/fixes.cpp:200](../src/sema/fixes.cpp#L200): an argument left out is written `Self`, else the fix "Add the missing functions" reads past the end of the list.
    - Wrong signature ([src/sema/check_impl.cpp:389](../src/sema/check_impl.cpp#L389)): print the declared type after `_types.substitute(…, trait_binding)`.
    - Check: `make PROFILE=release test ONLY='run/generic_bounds errors/trait* diagnostics/type_identity'`. Three expectations change to real types: `errors/trait_signature`, `errors/trait_return_list` and `diagnostics/type_identity`.

2. **The attribute.**
    - `src/lex/words.h`: a `CoveAttribute` entry `commutative`, after `cpu`, with hover text and a `Money` example that the build runs.
    - `src/parse/ast.h`: `COMMUTATIVE_PLACE_ERROR`. `parse_attribute` ([src/parse/parser.cpp:1151](../src/parse/parser.cpp#L1151)) reports it outside a trait impl's functions. The unknown-attribute error lists the word.
    - Check: `[[commutative]] void g(void) {}` gives the error.

3. **Collection** ([src/sema/collect_impls.cpp:462](../src/sema/collect_impls.cpp#L462)).
    - `other_operand` reads the trait arguments with `impl_head_type` and reports the four head errors: generic, no struct, wrong module, only defaults.
    - `is_commutative` reads the attribute from the impl's items and reports it where it means nothing. It runs for every trait impl, those for one type included.
    - `implements_already` (line 364) takes the new `ImplInfo` and compares both types, in both orders if either impl serves both. It answers for impls of one type too. It runs before the functions are added, so that a rejected impl makes no C name.
    - `impl_function_c_name` (line 390) adds `__` and the other type's mangled form.
    - An impl with `other` goes into `operators` of its own type, and of the other type if that is another struct. It is not put into `impls` or `traits`.
    - `add_unhidden` ([src/sema/impls.cpp:119](../src/sema/impls.cpp#L119)) merges `operators`. `replaced_trait` (line 326) answers null for an impl with `other`.

4. **The operator** ([src/sema/check_impl.cpp:873](../src/sema/check_impl.cpp#L873)).
    - `binary_type` ([src/sema/check_expr.cpp:1612](../src/sema/check_expr.cpp#L1612)) calls `two_type_operator` before `struct_operator_type`, and returns its type unless it is null.
    - `two_type_operator` follows _How an operator picks its impl_. It marks the impl's module as used, so an import of it is not called unused. An operand whose type an earlier error left unknown gives no second error.
    - `report_no_impl` writes the errors, notes and fix. `offer` already leaves out a fix in a file outside the project.
    - `needs_cast` is taken out of `vector_operator_type` (line 1665), which keeps its text.
    - `binary_text` ([src/backend/c_printer.cpp:797](../src/backend/c_printer.cpp#L797)) prints the receiver first and the turned comparison. A converted number is passed as a one-element array, as a computed struct is today.
    - `copies.cpp:275` spells `other_type` too.

5. **What cannot be done with such an impl.**
    - `lower_trait_arguments` ([src/sema/check_type.cpp:217](../src/sema/check_type.cpp#L217)): a bound on an operator trait with arguments is an error.
    - `operator_only` ends the errors at `check_type.cpp:323`, `check_impl.cpp:803`, `check_expr.cpp:3221` and `resolve.cpp:1360`; the first two get it through `why_lacking`.
    - [src/sema/index.cpp:696](../src/sema/index.cpp#L696): no `extends` line for an impl with `other`. These lines name functions that an import would make callable by name, and this one is not.
    - Tests of _Expected Behaviour_ with steps 3 to 5: `tests/run/operators_on_two_types`, `tests/diagnostics/operators_on_two_types`, `tests/diagnostics/two_type_impls`, and one `extends` case in `tests/project/test_index_lists.sh`.

**std (next commits)**

6. `lib/std/time.cove` and `lib/std/math.cove`: the four impls of _Public API_, with doc comments. `time.cove` imports `std::ops`. Each quaternion impl returns `self.rotate(*point)`. Replace `b.unix() - a.unix()` by `b - a` in `time.cove`'s doc comments. Tests in `tests/std/source/time_test.cove` and `math_test.cove`. Run `make PROFILE=release api-docs`.

7. Remove `Instant::since` (user decision, 2026-12-29). `elapsed` returns `Instant::now() - *self`. Its two callers in std change, `thread.cove:972` and `bench.cove:318`, as do the examples in `time.cove`, `time_test.cove`, `docs/std/time.md` and `docs/rationale/networking.md`. Run `make PROFILE=release api-docs`. Check: `grep -rn '\bsince(' lib docs tests/std` finds nothing.

**Documents (last commits)**

8. The pages of _Documentation Impact_. Check: `make PROFILE=release docs`, then `make test`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/lex/words.h`, `src/parse/ast.h`, `src/parse/parse_decl.cpp`, `src/parse/parser.cpp`, `src/parse/parser_internal.h` |
| Modify | `src/sema/types.cpp`, `src/sema/impls.h`, `src/sema/impls.cpp`, `src/sema/collect_impls.cpp` |
| Modify | `src/sema/check_impl.cpp`, `src/sema/check_expr.cpp`, `src/sema/check_type.cpp`, `src/sema/check_internal.h` |
| Modify | `src/sema/copies.cpp`, `src/sema/fixes.cpp`, `src/sema/index.cpp`, `src/sema/resolve.cpp`, `src/backend/c_printer.cpp` |
| Modify | `lib/std/ops.cove`, `lib/std/time.cove`, `lib/std/math.cove`; with step 7 `lib/std/thread.cove`, `lib/std/bench.cove` |
| Create | `tests/run/operators_on_two_types/`, `tests/diagnostics/operators_on_two_types/`, `tests/diagnostics/two_type_impls/` |
| Modify | `tests/errors/trait_signature/expect`, `tests/errors/trait_return_list/expect`, `tests/diagnostics/type_identity/expected.txt` |
| Modify | `tests/project/test_index_lists.sh`, `tests/std/source/time_test.cove`, `tests/std/source/math_test.cove`, `tests/gaps/bounds-and-operator-traits.txt` |
| Modify | the documents of _Documentation Impact_, and `docs/api/` by `make api-docs` |

---

## Expected Behaviour

### The grid (`tests/run/operators_on_two_types`)

One program prints every cell's value. `S` is the struct with the impl.

| Other type | `S op x` | `x op S`, commutative or comparison | operand is a variable / literal / call result |
|---|---|---|---|
| `int64_t` | `Mul` | `Mul`, `Ord`, `Eq` | all three |
| an enum | `Mul` | — (impl not marked) | variable |
| `Str` | `Eq` | `Eq` | variable, `"a"` |
| another struct | `Mul` | `Mul` | variable, call result |
| an instance of a generic struct | `Mul` | `Mul` | compound literal |
| a vector | `Mul` | — | compound literal |
| `S` itself, another result | `Sub<S, int>` | the same impl | variables |

The program also has:

- `S` as a C struct from a header, and `impl ops::Add<int> for Pair<int>`.
- `impl ops::Mul<S, S> for double` beside `Mul<int64_t> for S`.
- All six comparisons in both orders.
- `price + cost * 2`, which uses an impl for one type and one for two.
- An operand reached through a pointer, `*p * 3`.

### Errors

`tests/diagnostics/operators_on_two_types` has one line for each row of the first two groups of _Error texts_, with its notes and the fix. Its edge cases:

- `price * missing`, with `missing` not declared: only the error about `missing`.
- `price + 2`, with `Add` for `Money` and `Add<Weight>` for `Money`: "no impl of 'Add' is for them", not the conversion error.
- A struct that composes a `Money`, times 3: today's `needs an impl of 'Mul'`, as promotion adds no trait (spec 5.2).

`tests/diagnostics/two_type_impls` has one impl for each row of the third group, and `[[commutative]]` in each wrong place. Its edge cases:

- An impl with an empty body gets the fix `Self div(const float *other) const`, and an `impl ops::Sub for A {}` still gets `const Self *other`.
- `trait Tr<T = int>` in a user's module keeps today's error.

### std

- `later - earlier` of two `Instant`s is at least the time slept, and `a - b == -(b - a)`.
- `Time::from_unix(9) - Time::from_unix(5) == 4`.
- `q * v` equals `q.rotate(v)` in every lane, for `Quatf` and `Quatd`; `q * r * v` applies `r` first.
- `start - 250` and `start + 250` are errors.

All cases are testable by `make test`.

---

## Verification

- `make PROFILE=release test ONLY='run/*operators* run/generic_bounds errors/*trait* diagnostics/*'` after steps 1 to 5.
- `make PROFILE=release test ONLY='std?debug project/test_index* project/test_query* project/test_vscode* project/test_fmt* project/test_mocks* api/*'` after steps 5 to 7. The pattern `std*` would also start std's sanitizer and QEMU runs.
- Then one `make test`, and `make test-checked` once on the stack's tip.
- Speed: `cove check` of 300 impls and 3000 operators stays under 0.1 s.
- Size, code lines of `src/`, added minus removed:

```sh
git diff <base> -- src | grep -E '^[+-]' | grep -vE '^(\+\+\+|---)' \
  | grep -vE '^[+-][[:space:]]*($|//|/\*|\*)' | cut -c1 | sort | uniq -c
```

---

## Documentation Impact

- **Spec:** 8.8 (the traits, _Operators between two types_, both orders, what is an error, lowering); 8.2 (the defaults of `std::ops`' traits); 8.7 (no bound with arguments on an operator trait); 3.3 (at most one impl, but for these); 3.5 (either type's module); 3.6 (the C name); 7.1 (the attribute list); 3 and 7.7 where they show the wrong-signature error.
- **Rationale:** a section in `docs/rationale/generics.md`: what, Cove beside its C, why, cost, not chosen. `docs/rationale/traits.md` for the changed message.
- **Tour:** `docs/tour/bounds-and-operators.md`, with the `Money` example; `docs/tour/traits-and-extension-methods.md` and `docs/editors/checking-and-navigation.md` for the changed message.
- **From C:** a row in `docs/from-c/types-and-functions.md`: `money_scale(m, 3)` becomes `m * 3`.
- **README:** the generics line of the feature list.
- **Conventions:** `docs/conventions/types-and-declarations.md`: write an operator between two types where the types have one in mathematics or in ordinary use, else a named method; mark `[[commutative]]` only if the order does not matter.
- **std:** `docs/std/ops.md` (the table, both orders), `docs/std/time.md` (`-`; why there is no `+`), `docs/std/math.md` (`q * v`), and `docs/book/dates-and-times.md`, whose program computes `landing - start`.
- **Architecture:** `3-declaration-collection.md` (`other_operand`, `implements_already`), `4-type-checker-generics-and-vectors.md` (`operators`, `two_type_operator`).
- **ssot:** `bounds-and-operator-traits.md` gets the user's five decisions under _Decisions_ and this plan's choices apart, open to change; `time.md` gets `-` and the reason for no `+`; `std-math.md` gets `q * v`. Known gaps, each with a case in `tests/gaps/bounds-and-operator-traits.txt`: no generic impl for two types; no bound with arguments; `*=` with a struct has its old message, which does not name the operator's impl. One gap without a case: such a function cannot be mocked, as it has no name.

---

## Potential Challenges

- **The two C names of one trait's impls collide.** `impl_function_c_name` needs `info.other` set before any function is added.
- **`add_unhidden` looks each impl of `impls` up in `traits`.** An impl for two types in `impls` would make it read a null pointer. Keep it out of both.
- **An instance's impl beside its generic's.** `impl ops::Add for Pair<T>` and `impl ops::Add<Pair<int>, int> for Pair<int>` are both allowed; the instance's wins, as everywhere (spec 8.6).
- **`-` in `OPERATORS` has a turned form equal to itself.** Only `both_orders` stops `5 - price`; never turn an operator without asking it.

---

## Critical Files

- `src/sema/impls.h`, `src/sema/impls.cpp`: the impl table and `OPERATORS`.
- `src/sema/collect_impls.cpp`: `collect_impl`, `impl_head_type`'s use.
- `src/sema/check_impl.cpp`: `struct_operator_type` and `compared_struct`, the precedent for the operator check.
- `src/sema/check_expr.cpp`: `vector_operator_type`, the precedent for converting a number without loss.
- `docs/spec/8-generics.md` 8.8 and `docs/spec/3-impl-blocks-and-traits.md` 3.3 to 3.6.
- `docs/conventions.md` and `WRITING.md`.

---

## Non-Goals

- **`price *= 3`.** The user left it for later.
- **Generic code:** bounds with arguments, and generic impls for two types. Also left for later; each is an error that says "yet".
- **Unary `-` and other operators.** `std::ops` has no trait for them.
- **Calling or mocking the function by name.** Two impls give two functions of one name, and the operator is the way to call them.
- **`Time + Duration`.** See _What std gets now_.
- **Operators promoted from a composed struct.** Promotion adds no trait today (spec 5.2).

---

## Notes

[^size]: The prototype of the whole of `src/` takes 259 lines of code and 385 with comments and blanks, before long lines are wrapped at 120 columns, which adds about ten. The study's trial took 161 and 233. The brief asked to justify more than 180. The difference: the hover text and example of `[[commutative]]` in `src/lex/words.h`, 21 lines; the operator's errors that name the order, the number and the cast, or the candidates, about 35; the checks at the impl (needs a struct, only defaults written, `[[commutative]]` in a wrong place), about 25; and `operator_only` with its uses, about 15. The way an operator picks an impl and the C it becomes are no larger than in the trial.

[^defaults]: Trait defaults for every module would need each reader of a bound's arguments to fill them in, since `Tr` and `Tr<int>` would then be one bound. `std::ops`' traits avoid this because a bound on them takes no arguments.

[^readers]: Counted by searching `src/` for `.traits`, `.implemented(`, `implemented_arguments(`, `find_operator_functions(` and `impls.all`. Two loops over `ImplTable::all`, at `check_type.cpp:217` and in `check_impl.cpp`, check each impl's trait arguments and functions. They must see the new impls and do, unchanged. The first loop in `index.cpp` writes the lines `cove query impls` reads, so it lists the new impls too, unchanged. The second writes the `extends` lines and leaves them out (step 5).

[^prototype]: It was run on 2026-12-29 in a worktree of the base. 535 checks of `tests/run`, `tests/errors` and `tests/diagnostics` ran, and 3 failed: the three expectations that step 1 changes. std's debug tests and the query, editor, formatter, index, target-file and mock checks passed, 15 of 15. `operator_only` was added after that; the trait, impl, bound and operand checks and the mock check ran again, with the same two expected failures of `tests/errors`. The new test programs and the documents are not written, and `make api-docs` fails until step 1's doc comments are.

---

## Implementation Notes

- **One column instead of functions for the other order.** `OperatorTrait` has a column `turned`, the operator that asks the same with the operands swapped, empty for `-` and `/`. It answers what the plan gave to `turned_operator` and to a check of the trait's name, so `may_commute` and `both_orders` read one table.
- **The types an impl takes are found by steps.** `impls_taking` tries `Fit::Exact`, then `Fit::Lossless`; the error asks the same function with `Fit::AnyNumber`, or for the other order, so an error never claims an impl that the operator would not have found. The prototype's messages did: it said "in the other order" for a number that loses its value there too, and "a cast picks one" where none did.
- **An operand without an address.** The plan passes every lvalue by its address. A number may also be a bit-field or a vector's lane, which have none, so `record_operator` copies those. `run/operators_on_two_types` has both.
- **An enum beside a vector.** `needs_cast` serves both operators, and judges an enum by its underlying type. The vector's error no longer says "as its value may change" of an enum whose every value fits (`diagnostics/vector_scalars`).
- **A signature after an unknown trait argument.** An impl whose trait argument is in error does not get a second error that its function does not match.
- **Two lists instead of one.** The plan keeps an impl on both operands' types in one list, which made an error blame `Rate` for `Money`'s impl (audit, round 1). The right operand's struct now has it in `TypeFunctions::operators_from_right`. The invariant: `operators` holds a type's own impls, which `operator_only` reads; the operator reads both.
- **The recorded call decides what is printed.** A struct beside a matrix passed `cove check` and failed in the C compiler, as `binary_text` asked for a matrix before it asked for the call (audit, round 1). The plan's grid had no matrix. `run/operators_on_two_types` has one now.
- **A type parameter beside an impl.** `price * t` with `T: ops::Float` said that the value may change, which is not so for a `double`; it now says that a `T` converts only to itself (`diagnostics/operators_on_two_types`).
- **`Self` in a trait's parameters.** Reading the defaults of `std::ops`' traits had let every trait name `Self` there, a new rule that nobody asked for. Only `std::ops`' may (`errors/self_in_trait_parameters`).
- **More tests.** `diagnostics/two_type_impl_functions` and `errors/two_type_impl_without_function` hold an impl's functions to its trait's with the arguments put in; `errors/instant_minus_a_number` that std's impls offer no plain number.
- **Not changed, as the plan expected.** `docs/tour/traits-and-extension-methods.md`, `docs/editors/checking-and-navigation.md` and spec 7.7 do not show the wrong-signature error's types, so they stay.
