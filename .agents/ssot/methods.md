# Methods

Implicit `self` of type `T *`, `const T *` in a const method; `static` in an impl means no `self`, not private.

## Decisions

Methods take an implicit `self` of type `T *`, or `const T *` in a const method (`int len() const`); `static` inside impls means "no self", not private.
