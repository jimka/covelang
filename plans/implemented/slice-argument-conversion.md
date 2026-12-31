# Containers as Slice Arguments — Implementation Plan

## Overview

A function that works on an array takes a `Slice`, and a caller with a `List` must write `sum(list[:])` or `sort::sort(list.as_slice_mut())`. This plan makes a container become its slice when it is an argument for a parameter declared as a slice, so `sum(list)` and `sort::sort(list)` work, as a `String` already passes for a `Str`.

A container is any type with an impl of one of two new traits in `std::slice`: `AsSlice<T>` for a read-only slice, `AsSliceMut<T>` for a writable one. The checker turns `sum(list)` into the call `sum(list.as_slice())`, so the generated C is that of the written form and the cost is zero.

The compiler change is in [src/sema/check_expr.cpp](../src/sema/check_expr.cpp) and [src/sema/check_infer.cpp](../src/sema/check_infer.cpp). In `lib/`, `as_slice` and `as_slice_mut` of four types move into impls of the traits.

**Budget (hard), measured by the formulas of `## Verification`:**

| | Added code lines | Net code lines | Added lines in all | Net lines in all |
|---|---|---|---|---|
| `src/` | 85 | +50 | 130 | +80 |
| `lib/` | — | — | — | +30 |

About 75 added and 30 removed code lines are planned in `src/`. If the implementation passes a limit, stop and report. Do not trim by adding special cases.

---

## Architecture Decisions

### What the user decided (2026-12-31)

- A container converts to a slice argument the way an `AsStr` type converts to a `Str`. `list[:]` is then not needed there.
- This includes writable slices. `sort::sort(list)` changes the list with nothing at the call that shows it, as `sort::sort(array)` does already.
- `x[a:b]` on every type with the traits is left for a later plan.
- A `String` does not pass for a writable `Slice<char>`; `text.as_slice_mut()` stays written.
- Arguments such as `f(x.as_slice())` in `tests/std` are rewritten to `f(x)`, in a commit of their own.

Everything below is a choice of this plan and open to change.

### Where it belongs

- **Precedent:** `view_as_str` ([src/sema/check_expr.cpp:2457](../src/sema/check_expr.cpp#L2457)). It makes a `String` argument the call `s.as_str()` through `make_view` ([:2488](../src/sema/check_expr.cpp#L2488)), which binds the call to the impl's function and reports an impl that is not in scope. The new `view_as_slice` stands beside it and uses `make_view` too.
- **Where it is called:** `check_call_arguments` ([:901](../src/sema/check_expr.cpp#L901)), the one loop that every call form passes its arguments through.
- **What goes away:** inference's separate pass for containers ([src/sema/check_infer.cpp:157](../src/sema/check_infer.cpp#L157)). It existed only so that a call went on to the error with the note `list[:]`. A container is now matched as an array is.

### Two traits, not a row in the compiler's table

The compiler has a table of std types with subscripts, `std_subscripts`. A test of its `parts` column would convert `List` and `SmallList` with about 10 lines less in `src/`. The traits are chosen because they are what the user compared with, and because the table cannot serve `Heap`, the arena's `Builder` or a type of the user's own.[^table]

| Type | `AsSlice` | `AsSliceMut` | |
|---|---|---|---|
| `List`, `SmallList`, `arena::Builder` | yes | yes | |
| `Heap` | yes | no | a write could break its order |
| `Deque`, `SegmentedList` | no | no | their elements need not lie side by side |
| `Slice`, `Str`, `String` | no | no | see `## Non-Goals` |

The compiler knows the two traits by module and name, as it knows `AsStr`.

### Rules this plan changes

1. **"Nothing but an array or a slice converts to a slice"** (spec 7.14). Its readers are `convert_to_item`, `converts_to_slice`, `note_slice_refusal`, `infer_type_args` and the spec. `convert_to_item` and `converts_to_slice` stay as they are, since a container converts only as an argument and is a slice before they see it.
2. **"A type has one function named `as_slice`"** (spec 3.2 rejects a second inherent one). In a trait impl, the function can be hidden by an inherent `as_slice` that a user adds to `List`. `sub_slice_type` finds the method by name, so `list[:]` would call the user's function without a message.[^hidden] `sub_slice_type` therefore takes its function from the same answer as the conversion, `slice_view`.
3. **"A container decides `T` only where no other value does, and without its `const`"** (spec 8.3). It now decides as an array does.

### One function says how a type gives a slice

`Checker::slice_view(type, writable)` returns the impl's functions, the method's name and the slice's element type:

| Type | Asked for writable | Asked for read-only |
|---|---|---|
| `List<int>` | `as_slice_mut`, `int` | `as_slice`, `const int` |
| `const List<int>` | `as_slice`, `const int` | `as_slice`, `const int` |
| `Heap<int>` | `as_slice`, `const int` | `as_slice`, `const int` |
| `Deque<int>`, `int`, `List<int> *` | none | none |

The conversion, the inference, `x[a:b]` on a container and the note after a refusal all ask it.

### Which arguments convert

An argument converts when all of these hold:

- The callee **declares** the parameter `Slice<…>`. A parameter declared `T` does not convert, even where `T` is a slice, so `list_of_slices.push(list)` stays an error. The declaration is the one that `view_as_str` reads.
- The parameter is not `[[exact]]`. The user decided on 2026-12-11 that such a parameter takes no slice conversion.
- The slice's element type is the parameter's, or gains qualifiers.
- For a writable slice, the argument is an lvalue.[^lvalue]

| Call | Result |
|---|---|
| `sum(list)`, `int sum(Slice<const int>)` | `sum(list.as_slice())` |
| `raise(list)`, `void raise(Slice<int>)` | `raise(list.as_slice_mut())` |
| `sum(make())`, a list returned by value | converts: the copy lives until the call has returned |
| `raise(make())` | error: the change could be lost; `raise(make()[:])` compiles, as today |
| `raise(fixed)`, `const List<int> fixed` | error, as for a `const` array |
| `raise(heap)` | error: a `Heap` gives only a read-only slice |
| `sum(p)`, `List<int> *p` | error: a pointer does not convert; `sum(*p)` does |
| `texts(strings)`, `List<String>` for `Slice<const Str>` | error: another element type |
| `sum(bag)`, a struct that composes a `List` | error: an impl does not transfer by composition (spec 5.3) |
| `Slice<int> s = list;`, `s = list;`, `return list;` | error, as today |

These need no rule of their own:

- Named arguments, a call through a function pointer, a trait's method and a bound's method reach the same loop.
- `c ? a : b` of two lists is a `List` that is no lvalue, so it converts to a read-only slice. In `c ? slice : list` the list is a branch and not the argument, so it is an error at the branch, as today.
- A `?.` chain that gives a struct is already an error, as for a `String`.
- A default argument is an initializer, so it does not convert.
- `Self` in a trait's declaration is no slice, as with `Str`.

### Inference takes a container as an array

For `Slice<T>`, an argument is matched by the element type that `slice_view(type, true)` gives, in the pass of the values:

| Call, with `int f<T>(Slice<T> s)`, `int g<T>(Slice<const T> s)`, `int two<T>(Slice<T> a, Slice<T> b)` | Before | Now |
|---|---|---|
| `f(list)`, `g(list)`, `g(fixed)` | `T = int`, then the conversion error | `T = int`, and it compiles |
| `f(fixed)`, `f(heap)` | `T = int`, then the error | `T = const int`, as for `const int a[2]` and for `fixed[:]` |
| `sort::sort(fixed)` | the conversion error | the error of `sort::sort(const_array)`: the copy for `const int` assigns to a `const int` |
| `two(view, fixed)`, `Slice<const int> view` | the conversion error | `T = const int`, and it compiles |
| `sort::search(longs, i)`, `List<long> longs`, `int i` | the conversion error | the clash `argument 1 gives 'long' and argument 2 gives 'int'`, as for a `long` array |
| `f(p)`, `List<int> *p` | the conversion error with a note | the same |

Each new result is what the call gives today with `[:]` written.[^tried]

### `[:]` and `[a:b]` stay as they are

`x[a:b]` keeps working on a `List` and a `SmallList` only. `list[:]` is still the way to a slice in an initializer, an assignment and a `return`.

### The errors

The conversion error keeps its words. Its note changes in two ways.

**Where the slice would do,** the note shows it and says why the value did not become it:

```text
note: the slice of its elements is 'list[:]'; a container becomes its slice by itself only as an argument for a parameter declared as a slice, never through a pointer, and a writable slice only when it is an lvalue (spec 7.14)
```

- A type without `[:]` shows its method, `heap.as_slice()`. The note appears only where that call reaches the impl's function, as the note for `as_str()` does.
- Where the impl's module is not imported, the method is shown and `out_of_scope_hint` ends the note.

**Where the slice would not do,** a container had no note. It now gets:

```text
note: a 'const struct List<int>' gives a slice of 'const int', which converts only to a slice of that type, to which qualifiers such as 'const' may be added, but not 'atomic' (spec 7.14)
```

An argument that would convert but whose impl is not in scope gets `make_view`'s error, which names the module and offers the import:

```text
error: 'struct List<int>' becomes a 'struct Slice<const int>' here through its 'as_slice()'; 'as_slice' is defined in an impl in module 'std::list', which this file does not import (spec 3.5)
```

### What the tools do

Nothing changes in them. The made call has a `made` line in the index, so `cove query callers` lists it, as it does a `String`'s view. Hover and rename see only written names. A mock of `List<int>::AsSlice::as_slice` is called by the made call as by a written one.

Extract function asks `made_subscript` ([src/sema/extract.cpp:672](../src/sema/extract.cpp#L672)), whose answer is right for the new call too. A `SmallList` argument may have its elements in the object, so the call gets the object's address. A `List`'s elements never lie there.

---

## Public API

In `lib/std/slice.cove`, after `impl<T> Slice<T>`:

```cove
/**
 * A container whose elements lie side by side, which gives a slice of them to read. A value of one passed for a
 * parameter declared as a slice of `const` elements becomes that slice (spec 7.14).
 *
 * Type parameters:
 * - `T`: an element.
 *
 * Example:
 * ```cove
 * import std::slice { Slice, AsSlice };
 * import std::types { size_t };
 *
 * struct Row {
 *     int cells[8];
 *     size_t used;
 * }
 *
 * impl AsSlice<int> for Row {
 *     Slice<const int> as_slice() const {
 *         return self.cells[:self.used];
 *     }
 * }
 *
 * int sum(Slice<const int> v) {
 *     return v.len == 0 ? 0 : v[0] + sum(v[1:]);
 * }
 *
 * int sum_of_row(const Row *row) {
 *     return sum(*row);
 * }
 * ```
 */
trait AsSlice<T> {
    Slice<const T> as_slice() const;
}

trait AsSliceMut<T> {
    Slice<T> as_slice_mut();
}
```

`AsSliceMut` and both functions get doc comments of the same form. The functions' examples are the ones that `List::as_slice` and `List::as_slice_mut` have today, each with the slice in a variable, since an argument no longer needs the method:

```cove
auto first_two = times.as_slice()[:2];
assert(first_two.len == 2 && first_two[0] == 31);
```

The impls, each function's body as it is today:

```cove
impl<T> AsSlice<T> for List<T>
impl<T> AsSliceMut<T> for List<T>
impl<T, C> AsSlice<T> for SmallList<T, C>
impl<T, C> AsSliceMut<T> for SmallList<T, C>
impl<T: ops::Ord> AsSlice<T> for Heap<T>
impl<T> AsSlice<T> for Builder<T>        // std::mem::arena
impl<T> AsSliceMut<T> for Builder<T>
```

`list.as_slice()` compiles as before, also through a composed field, wherever the type's module is imported. The C names get longer: `std__list__List__as_slice__int` becomes `std__list__List__std__slice__AsSlice__as_slice__int`.[^moved]

---

## Internal Structure

`src/sema/impls.{h,cpp}`: `find_as_str_functions(functions)` becomes a function for any of std's traits. Its three callers pass `"std::string", "AsStr"`.

```cpp
/** The entry of `functions` for the trait `name` of std's module `module`, such as std::string's `AsStr`, or null. */
const TraitFunctions *find_std_functions(const TypeFunctions &functions, std::string_view module, std::string_view name);
```

`src/sema/check_internal.h`:

```cpp
/** How a container gives a slice of its elements: by its impl of std::slice's `AsSliceMut` or `AsSlice` (spec 7.14). */
struct SliceView {
    const TraitFunctions *functions = nullptr;  // the impl's; null for a type that gives none
    std::string method;                         // `as_slice_mut` or `as_slice`
    const SemType *element = nullptr;           // the slice's element type, `const` for `as_slice`
};

SliceView slice_view(const SemType *type, bool writable);
void view_as_slice(Expr *&value, const SemType *target, const Loc &place);
```

`src/sema/check_expr.cpp`, beside `view_as_str`:

```cpp
SliceView Checker::slice_view(const SemType *type, bool writable) {
    const SemType *own = _types.without_quals(type);
    const TypeFunctions &functions = functions_of(_impls, own);
    bool changeable = writable && (type->quals & QUAL_CONST) == 0;
    const TraitFunctions *mut = changeable ? find_std_functions(functions, "std::slice", "AsSliceMut") : nullptr;
    const TraitFunctions *found = mut != nullptr ? mut : find_std_functions(functions, "std::slice", "AsSlice");
    auto args = found != nullptr ? implemented_arguments(_impls, _types, own, *found->impl->trait) : std::nullopt;

    if (!args.has_value()) {
        return {};
    }

    const SemType *element = args->front();

    return mut != nullptr ? SliceView{mut, "as_slice_mut", element}
                          : SliceView{found, "as_slice", _types.with_quals(element, element->quals | QUAL_CONST)};
}

void Checker::view_as_slice(Expr *&value, const SemType *target, const Loc &place) {
    const SemType *element = slice_element(target);
    bool writable = (element->quals & QUAL_CONST) == 0;
    SliceView view = slice_view(value->sem, writable);

    if (adds_qualifiers(view.element, element) && (!writable || is_lvalue(value))) {
        make_view(value, view.functions, view.method, describe_type(_types.without_quals(target)), place);
    }
}
```

`check_call_arguments`, at the start of the last `else`, the one for a parameter that is not `[[exact]]`:

```cpp
            // A container becomes its slice for a parameter declared as one (spec 7.14).
            if (at < declared->params.size() && slice_element(declared->params[at]) != nullptr) {
                view_as_slice(call->args.edit()[i], params[at], call->loc);
            }
```

`convert_value` then runs as for a slice, so a parameter `Slice<volatile int>` still gets its qualifier.

`infer_type_args`: the passes become `{0, 1}`, a value or a constant, and the matching reads:

```cpp
            // An array beside a slice parameter is matched by its element, and a container by its slice's, also one that
            // a pointer leads to, for the conversion's error, which shows its slice (spec 7.14).
            const SemType *element = slice_element(params[at]);
            const SemType *container = element != nullptr ? sliced_container(arg) : nullptr;
            const SemType *given_type = container != nullptr ? container : arg->sem;
            const SemType *held = element == nullptr                       ? nullptr
                                  : given_type->kind == SemKind::Array ? given_type->base
                                                                       : slice_view(given_type, true).element;
```

`sub_slice_type`, for a container (rule 2 above):

```cpp
        SliceView view = slice_view(object, true);
        make_view(expr->lhs, view.functions, view.method, "", expr->loc);
```

`note_slice_refusal`: `object` is the value's type, or what it points to unless `array_parameter`. `sliced_container` needs the same, so a small static function gives it to both.

```cpp
    SliceView view = value->made ? SliceView{} : slice_view(object, (element->quals & QUAL_CONST) == 0);
    …
    } else if (adds_qualifiers(view.element, element)) {
        // the first note: `[:]` if sliced_container(value), else `.method()` where
        // lookup_impl_member(object, view.method).function == view.functions->find(view.method)
    } else if (view.element != nullptr && !is_pointer(value->sem)) {
        // the second note
    }
```

The branch for a pointer to `List<int>` beside a `Slice<List<int>>` must keep its note about a length, so the second note leaves pointers out.

---

## Ordered Implementation Steps

1. **Tests first.** Create `tests/run/slice_arguments/` and `tests/diagnostics/slice_view_scope/`, and change `tests/diagnostics/container_for_slice`, all from `## Expected Behaviour`. They must fail.

2. **The traits, in a commit of its own that changes no behaviour.**
   - Add both traits to `lib/std/slice.cove`, and extend its module doc comment by a sentence.
   - Move the seven functions into the impls. Import `AsSlice` and `AsSliceMut` in `list.cove`, `heap.cove` and `mem/arena.cove`. Each function keeps its description, `Returns:` and `Cost:`, and drops its example, which the trait's function now has.
   - Update `tests/project/test_query.sh`: the subject `List::as_slice_mut` and the callee line of it become `List::AsSliceMut::as_slice_mut`.
   - In `sub_slice_type`, take the function from `slice_view`. This needs `find_std_functions`, `SliceView` and `slice_view`, so they come in this commit.
   - Check: `make PROFILE=release`, then `make test ONLY='run/list_subscripts run/container_subscripts project/test_query project/test_std_element_access std?debug'`.

3. **The conversion.** Add `view_as_slice` and its call in `check_call_arguments`. Extend the function's doc comment, and `made_expr`'s and `made_subscript`'s, which list what is made.

4. **Inference and notes,** as `## Internal Structure` shows. Write the changed `expected.txt` files from the run, after checking each line against `## Expected Behaviour`.

5. **`lib/`.** Pass a container as it is where the code or an example passes `as_slice()` or `as_slice_mut()`:
   - `heap.cove`: lines 315, 437, 439, 576 and 897. Lines 576 and 897 are code, `heapify<T>(items)` and `sort::sort<T>(self._items)`.
   - `list.cove`: line 845. `map.cove`: line 1091. `cli.cove`: line 311, `os::run(command)`. `random.cove`: line 375, "an array or a container such as a `List` converts".
   - Add to the `buffer` parameter of `File::read_bytes`, `File::read_line`, `Fd::read_bytes`, `Fd::read_some`, `LineReader::over` and `FileWriter::over` in `io.cove` and `UdpSocket::receive_from` in `net.cove`: "a `List<char>` passes its `len()` bytes, not its capacity". For the two `read_bytes` and `read_some` add "so an empty one reads nothing", and for `receive_from` "so an empty one loses the datagram's bytes".
   - `make PROFILE=release api-docs`.

6. **Documents,** as `## Documentation Impact` says.

7. **Rewrite `tests/std`, in a commit of its own:** each argument `x.as_slice()`, `x.as_slice_mut()` or `x[:]` becomes `x`, in `list_test.cove`, `heap_test.cove`, `random_test.cove`, `sort_test.cove` and `string_test.cove`. Keep a call whose result goes elsewhere, one inside a longer expression, and at least one written form per method and container. `tests/run/list_subscripts`, `container_subscripts` and `sub_slices` test `[:]` and stay.

8. **Last checks,** as `## Verification` says. No commit message has a co-author trailer: a hook rejects it.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/{impls.h,impls.cpp,check_internal.h,check_expr.cpp,check_impl.cpp,check_infer.cpp}` |
| Modify | `src/sema/extract.cpp` (a doc comment) |
| Modify | `lib/std/{slice,list,heap,map,cli,random,io,net}.cove`, `lib/std/mem/arena.cove` |
| Modify | `docs/api/` (written by `make api-docs`) |
| Create | `tests/run/slice_arguments/{main.cove,rows.cove,expected.txt}` |
| Create | `tests/diagnostics/slice_view_scope/{main.cove,lists.cove,expected.txt}` |
| Modify | `tests/diagnostics/container_for_slice/{main.cove,expected.txt}`, `tests/diagnostics/pointer_subscripts/expected.txt` |
| Modify | `tests/project/test_query.sh`, `tests/project/test_extract.sh` |
| Modify | `tests/std/source/{list,heap,random,sort,string}_test.cove` |
| Modify | `docs/spec/7-14-arrays-as-slices.md`, `docs/spec/7-13-exact-parameters.md`, `docs/spec/8-generics.md` |
| Modify | `docs/rationale/arrays-as-slices.md`, `docs/rationale/lists-and-slices.md` |
| Modify | `docs/tour/memory-containers-and-algorithms.md`, `docs/from-c/text-memory-and-containers.md`, `docs/conventions/functions-and-errors.md`, `docs/build/editor-index.md` |
| Modify | `docs/book/{lists,reading-a-whole-file,sorting-by-a-rule,a-log-analyser}.md`, `docs/examples/timeit.md` |
| Modify | `docs/std/{slice,list,sort,heap,math,random,cli,map,io}.md` |
| Modify | `README.md`, `ROADMAP.md`, `docs/releases.md` |
| Modify | `architecture/4-type-checker.md`, `architecture/4-type-checker-generics-and-vectors.md` |
| Modify | `.agents/ssot/{array-slices,slices,element-access,generics,exact-parameters,README}.md` |

---

## Expected Behaviour

### Grid: ways to call, by kind of value

Each filled cell is a call in `tests/run/slice_arguments` or a row of the diagnostics below.

| Call form | `List` | `const List` | `SmallList` | `Heap` | `Builder` | user's `Row` | not an lvalue |
|---|---|---|---|---|---|---|---|
| direct, read-only | converts | converts | converts | converts | converts | its impl, not its inherent `as_slice` | converts |
| direct, writable | converts | error | converts | error | converts | converts | error |
| method; through a pointer; trait | converts | — | — | — | — | — | — |
| bound's method | — | converts | — | — | — | — | — |
| `Slice<const T>` inferred | converts | converts | — | — | — | — | — |
| `Slice<T>` inferred | — | `T = const int` | — | `T = const int` | — | — | — |
| beside an array, a constant key | converts | — | — | — | — | — | — |
| named | converts | — | converts | — | — | — | — |
| in a generic body | — | converts | — | — | — | — | — |
| `[[exact]]` | error | — | — | — | — | — | — |
| declared `T` | error | — | — | — | — | — | — |

### `tests/run/slice_arguments/rows.cove`

```cove
// A user's container: its impls of std::slice's `AsSlice` and `AsSliceMut` make it pass where a slice parameter is
// declared, through those impls' functions even beside an inherent `as_slice` (spec 7.14).
import std::slice { Slice, AsSlice, AsSliceMut };

/** Up to 4 numbers, of which `used` count. */
struct Row {
    int cells[4];
    size_t used;
}

impl Row {
    /** Not the row's elements, which an argument never calls, as `row.as_slice()` would. */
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
```

### `tests/run/slice_arguments/main.cove`

```cove
// A container passed for a parameter the callee declares as a slice becomes its slice, in every call form, read-only or
// writable by the parameter's element type (spec 7.14).
import std::heap { Heap };
import std::io;
import std::list { List, SmallList, Cap4 };
import std::mem::arena { Arena, Builder };
import std::ops;
import std::slice { Slice };
import std::sort;
import rows { Row };

/** The elements' sum. */
static int sum(Slice<const int> items) {
    int total = 0;

    for (size_t i = 0; i < items.len; i++) {
        total += items[i];
    }

    return total;
}

/** Adds `by` to each element. */
static void raise(Slice<int> items, int by) {
    for (size_t i = 0; i < items.len; i++) {
        items[i] += by;
    }
}

/** The length, `T` decided by the argument, read-only or as the container gives it (spec 8.3). */
static int count<T>(Slice<const T> items) {
    return (int)items.len;
}

static int width<T>(Slice<T> items) {
    return (int)items.len;
}

/** Two slices of one `T`. */
static int both<T>(Slice<const T> a, Slice<const T> b) {
    return (int)(a.len * 10 + b.len);
}

/** How many elements equal `key`, whose constant converts to the list's `T`. */
static int matches<T: ops::Eq>(Slice<const T> items, T key) {
    int found = 0;

    for (size_t i = 0; i < items.len; i++) {
        found += (int)(items[i] == key);
    }

    return found;
}

/** The first elements, a view of the caller's object. */
static Slice<const int> head(Slice<const int> items) {
    return items[:2];
}

/** A generic body, whose one conversion serves every copy (spec 8.4). */
static int inside<T>(const List<T> *list) {
    return count(*list) + width(*list);
}

/** Its elements are inside the object returned. */
static SmallList<int, Cap4> made() {
    SmallList<int, Cap4> few = {};
    (void)few.push(5);
    (void)few.push(6);
    (void)few.push(7);

    return few;
}

struct Counter {
    int total;
}

impl Counter {
    void add(Slice<const int> items) {
        self.total += sum(items);
    }
}

trait Measure {
    int measure(Slice<const int> items) const;
}

impl Measure for Counter {
    int measure(Slice<const int> items) const {
        return self.total + (int)items.len;
    }
}

static int through<M: Measure>(const M *m, const List<int> *list) {
    return m.measure(*list);
}

static int framed(Slice<const int> left, Slice<const int> right, int gap = 1) {
    return sum(left) * 100 + gap * 10 + (int)right.len;
}

int main() {
    const int start[] = { 3, 1, 2 };
    List<int> list = {};
    defer list.free();
    SmallList<int, Cap4> small = {};
    defer small.free();
    Heap<int> heap = {};
    defer heap.free();
    Arena arena, arena::Error e = Arena::reserve(1 << 20);
    defer arena.release();
    Builder<int> built = Builder<int>::start(&arena);
    built.push(8);
    built.push(4);
    bool failed = e.failed() || list.extend(start).failed() || small.extend(list).failed() || heap.push(9).failed();
    Row row = { { 1, 2, 3, 4 }, 3 };
    const List<int> *fixed = &list;
    List<int> empty = {};
    Counter c = { 0 };
    int (*f)(Slice<const int>) = sum;

    io::printf("made %d\n", !failed);
    io::printf("direct %d %d %d %d %d %d\n", sum(list), sum(small), sum(heap), sum(built), sum(row), sum(empty));
    io::printf("const %d %d %d\n", sum(*fixed), count(*fixed), width(*fixed));

    raise(list, 10);
    raise(small, 20);
    raise(built, 30);
    raise(row, 40);
    io::printf("raised %d %d %d %d %d\n", list[0], small[0], built.data()[0], row.cells[0], row.cells[3]);
    sort::sort(list);
    sort::sort(small);
    io::printf("sorted %d %d, %d %d\n", list[0], list[2], small[0], small[2]);

    c.add(list);
    io::printf("method %d\n", c.total);
    io::printf("pointer %d\n", f(list));
    io::printf("trait %d %d\n", Measure::measure(&c, list), through(&c, &list));
    io::printf("generic %d %d %d %d\n", count(list), width(heap), both(start, list), inside(&list));
    io::printf("matches %d %d\n", matches(list, 11), matches<int>(list, 11));
    io::printf("named %d %d\n", framed(.left = list, .right = small), framed(list, list, 2));
    io::printf("value %d %d\n", sum(made()), head(made())[1]);
    io::printf("branches %d\n", sum(failed ? list : *fixed));

    return 0;
}
```

`expected.txt`, checked with every conversion written out as a call:

```text
made 1
direct 6 6 9 12 6 0
const 6 3 3
raised 13 23 38 41 4
sorted 11 13, 21 23
method 36
pointer 36
trait 39 39
generic 3 1 33 6
matches 1 1
named 3613 3623
value 18 6
branches 36
```

### `tests/diagnostics/container_for_slice`

The file keeps its calls. "note 1" and "note 2" are the two notes of _The errors_, note 1 with the text the table gives. The conversion error itself has the words of today.

| Statement | Today | Expected |
|---|---|---|
| `sort::sort(list)`, `sort_with(list, down)`, `sort::sort(small)`, `sort::sort(shelf.books)`, `count(list)`, `read(list)`, `read(fixed)`, `fill(list, 3)`, `take(list)` | error, note | nothing |
| `both(three, list)`, `both(list, three)`, `both(view, fixed)`, `both(fixed, fours)` | error, note | nothing |
| `fill(list, wide)`, `long wide` | conversion error | `argument 1 gives 'int' and argument 2 gives 'long'` (spec 8.3) |
| `sort::sort(&list)`, `sort::sort(p)` | error, note | error, note 1 with `list[:]` and `(*p)[:]` |
| `take(make())` | error, note | error, note 1 with `make()[:]` |
| `Slice<int> all = list;`, `all = list;`, `view = fixed;` | error, note | error, note 1 |
| `sort::sort(fixed)` | conversion error | the error of `sort::sort(fours)`, `'std::sort::sort<const int>' cannot be copied: it assigns to a 'const int'` |
| `take(fixed)` | error | error, note 2 with `const struct List<int>` and `const int` |
| `take_long(list)` | error | error, note 2 with `struct List<int>` and `int` |
| `take(parts)`, `sort::sort(parts)`, `pass`'s four calls | errors | the same |

Added calls, with `Heap<int> heap`, `List<Slice<int>> slices`, `bool c` and `Slice<int> part`:

| Statement | Expected |
|---|---|
| `take(heap)` | error, note 2 with `struct Heap<int>` and `const int` |
| `view = heap;` | error, note 1 with `heap.as_slice()` |
| `(void)slices.push(list);` | error, note 1 with `list[:]` |
| `take(c ? part : list)` | error at `list`, note 1 |
| `exactly(list)`, `void exactly([[exact]] Slice<int> items)` | `argument 1 of 'exactly' has type 'struct List<int>', and its [[exact]] parameter of type 'struct Slice<int>' takes no conversion (spec 7.13)` |
| `view = named;`, a user's type with an inherent `as_slice` beside its `AsSlice` | error, no note |

The error of `sort::sort(fixed)` comes with the copies. If the file's other errors keep it from being reported, put it in a file of its own.

In `tests/diagnostics/pointer_subscripts`, `x = sum(p[0]);` (line 134) now compiles: `p[0]` is a whole list, and `sum` takes its slice. Its error and note leave `expected.txt`.

### `tests/diagnostics/slice_view_scope`

`lists.cove` has `List<int> make()`, `int sum(Slice<const int>)` and `int count<T>(Slice<const T>)`. `main.cove` imports `lists` and `std::slice`, not `std::list`:

| Statement | Today | Expected |
|---|---|---|
| `lists::sum(lists::make())` | conversion error, no note | the error that names `std::list` |
| `lists::count(lists::make())` | `cannot infer type parameter 'T'` | the same error, `T` being `int` |
| `Slice<const int> s = lists::make();` | conversion error, no note | the same, with note 1, `lists::make().as_slice()` and the hint that names `std::list` |

### Tools (`tests/project`)

- `test_query.sh`: a call `total(list)` in `made.cove`'s `lists` gives `List::AsSlice::as_slice` a caller line with `where no name is written`.
- `test_extract.sh`: `length_of(few5[1:])` has a sibling block with `length_of(few6)`, a `SmallList`, which gives the message that names `'few6'`. Extracting `length_of(list)` as a variable works, and the selection `(list)` is refused.

### Unchanged

`list[:]`, `list[a:b]`, `list.as_slice()` and every call with one of them compile as before. Arrays and slices convert as before.

---

## Verification

- `make PROFILE=release`, then `make test ONLY='run/slice_arguments run/*slices run/*subscripts run/str_arguments diagnostics/container_for_slice diagnostics/pointer_subscripts diagnostics/slice_view_scope diagnostics/string_view_scope gaps/* project/test_query project/test_extract project/test_index* project/test_vscode'`.
- `make test ONLY='std* docs/* api* site fmt/std'` after the steps in `lib/` and the documents.
- **Zero cost:** `cove emit` of two functions, `sum(list)` and `sum(list.as_slice())`, writes the same body, `sum(std__list__List__std__slice__AsSlice__as_slice__int(&list))`. The same for `sort::sort(list)` and `as_slice_mut()`.
- **Compile time:** `cove check --tests` in `tests/std` takes what it took before, 0.37 s and 142 MB on 2026-12-31.
- `grep -rn 'find_as_str_functions' src architecture` finds nothing.
- `git grep -nE '\((\w|\.)+(\[:\]|\.as_slice(_mut)?\(\))[,)]' -- lib docs ':!docs/api'` lists only the places that _Documentation Impact_ keeps.
- `make lint`; `python3 tools/docs/prose_check.py` on the changed documents; `make docs`.
- Size, with `<base>` the commit the branch starts from:
    - added code: `git diff <base> -- src/ | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)'`;
    - removed code: the same with `-` for `+`, to subtract;
    - all lines: `git diff --shortstat <base> -- src/`, and `-- lib/` for `lib/`.
- One full `make test` at the end; `make test-checked` once on the tip, as `src/` changes.

---

## Documentation Impact

**Rules:**

- **Spec 7.14:**
    - The first paragraph: a container converts too, as an argument (**Containers as arguments**, below).
    - The bullet "Nothing else converts": a `List`, a `SmallList` or a pointer to one leaves the list of refusals. Say which containers do not convert and what the two notes say.
    - A new paragraph after **Containers**, **Containers as arguments.** It has the two traits, the four conditions, the table of _Which arguments convert_, that the made call binds the impl's function (3.5), and that a callee which keeps the slice keeps a view of the container.
    - `c[a:b]` calls the functions of the container's impls of the two traits.
    - The lowering table: a row `total(list)` with `m__total(std__list__List__std__slice__AsSlice__as_slice__int(&list))`, and the new C name in the row `list[1:k]`.
- **Spec 7.13:** "an array or a slice converts to no slice" also names a container.
- **Spec 8.3:** in **Matching**, a container beside a `Slice<…>` parameter is matched by its slice's element type. The table's row for `List` becomes two: `T = int` for `List<int>`, and `T = const int` for a `const` one and for a `Heap<int>`. A pointer to a list is matched the same way and is then the conversion error.
- **Spec 8.8:** the compiler also knows `std::slice`'s `AsSlice` and `AsSliceMut` (7.14).
- **Rationale, `arrays-as-slices.md`:** a paragraph with the Cove call beside its C, why it helps, and that `sort::sort(list)` changes the list without a mark, as with an array. The sentence "so `list[:]` passes a list" changes. **Not chosen:** converting in an initializer or a `return`, where the slice would outlive a list that grows or is freed; a table of types in the compiler; one trait with both methods, which `Heap` could not implement. `lists-and-slices.md`: the containers give their elements by the traits.
- **Conventions, `functions-and-errors.md`:** a function that only reads or changes elements takes a `Slice`. Pass a container to it as it is, `sort::sort(names)`. The sentence "A literal or an array converts to a parameter" also names a container. Implement `AsSlice` for a type of your own whose elements lie side by side.
- **From C:** the rows of `qsort` (`v` in place of `v[:]`) and of `void f(const int *a, size_t n)` (`f(v)`).
- **Tour:** `sort::sort(v)`, and in **Containers** a clause that a `List` passes where a function takes a `Slice`.
- **`docs/build/editor-index.md`** (line 295): the `made` line also stands for a container's slice, at the `(` of the call.
- **`README.md:87`** and **`ROADMAP.md:81`:** a clause each.
- **`docs/releases.md`, Unreleased:** a new heading "New in the language" with the line "A `List`, a `SmallList`, a `Heap` and an arena's `Builder` pass to a `Slice` parameter as their elements: `sort::sort(list)`. A type of your own does with an impl of `std::slice`'s `AsSlice` or `AsSliceMut`."

**The Book:**

- `lists.md`: `sum(prices)`. The paragraph at line 98 says that a list, like an array, turns into a slice by itself when it is passed, and that `prices[1:3]` is a part. State once that a function which takes a `Slice<int>` can change the list.
- `reading-a-whole-file.md:93`: "so the list is passed as it is". Also line 49, `sorting-by-a-rule.md:55` and `a-log-analyser.md:163`.

**Standard library guides:**

- `slice.md`: lines 9 to 13, 57 and 97 to 106. It has the two traits, which types implement them, and `list[:]` as the form outside an argument.
- `list.md`: lines 133, 146, 149 and the three `show(…)` calls. `sort.md`: lines 17 and 146 to 148. `heap.md`: lines 147 and 152, and that a `Heap` passes read-only. `math.md:206`, `random.md:71` and `78`, `cli.md:193`, `map.md:77`, `timeit.md:145` and `157`.
- `io.md`, in the list at line 252: "A `List<char>` passes its `len()` bytes, not its capacity. Give it its length first with `resize`. An empty one reads nothing."

**What stays:** `dups.md:212` and `mandelbrot.md:223`, an initializer and an assignment, and `topwords.md:150`, a `String`'s bytes.

**Architecture:** `4-type-checker.md`, the list on `check_call_arguments` and the paragraph "A container is no slice": `slice_view`, its four users, and no pass of its own in inference. `sub_slice_type` takes the function from it. `4-type-checker-generics-and-vectors.md:77`: `find_std_functions`.

**ssot:**

- `array-slices.md`, Decisions: the two user decisions of 2026-12-31. They replace "The list guide and The Book of Cove teach passing a slice, `f(list[:])`" (2026-12-27), and in the plan choices "a `List` does not convert to one" (plan `list-indexing`) and the first two choices of plan `beginner-error-notes`. Add this plan's choices. The gap `slice-outlives-its-small-list` stays.
- `slices.md` and `element-access.md`: the methods are functions of the traits' impls. `generics.md`: inference. `exact-parameters.md`: a container is refused as an array is. The index lines follow.

---

## Potential Challenges

- **Other branches.** `str-under-percent-s` changes `check_internal.h`, the call of `note_format` at the end of `check_call_arguments`, `docs/releases.md`, `architecture/4-type-checker.md`, the ssot index, `map.md`, `sort.md`, `io.md`, `a-log-analyser.md` and `timeit.md`. The hunks are small and apart, so either order works; the second branch rebases. The parser branches add `docs/std/csv.md`, whose `Reader::over(text, fields.as_slice_mut(), …)` becomes `fields` when both are on `main`.
- **`args` and `call->args.edit()`.** `args` is a reference to the call's vector, and `view_as_slice` replaces the element in it. Read `args[i]` again after the call, as the code for `Str` does.
- **A second check of a call.** `call_with_addresses` checks a copy of a call. An argument that is a slice already has no `AsSlice`, so a second check changes nothing.
- **A `List` that a callee grows** while it reads the slice: the slice then points to freed memory. The same holds for `list[:]` and for a `Str` view. The spec's sentence on a kept view covers it.

---

## Critical Files

- [src/sema/check_expr.cpp:2457](../src/sema/check_expr.cpp#L2457), `view_as_str` and `make_view`: the precedent. [:901](../src/sema/check_expr.cpp#L901), `check_call_arguments`; [:850](../src/sema/check_expr.cpp#L850), `sliced_container` and `note_slice_refusal`; [:2586](../src/sema/check_expr.cpp#L2586), `sub_slice_type`.
- [src/sema/check_infer.cpp:121](../src/sema/check_infer.cpp#L121), `infer_type_args`.
- [src/sema/impls.cpp:804](../src/sema/impls.cpp#L804), `find_as_str_functions`.
- [plans/implemented/str-argument-conversion.md](implemented/str-argument-conversion.md), above all its Implementation Notes on the place of a made node and on the note.
- `docs/spec/7-14-arrays-as-slices.md`, `docs/spec/8-generics.md` (8.3) and `docs/conventions/doc-comments.md`.

---

## Non-Goals

- **`x[a:b]` on every type with `AsSlice`,** such as a `Heap` or a user's type. It would drop the `parts` column of `std_subscripts`. The user left it for a later plan (2026-12-31).
- **A `String` for a `Slice<char>` parameter.** `text.as_slice_mut()` stays written. A `String` is a text, and it has no `[]` by the user's decision. The user decided this too (2026-12-31).
- **A `Str` for a `Slice<const char>` parameter.** The user decided that no literal converts to one.
- **Containers in an initializer, an assignment or a `return`,** and element-type changes.
- **A `T` bounded by `AsSlice`** as an argument: `x.as_slice()` works, as `x.as_str()` does for `AsStr`.
- **Receivers:** a method of `Slice` is called on `list[:]`.

---

## Notes

[^table]: With the table, `sliced_container` already answers for the two lists, and the conversion would be one `if` and one `make_view`. Adding `Heap` and `Builder` to the table would also give them `[i]`, which they do not have, or need another column. Each new container of std would need a change of the compiler, and a user's type could never join.

[^hidden]: Tried on 2026-12-31 with a copy of `lib/` whose functions stand in trait impls: with `impl<T> List<T> { Slice<T> as_slice_mut() { return (Slice<T>){}; } }` in a program, `list[:].len` was 0 for a list of one element. Today the same impl is the error of spec 3.2.

[^lvalue]: A list returned by value is a copy of the struct. A `List`'s copy shares the elements, but a `SmallList`'s copy holds its own inline ones, so a write through its slice is lost without a message. An array that is no lvalue does not convert either. The rule is one condition, and `make()[:]` stays for a caller who knows that the elements are shared.

[^tried]: Checked with `build/release/cove` at 4ac7fff66 for `fixed[:]`, `heap.as_slice()`, a `const` array, and the clash of `sort::search(longs[:], i)`. Matching a `const` list as `int`, as today, would give the shorter error for `sort::sort(fixed)`, but would refuse `f(fixed)`, which works for a `const` array, and needs a rule for containers alone.

[^moved]: Tried on 2026-12-31 with a copy of `lib/`: all of `tests/std` passes `cove check --tests` without an error or a warning, in the same time and memory as before (0.37 s, 142 MB). `std::list`, `std::heap` and `std::mem::arena` import `std::slice` already, and `std::slice` imports none of them, so there is no import cycle. An impl in the type's own module is in scope wherever the inherent method was (spec 3.5). No C name of the four methods is written in `lib/`, `tests/` or `tools/`.

---

## Implementation Notes

- **A `const` list in `tests/diagnostics/container_for_slice`.** The plan keeps `sort::sort(fixed)` there. Its error now comes from the copy for `const int`, whose notes name places in `lib/std/sort.cove` by the absolute path of the checkout, which an `expected.txt` cannot hold. The row is `fill(fixed, 3)`, a generic function of the test's own, which gives the same error and one note in `main.cove`.
- **`tests/project/test_index_imports.sh`,** not in the plan's table, had the row `x = sum(p[0]);` with a conversion error, for a `List<int> *p`. It compiles now, as the plan says of the same line in `pointer_subscripts`, so the row is gone.
- **`slice_view`** also answers with `as_slice_mut` where a read-only slice is wanted from a type that has `AsSliceMut` alone and is not `const`, a case the plan's table does not have. Such a type was refused without a note, although it gives a slice. The rule: a container that can give a slice of the elements wanted does. Its readers, the conversion, inference, `x[a:b]` and the note, take the element type from the same answer (review round 1).
- **`infer_type_args`** has two passes, so its loop is over `late`, and the check of the pass is part of the check above it. A pointer to a container is matched through `held_object`, as the note does, not `sliced_container`: that asks for `[:]`, so `count(&heap)` got the advice to write type arguments (review round 1). The rule: inference and the note agree on what a pointer leads to.
- **`note_slice_refusal`** no longer asks whether Cove made the value. The one made value that reaches it is a slice already, which `slice_view` answers with none.
- **In `tests/std`,** one argument was `c.as_slice()` with a pointer `c`. It is `*c`, as a pointer does not convert.
