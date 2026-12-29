# Operators between two types

Date: 2026-12-29. Scope: `std::ops` operators whose operands have different types, such as `Money * int`, `Time + Duration` and `Quatf * Vec3f`. Today both operands must have one type. Nothing here is decided, and nothing in Cove has changed. A trial of step 1 runs in `.worktrees/operators-study`, on main at d4f6ad6aa. Its patches are in `/tmp/claude-1000/s/982065166068/scratchpad/operators-study.CUV2/`, which a reboot clears.

## Summary

- **It works, and it is small.** `impl ops::Mul<int64_t> for Money` makes `price * 3` work in ordinary code. The trial grew `src/` by 122 lines of code, 179 with comments.
- **Your swap rule is simple for the compiler: 8 more lines of code, 15 with comments.** One impl serves both orders, and the impl for the exact order wins.
- **The risk of the swap rule is for the reader.** As a default it gives wrong answers without an error where order matters: `"abc" + name` ran `name + "abc"` in the trial.
- **Existing impls and bounds keep their meaning.** The two type parameters default to `Self`, so `impl ops::Add for Money` and `T: ops::Add` stay as they are.
- **There is no run-time cost.** At `-O2` the machine code of `count * price` equals the hand-written multiplication.
- **Few places in std would use it today:** 58 calls, nearly all in tests and examples. The gain is mostly for users' own types.
- **Recommendation:** build step 1, and let an impl ask for the swap with one word, `[[commutative]]`.

## 1. Syntax

The traits get two type parameters with defaults:

```cove
trait Mul<Other = Self, Result = Self> {
    Result mul(const Other *other) const;
}

impl ops::Mul<int64_t> for Money {                 // Money * int64_t gives Money
    Self mul(const int64_t *count) const {
        return (Self){ self.cents * *count };
    }
}

impl ops::Div<Money, int64_t> for Money { … }      // Money / Money gives int64_t
```

`Eq` and `Ord` get `Other` only, since their results are fixed.

A trait's type parameters take no defaults today (spec 8.2). The trial allows one default there, `Self`. That is enough, and it avoids questions about other defaults.

**Who may write the impl.** The trial's rule has three parts:

- At least one operand is a struct. C defines the operators of all other types.
- The impl is in the module that declares one of the two types. So `impl ops::Mul<Money, Money> for int` belongs in `Money`'s module. Spec 3.8 forbids operator impls on built-in types today, so that rule changes.
- One pair of types in one order has one impl in the whole program. A second is an error that points at the first.

As today, an operator finds its impl anywhere in the program, imported or not (spec 8.8). An import therefore never changes what `price * 3` means.

## 2. The swap rule

### How an impl is picked

The trial looks in this order and stops at the first match:

1. An impl for exactly these types, in this order.
2. An impl for exactly these types, in the other order.
3. An impl in this order where a number converts without loss.
4. The same in the other order.
5. Today's rule: an impl for two values of one type, with the other operand converted to it.

Two matches in step 3 or 4 are an error, and a cast picks one. With `impl ops::Mul<int> for Both` and `impl ops::Mul<Both, Both> for int`, `x * 2` ran the first and `2 * x` the second.

### Which operators swap

| Operator | The other order | Safe for every type? |
| --- | --- | --- |
| `==`, `!=` | the same call | yes |
| `<`, `<=`, `>`, `>=` | the same call, result turned: `6 < g` becomes `g > 6` | yes, for a sound order |
| `*`, `+` | the same call | **no** |
| `-`, `/` | never | – |

### Where the default is wrong

- **Joining text.** `"abc" + name` compiled in the trial and ran the impl of `name + "abc"`.
- **Transformations.** With a struct matrix or a quaternion, `v * q` would run `q * v`. For matrices, `v * m` is a different product, not a different spelling.

These compile without a word and give a wrong value.

### Ways to limit it

| Choice | `3 * price` with one impl | `"abc" + name` | `duration + time` with one impl |
| --- | --- | --- | --- |
| A. Always swap, opt out | works | silently wrong unless the author opts out | works |
| B. Swap only beside a number | works | error | error if `Duration` is a struct |
| **C. The impl asks: `[[commutative]]`** | works once the word is written | error | works once the word is written |
| D. Never swap | error; write a second impl | error | error |

B needs no new word but has a hole: a `char` is a number, so `'c' + text` would still run `text + 'c'`. C has no hole. A forgotten word is an error that can offer to add it. C also shows in the impl that it serves both orders, which fits your dislike of hidden behaviour. For the most common case it costs one word per impl:

```cove
impl ops::Mul<int64_t> for Money {
    [[commutative]] Self mul(const int64_t *count) const { … }
}
```

The trial has A and C. C adds 31 lines of code to A, most of them the word's hover text and example.

### An impl added later

If someone adds an impl for the exact order, `b * a` changes without a message. In the trial, `tax * price` went from 49 to 50 cents when a second impl rounded differently. The module rule limits this: for `Money` and `int`, only `Money`'s own module can do it.

Under C there is a clean answer: a `[[commutative]]` impl beside an impl for the other order could be an error, since the two claims contradict. That would replace your "the exact one wins" for `*` and `+`. The trial does not do this; question 3 asks.

### Order of evaluation

The swap exchanges the arguments of the generated call. C leaves the order open for both `f() * g()` and a call's arguments, so no promise is broken.

## 3. Numbers, literals, enums and text

Accepting exact types only would reject `price * 3` with `Mul<int64_t>`, since `3` is an `int`. That is too strict to use. C's own conversions would accept `price * 2.5` and multiply by 2. That is the kind of implicit conversion you dislike.

Cove already has a rule between them. A number beside a vector converts only when its value surely survives (spec 7.11). The trial uses that rule unchanged:

| With `Mul<int64_t>` | Result |
| --- | --- |
| `price * 3`, `price * n` with an `int` or `unsigned` | works |
| `price * SIX`, an enum constant | works |
| `price * 2.5` | error |
| `price * list.len`, a `size_t` | error; a cast is needed |

With `Mul<float>` for a struct `Vec`, `v * 2` and `v * 0.5` work, but `v * 0.1` and `v * n` with an `int n` are errors. `float<3>` gives the same four answers today.

With both `Mul<int>` and `Mul<double>`, `t * 3` takes `int` and `t * 3.0f` takes `double`. `t * 3L` fits both and is an error. A `long` variable fits neither.

A string literal becomes a `Str` for an impl that takes one, as spec 7.7 does for arguments. Comparisons of string types keep their rule, since step 5 still runs it.

## 4. "A type implements a trait once"

Bounds rest on this rule. From `K: ops::Key<L>` Cove reads `L` off the type, because there is one impl to read. The same holds for `Matrix<T>`, for the errors that say `it implements 'Matrix<double>'`, and for calls by name such as `p.add(&q)`. Lifting the rule for all traits would touch about a dozen places and make some inferred types ambiguous.

The trial takes the simpler way. The rule stays for every trait. Impls of an operator trait *with type arguments* go into a list of their own, which only operators read. That gives `Time - Time` beside `Time - Duration`:

```cove
impl ops::Sub<Time, Span> for Time { … }    // a moment less a moment is a span
impl ops::Sub<Span> for Time { … }          // a moment less a span is a moment
```

The cost is that such a function has no name to call. `price.mul(&n)` is an error; write `price * n`.

## 5. Generic code

A bound such as `T: ops::Mul<float, T>` is an error in the trial, with a clear message. Adding it later needs three things:

- a check that the type has an impl for that pair, or C's operator for built-in and vector types;
- `a * b` in a body, typed by the bound;
- a rule for inference: `Self` and `Other` decide `Result`, but nothing decides `Other`.

Generic impls, such as one for every `Quat<T>`, are a separate step and also an error in the trial.

Step 1 closes no door, provided that two impls for one pair with different results stay an error. The trial makes it one.

## 6. What stays outside

- **`price *= 3`** is an error today, also for two values of one type. It could mean `price = price * 3` with `price` evaluated once. It is a separate small feature.
- **`-price`** needs a new trait, `Neg`.
- **Vector and matrix types** work as the *other* operand: `Turn * float<3>` ran. Between themselves they keep C's operators.

## 7. Constants, and `time::Duration`

An operator on a struct is a function call, which C does not allow in a constant. Both `constexpr Money c = a * b;` and a file-scope `Money b = …` fail, today too, and the error comes from the C compiler rather than from Cove.

So a struct `Duration` would lose `constexpr time::Duration LIMIT = 500 * time::MILLISECOND;`, which the book teaches. `[[units]]` in `plans/duration-needs-a-unit.md` keeps such constants, because the enum stays an integer in C. **This feature does not replace that plan.** They fit together: `[[units]]` for `Duration`, operators on two types for `Time` and `Instant`.

While `Duration` is a typedef of `int64_t`, `Add<Duration>` also accepts `start + 250`, which means 250 ns.

## 8. What would use it

I counted calls in `lib/`, `tests/`, `bench/` and the guides, without `docs/api/`:

| Today | With operators | Calls |
| --- | --- | --- |
| `q.rotate(v)` | `q * v` | 34 |
| `b.since(a)` | `b - a` | 17 |
| `b.unix() - a.unix()`, `t.unix() + d` | `b - a`, `t + d` | 7 |

Only three are in std's own code; the others are tests, benchmarks and examples. These are the best three, each compiled in the trial against a changed copy of std:

```cove
time::Duration flight = landing.unix() - start.unix();                                   // before
time::Duration flight = landing - start;                                                 // after

time::Time expires = time::Time::from_unix(created.unix() + 3600 * time::SECOND);        // before
time::Time expires = created + 3600 * time::SECOND;                                      // after

Vec3f p = a.rotate(b.rotate(v));                                                         // before
Vec3f p = a * (b * v);                                                                   // after
```

- **The compiler port** gains almost nothing: the C++ compiler does time arithmetic in a handful of places, and declares no arithmetic operator.
- **Money or decimal types** would gain most, but `ROADMAP.md` lists neither.
- **The book** has one place, the flight time in "Dates and times", which is the first example above.

## 9. Other languages

From memory, not looked up:

| Language | Two types | The other order |
| --- | --- | --- |
| Rust | `Mul<Rhs>` with an `Output` type; one of the types must be yours | written by hand; its `Duration` has both `Duration * u32` and `u32 * Duration` |
| C++20 | overloads | automatic for `==` and `<=>` only; an exact match wins |
| C#, Swift | overloads | written by hand |
| D | `opBinary` | written by hand, as `opBinaryRight` |

C++20's rule for comparisons is your rule. None of these swaps `*` or `+`.

## 10. Cost

| Step | `src/` code lines | With comments | Basis |
| --- | --- | --- | --- |
| 1. Two types, ordinary code, no swap | 122 | 179 | measured |
| 1A. With the swap as default | 130 | 194 | measured |
| 1C. With `[[commutative]]` instead | 161 | 233 | measured |
| 2. Generic impls | 60 to 120 | | estimate |
| 3. Bounds with type arguments | 150 to 250 | | estimate |
| Compound assignment | 40 to 80 | | estimate |
| Unary minus | 30 to 50 | | estimate |

A finished step 1 would be somewhat larger, since the trial's messages need work (section 12).

- **Compile time:** `cove check` of a small program that imports four std modules took 37 to 43 ms before and 37 to 39 ms after, over four warm runs.
- **Run time:** none at `-O2`. At `-O0` it is a call, as for any operator on a struct.
- **Documentation:** spec 3.3, 3.5, 3.6, 3.8, 8.2, 8.7 and 8.8, the rationale, the tour, `docs/std/ops.md` and the API reference.
- **Editor:** `cove query` already found the function behind `2 * price`, with no work.

## 11. Recommendation

**Build step 1 with `[[commutative]]` (row 1C), and use it in std for `Time`, `Instant` and `Quatf`/`Quatd`.** It keeps your idea of one impl for both orders, makes it visible, and turns the dangerous cases into errors. Leave generic impls and bounds until a real use asks for them. It is not urgent: std gains little, and users' own types gain most.

### Questions

1. **Should one impl serve both orders only when it says so?** Recommended: yes, `[[commutative]]` for `*` and `+`. Comparisons always serve both.
2. **Should a number convert when its value surely survives, as beside a vector?** Recommended: yes. Otherwise `price * 3` needs `3L` or a cast.
3. **What if a `[[commutative]]` impl and one for the other order both exist?** Recommended: an error, so that no added impl changes a result silently. Your first idea, the exact one wins, is what the trial does.
4. **May `std::math` spell a rotation `q * v`, beside `rotate`?** Recommended: yes, and keep `rotate`.
5. **Should `price *= 3` come in the same plan?** Recommended: no, a plan of its own, which also covers two values of one type.

## 12. Internals

- **Defaults.** An omitted trait argument stays omitted in `NamePath::type_arg_types`; `bind_trait_params` binds it to `Self`. Existing messages about bounds therefore keep their text.
- **Collection.** `other_operand` in `collect_impls.cpp` reads the other type with `impl_head_type` and checks the rules of section 1. The type must be known there, since it is part of the C name: `main__Money__std__ops__Mul__mul__long`. The impl goes into `ImplTable::mixed`, never into `TypeFunctions::traits`, so `implemented`, `satisfies` and inference do not see it.
- **Checking.** `mixed_operator_type` in `check_impl.cpp` runs before `struct_operator_type`. It scans the list once per step, using `fits_lanes` for numbers. A program with many such impls would want an index.
- **Printing.** `Callee` gains `other_type` and `swapped`. A converted number is passed as `(long[1]){ 3 }`.
- **Known flaws of the trial.** "Needs an impl of 'Mul' that applies to it" does not say why a number did not fit, though a note points at each impl. A wrong signature prints the trait's as `Result (const Self *, const Other *)`.

**Patches**, each against d4f6ad6aa: `operators-on-two-types.patch` is the whole trial with `[[commutative]]`, as the worktree has it. `2-swap-by-default.patch` is the default swap, and `1-no-swap.patch` has none. The programs are in `ok/`, `opt/`, `gain/` and `now/`, and the ones that must fail in `bad/`.

**Checks run** on the final trial: the 68 checks matching operators, bounds, traits, impls and inlining, std's 900 tests in debug, and `test_fmt`, `test_query` and `test_vscode`. All passed.

**Not checked:** the full suite, the sanitized build, clang-tidy, the API examples and API pages, which the changed trait heads make stale, mocks of such a function, C structs as operands, and instances of generic structs as operands.
