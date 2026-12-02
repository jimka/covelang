---
depends-on: [c-declaration-records, macro-definitions, ast-structure]
budget: "src/: at most 150 code lines of net growth by the Verification formula, about 260 in all with comments and blank lines"
---

# Checker C Rules — Implementation Plan

## Overview

Four checker rules differ from C (group 17 of the cornerstones report). Each was checked at the stack tip (3ad0fc7) with `cove check`/`cove emit`:

- **The conditional's pointer type drops the pointee qualifiers.** `branches_type` returns the first branch when `same_type` holds, and `same_type` ignores qualifiers ([src/sema/check_expr.cpp:650](src/sema/check_expr.cpp#L650), [src/sema/types.cpp:875](src/sema/types.cpp#L875)). So `(k ? ps : cs).set(2)`, with `S *ps`, `const S *cs` and a `set` that is not const, passes, while `(k ? cs : ps).set(2)` gets spec 3.1's error. C23 6.5.15p6 gives both a pointer to `const S`.
- **`Tr::m(p)` requires a pointer to a struct** ([src/sema/check_impl.cpp:546](src/sema/check_impl.cpp#L546)). With `impl Hash for int` and `impl Digest for int`, `n.hash()` says "call it as 'Hash::hash(p)' or 'Digest::hash(p)'", and `Hash::hash(&n)` is then rejected, so neither method can be called.
- **Brace elision stops the cursor.** The cursor that places positional items gives up at the first item that might start brace elision ([src/sema/check_compose.cpp:72](src/sema/check_compose.cpp#L72)), and never follows a C struct's list. *Brace elision* is C's rule that lets the items of a nested aggregate go without their own braces. So `struct R { In in; Str s; }` with `R r = { 1, 2, "abc" };` emits `{1, 2, "abc"}`: the literal is not made a `Str`, and C fills `r.s.data` and leaves `r.s.len` 0, silently. `{ 1, 2, { 1, 2, 3, 4, 5 } }` for a `float<4>` after the `In` misses spec 7.11's lane-count error.
- **A parameter redeclared in the body's outermost block is not reported** ([src/sema/resolve.cpp:287](src/sema/resolve.cpp#L287)). `int f(int x) { int x = 2; … }` and `int g(int x, int x);` both pass.

The plan fixes the four in the type checker, the resolver, the header reader's tag members and `SemType`. Brace elision needs two facts no stage keeps today: an array's length, and which anonymous member a flattened field came from. Both are recorded where the type is built. **Size budget (hard):** `src/` grows by at most **150 code lines** net, about **260** with comments and blank lines, counted by `## Verification`'s formula. The estimate is about 225 lines added and 100 removed.[^budget] Tests and documents are not counted. The plan follows `c-declaration-records`, `macro-definitions` and `ast-structure`.[^order]

---

## Architecture Decisions

### The conditional's pointer type is C's composite: the pointee takes both branches' qualifiers

When both branches are pointers, `pointer_branch_type` returns a pointer to the chosen branch's pointee with the qualifiers of both pointees added (C23 6.5.15p6). `branches_type` sends every case with a pointer branch to `pointer_branch_type` before the `same_type` test, which now only serves the other kinds. `same_type` is not changed, since spec 7.13 rule 3 says `[[exact]]` does not compare nested qualifiers.[^same-type]

| Branches | Type today | Type after |
|---|---|---|
| `S *`, `const S *` | `S *` | `const S *` |
| `const S *`, `S *` | `const S *` | `const S *` |
| `volatile int *`, `const int *` | `volatile int *` | `const volatile int *` |
| `S *`, `nullptr` | `S *` | `S *` (unchanged) |

Which pointer wins when one is `void *` stays as it is: plan `unknown-reasons` (G) decides null pointer constants there. The qualifier union applies to whichever pointee wins.

### `Tr::m(p)` takes a pointer to any type an impl of `Tr` is for

`trait_call_type` accepts any pointer whose pointee has an impl of `Tr` in scope, found by `find_type_trait_impl`, which already handles built-in and pointer types (`impl_type_symbol`). The receiver is still `T *` exactly, with no auto-deref and no implicit `&` ([.agents/ssot/impls-and-traits.md:16](.agents/ssot/impls-and-traits.md#L16)).

| Call | Today | After |
|---|---|---|
| `Hash::hash(&n)`, `int n`, `impl Hash for int` | error: must point to a struct | calls `Hash`'s `hash` |
| `Show::show(&s)`, `char *s`, `impl Show for char *` | error | calls it |
| `Shape::area(p)`, `struct P p` | error: must point to a struct | error: must be a pointer to a type that implements 'Shape' |
| `Hash::hash(p)` in `f<T: Hash>(T *p)` | error: must point to a struct | error: call it as `p.hash()` (spec 8.7) |

A pointer to a type parameter gets its own error, because `find_type_trait_impl` finds no impl for a `T` and "'T' does not implement trait 'Hash'" would be false when `T` has the bound.

### Positional items follow C23 6.7.10's current-object stack

The cursor becomes a stack of frames, one per object being filled: the list's own object at the bottom, and one more for each aggregate that brace elision or a designator entered. This is C23 6.7.10's *current object* rule, the way gcc and clang place items, so every place Cove computes is the place the C compiler uses.[^cursor-precedent] For each item:

1. Finished frames above the bottom are popped, and the frame below moves past the aggregate.
2. The item goes to the top frame's next member or element: a struct's next member, the one member of a union, an array's next element up to its length, or a vector's next lane up to its stored lanes (4 for a 3-lane vector, as C stores it).
3. An item that is a brace list, or whose member or element is not an aggregate, initializes that member or element.
4. An expression item for an aggregate (struct, union, array or vector) initializes it whole when it has its type. For a `Str`, a plain literal has that type once converted (spec 7.7). For an array, only a string literal of a matching character type does (C23 6.7.10p15). Otherwise brace elision pushes the aggregate's frame, and the item goes to its first member or element.
5. A designated item restarts from the bottom frame: each designator's step points the stack into the object it names, and the item is then placed as in steps 2 to 4 (C23 6.7.10p18). Positional items after it continue from the next member or element.

| List | Where the items go |
|---|---|
| `R r = { 1, 2, "abc" };`, `struct R { In in; Str s; }` | `in.a`, `in.b`, `s` (a `Str` of length 3) |
| `D d = { .in.b = 5, "abc" };`, `struct D { In in; Str s; }` | `in.b`, then `s` |
| `U u = { 1, 2, "abc" };`, `struct U { int x; union { int i; float f; }; Str s; }` | `x`, the union's `i`, `s` |
| `W w = { 1, 2, 3, 4, "abc" };`, `struct W { c_rec r; Str s; }`, `struct c_rec { int a[2]; union { int i; float f; }; int z; };` in a header | `r.a[0]`, `r.a[1]`, `r.i`, `r.z`, `s` |
| `Outer o = { "one", 1, 2 };`, `struct Outer { Entry e; int x; }`, `struct Entry { Str key; int value; }` | `e.key` (a `Str` of length 3), `e.value`, `x` |
| `V3 v = { 1, 2, 3, 4, 5 };`, `struct V3 { float<3> v; int k; }` | `v`'s four stored lanes, then `k`; the `4` is an error (below) |

A C struct's list is followed like a Cove struct's, from the members `c-declaration-records` keeps on each definition's TagInfo. The `Outer` row changes meaning: spec 7.7 says today that brace elision starting at an enclosing aggregate keeps C's meaning, which the user decided to delete with this fix.[^outer]

### An array type keeps its length

`SemType` gains `std::optional<uint64_t> length`, part of its interning key: an array's element count where Cove computes it, none for `[]`, a variable length or a size it cannot evaluate. `lower_type` takes it from `constant_value` of the size expression. The header reader takes it from `clang_getArraySize`, and both caches write it. `same_type` keeps ignoring it, so no existing comparison changes.[^length]

### A flattened field records the anonymous member it came from

`Field` gains `TagInfo *anonymous`: for a field that a C11 anonymous struct or union member contributes, that member's own tag, the outermost one when they nest; null otherwise. Both `collect_fields` set it, the checker's for Cove structs and the header reader's for C structs. The reader makes the anonymous member's tag through `tag_of`, so its fields are read by the code that reads every tag's. `init_members` then builds one list of positional members from `fields_of`, for Cove and C structs alike: a field with no anonymous member is a member, and a run of fields with the same anonymous member is one member of that member's type.[^anonymous]

### A converted literal that brace elision placed is printed with the designators that place it

A literal converted to `Str` prints as a brace list, `{ "one", sizeof("one") - 1 }` (spec 7.7). In a frame above the bottom, C would read that brace list as the initializer of the enclosing aggregate the elision entered, not of the `Str`. So the checker records, on the item's `Initializer`, the designators of the place the stack reached, `placed_at`, `.e.key` for the `Outer` row, and the printer writes `{.e.key = { "one", sizeof("one") - 1 }, 1, 2}`. A designated item whose value brace elision placed, `.e = "one"`, gets the whole path too, printed in place of its own designators. Positional items after a designator continue from the next member, as they did after the elided literal, so the rest of the list keeps its places. An anonymous member adds no designator, since C names its members directly. The precedent is `Designator::composed_path`, text the checker records for the printer ([src/parse/ast.h:517](src/parse/ast.h#L517)).

### Where the place depends on what Cove cannot see, Cove says so

The stack stops following a list in these cases, each with a reason:

| Cause | Reason in the warning |
|---|---|
| an expression item for a member or element whose type Cove cannot see | `the item on line N initializes a member or element whose type Cove cannot see` |
| an expression item of a type Cove cannot see, for an aggregate | `the item on line N has a type Cove cannot see, so it may fill 'struct In' or start brace elision into it` |
| brace elision or a designator into an array whose length Cove cannot compute | `the item on line N goes into an array whose length Cove cannot compute` (or `the designator on line N …`) |
| a designator index Cove cannot compute | `the designator on line N has an index Cove cannot compute` |
| a designator into a member whose type Cove cannot see | `the designator on line N goes into a member whose type Cove cannot see` |
| a brace list whose own type Cove cannot see | `its type is one Cove cannot see` |

Later positional items get no type and print as written. The first later item whose meaning depends on its place, a literal that would convert to `Str` or a brace list, gets one warning per list: `Cove cannot tell which member or element this item initializes, so it is passed to C as written: <reason> (spec 5.5)`. An item whose place no longer matters to Cove, such as an integer, gets none, since C gives it its meaning either way.[^lost-warning] A designated item puts the stack back on its path, as C does, unless its own designators are one of the causes above.

The cursor also stops, with no warning, after an error and where C rejects the list itself: an item after a promoted designator (spec 5.5's error), a designator that names no member or indexes past an array's end, a list for an incomplete struct. The C compiler or Cove's own error already says what is wrong there.

### A 3-lane vector's hidden lane is an error when brace elision reaches it

A 3-lane vector is stored as 4 lanes (spec 7.11), and brace elision fills all 4, as gcc and clang do. An item that brace elision puts in the fourth lane is an error: `this item fills the hidden fourth lane of 'float<3>', which C stores but Cove does not count; give the vector its own braces (spec 7.11)`. The item is still placed in that lane, so the places after it stay C's. This mirrors spec 7.11's rule for a vector's own brace list, which allows no more lanes than the vector has.[^hidden-lane]

### Parameters and the body's outermost block are one scope

`resolve_stmt` does not push a scope for the function's body block, so the body's declarations join the parameters' scope that `resolve_function_body` pushed (C23 6.2.1p4). `redeclares` counts a parameter as an ordinary identifier. So a body declaration named like a parameter, and two parameters of one name, are reported by the existing rule. The message names a parameter as such: `'x' is already a parameter of this function, on line 1 (C23 6.7)`. The line comes from a small helper that reads the earlier declaration's line from whichever of `decl`, `param` and `enumerator` it holds, which also fixes the null `enumerator` read a parameter would otherwise reach. For a definition, the parameters are declared twice, once by `resolve_params` for the declarator and once by `resolve_function_body`; the two identical errors are reported once ([.agents/ssot/diagnostics.md](.agents/ssot/diagnostics.md)).

---

## Public API

```cpp
// src/sema/types.h
struct SemType { /* ... */ std::optional<uint64_t> length; };  // Array: its element count, where Cove computes it
struct Field { /* ... */ TagInfo *anonymous = nullptr; };       // the anonymous member it was flattened from, or null
const SemType *TypeTable::array_of(const SemType *element, std::optional<uint64_t> length = std::nullopt);

// src/parse/ast.h
struct Initializer {
    /* ... */
    /** Type checking: a literal converted to Str in a place brace elision reached, its designators: `.e.key` (7.7). */
    std::string placed_at;
};

// src/sema/check_internal.h
/** One object a brace list is filling (C23 6.7.10p17): its type, the members or elements items fill, and the next. */
struct InitFrame {
    const SemType *type = nullptr;
    std::vector<InitMember> members;     // a struct's or union's positional members, anonymous ones as one
    const SemType *element = nullptr;    // an array's or vector's element, or a scalar in braces itself
    std::optional<uint64_t> count;       // members, elements or stored lanes; none for an array of unknown length
    uint64_t next = 0;
};

/** Where the next positional item of a brace list goes (C23 6.7.10p17-20). */
struct InitCursor {
    std::vector<InitFrame> frames;          // the list's own object first; empty when its type is unknown
    std::optional<std::string> lost;        // why the place is unknown: a reason to warn with, or empty for none
    const Ident *after_promoted = nullptr;  // the previous item's promoted designator, if it had one (spec 5.5)
};

struct DesignatedFields { /* ... */ std::optional<std::string> lost; };  // as InitCursor::lost, for the items after it

// Checker, replacing positional_type's and follow_designators' roles:
InitCursor start_cursor(const SemType *target);                    // signature unchanged
std::vector<InitMember> init_members(TagInfo &tag);                // from fields_of, for Cove and C structs
InitFrame frame_for(const SemType *type);
const SemType *positional_type(InitCursor &cursor, Initializer &value);   // now a Checker member
const SemType *place_value(InitCursor &cursor, Initializer &value);
bool push_frame(InitCursor &cursor, const SemType *type, const std::string &subject);
bool follow_steps(InitCursor &cursor, const Loc &loc, const std::vector<DesignatedStep> &steps);
bool enter_member(InitCursor &cursor, const std::string &name);

// src/sema/check_expr.cpp (free, beside is_std_str)
/** True if convert_literal_to_str converts `expr` for a `Str` target (spec 7.7). */
bool converts_to_str(const Expr *expr);
```

---

## Internal Structure

The free helpers in `check_compose.cpp`'s anonymous namespace:

```cpp
bool finished(const InitFrame &frame);         // frame.count && frame.next >= *frame.count
void advance(InitFrame &frame);                // a union's frame ends after one member: next = *count; else next + 1
const SemType *subobject(const InitFrame &f);  // f.element, else f.members[f.next].type
bool is_character(const SemType *type);        // char, signed char or unsigned char (C23 6.2.5)
bool fills_whole(const SemType *aggregate, const Expr *value);  // step 4 of the stack rule
std::string designator_path(const InitCursor &cursor);          // `.e.key`, `[2].key`: each frame's next
```

`fills_whole`: for an array, `strip_parens(value)` is a `StringLiteral` whose type is an array and whose element is `same_type` as the aggregate's element, or both elements are character types; for anything else, `same_type(value->sem, aggregate)`. `designator_path` writes `[next]` for a frame with an `element`, `.name` for a member with a name, and nothing for an anonymous member.

`frame_for(type)`: an array or vector sets `element` to its base and `count` to `length` (an array) or `stored_lanes(lanes)` (a vector); a struct or union sets `members` to `init_members(*type->tag)` and `count` to their number; anything else, a scalar in braces as in `int x = { 1 };` or a type parameter, sets `element` to the type itself and `count` to 1. A struct without a definition gets no members, so every item is past its end.

`place_value`, the core:

```cpp
const SemType *Checker::place_value(InitCursor &cursor, Initializer &value) {
    std::string item = "the item on line " + std::to_string(value.loc.line);

    for (;;) {
        while (cursor.frames.size() > 1 && finished(cursor.frames.back())) {
            cursor.frames.pop_back();
            advance(cursor.frames.back());
        }

        InitFrame &frame = cursor.frames.back();
        if (finished(frame)) return nullptr;        // past the end, which the C compiler reports
        const SemType *sub = subobject(frame);
        // hidden-lane error when frame.type is a vector and frame.next >= frame.type->lanes
        bool aggregate = is_record(sub) || sub->kind == SemKind::Array || sub->kind == SemKind::Vector;
        if (!value.is_list && is_unknown(sub)) { cursor.lost = item + " initializes …"; return nullptr; }
        if (!value.is_list && aggregate) { check_expr(value.expr); convert_literal_to_str(value.expr, sub); }
        if (value.is_list || !aggregate || fills_whole(sub, value.expr)) {
            // placed_at = designator_path(cursor) when cursor.frames.size() > 1 and value.expr->str_literal is set
            advance(frame);
            return sub;
        }
        if (is_unknown(value.expr->sem)) { cursor.lost = item + " has a type …"; return nullptr; }
        if (!push_frame(cursor, sub, item)) return nullptr;     // brace elision
    }
}
```

`push_frame` sets `cursor.lost` to `subject + " goes into an array whose length Cove cannot compute"` and returns false for an array without a length; otherwise it pushes `frame_for(type)`. Copy any member type into a local before `push_back`, since it can move the frames.

`follow_steps` resizes `frames` to 1, then for each step pushes, after the first, the frame of the top frame's current member or element (`push_frame` with `"the designator on line N"`), and points it: a field step by `enter_member(cursor, step.field->name)`, an index step by `next = index`. A field not found or an index past a known count sets `lost` to `""` and returns false. `enter_member` looks for the name among the top frame's members. If no member has it, it takes the first anonymous member whose tag's fields have the name, sets `next` to it, pushes that member's frame and looks again.

`positional_type`: after a promoted designator, spec 5.5's error as today and `lost = ""`. While `lost` holds a reason and the item is a brace list or `converts_to_str(value.expr)`, warn once and set `lost = ""`. Then `lost ? nullptr : place_value(cursor, value)`.

The designated branch of `check_initializer_list`:

```cpp
type = designated_type(item, target, resolved);

if (!cursor.frames.empty()) {  // a designator starts from the list's own object (C23 6.7.10p18)
    cursor.lost = resolved.lost;

    if (!cursor.lost && follow_steps(cursor, resolved.first, resolved.steps)) {
        type = place_value(cursor, *item.value);
    }
}

cursor.after_promoted = resolved.promoted_at;
```

`Designator` has no `loc` of its own, so the designator's line comes from `resolved.first`, which `designated_type` sets.

---

## Ordered Implementation Steps

1. **Conditional.** In `pointer_branch_type` ([src/sema/check_expr.cpp:620](src/sema/check_expr.cpp#L620)), return `_types.pointer_to(_types.with_quals(chosen->base, a->base->quals | b->base->quals))` for two pointers, `chosen` being the branch the `void *` rule picks today. In `branches_type` ([check_expr.cpp:650](src/sema/check_expr.cpp#L650)) test `is_pointer(a) || is_pointer(b)` first and return `pointer_branch_type(a, b)`, then `same_type`, then arithmetic, then `_types.unknown()`. Check: the conditional rows of `## Expected Behaviour`.
2. **`Tr::m(p)`.** In `trait_call_type` ([src/sema/check_impl.cpp:543-554](src/sema/check_impl.cpp#L543)) replace `points_to_tag` by "is a pointer to a type Cove can see", with the message `the first argument of '<Tr::m>' must be a pointer to a type that implements '<Tr>', but it has type '<type>' (spec 3.4)`. Before `find_type_trait_impl`, a pointee of kind `Param` is the error `'<Tr::m>' cannot be called through a pointer to type parameter '<T>'; call it as 'p.<m>()', which calls the bound's method (spec 8.7)`. Update the comment above the check and `report_missing_trait_impl`'s doc comment ("the type `p` points to"). Check: `grep -n 'point to a struct' src/` finds nothing.
3. **Parameter scope.** In `resolve_stmt` ([src/sema/resolve.cpp:1546](src/sema/resolve.cpp#L1546)) skip `push_scope`/`pop_scope` for `stmt == _function->body` when `_function` is set. In `redeclares` ([resolve.cpp:1277](src/sema/resolve.cpp#L1277)) add `ref.param != nullptr` to `ordinary`. In `declare_local` ([resolve.cpp:1262](src/sema/resolve.cpp#L1262)) take the line from a new `static uint32_t declared_line(const LocalRef &ref)`, and write `is already a parameter of this function` when the earlier declaration is a parameter. Update `resolve_function_body`'s and `redeclares`' doc comments. Check: the `redeclared_local` rows below.
4. **Array length.** Add `SemType::length` and its place in `TypeTable::make`'s key and the `_interned` tuple ([src/sema/types.h:31](src/sema/types.h#L31), [types.h:175-178](src/sema/types.h#L175), [src/sema/types.cpp:389](src/sema/types.cpp#L389)). `array_of` builds the type itself with the length instead of calling `derived`. In `lower_type` ([src/sema/check_type.cpp:22](src/sema/check_type.cpp#L22)) pass `constant_value(type->array_size)`'s value when it is Known, at least 0 and at most `UINT64_MAX`. In `convert_unqualified` ([src/sema/c_headers.cpp:1014](src/sema/c_headers.cpp#L1014)) pass `clang_getArraySize(type)` when it is at least 0. `write_type` ([c_headers.cpp:1813](src/sema/c_headers.cpp#L1813)) writes the length after `bits`, `-` for none, before the spelling `c-declaration-records` adds; `read_type` reads it back and passes it to `array_of`. Reword the comments that say semantic types keep no size ([types.h:303](src/sema/types.h#L303), [types.cpp:1024](src/sema/types.cpp#L1024)): a question's stand-in has one element because it needs only the element type.
5. **Anonymous members.** Add `Field::anonymous` as the struct's last member, so aggregate initializations stay valid. In the checker's `collect_fields` ([src/sema/check_type.cpp:503](src/sema/check_type.cpp#L503)) replace the recursion by: `TagInfo &inner = _types.tag_for_definition(*group->base->tag);`, then each field of `fields_of(inner)` copied with `anonymous = &inner`. In the reader's `collect_fields` ([src/sema/c_headers.cpp:1140](src/sema/c_headers.cpp#L1140)) do the same with `tag_of(clang_getTypeDeclaration(type))`. `instance_fields` ([src/sema/types.cpp:648](src/sema/types.cpp#L648)) copies `anonymous`. The cache's member line ([c_headers.cpp:1883](src/sema/c_headers.cpp#L1883)) writes the anonymous tag's index (`_tag_ids`, 0 for none) after the type place's column; `read_tag_fields` ([c_headers.cpp:1729](src/sema/c_headers.cpp#L1729)) gains the `tags` vector and reads it. Check: `grep -n 'collect_fields(\*group' src/sema/check_type.cpp` finds nothing.
6. **Cursor types.** In [src/sema/check_internal.h:126-154](src/sema/check_internal.h#L126) add `InitFrame`, replace `InitCursor`'s fields as in `## Public API`, add `DesignatedFields::lost`, and declare the Checker members. Add `Initializer::placed_at` ([src/parse/ast.h:529](src/parse/ast.h#L529)).
7. **`converts_to_str`.** Add it beside `is_std_str` ([src/sema/check_expr.cpp:49](src/sema/check_expr.cpp#L49)): through `Paren`, either branch of a `Conditional`, and the literal test `convert_literal_to_str` applies, whatever form `ast-structure` gave that test. `convert_literal_to_str`'s literal branch calls it, so the two cannot differ.
8. **The stack.** In [src/sema/check_compose.cpp](src/sema/check_compose.cpp): delete `positional_type` (line 23), `follow_designators` (46) and `might_elide_braces` (72); add the helpers, `frame_for`, `place_value`, `push_frame`, `follow_steps`, `enter_member` and the new `positional_type` of `## Internal Structure`; rewrite `start_cursor` (190: null target `lost = ""`, unknown `lost = "its type is one Cove cannot see"`, else one frame) and `init_members` (207, over `fields_of`); change `check_initializer_list` (235) to the designated branch above and drop its `cursor.lost = … might_elide_braces` line. In `designated_type` (303) set `out.lost` at the unknown-type branch and the unknown index as in the reasons table, and to `""` when the loop ends with no type and no reason.
9. **Printer.** In `initializer_text` ([src/backend/c_printer.cpp:1015](src/backend/c_printer.cpp#L1015)) print `placed_at + " = "` in place of the item's designators when `item.value->placed_at` is not empty.
10. **Tests**, the rows of `## Expected Behaviour`; then the documents of `## Documentation Impact`, ARCHITECTURE.md items 3, 4 and 6, and the `.agents/ssot` files listed there.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_compose.cpp` |
| Modify | `src/parse/ast.h` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `tests/diagnostics/const_methods/main.cove`, `expected.txt` |
| Modify | `tests/errors/trait_call_receiver/expect` |
| Modify | `tests/run/builtin_impls/main.cove`, `expected.txt` |
| Modify | `tests/diagnostics/generic_bounds/main.cove`, `expected.txt` |
| Modify | `tests/diagnostics/redeclared_local/main.cove`, `expected.txt` |
| Create | `tests/run/brace_elision/main.cove`, `rec.h`, `expected.txt` |
| Create | `tests/diagnostics/brace_list_places/main.cove`, `half.h`, `expected.txt` |
| Modify | `docs/spec.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/compose.md`, `impls-and-traits.md`, `editor-refactoring.md`, `generics.md`, `string-literals-as-str.md` |

---

## Expected Behaviour

All rows are covered by `make test`; none needs manual checking.

**Conditional** (`tests/diagnostics/const_methods`, a new function at the end, with `struct S` and a `set` that is not const):

| Code | Result |
|---|---|
| `(k ? ps : cs).set(2);` | spec 3.1's error: `method 'set' is not const, so it cannot be called on a const receiver; …` |
| `(k ? cs : ps).set(2);` | the same error (as today) |
| `(ps ?? cs).set(2);` | the same error |
| `(k ? ps : ps).set(2);` | no error |

**`Tr::m(p)`:**

| Code | Result |
|---|---|
| `tests/run/builtin_impls`: `trait Digest { size_t hash(); }`, `impl Digest for int { size_t hash() { return (size_t)*self * 10; } }` in `main.cove`, `int seven = 7;`, `io::printf("%zu %zu\n", hash::Hash::hash(&seven), Digest::hash(&seven));` | prints `7 70` |
| `tests/errors/trait_call_receiver` (unchanged source) | `the first argument of 'Shape::area' must be a pointer to a type that implements 'Shape', but it has type 'struct P' (spec 3.4)` |
| `tests/diagnostics/generic_bounds`: `size_t hashed<T: Hash>(T *p) { return Hash::hash(p); }` with a local `trait Hash { size_t hash(); }` | `'Hash::hash' cannot be called through a pointer to type parameter 'T'; call it as 'p.hash()', which calls the bound's method (spec 8.7)` |

**Parameters** (`tests/diagnostics/redeclared_local`): the existing `int parameter(int x) { int x = 1; … }` gains `main.cove:39:9: error: 'x' is already a parameter of this function, on line 38 (C23 6.7)`. A new prototype `int pair(int y, int y);` gives the same error at its second `y`. A nested block's `int x` in a function with parameter `x` stays allowed: add `int shadow(int x) { { int x = 2; return x; } }` with no error.

**Brace lists** (`tests/run/brace_elision`, printing each value; the file starts, after its imports, with `#pragma GCC diagnostic ignored "-Wmissing-braces"`, since gcc and clang warn about brace elision under `-Wall`): every row of the stack table in `## Architecture Decisions` but the `V3` one, each `Str` printed with its length, plus:

| Code | Result |
|---|---|
| `static const Outer table = { "one", 1, 2 };` | `table.e.key` length 3, `table.e.value` 1, `table.x` 2: the designator form is a valid static initializer |
| `struct V { float<4> v; Str s; }`, `V v = { 1, 2, 3, 4, "abc" };` | `v.v[3]` 4, `v.s` length 3 |
| `Pair p = { { "a", 1 }, "bc" };`, `struct Pair { Str a; Str b; }` | `p.a` is C's: `data` `"a"`, length 1; `p.b` length 2 |
| `rec.h`: `struct c_rec { int a[2]; union { int i; float f; }; int z; };` | read through `import c "rec.h";` for the `W` row |

**Places Cove cannot see** (`tests/diagnostics/brace_list_places`, `cove emit`; `half.h` holds `typedef _Float16 half; half make_half(void);`):

| Code | Diagnostic |
|---|---|
| `struct H { half h; Str s; }`, `H h = { 1, "lost" };` | at `"lost"`: `warning: Cove cannot tell which member or element this item initializes, so it is passed to C as written: the item on line N initializes a member or element whose type Cove cannot see (spec 5.5)` |
| `struct Q { In in; Str s; }`, `Q q = { make_half(), "lost" };` | at `"lost"`: the same warning, reason `the item on line N has a type Cove cannot see, so it may fill 'struct In' or start brace elision into it` |
| `struct A { int n[sizeof(int)]; Str s; }`, `A a = { 1, 2, 3, 4, "lost" };` | at `"lost"`: reason `the item on line N goes into an array whose length Cove cannot compute` |
| `Str words[4] = { [sizeof(int) / 2] = "a", "lost" };` | at `"lost"`: reason `the designator on line N has an index Cove cannot compute`; `"a"` converts, no warning for it |
| `Q fine = { { 1, 2 }, "kept" };` | nothing |
| `struct N { half h; int k; int m; }`, `N n = { 1, 2, 3 };` | nothing: no later item depends on its place |
| `struct V3 { float<3> v; int k; }`, `V3 v3 = { 1, 2, 3, 4, 5 };` | at `4`: `error: this item fills the hidden fourth lane of 'float<3>', which C stores but Cove does not count; give the vector its own braces (spec 7.11)` |
| `struct V4 { In in; float<4> v; }`, `V4 v4 = { 1, 2, { 1, 2, 3, 4, 5 } };` | `error: this brace list gives 5 lanes, but 'float<4>' has 4 (spec 7.11)`, at the inner list |

`describe_type` decides how `float<3>` is spelled in the two errors; the expected file takes what it prints.

The existing `tests/diagnostics/compose_initializers` and `tests/run/str_literals`, `compose_rules` and `compose_index_designators` pass unchanged.

---

## Verification

- `make` builds with clang-tidy; `make test` through the guarded wrapper passes once.
- `grep -n 'might_elide_braces\|follow_designators' src/` finds nothing; `grep -n 'point to a struct' src/ tests/` finds nothing.
- `grep -n 'cannot follow a brace list\|enclosing aggregate keeps' docs/spec.md` finds nothing; `grep -n 'positional brace list whose place' .agents/ssot/compose.md` finds nothing; `grep -n 'scope of their own' .agents/ssot/editor-refactoring.md` finds nothing.
- Size: with `BASE` the branch this plan started from, `git diff -U0 "$BASE"...HEAD -- src/ | grep -E '^[+-]' | grep -vE '^(\+\+\+|---)' | grep -vE '^[+-]\s*($|//|/\*|\*)'`, added minus removed: at most 150.

---

## Documentation Impact

- **`docs/spec.md` 3.4:** the table row for `Tr::m(p, args)` reads "Method `m` from trait `Tr`'s impl for the type `p` points to, with `p` passed as `self`".
- **3.8**, the Calls bullet: one sentence, "`Tr::m(&x)` calls a trait's method too: with `impl Hash for int` and `impl Digest for int` both defining `hash`, `n.hash()` is ambiguous (3.4) and `Hash::hash(&n)` calls `Hash`'s."
- **5.5:** a bullet on positional items: they follow C's current-object rule (C23 6.7.10), with brace elision, designators that move the place, a union's one member, an anonymous member counted as one member, and a 3-lane vector's four stored lanes (7.11). Cove places every item this way, a C struct's members included, and checks it against its member or element. Give the `R`, `D` and `W` rows as a small table. Then the rule of the warning: where the place depends on a member or item type Cove cannot see, or an array length or designator index it cannot compute, the later items pass to C as written, and the first of them that is a literal that would become a `Str` (7.7) or a brace list gets a warning that says why.
- **7.7:**
    - Line 856: "including a brace list item whose position the compiler follows (5.5)" becomes "including a brace list item, wherever brace elision and designators place it (5.5)".
    - Line 859, by the user's decision: delete "Where the compiler cannot follow a brace list's position (5.5), a literal item keeps its C meaning." and the `Outer` sentence that follows it. The first sentence gains "also where brace elision into an enclosing aggregate brought the item", with the `Outer` row as its example (`o.e.key` `"one"` of length 3, `o.e.value` 1, `o.x` 2).
    - The lowering table gains the row `static const Outer o = { "one", 1, 2 };` → `static const struct m__Outer o = {.e.key = { "one", sizeof("one") - 1 }, 1, 2};`.
    - The "Why the lowering is C23-equivalent" paragraph gains a sentence: a designator puts the brace list where brace elision put the literal, and the positional items after it continue from the next member, as they did after the literal (C23 6.7.10).
- **7.11**, the Brace lists bullet: "An item that brace elision from an enclosing list (5.5) puts in a 3-lane vector's hidden fourth lane is an error; give the vector its own braces."
- **8.7**, after "a bound's static functions cannot be called yet": "`Tr::m(p)` with `p` a pointer to a `T` is an error; `p.m()` calls the bound's method."
- **ARCHITECTURE.md:**
    - Item 3, after the `redeclares` sentence: parameters and the body's outermost block are one scope (`resolve_function_body`, `resolve_stmt`), so a local named like a parameter, or a second parameter of one name, is reported as `'x' is already a parameter of this function`.
    - Item 4: a sentence on `InitCursor`'s frames, `place_value`, `follow_steps`, the lost reasons and their warning, `Initializer::placed_at`, and `init_members` over `fields_of` with `Field::anonymous`.
    - Item 6: `SemType::length` from `clang_getArraySize`; `Field::anonymous` from `tag_of` of the anonymous record; both in the cache's `type` and member lines.
- **`.agents/ssot/compose.md`:** line 29 becomes "Brace lists of C structs are followed like a Cove struct's, from the members their header defines." Line 33 drops the clause from "a positional brace list whose place the frontend cannot follow" to "an anonymous member)". A new "Plan choices of checker-c-rules (2026-12-02), not the user's" paragraph: the warning only at the first item whose meaning depends on its place; the hidden-lane error; the designator lowering of an elided literal.
- **`impls-and-traits.md` line 30:** drop "and `Tr::m(p)` needs `p` to point to a struct, so their trait methods are called as `x.m()`". Add to Details: "`Tr::m(p)` takes a pointer to any impl target; a pointer to a type parameter is an error that points to `p.m()` (plan choice of checker-c-rules)."
- **`editor-refactoring.md` line 57:** drop "a body's outermost local named like a parameter (the resolver gives parameters a scope of their own) and"; the rest of the clause names only the two typedefs.
- **`generics.md` line 16:** the reason "since semantic types do not keep array sizes" becomes "since a copy's C name does not spell an array's size". The rule itself stays.
- **`string-literals-as-str.md`:** a line under Decisions referring to spec 7.7: a literal item fills a `Str` wherever brace elision places it, by the user's decision of 2026-12-01 to delete the sentence that kept C's meaning.

---

## Potential Challenges

- **Plan `unknown-reasons` (G) rewrites `pointer_branch_type`'s `void *` and integer rules.** Whichever plan lands second keeps the qualifier union on the two-pointer result.
- **`lower_type` now calls `constant_value` for every array size.** `constant_value` cuts its own cycles (`_constants_in_progress`), and an array size it cannot evaluate only leaves the length unknown.
- **A function returning a type Cove cannot see may gain a warning of its own in plan G**, at `make_half()` in `brace_list_places`. Whichever plan lands second adds that line to the expected file.
- **`-Wmissing-braces` under `-Wall`** rejects brace elision in `tests/run`'s strict C. The `#pragma GCC diagnostic ignored` line, which clang honours too, keeps it to that test.
- **The frames vector can move on `push_back`.** Copy any member type into a local first, as `## Internal Structure` says.
- **Interning by length** makes `int[2]` and `int[3]` different `SemType` pointers. `same_type` compares them structurally, as every comparison of types does, and an array is never a type argument, so no instance key changes.

---

## Critical Files

- [src/sema/check_compose.cpp](src/sema/check_compose.cpp): the cursor being replaced, `designated_type` and `designated_field`; the precedent for the stack.
- [src/sema/check_internal.h:126-154](src/sema/check_internal.h#L126): `InitMember`, `InitCursor`, `DesignatedStep`, `DesignatedFields`.
- [src/sema/check.cpp:204](src/sema/check.cpp#L204): `check_initializer`, which converts a literal and recurses into lists.
- [src/sema/check_expr.cpp:620-662](src/sema/check_expr.cpp#L620), [check_expr.cpp:862](src/sema/check_expr.cpp#L862): the branch types and `convert_literal_to_str`.
- [src/sema/check_type.cpp:414-507](src/sema/check_type.cpp#L414): `fields_of` and the checker's `collect_fields`.
- [src/sema/c_headers.cpp:1090-1146](src/sema/c_headers.cpp#L1090): `tag_of` and the reader's `collect_fields`, as `c-declaration-records` leaves them.
- [src/sema/impls.cpp:84](src/sema/impls.cpp#L84): `impl_type_symbol`, which finds impls of built-in and pointer types.
- [src/sema/resolve.cpp:287](src/sema/resolve.cpp#L287), [resolve.cpp:1247-1288](src/sema/resolve.cpp#L1247), [resolve.cpp:1546](src/sema/resolve.cpp#L1546): the scopes and the redeclaration rule.
- [src/backend/c_printer.cpp:1003](src/backend/c_printer.cpp#L1003): `initializer_text`.
- `plans/c-declaration-records.md`: the tag records the stack reads.

---

## Non-Goals

- **Nested qualifiers that differ between `?:` branches** (`int **` beside `const int **`) are a C constraint violation that the C compiler reports. Cove leaves it there, as it leaves every other incompatible pair of branch pointers.
- **Which pointer wins beside a `void *`, and which integers count as null:** plan `unknown-reasons` (G).
- **Calling a bound's method as `Tr::m(p)`** on a `T`: an error with a pointer to `p.m()`; supporting it would duplicate `bound_method_call_type`.
- **A braced string literal for a character array**, `char s[] = { "abc" };`, initializes the whole array in C; the stack places the literal at element 0. Nothing Cove decides depends on that place: a character array holds no `Str`, no brace list and no promoted designator, and the C compiler reads the list itself.[^char-array]
- **Excess items** past the end of a list's object are left to the C compiler, which reports them.

---

## Notes

[^budget]: Estimate by file, code lines added and removed: `check_compose.cpp` about 150 added and 85 removed (the helpers 33, `frame_for` 16, `place_value` 30, `push_frame` 8, `follow_steps` 16, `enter_member` 16, the rest in `positional_type`, `start_cursor`, `init_members`, `check_initializer_list` and `designated_type`; `positional_type`, `follow_designators`, `might_elide_braces` and the old `init_members` removed); `check_internal.h` +13; `check_expr.cpp` +14 (`converts_to_str` 10, the branch types 4); `c_headers.cpp` +12; `check_type.cpp` +7; `check_impl.cpp` +6; `resolve.cpp` +5; `types.h`/`types.cpp` +5; `ast.h` +1; `c_printer.cpp` +3. That is about 225 added and 100 removed, about 125 net. The stack replaces the cursor rather than adding to it, so the old cursor's special cases (a single designator restarts, everything else is lost) go away.

[^same-type]: The report's original finding also proposed that `same_type` compare nested qualifiers. Spec 7.13 rule 3 says `[[exact]]` does not compare them, so that half was refuted. C's composite type only adds the qualifiers of the two pointees (C23 6.5.15p6); deeper levels must already be compatible, which the C compiler checks.

[^cursor-precedent]: The precedent is the existing cursor in `check_compose.cpp` ([src/sema/check_compose.cpp:190](src/sema/check_compose.cpp#L190)), which already placed items by C's rule as far as it could and gave up where elision or a nested designator began; its own plan named the stack as the exact form it deferred (`plans/implemented/compose.md`, footnote `cursor`). Keeping the cursor and adding cases for each kind of elision was rejected: every case would be a rule of its own, and C's rule is one loop. The behaviour was checked with gcc 13 and clang 18 on the table's lists: both place the items as the table says, the 3-lane vector included.

[^outer]: The `Outer` sentence of spec 7.7 described what the old cursor did once it lost its place, not a choice made for its own sake: the plan that added literal conversion said a literal after a lost place keeps C's meaning "as CLAUDE.md's known gaps already describe for designators" (`plans/implemented/str-literals.md`). With the place known, the existing rule, a positional literal for a `Str` fills it whole, applies there too. Keeping C's meaning only when the elision began at an enclosing aggregate would need the stack to remember where each elision began, a rule of its own that gives `Outer`'s `"one"` a length of 1.

[^length]: An array's length is the only fact brace elision into an array needs that no stage kept: `int a[2]` followed by a `Str` member places the `Str`'s item after exactly two elements. A side table keyed by declaration was rejected, since nested arrays (`int m[2][3]`) carry their inner lengths only in their element types. The length is also correct C: `int[2]` and `int[3]` are different types (C23 6.2.7), though `same_type` keeps treating them as one for now, as nothing needs the difference.

[^anonymous]: C fills an anonymous member as one member, by its first member for a union (C23 6.7.2.1p15, 6.7.10p17), but `TagInfo::fields` flattens anonymous members for member lookup, so the order of positional members was lost for C structs (`plans/implemented/c-struct-features.md`, footnote `brace-lists`). Recording the anonymous member on each field keeps the flattened list every lookup reads and adds what the cursor needs. Building the list from `fields_of` for Cove structs too replaces the checker's separate walk of the struct's declaration, so one function serves both. A generic struct's anonymous member keeps the generic's member types, as the old walk did; nothing places items by those types inside a generic body, since a scalar item for a `T` is already an error there.

[^lost-warning]: The warning names the first item that may be placed wrongly, which is where a reader would look. Warning at the cause instead would fire on lists whose later items do not depend on their place, such as `{ x, 2, 3 }`, which C reads correctly whatever Cove knows. An item that depends on its place is either a literal that would become a `Str`, which C would otherwise read as `char` data, or a brace list, whose designators, literals and vector lanes Cove checks against the type it initializes.

[^hidden-lane]: Counting only the 3 visible lanes would put the fourth item in the next member while C puts it in the hidden lane, so every later place would be wrong. Counting 4 lanes silently would let a value disappear into a lane Cove's own rules say does not exist. gcc 13 and clang 18 both put a fifth item for `struct { float<3> v; int k; }` into `k`.

[^order]: `c-declaration-records` gives each C definition its own TagInfo and members, which the stack reads. `ast-structure` types prefixed string literals and sets the literal test of `convert_literal_to_str`, which `converts_to_str` and `fills_whole` read. `macro-definitions` changes `designated_field`'s signature in `check_compose.cpp`, the file the stack rewrites, so it lands first to keep the two edits apart. `enum-integer-model` changes `common_arithmetic`, which `branches_type`'s arithmetic case calls; this plan does not touch that case. `unknown-reasons` (G) is planned beside this one and edits `pointer_branch_type` too (`## Potential Challenges`).

[^char-array]: Special-casing it would cost a rule in `fills_whole` for a list item, for a place no Cove decision reads.

## Implementation Notes

- **An instance's anonymous members.** The plan's footnote `anonymous` says that nothing places items by the generic's member types an anonymous member keeps. A list for an instance does: with `struct Box<T> { int n; struct { T a; T b; }; Str s; }`, `Box<int> b = { 1, 2, 3, "abcd" };` enters the anonymous member, whose fields are the generic's `T`, and `2` then got the error "cannot convert 'int' to 'T'". `InitFrame::instance` keeps the instance whose struct holds a frame's object, and `frame_for` replaces the parameters in an anonymous member's types by its arguments (`bind_type_params`, `TypeTable::substitute`). `tests/run/brace_elision` has the row.
- **Restructuring: `impl_type_symbol` and the kinds impls are for.** The plan accepts any pointer to a type Cove can see. `impl_type_symbol` keyed every type that is not a struct by `mangled_type`, which spells an array, the type of `nullptr` and an unknown type as `int`, so `Hash::hash(&numbers)` with `int numbers[3]` would have called `impl Hash for int`'s method, and a pointer to an array met `impl int *`'s methods (audit round 1 found the first, the fix's own reading the second). A first version filtered the pointee kinds in `trait_call_type`; the rule now lives in `impl_type_symbol`, which returns null unless the type, below its pointer levels, is a struct, built-in or vector type (spec 3.8), so every caller, method calls, `T::f()` paths, bounds and `Tr::m(p)` alike, reads it, and `trait_call_type` keeps the plan's test. `Hash::hash(&numbers)` gets "'int[]' does not implement trait 'Hash'" (`tests/diagnostics/generic_bounds`). The type parameter's message writes `p` as notation, as the ambiguity message's `Hash::hash(p)` does.
- **A literal after an elided aggregate.** The plan prints the designators of a converted literal's place only when the stack is above its bottom frame at the item. gcc 13 reads a brace list right after a vector that brace elision filled as a vector's (`{ 1, 2, 3, 4, { "abc", 3 } }` for `struct { float<4> v; Str s; }` is "incompatible types when initializing type 'float' using type 'char *'", where clang 18 and C23 6.7.10 give `s`). So a converted literal also takes its place's designators when the items before it left the stack above its bottom frame: `R r = { 1, 2, "abc" };` prints `{1, 2, .s = { "abc", sizeof("abc") - 1 }}`. Spec 7.7 says so.
- **Array lengths through `view`.** `Checker::view_in` rebuilds an array type from its element and dropped the length, so `Str n[2]` in a struct lost it where `init_members` views the member; it passes `SemType::length` on.
- **A list for a type parameter.** The plan's `frame_for` makes a type parameter a scalar in braces, one element of its own type, so `T d = (T){0};` in a generic body, which `tests/diagnostics/generics_bodies` allows, got "cannot convert 'int' to 'T'". Where its items go depends on each copy's type argument, which a body checked once cannot see (spec 8.4), so `start_cursor` gives such a list the reason `its type is type parameter 'T', which a generic body cannot look into`: an integer passes as before, and a literal that would become a `Str` or a brace list gets the warning (`tests/diagnostics/brace_list_places`, spec 5.5).
- **A union's frame** keeps all its members, so a designator can point it at a later one, and `advance` ends it after one item; the old cursor kept only the first.
- **`constant_count`.** `lower_type` and `designated_type` share one helper for "a constant Cove computes that is not negative", which replaced `designated_type`'s three lines.
- **`derived`** takes the length, so `array_of` stays a call of it.
- **Size.** By `## Verification`'s formula, `src/` grows by 315 − 110 = 205 counted lines, 55 over the budget of 150, and 490 − 147 = 343 lines in all, against about 260. The plan's estimate of the stack (`check_compose.cpp` +150 −85) left out the brace lines of its own functions and `take_place`, the step it splits out of `place_value`; the notes above add the instance substitution, the impl kinds in `impl_type_symbol`, the type parameter's reason and the designators after an elided aggregate. Every line serves a row of the plan; my choice pending the user's review.
- **Audit round 1.** B2, the coverage: `tests/diagnostics/brace_list_places` also pins the three reasons it lacked, a list whose own type Cove cannot see, a designator through a member of such a type and a designator into an array of uncomputed length; `generic_bounds` pins `Hash::hash` through a pointer to an array, and `builtin_impls` a trait call through a pointer type's impl (`hash::Hash::hash(&word)`, `word` a `const char *`). B3: the documentation and decision commits are split by functionality. B1, the size, stays the user's review. B4, a type Cove cannot see that libclang reads as a scalar, such as `_Float16`, loses the place and warns, though elision cannot start at a scalar: recording that fact on the unknown type would let the stack go on. It changes the unknown types that plan `unknown-reasons` restructures and the plan's `H`, `Q` and `N` rows, so it is not made here; my choice pending the user's review, recommended for `unknown-reasons`. Invariant of the B4-related rule kept: the stack stops only where a fact it needs is missing, and says which.
- **Audit round 2.** B1, the coverage of the second call `impl_type_symbol` no longer gets wrong: `tests/diagnostics/builtin_impl_calls` calls `pa.deref()` with `int (*pa)[3]` and `impl int * { int deref() }`, which is now "'int[] *' has no method named 'deref'" where it called the `int *` impl's method. The round's ADVISORY items stay as they are (the index's own `has_impls` filter, now redundant, is base code).
