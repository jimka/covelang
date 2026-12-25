# Lost Const Error — Implementation Plan

## Overview

A pointer that loses `const` in a plain conversion, such as `int *p = &c.x;` with a `const P c`, or `helper(w)` with a `const P *w` and a parameter `P *`, is only a warning of the C compiler today. This plan makes it an error of Cove, at the value. A cast stays the way to do it on purpose.

The rule goes in `Checker::check_conversion` ([check_expr.cpp:471](../src/sema/check_expr.cpp#L471)), which every conversion as if by assignment already passes. Two small changes go with it: `[[exact]]` arguments pass through that function too, and a trait call does not report one receiver twice.

**Budget: at most 30 added lines in `src/`, comments and blank lines included, and at least 10 removed.** The prototype has 25 added and 13 removed.

The plan needs the types that `const-in-derived-types` gives ([its plan](implemented/const-in-derived-types.md)), which `main` has since 2026-12-25; it is stacked on `feature/cheap-build-identity`, whose first commit records the user's decision.

---

## Architecture Decisions

**Decided by the user (2026-12-25):** Cove itself reports a plain pointer conversion that drops `const`. Everything else below is a plan choice, open to change.

### One rule, in `check_conversion`

A pointer converts, as if by assignment, only to a pointer whose pointee has all the qualifiers of its own pointee (C23 6.5.17.2). The check stands beside the rule for pointers to two instances of one generic ([check_expr.cpp:500](../src/sema/check_expr.cpp#L500)), which is the precedent: also a conversion that C only warns about, reported in the same function with the same message form.

`check_conversion` serves initializers, brace list items, designated fields, arguments of every kind of call, `return`, `=`, `return a, b;` and destructured elements and targets. No caller changes.

### `volatile` and `restrict` follow `const`; `atomic` does not

C has one constraint for all qualifiers, so the check has one too.[^volatile] `atomic` is left out: `atomic int *` to `void *` is valid for clang, and to `int *` it is an incompatible type, which the C compiler reports.

### Only the first pointer level

`const int **` to `int **` and `int **` to `const int **` stay the C compiler's warning. In C they are pointers to incompatible types, not lost qualifiers.[^nested]

### Where Cove cannot tell, the C compiler still warns

`TypeTable::with_quals` leaves a type Cove cannot tell unqualified. The check asks whether adding the value's qualifiers to the target's pointee changes it, so such a pointee, also inside an array, never gives a false error. A pointer to a function takes no qualifier and is left out.

### `[[exact]]` arguments use the same check

`check_exact_argument` ([check_exact.cpp:177](../src/sema/check_exact.cpp#L177)) accepts a value of the parameter's type, and an object pointer for a `void *`, without reaching `check_conversion`. Its two branches become one, which calls `check_conversion`. Without this change `[[exact]] int *p` given a `const int *` would stay a warning.

### A receiver is reported once

`Tr::m(p)` passes `p` as an ordinary argument, so a const `p` for a method that is not const would get spec 3.1's error and the new one. `check_const_receiver` returns whether the receiver is allowed, and `trait_call_type` checks the arguments only then. The error of spec 3.1 stays, as it has the better hint. A `volatile` receiver of a trait call now gets the new error.

### The message

```text
main.cove:22:14: error: cannot convert 'const int *' to 'int *': the conversion discards a qualifier of the type pointed to, which only a cast may do (spec 7.1)
```

It starts as every conversion error does, and `discards` is the word of spec 8.4's error. The two types show which qualifier. An array is shown as the pointer it becomes. An error of Cove ends the build before the C compiler runs, so its warning for the same place is never shown.

### A generic body is judged as written

In a body, `const T *` to `T *` or to `void *` is an error at that line, once, where the C compiler warned in each copy. This holds even if every copy has a `const` argument, since a body is checked once for every type (spec 8.4). `T *` to `void *` stays a need of the argument, as today.

---

## Public API

No export changes. In `src/sema/check_internal.h`, one return type changes from `void`:

```cpp
bool check_const_receiver(uint8_t quals, const Decl &method, const ImplInfo *impl, const Symbol *trait,
                          const Loc &loc);
```

---

## Internal Structure

The check, in `check_conversion` before `if (compatibility == Compatibility::Unknown)`:

```cpp
// `const int *` to `int *`, which the C compiler only warns about. A function takes no qualifier, and with_quals
// leaves a type Cove cannot tell as it is, so neither loses one.
if (is_pointer(to) && is_pointer(from) && to->base->kind != SemKind::Function &&
    _types.with_quals(to->base, from->base->quals & ~QUAL_ATOMIC) != to->base) {
    error(loc, …);
}
```

`from` is already decayed and without its own qualifiers. Equal types are one object, so `!=` compares types.

---

## Ordered Implementation Steps

Write the tests of `## Expected Behaviour` first and see them fail. Steps 1 to 3 must ship together.

1. **`src/sema/check_expr.cpp`.**
    - Add the check above to `check_conversion`, and its rule to the function's comment.
    - In `check_type_parameter_conversion`, the comment at [:425](../src/sema/check_expr.cpp#L425) says that the C compiler reports a qualifier the body itself drops. Say that it is `check_conversion`'s error.
2. **`src/sema/check_exact.cpp`.** Replace the two branches from line 177, `same_type(from, to)` and the `void *` one, by one branch with `||` that calls `check_conversion(param, leaf->sem, leaf->loc)` and returns.
3. **`src/sema/check_impl.cpp`, `src/sema/check_internal.h`.**
    - `check_const_receiver` ([check_impl.cpp:408](../src/sema/check_impl.cpp#L408)) returns `true` where it returns early and `false` after its error. Add `@returns` to its comment.
    - `trait_call_type` ([:770](../src/sema/check_impl.cpp#L770)) calls `check_call_arguments` only if it returned `true`. The two other callers ignore the result, as `self` is no argument there.
4. **Existing tests that change.**
    - `tests/diagnostics/matrix_types/expected.txt`: add the error at `104:24`, for `float<3,4> *drop = c;`, as the file's line 47.
    - `tests/project/test_std_element_access.sh`: `kept` at `writes.cove:44` now stops the build before the C compiler sees the other lines. Move that function to a file of its own, expect Cove's error there from `cove emit`, and replace it in `writes.cove` by a blank line, so the line numbers stay. Rewrite the comment at the top, which calls it a warning.
5. **New tests**, as `## Expected Behaviour` lists.
6. **Documents and decisions**, as `## Documentation Impact` lists.
7. **Run `## Verification`.**

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/check_expr.cpp`, `src/sema/check_exact.cpp`, `src/sema/check_impl.cpp`, `src/sema/check_internal.h` |
| Create | `tests/diagnostics/lost_qualifiers/main.cove`, `tests/diagnostics/lost_qualifiers/expected.txt` |
| Create | `tests/run/kept_qualifiers/main.cove`, `tests/run/kept_qualifiers/expected.txt` |
| Modify | `tests/diagnostics/matrix_types/expected.txt`, `tests/project/test_std_element_access.sh` |
| Modify | `docs/spec/7-1-supported-c.md`, `docs/spec/7-13-exact-parameters.md`, `docs/spec/8-generics.md`, `docs/from-c.md`, `ARCHITECTURE.md` |
| Modify | `.agents/ssot/conversions.md`, `.agents/ssot/const-methods.md`, `.agents/ssot/element-access.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

All of it is testable. The names are:

```cove
struct P { int x; int a[3]; }
struct H { P *p; void *v; }
trait Tr { void m(P *o); }
impl Tr for P { void m(P *o) { o.x = self.x; } }
```

`c` is a `const P`, `m` a `P` that is not const, `cp` a `const int *`.

**Errors: `tests/diagnostics/lost_qualifiers`,** one statement per row, each with exactly one error:

| Reached by | Code |
|---|---|
| initializer; in parentheses; `static` | `int *p = &c.x;`, `int *p = (&c.x);`, `static int *p = &si;` with `static const int si` |
| a decayed array; an array of arrays | `int *p = c.a;`, `rows(g)` with `void rows(int (*g)[3])` and `const int g[2][3]` |
| assignment, also to a field | `p = &c.x;`, `h.p = &c;` |
| brace list, designator, array of pointers | `H h = { &c, &c };` (two errors), `H h = { .p = &c };`, `P *ps[2] = { &c, &m };` |
| `return`; a value of `return a, b;` | `int *f(const P *c) { return &c.x; }`, `return &c.x, 1;` in an `(int *, int)` function |
| destructured element; target | `int *q, _ = two(&c);`, `q, k = two(&c);` with `(const int *, int) two(const P *c)` |
| argument: function, function pointer, method, trait call, generic call | `helper(&c)`, `fp(&c)`, `m.m(&c)`, `Tr::m(&m, &c)`, `gen<int>(&m.x, &c.x)` with `void gen<T>(T *a, int *b)` |
| argument of a C function | `free(&c)`, `memset(&c, 0, 1)` |
| `[[exact]]` parameter `void *`; `int *`; a branch of `?:` | `ex(&c.x)`, `exi(&c.x)`, `exi(n > 0 ? &c.x : nullptr)` |
| `?:`, `??`, `?.` | `int *p = n > 0 ? &c.x : &m.x;`, `int *p = mp ?? cp;`, `int *p = q?.link;` with `const int *link` |
| to and from `void *` | `void *v = &c;`, `char *s = cv;` with `const void *cv` |
| `volatile`; one of two qualifiers | `int *p = &vi;`, `const int *p = cvp;` with `const volatile int *cvp` |
| a generic body | `T *b = a;` and `void *v = a;` with `const T *a` |
| a trait call's receiver | `Tr::m(&c, &m)`: only spec 3.1's error; `Tr::m(vp, &m)` with `volatile P *vp`: the new error |

**Valid: `tests/run/kept_qualifiers`** compiles with no warning, and prints a value:

| Code | Why |
|---|---|
| `(int *)&c.x`, `free((void *)cp)` | a cast |
| `look(&m)`, `lookv(&m)`, `lookv(&c)`, `rows(x)` with `const int (*)[3]` and `int x[2][3]` | qualifiers are only added |
| `void *v = &m; int *b = v;`, `const int *d = cv;` | nothing is dropped |
| `int *p = nullptr;`, `int *p = 0;`, `int *p = n > 0 ? &m.x : nullptr;` | null pointers |
| `char *s = "abc";` | a literal's characters are not const in C |
| `int *p = pc;` with `int *const pc`; `int *p = c.q;` with a field `int *q` | the pointer is const, not what it points to |
| `p == &c.x`, `v == &c`, `const int *t = n > 0 ? &c.x : &m.x;` | comparisons, and `?:` with a const target |
| `printf("%p", &c)` with a `...` argument | no parameter type to convert to |
| `strchr("abc", 'b')`, `bsearch(&key, list, 3, sizeof(int), cmp)` | the C function takes a pointer to const |
| `void *v = ap;` with `atomic int *ap` | `atomic` is not judged |
| `int (*f)(const char *, char *const *) = execv;` | a function has no qualifiers |
| `own<const int>(&c.x)` with `void own<T>(T *a) { T *v = a; }` | one type in the copy |

---

## Verification

1. **Size:** `git diff --numstat feature/cheap-build-identity... -- src | awk '{a+=$1; d+=$2} END {print a, d}'` — at most 30 and at least 10.
2. **Targeted checks:** run `make simdutf SIMDUTF_REPO=~/cpp/external_repos/simdutf` first, without which `api/examples` is skipped. Then `make test ONLY='run/* errors/* diagnostics/* docs/* README.md project/* std\ debug simdutf* api/*'`. No `expected.txt` but that of `matrix_types` may change.
3. **Benchmarks:** `cove check --tests` in a copy of `bench/compare` without `math_test.cove`, which needs cglm, has no error. `make test` does not read them.
4. **Generated C is unchanged:** `cove emit` every `tests/{run,errors,diagnostics}/*/main.cove` with the compiler from before and with this one, into two directories, and `diff -r` them with `-x '*.cache'`. Run it twice: a new compiler fills its C header cache on the first run and then writes `names` files the other does not.
5. **`make lint`** after the build.

---

## Documentation Impact

- **`docs/spec/7-1-supported-c.md`, Conversions:** a paragraph beside the one on instances of a generic struct ([line 62](../docs/spec/7-1-supported-c.md)). A pointer converts, as if by assignment, only to a pointer whose pointee has every qualifier of its own, `atomic` apart: `int *p = &c.x;` with a `const P c` is an error at the value, though C compilers only warn; a cast converts it. Say that deeper levels, as `const int **` to `int **`, and a pointee Cove cannot tell are the C compiler's. The sentence "Every other conversion … is the C compiler's to judge" stays true.
- **`docs/spec/7-13-exact-parameters.md`, rules 3 and 4:** rule 3 says that qualifiers below the top level are the C compiler's to check. 7.1's rule now applies to the pointee's, in both rules, and the deeper ones stay the C compiler's.
- **`docs/spec/8-generics.md`, 8.4:** "Conversions through pointers … are left to the C compiler" gets 7.1's rule as an exception, with `const T *` to `void *` as the example.
- **`docs/from-c.md`, the C-patterns table:** a row for `free(p)` with a `const char *p`, which becomes `free((void *)p)`, linking to spec 7.1.
- **`ARCHITECTURE.md`, stage 4:** `check_conversion` also judges a pointee's lost qualifiers, and `[[exact]]` arguments that keep their type reach it.
- **`.agents/ssot/conversions.md`:** the user's decision with its date, this plan's choices as plan choices, the summary line and the first known gap, which names the conversions Cove judges. Add the gaps of `## Non-Goals`.
- **`.agents/ssot/const-methods.md`:** the line on a plain pointer conversion already holds the user's decision to make it an error in a change of its own; say that this plan did, and link the rule. Say in the gap on qualified receivers that `Tr::m(p)` with a `volatile` `p` is Cove's error.
- **`.agents/ssot/element-access.md`:** the known gap ends with "storing the result in a `T *` is only a warning". It is Cove's error now.
- **`.agents/ssot/README.md`:** the Conversions line.
- No change: spec section 9, which does not name this question; the README, the tour, the rationale, `docs/std/` and `docs/api/`.

---

## Potential Challenges

- **The first error hides the C compiler's.** A program that built with a warning no longer builds. That is the decision; the fix is a `const` on the target or a cast.
- **A user's `-Wno-incompatible-pointer-types-discards-qualifiers`** does not silence Cove's error. A cast does.
- **`expected.txt` order:** diagnostics are in the order the checker reports them. Take the new line from the test's output and compare it by hand with `## Expected Behaviour`.

---

## Critical Files

- [src/sema/check_expr.cpp](../src/sema/check_expr.cpp): `check_conversion`, with the precedent `other_instance_pointers`, and `convert_value`.
- [src/sema/check_exact.cpp](../src/sema/check_exact.cpp): `check_exact_argument`.
- [src/sema/check_impl.cpp](../src/sema/check_impl.cpp): `check_const_receiver` and `trait_call_type`.
- [src/sema/types.cpp](../src/sema/types.cpp): `with_quals`, line 556.
- [.agents/ssot/conversions.md](../.agents/ssot/conversions.md) and [tests/CLAUDE.md](../tests/CLAUDE.md).

---

## Non-Goals

The C compiler still warns in each of these cases, at the Cove line:

- **Qualifiers lost below the first pointer level,** as `const int **` to `int **`.
- **A pointee Cove cannot tell,** as a header's `const _Float16 *`.
- **`char *p = __func__;`,** as Cove gives `__func__` no `const`.
- **An argument of a function-like macro** whose expansion passes it to a C function. The C compiler checks the expansion.
- **An argument for a header's transparent union,** which spec 7.1 leaves to the C compiler.

---

## Addendum: What the Prototype Measured

The prototype is this design, without tests and documents. It is compared with the compiler of `5df07f28`.

- **549 programs** (`tests/run`, `tests/errors`, `tests/diagnostics`): one new error, `matrix_types` line 104, and the same generated C, byte for byte. Without the change to trait calls, seven receivers in three tests were reported twice.
- **std with its tests, the simdutf tests and `bench/compare`** without `math_test.cove`: no new error.
- **Targeted tests:** the final prototype passed 730 checks and failed two, `diagnostics/matrix_types` and `project/test_std_element_access`, both as step 4 says. They include std's debug tests and the examples of the API reference. An earlier version, without the final form of step 2, also passed std's release, UBSan, ThreadSanitizer, instruction set and QEMU runs. `make lint` was not run.
- **Compared with clang** on a file with one conversion of nearly every kind above: 30 errors, at exactly the lines where clang warned about lost qualifiers, but for the two nested ones, which stay clang's.

## Notes

[^volatile]: The user decided about `const`. Covering only `const` would take an extra mask and leave
    `volatile int *` to `int *` a warning beside an error for `const`, though C and clang treat them alike.
    Spec 8.4's need for a `T *` also counts every qualifier but `atomic`.

[^nested]: clang warns about both directions in its own words, "discards qualifiers in nested pointer types". An error
    for them would also refuse `strtol(s, &end, 10)` with a `const char *end`, a common C habit that is harmless
    there, and `int **` to `const int *const *`, which is safe.

## Implementation Notes

- **The new check is the `else` of the check of instance pointers.** The plan has two separate checks. A `const Box<char> *` to a `Box<int> *` would then get two errors at one place. It gets the one on the instances, which says more.
- **Three valid rows moved to `tests/diagnostics/lost_qualifiers`:** the two casts and `char *s = "abc";`. `tests/run` compiles with `-Wcast-qual` and `-Wwrite-strings`, which warn there by design. The expected output of the diagnostics test shows that Cove has no error for them.
- **The `...` argument is of a function of the test's own.** `-Wformat-pedantic` in `tests/run` refuses a `const P *` for `%p`.
- **`tests/project/test_std_element_access.sh` builds `writes.cove` without `-Werror`,** which was there only for the conversion that is Cove's error now.
- **Pending the user's review,** as plan choices: `volatile` and `restrict` follow `const`; `free(p)` of a pointer to const is an error; only the first pointer level is judged; a generic body is judged as written; `[[exact]]` arguments follow the rule.
- **A limit found while testing:** where the pointees' types differ too, as `const char **p = s;` with a `const char *s`, Cove's error names the lost qualifier alone, and it ends the build before the C compiler can say that the types are incompatible. It is a known gap in `.agents/ssot/conversions.md`. The error then leaves out the advice to cast, added after the audit (4 lines over the budget), since a cast would hide that mistake.
- **A refused receiver of `Tr::m(p)`** no longer changes `check_const_receiver`, and the call's other arguments are still checked. The plan skipped them all, which lost their errors and the index's facts about them (audit, round 1). `trait_call_type` now checks them against the method's type with `p`'s `const` put on `self`. Invariant: every argument of a call is checked, and the receiver's `const` is judged by spec 3.1 alone. `check_impl.cpp` is the only reader, and `check_internal.h` is unchanged.
- **An operator's result has a value's type** (audit, round 1). Cove kept qualifiers that C drops on `v++`, a cast, `?:` beside `nullptr`, a comma, a `?.` chain and pointer arithmetic, so `typeof` one of them gave a false error. `check_expr` now takes them off in one place, where it stores the type, and makes an array a pointer there (C23 6.3.2.1). Invariant: `Expr::sem` of an operator's result is unqualified and no array. Two places need a chain's own type and read it under the chain: `&p?.x`, and the null test of `??`. This goes beyond the plan, which changed no expression's type. It also makes `(p?.a) ?? &n` with an array member `a` valid, as its left operand is a pointer in C.
- **Compared with clang `-Wall`** on about 25,000 generated conversions, 271 values by 56 target types, and arguments, fields, assignments, destructurings and `typeof` of each value beside them: no Cove error where clang has no warning, and no lost qualifier of clang's missing but those of a header's `const _Float16 *`.
