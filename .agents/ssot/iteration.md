# Iteration

`iter()` and `iter_mut()` return a walk whose `next()` gives addresses, then null; maps and sets walk a group at a time; lists give their `Slice`, which is its own walk; a walk of elements with no address, a bit set's, returns a bool and writes the element; no `Pool` iteration; the rules for new containers.

## Decisions

Iteration (user decisions, 2026-12-06): one iteration convention gets a plan in tier 1, before the containers planned after it, which follow it (ROADMAP.md, Completing tier 1); `Pool` gets no walk; a `for` statement over a walk comes later (NOTES.md, item 11); the plan works with the language as it is, and a language addition is a separate proposal.

Index walks (user decision, 2026-12-09): `BitSet`'s walk is `size_t i; while (it.next(&i))`, its `next` writing the element and returning a bool, since a walk giving the element or `NOT_FOUND` measured slower ([Bit sets](bit-sets.md)); the other containers keep their walks, an address, then null.

Map walk (user decision, 2026-12-10): a map or set walk keeps its group's first slot, as plan std-map-walk-speed made it, although it measured about 3% slower at default flags on clang 20, the build `make test` and users' programs use, for 9 to 16% less time with `x86-64-v3` and the group-wise rebuild's 6% less on puts.

## Plan choices

Plan choices of `plans/implemented/std-iteration-convention.md`, not the user's and open to change: a container that can tell which of its slots hold elements has `iter()`, a const method giving read-only elements, and, where writing is allowed, `iter_mut()`, giving writable ones; each returns a walk by value, whose `next()` returns the next element's address, or null after the last, the pull iterator of Zig and Rust with null for Zig's empty optional. A walk is generic over its element type, so `map::Iter<const Entry<K, V>>` and `map::Iter<Entry<K, V>>` are one type for both constness. A walk copies its container's pointers and keeps no pointer to the container, so a write through an element does not make the loop reload the container's fields. `next()` ends with `__builtin_assume` that its address is not null, so the caller's test folds away and a slice walk vectorizes as an index loop. Maps and sets walk a group of control bytes at a time with the mask `group::match_full` gives, as Abseil's and hashbrown's iterators do. The walk keeps the current group's first slot, so each element is one add from it (plan std-map-walk-speed, 2026-12-09), accepted with the figures in that plan's Implementation Notes, 2% slower than before at default flags on clang 20 in the study that proposed it and about 3% in the plan's own measurements, faster or level elsewhere. `Map::next(&cursor)` and `Set::next(&cursor)` are removed with no alias, as `std::vec` was renamed; `_Table::next(at)` was removed when `rehash` moved to the group walk (plan std-map-walk-speed). `Iter` is declared in `std::map`, made by the internal `_Table::iter<E>()`, and passed on by `std::set`'s export list. `List::iter()` and `SmallList::iter()` repeat `as_slice()`, and `iter_mut()` `as_slice_mut()`, so that changing a container keeps every walk as written. `Slice::next()` takes the first element off, so a slice is its own walk, and `Slice::iter()` returns a copy; a slice has no `iter_mut()`, since a view's access follows its element type. `Pool` has no `iter()`: a slot does not record whether it is in use, and a bit per slot cost every `add` and `remove` 30 to 55% in a C model.

`SegmentedIter`'s `next()` assumes each loaded shelf non-null rather than the returned address, which let the caller's loop vectorize (plan std-segmented-list, 2026-12-06): the assumption on the address reached only each shelf's first element after clang's loop rotation, and a null test stayed in the loop.

The containers planned after this one follow these rules. A walk whose elements have addresses returns the address, then null; one whose elements have none has `bool next(T *out)`, which returns false after the last, leaving `*out` alone:

| Container | `iter()` | `iter_mut()` | Notes |
| --- | --- | --- | --- |
| binary heap | `Slice<const T>`, in heap order | none | changing an element would break the heap's order |
| `Deque<T>` (`std::deque`) | `deque::Iter<const T>`, a walk over both runs, front to back | `deque::Iter<T>` | `as_slices()` gives the two runs read-only, `as_slices_mut()` writable (plan std-ring-buffer) |
| segmented list | a walk segment by segment | the same, writable | valid until the next `push`, `pop`, `clear` or `free`; the addresses it gives stay valid as their elements do; built: `list::SegmentedIter`, shelf by shelf (plan std-segmented-list) |
| ordered map, ordered set | a walk in key order, holding a node and an index | values writable, keys only to free them | as `Map`'s; built: `ordered::Iter`, which climbs through the nodes' parent links, and `iter_from(key)` and `iter_from_mut(key)` start a walk at the first key not less than `key`, which is how a range is read (plan std-ordered-map) |
| bit set | a walk whose `next(&i)` writes the next set bit's index to `i` and returns true, then false | none | its elements have no address; built: `bitset::Iter`, in `map::Iter`'s shape (plan std-bit-set), `bool next(size_t *out)` since plan std-bitset-walk-speed |
| directory | `fs::Dir`, its own walk, `bool next(Entry *out)` | none | names valid until the next step; built: plan std-path-and-fs |
| command-line arguments (`std::cli`) | `Args` itself, from `Args::make(argc, argv)`; `next(&arg)` writes each `Arg` and returns true, then false | none | an `Arg` has no address; `value()` and `rest()` take arguments out of the walk (plan std-cli) |

## Known gaps

- An entry or key removed during a walk, while its group is the one being walked, may still be returned (`gap:entry-removed-during-its-groups-walk`), since the walk holds that group's mask.
- `Pool` has no iteration (question 1 of plan std-iteration-convention).
- A walk of a 10,000-entry `Map` misses parity with Rust's `HashMap` at default flags only ([How std compares](../../docs/performance/results.md), `Map walk 10000`, `make bench-compare` at commit 4794612f, 2026-12-10). There Rust's walk of its map with SipHash takes 6 to 11% less time than std's, in the release profile, at `-O3` and on clang 22; its map with foldhash reads 0.911 to 1.19, its spreads up to 23%. With `x86-64-v3`, std's walk takes 4 to 5% less than Rust's in every build. std's walk is 1.4 to 2.3 times as fast as Abseil's `flat_hash_map` and Zig's `StringHashMap`. A likely cause of the gap, not measured: hashbrown counts the entries left and stops after the last, where `Iter` scans to the end of the table. Plan std-map-walk-speed added the group pointer; since it, clang 22's walk is within 4% of clang 20's, where the run of 2026-12-09 found it 24 to 56% slower.
