# Const in Derived Types — Implementation Plan

## Overview

Cove's checker gives a member or element of a `const` object a type without its `const`, and so also `&x.m`, a decayed array member and a slice made from one. Objects that are const through `constexpr` or `const auto` lose it in their own type. A function, `object_quals` ([check_impl.cpp:92](../src/sema/check_impl.cpp#L92)), patches the qualifiers back for some method calls, but not once the value has passed through a variable. So `cove check` is silent for `auto o = &c.from; o.grow();`, and "Create the function" writes `static void helper(Point *w)` for a pointer to const.

This plan makes an expression's semantic type (`Expr::sem`) carry the qualifiers C gives it, at the five places where a type is made. Everything that reads types is then right, and `object_quals` is deleted. No new check is added: the existing rules (spec 3.1, 3.4, 7.14, 8.3, 8.4) see the right types.

**Budget: at most 60 added lines in `src/`, comments and blank lines included, and at least 60 removed.** The prototype has 45 added and 71 removed, with the comments of steps 1 to 5 still to update. Its diff is `/tmp/claude-1000/s/411979911403/scratchpad/const-in-derived-types-prototype.diff`, a temporary file: this plan does not depend on it.

---

## Architecture Decisions

On 2026-12-25 the user approved the goal: the checker keeps `const` where C has it, in the types the first paragraph lists. Everything below is a plan choice, open to change.

### The type carries the qualifiers; nothing patches them back

The rule this plan changes is "a member has its field's declared type, and `object_quals` tells the rest". The new rule is "`Expr::sem` has every qualifier C gives the expression". Six places read the old rule: `receiver_quals`, `trait_call_type` and `record_operator` in `check_impl.cpp`, `points_to_const` and `offer_function` in `fixes.cpp`, and `object_quals` itself, which calls itself. All six change, and `object_quals` goes, so nobody can ask the old way.

The precedent is a matrix column, which `index_type` already types with its matrix's qualifiers ([check_expr.cpp:2343](../src/sema/check_expr.cpp#L2343)). This plan does the same for a member, a vector's lane and an array.

| Expression | C23 | Its type, with `const Line *c` | Made in |
|---|---|---|---|
| `c.from`, `c->from` | 6.5.3.4: a member of a qualified object is qualified so | `const Point` | `Checker::field_type`, new |
| `c.ends[1]`, `*c.ends` | 6.7.4.1: an array and its element are qualified alike | `const Point` | `TypeTable::with_quals` |
| `c.v.x`, `c.v[0]`, a lane | as a member | `const float` | `field_type`, `index_type` |
| `&c.from` | 6.5.4.2: a pointer to the operand's type | `const Point *` | nothing to change |
| `auto w = c.ends;` | 6.3.2.1, 6.7.10: decay, then only the outer qualifiers go | `const Point *` | nothing to change |
| `c.ends[0:1]` | spec 7.14 | `Slice<const Point>` | nothing to change |
| `PRIMES`, a `constexpr int[3]` | 6.7.2: `constexpr` makes the object const | `const int[3]` | `Checker::decl_type` |
| `k`, declared `const auto k = 3;` | 6.7.10 | `const int` | `Checker::decl_type` |

`volatile` follows the same path. `atomic` does not: C leaves access to a member of an atomic structure undefined (C23 6.5.3.4), so `field_type` leaves `QUAL_ATOMIC` out.

### An array's `quals` are always its element's

`TypeTable::array_of` sets the array's `quals` from its element, and `with_quals` and `without_quals` on an array rebuild it over the changed element. Today `const int a[3]` has the `const` on the element and `const Three a`, with `typedef int Three[3];`, has it on the array, so a reader has to look at both.[^array-quals]

### A function type's parameters are adjusted as C adjusts them

`TypeTable::function` decays each parameter before it drops its qualifiers (C23 6.7.7.4). A C function's `char *const argv[]` arrives from libclang as an array. Without this, dropping the array's qualifiers would drop the `const` of its element.[^adjusted]

### What becomes an error, and what stays a warning of the C compiler

The spec already decides each case, so this plan adds no rule:

| Code, with `const Line *c` | Today | After | Decided by |
|---|---|---|---|
| `(&c.from).grow()`, `o.grow()`, `Tr::m(c.ends)`, `Tr::m(&c?.from)` | clang's warning | Cove's error at the call | spec 3.1, 3.4 |
| `view(c.ends)`, `view(c.ends[0:1])`, for a `Slice<Point>` parameter | clang's warning | Cove's conversion error and note | spec 7.14 |
| `pick(&c.from, &m.from)`, with `T *pick<T>(T *a, T *b)`, `m` not const | clang's warning | Cove's error: two types for `T` | spec 8.3 |
| `helper(w)`, `int *p = &c.from.x;`: a plain pointer that loses `const` | clang's warning | the same | spec 7.1 |

The last row is what Cove does today for every pointer to const, `const int *q; int *p = q;` included. A Cove error for it would be a new rule. It is an open question in this plan's report, not part of the plan.

### `points_to_const` shrinks to string literals

C does not make a literal's characters const (C23 6.4.5), yet a created parameter for `"abc"` should be `const char *`. That one case stays, as `points_to_literal`. The type now answers every other one.

---

## Public API

```cpp
// src/sema/check_internal.h, after is_lvalue
/** The type of the object `.m` or `->m` reads its member of, after auto-deref (spec 4.1). */
const SemType *member_object(const Expr *member);

// Checker, after member_type
const SemType *field_type(const Expr *member, const Field &field);
```

Removed: `uint8_t object_quals(const Expr *expr);` with its comment, from [check.h:51](../src/sema/check.h#L51).

---

## Internal Structure

`member_object` starts at `member->lhs->sem` and takes `base` once per auto-deref, or once for `->`. `field_type` is one line:

```cpp
return _types.with_quals(view(field.type), member_object(member)->quals & ~QUAL_ATOMIC);
```

In `decl_type` the two sources of const are added where the type is made:

```cpp
// in the C23 `auto` branch
result = _types.with_quals(_types.without_quals(_types.decayed(check_expr(decl->init->expr))), decl->type->quals);
...
bool constant = (decl->group->storage & STORAGE_CONSTEXPR) != 0;  // implicitly const (C23 6.7.2)
result = _types.with_quals(completed_array(result, decl->init), constant ? QUAL_CONST : 0);
```

---

## Ordered Implementation Steps

Write the tests of `## Expected Behaviour` first and see them fail. Steps 1 to 5 must ship together.

1. **`src/sema/types.cpp`.** Make the four changes, and say in each comment what C rule it follows:
    - `with_quals` ([:554](../src/sema/types.cpp#L554)): for an array, return `array_of(with_quals(type->base, quals), type->length, type->untold_length)`, before the copy.
    - `without_quals` ([:566](../src/sema/types.cpp#L566)): the same with `without_quals(type->base)`, after the early return.
    - `array_of` ([:591](../src/sema/types.cpp#L591)): `type.quals = element->quals;`.
    - `function` ([:602](../src/sema/types.cpp#L602)): `param = without_quals(decayed(param));`.
2. **`src/sema/check_inline.cpp`, `src/sema/check_copies.cpp`.** Remove the loop of `is_const_object` ([:18](../src/sema/check_inline.cpp#L18)). In `modifiable` ([:316](../src/sema/check_copies.cpp#L316)) test `quals` first and keep the loop after it, for the array's struct fields.
3. **`src/sema/check_type.cpp`, `decl_type`** ([:530](../src/sema/check_type.cpp#L530)). Add the qualifiers as shown above. Its comment says that `auto` drops the initializer's qualifiers and takes the declaration's own, and that `constexpr` adds `const`.
4. **`src/sema/check_expr.cpp`, `check_impl.cpp`, `check_internal.h`, `check.h`.**
    - Replace `object_quals` by `member_object`, in `check_impl.cpp`. Add `field_type` before `member_type`.
    - `member_type` ([check_expr.cpp:2873](../src/sema/check_expr.cpp#L2873)) and `member_call_type` ([check_impl.cpp:517](../src/sema/check_impl.cpp#L517)) call `field_type`.
    - `index_type` ([check_expr.cpp:2343](../src/sema/check_expr.cpp#L2343)) qualifies a lane as it does a column.
    - `receiver_quals` ([check_impl.cpp:140](../src/sema/check_impl.cpp#L140)) returns `member_object(member)->quals` for a receiver that is no temporary. Rewrite its comment, which names `object_quals`.
    - `trait_call_type` ([check_impl.cpp:795](../src/sema/check_impl.cpp#L795)) passes `receiver->base->quals`. Remove `address` and `addressed` ([:731](../src/sema/check_impl.cpp#L731)).
    - `record_operator` ([check_impl.cpp:915](../src/sema/check_impl.cpp#L915)) tests `e->sem->quals`.
5. **`src/sema/fixes.cpp`.**
    - Replace `points_to_const` ([:325](../src/sema/fixes.cpp#L325)) by `points_to_literal`: true for a string literal, and for a binary or `?:` expression with one on either side, parentheses aside.
    - Its caller ([:481](../src/sema/fixes.cpp#L481)) also tests `value->sem->base != nullptr`, since `"a" == p` is an `int`.
    - `offer_function` ([:972](../src/sema/fixes.cpp#L972)) tests `owner->quals` alone.
    - Check: `grep -rn 'object_quals\|points_to_const' src/` — expect zero matches.
6. **Documents and decisions**, as `## Documentation Impact` lists.
7. **Run `## Verification`.**

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/types.cpp`, `src/sema/check_type.cpp`, `src/sema/check_expr.cpp`, `src/sema/check_impl.cpp`, `src/sema/check_internal.h`, `src/sema/check.h`, `src/sema/check_inline.cpp`, `src/sema/check_copies.cpp`, `src/sema/fixes.cpp` |
| Create | `tests/diagnostics/const_derived_types/main.cove`, `tests/diagnostics/const_derived_types/expected.txt` |
| Create | `tests/run/const_derived_types/main.cove`, `tests/run/const_derived_types/expected.txt` |
| Modify | `tests/project/test_index.sh` |
| Modify | `docs/spec/4-member-access-and-auto-deref.md`, `docs/build/editor-index.md`, `ARCHITECTURE.md` |
| Modify | `.agents/ssot/const-methods.md`, `.agents/ssot/diagnostics.md` |

---

## Expected Behaviour

All of it is testable. The declarations are:

```cove
struct Point { int x; }
struct Line { Point from; Point ends[2]; int *p; float<4> v; float<2,2> m; }
impl Point { void grow() { self.x++; } }
trait Tr { void m(); }
impl Tr for Point { void m() { self.x++; } }
constexpr int PRIMES[3] = { 2, 3, 5 };
constexpr Point MANY[2] = { { 1 }, { 2 } };
typedef int Three[3];
```

**Errors: `tests/diagnostics/const_derived_types`.** One function per column, one statement per row. "Error" is spec 3.1's `method 'grow' is not const, so it cannot be called on a const receiver`.

| Reached by | `const Line *c` | `const auto k = *q;` | `constexpr MANY` | `Line *q` |
|---|---|---|---|---|
| the part itself: `c.ends[1].grow()` | error | error | error | none |
| its address: `(&c.ends[1]).grow()` | error | error | error | none |
| pointer arithmetic: `(c.ends + 1).grow()` | error | error | error | none |
| a variable: `auto o = &c.ends[1]; o.grow();` | error | error | error | none |
| a decayed array: `auto w = c.ends; w.grow();` | error | error | error | none |
| a trait call: `Tr::m(c.ends)` | error, for `m` | error | error | none |
| a chain: `Tr::m(&c?.from)` | error, for `m` | — | — | none |
| `view(c.ends)`, `void view(Slice<Point> s)` | 7.14's error and note | the same | the same | none |
| `view(c.ends[0:1])` | 7.14's error and note | the same | the same | none |

Two more rows, for `c` and `q` together: `pick(&c.from, &q.from)` is 8.3's error, `argument 1 gives 'const struct Point' and argument 2 gives 'struct Point'`; `(&c.v).y` names the type `const float<4> *`.

**Valid code: `tests/run/const_derived_types`.** It compiles with no warning, and prints its values:

| Code | Why it is valid |
|---|---|
| `Point x = c.from; auto y = c.from; y.grow();` | a copy is not const |
| `*c.p = 1;` | a const pointer to an `int` that is not const |
| `auto lane = c.v.x; lane = 2;`, `auto col = c.m[1]; col.x = 1;` | `auto` drops the outer qualifiers |
| `put(&q.from, &c.from)`, with `void put<T>(T *to, const T *from)` | `T` is `Point` for both |
| `count(c.ends)`, with `long count<T>(Slice<T> s)` | `T` is `const Point`; clang warns today |
| `Slice<const Point> s = MANY;` | gains nothing, loses nothing |
| `typeof_unqual(t) u = {}; u[0] = 1;`, with `const Three t` | C removes the element's `const` too |
| `(cond ? c.from : q.from).grow()` | a copy |
| `auto g = cond ? execv : mine;`, `int mine(const char *path, char *const argv[])` | one function type; a false error today |
| `static const auto k = 12;` and `static const Three t = { 1, 2, 3 };` in an `inline` function | constants (spec 7.5); a false error today |

**Quick fixes: `tests/project/test_index.sh`**, beside `PARTS` and `CONSTANTS`. The comment above `CONSTANTS`, `which the variable's type leaves out`, goes.

| Call | Creates |
|---|---|
| `(&c.from).dist()`; `auto o = &c.from; o.dist();` | `… dist() const {` |
| `auto w = c.ends; helper(w);` | `static void helper(const P *w) {` |
| `auto p = PRIMES; helper(p);` | `static void helper(const int *p) {` |
| `helper(c.ends[0:1])` | `static void helper(Slice<const P> value) {` |
| `helper("abc")`, `helper("abc" + 1)`, `helper(n ? "x" : "y")` | `static void helper(const char *value) {`, as today |

---

## Verification

1. **Size:** `git diff --numstat main... -- src | awk '{a+=$1; d+=$2} END {print a, d}'` — at most 60 and at least 60.
2. **Targeted checks:** `make test ONLY='run/* errors/* diagnostics/* docs/* api/* std/* project/test_index* project/test_vscode* project/test_query* project/test_const* project/test_std*'`, after `make simdutf SIMDUTF_REPO=~/cpp/external_repos/simdutf`, without which `api/examples` is skipped. The change reaches every type, so this set is wide. No `expected.txt` that exists today may change.
3. **Generated C is unchanged:** emit every `tests/run/*/main.cove` with the compiler of `main` and with this one into two directories, and `diff -r` them, `*.cache` aside — expect no difference.
4. **`make lint`** after the build.

---

## Documentation Impact

- **`docs/spec/4-member-access-and-auto-deref.md`, rule 3:** one sentence. A member has the qualifiers of its object, as in C (C23 6.5.3.4): with `const Line *c`, `c.from` is a `const Point` and `&c.from` a `const Point *`.
- **`docs/build/editor-index.md`, the `detail` field:** a member's `use` line has the qualifiers of its object, so `x` in `self.x` is a `const int` in a const method. A `constexpr` object's type is `const`.
- **`ARCHITECTURE.md`, stage 4:** the two mentions of `object_quals`. The text says that `field_type`, `index_type`, `decl_type` and `TypeTable::array_of` give a type its qualifiers, and that `check_const_receiver` reads them.
- **`.agents/ssot/const-methods.md`:** remove the member half of the "Qualified receivers" gap, keep `volatile` and `atomic`. Rewrite the choice about `constexpr` and `const auto`, which names `object_quals`: the object's type is const now. Record the choices of this plan as plan choices.
- **`.agents/ssot/diagnostics.md`:** in "Actions that write code", remove the sentence that starts "The type of `&x`, of a decayed array and of a slice".
- No change: the tour, the rationale, `from-c.md`, the README, `docs/std/` and `docs/api/`. No feature and no line of `lib/` changes.

---

## Potential Challenges

- **A type compared by pointer:** interned types with and without `const` differ. Code that compares `sem` pointers must drop qualifiers first, as it must for a `const` variable today. The prototype found no place that does not.
- **`without_quals` on an array now reaches its element.** Code that prints an array's type must print the type itself, not `without_quals` of it. `check_exact` line 188 is the one such place; no test's output changed.
- **`_types.function` must decay before it drops qualifiers.** In the other order `execv` loses the `const` of `char *const[]`.

---

## Critical Files

- [src/sema/types.cpp](../src/sema/types.cpp): `with_quals` to `function`, lines 553 to 615.
- [src/sema/check_expr.cpp](../src/sema/check_expr.cpp): `index_type`, the precedent, and `member_type`.
- [src/sema/check_impl.cpp](../src/sema/check_impl.cpp): `object_quals` to `receiver_quals`, `trait_call_type`, `record_operator`.
- [src/sema/fixes.cpp](../src/sema/fixes.cpp): `points_to_const`, `parameters`, `offer_function`.
- [.agents/ssot/const-methods.md](../.agents/ssot/const-methods.md) and [tests/CLAUDE.md](../tests/CLAUDE.md).

---

## Non-Goals

- **An error for a plain pointer conversion that drops `const`.** It would be a new rule; the C compiler warns, as today.
- **A Cove error for writing through `const`** (`c.from.x = 1;`). The C compiler reports it as an error.
- **`volatile` and `atomic` receivers.** Spec 9 (Decided: const self) leaves them to the C compiler.
- **Hiding `const` in hovers.** The index gives C's type.

---

## Addendum: What the Prototype Measured

The prototype is this design. It was built and compared with the compiler of `be4363eb`.

- **545 programs** (every `tests/run`, `tests/errors` and `tests/diagnostics` program) gave the same diagnostics and the same generated C, byte for byte.
- **std with its tests, and `bench/compare` without `math_test.cove`,** which needs cglm, gave no new report.
- **Targeted tests:** 733 checks passed and none failed, std's target runs under QEMU among them. A later run of 551 checks, with the final `fixes.cpp` and `api/examples`, passed too.
- **New reports on existing code: none.** On code written to provoke them, exactly those of the table in `## Architecture Decisions`.
- **Three false errors went away:** the `?:` of `execv` and a Cove function, and `static const auto` and `static const Three` in an `inline` function.
- **Index:** 3,934 lines changed their type over all programs. 3,920 are `use` lines, almost all of members read through a const pointer, 13 are declarations of const and `constexpr` objects, and one is a macro call's. Eight `use` lines of C functions such as `pipe` and `posix_spawn` show `int *` for `int[2]` and `char *const *` for `char *const[]`.
- **Time and memory:** `cove check --tests` on std took 2.23 to 2.52 s before and 2.25 to 2.58 s after, over six runs each, with 585 MB in both.
- **The rejected fourth row:** a trial warning for every plain pointer conversion that drops `const` or `volatile` fired at four places in the 545 programs, all in `tests/diagnostics` and three of them already errors, and nowhere in std or the benchmarks.

## Notes

[^array-quals]: C23 6.7.4.1 says that an array and its element type are qualified alike, so one of the two has to follow
    the other. A smaller variant kept an array's own `quals` at 0 and pushed them to the element. It passed the same
    tests, but `typeof_unqual` of a const array kept the `const` that clang removes, and an array's `quals` then said
    "not const" for a const array, which the next reader would trust. With `array_of` setting them there is one place
    to be right, and `is_const_object` loses its loop.

[^adjusted]: The type of a C function is compared with a Cove function's in a `?:`. Cove's parameters were already
    adjusted and a header's were not, so `cond ? execv : mine` was reported as two incompatible types. The cost is that
    a hover on a use of `pipe` shows `int (int *)` where it showed `int (int[2])`. Keeping the array and skipping
    `without_quals` for it would keep that text, and the false error with it.

---

## Implementation Notes

- **A swizzle of several lanes has no qualifiers.** The plan had `field_type` qualify every field. `c.v.xy` is a new vector, a compound literal in the generated C, whose `typeof` has no `const`, so `field_type` leaves the qualifiers out there. One lane, `c.v.x`, has its vector's.
- **`(&c.v).y` is a lane, not an error,** since `.` reaches through the pointer. The diagnostics test names `const float<4> *` in a conversion error instead, `view(&c.v)`.
- **`.agents/ssot/matrix-types.md` changed too.** Its gap about a swizzle write into a `const` struct's vector or matrix named `object_quals`. The write is now an error of the C compiler, where it was a warning, because the held address keeps its `const`.
- **Generated C differs from before in two kinds of program,** each of which had a warning of the C compiler: a swizzle write into a vector member of a `volatile` object held its address without `volatile`, and type arguments inferred from a part of a const object left out the `const`. Every existing program's is unchanged.
- **`List<typeof(c.n)>` is a `List<const int>`,** as `typeof` is C's, so its `push` is now spec 8.4's error, as for a `const` variable. It compiled without a warning before. `typeof_unqual` names the plain type. Pending the user's review.
- **A field of an anonymous member declared `const`** still leaves that `const` out, as before, recorded as a gap in `const-methods.md`.
- **Pending the user's review,** as the plan's open questions: a plain pointer conversion that drops `const` stays the C compiler's warning; hovers show C's exact type; a C function's type shows adjusted parameters.
- **`TypeTable::make` sets an array's `quals`,** not `array_of` as the plan says. The rule "an array's `quals` are its element's" must hold for every array type, and `substitute` makes one without `array_of`: `T[3]` with `T = const int` had no `const` of its own, which gave a false error for two equal types in a `?:` and lost an error of spec 8.4 (audit round 1). `make` is the one place every type passes, so no array can break the rule. Its readers are `modifiable`, `is_const_object`, `held_params`, `compatible` and `pointer_branches_type`.
- **A generic body that writes a `T`** gets spec 8.4's error where `T` is inferred from a part of a const object through `Slice<T>` or `T *`: `sum<T>(Slice<T> s)` with `T t = 0; t += s[i];`, called with `c.ends` or a `constexpr` array. The C compiler warned at that call before; `Slice<const T>` is the parameter that takes both. With the bound `ops::Float` it is spec 8.7's error too, as `const float` does not satisfy it.
- **`b ? G : H` with a const and a plain array of arrays** has C23's type now, where Cove reported incompatible types; clang 20 warns. A gap in `const-methods.md`.
