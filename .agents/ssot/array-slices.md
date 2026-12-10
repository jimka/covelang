# Arrays as slices

`Slice<T>` a language item, as `Str` is for literals: an array converts to a slice where a slice is the target, `Slice<T>` to `Slice<const T>`, `s[i]` and `Slice::at` checked in every build, `s.data[i]` unchecked, `x[a:b]`; after tier 1, before the compiler port, with a review of std's pointer-and-length APIs.

## Decisions

Language-level slices (user decisions, 2026-12-10, on `research/language-slices.md`'s questions: "go with recommendations"):

- The type stays `std::slice`'s `Slice<T>`, which the compiler knows as a language item, as it knows `Str` for string literals (spec 7.7); no new type syntax (`T[]`, `[]T`, `T a[..]`).
- An array of known length converts to a `Slice<T>` or `Slice<const T>` where a slice is the target, in 7.7's places, its length counted by the C compiler; a `Slice<T>` converts to a `Slice<const T>` there too.
- `s[i]` on a slice value is element `i`, its index checked in every build, release included, with a failure path of its own that prints the index, the length and the Cove line and aborts, since `cove_assert__` is compiled out under `NDEBUG` (user decision, 2026-12-10, replacing the report's recommendation of a check under `asserts`: "it might be the expected behaviour"). `Slice::at` checks in every build too, since `s[i]` is defined through it; `List::at` keeps its debug `assert` until `List` gets `[]`. No profile key turns the check off; one can come later if a real program needs it. `s.data[i]` stays the unchecked form for an index already proven, which std's hot code uses. `[]` does not auto-deref. Measured in the report's section 4: no cost in loops up to `s.len`, about 4–5% in a binary search, about 55% in a gather by data-dependent indices.
- Sub-slicing syntax `x[a:b]` with an exclusive end and optional bounds (`x[:b]`, `x[a:]`, `x[:]`), on arrays and slices.
- A string literal does not convert to a `Slice<const char>`; literals convert to `Str` only.
- Timing: after Completing tier 1, before the compiler port, so the port is written with these forms. The same work reviews std's pointer-and-length APIs (57 pairs in 12 files on 2026-12-09) for where taking a slice would give std an edge or clean up code.

## Plan choices

None yet. The report's lowering, its refusals (a pointer, a parameter declared as an array, a returned automatic array, an array member of a call's result outside an argument), `slice_from` for `x[a:]` and its cost estimate are proposals for the plan, open to change.

## Known gaps

None yet; nothing is built.
