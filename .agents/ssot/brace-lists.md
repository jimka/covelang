# Brace lists

Each nested aggregate has its own braces: brace elision is an error that names the member or element and shows its braces; `{}` and `{0}` stay; positional items follow C's current-object rule, a designator moving the place.

## Decisions

Brace elision is rejected, inner braces are required (spec 5.5, user decision, 2026-12-03): in a Cove file's brace list, an item for a struct, union, array or vector member or element is a brace list or an expression that initializes it whole, a value of its type, a string literal for an array of characters or a literal for a `Str`. Anything else, which C23 6.7.11 fills by brace elision, is an error that names the member or element, shows its braces with the items C would have given it, and cites C23 6.7.11. A vector's own list and a designator that names a nested member are not elision.

## Plan choices

Not the user's; open to change (2026-12-03):

- `{0}`, a list of the one item `0`, stays valid for any object, also one whose first member is an aggregate, as C's zero initializer that ported C uses; any other single item is checked as usual.
- An anonymous struct or union member counts as one member, as in C, so a positional item for it takes its own braces too.
- After the error the rest of the list is passed to C as written, so one cause gives one diagnostic; where Cove cannot tell whether an item needs braces, the list from there is passed to C as written too, and the first later item whose meaning depends on its place is warned about, as for other unknown places; a designator later in the list puts the place back.
- Where the error cannot count the items C would have given the aggregate, past a type Cove cannot tell, an array of unknown length or a vector, whose lanes Cove counts as written and whose vector items spread (spec 7.11), it shows the first item and `…`.
- `SemType::scalar`, libclang's word that a type Cove does not model is a scalar, decides that such a member, as `_Float16`, takes an item without braces.
- A brace list Cove cannot count, for an item that a macro makes several or whose macro has a type Cove cannot tell, a designator's index or an item that goes on inside an element, is asked about whole, and libclang gives the array's length; a struct's list is not followed after an item that is several, which a warning says at the first later item whose meaning depends on its place, instead of asking which member each item fills (plan `macro-item-count`, 2026-12-28).
- A question about a macro declares the Cove functions, variables and types that its expansion names, as its locals, so the macro has its type and no item is judged by its macro's text (plan `macro-table-length`, 2026-12-28).

From `plans/implemented/checker-c-rules.md`, 2026-12-02: where an item's place depends on what Cove cannot see, the warning comes at the first later item whose meaning depends on its place, not at the cause. Since plan `macro-item-count`, 2026-12-28, that is a brace list, an array or a pointer where the list's object has a member or element that is no scalar (`place_matters`), not only a string literal or a brace list: C took an array for a slice's pointer, with the length 0 and without a message. An index Cove cannot compute loses no place in the list's own array, whose elements have one type.

## Known gaps

- An item without braces for a member or element whose type Cove cannot tell is an aggregate (a type it cannot see that libclang does not read as a scalar, or a type parameter in a generic body), or an item of such a type for an aggregate, as a header macro C does not take as the aggregate's initializer (macro-calls.md), is not reported as elision (`gap:elision-of-an-untold-aggregate`): Cove cannot tell whether it is, so the list from there is passed to C as written, with a warning only at a later item whose meaning depends on its place.
- Items past the end of a list's object are left to the C compiler, which reports them (`gap:items-past-the-end`).
- In a struct's list, an item whose macro has a type Cove cannot tell, or that joins a string literal with a macro, as `"x" NAMES`, counts as one; one that gives several, as `"x" NAMES` with `#define NAMES "a", "b"`, or designated items, as `.a = 1, .b = 2`, has the item after it placed at the wrong member, so that a string literal there is a false error, or, where that member is a pointer, a `Str` after it gets the length 0 without a message (`gap:several-items-of-an-untold-macro`; plan `macro-item-count`): libclang tells no comma of an expansion it does not type. An item of a type Cove cannot tell after a lost place gets no warning either, as `{ PAIR, NEXT }` with `NEXT` for a block-scope enumerator.
- The length of an array is untold where a macro in its list takes an alignment and the list names an object that a question does not declare exactly, as one with an `alignas` or an attribute, as `ALO(v)` with `#define ALO(x) [__alignof__(x)] = 1`, and where its list has a macro that libclang gives no type, as one that names a block-scope enumerator. A slice of such an array in its own module has C's length; in another module, whose header declares the array without a length, it is Cove's error that the array has no length (`gap:untold-length-of-an-exported-array`; plan `macro-table-length`), but the C compiler's for an array declared by a typedef of `T[]`, where a macro names the array, and in an `inline` or generic function of the array's module, whose copy C reads in the other module. Closing it needs the attributes of objects in their stand-ins.
