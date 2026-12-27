---
depends-on: [integer-to-pointer-error, pointer-subscript-notes]
---

# Wrong Pointer Type Error — Implementation Plan

## Overview

`cove check` accepts a pointer to one type where a pointer to another is expected, and the C compiler only warns:

```cove
int f(int *p) { return *p; }
int main() { char c = 'c'; char *s = &c; return f(s); }
```

After this plan, Cove reports it at the value, everywhere a value converts as if by assignment. `f((int *)s)` is the way to write it on purpose.

The rule extends `Checker::judge_conversion` ([src/sema/check_expr.cpp:3335](../src/sema/check_expr.cpp#L3335)), which answers how one type converts to another, and `Checker::check_conversion` ([line 556](../src/sema/check_expr.cpp#L556)), which reports it. No consumer changes.

**Budget (hard): `src/` grows by at most 60 lines net,** lines added minus lines removed, comments and blank lines included. The prototype has 74 added and 25 removed, so 49 net. The rest is for wrapped lines and doc comments. If the limit is missed, stop and report.

Line numbers are those of `feature/integer-to-pointer-error` at `6d065f24a`, which holds `pointer-subscript-notes` too. The prototype was written one rebase earlier, before those notes were below it.

---

## Architecture Decisions

**Decided by the user (2026-12-27):**

- About an integer where a pointer is expected: "Should be an error, unless explicitely cast to the correct pointer type."
- Asked whether a pointer of the wrong type, such as a `char *` where an `int *` is expected, should be an error too: "Yes, make the wrong pointer type an error too."

Everything else below is a plan choice, open to change.

### The rule is C's compatibility

A pointer converts without a cast only to `void *`, from `void *`, or to a pointer to a compatible type (C23 6.5.17.2, 6.2.7). `compatible` in `src/sema/types.cpp` already answers this for `?:`, comparisons and structures, so no new list of types is written.

| Written | Result |
|---|---|
| `char *` → `int *`, `S *` → `P *`, `int *` → `int **`, `int **` → `void **` | error |
| `char *` → `unsigned char *`, `int *` → `unsigned *`, `"abc"` → `unsigned char *` | error |
| `long *` → `long long *`, `uint64_t *` → `unsigned long long *` | error |
| `int (*)[3]` → `int *` or `int (*)[4]`; `int *` ↔ `atomic int *` | error |
| `int (*)(const int *, const int *)` → `qsort`'s comparator type | error |
| `void *` ↔ any object pointer, `NULL`, `nullptr`, `int *` → `const int *` | valid |
| `int64_t *` → `long *` on Linux, `size_t *` → `unsigned long *` | valid: one type |
| an enum's pointer ↔ its underlying type's pointer; `int (*)[3]` → `int (*)[]` | valid |
| `void *` ↔ a function pointer | silent, as clang and `==` are |

A pointer that differs only in sign is refused like any other. C counts `char`, `signed char` and `unsigned char` as three types.[^sign]

### Where the rule belongs

`judge_conversion` says "Yes" to every pair of pointers today. It asks a new function, `pointers_convert`, instead. Three users of `judge_conversion` get the rule from it:

- `check_conversion`, for every conversion as if by assignment;
- `broken_need` ([src/sema/check_copies.cpp](../src/sema/check_copies.cpp)), for a copy of a generic body;
- an argument for a header's transparent union, each of whose members is judged like a plain parameter.

The precedent is the pointer beside a number, in the same function ([its plan](implemented/integer-to-pointer-error.md)). The new error shares its condition, its cast example, its note about `&` and its question about macros.

### Qualifiers below the first level stay the C compiler's

`char **` → `const char **` stays clang's warning. The user kept that choice on 2026-12-25: an error there would refuse `strtol(s, &end, 10)` with a `const char *end`. So `pointers_convert` leaves out qualifiers at every level. The lost-`const` rule still judges the first level.

### A type parameter is judged in each copy

`int *q = p;` with a `T *p` is right for `T` = `int` and wrong for `char`. Where a pointee holds a type parameter and the two types as written are not compatible, `judge_conversion` sets `undecided`, and `check_conversion` records the `CopyNeed` it already records for shapes. Each copy judges it with its own types.

A pointer to another instance of one generic, `Pool<T> *` → `Pool<int> *`, keeps its own error in the body (user decision, 2026-12-18), and records no need.

### Vectors keep spec 7.11's rule

Spec 7.11 already says which vectors convert to each other, also behind pointers. `long<2> *` → `long long<2> *` is valid there. `pointers_convert` therefore says "Yes" to two vectors, whose lanes `shape_rule` has judged. Without this, `long long<2> *m = &mask;` with `auto mask = v < v;` would be a false error.[^mask]

### Where Cove cannot tell, it says nothing

A pointee of unknown type, such as `auto n = __builtin_clz(1u);` and `&n`, is left to the C compiler, without a warning about the reason. An argument of a function-like macro is too. An assignment beside a macro asks `as_c_reads` before it reports, so `DROP(p = c)` with `#define DROP(x) 0` stays valid.

clang only warns about pointers, so that question must read its warnings: `as_c_reads` gets the operator name `"pointers"`, which is one of the stricter questions, and `STRICTER` gets the beginnings of clang's two messages.

### The message

```text
main.cove:2:51: error: cannot convert 'char *' to 'int *': a pointer converts only to 'void *' or a pointer to a compatible type without a cast, as in '(int *)s' (C23 6.5.17.2)
```

- Where the conversion also drops a qualifier, this error stands alone and shows no cast, which would hide the lost `const`. This closes `gap:const-and-another-type`.
- `strtol(s, end, 10)` with a `char *end` gets the existing note `the address of 'end' is '&end'`.
- `int *p = &array;` and `int *p = &q;` with an `int *q` get a new note: `without the '&', the value has the type 'int *'`.
- `source_type` spells no function pointer or pointer to an array, so those errors show no cast.

### Change Signature refuses a function pointer it would break

Adding a parameter to `dbl` while `int (*fp)(int) = dbl;` exists is listed in a dialog today, and the changed program then does not compile. The extension refuses a change that gives `cove check` a new error, so it now refuses this one and names the line. That follows from the rule; the extension's code does not change.

---

## Public API

No export changes. One private member of `Checker` in [src/sema/check_internal.h](../src/sema/check_internal.h), beside `judge_conversion`:

```cpp
Compatibility pointers_convert(const SemType *to, const SemType *from);
```

---

## Internal Structure

```cpp
/**
 * How the pointer `from` converts to the pointer `to` (C23 6.5.17.2), qualifiers but `atomic` aside at every level: one
 * lost at the first is check_conversion's to report, one below it the C compiler's.
 */
Compatibility Checker::pointers_convert(const SemType *to, const SemType *from) {
    if (is_void(to->base) || is_void(from->base)) {
        return Compatibility::Yes;
    }

    bool atomic = false;

    while (!atomic && is_pointer(to) && is_pointer(from)) {
        to = to->base;
        from = from->base;
        atomic = ((to->quals ^ from->quals) & QUAL_ATOMIC) != 0;
    }

    // Two vectors convert by their lanes' values, which shape_rule judged (spec 7.11), at any level.
    bool vectors = to->kind == SemKind::Vector && from->kind == SemKind::Vector;

    return atomic    ? Compatibility::No
           : vectors ? Compatibility::Yes
                     : compatible(_types.without_quals(to), _types.without_quals(from));
}
```

`void` is looked for at the first level only, so `int **` → `void **` stays an error.

In `judge_conversion`, a new row after the one for structures, and the type parameter's case before `if (!members)`:

```cpp
: is_pointer(to) && is_pointer(from) ? pointers_convert(to, from)

// Which type a `T *` points to, a copy decides. `shaped` is a broken shape rule, neither None nor Undecided.
if (found != Compatibility::Yes && !shaped && is_pointer(to) && is_pointer(from) &&
    (holds_param(to) || holds_param(from))) {
    undecided = true;
    found = Compatibility::Yes;
}
```

In `check_conversion`:

```cpp
bool pointers = is_pointer(to) && is_pointer(from) && rule != ShapeRule::Vector && rule != ShapeRule::Lanes;
bool judged = (is_record(to) || is_record(from) || pointers) && !param && !is_void(to) && !unknown_element;
…
bool instances = other_instance_pointers(to, from);   // before the CopyNeed, recorded for `undecided && !instances`
bool dropped = …;                                     // the lost qualifier's present condition, now named
bool wrong = pointers && !instances && compatibility == Compatibility::No;
```

- The lost-qualifier branch runs for `dropped && !wrong`. Its `only_quals` becomes `compatibility == Compatibility::Yes && !undecided`, so its own call of `compatible` goes away.
- `note_unknown` is not called for `pointers`.
- `apart` gets `wrong ||` as its first term. The early return becomes `(!apart && (pointers || compatibility != Compatibility::No)) || (assigned && as_c_reads(nullptr, wrong ? "pointers" : "") != nullptr)`.
- `cast` is `is_pointer(to) && (is_integer(from) || (wrong && !dropped)) && written != nullptr`.
- The new note comes after the one about `&n`, where `written` is `&x` outside a macro and the decayed type of `x` is a pointer to the target's pointee.
- The error returns true, as the one beside a number does.

---

## Ordered Implementation Steps

1. **Tests first.** Write these, run `make test ONLY='diagnostics/pointer_types run/pointer_types'`, and see the first fail on the missing errors. The second passes already and guards valid code.
    - `tests/diagnostics/pointer_types/`: `main.cove`, `types.h` and `expected.txt`, with the error rows of Expected Behaviour.
    - `tests/run/pointer_types/`: `main.cove`, `types.h` and `expected.txt`, with the valid rows, compiled without a warning.
2. **`src/sema/check_expr.cpp`, `src/sema/check_internal.h`:** add `pointers_convert`, change `judge_conversion` and `check_conversion`, and update their doc comments. `CopyNeed`'s comment in `check_internal.h` says that a need with `value` also covers pointers to another type.
3. **`src/sema/check_copies.cpp`:** in `broken_need`, a pointer `target` gets the message's rule text before the transparent union's. Put the text in one constant beside `MATRIX_CONVERSION_RULE`, which both messages use.
4. **`src/sema/check_operands.cpp`, `src/sema/c_questions.cpp`:** `"pointers"` joins `"branches"` and `"lanes"` in `as_c_reads` and its doc comment. `STRICTER` gets `"incompatible pointer types"` and `"assigning to '"`, the start of clang's warning about a sign.
5. **`TRANSPARENT_UNION_RULE`** names the pointer rule beside the others.
6. **Existing tests.** Check each difference before accepting it:
    - `tests/diagnostics/lost_qualifiers`: lines 121 and 122 get the new error. Change the comment above them.
    - `tests/diagnostics/matrix_types`: line 121 gets the new error.
    - `tests/diagnostics/transparent_unions`: the rule's longer text.
    - `tests/project/test_transparent_unions.sh`: an `unsigned *` for a union of `int *` and `long *` is now Cove's error. Change the comment and the expected text.
    - `tests/project/test_vscode.sh`: the row that adds `int k = 1` to `dbl` expects the refusal. A new row changes a function whose only other use is behind a cast, `(void *)f`, so that the dialog's line for "a use that is not a call" keeps a test.
7. **Known gaps in `tests/gaps/`.** Remove or change the case and its entry in `.agents/ssot/` together, then write the outputs with `python3 tests/gaps.py build/release/cove <file> --write` and read the difference.

    | File | Case | Change |
    |---|---|---|
    | `conversions.txt` | `pointer-to-another-type`, `const-and-another-type` | remove, closed |
    | `conversions.txt` | new `pointer-type-in-a-macro` | `SET(p, c)` and `TAKE(c)`, left to clang |
    | `conversions.txt` | new `pointer-type-of-untold-pointee` | `int *p = &n;` with `auto n = __builtin_strlen("a")` |
    | `std-thread.txt` | `plain-pointer-for-atomic` | remove, closed |
    | `generics.txt` | `conversion-in-a-copy` | remove, closed, also in a brace list |
    | `matrix-types.txt` | `matrix-pointer-conversions` | take out `three`; the macro part stays |
    | `macro-calls.txt` | `argument-with-an-untold-type-below-a-pointer` | read the new output; keep only what stays the C compiler's |
    | `vector-types.txt` | `mask-of-a-comparison` | use `long<2> *` for the mask, which clang still warns about |
    | `line-mapping.txt` | `method-chain-in-a-macro-argument` | it needs any clang warning in the chain: use `char **` for a `const char **` |
    | `editor-refactoring.txt` | `inline-null-pointer-constant` | the last `cove check` now prints the error; the gap stays |

8. **Documents,** as listed under Documentation Impact.
9. Run the checks of Verification.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/check_expr.cpp`, `check_internal.h`, `check_copies.cpp`, `check_operands.cpp`, `c_questions.cpp` |
| Create | `tests/diagnostics/pointer_types/main.cove`, `types.h`, `expected.txt` |
| Create | `tests/run/pointer_types/main.cove`, `types.h`, `expected.txt` |
| Modify | `tests/diagnostics/lost_qualifiers/`, `matrix_types/`, `transparent_unions/` |
| Modify | `tests/project/test_transparent_unions.sh`, `tests/project/test_vscode.sh`, and `tests/project/fixture/` if the new row needs a function |
| Modify | `tests/gaps/conversions.txt`, `std-thread.txt`, `generics.txt`, `matrix-types.txt`, `macro-calls.txt`, `vector-types.txt`, `line-mapping.txt`, `editor-refactoring.txt` |
| Modify | `docs/spec/7-1-supported-c.md`, `docs/rationale/supported-c.md`, `docs/from-c/c-that-cove-rejects.md`, `docs/editors/refactoring.md` |
| Modify | `architecture/4-type-checker.md` |
| Modify | `.agents/ssot/conversions.md`, `README.md`, and the files of the changed gaps: `std-thread.md`, `generics.md`, `matrix-types.md`, `macro-calls.md`, `vector-types.md`, `editor-refactoring.md` |

---

## Expected Behaviour

**The bug.** The program in the Overview: `cove check` prints nothing today, and must print the error under The message.

**The places.** `char *` for `int *` is an error, and `void *` for `int *` is valid, in each: argument, initializer, `=`, `return`, a brace list item with and without a designator, an array element, a value of `return a, b;`, a destructured declaration and assignment, a call through a function pointer. A destructured value shows no cast.

**The types.** Every row of the table under The rule is C's compatibility, and:

| Written | Result |
|---|---|
| `int *g = grid;` with `int grid[2][3]`; `int (*w)[3] = array;` | error; the second with a note naming `&array` |
| `int *p = &array;`, `int *p = &q;` | error, with the note about the `&` |
| `int *i = u;` with a `const unsigned *u` | one error, no cast shown |
| `handler h = kr;` with `void kr()`, and `h = main` | error, no cast shown |
| `handler h = die;` with a header's `_Noreturn void die(int)` | valid |
| an opaque `struct fwd *` for `struct fwd *`, and an `int *` for it | valid; error |
| `long long<2> *m = &mask;` with `auto mask = v < v;` on two `double<2>` | valid |
| `float *p = &v;` with a `float<4> v` | error |
| `const char **q = argv;`, `execv("x", cargv)` with a `const char *cargv[]` | clang's warning, as today |

**Macros,** with `#define ID(x) (x)`, `DROP(x) 0`, `SET(a, b) a = b`:

| Written | Result |
|---|---|
| `ID(p = c)`, `ID(c = u)` with an `unsigned char *u`, `int *q = ID(c);` | error |
| `DROP(p = c)`, `DROP(c = u)` | valid |
| `SET(p, c)` | clang's warning |
| `l = ID(n ? i : c);` with three pointer types | the error of `?:`, as today |

**Generic bodies:**

| Body | Copy | Result |
|---|---|---|
| `int *q = p;` with `T *p` | `T` = `int` | valid |
| the same | `T` = `char` | error at the use that makes the copy, with a note at the conversion |
| `void **v = pp;` with `T **pp` | `T` = `int` | error |
| `Holder<T> h = { &n };` with an `int n` | `T` = `char` | error |
| `const T *q = p;`, `void *v = p;` with `T *p` | any | valid |
| `Pool<int> *b = a;` with `Pool<T> *a` | – | the instance's error once, in the body |

**C libraries,** valid without a cast: `memcpy`, `read` and `fwrite` with any object pointer, `free`, `malloc`, `pthread_join(t, &result)` with a `void *result`, `signal(SIGINT, SIG_IGN)`, `bind(fd, (struct sockaddr *)&in, len)`, `time(&n)` with a `long n` or an `int64_t n` on Linux.

All are testable by `tests/run.sh`; nothing needs a manual check.

---

## Verification

- `make PROFILE=release`, then `make test ONLY='diagnostics/* run/* errors/* gaps/* docs/* api/*'`.
- `make test ONLY='std* project/test_transparent_unions project/test_vscode project/test_extract project/test_operand_rules project/test_comparison_casts project/test_generic* project/test_vector_types project/test_c_headers project/test_query'`.
- **Compare with clang.** Generate one function per pair of about 50 pointer types, which passes the one to the other, and compare the lines of `cove check` with clang's `-Wincompatible-pointer-types`, `-Wpointer-sign` and `-Wincompatible-function-pointer-types` from a cove without the rule. Cove must report no line that clang accepts. The only lines that clang alone reports are the six with qualifiers below the first level. This is a one-time check, not a test in the repository.[^compared]
- `git diff --numstat` on `src/` from the branch's start: added minus removed at most 60.
- `python3 tools/docs/prose_check.py` on the changed documents.
- `make test-checked` once on the tip of the stack, since `src/` changes.

---

## Documentation Impact

- **`docs/spec/7-1-supported-c.md`:** after the paragraph on a pointer and a number, one with the rule, the valid conversions, a type parameter judged in each copy, and that qualifiers below the first level and a pointee Cove cannot tell are the C compiler's to judge. The paragraph on lost qualifiers no longer says that the message leaves the cast out where the types differ too, but that this error comes instead. The paragraph on Conversions says which conversions are still the C compiler's.
- **`docs/rationale/supported-c.md`:** one bullet after the one on a number for a pointer. clang only warns, the program then reads one type's bytes as another, and `strlen((char *)bytes)` says that this is meant. The Cost paragraph names the cast, which costs nothing at run time.
- **`docs/from-c/c-that-cove-rejects.md`:** a new row: `strlen(b)` with an `unsigned char *b`, `bind(fd, &in, len)` with a `struct sockaddr_in in`, or another pointer of the wrong type → `strlen((char *)b)`, `bind(fd, (struct sockaddr *)&in, len)`; `void *` needs none. It says that a flag such as `-Wno-pointer-sign` does not turn the error off.
- **`docs/editors/refactoring.md`:** the table's row on a use that is not a call takes `(void *)dbl` as its example, and the text below says that a function pointer of the old type refuses the change.
- **`architecture/4-type-checker.md`:** the list under `check_conversion`, the sentence on what `as_c_reads` is asked about, and the one on stricter questions.
- **`.agents/ssot/conversions.md`:** in the summary, the new rule. Under Decisions, dated 2026-12-27, the user's two sentences, quoted, the second with its question. Under Plan choices: pointers that differ in sign, function pointers and `atomic` included; `void *` beside a function pointer silent; qualifiers below the first level left out; each copy judged; vectors by spec 7.11. The gaps as in step 7.
- **`.agents/ssot/README.md`:** the Conversions line gets the rule.

No page under `lib/` or `docs/api/` changes.

---

## Potential Challenges

- **`convert_value` adds notes after an error,** about slices and `(*p)[i]`, since `check_conversion` returns true. The prototype was not tried with the second kind: check that none of them comes with a pointer to another type.
- **The new entries of `STRICTER` are read in every stricter question.** A warning about an assignment around a `?:` lies outside the operator's text, and that assignment has its own error. The row with `ID(n ? i : c)` pins it.
- **`undecided` is an in-out parameter** that several members of a union share. Only set it, never clear it.

---

## Critical Files

- [src/sema/check_expr.cpp](../src/sema/check_expr.cpp): `shape_rule`, `check_conversion`, `judge_conversion`.
- [src/sema/types.cpp](../src/sema/types.cpp): `compatible_as`.
- [src/sema/check_operands.cpp](../src/sema/check_operands.cpp): `pointers_apart`, the same question for comparisons, which also judges qualifiers below the first level; `as_c_reads`.
- [plans/implemented/integer-to-pointer-error.md](implemented/integer-to-pointer-error.md): the precedent.
- [tests/CLAUDE.md](../tests/CLAUDE.md): the kinds of tests and the known-gap cases.

---

## Non-Goals

- **Qualifiers below the first level.** The user kept them out on 2026-12-25.
- **Arguments of function-like macros and of builtins only the C compiler knows.** clang still warns at the Cove line; gap cases record it.
- **`void *` for a function pointer.** `dlsym` needs it, and clang accepts it.
- **A flag or attribute to turn the rule off.** The other conversion errors have none.
- **Advice to use `->`, `*p` or a library function.** Cove cannot tell which is meant.

---

## Notes

[^sign]: Comparisons already refuse `s == b` with a `char *` and an `unsigned char *`, by the user's decision of 2026-12-26, and vectors whose integer lanes differ in sign. clang warns about each such conversion by default. An exception would need a second notion of "compatible" beside C's.

[^mask]: Cove takes the lane mask of 8-byte lanes for `long`, clang for `long long`. The two hold the same values, which is why spec 7.11 lets them convert. The gap `mask-of-a-comparison` records the difference.

[^compared]: The prototype was compared so on 2533 pairs, on 1691 conversions from `auto` variables of about 100 kinds of expressions, and on calls of libc, POSIX, sockets, pthreads, zlib, sqlite3, OpenSSL, expat, libpng, bzip2, zstd and lzma. Cove reported no line that clang accepts, once vectors followed spec 7.11.

---

## Implementation Notes

- **`pointers_convert` goes through arrays as well as pointers.** The plan's sketch went down pointers only. Then `long long<2> (*both)[2] = &masks;`, with an array of the lane masks of a comparison, would have been a false error. The function now also asks `same_lanes` itself, since `shape_rule` judges no vectors behind arrays. A vector of other lanes there is Cove's error too. Qualifiers below the first level are left out behind arrays as well. The loop ends where the two types are of different kinds and leaves the answer to `compatible`: a first version answered No there, which refused `void **p = &address;` with an `address` whose type Cove cannot tell. The `both` and `untold` lines of `tests/run/pointer_types` show the two cases, and the second was seen to fail.
- **The note about `&` does not depend on the cast.** The plan gave `the address of 's' is '&s'` only where a cast is shown. For `const char **p = s;` with a `const char *s`, no cast is shown, since a qualifier is lost too, but the missing `&` is the mistake. The note now comes there as well.
- **A need of a copy asks what C makes of the assignment (audit, rounds 1 to 3).** With `#define OR_NIL(x) (x ? nullptr : nullptr)`, C reads `OR_NIL(p = t)` as `p = (t ? nullptr : nullptr)`, which is valid, but a copy refused it. The plan recorded a `CopyNeed` without the macro question that `check_conversion` asks elsewhere. The first two fixes worked out from the body alone, where the `T` is open, whether a macro regroups or drops the assignment. Each left right errors silent, last where a macro takes another argument apart, as `DOUBLED(p = t, n + 1)` with `((x), n * 2)`. The root cause was that the question was put before its types were known. `list_copies` now asks `as_c_reads` itself once a need breaks, with the copy's types in place of the parameters (`Checker::in_copy`), of the C file that will have the copy (`Place::copied_into`), so C answers as it does outside a generic. The C file matters. Two later audits found that the generic's own module may lack the header of the argument's type, and that the using module may have another macro of the same name. The question therefore has the headers of the using module and the macros of the generic's, by the `module_macros` that the backend already prints around the copy. That function moved from `src/backend/emit_c.cpp` to `src/sema/c_meaning.cpp`, and `close_written_names`, whose names it reads, now runs before the copies are judged. `tests/run/pointer_types/elsewhere.cove` and its twin in `tests/diagnostics` show both directions of both. Invariant: every need is recorded by `add_copy_need`, one of an operator or assignment with what is around it, and a broken one is reported exactly where C has the error too. `stands_in_expansions`, `note_pointers` and `note_copy_need` are gone.
- **Lane counts are not asked about.** Cove spells three lanes as four, so C has one type for `float<3>` and `float<4>` and cannot tell. The error stands beside any macro, as it does outside generics and did before this plan. Where a macro regroups the assignment, that error is wrong (`gap:lane-count-in-a-macro-that-regroups`).
- **What that also changed.** Older false errors about a qualifier lost in such a macro are gone in copies. `SUM * (p == t)` and `ALONE(a == b) + 1` with `#define ALONE(x) x` are errors now, as clang warns of both. The rows from `to_type` to `regrouped` in `tests/diagnostics/pointer_types`, `regrouped` in `tests/run/pointer_types` and `grouped` in `tests/diagnostics/pointer_copies` show these.
- **Copies were compared with clang.** 11 assignments, comparisons and differences in 59 macro shapes were instantiated for four types, and clang read the same expression written out in C. Cove refused nothing that clang takes, and missed no pointer error, but for an argument that a macro puts in a branch of `_Generic`, which Cove leaves to the C compiler outside a generic too.
- **`STRICTER` lists clang's flags (audit).** It listed the first words of clang's messages, beside flags kept in step by hand. Each review found another message or flag that broke the match: the one for two function pointers, one about a `void *` for a function pointer from `-Wpedantic`, one from `-Wincompatible-function-pointer-types-strict`. Now one list of flags gives both the question's pragmas and the warnings that count, by `clang_getDiagnosticOption`. Two messages still need their text: the one for `p < 3`, which has no flag, and the one for a qualifier lost below the first level, which stays clang's warning and shares its flag with one lost at the first (`nested` in `tests/diagnostics/pointer_types`).
- **The question turns its own warnings on.** A build's `-Wno-…` and a header's `#pragma GCC diagnostic ignored` silenced clang's warnings in the question, and with them the errors beside a macro, those of comparisons too, as before this plan outside generics. The first fix kept the flags and pragmas from libclang, and so refused C that a project allows with them, such as an old header under `-Wno-int-conversion`. Now libclang gets them as before, and the question's pragmas follow the headers. The end of `tests/project/test_operand_rules.sh` shows both.
- **A number for a pointer beside a macro** is an error under `-Wno-int-conversion` too, which before this plan silenced it: `-Wint-conversion` is in the list.
- **A flag after `-Xclang` or `-Xpreprocessor`** that `HeaderReader` leaves out, such as `-Werror`, goes with it, which otherwise passed on the next argument.
- **A warning in a declaration hid the error (audit).** The question declares the locals that the expression names, and an error there means that C cannot judge the operator. clang's warnings counted as such errors, so `ID(s + K == p)` was silent with `constexpr int K = sizeof(LENGTH(s));`, whose call clang warns of. `MacroAnswer::Error::warning` now tells the two apart (`declared` in `tests/diagnostics/pointer_types`).
- **`src/` grew by 66 lines net,** 6 over the plan's budget, which the coordinator of the implementation allowed for this list; it is no decision of the user's.
- **What still silences it.** clang has no flag of its own for `p < 3`, so `-Wno-everything` or a header's `ignored "-Weverything"` silences that error beside a macro, as before this plan. So does a macro whose expansion turns the warnings off with `_Pragma` (`gap:pointer-error-under-a-pragma`).
- **`.agents/ssot/editor-refactoring.md` is unchanged,** since its entry on `inline-null-pointer-constant` still holds.
- **The gap `argument-with-an-untold-type-below-a-pointer` is closed,** case and entry. Cove knows the `_Float16 *` that such a call gives, and only the missing rule kept it silent.
- **A new gap, `auto-of-an-atomic`.** The comparison with clang found one line that clang takes and Cove refuses: with an `atomic int n`, clang 20 wrongly gives `auto copy = n;` the type `atomic int`, where C23 6.7.10 gives `int`. Cove follows C23, as it did before this plan, so `atomic int *q = &copy;`, which is no valid C23, is an error, and `int *p = &copy;`, which is, has clang's warning.
- **The comparison with clang** was run again on this rule: 7396 pairs of 86 pointer types, and 12272 conversions of the address of a variable or array element of `auto` or `typeof` type, from 118 kinds of expressions to 52 types. Apart from the gap above, Cove refused nothing that clang takes. clang alone reported qualifiers below the first level, vectors whose lanes hold the same values, such as `long` and `long long` (spec 7.11), and the types of builtins and of `__func__`, which Cove cannot tell.
