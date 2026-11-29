# Auto-deref

At any pointer depth; arrays do not decay for `.`; object-like macros are typed, function-like macros are C.

## Decisions

Auto-deref on `.` applies at any pointer depth, and arrays do not decay for `.` (spec 4.1). `arr.x` is an error, because a future `arr.m()` should mean a method on the array, not on its first element; auto-deref at any depth closed what used to be a spec open question. Object-like macros are typed (spec 2.4, user decision 2026-11-17): one whose expansion is an expression has the C type of that expansion (`stdout` is `FILE *`, `NULL` is `void *`), so `.` auto-derefs it (`stdout.x` → `stdout->x`); function-like macros are C, not Cove: `.` on their result is plain C.

## Known gaps

- A conditional between `T *` and `void *` has type `T *`, since the `void *` may be `NULL`, so `.` on `c ? p : vp` emits `->` and the C compiler reports the error.
