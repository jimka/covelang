# Lengths of Arrays in the Generated Declarations — Implementation Plan

## Overview

`sizeof(m::t)` of another module's `int t[] = { 1, 2, 3 };` is clang's error of an incomplete type. Cove knows the length 3, but the module's generated header declares `extern int m__t[];`. After this change every declaration Cove prints ahead of an array's definition states the length: `extern int m__t[3];`.

One case is worse than an error today. `typeof(m::t) x = { 1 };` compiles, Cove takes `x` for 3 elements, and C gives it 1. A slice of `x` then reads past its end without a message.

The change is in the printer of declarations, `variable_declaration_text` ([emit_c.cpp:322](../src/backend/emit_c.cpp#L322)), with one fact recorded by the type checker. It closes `gap:sizeof-of-an-exported-array` and `gap:sizeof-of-an-untold-array-in-a-constant`. It narrows `gap:arrays-that-name-each-other` and `gap:typeof-inside-its-own-array`, and part of `gap:untold-length-of-an-exported-array`, to arrays whose length Cove cannot tell.

**Size budget (hard): `src/` grows by at most 25 lines net,** comments and blank lines included. A working prototype grows it by 22 (43 added, 21 removed).[^prototype] If the change does not fit, stop and report.

Start from commit 95452000c (`feature/macro-table-length`) or a `main` that holds it. Line numbers are those of that commit.

---

## Architecture Decisions

### The declaration states the length

`variable_declaration_text` prints every declaration of a variable ahead of its definition: `extern` in the header, `static` in the `.c`. It is the one place that drops the initializer, so it is the place that must write what the initializer told C. The precedent is Cove's own question to libclang about an exported variable, which already declares it from its checked type with its length ([check_c_names.cpp:379](../src/sema/check_c_names.cpp#L379)).

| Cove | Header today | Header after |
|---|---|---|
| `int t[] = { 1, 2, 3 };` | `extern int m__t[];` | `extern int m__t[3];` |
| `char s[] = "abc";` | `extern char m__s[];` | `extern char m__s[4];` |
| `int g[][2] = { { 1, 2 }, { 3, 4 }, { 5, 6 } };` | `extern int m__g[][2];` | `extern int m__g[3][2];` |
| `int (*fns[])(void) = { f, f };` | `extern int (*m__fns[])(void);` | `extern int (*m__fns[2])(void);` |
| `typedef int Row[]; const Row r = { 1, 2 };` | `extern const m__Row m__r;` | `extern typeof((*(const m__Row *)nullptr)[0]) m__r[2];` |
| `typeof(t) u = { 7, 8, 9 };` | `extern typeof(m__t) m__u;` | the same, now complete, as `m__t` is |
| `int w[4] = { 1 };` | `extern int m__w[4];` | the same |

A typedef of `T[]` has no place for a length, so the declaration takes only the element's type from it.[^typeof-form]

### `Decl::completed` records that the initializer gives the length

The printer needs one fact: the type as written has no length, and the initializer gives it. The checker knows this where it completes the type. A new `bool completed` on `Decl`, beside `is_mocked`, records it when the declaration is checked. The length itself is in `Decl::sem`. No code looks through typedefs or `typeof` to find out.

### The rule that changes, and its readers

The old rule: *an array of no written length cannot be declared ahead of its definition.* The new rule: *only an array whose length Cove cannot tell cannot.* Two places read the old rule from the written type, and both now ask the new fact:

1. `has_unrepeatable_type` ([definition_order.cpp:30](../src/sema/definition_order.cpp#L30)) becomes `is_unrepeatable(const Decl &)`. Its walk over the declarator goes. Every array of a known length is now declared ahead like any other variable, so definitions of arrays need no order among themselves.
2. `name_type` ([check_expr.cpp:1208](../src/sema/check_expr.cpp#L1208)) looks only for `[]` written in the declaration and misses a typedef of `T[]`. It asks `is_completed`.

### A header's own C declaration without a length is completed too

Where an `import c` header declares the same C name compatibly, the module's header prints no declaration of it (`Symbol::c_declared`). For `extern int table[];` in that C file, importers would still have no length. So the module's header prints its declaration for a completed array in any case. C allows the second declaration and combines the two.

### `sizeof` of an array without a length is Cove's error

Some lengths stay untold, such as one that depends on the alignment of an `alignas` object. Another module sees such an array as `int[]`, and slicing it is Cove's error already. `sizeof_type` gives one too, at the developer's line:

```text
main.cove:3:27: error: 'int[]' has no length to give 'sizeof' (C23 6.5.4.4)
```

The same message covers `sizeof` of `extern int u[];` and of a flexible array member, which are clang's errors today.

### Incremental builds

The header changes when the length changes, so every importer compiles again. When only values change, only the array's module does. Today importers that slice the array already compile again, because Cove prints the number into their C.[^slices] The new cost is that importers which use only its elements compile again as well, as in C with `extern int t[3];`.

---

## Internal Structure

`types.h`, after `is_unknown`:

```cpp
/** True for the array type `[]`, which C cannot measure; one of an untold length has a length C knows. */
inline bool has_no_length(const SemType *type) {
    return type != nullptr && type->kind == SemKind::Array && !type->length && !type->untold_length;
}
```

`check_type.cpp`, after `completed_array`:

```cpp
/** True if the initializer of `decl` gives its array the length that its type lacks (completed_array). */
bool Checker::is_completed(const Decl &decl) {
    return decl.init != nullptr && decl_type(&decl)->kind == SemKind::Array && has_no_length(lower_type(decl.type));
}
```

`emit_c.cpp`, `variable_declaration_text`:

```cpp
std::string text = type_text(decl->type, sym.c_name);

if (decl->completed && decl->sem->length) {
    std::string name = sym.c_name + "[" + std::to_string(*decl->sem->length) + "]";
    text = decl->type->kind == TypeKind::Array  // else a name of such a type, which gives only its element's
               ? type_text(decl->type->base, name)
               : "typeof((*(" + type_text(decl->type, "*") + ")nullptr)[0]) " + name;
}
```

`definition_order.cpp`:

```cpp
bool is_unrepeatable(const Decl &decl) {
    const Type *type = innermost(decl.type);
    bool untold = decl.completed && !decl.sem->length;

    return untold || (type->kind == TypeKind::Tag && type->tag->has_body) || type->kind == TypeKind::Inferred;
}
```

`check_expr.cpp`, `name_type`:

```cpp
bool unsized = type->untold_length && sym->module != _at.module && is_completed(*sym->decl);
```

---

## Ordered Implementation Steps

1. **Tests first.** Add the cases of Expected Behaviour to the files it names. Build the unchanged compiler (`make PROFILE=release`), run them, and see each case marked "fails today" fail for the reason given.
2. **`types.h`:** add `has_no_length`. Use it in `completed_array` ([check_type.cpp:531](../src/sema/check_type.cpp#L531)), `note_slice_refusal` ([check_expr.cpp:793](../src/sema/check_expr.cpp#L793)) and `report_pointer_step` ([check_expr.cpp:3045](../src/sema/check_expr.cpp#L3045)) in place of the three tests written out there. Check: `grep -n 'untold_length' src/sema/check_expr.cpp` finds no `!…->untold_length`.
3. **`ast.h`, `check_type.cpp`, `check_internal.h`, `check.cpp`:** add `bool completed = false;` after `is_mocked` ([ast.h:683](../src/parse/ast.h#L683)) with a doc comment, add `is_completed`, and set `decl->completed = is_completed(*decl);` after `decl->sem = decl_type(decl);` ([check.cpp:165](../src/sema/check.cpp#L165)).
4. **`emit_c.cpp`:** change `variable_declaration_text` as shown. In `emit_declaration` ([emit_c.cpp:523](../src/backend/emit_c.cpp#L523)) replace `!sym.c_declared` with `(!sym.c_declared || sym.decl->completed)`, and correct the comment under it, which shows `extern int lib__table[];`.
5. **`definition_order.cpp`, `definition_order.h`:** replace `has_unrepeatable_type` with `is_unrepeatable`, and reword both doc comments: an array whose length Cove cannot tell. Check: `grep -rn has_unrepeatable_type src architecture` finds nothing once step 8 is done.
6. **`check_expr.cpp`:** change `name_type` as shown, dropping `written` and `other`. In `sizeof_type`, after `report_incomplete`, add the error above where `expr->kind != ExprKind::AlignofType && has_no_length(measured) && as_c_reads() == nullptr`, at `expr->loc`.
7. **Gaps**, each entry in `.agents/ssot/` with its case in `tests/gaps/`:

    | Gap | Change |
    |---|---|
    | `sizeof-of-an-exported-array` (`generated-c`) | closed: remove both |
    | `sizeof-of-an-untold-array-in-a-constant` (`generated-c`) | closed: remove both |
    | `arrays-that-name-each-other`, `typeof-inside-its-own-array` (`generated-c`, one entry) | narrowed to arrays whose length Cove cannot tell. Keep the first case, rewritten as below; remove the second case and its name |
    | `untold-length-of-an-exported-array` (`brace-lists`) | in the entry, remove "for an array declared by a typedef of `T[]`", and say that `sizeof` gets Cove's error too. The case stays |

    The rewritten case, with `#define ALO(x) [__alignof__(x)] = nullptr` in a header `aligned.h`, still gets `'a' cannot be declared: …`:

    ```cove
    import c "aligned.h";

    [[export("v")]] alignas(16) int v = 1;
    void *a[] = { &b, ALO(v) };
    void *b[] = { &a, ALO(v) };

    int main() {
        return a[0] == nullptr;
    }
    ```

    Add one line to the decisions of `generated-c.md`: a declaration ahead of an array's definition states the length, so a changed length recompiles the importers (user decision to fix, 2026-12-28; the means are this plan's).
8. **Documents:**
    - `docs/spec/7-4-lowering.md` line 20: in the list of variables that cannot be declared ahead, "an array of unknown length" becomes an array whose length Cove cannot tell. The example `constexpr size_t SPAN = sizeof(spans);` beside `static size_t spans[] = { SPAN };` now compiles; write `static size_t spans[SPAN];` instead, which is still the error.
    - The same page, line 21: a module's header declares an array with its length, `extern int lib__table[3];`, also where only the initializer gives it, and as an incomplete array where Cove cannot tell the length.
    - `docs/spec/7-14-arrays-as-slices.md` line 44: `sizeof` of an array of no length is an error too.
    - `docs/build/compiling.md` line 154: changing the length of an exported array recompiles the modules that include its module's header.
    - `architecture/5-backend.md` line 129: `is_unrepeatable`, and the length in `variable_declaration_text`. `architecture/4-type-checker.md` line 141, where `completed_array` is described: `is_completed` and `Decl::completed`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/types.h`, `src/parse/ast.h`, `src/sema/check_internal.h` |
| Modify | `src/sema/check.cpp`, `src/sema/check_type.cpp`, `src/sema/check_expr.cpp` |
| Modify | `src/sema/definition_order.cpp`, `src/sema/definition_order.h`, `src/backend/emit_c.cpp` |
| Create | `tests/run/exported_array_lengths/` (`main.cove`, `tables.cove`, `ring.cove`, `lengths.h`, `expected.txt`) |
| Create | `tests/diagnostics/arrays_without_length/` (`main.cove`, `tables.cove`, `aligned.h`, `expected.txt`) |
| Modify | `tests/diagnostics/declaration_cycles/main.cove`, `expected.txt` |
| Modify | `tests/run/exported_variables/lib.cove` (its first comment) |
| Modify | `tests/project/test_incremental.sh`, `tests/project/test_cove_test.sh` |
| Modify | `tests/gaps/generated-c.txt` |
| Modify | `.agents/ssot/generated-c.md`, `.agents/ssot/brace-lists.md` |
| Modify | `docs/spec/7-4-lowering.md`, `docs/spec/7-14-arrays-as-slices.md`, `docs/build/compiling.md` |
| Modify | `architecture/4-type-checker.md`, `architecture/5-backend.md` |

---

## Expected Behaviour

All cases were run with today's compiler and with the prototype, except where marked.

**Lengths in another module** (`tests/run/exported_array_lengths`). `tables.cove` declares the arrays, and `main.cove` prints the sizes. Every `sizeof` in the first column fails today with clang's error.

| Array in `tables.cove` | `sizeof` in `main.cove` |
|---|---|
| `int t[] = { 1, 2, 3 };` | 12 |
| `const int c[] = { 1, 2 };`, `atomic int at[] = { 1, 2 };`, `const volatile int cv[] = { 1, 2 };` | 8 each |
| `char s[] = "abc";` | 4 |
| `int g[][2]` of three rows | 24; `sizeof(tables::g[0])` is 8, as today |
| `Pair pp[]` with `typedef int Pair[2];`, two items | 16 |
| `int (*fns[])(void) = { f, f };` | 16 |
| `int d[] = { [4] = 1 };` | 20 |
| `struct P ps[] = { { 1 }, { 2 } };` with one `int` member | 8 |
| `thread_local int tl[] = { 1, 2 };` | 8 |
| `Row r` with `typedef int Row[];`, four items; `const Row2 r2` with `typedef Row Row2;`, five | 16, 20 |
| `typeof(t) ty = { 7, 8, 9 };` | 12 |
| `[[export("table")]] int table[] = { 1, 2, 3 };`, with `extern int table[];` in an `import c` header | 12 |

**Other uses of `tables::t`** (the same test):

| Use | Today | After |
|---|---|---|
| `typeof(tables::t) x = { 1 };`, then `sizeof(x)` | 4, without a message | 12 |
| `typeof(tables::t) x;` at file scope | clang's error at `sizeof(x)` | 12 |
| `auto p = &tables::t;`, then the bytes from `p` to `p + 1` | clang's error | 12 |
| `COUNTOF(tables::t)`, a C macro | clang's error | 3 |
| `constexpr int N = sizeof(tables::t) / sizeof(tables::t[0]);`, `int z[N];`, `static_assert(sizeof(tables::t) == 12);` | clang's error | 3, 12 bytes, passes |
| an exported `inline` function and a generic one of `tables` that return `sizeof(t)` | clang's error | 12 |
| `int fwd[sizeof(tables::t) / 4]` in `ring.cove`, with which `tables` forms an import cycle | clang's error | 12 bytes |
| `int (*p)[3] = &tables::t;`, `tables::t[:].len` | right | right, unchanged |

**In one module** (the same test):

- `int main() { return (int)sizeof(r) - 12; }` above `typedef int Row[]; Row r = { 1, 2, 3 };` returns 0. Fails today; with `int r[]` it works today.
- `void *a[] = { &b, nullptr }; void *b[] = { &a };` compiles. Today: `'a' cannot be declared`.
- `int xs[] = { 1, SIZE }; constexpr int SIZE = sizeof(typeof(xs[0]));` compiles. Same error today.
- `constexpr size_t SPAN = sizeof(spans); static size_t spans[] = { SPAN };` compiles and `spans[0]` is 8. This moves here from `tests/diagnostics/declaration_cycles`, where `static size_t spans[SPAN];` replaces it and stays an error.

**Messages** (`tests/diagnostics/arrays_without_length`), with `#define ALO(x) [__alignof__(x)] = 1` and, in `tables.cove`, `[[export("v")]] alignas(16) int v = 1; int by[] = { ALO(v) }; Row byr = { ALO(v) };`:

- `sizeof(tables::by)`, `sizeof(tables::byr)` and `sizeof(typeof(tables::by))` get `'int[]' has no length to give 'sizeof' (C23 6.5.4.4)`. Clang's error today.
- `&tables::byr + 1` gets `a step over 'int[]' needs its length (C23 6.5.7)`. Clang's error today.
- `sizeof` of `extern int u[];` and of a flexible array member `f.d` get the first message.
- Correct code close by that stays without a message: `tables::by[0]`, `sizeof(tables::by[0])`, `typeof(tables::by) one = { 1 };`, and `sizeof(by)` in `tables` itself.

**Statics a test names** (`tests/project/test_cove_test.sh`): the case of the closed `gap:sizeof-of-an-untold-array-in-a-constant`, `constexpr int COUNT = sizeof(primes) / sizeof(primes[0]);` read by a test file, passes under `cove test`.

**Incremental builds** (`tests/project/test_incremental.sh`), a module `m` with `int t[] = { 1, 2, 3 };` and an importer that reads only `m::t[0]`: a changed value compiles `m` alone, and a fourth element compiles `m` and the importer.

---

## Verification

- Before each build, `free -m` shows MemAvailable above 6 GB. Then `make PROFILE=release`.
- `export PKG_CONFIG_PATH=/home/jika/cpp/covelang/build/simdutf/lib/pkgconfig`, and pass `DOCS_VENV=/home/jika/cpp/covelang/build/docs-venv` on make's command line.
- While working: `make test ONLY='run/export* run/array_slices run/c_declared_exports run/file_scope* diagnostics/arrays* diagnostics/decl* gaps/*'`.
- Before the audit: `make test ONLY='run/* errors/* diagnostics/* gaps/* std project/test_index* project/test_incremental project/test_cove_test project/test_typedef_statics docs/*'`. With the prototype, before the tests were changed, `run/*`, `errors/*`, `diagnostics/*`, `gaps/*` and `std` had two failures: `diagnostics/declaration_cycles` and `gaps/generated-c`. Any other failure is a regression.
- Read one header by eye: `cove emit tables.cove`, then `cove-out/tables.cove.h` against the table under Architecture Decisions.
- Size: `git diff --numstat <start> -- src/`.
- The full suites run once, at the end of the stack.

---

## Potential Challenges

- **A length Cove counts wrongly** would now make clang reject the definition, `conflicting types`, where it was silent before. That is an improvement: such an error is a bug of `completed_array`, to be fixed there.
- **`is_completed` lowers the written type a second time.** It does so only where the declaration's type is an array, so a type that could not be read is not reported twice.
- **`Decl::completed` is set when the module's declaration is checked,** which may come after another module uses the name. The checker must therefore call `is_completed`, never read the field. Only the later stages read the field.

---

## Critical Files

- [src/backend/emit_c.cpp](../src/backend/emit_c.cpp#L322): `variable_declaration_text`, `emit_declaration`.
- [src/sema/check_c_names.cpp](../src/sema/check_c_names.cpp#L379): the precedent, a declaration with its length.
- [src/sema/check_type.cpp](../src/sema/check_type.cpp#L531): `completed_array`, `decl_type`.
- [src/sema/definition_order.cpp](../src/sema/definition_order.cpp#L30): what the `.c` defines among its declarations.
- [src/sema/check_expr.cpp](../src/sema/check_expr.cpp#L1154): `sizeof_type`, `name_type`.

---

## Non-Goals

- **Telling the lengths that depend on an `alignas` object.** They need the attributes of objects in the questions to libclang, and are recorded in `gap:untold-length-of-an-exported-array`.
- **A C macro over an array of untold length,** `COUNTOF(tables::by)`, and an exported `inline` or generic function that measures one: clang still reports these, at the Cove line. The same entry records them.
- **`int x[];` without an initializer.** Clang reports or warns at its line, as today.

---

## Notes

[^prototype]: The prototype was built and tested in a throwaway worktree and discarded. The lines per file, added and removed: `emit_c.cpp` 12 and 3, `ast.h` 3 and 0, `check.cpp` 1 and 0, `check_expr.cpp` 8 and 5, `check_internal.h` 1 and 0, `check_type.cpp` 6 and 1, `definition_order.cpp` 7 and 12, `types.h` 5 and 0. One line of `emit_c.cpp` still needs a break, and `definition_order.h` a new comment.

[^typeof-form]: Writing `typeof(…) name[N]` for every array would be one form instead of two, but the common header line would be hard to read. Spelling the type from the checked type, as the question to libclang does, would lose the alignment a C typedef's attributes give, and would need each generic struct it names noted for the file. Following the typedef to its own declaration would have to merge qualifiers by hand.

[^slices]: `converted_slice_text` prints `{ m__t, 3 }` in the importer's C, with the number from the checked type. The slice therefore has the right length although the header has none.

---

## Implementation Notes

- **Only the header's declaration states the length.** The coordinator of the run narrowed the change on 2026-12-28, after a fourth review found valid programs that the plan's design breaks. An array of a known length that is only declared among the `.c`'s declarations, and defined after them, cannot be read there: clang folds an element of a constant array only below its initializer, so `static auto last = sizes[1];`, `static const auto n = strlen(name);`, `case t[1]:` and `static_assert(widths[A] == 1)` became errors. So step 5 is left out: `has_unrepeatable_type` stays, each `[]` array is defined among its `.c`'s declarations as before, and `gap:arrays-that-name-each-other`, `gap:typeof-inside-its-own-array` and the `SPAN` example of spec 7.4 stay as they were. `tests/run/arrays_read_by_constants` holds those programs, and passes with the compiler of the start too. `sizeof` of an array of a typedef of `T[]` above its definition stays the C compiler's error. `gap:sizeof-of-an-untold-array-in-a-constant` is closed all the same, by the header.
- **`src/` grows by 33 lines net.** The coordinator had raised the plan's limit of 25 to 36, which the narrowing asked to end clearly below. What the plan does not count is the next point.
- **A length that depends on where C reads the initializer is untold.** The plan took a length Cove counts wrongly for an error of clang's. It is none: C joins the declaration with the definition, so a wrong length changes the object. `char p[] = "error in " __FILE__ ": ";` would lose its end without a message. The wrong count is older: a slice of `p` read past its end. Ways to find such a length by other values for the names were tried and dropped, as each gave a wrong length somewhere. Now libclang gives the length only with each such name an error (`refused_names`), as for a constant's value, or where the list has no designator, which a struct of one member more than its elements tells, as C takes no array designator there. That second question is needed by ordinary tables, `Test tests[] = { TEST(a), TEST(b) };` with `#define TEST(f) { #f, f, __FILE__, __LINE__ }`. The costs are `gap:designator-beside-a-place`, where another module can no longer slice an array, and `gap:length-from-a-pasted-name`, where the header states a wrong length.
- **`sizeof` of an array of no length stays the C compiler's error.** The plan gives it one of Cove's, and takes every such `sizeof` for one clang rejects today. It is not: with `extern int e[3];` in a header, `sizeof` of `[[export("e")]] extern int e2[];`, also through a pointer to it, compiles today, as C joins the declarations of one name (C23 6.2.7). So all of step 6 is left out, with `has_no_length` of step 2.
- **A header still leaves out what C declares.** The plan prints the declaration of an array beside C's own `extern int table[];`. That is left out with the narrowing and recorded as `gap:sizeof-of-an-array-c-declares`.
- **The flag is the initializer's,** `Initializer::completes`, not `Decl`'s: `completed_array`, which decides it, sets it, so no later step works it out again.
- **A character array's one item that only C knows, as `__FILE__`, leaves the length untold.** `char here[] = { __FILE__ };` counted as one element, so the declaration would have cut the string to one byte.
- **An array of no length is `extern` to libclang** (`declare_expansion_local`), also a local one named in its own initializer. Without it, Cove's error on `long whole[] = { FIRST_OF(whole, 1) };` is lost (`tests/diagnostics/inner_braces`).
- **Two older gaps are recorded,** `gap:length-from-a-header` and `gap:array-before-its-alignas-object`.
- `docs/std/test.md` and spec 7.9, which the plan does not name, said that the header declares a reached array of unknown size incomplete. They now say so only of a length Cove cannot tell.
- **No reviewer has read the final form.** The four reviews' trial programs were run with it and with the compiler of the start, and compared.
