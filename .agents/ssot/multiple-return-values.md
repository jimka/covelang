# Multiple return values

A struct `<C name>__ret` per function, no tuples; return type lists at file scope and in impls and traits only; destructuring elements are a type and name, `_`, or a typed discard `T _`; a multi-value call only as a destructuring source, `return g();` or a statement.

## Decisions

Multiple return values (spec 6.2–6.4): each function with a return type list returns its own struct `<C name>__ret`; there is no shared struct per list of types and no first-class tuple. Return type lists only on functions at file scope and in impls and traits, generic ones included (user decision, 2026-11-22), with no pointer declarators, typedefs or block-scope declarations for them (spec 9). A destructuring element is a type and a name, `_`, or a typed discard `T _`, nothing more; the call runs first, then the names come into scope one by one. `T _` is a typed discard, converted as `T name` would be and declaring nothing, rather than a variable named `_` (user decision, 2026-12-09, "Typed discard"). Typed discards build under `-Werror` (user decision, 2026-12-09: fix now). A multi-value call is allowed only as a destructuring source, in `return g();`, or as a statement (`f();`, `(void)f();`).

## Plan choices

Plan choices, not the user's and open to change (plan `typed-discard-destructuring`): a typed discard lowers to a `[[maybe_unused]]` variable `cove_r<line>_<col>_<i>__`, after the destructuring's temporary and the value's index.

## Known gaps

- The lowering of multiple return values needs a C compiler with C23 `auto` (clang 20) (`gap:needs-c23-auto`).
- The parser declares each destructured name as it reads it, before the call, although spec 6.3 has the call run first, so with a typedef `T`, `int T, int U = f((T)1);` fails to parse because `(T)` is no longer a cast (`gap:typedef-hidden-by-a-name-before-the-call`).
