# `get_or` on the Maps and `ops::compare` — Implementation Plan

## Overview

Two small additions to std, both decided by the user (2026-12-28):

1. `get_or(key, otherwise)` on `std::map::Map` and `std::ordered::OrderedMap`: the value of the key, or `otherwise` when the key is not there. `counts.get_or(word, 0)` replaces `counts.get(word) ?? 0`, which gives a pointer.
2. `ops::compare(a, b)`: the three-way comparison of two values of any type with `ops::Ord`, so that numbers can be compared outside generic code.

**Size budget (hard):** 40 lines of code in `lib/`, doc comments not counted, and 0 in `src/`.

---

## Architecture Decisions

### `get_or` calls `get`

`get_or` is written `inline` beside `get` in the same impl and calls it, so there is one lookup. Precedent: `Heap` and `Slice` methods that call their sibling. The value is returned by value, and `otherwise` is a `V` by value.

### `compare` takes its operands by value

`inline int compare<T: ops::Ord>(T a, T b)` calls the bound's `a.compare(&b)`.[^by-value] Precedent: `max<T: ops::Ord>(T a, T b)` in the documents.

### The type argument comes from both operands

Both operands must have one type, by the rules of spec 8.3. `ops::compare(name, "ada")` with a `Str name` converts the literal. Two literals infer `const char *`, whose order is by address, as `sort` orders pointers; the doc comment says so and points to `ops::compare<Str>("a", "b")`.

---

## Public API

```cove
// impl … Map<K, V> and impl … OrderedMap<K, V>, L the key's form
inline V get_or(L key, V otherwise) const;

// std::ops
inline int compare<T: ops::Ord>(T a, T b);
```

---

## Ordered Implementation Steps

1. `tests/std/source/map_test.cove`, `ordered_test.cove`: tests of `get_or`; see them fail, then add `get_or` after `get` in `lib/std/map.cove` and `lib/std/ordered.cove`, with doc comments. Guide pages `docs/std/map.md` and `docs/std/ordered.md`, and the maps paragraph of `docs/tour/memory-containers-and-algorithms.md`. Plan choices in `.agents/ssot/maps.md` and `ordered-maps.md`.
2. `tests/std/source/ops_test.cove`: tests of `compare`; see them fail, then add `compare` after `Ord` in `lib/std/ops.cove`. Guide page `docs/std/ops.md`, which says that the module has no code. Use `ops::compare` in the examples that write `(a > b) - (a < b)` or its longer form: `Ord`'s doc comment, `docs/std/ops.md`, `sort.md`, `heap.md`, `docs/tour/bounds-and-operators.md`. A row in `docs/from-c/types-and-functions.md`. Plan choices in `.agents/ssot/bounds-and-operator-traits.md`.
3. `make PROFILE=release api-docs` with each step.

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/map.cove`, `lib/std/ordered.cove`, `lib/std/ops.cove` |
| Create | `tests/std/source/ops_test.cove` |
| Modify | `tests/std/source/map_test.cove`, `tests/std/source/ordered_test.cove` |
| Modify | `docs/std/map.md`, `ordered.md`, `ops.md`, `sort.md`, `heap.md`, `README.md` |
| Modify | `docs/tour/memory-containers-and-algorithms.md`, `docs/tour/bounds-and-operators.md`, `docs/from-c/types-and-functions.md` |
| Modify | `docs/api/`, by `make api-docs` |
| Modify | `.agents/ssot/maps.md`, `ordered-maps.md`, `bounds-and-operator-traits.md`, `README.md` |

## Expected Behaviour

All are unit tests in `tests/std`.

| Call | Result |
| --- | --- |
| `get_or` on an empty map | `otherwise` |
| a key that is there, one that is not | its value; `otherwise`, and `len()` is unchanged |
| a key whose value is 0, `otherwise` 7 | 0 |
| a `String` key looked up by a literal, a `Str` and a `String` | the same as `get` |
| a const map | allowed |
| `ops::compare(INT_MIN, INT_MAX)`, reversed, equal | -1, 1, 0 |
| `ops::compare(0, UINT64_MAX)` as `uint64_t` | -1 |
| `double` 1.5 and 2.5; a NaN and 1.0 | -1; 0, as neither is less |
| `Str` "app" and "apple"; a `Str` and a literal | negative; as the bytes order |
| a struct with an impl of `Ord` | the impl's result |

## Verification

`make test ONLY='std* api* docs* site project/test_vscode'`, and the machine code of `ops::compare` on two `int`s beside `(a > b) - (a < b)`.

## Non-Goals

- `get_or` on a set, or a form that builds the fallback only when it is needed: `get` with an `if` does that.
- `docs/book/`: its Part 4 is written separately.
- std's own `(a > b) - (a < b)` in `bench.cove`: an import for one line.

## Notes

[^by-value]: By pointer, a literal or a computed value would need a variable first. An `int` or a `Str` goes in
    registers, and the C compiler drops the copies where it inlines the call. A large struct is better compared by its
    own `a.compare(&b)`, which its doc comment says.

## Implementation Notes

- The bound of `compare` is written `T: Ord`, since the module that declares the trait does not import itself.
- The audit's one blocking finding: with a function `compare` in `std::ops`, the API reference linked the bare word
  `compare` in the doc comment of `Key::compare_key` to it instead of to the trait's method. The comment now names
  `Ord::compare`. No other link of the reference changed its target. The fixes of the audit change comments and
  documents only, and were checked by the reference's and the site's checks, not by a second reviewer.
