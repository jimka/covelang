# Arrays as Slices — Implementation Plan

## Overview

`std::slice`'s `Slice<T>` becomes a type the compiler knows, as it knows `Str` for string literals (spec 7.7). Three rules follow from that, and this plan builds them:

- **An array converts to a slice** where a slice is the target, in the places spec 7.7 lists for literals: `total(primes)`, `Slice<int> s = counts;`. Its length is `sizeof (a) / sizeof (a)[0]`, counted by the C compiler.
- **A `Slice<T>` converts to a `Slice<const T>`** in the same places, so `as_const()` is no longer needed at a call.
- **`s[i]` on a slice is `*s.at(i)`**, and `at` checks the index in every build, release included. A bad index prints the index, the length and the Cove line of the call, then aborts. `s.data[i]` stays unchecked.
- **`c ? a : s`**, an array beside a slice, converts the array to the slice, as C23 gives `?:` a common type.

```cove
long total(Slice<const int> s);            // reads s[i]
int counts[] = { 1, 2, 3 };
Slice<int> all = counts;                   // was { counts, sizeof(counts) / sizeof(counts[0]) }
long a = total(counts), b = total(all);    // was total(all.as_const())
```

The work sits in the type checker ([src/sema/check_expr.cpp](../src/sema/check_expr.cpp), [check.cpp](../src/sema/check.cpp), [check_results.cpp](../src/sema/check_results.cpp), [check_compose.cpp](../src/sema/check_compose.cpp), [check_impl.cpp](../src/sema/check_impl.cpp)), the C printer ([src/backend/c_printer.cpp](../src/backend/c_printer.cpp)), the editor index ([src/sema/index.cpp](../src/sema/index.cpp)) and [lib/std/slice.cove](../lib/std/slice.cove), with one new `Expr` field. The spec gets section 7.14. This is the first plan of three: [language-slices-subslicing](language-slices-subslicing.md) adds `x[a:b]`, and [std-slice-apis](std-slice-apis.md) adds slice versions beside std's pointer-and-length APIs.

**Budget (hard): at most 445 added lines in `src/`, at most 279 of them code,** raised on 2026-12-10 and 2026-12-11 from 260 and 170 for the user's later decisions (`## Implementation Notes`), both by the formulas in `## Verification`; about 35 lines are removed. A prototype of this design on `main` (ec27e642) came to 244 added lines, 161 of them code, and 35 removed.[^prototype] `lib/std/slice.cove` grows by about 25 lines. Tests are about 200 lines and documents about 180. If the implementation passes a limit, stop and report instead of trimming by special cases.

---

## Decisions Made by the User

Made on 2026-12-10 on `research/language-slices.md` ([.agents/ssot/array-slices.md](../.agents/ssot/array-slices.md)); not open.

1. The type stays `Slice<T>`, which the compiler knows as a language item, as it knows `Str`. No new type syntax.
2. An array of known length converts to `Slice<T>` or `Slice<const T>` where a slice is the target, in spec 7.7's places. A `Slice<T>` converts to a `Slice<const T>` there too.
3. `s[i]` and `Slice::at` check the index in **every build, release included**, through a failure path of their own that prints the index, the length and the line. No profile key turns the check off. `s.data[i]` stays unchecked. `[]` does not auto-deref.
4. No string literal converts to a slice; literals convert to `Str` only.
5. `x[a:b]` and the review of std's pointer-and-length APIs are part of the feature (the next two plans).
6. Answers of 2026-12-10 to this plan's questions:
    - Where std::slice's impl is not in scope, the error for `s[i]` names what was written, `[]`, and the import that is missing, not `at`.
    - `c ? a : s`, an array beside a slice, converts the array to the slice, as C23 6.5.15 gives `?:` a common type. It is handled, not recorded as a gap.
7. Standing rules: diagnostics are exact or say they cannot tell; a hard size budget and the simplest design; a feature change updates the spec, tour, rationale, From C to Cove, the README feature list and the std pages in the same change; no rows are added to `docs/performance.md`.

---

## Architecture Decisions

### `Slice` is a language item, found as `Str` is

`slice_element(type)` returns `T` when `type`, with any qualifiers, is an instance of the generic `Slice` of module `std::slice`, and null otherwise. It is `is_std_str`'s test ([src/sema/check_expr.cpp:77](../src/sema/check_expr.cpp#L77)), the precedent, applied to an instance: the tag's `sym` is the generic's, and `TagInfo::type_args[0]` is `T`. A struct named `Slice` in any other module is an ordinary struct.

### One conversion function for both language items

`Checker::convert_literal_to_str` ([check_expr.cpp:1240](../src/sema/check_expr.cpp#L1240)) is renamed `convert_to_item` and gains the slice rules. It already runs at every place spec 7.7 lists: initializers and brace list items (`check_initializer`), arguments (`check_call_arguments`), `return` and `return a, b;` (`check_results.cpp`), `=` (`assign_type`), and through parentheses and both branches of `?:`. Arrays and slices convert at exactly those places, so the function keeps its shape and gains one branch.[^one-function]

A converted array or slice records its type before the conversion in a new field, `Expr::converted_from`, and takes the slice as its `sem`, as a converted literal records `Expr::str_literal` and takes `Str` ([src/parse/ast.h:779](../src/parse/ast.h#L779)).

### What converts

`converts_to_slice(expr, element)` decides, for a target `Slice<element>`:

| Value | `Slice<int>` | `Slice<const int>` | Why |
| --- | --- | --- | --- |
| `int a[4]`, a local, global, member or `grid[1]` | yes | yes | an lvalue array of known length |
| `const int ca[4]` | no | yes | C converts `const int *` only to `const int *` |
| `(int[]){ 1, 2 }` | yes | yes | a compound literal is an lvalue |
| `Slice<int> w` | (same type) | yes | `const` added to the element |
| `Slice<const int> r` | no | (same type) | `const` cannot be dropped |
| `"ab"` | – | no (for `Slice<const char>`) | a literal converts to `Str` only |
| `make().items` | no | no | not an lvalue: the array ends with the full expression |
| `extern int u[];` | no | no | no length |
| `int *p`, or `int arr[4]` as a parameter | no | no | a pointer has no length |
| `long l[4]` | no | no | C converts no element type to another |

A `?:` with a slice branch converts its other branch too (`### A slice beside an array in ?:`).

The rule for the element: the slice's element type is the value's element type, or that type with `const` added, as C converts `T *` to `const T *` (C23 6.5.16.1). `same_type` ignores top-level qualifiers, so the qualifiers are compared on their own.

### Lowering: a brace list for an array, a union for `const`

In module `m`, with `static int primes[4]`, `long total(Slice<const int> s)` and `Slice<int> w`:

| Cove | Generated C |
| --- | --- |
| `Slice<int> s = primes;` | `struct std__slice__Slice__int s = { m__primes, sizeof (m__primes) / sizeof (m__primes)[0] };` |
| `total(primes)` | `m__total((struct std__slice__Slice__const_int){ m__primes, sizeof (m__primes) / sizeof (m__primes)[0] })` |
| `total(w)` | `m__total(((union { struct std__slice__Slice__int from; struct std__slice__Slice__const_int to; }){ w }).to)` |

An array prints as a brace list when it is a whole initializer, else as a compound literal of the slice's C type, exactly as `str_literal_text` prints a literal ([c_printer.cpp:30](../src/backend/c_printer.cpp#L30)). `sizeof` does not evaluate its operand, so the array is evaluated once, and the list is a constant initializer at file scope. The parentheses around the array keep `*pp` in `sizeof (*pp)[0]` correct.

A `Slice<T>` is read as a `Slice<const T>` through a union of the two. Pointers to `T` and to `const T` have the same representation (C23 6.2.5), so reading the other member gives the same pointer and length (C23 6.5.2.3). The value is evaluated once, needs no function and no impl in scope, and costs nothing at `-O1` and up.[^union]

### One helper for the five expression sites, with a note on why a value is no slice

The five sites that today call `convert_literal_to_str` then `check_conversion` on an expression call one new helper, `convert_value(value, target, loc)`, instead. It converts, checks, and when `check_conversion` reported an error for a slice target, adds a note saying why the value is no slice. `check_conversion` returns `true` when it reported an error, so the helper knows. The note needs the expression (a literal, an lvalue, an array's length), which is why it is not inside `check_conversion` beside the `to_str()` note, the precedent ([check_expr.cpp:304](../src/sema/check_expr.cpp#L304)).

When the target is a slice, `check_conversion`'s message spells the value's type without decaying an array, `'int[3]'`, since an array to a slice does not decay.

An argument to an `[[exact]]` parameter keeps its own branch: `convert_to_item`, then `check_exact_argument`.

### A slice returned from an automatic array is an error

`return buf;` in a function returning a slice, with `buf` a local array or a block-scope compound literal, would return a pointer to memory that ends with the function. clang warns about the pointer form (`-Wreturn-stack-address`) but not about the struct Cove prints, so Cove reports it. `reject_dangling_slice` runs after `convert_value` at the two `return` sites. It looks through parentheses and both branches of `?:`, and through `.` (without auto-deref) and subscripts of arrays down to the object. A `static`, `extern` or `thread_local` local, a global and a compound literal at file scope are not automatic.[^dangling]

### `s[i]` becomes the call `s.at(i)`, written `s.at(i)[0]`

When `index_type` ([check_expr.cpp:1259](../src/sema/check_expr.cpp#L1259)) finds that the left operand's own type is a slice, it rewrites the `Index` node in place: its left operand becomes a new `Call` of a new `Member` `.at` on the slice, with the index as its argument, and its right operand a new integer literal `0`. Then it checks the node again. The call goes through `member_call_type` like any `s.at(i)`: lookup, impl scope (spec 3.5), the receiver's address or a temporary copy, generic copies and const checks all come from there.

This is a new pattern: the checker has never made AST nodes. The search found no case where the checker turns one form into another; the parser makes every node. The rewrite is chosen because `s[i]` is defined as `*s.at(i)`, and checking it any other way would repeat `member_call_type`'s work.[^rewrite] Nodes come from the module's own `Ast`, through one helper, `Checker::made_expr(kind, loc)`.

The node stays an `Index` (`s.at(i)[0]` means `*s.at(i)` in C), so chains (`p?.s[i]`), `&s[i]`, `s[i]++` and `sizeof s[i]` keep working through code that walks `Index` nodes.

`[]` does not auto-deref: only a value whose own type is a slice is rewritten. `ps[i]` with `ps` a `Slice<int> *` keeps C's meaning, element `i` of an array of slices.

### The check runs in every build, through a twin that takes the call's place

std::slice gets `_at(size_t i, const char *file, int line)`, which checks `i < len` and calls `_index_failed(i, len, file, line)` when it is not, and `_index_failed`, a `[[noreturn, gnu::cold]]` Cove function that prints `<file>:<line>: index <i> is past the end of a slice of length <len>` to `stderr` and calls `abort()`. Neither uses `assert`, so `NDEBUG` does not remove them.

The C printer prints every call of a method `m` of std::slice's own impl of `Slice` whose impl also has `_m` as a call of `_m`, with the call's file and line added as its last two arguments. Today that is `at`, from `s[i]` or a written `s.at(i)`. The precedent is `check_site_text` ([c_printer.cpp:335](../src/backend/c_printer.cpp#L335)), which passes the call's file and line to std::test's report the same way.[^twin] `at` keeps its signature and doc comment for callers and the editor. Its own body, which only type-checks, passes an empty place; no copy of it is printed, as every call prints as `_at`.

| Cove, line 12 of `main.cove` | Generated C |
| --- | --- |
| `t += s[i];` | `t += std__slice__Slice___at__const_int(&s, i, "main.cove", 12)[0];` |
| `int *p = w.at(2);` | `int *p = std__slice__Slice___at__int(&w, 2, "main.cove", 12);` |
| `v.as_slice()[1]` | `std__slice__Slice___at__const_int((struct std__slice__Slice__const_int[1]){ std__list__List__as_slice__int(&v) }, 1, "main.cove", 12)[0]` |

In a loop up to `s.len`, clang removes the check: the prototype's `total` compiled at `-O2` to the same 51 instructions with `s[i]` as with `s.data[i]`.

`List::at` keeps its debug `assert` (user decision 3).

### `s[i]` is a use of `at` in the editor index

`Indexer::callee` ([index.cpp:1400](../src/sema/index.cpp#L1400)) records a method call at the member's name, which `record` keeps only where the name is spelled (`spells`, [index.cpp:1587](../src/sema/index.cpp#L1587)). A rewritten `s[i]` has its member at the `[`, where `at` is not spelled, so `callee` records it there with the name `[` instead. `cove query callers Slice::at` then lists `s[i]` lines, and hover on `[` shows `at`.

### A slice beside an array in `?:`

`c ? a : s`, with one branch a `Slice` and the other an array or a slice, converts both branches to one slice, as C23 6.5.15 gives two pointer branches one type: a slice of the `Slice` branch's element, with the other branch's qualifiers added when its element has the same type. Each branch converts through `convert_value`, so a branch that does not convert gets that function's error and note, and the `?:` has no type.

| Branches, with `int a[4]`, `const int ca[4]`, `Slice<int> s`, `Slice<const int> r` | Type of the `?:` |
| --- | --- |
| `c ? a : s` | `Slice<int>` |
| `c ? ca : s`, `c ? s : r` | `Slice<const int>`: `s` converts to it |
| `c ? make().items : s` | none: the array is no lvalue, with its note |
| `c ? l : s`, `long l[4]` | none: the note for another element type |

The check sits in `branches_type` ([check_expr.cpp:918](../src/sema/check_expr.cpp#L918)), for `?:` only (`??` takes a pointer), so it runs both when the `?:` is first typed and when `convert_to_item` types it again for a target. The second run reports the same errors at the same places, which diagnostics report once ([.agents/ssot/diagnostics.md](../.agents/ssot/diagnostics.md)). Two arrays keep C's meaning, a pointer, until a slice target converts each.

### `s[i]` without std::slice in scope names `[]`

Before the rewrite, `index_type` asks `impl_in_scope(*_module, <the slice's module>)` (spec 3.5, [src/sema/impls.h:112](../src/sema/impls.h#L112)). When std::slice's impls are not in scope, the error is `'[]' on 'struct Slice<int>' needs 'import std::slice;' (spec 7.14)` at the `[`, with the type as `describe_type` spells it, and the node has no type. A file that imports `std::slice`, or a module that passes `Slice` on (`std::list`, `std::heap`, `std::deque`), has them in scope.

### Section 7.14, not a new 7.8

The spec gets `### 7.14 Arrays as slices` after 7.13, so no existing section number, cited across the code and documents as `spec 7.8` to `7.13`, changes.

---

## Public API

`lib/std/slice.cove`, beside the existing generic; `std::slice` imports `std::libc::io { fprintf, stderr }` and `std::libc::stdlib { abort }` for it:

```cove
/** Reports an index past the end of a slice, at `file` and `line`, and aborts: the failure of `s[i]` and `at`. */
[[noreturn, gnu::cold]] void _index_failed(size_t i, size_t len, const char *file, int line);

impl<T> Slice<T> {
    /**
     * The address of element `i`, checked in every build: an index past the end prints the index, the length and the
     * line of the call, and aborts. `s[i]` is `*s.at(i)`. Cove prints each call as one of `_at` with the call's place.
     */
    inline T *at(size_t i) const { return self._at(i, "", 0); }

    /** `at`, with the place of the call, a file and a line, which Cove passes for `s.at(i)` and `s[i]`. */
    inline T *_at(size_t i, const char *file, int line) const;
}
```

`_at`'s body: `if (i >= self.len) { _index_failed(i, self.len, file, line); }` then `return &self.data[i];`. `import std::libc::assert;` stays for `slice`.

---

## Internal Structure

**`check_internal.h`** gains, beside `is_std_str` ([line 76](../src/sema/check_internal.h#L76)):

```cpp
/** The element type `T` of std::slice's `Slice<T>`, with any qualifiers; null for any other type (spec 7.14). */
const SemType *slice_element(const SemType *type);

/** True if Checker::convert_to_item converts `expr`, checked, to a slice of `element` (spec 7.14). */
bool converts_to_slice(const Expr *expr, const SemType *element);

/** True if `expr`, checked, is an lvalue by C's rules (C23 6.3.2.1). */
bool is_lvalue(const Expr *expr);
```

`is_lvalue` exists in [check_impl.cpp:45](../src/sema/check_impl.cpp#L45), inside the anonymous namespace; move it out of the namespace unchanged. Checker members: `convert_to_item` (renamed), `bool check_conversion(…)` (was `void`), `convert_value`, `note_slice_refusal`, `reject_dangling_slice`, `is_automatic`, `made_expr`.

**`converts_to_slice`:**

```cpp
bool converts_to_slice(const Expr *expr, const SemType *element) {
    const SemType *type = expr->sem;
    bool array = type->kind == SemKind::Array;
    const SemType *from = array ? type->base : slice_element(type);
    // An lvalue array of known length that is no string literal; a slice only when the element gains `const`.
    bool converts = array ? expr->kind != ExprKind::StringLiteral && is_lvalue(expr) &&
                                (type->length.has_value() || type->untold_length)
                          : from != nullptr && element->quals != from->quals;

    return converts && same_type(from, element) &&
           (element->quals == from->quals || element->quals == (from->quals | QUAL_CONST));
}
```

**`convert_to_item`** keeps its `Paren` and `Conditional` branches. Its first test becomes "neither `Str` nor a slice target", and after the literal branch it gets:

```cpp
    } else if (element != nullptr && converts_to_slice(expr, element)) {
        expr->converted_from = expr->sem;
        expr->sem = _types.without_quals(target);
    }
```

**`convert_value`:**

```cpp
void Checker::convert_value(Expr *value, const SemType *target, const Loc &loc) {
    convert_to_item(value, target);
    const SemType *element = slice_element(target);

    if (check_conversion(target, value->sem, loc) && element != nullptr) {
        note_slice_refusal(strip_parens(value), element, loc);
    }
}
```

`note_slice_refusal` gives the first note that applies, all at `loc`:

| Value | Note |
| --- | --- |
| a string literal | `a string literal converts to 'Str', never to a slice (spec 7.14)` |
| an array that is not an lvalue | `the array belongs to a value that is not an lvalue, which ends with its full expression; store the value in a variable first (spec 7.14)` |
| an array of no length | `'int[]' has no length to give the slice (spec 7.14)` |
| another array or slice | `an array or slice converts only to a slice of its own element type, or of that type made 'const' (spec 7.14)` |
| a pointer | `a pointer has no length, and neither has a parameter declared as an array, which C makes a pointer; write the slice with its length: '(Slice<const int>){ p, n }' (spec 7.14)` |

The pointer note spells the target as `Slice<` + `describe_type(element)` + `>`.

**`check_conversion`**, in the error at [check_expr.cpp:302](../src/sema/check_expr.cpp#L302): the value is described as `describe_type(slice_element(to) != nullptr ? value : _types.decayed(value))`. It returns `false` on every early return and `true` after the error.

**`is_automatic`**, a const member of `Checker` (it reads `_function`):

```cpp
bool Checker::is_automatic(const Expr *expr) const {
    expr = strip_parens(expr);
    bool in_array = expr->kind == ExprKind::Index && expr->lhs->sem->kind == SemKind::Array;
    const Decl *local = expr->kind == ExprKind::Name ? expr->name.local.decl : nullptr;

    if ((expr->kind == ExprKind::Member && expr->op == "." && expr->auto_derefs == 0) || in_array) {
        return is_automatic(expr->lhs);
    }

    uint8_t lasting = STORAGE_STATIC | STORAGE_EXTERN | STORAGE_THREAD_LOCAL;

    return (local != nullptr && (local->group->storage & lasting) == 0) ||
           (expr->kind == ExprKind::CompoundLiteral && _function != nullptr);
}
```

`reject_dangling_slice(value)` strips parentheses, recurses into both branches of a `Conditional`, and otherwise reports `the slice would outlive the array it views, which ends when the function returns (spec 7.14)` at `value->loc` when `value->converted_from` is an array and `is_automatic(value)`.

**The `s[i]` rewrite**, in `index_type` after the vector branch and before `lhs = _types.decayed(lhs);`:

```cpp
    // `s[i]` on a slice is `*s.at(i)`, made `s.at(i)[0]` so that the node stays a subscript (spec 7.14).
    if (slice_element(lhs) != nullptr) {
        Expr *member = made_expr(ExprKind::Member, expr->loc);
        member->op = ".";
        member->op_loc = expr->loc;
        member->lhs = expr->lhs;
        member->member = Ident{"at", expr->loc};
        expr->lhs = made_expr(ExprKind::Call, expr->loc);
        expr->lhs->lhs = member;
        expr->lhs->args = {expr->rhs};
        expr->rhs = made_expr(ExprKind::IntLiteral, expr->loc);
        expr->rhs->text = "0";

        return index_type(expr);
    }
```

`check_expr` returns an expression's cached `sem` at once ([check_expr.cpp:118](../src/sema/check_expr.cpp#L118)), so the slice and the index are not checked twice. `made_expr` is `const_cast<Ast &>(_module->ast).make<Expr>(kind, loc)`: `_module` is const throughout the checker, and the checker is the only user of the module's nodes while it checks them.

**`?:`.** In `branches_type`, after its test for an unknown branch:

```cpp
    // An array or a slice beside a slice in `?:`: both convert to one slice, or one is reported (spec 7.14).
    if (const SemType *common = common_slice(a_expr->sem, b_expr->sem); common != nullptr && op == "'?:'") {
        convert_value(a_expr, common, a_expr->loc);
        convert_value(b_expr, common, b_expr->loc);

        return a_expr->sem == common && b_expr->sem == common ? common : _types.unknown();
    }
```

`common_slice`, a Checker member after `conditional_type`:

```cpp
const SemType *Checker::common_slice(const SemType *a, const SemType *b) {
    const SemType *slice = slice_element(a) != nullptr ? a : b;
    const SemType *other = slice == a ? b : a;
    const SemType *element = slice_element(slice);
    const SemType *other_element = other->kind == SemKind::Array ? other->base : slice_element(other);

    if (element == nullptr || other_element == nullptr) {
        return nullptr;
    }

    auto quals = static_cast<uint8_t>(element->quals | (same_type(element, other_element) ? other_element->quals : 0));

    return _types.tag_type(_types.instance_tag(*slice->tag->sym, {_types.with_quals(element, quals)}));
}
```

Its doc comment: "The slice both branches of a `?:`, of types `a` and `b`, convert to when one is std::slice's `Slice` and the other an array or a slice: of the slice's element, with the other's qualifiers too when the other has the same element type, as C23 6.5.15 gives two pointers; null otherwise (spec 7.14)." `branches_type`'s doc comment adds "an array or a slice beside a slice in `?:` converts to `common_slice` (spec 7.14)".

**The scope test** opens the `s[i]` branch of `index_type`, before the rewrite below:

```cpp
        if (!impl_in_scope(*_module, *_types.without_quals(lhs)->tag->sym->module)) {
            error(expr->loc, "'[]' on '" + describe_type(lhs) + "' needs 'import std::slice;' (spec 7.14)");

            return _types.unknown();
        }
```

**The printer.** A converted expression prints through `converted_slice_text(expr, object, whole_initializer)`, `object` being the expression's own text:

```cpp
std::string converted_slice_text(const Expr *expr, const std::string &object, bool whole_initializer) {
    std::string slice = active_instances().spelled_type(expr->sem);

    if (expr->converted_from->kind != SemKind::Array) {
        return "((union { " + active_instances().spelled_type(expr->converted_from) + " from; " + slice + " to; }){ " +
               object + " }).to";
    }

    std::string value = "{ " + object + ", sizeof (" + object + ") / sizeof (" + object + ")[0] }";

    return whole_initializer ? value : "(" + slice + ")" + value;
}
```

`expr_text` ([c_printer.cpp:889](../src/backend/c_printer.cpp#L889)) becomes a two-line dispatcher: a converted expression prints through `converted_slice_text(expr, unconverted_text(expr), false)`, any other through `unconverted_text(expr)`, which is today's body of `expr_text` renamed. Declare `unconverted_text` once after `namespace cove {` at the top of the file. `initializer_text` ([c_printer.cpp:984](../src/backend/c_printer.cpp#L984)) prints a whole initializer's converted expression with `converted_slice_text(value, unconverted_text(value), true)`, beside its `str_literal_text` case.

The twin, in the anonymous namespace near `call_text`:

```cpp
/** The twin `_m` of `method`, a method `m` of std::slice's own impls, which takes the call's file and line last. */
const Symbol *placed_twin(const Symbol *method) {
    if (method == nullptr || method->module == nullptr || method->module->name != "std::slice") {
        return nullptr;
    }

    auto twin = method->impl->functions.find("_" + method->name);

    return twin != method->impl->functions.end() ? twin->second : nullptr;
}
```

`call_text` ([c_printer.cpp:411](../src/backend/c_printer.cpp#L411)) starts with `const Symbol *twin = placed_twin(expr->method);` and `const Symbol *method = twin != nullptr ? twin : expr->method;`, so the callee's name, its copy and the receiver come from the twin and no copy of `at` is registered. It ends with `out += twin != nullptr ? ", " + c_string(expr->loc.file->path) + ", " + std::to_string(expr->loc.line) + ")" : ")";`.

**The index**, in `Indexer::callee`'s first branch:

```cpp
            // `s[i]` calls `at` at its `[`, where the name is not spelled (spec 7.14).
            Ident bracket{"[", function.member.loc};
            record("use", spells(function.member) ? function.member : bracket, "method",
                   target_of(call.method->loc), described(function.sem));
```

---

## Ordered Implementation Steps

1. **AST field.** In [src/parse/ast.h](../src/parse/ast.h), after `str_literal` (line 779), add `const SemType *converted_from = nullptr;` with the doc comment "Type checking: for an array or a `Slice<T>` converted to std::slice's `Slice` (spec 7.14), its type before the conversion; `sem` is then the slice. Null otherwise." Check: `make PROFILE=release` builds.
2. **Language item and predicate.** In [check_expr.cpp](../src/sema/check_expr.cpp), after `converts_to_str` (line 83), add `slice_element` and `converts_to_slice` (`## Internal Structure`); declare both in [check_internal.h](../src/sema/check_internal.h). Move `is_lvalue` in [check_impl.cpp](../src/sema/check_impl.cpp) out of the anonymous namespace (close the namespace before its doc comment, reopen it after its body) and declare it in `check_internal.h`.
3. **Rename and extend the converter.** Rename `convert_literal_to_str` to `convert_to_item` everywhere (`grep -rn convert_literal_to_str src` — expect zero matches after), and add the slice branch. Update its doc comment to name both items and spec 7.14.
4. **`check_conversion` returns `bool`; `convert_value`, `note_slice_refusal`.** Add them after `check_conversion`, with the undecayed spelling for a slice target. Replace the convert-then-check pairs in `check_initializer` ([check.cpp:338](../src/sema/check.cpp#L338): `if (check_expr(init->expr) != nullptr && target != nullptr) { convert_value(init->expr, target, init->expr->loc); }`), `check_call_arguments` (the non-exact branch; the exact branch calls `convert_to_item` first), `assign_type` (loc `expr->loc`), and the two returns in [check_results.cpp:58 and 143](../src/sema/check_results.cpp#L58). Check: `grep -n "convert_to_item" src/sema/*.cpp` shows only the exact branch, the function itself and its recursion.
5. **Dangling slices.** Add `reject_dangling_slice` and `is_automatic` to `check_results.cpp`, and call `reject_dangling_slice` after `convert_value` at both returns.
6. **Brace list items.** In `fills_whole` ([check_compose.cpp:53](../src/sema/check_compose.cpp#L53)), an item also fills a slice whole when `converts_to_slice(value, slice_element(aggregate))`, so `Holder h = { local, 1 };` is no brace elision.
7. **`s[i]` and `?:`.** Add `made_expr` beside `convert_to_item`, and the scope test and the rewrite in `index_type`. Add `common_slice` and its block in `branches_type`, and declare `common_slice` in `check_internal.h`.
8. **Printer.** Add `converted_slice_text`, split `expr_text` into the dispatcher and `unconverted_text`, extend `initializer_text`, and add `placed_twin` and its use in `call_text`.
9. **Index.** Change `Indexer::callee`'s first branch as shown.
10. **std::slice.** Add the imports, `_index_failed`, the new `at` and `_at` to [lib/std/slice.cove](../lib/std/slice.cove), and change the module's head comment to say slices check their indices in every build. Check: `cove run` on the `## Expected Behaviour` program prints its lines.
11. **Tests.** Add `tests/run/array_slices/`, `tests/diagnostics/slice_conversions/` and the `tests/std/source/slice_test.cove` changes (`## Expected Behaviour`).
12. **Documents.** `## Documentation Impact`, ARCHITECTURE.md included.
13. **Measure.** `## Verification`'s size formulas, the assembly check and `make test` through the guard.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/parse/ast.h` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_results.cpp` |
| Modify | `src/sema/check_compose.cpp` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `lib/std/slice.cove` |
| Create | `tests/run/array_slices/main.cove`, `tests/run/array_slices/expected.txt` |
| Create | `tests/diagnostics/slice_conversions/main.cove`, `tests/diagnostics/slice_conversions/expected.txt` |
| Create | `tests/project/test_slice_scope.sh` |
| Modify | `tests/std/source/slice_test.cove` |
| Modify | `docs/spec.md`, `docs/rationale.md`, `docs/tour.md`, `docs/from-c.md`, `README.md`, `docs/std/slice.md`, `docs/build.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/array-slices.md`, `.agents/ssot/slices.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

**Runs (`tests/run/array_slices`).** One program whose `expected.txt` holds one line per case, each computed by hand:

- File scope: `static const int primes[] = { 2, 3, 5, 7 }; static Slice<const int> all = primes;` gives `all.len` 4.
- Initializer, argument, `=`, `return` of a `static` local array, a value of `return a, b;`, a brace list member (`Holder h = { local, 1 };`), and `c ? a : b` with two arrays: each gives the right `len` and elements.
- `Slice<int>` to `Slice<const int>` at an argument and at `=`; in a generic body, `Slice<T>` to `Slice<const T>`.
- `?:`: `pick(true, all).len` with `Slice<int> pick(bool c, Slice<int> s) { return c ? keep : s; }` and `static int keep[6]` is 6; `Slice<const int> r = argc > 5 ? ro : all;` with `const int ro[3]` and `Slice<int> all` over `{ 1, 2, 3, 4 }` sums to 10, and so does `argc > 5 ? all : counts`. The prototype printed these.
- `s[i]` read, `s[i] = x`, `s[i] += x`, `s[i]++`, `&s[i]`, `sizeof s[i]` (4 for `int`, and no call), `s.at(i)[0]`, `v.as_slice()[1]` on a `List`, `p?.s[1] ?? -1` with `p` null and not null.
- The generated C compiles under `tests/run.sh`'s strict flags (`STRICT_C`), which covers the union and the brace lists.

**Errors (`tests/diagnostics/slice_conversions`).** Each case of the table in `### What converts` that says no, plus the dangling returns, gives exactly the error and note above. Two rows for the expected file, with this plan's messages:

```text
main.cove:30:21: error: cannot convert 'int[3]' to 'struct Slice<long>': a structure or union converts only to and from a compatible structure or union (C23 6.5.16.1)
main.cove:30:21: note: an array or slice converts only to a slice of its own element type, or of that type made 'const' (spec 7.14)
```

and, for `c ? l : s` with `long l[4]`, the conversion error at `l` with the element-type note; for `c ? make().items : s`, the error and the lvalue note at `make().items`, and no second error at the `?:`; and, for `Slice<int> f(void) { int buf[4] = {}; return buf; }`, `main.cove:12:12: error: the slice would outlive the array it views, which ends when the function returns (spec 7.14)`. `return keep;` with `static int keep[2]` gives nothing.

**Scope (`tests/project/test_slice_scope.sh`).** A single file cannot hold a slice without std::slice in scope, so this check runs in the fixture's copy: a module `m` that imports `std::slice` and returns a `Slice<int>`, and `main.cove` importing only `m` and reading `m::get()[0]`. `cove build` fails with `source/main.cove:6:13: error: '[]' on 'struct Slice<int>' needs 'import std::slice;' (spec 7.14)`, the prototype's output, at the `[` (`fails` of `tests/project/lib.sh`).

**Runtime (`tests/std/source/slice_test.cove`).** The test `at_past_the_end_aborts_in_debug_builds` becomes `at_past_the_end_aborts_in_every_build`: it calls `test::expect_abort("index 4 is past the end of a slice of length 4")` without the `debug_checks()` test, then `(void)s.at(4);`. A new test `an_index_past_the_end_aborts_in_every_build` does the same through `(void)s[4];`. Since `make test` runs `tests/std` in debug, `--release` and `--release --cflag -UNDEBUG`, both tests run, and pass, in a release build. Two more tests: `an_array_converts_to_a_slice` (an array to a function taking `Slice<const int>`, and `s[i]` sums it) and `a_slice_converts_to_a_read_only_one`.

**Manual checks.**

- `cove query callers Slice::at` on a file with `s[1]` on line 9 lists line 9.
- Assembly: a function summing `s[i]` up to `s.len`, `[[gnu::noinline]]`, called with a length from `argc`, built with `cove build --release`, disassembles to as many instructions as the same function with `s.data[i]`, and contains no `call`.

---

## Verification

- `make` (debug_checked, through clang-tidy) and `make PROFILE=release` build.
- **Size:** `git diff main -- src | grep '^+' | grep -v '^+++' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` prints at most 279 (code), and `git diff main -- src | grep '^+' | grep -v '^+++' | wc -l` at most 445 (all lines).
- `make test` through the guard (`guarded-test.sh`), never directly: the new tests pass, `slice_test`'s two abort tests pass in every build of `tests/std`, and no other test changes.
- The assembly check of `## Expected Behaviour`.
- `cove run` on the spec's whole-file example prints `17 12`.

---

## Documentation Impact

- **`docs/spec.md`, new `### 7.14 Arrays as slices`** after 7.13 (which ends at line 1250, before `## 8. Generics`). In the style of 7.7:
    - Opening: the compiler knows `std::slice::Slice` ([docs/std/slice.md](std/slice.md)). An array, or a `Slice<T>`, converts to a slice where its value is converted to a slice as if by assignment, in 7.7's places. A struct named `Slice` in any other module is an ordinary struct. Then this whole file, which prints `17 12`:

        ```cove
        // slices.cove
        import std::io;
        import std::slice { Slice };

        static const int primes[] = { 2, 3, 5, 7 };

        long total(Slice<const int> s) {
            long sum = 0;

            for (size_t i = 0; i < s.len; i++) {
                sum += s[i];
            }

            return sum;
        }

        void double_all(Slice<int> s) {
            for (size_t i = 0; i < s.len; i++) {
                s[i] *= 2;
            }
        }

        int main() {
            int counts[] = { 1, 2, 3 };
            Slice<int> all = counts;

            double_all(counts);
            io::printf("%ld %ld\n", total(primes), total(all));

            return 0;
        }
        ```

    - Bullets: what converts, as the table of `### What converts` (lvalue arrays of known length, the element rule, a `Slice<T>` to a `Slice<const T>`), and what does not, each with its note; a string literal never converts. A returned slice of an automatic array is an error. A `?:` with a slice beside an array or another slice has one slice type, its element with both branches' qualifiers, and each branch converts to it (C23 6.5.15 gives two pointers such a type); with two arrays, each branch converts where the `?:` has a slice target.
    - `s[i]`: a value whose type is a slice, with any qualifiers, indexed by `[]` is `*s.at(i)`, an lvalue of the element type; std::slice's impls must be in scope as for any call (3.5), and where they are not, the error names `[]` and `import std::slice;`; `[]` does not auto-deref (4), so a pointer to a slice keeps C's meaning; `i[s]` is not a slice's element. The index is checked in every build, whatever `asserts` says (`docs/build.md`); a bad one prints `<file>:<line>: index <i> is past the end of a slice of length <n>` to `stderr` and aborts, as `abort()` does, without flushing `stdout`. `s.data[i]` is not checked.
    - The lowering table of `### Lowering` and of the twin, and why each is C23's meaning (C23 6.3.2.1, 6.5.3.4, 6.2.5, 6.5.2.3, 6.6).
- **`docs/spec.md` 4.1:** one sentence after the rules: `[]` does not auto-deref; a slice's `s[i]` is 7.14's.
- **`docs/rationale.md`:** a new `## Arrays as slices` after `## String literals as Str` (ends at line 852), in its shape: a sentence with the rules' link, the spec's example beside its generated C (abridged), **Why** (an array's length written by hand is the mistake a slice prevents; `*s.at(i)` was the checked form and longer than `s.data[i]`; prior art: every language with slices converts arrays without a length and indexes with `[]`), **Cost** (none for the conversions; the index check costs nothing in loops up to `s.len`, about 4–5% in a binary search and about 55% in a gather by data-dependent indices, `research/language-slices.md` section 4; `s.data[i]` skips it), **Not chosen** (new type syntax `T[]`, `[]T`, `T a[..]`; the check under `asserts`, the report's recommendation, which the user replaced; a profile key to turn it off; `as_const()` calls for the `const` conversion; `ops::Index`, which needs traits with associated types). In `## The standard library`'s Not chosen, change line 1482 to "Bounds checks on every element access of a container: `List`'s `at(i)` checks in debug builds only; a slice's `s[i]` and `at(i)` check in every build ([Arrays as slices](#arrays-as-slices))", and delete line 1488 (the implicit conversion).
- **`docs/tour.md` line 476 (Containers):** after "the way std passes arrays", add: "An array converts to a `Slice` where one is wanted, `total(counts)`, a `Slice<int>` to a `Slice<const int>`, and `s[i]` reads element `i`, checked in every build ([spec 7.14](spec.md#714-arrays-as-slices))."
- **`docs/from-c.md`:** line 206 becomes `void f(Slice<const int> a)`, called as `f(arr)` or `f(v.as_slice())`, with `a[i]` checked; a new row: `a[i]` past `n` found by a sanitizer or not at all → `s[i]` on a `Slice`, checked in every build, `s.data[i]` where the index is proven, linking `rationale.md#arrays-as-slices`.
- **`README.md`**, after line 72: `- Arrays as slices: an array converts to a `Slice<T>` where one is wanted, and `s[i]` is checked in every build ([why](docs/rationale.md#arrays-as-slices)).`
- **`docs/std/slice.md`:** the example (lines 32 and 45) uses `Slice<int> all = fixed;`, `total(all)` and `mine` passed without `as_const()`, and `total` reads `v[i]`; table rows 71 and 72: `at` checks in every build and costs a compare that clang removes in loops up to `len`; line 80's bullet: `at(i)` and `s[i]` check in every build ([spec 7.14](../spec.md#714-arrays-as-slices)), `slice` with a debug `assert` (until plan language-slices-subslicing); line 89: arrays and `Slice<T>` convert where a slice is the target, and `as_const()` stays for other places; line 104: `std::slice` has a C file of its own, for `_index_failed`.
- **`docs/build.md` line 94:** after the sentence on std's debug checks, add: "A slice's `s[i]` and `at` are checked in every build, whatever `asserts` says ([spec 7.14](spec.md#714-arrays-as-slices))."
- **`ARCHITECTURE.md`:** item 4, the sentence on `Checker::convert_literal_to_str` becomes one on `convert_to_item` (a literal to `Str`, `Expr::str_literal`; an array or `Slice<T>` to std::slice's `Slice`, `slice_element`, `converts_to_slice`, `Expr::converted_from`), `convert_value` and `note_slice_refusal`, `reject_dangling_slice` and `is_automatic`, and the `s[i]` rewrite in `index_type` through `made_expr`, the checker's only node-making; item 5, after "A literal converted to `Str` prints as …", the slice forms (`converted_slice_text`, the union, `unconverted_text`) and `placed_twin`; item 7, at `write_index`, that a call whose member is not spelled, a rewritten `s[i]`, is recorded at its `[`.
- **`.agents/ssot/array-slices.md`:** in Decisions, the two answers of 2026-12-10 (`s[i]`'s error names `[]` and the missing import; `c ? a : s` converts the array). Plan choices, "from plan language-slices, not the user's and open to change": the union lowering; non-lvalue arrays refused everywhere, arguments included; the note per refusal; the returned-automatic-array error; `s[i]` rewritten into `s.at(i)[0]`, its error naming `[]` where std::slice is not in scope; `?:` with a slice through `common_slice`; the twin `_at` and the printer's rule; `_index_failed`'s message and its place in std::slice; section 7.14. Known gaps: an assignment of a local array's slice to an object that outlives it is not reported, as with C's pointers; `i[s]` is the C compiler's error.
- **`.agents/ssot/slices.md`:** in Plan choices, "`at` and `slice` check their bounds with a debug `assert`" becomes "`slice` checks with a debug `assert`; `at` checks in every build (plan language-slices)", and "with no implicit conversion and no separate view type" becomes "converted implicitly where a slice is the target (plan language-slices), with no separate view type".
- **`.agents/ssot/README.md`:** the Arrays as slices line is unchanged; the Slices line, if it says `at` is debug-only, follows.

---

## Potential Challenges

- **Copies of `at` registered by accident.** If `call_text` computes the callee from `expr->method` before swapping in the twin, `method_copy_name` registers a copy of `at` that is printed but never called; take the twin first.
- **`check_initializer` with a null `init->expr`** (a brace list): keep the `check_expr(init->expr) != nullptr` guard, as the old `value != nullptr` did.
- **The `?:` recursion now runs for slice targets too:** `branches_type` is called again on a `?:` passed to a slice parameter; an error it gives again is reported once, as diagnostics with the same file, offset and message are ([.agents/ssot/diagnostics.md](../.agents/ssot/diagnostics.md)).
- **Extract variable on `s[i]`.** The rewritten nodes sit at the `[`. The prototype offered `s[i]` in `sum += s[i];` as a variable and refused it in `s[i] *= 2;`, as for an array element; keep both in `tests/project/test_vscode.sh` if it already tests extraction of a subscript, else check by hand with `cove check --extract`.

---

## Critical Files

- [src/sema/check_expr.cpp:77-95, 280-312, 1235-1290](../src/sema/check_expr.cpp#L77): `is_std_str`, `converts_to_str`, `check_conversion`, `convert_literal_to_str`, `index_type`: the precedent and the hooks.
- [src/backend/c_printer.cpp:30, 335, 411, 889, 984](../src/backend/c_printer.cpp#L30): `str_literal_text`, `check_site_text`, `call_text`, `expr_text`, `initializer_text`.
- [src/sema/check_impl.cpp:45, 377](../src/sema/check_impl.cpp#L45): `is_lvalue`, `member_call_type`.
- [src/sema/index.cpp:1400, 1587](../src/sema/index.cpp#L1400): `callee`, `spells`.
- [lib/std/slice.cove](../lib/std/slice.cove), [lib/std/test.cove:111](../lib/std/test.cove#L111) (`_print_failure`, a failure path given the caller's place).
- `docs/spec.md` 7.7, `research/language-slices.md` sections 4 to 6.

---

## Non-Goals

- **`x[a:b]`:** plan language-slices-subslicing.
- **Slice versions of std's pointer-and-length APIs:** plan std-slice-apis.
- **`List`, `SmallList` or `String` with `[]`:** it needs a general `ops::Index`, which needs traits with associated types (spec 8.7).
- **A debugger printer for `Slice`:** `editors/vscode/debugger/` prints `Str`, `String`, `List`, `SmallList` and `Error`; a `Slice` printer is separate work.
- **Lifetimes beyond one `return`:** a slice stored into an object that outlives its array is not tracked, as C's pointers are not.

---

## Notes

[^prototype]: The prototype, built in a worktree of `main` at ec27e642 and discarded, implemented every step here but the undecayed spelling and the twin-first order in `call_text`. Measured with `## Verification`'s formulas: 244 added lines, 161 code, 35 removed; of these, the scope test and the `?:` conversion, added after the user's answers of 2026-12-10, are 36 and 21, measured in the same worktree. The first 208 and 140 were across `ast.h` (6), `check_internal.h` (20), `check_expr.cpp` (117), `check.cpp` (7), `check_results.cpp` (34), `check_compose.cpp` (4), `check_impl.cpp` (4), `c_printer.cpp` (46) and `index.cpp` (5). With it, every `tests/run` program printed its `expected.txt`, every `tests/errors` and `tests/diagnostics` test passed, `cove check --tests` of `tests/std` passed, and `cove test --filter slice` failed only the old debug-only abort test, whose text changes here. `make` with clang-tidy built it. The report estimated about 110 code lines; the refusals' notes, the dangling check and the twin are the difference.

[^one-function]: Separate hooks for slices beside `convert_literal_to_str` would need a second call at each of the six places and a second recursion through `?:` and parentheses. One function keeps the places in one list, which is what spec 7.14 promises: the same places as 7.7.

[^union]: The report proposed a call of `as_const()`. A call needs `std::slice`'s impl in scope where the conversion happens (spec 3.5), so an implicit conversion could fail with an error naming a method the user did not write, and its copy must be registered for each element type. A brace list of `w.data` and `w.len` evaluates `w` twice. The union evaluates `w` once, needs nothing in scope, and compiles to nothing; it passed the strict C flags of `tests/run.sh`.

[^dangling]: The report proposed refusing an array member of a call's result only outside an argument, since it lives until the end of the full expression. Refusing every array that is not an lvalue is one rule instead of two, and costs only the rare `total(make().items)`, which a variable fixes. A returned slice of an automatic array is the one dangling case visible inside one function that C compilers warn about for pointers; the others are left as they are for C's pointers.

[^rewrite]: Checking `s[i]` as an `Index` with its own fields would repeat `member_call_type`'s method lookup, impl scope (3.5), receiver kind, generic copy recording (`generic_call_type`, `note_impl_call`) and const-receiver check. Rewriting into `*s.at(i)` with a `Unary` node was tried first: chains (`p?.s[i]`) walk `Member`, `Call` and `Index` nodes only, so the `*` would have hidden the `?.` from `chain_tests`. `s.at(i)[0]` keeps the walk unbroken, and the prototype printed `p?.s[1] ?? -1` correctly for a null and a non-null `p`.

[^twin]: The place must reach the check, which runs inside `at`'s copy, a function shared by every call. C has no caller-location parameter, and `__LINE__` inside the copy names `slice.cove`. The options were a hidden parameter on `at` itself, which the checker would have to leave out of its argument count; a check printed at the call site, which evaluates the slice twice unless it is a plain name; or a second method that takes the place, chosen because it is ordinary Cove code and the printer only swaps the callee and adds two constant arguments. In a loop the constants are used only on the cold path, so the check costs what the report measured.

---

## Implementation Notes

Deviations from the plan's code, each needed for a correct result or for the budget:

- **No `op_loc` on the made `Member`.** The plan's rewrite set `member->op_loc = expr->loc`. `op_loc` is read only by the index's `dot` records (`Indexer::dots`), which would then put a `.` record at the `[` of every `s[i]`; left unset, the made node writes none, and the line is saved.
- **The literal branch of `convert_to_item` tests `element == nullptr`.** With the plan's first test widened to "neither `Str` nor a slice target", a string literal passed for a `Slice<const char>` would have reached the literal branch and been recorded as a `Str` (`Expr::str_literal`); the test keeps a literal for a slice target unconverted, so it gets the conversion error and the literal note.
- **`converts_to_slice` looks through parentheses for a string literal.** `fills_whole` passes a brace list item as written, and `is_lvalue` calls a parenthesized literal an lvalue, so `{ ("ab") }` for a `Slice<const char>` member would have been taken as filling it whole.
- **`slice_element` checks the instance has its one type argument,** so the generic's own tag, which has none, is no slice.
- **`fills_whole`** tests `is_std_str(aggregate) ? converts_to_str(value) : …` so the line fits 120 columns; the meaning is unchanged, since a `Str` is no slice.
- **Doc comments were shortened** (`Expr::converted_from`, `converted_slice_text`, `convert_to_item`, `reject_dangling_slice`, `is_automatic`) and `convert_value` calls `slice_element(target)` twice rather than keeping a local, to keep within the budget.
- **`docs/std/slice.md`** names no `_index_failed`: internal `_` names stay out of the reference pages ([.agents/ssot/std-internal-names.md](../../.agents/ssot/std-internal-names.md)), so the page says std::slice has a C file for the function that reports an index past the end.
- **The helper in `tests/std/source/slice_test.cove`** is `indexed_sum`, since the file already has a `sum_of`.
- **The `## Expected Behaviour` run program** uses `counts = { 1, 2, 3 }` for `argc > 5 ? all : counts`, so that line sums to 6, not 10.

Manual checks (2026-12-10):

- `cove query callers Slice::at main.cove`, with `x += s[1];` on line 9, prints `main.cove:4:5: function main: calls on line 9`.
- `cove check --extract variable:…` offers `s[1]` in `x += s[1];` and refuses it in `s[1] *= 2;` with the message an array element gets.
- Assembly: `total` summing `s[i]` and summing `s.data[i]` up to `s.len`, `[[gnu::noinline]]`, called with a length from `argc`, are 40 instructions each with no `call`. `--release` needs a project, so the single file was built with `--cflag -O2 --cflag -DNDEBUG`, the release profile's `cflags` and asserts setting, without its link-time optimization.
- The spec's whole-file example prints `17 12`.

Audit round 1 fixes, each with the rule it restores and the places that read it:

- **A `?:` with a qualified slice branch keeps its type.** `branches_type`'s slice block compared the branches' types with `common_slice`'s by pointer, so a `const Slice<int>` branch made the `?:` unknown with no error. It now compares with `same_type`, which ignores top-level qualifiers, as the `?:` of two compatible structs already did on `main` (C23 6.5.15). Readers: `conditional_type`, and `convert_to_item`'s `?:` branch; a branch that did not convert keeps an array or another slice type, which `same_type` still tells apart, so an error still leaves the `?:` unknown.
- **Two arrays that do not convert get a note at each branch.** `note_slice_refusal` on a `?:` that kept C's pointer type, which happens only when neither branch converted, since one that converted makes the `?:` a slice through `common_slice`, notes each branch at its own place, so `take(c ? l1 : l2)` with `long` arrays names the element type, not a pointer. A `?:` of slice type that does not convert to its target gets the one note at the `?:` (round 2 fix: round 1's recursion also ran on a slice-typed `?:`, and noted a branch that had converted).
- **A parameter is automatic.** `is_automatic` also takes a name bound to a parameter (`LocalRef::param`), whose storage is automatic (C23 6.2.1, 6.2.4), so `return s.items;` with a by-value struct parameter `s` is the dangling error. A parameter declared as an array is a pointer and never converts, so only members of struct parameters reach this.
- **The abort's place is tested:** both abort tests of `tests/std/source/slice_test.cove` expect `slice_test.cove:<line>:` before the message.
- To stay in the budget, `converts_to_slice` and `note_slice_refusal` read `expr->sem` and `value->sem` without a local.

Not fixed, from round 1's ADVISORY list: the `[` index record stands on `spells()` rather than a flag on the made node (no other unspelled method-call member exists); `i[s]` stays the C compiler's error (a recorded gap); the `[` record and `cove query callers` are checked by hand only. The non-integer and negative constant indexes of that list are refused now, below.

User decisions of 2026-12-10, after the three rounds, on the FOUND LATER findings of rounds 2 and 3 and the index advisory, with the budget raised by the lines they need:

- **A `?:` with a slice branch waits for its slice target**, as a literal beside a `Str` does. `conditional_type` gives it `common_slice`'s type, or a reported type it cannot tell where there is none, converts no branch, and keeps it in `_slice_conditionals`. Under a slice target, `convert_to_item` takes it off the list and converts each branch by `convert_value`, which reports a branch that does not convert at the branch, with the type it was written with, and its note, a pointer's included; the `?:` then has the target's type, or none. `settle_slice_conditionals`, after `report_literals_beside_str` at the module's end, converts the branches of each `?:` still waiting to `common_slice`, or reports C23 6.5.15's error where there is none. `branches_type` lost its slice block, and `note_slice_refusal` its recursion into a `?:`, which round 1 added for two arrays: each array branch is now converted and noted by itself. `common_slice` returns null for a null type, which the clang analyzer asked for once `conditional_type` called it before `branches_type`'s checks.
- **A slice's index is an integer, and no negative constant,** or an error at compile time, from `check_slice_position(position, what)`, which `x[a:b]`'s bounds can call with `what` naming a bound; it reports only, and `index_type` makes `s.at(i)[0]` either way, so the rest of the expression is still checked.
- Tests: `tests/diagnostics/slice_conversions` gained `take(c ? sl : a)` (one error, at `sl`), `take(c ? a : ca)` (at `ca`), an array and a slice beside a pointer (the pointer note at the pointer), a `?:` with no slice target settled to `common_slice` and one settled to C's error, and `s[d]` with a `double d` and `s[-1]`; `neither`'s two `long` arrays now get an error each, at each branch.

Fixes after the review of these changes (round 1), with the tests that were missing first: `tests/run/array_slices` prints a nested `?:` with no slice target, as a receiver and as an index base, and a `?:` as a brace list item, and a slice from a comma expression; `tests/diagnostics/slice_conversions` checks `?:` items of brace lists and designators and slice `?:`s under a `Str` target, with and without a common slice.

- **A nested `?:` converts once.** `settle_slice_conditionals` settled the inner `?:` first, then converted it again for the outer one, so an array branch's `converted_from` became the inner slice type and printed as the union read of an array, with a length of 0. It now settles the last `?:` on the list, the outermost of a nesting, through `convert_to_item`, which takes every `?:` it reaches off the list.
- **A slice `?:` under a `Str` target keeps its type.** `convert_to_item`'s `Str` path typed the `?:` again by `branches_type`, which no longer knows slices, and reported C's null-pointer-constant error for `takes(c ? s : a)`; it now types again only a `?:` that is not waiting for a slice target, so the error is `cannot convert 'struct Slice<int>' to 'struct Str'`, at the `?:`. A `Str` target, or any other known target that is no slice, ends the wait of the `?:` and of each `?:` inside it, by `end_slice_wait` (user decision of 2026-12-10, after round 3, on `Str`; its review found the same double report under an `int` target and for a `?:` nested under a `Str` one): a `?:` with a slice type gets the one error of converting it, so `c ? s : "lit"` is one error at the `?:`, and one without, `c ? s : p`, gets C23 6.5.15's error there, from `branches_type` (round 2 fix: round 1's fix took the `?:` off the list without that error, which left `takes(c ? s : p)` to the C compiler; round 2's kept it waiting, which also reported the literal of `c ? s : "lit"` against `Slice<int>`).
- **A comma expression converted to a `Slice<const T>` is parenthesized** in the union's brace list, which took `(n++, s)` as two items (round 2, found later; `converted_slice_text`).
- **The two waiting lists meet.** A `?:` can wait for a `Str` target, with a literal beside a `Str` (`_literal_beside_str`), inside one waiting for a slice target (`_slice_conditionals`). `end_slice_wait` first ended the outer wait without passing its target on, so `Str x = c ? (c ? t : "a") : s;` reported the inner literal as having no `Str` target. The invariant now: a target that ends a `?:`'s wait reaches its branches. `end_slice_wait` takes `common_slice` first, then converts both branches to the target through `convert_to_item`, which converts a literal `?:` inside and ends the wait of a slice `?:` inside, and reports C23 6.5.15's error, `Str` beside `Slice<int>` there, only where there was no common slice. A slice target's per-branch path also takes the `?:` off `_literal_beside_str`, since its branches are judged there, which removed a third, stale error for `Slice<int> z = c ? (c ? t : "a") : s;` (review of the whole stack, 2026-12-11; both shapes in `slice_conversions`).
- **A `?:` is a whole brace list item for a slice.** `fills_whole` judged it by its type before its target, so `{ c ? sl : a }` for a `Slice<int>` member got the brace elision error; it now takes any `?:` for a slice member, which `convert_to_item` converts branch by branch.

Advisories not acted on: under a slice target every `?:` converts branch by branch, `take(c ? 1 : 2)` included, which spec 7.14 now says; the waiting `?:`'s reported type carries a reason that is never printed, as the literal beside a `Str` does; the raised budget is in the plan's `Budget` line and `## Verification` too.

User decisions of 2026-12-11 on the ADVISORY items of the review of the whole slices stack, each with its rule, tests first:

- **A `void` target does not end a slice `?:`'s wait** (`convert_to_item`'s guard, `is_void` beside `is_unknown`), so `return c ? s : a;` in a `void` function converts as with no target and the C compiler's error is the one for the returned value; `tests/project/test_slice_scope.sh` builds it, since only the C compiler reports a value returned from a `void` function.
- **An array of unknown element type, reported where it is declared, gets no conversion error** (`check_conversion` judges none) and so no slice note: `Slice<int> s = arr;` with `Nope arr[3]` gives only `'Nope' is not a declared type`.
- **Qualifiers (option B):** an array or a `Slice<T>` converts to a slice of `T` with any qualifiers added, as C23 6.5.16.1 converts `T *`, by `adds_qualifiers`, which `converts_to_slice` and destructuring share; `common_slice` already took the union of the branches' qualifiers, so the `?:` type and the conversion agree (`c ? s : vs` with `volatile int vs[3]` is a `Slice<volatile int>`). The refusal note says qualifiers such as `const` may be added.
- **A destructured value is a conversion place:** `convert_destructured` passes a `Slice<T>` for a slice element or target of `T` with qualifiers added and notes a refusal by `note_slice_type`, the type-only half of `note_slice_refusal`; a destructuring declaration's element records its type on `Decl::sem`, and the emitter's `destructured_text` reads a value whose slice type differs from its target's through `slice_union_text`, the union `converted_slice_text` prints too.
- **No slice conversion for an `[[exact]]` parameter:** `check_call_arguments` calls `convert_to_item` for an exact parameter only when it is no slice, so an array or a `Slice<int>` for an exact `Slice<const int>` gets 7.13's error, while a literal still converts to `Str`.
- **Settle order:** `report_literals_beside_str` and `settle_slice_conditionals` run after each top-level group, since a `?:` meets its target within its statement; `settle_slice_conditionals` goes front to back and skips a `?:` in the branches of a listed one with a common slice, which converts it, so a `?:` converts once and errors print in line order.
- **`*&a` is `a`** for `is_automatic`, so `return *&a;` of a local array is the dangling error.
- **Left to branch 2:** naming a returned pointer "the pointer would outlive the array it points into", since only branch 2's receiver following brings a pointer to `reject_dangling_slice`; here every value it judges is a slice converted from an array.

Fixes of 2026-12-11 after the second round of the stack review, each with its rule, tests first:

- **The emitter reads a destructured value through the union by the checker's rule:** `destructured_text` takes it only where `adds_qualifiers` holds for the two slices' elements and the types differ, as `convert_destructured` passes it; it took any two different tags, so an `enum Small : int8_t` value destructured into an `enum Big : int64_t` read -1 as 255. `slice_element` and `adds_qualifiers` moved to `sema/types.h` (`types.cpp`) so the emitter shares them; `tests/project/test_slice_scope.sh` destructures one enum into another, by a declaration and an assignment, outside `tests/run`, whose strict flags make the C compiler's enum-conversion warning an error.
- **`_Atomic` is no added qualifier:** `adds_qualifiers` requires `_Atomic` the same on both elements, since an atomic type is no qualified version of its type and may differ in size (C23 6.2.5), so `Slice<_Atomic struct Three> t = plain;` is an error with the note, which now says `_Atomic` cannot be added; `common_slice` adds the other branch's qualifiers but `_Atomic` (the third round's fix below). Spec 7.14 says so and narrows the lowering's 6.2.5 citation to non-atomic qualifiers.
- **An exact slice parameter's argument is spelled as written:** `check_exact_argument` spells the leaf undecayed where the parameter is a slice, as `check_conversion` does, so `exact_read(a)` says `'int[2]'`.
- **Settle per statement:** `check_stmt` runs `report_literals_beside_str` and `settle_slice_conditionals` after its own expressions and before the statements inside, since a `?:` meets its target within its statement; `check_module` still runs them after each group for `?:`s outside function bodies. Errors come in line order, as `slice_conversions`' `line_order` checks with an error on the next line, and so does a literal beside a `Str` that no target converted, which `conditional_branch_types`' expectation now lists in line order.
- **Tests:** each function of `tests/run/array_slices` has its own doc comment again.

Fix of 2026-12-11 after the third round of the stack review, test first:

- **An atomic element beside a plain one gives the first slice's type:** `common_slice` gave such a `?:` no slice type, so `c ? at : xs`, with `Slice<_Atomic int> at` and `int xs[2]`, said that `xs` decayed to a pointer was no null pointer constant, and `c ? si : at` that the two slice types were not allowed together. It now merges the other element's qualifiers but `_Atomic`, so the other branch gets its conversion error and the note that `_Atomic` cannot be added: `xs` to `Slice<_Atomic int>`, `at` to `Slice<int>`; `c ? lo : xs`, with `Slice<long> lo`, is `xs` to `Slice<long>` as before. `slice_conversions` checks the three; its `c ? plain : atomic` is now `atomic`'s conversion error. `same_type`'s doc comment is back above it. The code shrinks by 1 line, 3 in all.

Size, by `## Verification`'s formulas: 445 added lines in `src/` (budget raised from 260 to 448, now lowered to 445), 279 of them code (budget raised from 170 to 280, now lowered to 279); the decisions of 2026-12-10 and their review fixes need 85 lines, 54 of them code, those of 2026-12-11 87 more, 50 of them code, and the second review round's fixes 17 more, 6 of them code, and the third round's fix 3 fewer, 1 of them code.
