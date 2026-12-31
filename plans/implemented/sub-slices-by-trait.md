# `x[a:b]` by the Slice Traits — Implementation Plan

## Overview

`x[a:b]` gives a part of an array, a slice, a `Str`, a `List` or a `SmallList`. A `Heap` gives a slice too, through `as_slice()`, but `heap[0:3]` is an error, and so is `row[0:3]` on a type of the user's own. This plan makes `x[a:b]` work on every type with an impl of `std::slice`'s `AsSlice<T>` or `AsSliceMut<T>`. These two traits already decide which containers convert to a slice argument ([plans/implemented/slice-argument-conversion.md](implemented/slice-argument-conversion.md)), and that plan left this step for later.

`heap[0:3]` becomes the call `heap.as_slice()[0:3]`, so the generated C is that of the written form. The C of `list[a:b]` does not change.

The compiler change is in [src/sema/check_expr.cpp](../src/sema/check_expr.cpp) and in the table `std_subscripts` ([src/sema/types.cpp:1252](../src/sema/types.cpp#L1252)), which loses a column. `lib/` changes only in doc comments.

**Budget (hard), measured by the formulas of `## Verification`:**

| | Added code lines | Net code lines | Added lines in all | Net lines in all |
|---|---|---|---|---|
| `src/` | 90 | +25 | 130 | +35 |

About 75 added and 60 removed code lines are planned. If the implementation passes a limit, stop and report. Do not trim by adding special cases.

---

## Architecture Decisions

### What the user decided

- `x[a:b]` on every type with the two traits gets a plan of its own (2026-12-31). The user has chosen no design for it.
- A `String` has no `[]`. It implements neither trait, so it gets no `[a:b]` either.
- Approved with this plan's four recommendations (2026-12-31):
    - No `x[a:b]` on a type parameter `T: AsSlice<int>` for now.
    - `make()[a:b]` on a returned value still gives a writable slice.
    - A struct that composes a `List` stays without `[a:b]`.
    - `return row[0:2];` of a local whose elements are inside it gets no message, recorded by widening the known gap.

Everything below is a choice of this plan and open to change.

### Where it belongs

- **Precedent:** `sub_slice_type` ([src/sema/check_expr.cpp:2662](../src/sema/check_expr.cpp#L2662)). For a `List` it already takes the impl's function from `slice_view` ([:2509](../src/sema/check_expr.cpp#L2509)) and makes the call with `make_view` ([:2564](../src/sema/check_expr.cpp#L2564)). Only the question of which types get that far is asked of the table.
- **What changes:** `slice_view` alone answers that question.
- **What goes away:** the column `parts` of `StdSubscripts`, the function `sliced_container`, and the second form of the note, `heap.as_slice()`.

### Rule this plan changes

**"A type has `[a:b]` when its row in `std_subscripts` says `parts`."** Three functions read it, all in `check_expr.cpp`: `pointed_element` (line 755), `sliced_container` (855) and `sub_slice_type` (2662). `note_slice_refusal` (867) reads it through `sliced_container`. No tool reads it: the editor index and the function extraction see the calls that the checker made.

`std_subscripts` stays the table for `[i]`, with the columns `owns` and `inside`. This plan adds no `heap[i]`.

### Which types have `[a:b]`, and what it gives

| `x` | `x[a:b]` is | Its type |
|---|---|---|
| array, `Slice<T>`, `Str` | as today | as today |
| `List<int>`, `SmallList`, `Builder<int>` (`std::mem::arena`) | `x.as_slice_mut()[a:b]` | `Slice<int>` |
| the same, `const` | `x.as_slice()[a:b]` | `Slice<const int>` |
| `Heap<int>`, `const` or not | `x.as_slice()[a:b]` | `Slice<const int>` |
| a user's type with both traits | as a `List` | as a `List` |
| a user's type with `AsSliceMut<int>` alone | `x.as_slice_mut()[a:b]` | `Slice<int>` |
| the same, `const` | error | |
| `Deque`, `SegmentedList`, `String`, `Map` | error: neither trait | |
| a struct that composes a `List` | error: an impl does not transfer by composition (spec 5.3). `bag.items[a:b]` works | |
| `List<int> *`, `Heap<int> *` | error with the note `(*p)[a:b]`: `[a:b]` does not auto-deref | |
| a pointer type that itself has an impl, `impl AsSlice<int> for Row *` | `p.as_slice()[a:b]` | `Slice<const int>` |
| `T` with the bound `T: AsSlice<int>` | error: see below | |

- The made call is of the impl's function, also where the type has an inherent method of that name. `make_view` does this today.
- `x` may be a value that is no lvalue, such as `make()`. It is copied to a temporary first, as today for a `List`.[^temporary]
- A `Slice` and a `Str` cannot get an impl from a user, by the orphan rule (3.5), and `std` gives them none. So no type has two meanings of `[a:b]`.
- A macro that gives `x`, a `?:` and a `?.` chain need no rule: `x` is checked first, and its type decides.

### A type parameter gets the error of `[]`

`T: AsSlice<int>` has a bound and no impl, so the general error would be wrong about it. `sub_slice_type` calls `reject_type_parameter`, as `index_type` does for `[i]`:

```text
error: '[a:b]' is not available for type parameter 'T'; a generic body can only copy, assign, take the address of and take the size of a 'T', and use what its bounds add (spec 8.4)
```

`x.as_slice()[a:b]` works there. A bounded `T` does not convert to a slice argument either, nor one with `AsStr` to a `Str`.

### One function answers "has `[a:b]`, and with which import"

The impls of two modules must be in scope (spec 3.5). For a container these are the module of its impl, and then `std::slice`, whose `slice` the second call is. `Checker::sub_slice_import(type)` answers for every kind of `x`:

| `type` | Modules asked, in this order | Answer |
|---|---|---|
| array, `Slice<T>` | `std::slice` | the first one not in scope, or `""` |
| `Str` | `std::string` | the same |
| a type for which `slice_view(type, true)` finds an impl | the impl's module, `std::slice` | the same |
| any other | | `std::nullopt`: no `[a:b]` |

Its three readers are the error, the fix for a pointer, and the note after a refused conversion.

- `std::list`, `std::heap` and `std::mem::arena` re-export `Slice`, so importing one of them brings both modules.
- For a user's `Row`, declared in `rows` with its impls, a file that imports neither module first gets `'[a:b]' needs 'import rows;'`. With that import it gets `'[a:b]' needs 'import std::slice;'`, as for an array.
- The impl of a Cove struct is always in the struct's own module, by the orphan rule. For a pointer type, a built-in type or a C struct it may be in any module, and the error names that one.

### The errors

The general error names the traits:

```text
error: '[a:b]' takes an array, a slice, a 'Str' or a container, such as a 'List', with an impl of std::slice's 'AsSlice' or, if it is not const, 'AsSliceMut', but this has type 'struct Deque<int>' (spec 7.14)
```

The words "if it is not const" explain the error for a `const` value whose type has `AsSliceMut` alone.

The note after a refused conversion shows `[:]` for every container. `[:]` always calls the impl's function, so the note no longer depends on what `heap.as_slice()` would reach. Where an import is missing, the note names it:

```text
note: the slice of its elements is 'heap[:]'; a container becomes its slice by itself only as an argument …
note: the slice of its elements is 'lists::make()[:]' with 'import std::list;'; a container becomes its slice by itself only as an argument …
```

The rest of each note stays as it is. The note now asks `slice_view(object, true)`, the question that `x[:]` asks, so it never shows a slice of another type than `x[:]` has.[^note]

### What the tools do

Nothing changes in them:

- **Index:** each made call has a `made` line at the `[`, so `cove query callers` lists `heap[0:3]` under `Heap::AsSlice::as_slice`.
- **Extract function:** `made_subscript` ([src/sema/extract.cpp:675](../src/sema/extract.cpp#L675)) still finds the row of a `SmallList`, whose elements may be in the object. For a type without a row, the call counts as one that takes the object's address. So the user gets the message "If a call in it keeps the address of 'row', that address is invalid once the function returns", as for `row.as_slice()` and `total(row)` today.
- **Unused imports:** they count the function a call reaches, made or written.
- **Run-time message:** wrong bounds print the line of `x[a:b]`, as the second made call has its place.

---

## Internal Structure

`src/sema/types.h` and `types.cpp`: the column `parts` leaves `StdSubscripts` and the six rows of `TYPES`. The struct's comment keeps "`[i]`".

`src/sema/check_internal.h`: `sub_slice_import` replaces `sliced_container`.

```cpp
std::optional<std::string> sub_slice_import(const SemType *type);
```

`src/sema/check_expr.cpp`, in place of `sliced_container`:

```cpp
/** The program's module named `name`, or null. */
static const Module *find_module(const Program &program, std::string_view name) {
    auto found = std::ranges::find_if(program.modules, [&](const auto &module) { return module->name == name; });

    return found != program.modules.end() ? found->get() : nullptr;
}

/**
 * What `x[a:b]` lacks on an `x` of type `type` (spec 3.5, 7.14): the first module whose impls it calls that is not in
 * scope, a container's by slice_view before std::slice; "" when all are; none for a type without `[a:b]`.
 */
std::optional<std::string> Checker::sub_slice_import(const SemType *type) {
    const StdSubscripts *own = std_subscripts(type);
    const TraitFunctions *given = slice_view(type, true).functions;
    std::vector<std::string> homes;

    if (given != nullptr) {
        homes = {given->impl->module->name, "std::slice"};
    } else if (type->kind == SemKind::Array || (own != nullptr && !own->owns)) {
        homes = {is_std_str(type) ? "std::string" : "std::slice"};
    } else {
        return std::nullopt;
    }

    auto lacks = [this](const std::string &name) {
        const Module *module = find_module(_program, name);

        return module == nullptr || !impl_in_scope(*_at.module, *module);
    };
    auto missing = std::ranges::find_if(homes, lacks);

    return missing != homes.end() ? *missing : "";
}
```

`sub_slice_type`. The made start and the check of the bounds stay as they are and come before the first `if` below:

```cpp
    const SemType *object = check_expr(expr->lhs);
    bool array = object->kind == SemKind::Array;
    const SemType *element = array ? object->base : nullptr;
    // … the start and the bounds, as today …

    if (is_unknown(object) || (array && is_unknown(element)) ||
        reject_type_parameter(object, nullptr, expr->loc, "'[a:b]'")) {
        return _types.unknown();
    }

    std::optional<std::string> home = sub_slice_import(object);
    std::string unusable = array ? unusable_type_argument(element, true) : "";

    if (home != "" || !unusable.empty()) {
        // … the error, by `!home.has_value()`, then `unusable`, then `needs 'import *home;'`; note_element;
        // offer_import(*_at.module, *home) where home has a value and `unusable` is empty …
        return _types.unknown();
    }

    // A container's part is its slice's.
    if (SliceView given = slice_view(object, true); given.functions != nullptr) {
        make_view(expr->lhs, given.functions, given.method, "", expr->loc);
        object = expr->lhs->sem;
    }

    const SemType *view = array ? /* as today, from find_module(_program, "std::slice") */ : _types.without_quals(object);
```

The rest of the function stays. `make_view` now runs after the scope is known, so it cannot report one.

`pointed_element`, whose result for `p[a:b]` is the element of the part:

```cpp
    const SemType *type = written && is_pointer(e->lhs->sem) && !array_parameter(e->lhs) ? e->lhs->sem->base : nullptr;
    const StdSubscripts *own = std_subscripts(type);

    // A container has `[a:b]` by its impl, with or without a row for `[i]`.
    if (own == nullptr || (e->op == ":" && own->owns)) {
        return type != nullptr && e->op == ":" ? slice_view(type, true).element : nullptr;
    }
```

`note_element`: `type` may now have no row and no `tag`, so the two reads at its end change:

```cpp
    const StdSubscripts *own = std_subscripts(type);
    bool scoped = e->op == ":" ? sub_slice_import(type) == "" : impl_in_scope(*_at.module, *type->tag->sym->module);
    bool offered = *fits && (own == nullptr || own->owns) && scoped;
```

`note_slice_refusal`:

```cpp
    SliceView view = slice_view(object, true);
    …
    } else if (adds_qualifiers(view.element, element)) {
        std::string home = sub_slice_import(object).value_or("");
        note(loc, "the slice of its elements is '" + object_example(value, true) + "[:]'" +
                      (home.empty() ? "" : " with 'import " + home + ";'") + "; a container becomes its slice …");
    }
```

---

## Ordered Implementation Steps

1. **Tests first.** Create `tests/run/trait_sub_slices/` and `tests/diagnostics/trait_sub_slices/`, and change the other tests, all from `## Expected Behaviour`. They must fail.

2. **`src/sema/check_expr.cpp` and `check_internal.h`,** as `## Internal Structure` shows: `find_module`, `sub_slice_import`, `sub_slice_type`, `pointed_element`, `note_element`, `note_slice_refusal`. Delete `sliced_container`. Update the doc comments of the changed functions: `sub_slice_type`, `pointed_element`, `note_slice_refusal` ("or for a type without it the method" goes) and `make_view`, if it says who reports the scope.
   - Check: `grep -rn 'sliced_container' src` finds nothing.

3. **`src/sema/types.{h,cpp}`:** delete the column `parts`.
   - Check: `grep -rn 'own->parts\|\.parts = ' src/sema/types.* src/sema/check_expr.cpp` finds nothing.

4. **`src/sema/extract.cpp:671`:** the doc comment of `made_subscript` says that a type without a row, whose `x[a:b]` Cove makes too, gives null.

5. **The expected outputs.** Write the changed `expected.txt` files from the run, after checking each line against `## Expected Behaviour`.

6. **`lib/std/slice.cove`,** doc comments only:
   - the module's: a container with an impl of `AsSlice` or `AsSliceMut` "becomes its slice as an argument, and `x[a:b]` is a part of it";
   - `AsSlice` and `AsSliceMut`: a sentence each, that `x[a:b]` gives a part, read-only through `AsSlice`, writable through `AsSliceMut` on a value that is not `const`;
   - `as_slice` and `as_slice_mut`: "An argument for a slice parameter and `x[a:b]` need no call of it." The examples stay, as they show the method.
   - Then `make PROFILE=release api-docs`.

7. **Documents,** as `## Documentation Impact` says.

8. **Last checks,** as `## Verification` says. No commit message has a co-author trailer: a hook rejects it.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/{check_expr.cpp,check_internal.h,types.h,types.cpp}` |
| Modify | `src/sema/extract.cpp` (a doc comment) |
| Modify | `lib/std/slice.cove` (doc comments) |
| Modify | `docs/api/` (written by `make api-docs`) |
| Create | `tests/run/trait_sub_slices/{main.cove,rows.cove,expected.txt}` |
| Create | `tests/diagnostics/trait_sub_slices/{main.cove,expected.txt}` |
| Modify | `tests/diagnostics/{container_for_slice,slice_view_scope,list_subscripts,pointer_subscripts,sub_slices,str_subscripts,container_subscripts}/expected.txt` |
| Modify | `tests/project/{test_slice_scope,test_index_imports,test_query,test_extract}.sh` |
| Modify | `tests/gaps/array-slices.txt` |
| Modify | `docs/spec/7-14-arrays-as-slices.md` |
| Modify | `docs/rationale/arrays-as-slices.md` |
| Modify | `docs/tour/memory-containers-and-algorithms.md`, `docs/conventions/{types-and-declarations,functions-and-errors}.md` |
| Modify | `docs/build/{queries,editor-index}.md`, `docs/editors/checking-and-navigation.md` |
| Modify | `docs/std/{slice,heap,mem}.md` |
| Modify | `README.md`, `ROADMAP.md`, `docs/releases.md` |
| Modify | `architecture/4-type-checker.md` |
| Modify | `.agents/ssot/{array-slices,README}.md` |

---

## Expected Behaviour

### Grid: forms, by kind of value

"run" is a line of `tests/run/trait_sub_slices`, "diag" a row of the diagnostics below, "today" a test that exists.

| Form | `List`, `SmallList` | `Heap` | `Builder` | user's `Row`, both traits | user's type, `AsSliceMut` alone |
|---|---|---|---|---|---|
| `x[a:b]`, `x[:b]`, `x[a:]`, `x[:]` | run | run | run | run | run |
| on a `const` one | today | run | as `List` | run | diag: error |
| through a const method | today | run | — | run | — |
| write to an element of the part | today | diag: error | run | run | run |
| through `(*p)` | today | run | — | — | — |
| `p[a:b]`, a pointer | today: error, note | diag: error, note | — | run: the pointer's own impl | — |
| value that is no lvalue | today | — | — | run | — |
| `?:` | — | — | — | run | — |
| initializer | today | run | — | run | — |
| impl not imported | today: error | — | — | project: error | — |
| made call in the index | today | project | — | — | — |

### `tests/run/trait_sub_slices/rows.cove`

```cove
// Types of a user's own whose impls of std::slice's traits give them `x[a:b]` (spec 7.14).
import std::slice { Slice, AsSlice, AsSliceMut };

/** Up to 4 numbers, of which `used` count. */
struct Row {
    int cells[4];
    size_t used;
}

impl Row {
    /** Not the row's elements: `row[a:b]` calls the impl's function and never this one. */
    Slice<const int> as_slice() const {
        return (Slice<const int>){};
    }
}

impl AsSlice<int> for Row {
    Slice<const int> as_slice() const {
        return self.cells[:self.used];
    }
}

impl AsSliceMut<int> for Row {
    Slice<int> as_slice_mut() {
        return self.cells[:self.used];
    }
}

/** Three numbers, with a writable slice alone. */
struct Pack {
    int cells[3];
}

impl AsSliceMut<int> for Pack {
    Slice<int> as_slice_mut() {
        return self.cells;
    }
}

/** A row by its address: the pointer type itself has the impl. */
impl AsSlice<int> for Row * {
    Slice<const int> as_slice() const {
        return (*self)->cells[:(*self)->used];
    }
}
```

### `tests/run/trait_sub_slices/main.cove`

```cove
// `x[a:b]` on every type with an impl of std::slice's `AsSlice` or `AsSliceMut`, in std and of a user's own: the part of
// its slice, writable where the type has a writable one and is not const (spec 7.14).
import std::heap { Heap };
import std::io;
import std::list { List, SmallList, Cap4 };
import std::mem::arena { Arena, Builder };
import std::slice { Slice, AsSlice };
import rows { Row, Pack };

/** Prints a part's length and its elements. */
static void show(const char *of, Slice<const int> part) {
    io::printf("%s: %zu:", of, part.len);

    for (size_t i = 0; i < part.len; i++) {
        io::printf(" %d", part[i]);
    }

    io::printf("\n");
}

static int calls = 0;

static Row made() {
    calls++;

    return (Row){ { 5, 6, 7, 8 }, 4 };
}

/** A generic body, whose one check serves every copy (spec 8.4). */
static size_t rest_of<T>(const List<T> *list) {
    return (*list)[1:].len;
}

struct Box {
    Heap<int> heap;
    Row row;
}

impl Box {
    void read() const {
        show("const method", self.row[1:]);
        show("heap in it", self.heap[:1]);
    }
}

int main() {
    const int start[] = { 1, 2, 3 };
    List<int> list = {};
    defer list.free();
    SmallList<int, Cap4> small = {};
    defer small.free();
    Arena arena, arena::Error e = Arena::reserve(1 << 20);
    defer arena.release();
    Builder<int> built = Builder<int>::start(&arena);
    built.push(8);
    built.push(4);
    Box box = { .row = { { 1, 2, 3, 4 }, 3 } };
    defer box.heap.free();
    bool failed = e.failed() || list.extend(start).failed() || small.extend(start).failed() ||
                  box.heap.push(9).failed() || box.heap.push(7).failed();
    Heap<int> *at = &box.heap;
    Row *row = &box.row;
    const Row fixed = box.row;
    Pack pack = { { 1, 2, 3 } };
    size_t one = 1;

    io::printf("made %d\n", !failed);
    show("list", list[one:]);
    show("small", small[:2]);
    show("heap", box.heap[0:one]);
    show("heap by its pointer", (*at)[:]);
    show("builder", built[one:]);
    show("row", box.row[1:3]);
    show("const row", fixed[:one]);
    show("pointer's own impl", row[1:]);
    show("writable alone", pack[1:]);
    show("part of a part", box.row[1:][1:]);
    box.read();

    // A part of what is not const is writable.
    built[:][0] = 80;
    box.row[2:][0] = 30;
    pack[:1][0] = 10;
    show("written builder", built[:]);
    show("written row", box.row[:]);
    show("written pack", pack[:]);

    // A slice where none is an argument.
    Slice<const int> all = box.heap[:];
    Slice<int> tail = box.row[1:];
    show("initializers", all);
    show("initializers", tail);

    // `x` is evaluated once, and a value that is no lvalue is copied first.
    show("made", made()[2:]);
    io::printf("calls %d\n", calls);
    show("branches", (failed ? fixed : box.row)[:2]);
    io::printf("generic %zu, sizeof %d\n", rest_of(&list), sizeof(box.heap[:]) == sizeof(Slice<int>));

    return 0;
}
```

`expected.txt`, checked with every new `x[a:b]` written as a call of the impl's function:

```text
made 1
list: 2: 2 3
small: 2: 1 2
heap: 1: 7
heap by its pointer: 2: 7 9
builder: 1: 4
row: 2: 2 3
const row: 1: 1
pointer's own impl: 2: 2 3
writable alone: 2: 2 3
part of a part: 1: 3
const method: 2: 2 3
heap in it: 1: 7
written builder: 2: 80 4
written row: 3: 1 2 30
written pack: 3: 10 2 3
initializers: 2: 7 9
initializers: 2: 2 30
made: 2: 7 8
calls 1
branches: 2: 1 2
generic 2, sizeof 1
```

### `tests/diagnostics/trait_sub_slices`

"The general error" is the one of _The errors_, with the type given here. The file declares:

- `Pair`, with `impl AsSliceMut<int>` alone, and `Named`, with `impl AsSlice<int>` alone;
- `struct Bag { compose Named named; }`;
- `Heap<int> heap`, `Heap<int> *p`, a parameter `Heap<int> heaps[]`, `const Pair still`, `Slice<const int> s` and `double d`.

| Statement | Expected |
|---|---|
| `(void)still[:];` | the general error, `const struct Pair` |
| `(void)bag[:];` | the general error, `struct Bag` |
| `(void)bag.named[:];` | nothing |
| `(void)p[0:1];` | the general error, `struct Heap<int> *`, and the note `'p' is a pointer; a part of the 'struct Heap<int>' it points to is '(*p)[0:1]' (spec 7.14)` |
| `(void)heaps[0:1];` | the general error, no note |
| `heap[0:1][0] = 1;` | `'=' cannot write to an object of type 'const int' (C23 6.5.17.1)` |
| `Slice<int> w = heap[:];` | the conversion error from `struct Slice<const int>` to `struct Slice<int>` with today's note on qualifiers |
| `heap[0:1] = s;`, `(void)&heap[0:1];` | the errors of the same lines with a `List` |
| `(void)heap[-1:];`, `(void)heap[0:d];` | `a bound cannot be negative, but this one is -1`; `a bound must be an integer, but this one has type 'double'` |
| `(void)heap[0];` | the error of today, `'[]' takes a pointer or an array and an integer, …` |
| `x[0:1]` in `f<T: AsSlice<int>>(T x)` | the error for a type parameter, and no second one |

### Changed diagnostics

- `list_subscripts`, `pointer_subscripts`, `sub_slices`, `str_subscripts`, `container_subscripts`: only the words of the general error.
- `container_for_slice`: `heap.as_slice()` becomes `heap[:]` in two notes, and `pair.as_slice_mut()` becomes `pair[:]`. `view = named;` (line 94) had no note and gets the one with `named[:]`.
- `slice_view_scope`, line 8: the note has `'lists::make()[:]' with 'import std::list;'` and no longer ends with "'as_slice' is defined in an impl …". Lines 6 and 7 stay.

### Projects

- **`test_slice_scope.sh`:** `rows.cove` declares `Row` with its `impl AsSlice<int>`, `passes.cove` has `rows::Row get(void)`, and `main.cove` imports only `passes` and has `passes::get()[0:1]`.
    1. The error is `'[a:b]' needs 'import rows;' (spec 7.14)`.
    2. With `import rows;` added, it is `'[a:b]' needs 'import std::slice;' (spec 7.14)`.
    3. With both, it builds, and `cove check` prints no warning of an unused import.
- **`test_index_imports.sh`:** a parameter `Heap<int> *h` joins `LISTS`, with its import. `(void)h[0:1];` gets the fix `Write '(*h)[0:1]'`. The rows for a `Slice *` and a `Deque *` keep having none.
- **`test_query.sh`:** `heap[0:1]` in `made.cove`, in a function of its own at the file's end, gives `Heap::AsSlice::as_slice` a caller line with `where no name is written`.
- **`test_extract.sh`:** beside `few6`, a block with a `Row` and `length_of(row[1:])` gives the message that names `'row'`.

### Unchanged

`list[a:b]`, `small[a:b]`, `text[a:b]`, `array[a:b]` and `s[a:b]` compile to the same C. So does every `[i]`.

---

## Verification

- `make PROFILE=release`, then `make test ONLY='run/trait_sub_slices run/slice_arguments run/*slices run/*subscripts diagnostics/*subscripts diagnostics/*slice* errors/sub_slice* gaps/array-slices gaps/names project/test_slice_scope project/test_query project/test_extract project/test_index* project/test_vscode'`.
- `make test ONLY='docs/* api* site std?debug fmt/std'` after the doc comments and the documents.
- **Unchanged C:** before step 2, save what `cove emit` writes for `tests/run/list_subscripts`, `tests/run/container_subscripts` and `tests/run/sub_slices`. Afterwards it is the same, byte for byte.
- **Zero cost:** `cove emit` of `heap[0:n]` and `heap.as_slice()[0:n]` writes the same expression, `std__slice__Slice___slice__const_int((struct std__slice__Slice__const_int[1]){ std__heap__Heap__std__slice__AsSlice__as_slice__int(&heap) }, 0, n, "main.cove", 12)`.
- **By hand:** a program with a `Heap` of 2 elements and `heap[1:9]` on line 5 prints `main.cove:5: range 1:9 is not within a slice of length 2` and aborts.
- `make lint`; `python3 tools/docs/prose_check.py` on the changed documents; `make docs`.
- Size, with `<base>` the commit the branch starts from:
    - added code: `git diff <base> -- src/ | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)'`;
    - removed code: the same with `-` for `+`, to subtract;
    - all lines: `git diff --shortstat <base> -- src/`.
- One full `make test` at the end; `make test-checked` once on the tip, as `src/` changes.

---

## Documentation Impact

- **Spec 7.14:**
    - **Sub-slices:** the quoted error, and that a container has `[a:b]` by the traits. Pointers and `String` have none.
    - **Containers:** the rules for `c[a:b]` name every type with an impl of `AsSlice` or `AsSliceMut`, not a `List` and a `SmallList`: which method is called, that a type with `AsSliceMut` alone has none on a `const` value, and that the container's own `const` decides. The quoted error for a `Deque` changes. The bullet on scope says that `[a:b]` needs the impl's module and `std::slice`, which `std::list`, `std::heap` and `std::mem::arena` pass on. `[i]` keeps its four containers. The last bullet, on composition, names the traits.
    - **Containers as arguments:** a slice elsewhere is written `list[:]` or `heap[:]`. The note always shows `[:]`, and names an import that is missing.
    - The lowering table gets a row for `heap[1:k]`.
- **Rationale, `arrays-as-slices.md`:** the paragraph "`[a:b]` is a slice, a pointer and a length" says that the two traits decide, with a table row for `heap[:3]` and its C. **Not chosen:** a list of types in the compiler, which a user's type could not join; `[i]` through the traits, since it would call `as_slice` for each element, while `heap[:][i]` works.
- **Tour,** `memory-containers-and-algorithms.md`: a clause at `counts[1:3]`, that a `List` and any type that gives a slice have it too.
- **Conventions:** `types-and-declarations.md:31`: `s[a:b]` on the first four and on every type with `AsSlice`. `functions-and-errors.md:44`: write `names[:]` where the slice is no argument, without `as_slice()`.
- **`docs/build/queries.md:39`** and **`docs/editors/checking-and-navigation.md:133`:** "`s[i]` or `x[a:b]` on a type of std that has them" loses "of std". **`editor-index.md:295`:** `x[a:b]` on a container, which calls two methods, no longer only on "the first two".
- **`checking-and-navigation.md:30`:** for `[a:b]` on a container, the module of its impl.
- **Standard library guides:**
    - `slice.md`: lines 12, 101 to 113: the traits also give `x[a:b]`.
    - `heap.md:191`: `heap[a:b]` is a read-only part, in heap order.
    - `mem.md`: a bullet, `builder[a:b]` is a part of a `Builder`, valid as long as its elements.
    - `list.md` stays right as it is.
- **`README.md:87`**, **`ROADMAP.md:81`:** a clause each.
- **`docs/releases.md`, Unreleased, New in the language:** extend the line on slice parameters: "`x[a:b]` works on each of them too: `heap[0:3]`."
- **Stays:** `docs/from-c/` and the Book, whose sentences on lists hold as they are.
- **Architecture, `4-type-checker.md`:** the paragraphs at lines 139 to 146: `sub_slice_import` in place of `sliced_container`, and `slice_view` as the one answer to which containers have `[a:b]`. Lines 152 to 155: the table has two facts and is about `[i]`.
- **ssot, `array-slices.md`:**
    - Decisions: line 38 becomes this plan's reference. The plan's choices get a paragraph of their own, and the choice "The note shows `list[:]`, or `heap.as_slice()`" is replaced.
    - Known gaps: `slice-outlives-its-small-list` also covers a type of the user's own whose elements are in the struct, with a second file in its case. `sizeof-of-a-lists-part` covers every container's part.
    - The summary and the index line follow.

---

## Potential Challenges

- **`feature/string-and-precision-under-s`** changes `make_view` in `check_expr.cpp`, and lines beside this plan's in `check_internal.h`, `4-type-checker.md`, `types-and-declarations.md`, `releases.md`, `README.md`, `ROADMAP.md`, the ssot index and `test_query.sh`. It keeps `make_view`'s signature, so either order works; the second branch rebases.
- **`std-csv`, `std-toml` and `std-xml`** touch `docs/releases.md`, `README.md` and the ssot index, and no file of `src/`. `json-loop-levels` touches only the ssot index.
- **A null `tag`.** `note_element` read `type->tag` for every type with a row. A pointer or built-in type with an impl has no tag, so the read must stay in the `[i]` case, as the snippet has it.
- **`home != ""`** is also true for `std::nullopt`, which is meant: both are errors.

---

## Critical Files

- [src/sema/check_expr.cpp:2662](../src/sema/check_expr.cpp#L2662), `sub_slice_type`: the precedent. [:2509](../src/sema/check_expr.cpp#L2509), `slice_view`; [:2564](../src/sema/check_expr.cpp#L2564), `make_view`; [:755](../src/sema/check_expr.cpp#L755) to 899, the notes; [:343](../src/sema/check_expr.cpp#L343), `reject_type_parameter`.
- [src/sema/types.cpp:1252](../src/sema/types.cpp#L1252), `std_subscripts`.
- [plans/implemented/slice-argument-conversion.md](implemented/slice-argument-conversion.md), above all its Implementation Notes.
- `docs/spec/7-14-arrays-as-slices.md`, `tests/CLAUDE.md` (Known gaps) and `docs/conventions/doc-comments.md`.

---

## Non-Goals

- **`[i]` by the traits.** `heap[i]` stays an error. `heap[:][i]` works.
- **`[a:b]` on a `Deque` or a `SegmentedList`,** whose elements no single slice covers, and on a `String`.
- **`T: AsSlice<int>`** with `[a:b]` or as a slice argument. Both would belong in `slice_view`, in one change.
- **`[a:b]` through composition or a pointer.** Spec 5.3 and 4.1 stay.
- **A returned part of a local object.** `return row[0:2];`, with the elements inside `row`, gets no message, as `return row.as_slice();` gets none today. Cove cannot tell where the slice of an impl points. It stays a known gap.

---

## Notes

[^temporary]: `make()[:]` on a non-`const` type gives a writable slice of the copy, so a write to a `SmallList`'s inline elements is lost. A slice argument needs an lvalue for that reason: there, nothing at the call shows the conversion. Here the subscript is written, `make()[:]` compiles today for a `List` and a `SmallList`, and spec 7.14 gives `raise(make()[:])` as the way to pass such a value. The copy lives until the block ends (C23 6.5.3.6), which was tried with a `SmallList` and a struct with an array.

[^note]: A type may implement `AsSlice<int>` and `AsSliceMut<long>`. The note asked by the target's element type and would have shown `x[:]` for a `Slice<const int>`, though `x[:]` is a `Slice<long>` there. With one question for both, the second note, on what slice the type gives, says `long`. For a `List<int>` beside a `Slice<const long>` that note now says `int` and no longer `const int`; both are true.

---

## Implementation Notes

- **`sub_slice_import` became `sub_slice_imports`.** The plan has it answer with the first module that is not in scope, or `""`. The audit showed that the note after a refused conversion then named one import where a type of the user's own needs two, `import rows;` and `import std::slice;`, so following it gave another error. The function now gives every import that is missing, but not `std::slice` where the container's module passes it on, as `std::list` does. The error `'[a:b]' needs 'import rows;'` and its quick fix take the first, as planned; the note names all; the fix for a pointer asks whether there are none.
    - **Invariant:** adding the imports of the list, and no fewer, puts in scope the impls that `x[a:b]` calls, so it is empty exactly when `x[a:b]` finds its impls. Its three readers are `sub_slice_type`, `note_slice_refusal` and `note_element`; none of them works out a scope for `[a:b]` itself.
    - **Test:** `tests/project/test_slice_scope.sh`, the two programs with `holds::Holder`, for a `Row` and for a `List`, each of which failed before its part of the change.
    - **`brings_impls`** (`src/sema/impls.cpp`) says whether importing one module brings another's impls. `impl_in_scope` and the check for unused imports each had that test written out, and both now ask it.
- **`docs/editors/checking-and-navigation.md`** also changed at the row of the fix `Write '(*p)[0]'`, which now comes for `p[a:b]` on every container that gives a slice.
