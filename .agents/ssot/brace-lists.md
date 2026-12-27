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

From `plans/implemented/checker-c-rules.md`, 2026-12-02: where an item's place depends on what Cove cannot see, the warning comes at the first later item whose meaning depends on its place, a literal that would become a `Str` or a brace list, not at the cause.

## Known gaps

- An item without braces for a member or element whose type Cove cannot tell is an aggregate (a type it cannot see that libclang does not read as a scalar, or a type parameter in a generic body), or an item of such a type for an aggregate, as a header macro C does not take as the aggregate's initializer (macro-calls.md), is not reported as elision (`gap:elision-of-an-untold-aggregate`): Cove cannot tell whether it is, so the list from there is passed to C as written, with a warning only at a later item whose meaning depends on its place.
- Items past the end of a list's object are left to the C compiler, which reports them (`gap:items-past-the-end`).
- A header macro that expands to several items, `int a[] = { MANY };` with `#define MANY 1, 2, 3`, counts as one item in the length Cove gives the array, 1 where C has 3, so a slice of it is too short, without a message, and `a[0:3]` is an error (`gap:length-of-a-macro-of-several-items`). Older than plan `integer-to-pointer-error`, whose review found it; closing it needs the number of items that the expansion gives.
