# Lengths of Tables Filled by Macros That Name Cove Functions — Implementation Plan

## Overview

An exported table such as `int (*handlers[])(int) = { HANDLER };`, with `#define HANDLER CALLBACK` and `#define CALLBACK on_event`, has no length to Cove when `on_event` is a Cove function. A module that slices the table gets an error from clang about generated C. The plan `macro-item-count` accepted this regression as `gap:untold-length-of-an-exported-array`.

The cause is wider than lengths. When Cove asks libclang about a macro, the question declares the locals the macro names, but not the Cove functions and variables. libclang then answers "undeclared identifier", so the macro has no type. After this change the question declares them too. The macro has its real type, its items are counted like any other macro's, and the special rule for "a bare name that names no other macro" is deleted.

The change is in `src/sema/`, mainly [resolve.cpp:2024](../src/sema/resolve.cpp#L2024) and [resolve.cpp:2042](../src/sema/resolve.cpp#L2042). Line numbers are those of `main` at 303369280.

**Size budget (hard): `src/` shrinks by at least 20 lines net,** comments and blank lines included. A working prototype shrinks it by about 29.[^prototype] If the change does not reach that, stop and report.

---

## Architecture Decisions

### Declare the Cove names a macro reaches, as its locals are declared

`note_expansion_locals` ([resolve.cpp:1976](../src/sema/resolve.cpp#L1976)) already follows a macro through every macro it reaches. It records each local it finds in `NameDetails::expansion_locals`, and `declare_expansion_locals` ([check_macros.cpp:544](../src/sema/check_macros.cpp#L544)) declares those in every question about the macro. For a macro that names a type, as `VEC(x)`, it also records Cove's exported variables, typedefs and tags, through `note_exported_name`.

That precedent becomes the rule for every macro, and it gains functions. Nothing new is needed in the checker: the item gets a type, and `several_items` reads its comma from libclang's answer.[^why-not-count]

| Item of `handler a[]` | Today, sliced in another module | After |
|---|---|---|
| `CALLBACK` | 1 element | 1 element |
| `HANDLER`, `&CALLBACK`, `(handler)CALLBACK` | clang's error | 1 element |
| `TWO` (`CALLBACK, CALLBACK`) | clang's error | 2 elements |
| `PICK(CALLBACK)` (`#define PICK(f) f`) | clang's error | 1 element |
| `TWO, HANDLER, on_event` | clang's error | 4 elements |

### `exported_c_symbol` says which Cove names a macro can mean

`note_exported_name` has its own loop over the modules reached at any depth. It uses `exported_c_symbol(module, name, true)` ([lookup.cpp:571](../src/sema/lookup.cpp#L571)) instead. That function already answers for the module itself, its imports and what they pass on, impl functions included. These are the names the module's generated C declares.[^visibility]

### The rule that changes, and its readers

The old rule: *a question declares no Cove function or variable.* Three places rely on it, and each loses its workaround:

1. `Checker::several_items` ([check_operands.cpp:319](../src/sema/check_operands.cpp#L319)) reads the macro's definition as text for one element of pointer type. The text rule and the `element` parameter go.
2. `exported_key` ([check_defer.cpp:53](../src/sema/check_defer.cpp#L53)) finds exported names in the text of libclang's errors. The whole function goes: the names are now in `MacroAnswer::stand_ins`.
3. `Checker::length_operand` ([check_constant.cpp:480](../src/sema/check_constant.cpp#L480)) excludes exported names from an "undeclared" error. The condition goes.

### Another module sees such an array as `T[]`

A few lengths still cannot be told, such as one that depends on the alignment of an `alignas` object. The other module's header then declares `extern int by[];`, so in that module the array has no length. `name_type` ([check_expr.cpp:1213](../src/sema/check_expr.cpp#L1213)) gives it that type. The existing error of spec 7.14 then appears at the developer's own line, in place of clang's:

```text
almain.cove:3:26: error: cannot convert 'int[]' to 'struct Slice<int>': …
almain.cove:3:26: note: 'int[]' has no length to give the slice (spec 7.14)
```

Indexing the array, `al::by[0]`, stays valid. In its own module the array keeps its untold length, since C knows it there.

---

## Internal Structure

`resolve.cpp`, in `note_expansion_locals`, where `reached` is the macro of that name, if any:

```cpp
if (reached == nullptr && local == nullptr && tag == nullptr) {
    note_exported_name(path, name);
}
```

`note_exported_name`, whose loop over tags stays as it is:

```cpp
const Symbol *sym = c_meaning(_module, name).in_file ? nullptr : exported_c_symbol(_module, name, true);

if (sym != nullptr) {
    path.rare.edit().expansion_locals.emplace_back(name, sym->decl);
}
```

`check_expr.cpp`, `name_type`:

```cpp
case SymbolKind::Variable: {
    const SemType *type = decl_type(sym->decl);
    const Type *written = sym->decl->type;

    // Another module's header has no length to give, where Cove could not count the items.
    bool incomplete = type->untold_length && sym->module != _at.module && written->kind == TypeKind::Array &&
                      written->array_size == nullptr;

    return incomplete ? _types.with_quals(_types.array_of(type->base), type->quals) : type;
}
```

`check_operands.cpp`, `several_items(Expr *item)`:

```cpp
bool untyped = uses_macro(item) && is_unknown(check_expr(item));
auto whole = uses_macro(item) && !untyped ? grouped(item) : Grouped{.told = !untyped};

return whole.told ? std::optional(whole.hold == COMMA_HOLD) : std::nullopt;
```

---

## Ordered Implementation Steps

1. **Tests first.** Add the cases of Expected Behaviour to the files it names. Build the unchanged compiler (`make PROFILE=release`), run them, and see each case marked "fails today" fail for the reason given.
2. **`resolve.cpp`:** make the two changes shown above. Update the doc comments of `note_expansion_locals` and `note_exported_name`: every macro use now records the Cove functions, variables, typedefs and tags its expansion names by their C names. Update the comment of `NameDetails::expansion_locals` in [ast.h](../src/parse/ast.h#L217) the same way.
3. **`check_operands.cpp`, `check_internal.h`, `check_type.cpp`:** simplify `several_items` as shown, drop its `element` parameter in the declaration ([check_internal.h:711](../src/sema/check_internal.h#L711)) and the argument at [check_type.cpp:552](../src/sema/check_type.cpp#L552), and remove "unless it is surely one pointer `element`" from its comment. Check: `grep -rn 'several_items(.*,' src/` finds no call with two arguments.
4. **`check_defer.cpp`:**
    - Delete `exported_key` and its three uses in `expansion_keys`, and `expansion_keys`'s `module` parameter, which nothing else reads. Update that function's comment.
    - In `declared_at`, take a tag's place only where `local.tag()->in_body` is set, as the line above it does for a variable. Without this, a `defer` misses an exported struct defined further down the file, which is an error today.
    - Check: `grep -rn 'exported_key' src/` finds nothing.
5. **`check_constant.cpp`:** delete `&& exported_c_symbol(*_at.module, name, true) == nullptr` from `length_operand`. Reword the comment above it: a Cove name that the generated C declares is declared in the question, so a name still undeclared is one C does not have.
6. **`check_expr.cpp`:** change `name_type` as shown.
7. **`tests/run/macro_items`:** remove `elided` (lines 174–176 of `main.cove`, its line of `expected.txt`, and `Handlers` if nothing else uses it). Cove now sees the elision and reports it, as spec 5.5 says; the case moves to `tests/diagnostics/macro_items`.
8. **Gaps**, each entry in `.agents/ssot/` with its case in `tests/gaps/`:

    | Gap | Change |
    |---|---|
    | `macro-that-names-a-cove-declaration` (`macro-calls`) | closed: remove both |
    | `exported-tag-behind-a-pointer` (`deferred-statements`) | closed: remove both |
    | `untold-length-of-an-exported-array` (`brace-lists`) | narrowed to a length that depends on an alignment; the case becomes `[[export("v")]] alignas(16) int v = 1; int by[] = { ALO(v) };`, with `#define ALO(x) [__alignof__(x)] = 1`, in one module, sliced in another, with Cove's error |
    | `several-items-of-an-untold-macro` (`brace-lists`) | narrowed to `HEAD` and `"x" NAMES`; remove `CALLS` and `BOTH` from the case and the text |
    | new: `sizeof-of-an-exported-array` (`generated-c`) | `sizeof(m::t)` of an exported `int t[] = { 1, 2, 3 };` is clang's error in another module, as the header has no length; older than this plan |

    In `macro-calls.md` also correct line 52, which says that a question declares no Cove function or variable.
9. **Documents:**
    - `docs/spec/2-modules.md` line 150: a macro whose expansion names a Cove function, variable or type by its C name is typed with it too.
    - `docs/spec/7-14-arrays-as-slices.md` line 44: beside "an array of no length", another module's array whose length Cove cannot tell.
    - `architecture/3-declaration-collection.md` line 44 (`note_exported_name`), `architecture/4-type-checker.md` line 114 (`exported_key`) and line 141 (the pointer rule of `several_items`).
    - `.agents/ssot/brace-lists.md`, plan choices: one line saying that a question declares the Cove names a macro reaches, so no item is judged by its macro's text.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/resolve.cpp`, `src/parse/ast.h` (comment) |
| Modify | `src/sema/check_operands.cpp`, `check_internal.h`, `check_type.cpp`, `check_defer.cpp`, `check_constant.cpp`, `check_expr.cpp` |
| Modify | `tests/run/macro_items/main.cove`, `table.cove`, `items.h`, `expected.txt` |
| Modify | `tests/diagnostics/macro_items/main.cove`, `items.h`, `expected.txt` |
| Modify | `tests/diagnostics/defer_macro_names/` (its `.cove`, header and `expected.txt`) |
| Modify | `tests/gaps/brace-lists.txt`, `macro-calls.txt`, `deferred-statements.txt`, `generated-c.txt` |
| Modify | `.agents/ssot/brace-lists.md`, `macro-calls.md`, `deferred-statements.md`, `generated-c.md` |
| Modify | `docs/spec/2-modules.md`, `docs/spec/7-14-arrays-as-slices.md` |
| Modify | `architecture/3-declaration-collection.md`, `architecture/4-type-checker.md` |

---

## Expected Behaviour

All cases were run with today's compiler and with the prototype.

**Lengths** (`tests/run/macro_items`). The tables stand in `table.cove`, and `main.cove` slices them:

- each row of the table under Architecture Decisions. All but `CALLBACK` fail today.
- `Entry a[] = { ENT, ENT };` with `#define ENT { "a", on_event }`: 2. Fails today.
- `handler a[] = { nullptr, HANDLER, &HANDLER };`: 3. Fails today.

**Several items are never one** (`tests/run/macro_items`, inside a function, with `#define TWICES twice(1), 2`): `{ TWICES }` is 2, `{ [3] = TWICES, 1 }` is 6, `{ 1 + TWICES, 5 }` is 3. All are right today and must stay so. `S s = { TWICES, "two" };` with `struct S { int a; int b; const char *c; }` builds without a message.

**Types** (`tests/run/macro_items`). Both fail today:

- `ARR[:].len` is 3, for `#define ARR arr` and an exported `int arr[] = { 1, 2, 3 };`. Today Cove prints C that clang rejects.
- `PT(4).x` for `#define PT makept` and an exported function that returns a struct. Today it warns that Cove cannot tell the type.

**Messages** (`tests/diagnostics/macro_items`):

- `Handlers elided[] = { CALLBACK, CALLBACK };`, for a struct of two function pointers, is the error "'[0]' needs braces of its own …: write '{ CALLBACK, CALLBACK }' for it". No message today.
- `R both = { BOTH, "two" };` with `#define BOTH name(), name()` is the warning "Cove cannot tell which member or element this item initializes …: … 'BOTH', may be more than one to C". No message today, and the `Str` after it gets length 0.
- `CALL_IT(0).nosuch()` with `#define CALL_IT(n) (cove_twice(n))` is the error "'int' has no method named 'nosuch'". A warning that Cove cannot tell today.

**Deferred statements** (`tests/diagnostics/defer_macro_names`), each with the exported declaration *below* the function:

- `defer (void)NOWHERE;` with `#define NOWHERE ((struct point *)0)`, then a local `struct point`: the error of spec 7.12. No message today.
- `defer (void)SIZE;` with `#define SIZE sizeof(struct point)`, and `defer (void)CALL_IT(1);` with a later local of the function's name: the same error, as today. These pin step 4.

**An untold length** is the new case of `gap:untold-length-of-an-exported-array`: Cove's error in the other module, clang's today.

---

## Verification

- `free -m`: MemAvailable above 6 GB, then `make PROFILE=release`.
- While working: `make test ONLY='run/macro* run/defer diagnostics/macro* diagnostics/defer* errors/macro* gaps/*'`.
- Before the audit: `make test ONLY='run/* errors/* diagnostics/* gaps/* std project/test_index* docs/spec*'`. With the prototype, before the tests were changed, `run/*`, `errors/*`, `diagnostics/*`, `gaps*`, `std` and `project/test_index*` had four failures: `run/macro_items` (step 7) and three gap files (step 8). Any other failure is a regression.
- Size: `git diff --numstat <start> -- src/`.
- Time: `cove check` of a file with 3000 macros that each name an exported function. The prototype took 10.5 s cold, against 9.8 s before, and 0.4 s warm. `cove check --index` of `tests/std/source/map_test.cove` did not change.
- The full suites run once, at the end of the stack.

---

## Potential Challenges

- **Types that were unknown are now known,** so a wrong program over such a macro gets Cove's error where only clang's, or none, appeared before. That is intended; check each new message against C's rules before accepting it.
- **A macro can name the object being declared,** as `void *me[] = { &SELF, SELF };` with `#define SELF me_table` for the exported name of `me`. `decl_type` already keeps the unfinished type for that; the prototype gives length 2.

---

## Critical Files

- [src/sema/resolve.cpp](../src/sema/resolve.cpp#L1966): `note_expansion_locals` and `note_exported_name`, the precedent.
- [src/sema/check_macros.cpp](../src/sema/check_macros.cpp#L544): `declare_expansion_locals`, `declare_expansion_local`, `expansion_type`.
- [src/sema/lookup.cpp](../src/sema/lookup.cpp#L544): `exported_c_symbol`.
- [src/sema/check_defer.cpp](../src/sema/check_defer.cpp#L37): `declared_at`, `exported_key`, `expansion_keys`, `binds_own`.

---

## Non-Goals

- **Alignments in a question.** An array whose length depends on an `alignas` object's alignment stays untold. It is rare, and another module now gets Cove's own message.
- **`sizeof` of another module's array without a written length.** It fails today even for `{ 1, 2, 3 }`. Step 8 records it.
- **An array declared through a typedef of `T[]`** keeps clang's message where its length is untold.
- **Designated items from a macro in a struct's list,** `.a = 1, .b = 2`, and a string joined with a macro of several strings: still `gap:several-items-of-an-untold-macro`.

---

## Notes

[^prototype]: The prototype was built and tested in a throwaway worktree and discarded. `git diff --numstat -- src/` gave 24 lines added and 53 removed.

[^why-not-count]: Counting the commas of the macro's full expansion was considered. It would be a second rule beside C's, wrong for `[5] = 1` and for an expansion with braces, and it would leave the macro without a type everywhere else. Extending the text rule to follow macros would not cover `&CALLBACK`, casts or calls such as `PICK(CALLBACK)`. Declaring the names was estimated at about 15 lines in an earlier plan and deferred; the machinery it needs has been added since, for macro types.

[^visibility]: With `main` importing `a`, and `a` importing `b`, a macro in `main` that names a function of `b` does not compile: `main`'s generated C has no declaration of it. The old loop declared a variable of `b` to libclang there, so Cove accepted what clang then rejected.

---

## Implementation Notes

- **A module's own declaration is `extern` in a question.** The plan expected a macro that names the table being declared, `void *me[] = { &SELF, SELF };`, to give length 2. That held only in the table's own module, where C computes it. libclang rejects a stand-in `void *self_table[];`, so the macro had no type and another module got an error. `{ SELF }` alone, and a table of a macro that names an array of an untold length, counted as one item before the text rule went, so this was a regression. `declare_expansion_local` now writes such a stand-in `extern`, as `written_name` does, and marks the question inexact where the array's length is untold.
- **A macro that the headers' parse typed records no Cove declaration.** The plan recorded every name that the macro's text spells, a member's too. An exported `payload` then took the value from `sizeof(((struct packet *)0)->payload)`, so an index past the end got no error. A macro typed by its headers alone needs no other declaration. For the tag that such a macro names behind a pointer, `CName::references` now holds a tag that nothing defines.
- **An array is not declared again while it is being declared.** A macro in an array's length that spells the array's C name, as a member's, made cove recurse without end. `Checker::_declaring` holds what is being declared.
- **A macro's own tag is not Cove's.** `UnitReader::tag_of` took any tag of the question of a Cove tag's name for that tag, so `struct node` that a macro declares had the members of an exported `node`. A module's tag is now none that the question's function declares.
- **The Cove declarations of a C name are looked for once in a module** (`_exported` in the resolver). The prototype searched every symbol at each use of a macro: a file with 3000 calls of a macro of ten names took 3.1 s instead of 1.1 s.
- **Size:** `src/` has 20 lines fewer; the points above took about 9 of the prototype's 29, after `expansion_keys` and `several_items` were shortened.
- **Found, not fixed:** `#define TABLE counts` is read as a type where the same header has `#define FIRST counts[0]`. It is older than this plan, and is recorded as `gap:macro-type-of-a-name-another-macro-indexes`. So are four more in `.agents/ssot`: the type of `#define LOG log` for an exported `log`, a loop macro over an exported variable, the crash on `int cur[SELF(cur)]`, and the time that many exported arrays take whose lengths go through one macro. The last one is new with this plan.
