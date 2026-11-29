# Temporary receivers

A method call on a receiver that is not an lvalue copies it into `(struct T[1]){ x }`.

## Decisions

A method call on a receiver that is not an lvalue copies it into a one-element array compound literal, `(struct T[1]){ x }` (spec 3.4 step 6, 7.4). A compound literal lives until the end of its block, which covers the full expression. Chains like `v.scale(2).scale(0.25f)` need nothing extra because the inner call returns a pointer.
