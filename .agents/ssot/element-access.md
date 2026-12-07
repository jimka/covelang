# Element access

A container's plain accessors (`at`, `data`, `get`, `as_slice`, `last`) are const and read-only, their `_mut` twins writable; a view's follow its element type; writes reported by the C compiler; `Map::next` waits for the iteration plan.

## Decisions

Const element access (user decisions, 2026-12-06): const methods are settled in tier 1, before the compiler port depends on the accessors (ROADMAP.md, Completing tier 1); earlier std choices are not fixed, "as long as we have good and performant results for the operations, it's fine"; accurate information first, so the API makes the compiler catch writes through a const container. The plain-name and `_mut` naming is kept rather than a language feature ("keep the read-only plan"), and the compiler plan `const-type-arguments` lands after this one, which does not wait for it.

## Plan choices

Plan choices of `plans/implemented/std-const-element-access.md`, not the user's and open to change: an accessor that gives the address of a container's elements, or of one element, is a const method returning `const T *` or `Slice<const T>` under the plain name, and its writable twin is not const, returns `T *` or `Slice<T>` and adds `_mut`, a suffix in every case, `as_slice_mut` included. The pairs: `List` and `SmallList` `data`/`data_mut`, `as_slice`/`as_slice_mut`, `at`/`at_mut`, `last`/`last_mut`; `Pool` `at`/`at_mut`; `Map` `get`/`get_mut`; `String` `data`/`data_mut`, `as_str` unchanged; `arena::Builder` `data`/`data_mut`, `as_slice`/`as_slice_mut`. A view (`Str`, `Slice<T>`) does not own its elements, so its accessors are const and give its element type's pointer. The read-only side keeps the plain names, since reads are most calls. Writes through a read-only result are left to the C compiler, which reports them at the Cove line through `#line`. `Map::get` and `get_mut` have separate bodies rather than a cast from one to the other, since a cast from `const V *` to `V *` draws `-Wcast-qual`, an error under `tests/run.sh`'s strict flags. Inside std, every method that is not const calls the writable twins. `Map::insert` keeps returning a `V *`, as a method that changes the map. `Map::next` is left to plan std-iteration-convention, which applies this rule to iteration, and `Arena::mark()` stays a const method returning `char *`, a position for `reset`, not element access.

## Known gaps

- A write through a read-only accessor's result is reported by the C compiler at the Cove line, in its words and spelling: `cannot assign to return value because function 'std__pool__Pool__at__main__Node' returns a const value` names the copy's C name, its column is the generated C's, and storing the result in a `T *` is only a warning (`discards qualifiers`) without `-Werror`.
- `Map::next` is const and returns a writable `Entry<K, V> *`, so a `const` map's keys and values can be changed through it, until std-iteration-convention applies the rule to iteration.
- A `.sort()` on `v.as_slice()`, a `Slice<const T>`, is reported by the C compiler only inside `std::sort`'s copy, not at the call; the spelling is `v.as_slice_mut().sort()`. It is the gap [Generics](generics.md) records for a const type argument, until plan `const-type-arguments` reports it at the use.
