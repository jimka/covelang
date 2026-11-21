---
depends-on: [generic-bounds]
---

# Generics, Part 2C: Impls on Built-in and Pointer Types, and C-Struct Trait Impls — Implementation Plan

## Overview

This plan builds on part 1 ([plans/generics.md](plans/generics.md)), plan A ([plans/generic-impls.md](plans/generic-impls.md)) and plan B ([plans/generic-bounds.md](plans/generic-bounds.md)) as if all three were merged. It is the last of the three part 2 plans. It lets an impl attach to a built-in arithmetic type or to a pointer type, so those types can have methods and satisfy user traits:

```cove
impl int { int squared() { return *self * *self; } }
impl size_t { size_t doubled() { return *self * 2; } }          // the type size_t names
impl char * { size_t len() { return strlen(*self); } }

trait Hash { size_t hash(); }
impl Hash for const char * { size_t hash() { … } }              // in any module

int n = 6;    n.squared();          // main__int__squared(&n)
char *s = …;  s.len();              // main__char_ptr__len(&s)
size_t h = box::hash_sum<const char *>(names, 2);                // a bound met by the pointer impl
```

Plan A already gives types without a tag symbol of their own a symbol in `ImplTable::type_symbols`, and builds an impl head's type with `impl_head_type`. Plan B already finds trait impls through those symbols. This plan adds the impl heads, the rule for which types are allowed, and member lookup on built-in and pointer receivers. That lookup includes the rule that an impl on a pointer type wins over auto-deref. It also relaxes the orphan rule for every type that belongs to no module: any module may implement a trait for a C struct, a built-in type or a pointer type, with at most one impl per trait and type in the program. `std::ops` traits are allowed on C structs (`impl ops::Eq for div_t`), but not on arithmetic or pointer types, whose operators C defines. The spec gets section 3.8 and changes 3.5 and 3.7.

**Size budget (hard).** About 53 lines of code in `src/`, about 87 with this repo's doc comments and blank lines (per-file estimate in [Addendum: Size estimate](#addendum-size-estimate)). Limits for `git diff --shortstat <plan B merge> -- src/`: **at most 115 insertions and at most 105 lines of net growth.**

Line numbers below are those of `main` at 839144d. Earlier plans move many of them, so find each symbol by its name; symbols from earlier plans are named "(A)" or "(B)".

---

## Decisions

### Made by the user

- **Impls on built-in types are allowed** (2026-11-21).
- **Impls on pointer types are included** (2026-11-21), such as `impl Hash for const char *` and `impl char *`. An impl on the pointer type wins over auto-deref, which would otherwise reach the pointee first.
- **Any module may implement a trait for a C struct** (2026-11-21), `std::ops` traits included, with a whole-program check that a C struct has at most one impl of a given trait. This replaces the rule of 2026-11-17 that such an impl lives in the trait's module (spec 3.7).
- **Built-in and pointer types get the same rule** (2026-11-21): any module may implement a trait for one, with at most one impl per trait and type in the program. An impl of a `std::ops` trait for an arithmetic or pointer type stays an error, since C defines those operators (I2).
- **Part 2 is split into three plans with their own budgets** (2026-11-21).

### Defaults this plan proposes

1. **Allowed types:** an unqualified built-in arithmetic type (`bool`, the `char` types, the integer types, `float`, `double`, `long double`), or an unqualified pointer type that `impl_head_type` (A) can build: a pointer to any qualified built-in type including `void`, to a struct or instance, or to another such pointer. Pointers to functions, arrays, enums, `_BitInt` and `_Complex` are left out.
2. **How they are named:** keywords and declarators as in a type name (`impl unsigned long`, `impl const char *`, `impl char **`, `impl FILE *`), or a C or Cove typedef that names an allowed type (`impl size_t`, `impl Index` with `typedef int Index;`).
3. **The receiver must have the impl's type exactly, apart from its own top-level qualifiers.** `impl const char *` does not apply to a `char *`, since `.` does not convert.
4. **Static functions of these impls are called only as `Self::f()`** inside their impls, as for a C struct named only by its tag (spec 3.7).
5. **The C names of trait impl functions keep today's form,** `<impl module>__<T>__<path of Tr>__m`, with `T` as the impl writes it for a C struct and as `mangled_type` (A) gives it for a built-in or pointer type. The impl may now be in any module, but each type has at most one impl of each trait in the program, so the name stays unique.

---

## Architecture Decisions

### These types reuse plan A's type symbols

An impl on `int` or `const char *` gets the symbol `type_symbol` (A) makes in `ImplTable::type_symbols`, keyed by `mangled_type`, with `Symbol::type` set. This is the C-struct precedent of spec 3.7 that plan A followed for impls on one instance. `Symbol::is_c_struct()` is true for such a symbol (a tag with no module), which is what `name_text`, the temporary receiver and `impl_type_spelling` need: no `struct` keyword. Impl lookup, scope, uniqueness, conformance through `impl_target_type` (A) and bound satisfaction through `find_type_trait_impl` (B) work on the symbol unchanged.

### A trait impl for a type with no module may live in any module

`check_orphan_rule` ([collect_impls.cpp:92](src/sema/collect_impls.cpp#L92)) accepts every module for a C struct (a symbol of `ImplTable::c_structs`) and for a built-in or pointer type (a `type_symbols` entry that is not an instance). Instances keep plan A's rule. The whole-program check the user asked for already exists: `implements_already` ([collect_impls.cpp:109](src/sema/collect_impls.cpp#L109)) looks the trait up among every impl of the type's one symbol. `c_struct_symbol` shares that symbol however the impls spell the struct, and `type_symbol` (A) keys it by `mangled_type`, so `impl Show for size_t` and `impl Show for unsigned long` meet. A second impl in any module reports today's "already implements" error, and the C names stay unique. Plan B's operators on structs then reach C structs too, since a C struct is a tag with that symbol.

### An impl on a pointer level wins over going deeper

For a call `x.m(…)`, member lookup now visits the receiver's pointer levels from the outside in, before auto-deref goes past them. The shallowest level whose type has an impl in scope that defines `m` decides, and today's lookup applies only at the last, non-pointer level. Receivers follow the depth: `&x` at depth 0, the pointer itself at depth 1, `*x` at depth 2, as auto-deref already prints (spec 4.1 rule 4).[^precedence]

| Receiver `x` | Impls in scope | `x.m()` calls | `self` gets |
|---|---|---|---|
| `char *s` | `impl char *` defines `m` | the `char *` impl | `&s` |
| `char *s` | `impl char *` lacks `m`; `impl char` defines it | the `char` impl | `s` |
| `char **pp` | `impl char *` defines `m` | the `char *` impl | `pp` |
| `Point *p` | `impl Point *` and `impl Point` both define `m` | the `Point *` impl | `&p` |
| `Point *p` | only `impl Point` defines `m` | the `Point` impl, as today | `p` |
| `const char *c` | only `impl char *` | not found (default 3) | — |

Only calls look at pointer levels. A field access `x.f` without a call keeps today's lookup, so an impl on `Point *` never changes what `p.x` means.

---

## Public API

### Language (spec 3.8)

```cove
impl int { … }                  impl unsigned long { … }        impl size_t { … }
impl char * { … }               impl const char * { … }         impl Show for double { … }   // in Show's module
```

### AST and checker

```cpp
// ast.h
struct ImplDecl {                 // existing
    /** The target of an impl on a built-in or pointer type written as a type name (`int`, `const char *`), else null (spec 3.8). */
    Type *type = nullptr;
};

// check_internal.h: find_member learns whether its member is called
MemberLookup find_member(Expr *member, bool called);
```

---

## Ordered Implementation Steps

`make` (clang-tidy as an error gate) must pass after steps 3 and 5.

1. **Impl heads** in [src/parse/ast.h](src/parse/ast.h) and [src/parse/parse_decl.cpp](src/parse/parse_decl.cpp): add `ImplDecl::type`. In `parse_impl_type` (A), before the name path: at a keyword other than `struct` that `at_type_name_start(0)` accepts, `impl.type = parse_type_name(false)`. At an identifier whose path is followed by `*` (`at("*", path_length(0))`), `impl.type = parse_type_name(true)`. Check: `impl unsigned long { … }`, `impl const char * { … }`, `impl FILE * { … }` and `impl Show for int { … }` parse.

2. **Collection** in [src/sema/collect_impls.cpp](src/sema/collect_impls.cpp):
   - A helper `allowed_type(const SemType *t)`: `t != nullptr && t->quals == 0`, and `t` is a `Builtin` that `is_arithmetic`, or a `Pointer`.
   - `resolve_impl_struct` ([collect_impls.cpp:39](src/sema/collect_impls.cpp#L39)) first handles `impl.type`: `t = impl_head_type(module, *impl.type, program.types)` (A); an allowed `t` gets `type_symbol(program, t)` (A), anything else reports I1. For a name path that names no struct, before the "is not a struct" error, `impl_head_type(module, path, program.types)` that is allowed also gets `type_symbol`. This covers `impl size_t` and a Cove typedef of a built-in.
   - `collect_impl` ([collect_impls.cpp:193](src/sema/collect_impls.cpp#L193)): a trait whose `operator_trait_name` (B) is not empty, on a symbol whose `type` is a `Builtin` or a `Pointer`, reports I2 and skips the impl.
   - `check_orphan_rule` ([collect_impls.cpp:92](src/sema/collect_impls.cpp#L92)) returns true for a symbol with no module that is not an instance (`type.is_c_struct() && (type.type == nullptr || type.type->kind != SemKind::Tag)`). Remove the message's C-struct wording, which nothing reaches any more.

   Check: `tests/diagnostics/builtin_impls` (step 7) passes once written.

3. **Lowering** in [src/sema/check_type.cpp](src/sema/check_type.cpp): `lower_named`'s `Tag` case returns `path.sym->type` when it is set, so `Self` in `impl int` is `int`. Check: `make`.

4. **Member lookup** in [src/sema/check_expr.cpp](src/sema/check_expr.cpp), [src/sema/check_impl.cpp](src/sema/check_impl.cpp) and [src/sema/check_internal.h](src/sema/check_internal.h):
   - `find_member` ([check_expr.cpp:419](src/sema/check_expr.cpp#L419)) takes `bool called`; `member_call_type` passes `true`, `member_type` `false`.
   - When `called` and the operator is `.`, before `member_target`: walk `t = object`, `k = 0`, while `t` is a pointer. At each level, `owner = impl_type_symbol(_impls, t)` (A); when `owner` is set and `lookup_impl_member(*owner, name)` is `Method` or `Ambiguous`, set `member->auto_derefs = k`, report it with `report_member_lookup`, and return it. Otherwise `t = t->base`, `k++`.
   - After `member_target`, a non-record `Builtin` target with an `impl_type_symbol` returns `lookup_impl_member(*owner, name)` after `report_member_lookup`, before the existing "needs a struct or union" error.
   - `receiver_kind` already gives `Address` or `Temporary` at depth 0 and `Pointer` beyond. `method_call_type`'s hint for a static function uses the `Self::` form also when `function.impl->type->type != nullptr`.

5. **Run test** `tests/run/builtin_impls/` with `main.cove`, `hash.cove`, `box.cove` and `expected.txt`, as [Run test](#run-test-testsrunbuiltin_impls) describes. Check: `make`; `make test` passes it under `-pedantic-errors -Werror`.

6. **Project test** `tests/project/test_builtin_impls.sh`, as [Verification](#verification) describes. Check: `make test`.

7. **Diagnostics test** `tests/diagnostics/builtin_impls/` (collection), as [Errors](#errors) describes. Check: `make test`.

8. **Documents**: spec, tour, CLAUDE.md and NOTES.md, as [Documentation Impact](#documentation-impact) lists. Check: every `(spec 3.8)` in `src/` names that section.

9. **Budget check**: `git diff --shortstat <plan B merge> -- src/` within the limits of the Overview.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/sema/collect_impls.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_impl.cpp` |
| Create | `tests/run/builtin_impls/{main.cove,hash.cove,box.cove,expected.txt}` |
| Create | `tests/diagnostics/builtin_impls/{main.cove,show.cove,expected.txt}` |
| Create | `tests/project/test_builtin_impls.sh` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |
| Modify | `docs/rationale.md` (only after plans/documentation-set.md) |

---

## Expected Behaviour

All of this is testable with `make test`; none needs manual verification.

### Impl heads

| Head | Result |
|---|---|
| `impl int`, `impl unsigned long long`, `impl bool`, `impl double` | allowed |
| `impl size_t`, and `impl Index` with `typedef int Index;` | allowed: the types they name (`unsigned long` on LP64, `int`) |
| `impl char *`, `impl const char *`, `impl void *`, `impl char **`, `impl FILE *`, `impl Point *` | allowed |
| `impl const int`, `impl char *const`, `impl void`, `impl int (*)(int)`, `impl _BitInt(8)` | I1 |
| `impl ops::Ord for int`, `impl ops::Eq for const char *`, in any module | I2 |
| `impl Show for int` in a module other than `Show`'s | allowed |
| `impl Show for size_t` in one module and `impl Show for unsigned long` in another | the existing "already implements" error (LP64) |
| `impl size_t { int f() … }` and `impl unsigned long { int f() … }` | the existing "already has a function named 'f'" error |

### C names

| Declaration | C name |
|---|---|
| `int squared()` in `impl int`, module `main` | `main__int__squared` |
| `size_t doubled()` in `impl size_t`, module `main` (LP64) | `main__unsigned_long__doubled` |
| `size_t len()` in `impl char *`, module `main` | `main__char_ptr__len` |
| `size_t hash()` in `impl Hash for const char *`, module `box` | `box__const_char_ptr__hash__Hash__hash` |

`Self` prints as plan A's `c_type_spelling`: `int`, `unsigned long`, `typeof(char *)`. So `len`'s head is `size_t main__char_ptr__len(typeof(char *) *self)`.

### Calls

With `impl int { int squared() }`, `impl char * { size_t len() }` and `impl char { bool is_digit() }` in module `main`:

| Call | Lowers to |
|---|---|
| `n.squared()` with `int n` | `main__int__squared(&n)` |
| `(2 + 3).squared()` | `main__int__squared((int[1]){ 2 + 3 })` |
| `s.len()` with `char *s` | `main__char_ptr__len(&s)` |
| `s.is_digit()` | `main__char__is_digit(s)` |
| `(s + 1).is_digit()` | `main__char__is_digit((s + 1))` |
| `pp.len()` with `char **pp` | `main__char_ptr__len(pp)` |

### Run test (`tests/run/builtin_impls`)

The modules:

- `hash.cove` imports `stddef.h` and defines `trait Hash { size_t hash(); }` and `impl Hash for int` (returns the value).
- `box.cove` imports `hash` and `stddef.h`, and defines `size_t hash_sum<T: hash::Hash>(T *items, size_t n)`, which adds `items[i].hash()` for each item. It also defines `impl hash::Hash for const char *` (djb2: `h = 5381`, then `h = h * 33 + c` for each byte), a pointer type's trait impl outside the trait's module.
- `main.cove` imports `box`, `hash`, `std::ops`, `stdio.h`, `stddef.h`, `stdlib.h` and `string.h`. It defines five impls: `impl int { int squared() }`, `impl size_t { size_t doubled() }`, `impl char * { size_t len() }` (calls `strlen`), `impl char { bool is_digit() }`, and `impl ops::Eq for div_t`, which compares `quot` and `rem`. The last is a C struct's trait impl outside the trait's module.

| # | Case | Prints |
|---|---|---|
| 1 | `n.squared()` with `n = 6`, then `(2 + 3).squared()` | `36 25` |
| 2 | `z.doubled()` with `size_t z = 21` | `42` |
| 3 | `char *s = "a1b";`, then `s.len()` | `3` |
| 4 | `s.is_digit()`, then `(s + 1).is_digit()` | `0 1` |
| 5 | `char **pp = &s;`, then `pp.len()` | `3` |
| 6 | `box::hash_sum<int>` of `{1, 2, 3}`, then `box::hash_sum<const char *>` of `{"a", "b"}` | `6 355341` |
| 7 | `div_t a = div(7, 2);`, `div_t b = div(9, 2);`, then `a == b` and `a == div(7, 2)` | `0 1` |

### Errors

| ID | Where | Message (test text in bold) |
|---|---|---|
| I1 | collection | **impl blocks attach to structs, to unqualified built-in arithmetic types such as 'int', and to unqualified pointer types such as 'const char *' (spec 3.8)** |
| I2 | collection | **'int' takes no impl of 'Ord' from std::ops: C defines its operators (spec 3.8, 8.8)** |

`tests/diagnostics/builtin_impls` has one line each for the I1 and I2 heads of the Impl heads table, and the `size_t` / `unsigned long` redefinition. It also has two `impl Show for div_t` blocks in the test's module, with `trait Show` declared in a second file, `show.cove`, so neither impl is in the trait's module. Both pass the orphan rule; the second reports today's **'div_t' already implements trait 'Show'**. The same file's `impl Show for int` reports nothing, and `impl Show for size_t` beside it reports **'unsigned long' already implements trait 'Show'** (LP64).

---

## Verification

- `make` builds with clang-tidy as an error gate, after steps 3 and 5.
- `make test`: every earlier test still passes, plus the three new ones.
- With gcc 13 and clang 18: `cove run tests/run/builtin_impls/main.cove --cc gcc` and `--cc clang`, each with `--cflag -pedantic-errors --cflag -Werror`, print `expected.txt`.
- `tests/project/test_builtin_impls.sh` writes the run test's modules, runs `prints … "$COVE" run`, and checks `build/debug/c/main.c` with `grep -q`. Adjust spacing to what the printer prints, keeping the names. It looks for:
  - `main__int__squared(int *self)`, `main__unsigned_long__doubled(unsigned long *self)` and `main__char_ptr__len(typeof(char *) *self)`;
  - `(int[1]){ 2 + 3 }`, `main__char_ptr__len(&s)`, `main__char__is_digit(s)` and `main__char_ptr__len(pp)`;
  - `main__div_t__std__ops__Eq__equals(&a, &b)` and `main__div_t__std__ops__Eq__equals(&a, (div_t[1]){ div(7, 2) })`;
  - `box__const_char_ptr__hash__Hash__hash(` (from the copy `hash_sum<const char *>`).
- Budget: `git diff --shortstat <plan B merge> -- src/` within 115 insertions and 105 net.

---

## Documentation Impact

- **[docs/spec.md](docs/spec.md):**
  - 3.4 step 1 and 4.1 rule 3: a method call first looks at the receiver's pointer levels, outermost first (3.8).
  - 3.5: "A C struct, built-in or pointer type belongs to no module, so any module may implement a trait for one; each has at most one impl of a trait in the whole program (3.3, 3.7, 3.8)."
  - 3.7: the bullet "A C struct belongs to no module, so `impl Tr for T` must be in the module that declares `Tr`" becomes: "Any module may hold `impl Tr for T`, `std::ops` traits included; a C struct has at most one impl of each trait in the whole program (3.3)." The symbol-name bullet keeps its form and drops "in the module that declares `Tr`" from its example.
  - 3.6: a row for `m` in `impl T`, `T` a built-in or pointer type: `<impl module>__<T's C-name form>__m`, with `unsigned_long` and `const_char_ptr` as examples.
  - New **3.8, Impls on built-in and pointer types**: the allowed types and how they are named (defaults 1 and 2, the Impl heads table); `Self` is the type and `self` a pointer to it; calls (the Calls table); the pointer-level rule and its table; exact types (default 3); static functions only as `Self::f()`; trait impls in any module, at most one per trait and type, and none of a `std::ops` trait (I2); C names.
- **[docs/tour.md](docs/tour.md):** §4 gets a subsection "Methods on built-in and pointer types", with `impl int` and `impl Hash for const char *`, from `tests/run/builtin_impls/`.
- **[CLAUDE.md](CLAUDE.md):** architecture item 2 (`ImplDecl::type`); item 3 (built-in and pointer types in `type_symbols`, the orphan rule for types with no module, I2); item 4 (the pointer-level lookup in `find_member`). In "Decisions already made", the bullet on trait impls becomes: "Impls may attach to C structs and `compose` may take one (user decision, 2026-11-13); any module may implement a trait for a C struct, a built-in type or a pointer type, with at most one impl per trait and type program-wide, and `std::ops` traits only for C structs, since C defines the operators of arithmetic and pointer types (user decisions, 2026-11-21, replacing 2026-11-17's trait-module rule); the functions are named `<impl module>__<T>__m`, `T` as the impl writes it for a C struct (spec 3.7, 3.8)." A new bullet covers impls on built-in and pointer types, with the user's other decisions and the accepted defaults. Remove plan B's known gap that a C struct cannot implement an operator trait. Known gaps to add: a method of such an impl called on a `const` receiver passes a `const` pointer as `self`, which the C compiler reports (spec 9, const self); `Tr::m(p)` needs `p` to point to a struct, so such a type's trait method is called as `x.m()`.
- **[NOTES.md](NOTES.md):** a feature-table row; "What is left" drops part 2; the section "C structs in impls and compose (decided 2026-11-13 and 2026-11-17)" records the relaxed orphan rule of 2026-11-21.
- **After plans/documentation-set.md:** part 1's `## Generics` section in `docs/rationale.md` gains one sentence on impls on built-in and pointer types, so `int` and `const char *` meet user bounds.

---

## Potential Challenges

- **`Symbol::is_c_struct()` is true for these symbols and for plan A's instances.** The sites that branch on it print no `struct` keyword, which is right. The orphan rule must tell an instance (`type` a `Tag`) from a built-in or pointer type.
- **`tag_for_symbol` on such a symbol** would make a bogus tag. `lower_named` tests `type` first, and `impl_target_type` (A) returns `type`.
- **The pointer walk must not run for field accesses**, or `p.x` with an impl on `Point *` defining `x` would stop finding the field.

---

## Critical Files

- [plans/generic-impls.md](plans/generic-impls.md): `type_symbols`, `type_symbol`, `impl_head_type`, `impl_target_type`, `parse_impl_type`.
- [plans/generic-bounds.md](plans/generic-bounds.md): `find_type_trait_impl`, `bound_callee`.
- [src/sema/collect_impls.cpp](src/sema/collect_impls.cpp): `resolve_impl_struct`, `check_orphan_rule`, `implements_already`, `c_struct_symbol`.
- [src/sema/check_expr.cpp](src/sema/check_expr.cpp): `find_member`, `member_target`.
- [src/sema/check_impl.cpp](src/sema/check_impl.cpp): `receiver_kind`, `member_call_type`, `method_call_type`.
- [docs/spec.md](docs/spec.md) sections 3.4 to 3.7 and 4.1.

---

## Non-Goals

- **Impls on function pointers, arrays and enums:** `impl_head_type` cannot build function types, an array cannot be a receiver, and an enum's impls would make `.` on an integer constant ambiguous.
- **`T::f()` for these types outside their impls** (`int::zero()` does not parse): default 4.
- **Conversions at the receiver** (`impl const char *` for a `char *`): default 3.

---

## Addendum: Size estimate

| File | Code | Total | What |
|---|---|---|---|
| `src/parse/ast.h`, `parse_decl.cpp` | 9 | 14 | `ImplDecl::type`, impl heads |
| `src/sema/collect_impls.cpp` | 22 | 36 | allowed types, symbols, orphan rule for types with no module, I2 |
| `src/sema/check_internal.h`, `check_type.cpp` | 2 | 3 | `find_member`'s parameter, `Self` |
| `src/sema/check_expr.cpp`, `check_impl.cpp` | 20 | 34 | pointer levels, built-in targets, hint |
| **Total** | **~53** | **~87** | |

---

## Notes

[^precedence]: Auto-deref strips every pointer level before looking for a member (spec 4.1), so without a rule an impl on `char *` could never be reached through `s.len()`: lookup would start at `char`. Checking each level from the outside in makes the most specific impl win: the receiver's own type first. Field lookup is unchanged, because pointers have no fields. The cost is one loop in `find_member`. The alternative, a separate method-call syntax for pointer impls, would split what `.` means.

---

## Implementation Notes

- **Size budget (user decision, 2026-11-21).** After every behaviour-preserving cut (one check for both kinds of impl head, a shorter I2 check and orphan rule, shorter loop tests), `src/` measured **142 inserted and 91 net** lines (`git diff --shortstat 30a6aa0 -- src/`: 9 files changed, 142 insertions, 51 deletions), against the plan's 115 and 105. The user raised the limits to that size, keeping the static-function hint and the strict `allowed_type`. The overrun has four causes:
  - *Lookup by type (about 12 lines).* The plan calls `lookup_impl_member(*owner, name)` with a symbol, but it took a `TagInfo`. `Checker::lookup_tag_impls` became `lookup_type_impls(const SemType *)`, and `lookup_impl_member` takes a type, so a struct, an instance, a built-in and a pointer type share one lookup through `impl_type_symbol`.
  - *Null and empty values the new symbols reach (about 9 lines),* each in code the plan did not name: `resolve_impl` read every symbol with a `type` as an instance and looked up its empty path (one line in `src/sema/resolve.cpp`, a file the plan does not list); `check_impls` dereferenced `impl_target_type(impl)->tag`; `impl_function_c_name` read the last segment of an empty `target`; `method_call_type` made `tag_type(*owner)` of a null owner; and clang-analyzer reported a division by zero in `add_specifier` along the new path through `parse_type_name` (a false positive, guarded by `weight == 0 ||`).
  - *A static function for a built-in receiver (about 5 lines).* `lookup_impl_member` finds methods only, so the plan's `Self::f()` hint in `method_call_type` was unreachable; a built-in target falls back to a static function, as `lookup_unpromoted` does for a struct.
  - *A strict `allowed_type` (about 6 lines over the plan's helper).* Step 2's helper accepts any pointer, but default 1 leaves out pointers to functions, arrays, enums, `_BitInt` and `_Complex`, and a C typedef of a function pointer reaches the helper as a pointer. It walks to the final pointee and accepts a built-in arithmetic type, `void` or a struct.
- **I1 is reported at `impl`,** not at the type: a derived type's location is its declarator's `*`, which reads oddly for `impl char *const`.
- **The static-function hint** drops "or through a typedef" for any symbol with a `type`, instances included, since neither a built-in type nor an instance is reached through a typedef (plan A's known gap).
- **A static function of an impl on a pointer type is not found through `.`:** the pointer walk looks for methods, as the plan says, so `s.make()` reports "'.make' needs a struct or union" rather than the hint. Recorded as a known gap in CLAUDE.md.
- **Existing tests changed by the new rules:** `tests/errors/c_struct_orphan_rule` is removed, since a C struct's trait impl may now be in any module; `tests/errors/impl_typedef_not_struct` uses `typedef struct P *const PP;`, since a plain pointer typedef is now an impl head; `tests/diagnostics/c_struct_impl_targets` loses the `cint` and `cpair_ptr` errors, and `impl Cpp` (`struct cpair *`) now reports "'struct cpair *' already has a function named 'f'" against `impl cpair_ptr`.
- **Messages and printed forms:** the orphan rule's message lost its C-struct wording, which nothing reaches; collection runs `main` before `show`, so the diagnostics test's "'unsigned long' already implements trait 'Show'" is reported at `show.cove:4` with the note at `main.cove:19`; a temporary receiver keeps the parentheses written, `main__int__squared((int[1]){ (2 + 3) })`, which the project test and spec 3.8 show.
- **Audit round 1 fixes.** Each restores one rule:
  - *A trait is named by a name path.* `parse_impl` accepted `for` after a head read as a type name, so `impl int for Show { … }` became an inherent impl of `int` with no diagnostic. It now takes `for` only when `ImplDecl::type` is null; `for` is then left for "expected '{' to open the impl block" (`tests/errors/impl_type_for`). Reader: `parse_impl` alone.
  - *An impl head is written as in a type name* (default 2), including a pointer to a C struct named by its tag or to an instance: `impl struct tm *` and `impl Stack<int> *` failed to parse, because step 1 tested only `name *`. `parse_impl_type` now skips an optional `struct`, the name path and a type-argument list (`angle_list_end`) before testing for `*`; heads without a `*` read as before. Readers: `parse_impl_type` alone; `impl_head_type` already built both types.
  - *Each lookup of an impl's name reports at most once.* `resolve_impl_struct` had moved the name-path `impl_head_type` call ahead of the struct lookup, so `impl m::Nope` reported "module 'm' has no declaration named 'Nope'" twice. The call is back where the plan put it, after the struct lookup and only when that found a Cove declaration (round 2 below adds C typedefs). Round 1 also dropped the `named_head_type` change in `src/sema/lookup.cpp`; round 2 restored it.
  - *Every collection error has a location:* `impl<T> int` reported "'int' is not generic …" at the empty `target`; it is reported at `impl` for a type-name head.
  - *Tests the plan's Expected Behaviour implies:* the run test now covers an impl on `Point *` winning over `impl Point`, a field access that a pointer impl does not take over, a temporary receiver of a pointer impl and a `Self::zero()` call; `tests/diagnostics/builtin_impl_calls` covers the allowed heads (`bool`, `double`, `unsigned long long`, a Cove typedef of `int`, `void *`, `char **`, `char *`, `FILE *`, `Point *`, `struct tm *`, `Box<int> *`), a `const char *` receiver with only `impl char *`, and the static-function hint. The tests are a separate diagnostics directory because body errors are reported only after collection succeeds.
  - The fixes brought `src/` to 148 inserted and 96 net lines.
- **Audit round 2 fixes.** Both repair round 1's fixes:
  - *A pointer to an instance is a use of the instance:* `impl Box<double> *`, the only use of `Box<double>`, printed `Self` from the type symbol's `c_name` without registering the instance, so the types header never defined it and the C compiler failed; and its arguments were never checked against `Box`'s bounds. `name_text` now registers the struct instances in a type symbol's type (`Instances::note_struct_types`), and `check_impls` checks the bounds of the instance behind any pointer levels of the impl's type, at `impl` for a type-name head. Readers: the types header's instance registry, which every other use already fills the same way, and `check_bounds`, unchanged. The run test's `Box<double>` is named only by its pointer impl, and `tests/diagnostics/builtin_impl_calls` has a bound violation behind a pointer.
  - *A C typedef of an allowed type is an impl head, qualified or not* (default 2, spec 2.5): round 1's placement tried the head type only for unqualified C typedefs, so `impl hash::size_t` reported "module 'hash' has no declaration named 'size_t'". `resolve_impl_struct` now asks `c_typedef_type` before the reporting `lookup_module_level` and skips that lookup when a C typedef answers, as `c_typedef_struct` already does for a C struct; and `named_head_type` looks a name up only when no C typedef answered, which also mends plan A's `impl Box<show::div_t>` ("module 'show' has no declaration named 'div_t'"). Readers: the "is not a struct" error, which now tests the C typedef's type instead of the visible-typedef set (the two agree, since `c_typedef_type` is that set less names a Cove declaration hides, and those have `sym`). The run test has `impl hash::size_t`.
  - The fixes brought `src/` to 167 inserted and 110 net lines, 25 inserted lines past the raised limit: about 15 for the pointer-to-instance and `struct tag *` heads of round 1 and their round 2 repairs, the rest for the qualified C typedef heads.
- **User decisions after round 2 (2026-11-21).**
  - *Keep the `impl struct tm *` and `impl Stack<int> *` heads* (option A, of A or dropping them for a typedef), and the size they bring: 167 inserted and 110 net at round 2 is approved, with whatever these two decisions add.
  - *A Cove typedef of a module's C typedef names that typedef's type* (plan A's code, fixed here at the user's request): `typedef hash::size_t Size; impl Size` reported "module 'hash' has no declaration named 'size_t'" twice, from `typedef_target`, which skipped the reporting lookup only for a C typedef of a struct. It now skips it for any C typedef `m::name` reaches (`c_typedef_type` in place of `c_typedef_struct`), since such a name is no Cove declaration either way; `c_struct_behind` follows a struct typedef as before, and `impl_head_type` any other. Readers: `chain_end`, through `struct_behind` and `c_struct_behind`, which end at the typedef and find no struct, as they did for a C typedef of a struct before it was followed. The run test has `impl Size` beside `impl hash::size_t`, written first, and failed with the two reports.
  - **Final size:** **170 inserted and 111 net** lines (`git diff --shortstat 30a6aa0 -- src/`: 10 files changed, 170 insertions, 59 deletions). Audit round 3 found nothing blocking.
