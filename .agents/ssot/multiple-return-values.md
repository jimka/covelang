# Multiple return values

A struct `<C name>__ret` per function, no tuples; return type lists at file scope and in impls and traits only; destructuring elements are a type and name or `_`; a multi-value call only as a destructuring source, `return g();` or a statement.

## Decisions

Multiple return values (spec 6.2–6.4): each function with a return type list returns its own struct `<C name>__ret`; there is no shared struct per list of types and no first-class tuple. Return type lists only on functions at file scope and in impls and traits, generic ones included (user decision, 2026-11-22), with no pointer declarators, typedefs or block-scope declarations for them (spec 9). A destructuring element is a type and a name, or `_`, nothing more; the call runs first, then the names come into scope one by one. A multi-value call is allowed only as a destructuring source, in `return g();`, or as a statement (`f();`, `(void)f();`).

## Known gaps

- The results struct tag `<C name>__ret`, or `<copy name>__ret` of a generic's copy, is not part of the whole-program collision check (spec 3.6), so a clash with a mangled struct tag is reported by the C compiler.
- The lowering of multiple return values needs a C compiler with C23 `auto` (gcc 13, clang 18).
- The parser declares each destructured name as it reads it, before the call, although spec 6.3 has the call run first, so with a typedef `T`, `int T, int U = f((T)1);` fails to parse because `(T)` is no longer a cast.
