# Compose

Go's embedding rules (shallowest wins, a same-depth clash is an error on use); no overriding or implicit upcasting; a promoted method's `self` is the field's address, or a copy of the field.

## Decisions

`compose` follows Go's embedding rules: shallowest depth wins, same-depth clashes error on use. No overriding, no implicit upcasting in v0. A promoted method's `self` is the composed field's address, `&c.base` or `&p->base`, or a copy of just that field, `(struct Shape[1]){ f().base }`, when the receiver is not an lvalue.

## Plan choices

From plan `beginner-error-notes` (2026-12-28; the user asked for the clearer message, the wording and design are the plan's and open to change): a composing struct, or a pointer to one, that meets the struct it composes keeps the conversion error, without the cast it advised, which is wrong unless the part comes first, and gets a note that shows `&letter.to` or `letter.to`. Every part of the wanted type is named, at any depth, and none preferred. No quick fix is offered. This decides nothing about implicit upcasting, which stays open (spec section 9).

## Details

These defaults were accepted as they stand, to be revisited once there is more experience with how Cove behaves. The known gaps below list them as scaffold choices, not settled design. Accepted 2026-11-10; the last two items are from the C-struct phase (2026-11-13 and 2026-11-17).

- `p->x` on a promoted field is an error that suggests `.` or the full path, consistent with `p->m()`.
- Each designator is looked up like `.` in the type the previous one reached, so `.pos.x = 1` and promoted fields at any depth work in initializers.
- A union cannot compose, and a union cannot be composed.
- The fields of C11 anonymous members count as depth 0, as in C, and a `compose` inside an anonymous member promotes into the enclosing struct.
- `compose V base;` is accepted when `V` denotes an unqualified Cove struct, including a typedef of an anonymous struct. That is looser than impl targets, which need a named struct.
- A field and a method with the same name at different depths: the shallower one hides the deeper, with no error. Spec 3.4's same-name error applies only to a struct's own fields.
- `offsetof` and other macros see the C layout: `offsetof(Circle, base.x)` works and `offsetof(Circle, x)` does not.
- A C struct with a definition can be composed (phase 4); an opaque one cannot.
- `compose` is allowed in a block-scope struct, but that struct cannot have impls.
- A promoted method from a module that isn't imported is not a candidate, so the search continues. This means adding an import can change what `c.m()` calls, as with extension methods. The alternative is to let an out-of-scope method block the name at its depth.
- A positional value after a promoted designator (`{ .x = 1, 2 }`) is an error, because C would silently put `2` into `base.y`.
- A designator that names a method, or a member a Cove struct doesn't have, is a Cove error.
- A temporary receiver copies only the composed field: `(struct Shape[1]){ make().base }`.
- The syntax is strictly `compose <type> <name>;`, with no qualifiers, attributes, several fields, bit-fields, arrays or initializers.
- Mixing rule: whole-initializing any composed field on a promoted name's path conflicts with that promoted name. An explicit path (`.base = {…}, .base.x = 1`) keeps C's override meaning.
- **Macro members** (POSIX `sa_handler`) are not promoted through a composed C struct; the lookup reports no member, and the full path works.
- **Brace lists of C structs** are followed like a Cove struct's, from the members their header defines; the rules of brace lists are in [Brace lists](brace-lists.md).

## Known gaps

- `compose` needs an unqualified struct with a definition, in Cove or in a header, possibly through a typedef, and a member a header reaches through a macro (`sa_handler`) is not promoted (`gap:composed-macro-member`), `->` does not reach promoted members (the error suggests `.`; `gap:arrow-to-a-promoted-member`), and the rule against mixing promoted and whole-field designators (spec 5.5) stops at an array index whose value Cove does not know, such as `sizeof(int)` (`gap:mixed-designators-behind-sizeof`): scaffold choices the spec does not cover, to be revisited.
