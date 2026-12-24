# Ops Key — Implementation Plan

## Overview

std's maps and sets today have a second set of lookups for string keys: `get_str`, `get_str_mut`, `remove_str`, `contains_str`, `iter_from_str` and `iter_from_str_mut`, in a second impl of `Map`, `Set`, `OrderedMap` and `OrderedSet` bounded by `string::AsStr` ([lib/std/map.cove:722](lib/std/map.cove#L722), [lib/std/set.cove:233](lib/std/set.cove#L233), [lib/std/ordered.cove:1183](lib/std/ordered.cove#L1183), [lib/std/ordered.cove:1469](lib/std/ordered.cove#L1469)). This plan replaces them with one trait, `ops::Key<L>`. A *key form* is the type a key is looked up by: `String`'s is `Str`, and a type with no impl of `Key` is its own form. `get`, `get_mut`, `remove`, `contains`, `iter_from` and `iter_from_mut` then take the form, `L`, instead of `K`. A `Map<String, int> m` is looked up by `m.get(name)`, `m.get("ada")` or `m.get(view)`, and a `Map<int, int>` by `n.get(5)` as before. It is plan 3 of 3 of design C, variant C2, of [research/lookup-form.md](research/lookup-form.md) section 4.3. Plan 2, bound-decided impl parameters, is the base this branch starts from.

The compiler gets four things. `std::ops::Key` becomes a trait it knows, as it knows `Float` ([src/sema/impls.cpp:417](src/sema/impls.cpp#L417)). Every type with no impl of `Key` satisfies `Key` with itself as the form, in the one function that answers what a type implements a trait with, `implemented_arguments` ([src/sema/impls.cpp:476](src/sema/impls.cpp#L476)). A copy calls the right function for a bound's `key()` and `compare_key()` on such a type. And a lookup's argument converts to its form, as a `String` argument already converts for a parameter declared `Str` (`view_as_str`, [src/sema/check_expr.cpp:2064](src/sema/check_expr.cpp#L2064)). In `lib/`, the 14 `_str` functions, `_same_view` and `_order_view` go. `String` and `Utf8` get impls of `ops::Key<Str>`, and `String`'s compares by 8-byte words, so an ordered lookup by a `Str` costs what today's `get(String)` costs.

**Budget (hard). In `src/`: at most 120 added code lines and a net of at most +100; at most 180 added lines and a net of at most +150 with comments and blank lines. In `lib/`: at most 300 added lines and a net of at most −60. A changed line counts as one added and one removed, as the Verification formulas measure.** About 91 added and 12 removed code lines are planned in `src/`, and about 265 added and 380 removed lines in `lib/`.[^budget] If the implementation passes a limit, stop and report. Do not trim by adding special cases.

---

## Architecture Decisions

### Rules this plan changes

1. **"A type satisfies a trait only through an impl, or as C defines an operator"** (spec 8.7, `satisfies` and `implemented_arguments`). `Key` adds a third way: a type with no impl of `Key`, and a type parameter with no `Key` bound, is its own key. Every reader of the rule calls one of the two functions: their 9 calls are in [src/sema/check_impl.cpp:852](src/sema/check_impl.cpp#L852), [src/sema/check_type.cpp:282](src/sema/check_type.cpp#L282) and [:287](src/sema/check_type.cpp#L287), [src/sema/check_infer.cpp:212](src/sema/check_infer.cpp#L212), [:306](src/sema/check_infer.cpp#L306) and [:409](src/sema/check_infer.cpp#L409), and in `impls.cpp` itself (`satisfies` at :517, its bound check at :565). Changing the two functions changes every reader, the bound-decided impl parameters of plan 2 (`decide_by_bounds`) included.
2. **"A bound's method in a copy calls the function of the type's impl, or, for `Ord`'s `compare` with no impl, C's `<` and `>`"** (spec 8.8). Read in three places: `Instances::bound_callee` ([src/backend/instances.cpp:329](src/backend/instances.cpp#L329)), which names the function; `Checker::copied_by` ([src/sema/check_copies.cpp:165](src/sema/check_copies.cpp#L165)), which finds the same function to check the copy; and `call_text` ([src/backend/c_printer.cpp:695](src/backend/c_printer.cpp#L695)), which prints `three_way_text` when no function is found. The first two get their answer from one new function, `called_by_bound`. The third gets one more default.
3. **"A parameter declared with a type parameter takes no conversion"** (spec 7.7). A parameter declared as a key form converts its argument to that form. One place converts arguments by their declared parameter, `check_call_arguments` ([src/sema/check_expr.cpp:661](src/sema/check_expr.cpp#L661)), and it gets the second case beside `view_as_str`.

Tools outside the checker read the checker's answers. The editor index's member types come from each call's checked type, which holds the form after this plan. The API reference prints signatures as written. Neither derives a rule. The one gap is the agent-query gap that already exists for an implicit `as_str()` call: callers and callees of `key` miss the calls the conversion makes ([.agents/ssot/agent-queries.md:42](.agents/ssot/agent-queries.md#L42)).

### The trait has two functions

```cove
trait Key<L> {
    L key() const;
    int compare_key(const L *form) const;
}
```

`key()` gives the form, which a map hashes and compares for equality. `compare_key` orders this key against a form, negative, 0 or positive, and an ordered lookup calls it. `String`'s `compare_key` compares by 8-byte words, as `String`'s `compare` does, and `Str::compare` keeps `memcmp` (user decision 8).[^compare-key] This second function is a change to the trait shape the user decided (`key()` only), and it is question 1 of the report.

### A type with no impl of `Key` is its own key

`implemented_arguments(table, types, type, trait)` answers `{type}` for `Key` when the type has no impl of `Key`, qualifiers aside. It also answers `{T}` for a type parameter `T` with no `Key` bound. `satisfies` then returns true for such a type with no impl to record.[^default]

| Type | Impl or bound | `implemented_arguments(…, Key)` |
| --- | --- | --- |
| `struct String` | `impl ops::Key<Str> for String` | `{struct Str}` |
| `struct Str`, `int`, enum `Color`, `struct Point` | none | itself: `{struct Str}`, `{int}`, … |
| `const int` | none | `{int}` |
| `T`, bound `T: hash::Hash + ops::Eq` | no `Key` bound | `{T}` |
| `K`, bound `K: ops::Key<L>` | the bound | `{L}` |

The precedent is how built-in types satisfy the operator traits with no impl (`satisfies_intrinsically`, [src/sema/impls.cpp:436](src/sema/impls.cpp#L436)), and `is_float_trait` for recognising a trait of `std::ops` by name.

### A copy for an own key calls itself, or its `Ord`

`called_by_bound(types, receiver, trait, method, substitution)` returns the trait and function a copy calls for a bound's method. The receiver is the bound's type parameter. For `Key`, it compares the receiver and the bound's form, both with the copy's substitution put in. When they are the same type, the key is its own form in this copy:

| Copy | Call | `called_by_bound` returns | The copy prints |
| --- | --- | --- | --- |
| `K = String`, `L = Str` | `k.key()` | `Key`, `key` | `String`'s `key` function |
| `K = int`, `L = int` | `k.key()` | no trait | `(*(k))` |
| `K = Point`, `L = Point` | `k.compare_key(f)` | `Ord`, `compare` | `Point`'s `compare` function |
| `K = int`, `L = int` | `k.compare_key(f)` | `Ord`, `compare` | `three_way_text`: -1, 0 or 1 by `<` and `>` |
| `K = String`, `L = String`, from an unbounded `T` | `k.compare_key(f)` | `Ord`, `compare` | `String`'s `compare` function |
| any other trait | any | that trait and function | as today |

`Instances::bound_callee` and `Checker::copied_by` both call it, then `trait_function` with what it returns, so the printed call and the checked copy cannot disagree. `call_text` prints `(*(receiver))` when the callee is empty and the call is `key` of `Key`, and `three_way_text` otherwise, as today. The precedent is `three_way_text` itself ([src/backend/c_printer.cpp:650](src/backend/c_printer.cpp#L650)): a bound's method with no impl function, printed from the copy's types.

### `compare_key` through a bound needs an ordered form

In a generic body, `k.compare_key(f)` through a bound `K: ops::Key<L>` is an error unless the form `L` satisfies `ops::Ord`, since a copy where `K` is its own key calls `L`'s `compare`: `'compare_key' on 'K' needs its key form 'L' to satisfy 'Ord' from std::ops (spec 8.8)`. Like `Ord`'s `compare`, it holds two temporaries and is allowed only in a function body. The existing message names the function: `'compare_key' on 'K' reads both values into temporaries, so it is allowed only in a function body (spec 8.8)`.

### A parameter knows it is a key form

`TypeParam` gets `const Symbol *key_trait`: `std::ops::Key` when a bound in the same parameter list names this parameter as its form, else null. `lower_trait_arguments` ([src/sema/check_type.cpp:207](src/sema/check_type.cpp#L207)) sets it right after it lowers each bound. In `impl<K: hash::Hash + ops::Eq + ops::Key<L>, V, L: hash::Hash + ops::Eq> Map<K, V>`, `L.key_trait` is `Key`, and `K` and `V` have none.[^key-trait-field]

### The argument converts to its form

`check_call_arguments` converts an argument when its declared parameter is a type parameter with a `key_trait`, by `view_as_key(value, form, key_trait, place)`, where `form` is the parameter's type at this call. `view_as_key` makes `value.key()` when the value's type, qualifiers aside, is not the form and the value's own form is the form (`implemented_arguments(value, Key) == {form}`). For a value whose type has an impl, the made call's `method` is that impl's `key`. For a value of a type parameter bounded by `Key<form>`, it has none, and checking it finds the bound's `key`. `view_as_str` and `view_as_key` share the code that builds and checks the call, `make_view`, and the out-of-scope error names the function and the form.

| Call, `Map<String, int> m` unless named | Declared | At this call | Converts | Becomes |
| --- | --- | --- | --- | --- |
| `m.get(name)`, `String name` | `L` | `Str` | yes | `m.get(name.key())` |
| `m.get(view)`, `Str view` | `L` | `Str` | no, already the form | as written |
| `m.get("ada")` | `L` | `Str` | no; the literal converts by spec 7.7 | `m.get((Str){…})` |
| `m.get(u)`, `Utf8 u` | `L` | `Str` | yes | `m.get(u.key())` |
| `w.get(name)`, `Map<Str, int> w` | `L` | `Str` | yes | `w.get(name.key())` |
| `n.get(5)`, `Map<long, int> n` | `L` | `long` | no: `int`'s form is `int` | C's conversion to `long` |
| `m.put(name, 1)` | `K` | `String` | no: `K` has no `key_trait` | as written |
| `names.push(name)`, `List<Str> names` | `T` | `Str` | no (user decision 9) | the conversion error, with the note |

The precedent is `view_as_str` ([src/sema/check_expr.cpp:2064](src/sema/check_expr.cpp#L2064)) and its call in `check_call_arguments`, plan `str-argument-conversion` (user decision 7).

The note that says where a string type becomes a `Str` by itself ([src/sema/check_expr.cpp:515](src/sema/check_expr.cpp#L515)) names both places: `'struct String' gives its 'Str' view with 'as_str()'; it becomes a 'Str' by itself only as an argument whose parameter is declared 'Str' or is a lookup's key form 'Str' (spec 7.7)`.[^note-text]

### Inserts keep `K`'s hash, and a debug build checks the form's

`_Table::insert<K: hash::Hash + ops::Eq + ops::Key<L>, L: hash::Hash>` hashes `*key` by `K`'s own `hash` (variant C2, user decision 2), then asserts that the form hashes the same: `assert(hash == key.key().hash(0) && "a key hashes as its form does (ops::Key)");`. `assert` is std::libc's, so a release build without `-UNDEBUG` drops it. For an own key, `key.key()` is `*key` and the C compiler folds the compare.[^assert-place]

### The collections

- `Map`'s impl becomes `impl<K: hash::Hash + ops::Eq + ops::Key<L>, V, L: hash::Hash + ops::Eq> Map<K, V>`. `get`, `get_mut` and `remove` take `L key` and call `self._table.find<L>(&key, key.hash(0), sizeof(Entry<K, V>), _same_form<K, L>)`. `insert` and `put` keep `K`, and call `self._table.insert<K, L>`.
- `Set`'s impl becomes `impl<K: hash::Hash + ops::Eq + ops::Key<L>, L: hash::Hash + ops::Eq> Set<K>`, with `contains(L)` and `remove(L)`.
- `OrderedMap`'s becomes `impl<K: ops::Ord + ops::Key<L>, V, L: ops::Ord> OrderedMap<K, V>`, with `get`, `get_mut`, `remove`, `iter_from` and `iter_from_mut` taking `L` and passing `_order_form<K, L>`. `insert` and `put` keep `K` and `_order<K>`.
- `OrderedSet`'s becomes `impl<K: ops::Ord + ops::Key<L>, L: ops::Ord> OrderedSet<K>`, with `contains`, `remove`, `iter_from` and `iter_from_mut` taking `L`.

`_same_form<K, L>` replaces `_same_view<K>`, and `_order_form<K, L>` replaces `_order_view<K>`. `_same<K>` and `_order<K>` stay for inserts.

### `String` and `Utf8` state their form

`impl ops::Key<Str> for String` is in `std::string`, beside `impl AsStr for String`. `impl ops::Key<Str> for Utf8` is in `std::text::utf8`, beside `impl AsStr for Utf8`, since the orphan rule allows an impl only in the type's or the trait's module (spec 3.5).[^utf8-module] `Str` has none, so it is its own key.

---

## Public API

```cove
// std::ops (lib/std/ops.cove), after Ord
trait Key<L> {
    L key() const;                          // this key's form
    int compare_key(const L *form) const;   // this key against `form`: negative, 0 or positive
}

// std::string
impl ops::Key<Str> for String {
    inline Str key() const;                 // self.as_str()
    inline int compare_key(const Str *form) const;    // by 8-byte words
}

// std::text::utf8
impl ops::Key<Str> for Utf8 {
    inline Str key() const;                 // self.bytes
    inline int compare_key(const Str *form) const;    // self.bytes.compare(form)
}

// std::map
impl<K: hash::Hash + ops::Eq + ops::Key<L>, V, L: hash::Hash + ops::Eq> Map<K, V> {
    inline const V *get(L key) const;
    inline V *get_mut(L key);
    [[discardable]] (Entry<K, V>, bool) remove(L key);
    inline (V *, bool, Error) insert(K key);          // unchanged
    inline Error put(K key, V value);                 // unchanged
    …                                                 // the rest unchanged
}

// std::set
impl<K: hash::Hash + ops::Eq + ops::Key<L>, L: hash::Hash + ops::Eq> Set<K> {
    inline bool contains(L key) const;
    [[discardable]] (K, bool) remove(L key);
    inline (bool, Error) insert(K key);               // unchanged
}

// std::ordered
impl<K: ops::Ord + ops::Key<L>, V, L: ops::Ord> OrderedMap<K, V> {
    inline const V *get(L key) const;
    inline V *get_mut(L key);
    [[discardable]] (Entry<K, V>, bool) remove(L key);
    inline Iter<const Entry<K, V>> iter_from(L key) const;
    inline Iter<Entry<K, V>> iter_from_mut(L key);
}

impl<K: ops::Ord + ops::Key<L>, L: ops::Ord> OrderedSet<K> {
    inline bool contains(L key) const;
    [[discardable]] (K, bool) remove(L key);
    inline Iter<const K> iter_from(L key) const;
    inline Iter<K> iter_from_mut(L key);
}
```

Removed: `Map::get_str`, `get_str_mut`, `remove_str`; `Set::contains_str`, `remove_str`; `OrderedMap::get_str`, `get_str_mut`, `remove_str`, `iter_from_str`, `iter_from_str_mut`; `OrderedSet::contains_str`, `remove_str`, `iter_from_str`, `iter_from_str_mut`; `map::_same_view`; `ordered::_order_view`.

```cpp
// src/sema/impls.h
bool is_key_trait(const Symbol &trait);    // std::ops' Key (spec 8.8)

/** The trait and function a copy calls for a bound's method; a null trait for `key` on an own key. */
struct BoundCall {
    const Symbol *trait;
    std::string method;
};

BoundCall called_by_bound(TypeTable &types, const SemType *receiver, const Symbol &trait, const std::string &method,
                          const Substitution &substitution);

// src/parse/ast.h, struct TypeParam
const Symbol *key_trait = nullptr;    // std::ops::Key when a bound of the same list names this parameter as its form

// src/sema/check_internal.h, class Checker
bool view_as_key(Expr *&value, const SemType *form, const Symbol &key, const Loc &place);
bool make_view(Expr *&value, const TraitFunctions *found, const std::string &method, const std::string &form,
               const Loc &place);
```

`impls.h` includes `sema/types.h` for `Substitution`; `types.h` includes nothing of `sema/`, so no cycle forms.

---

## Internal Structure

`implemented_arguments`, the two new returns:

```cpp
if (unqualified->kind == SemKind::Param) {
    ...
    if (bound != bounds.end()) {
        return bound->type_arg_types;
    }

    return is_key_trait(trait) ? std::optional(std::vector{unqualified}) : std::nullopt;    // its own key (spec 8.8)
}

const TraitFunctions *entry = functions_of(table, unqualified).implemented(trait);

if (entry == nullptr) {
    return is_key_trait(trait) ? std::optional(std::vector{unqualified}) : std::nullopt;
}

if (!start_answering(table, unqualified, trait)) {
    return std::nullopt;
}
```

`satisfies`, after the `Param` return at [src/sema/impls.cpp:522](src/sema/impls.cpp#L522): `if (entry == nullptr) { return true; }`, since only an own key gets this far with no entry.

`called_by_bound`:

```cpp
BoundCall called_by_bound(TypeTable &types, const SemType *receiver, const Symbol &trait, const std::string &method,
                          const Substitution &substitution) {
    const SemType *self = types.without_quals(types.substitute(receiver, substitution));
    const std::vector<NamePath> &bounds = types.without_quals(receiver)->param->bounds;
    auto bound = std::ranges::find(bounds, &trait, &NamePath::sym);

    // A key that is its own form in this copy is its value, and orders by its Ord (spec 8.8).
    if (!is_key_trait(trait) || bound == bounds.end() ||
        types.without_quals(types.substitute(bound->type_arg_types.front(), substitution)) != self) {
        return {&trait, method};
    }

    return method == "key" ? BoundCall{nullptr, ""} : BoundCall{trait.module->scope.find_own("Ord"), "compare"};
}
```

`Instances::bound_callee` calls `called_by_bound(_types, type, trait, method, _substitution)`, returns `""` for a null trait, and passes the returned trait and method to `trait_function`. `Checker::copied_by` does the same with its `substitution` and returns `std::nullopt` for a null trait.

`call_text`, at [src/backend/c_printer.cpp:695](src/backend/c_printer.cpp#L695):

```cpp
// A bound's method with no impl function: Key's key on an own key is the value, and Ord's compare, or Key's
// compare_key on an own key, compares as C does (spec 8.8).
if (expr->bound_trait != nullptr && callee.empty()) {
    return is_key_trait(*expr->bound_trait) && expr->lhs->member.name == "key" ? "(*(" + receiver + "))"
                                                                              : three_way_text(expr);
}
```

`bound_method_call_type`: a flag `bool three_way = row != nullptr || (is_key_trait(trait) && name == "compare_key");` replaces `row != nullptr` in the body-only error, whose message uses `name`, and in the `hold_temporary` condition. Before the body-only error, for `compare_key`, check `satisfies(_impls, _types, form, *ord, {}, nullptr)`, where `form` is `bound.type_arg_types.front()` and `ord` is `trait.module->scope.find_own("Ord")`, and report the error of the decision above at `member->member.loc`.

`lower_trait_arguments`, after `lower_trait_list(bound, …)` at [src/sema/check_type.cpp:223](src/sema/check_type.cpp#L223):

```cpp
// The parameter a Key bound names as its form takes its argument's form at a call (spec 7.7).
const SemType *form = bound.sym != nullptr && is_key_trait(*bound.sym) && !bound.type_arg_types.empty()
                          ? bound.type_arg_types.front() : nullptr;
auto named = form != nullptr && form->kind == SemKind::Param
                 ? std::ranges::find(params, form->param, [](const TypeParam &p) { return &p; }) : params.end();

if (named != params.end()) {
    named->key_trait = bound.sym;
}
```

`view_as_key`:

```cpp
bool Checker::view_as_key(Expr *&value, const SemType *form, const Symbol &key, const Loc &place) {
    const SemType *own = _types.without_quals(value->sem);
    std::optional<std::vector<const SemType *>> forms = implemented_arguments(_impls, _types, own, key);

    if (own == _types.without_quals(form) || !forms.has_value() || *forms != std::vector{_types.without_quals(form)}) {
        return false;
    }

    // A type parameter's key() is its bound's, found when the made call is checked.
    const TraitFunctions *found = own->kind == SemKind::Param ? nullptr : functions_of(_impls, own).implemented(key);

    return make_view(value, found, "key", describe_type(form), place);
}
```

`make_view` is the body of today's `view_as_str` from its scope check on, with `"as_str"` and `'Str'` replaced by `method` and `form`, and the scope check skipped when `found` is null. `view_as_str` keeps its first lines and ends `return make_view(value, found, "as_str", "Str", place);`.

`String`'s words: `ops::Ord for String::compare` and `Key::compare_key` share one helper in `impl String`, which takes the first word of each side already read:

```cove
static inline int _compare_words(const char *pa, size_t la, uint64_t xa, const char *pb, size_t lb, uint64_t xb) {
    // today's compare from `size_t n = la < lb ? la : lb;` on, with xa and xb as read
}
```

`compare` reads both first words with `memcpy` of 8 bytes, as today. `compare_key` reads its own first word the same way, which the 8 bytes behind every `String` allow. It reads the form's by the form's length, which may have fewer than 8 bytes behind it:

```cove
const unsigned char *pf = (const unsigned char *)form.data;
size_t lf = form.len;
uint64_t xf = 0;

if (lf >= 8) {
    memcpy(&xf, pf, sizeof(xf));
} else if (lf >= 4) {    // two 4-byte reads that overlap, each inside the form's bytes
    uint32_t first;
    uint32_t last;
    memcpy(&first, pf, sizeof(first));
    memcpy(&last, pf + lf - 4, sizeof(last));
    xf = (uint64_t)first | (uint64_t)last << (8 * (lf - 4));
} else if (lf > 0) {     // bytes 0, lf / 2 and lf - 1 cover a form of 1 to 3 bytes
    xf = (uint64_t)pf[0] | (uint64_t)pf[lf >> 1] << (8 * (lf >> 1)) | (uint64_t)pf[lf - 1] << (8 * (lf - 1));
}

return String::_compare_words(ps, ls, xs, (const char *)pf, lf, xf);
```

`_order_form`, whose sign follows `_order`'s, the looked-up key against the slot's:[^sign]

```cove
inline int _order_form<K: ops::Key<L>, L: ops::Ord>(const L *key, const void *slot) {
    int order = ((const K *)slot).compare_key(key);    // the slot's key against the form

    return (order < 0) - (order > 0);
}
```

`_same_form`:

```cove
inline bool _same_form<K: ops::Key<L>, L: ops::Eq>(const L *key, const void *slot) {
    return ((const K *)slot).key() == *key;
}
```

---

## Ordered Implementation Steps

1. **Tests first.** Write `tests/run/ops_key/{main.cove,expected.txt}`, `tests/diagnostics/ops_key/{main.cove,expected.txt}` and `tests/errors/lookup_by_key_form/{main.cove,expect}` from Expected Behaviour. Delete `tests/errors/str_lookup_needs_a_string_key/`. Check: `build/release/cove run tests/run/ops_key/main.cove` fails to compile, since `ops::Key` does not exist yet.
2. **The trait.** In [lib/std/ops.cove](lib/std/ops.cove), after `Ord` (line 109), add `trait Key<L>` with the doc comments of `docs/conventions.md` (Doc comments): what a key form is, that a type with no impl is its own key, that a lookup's argument converts to its form, the contract (a key and its form hash, compare equal and order alike, checked for the hash in a debug build's insert), an example `impl ops::Key<Str> for Name`, and each function's Parameters, Returns and Cost. Add `Key` to the module doc comment's list at line 6. Check: `grep -n 'trait Key<L>' lib/std/ops.cove` finds one line.
3. **Satisfaction.** In [src/sema/impls.{h,cpp}](src/sema/impls.cpp): `is_key_trait` beside `is_float_trait` (`in_std_ops(trait) && trait.name == "Key"`); the two returns of `implemented_arguments`; the null-entry return of `satisfies`; update both doc comments in `impls.h` (lines 336 and 344) to name the own key. Check: `make` builds.
4. **Copies.** In `impls.{h,cpp}`, add `BoundCall` and `called_by_bound`, and include `sema/types.h` in `impls.h`. Call it from `Instances::bound_callee` ([src/backend/instances.cpp:329](src/backend/instances.cpp#L329)) and `Checker::copied_by` ([src/sema/check_copies.cpp:165](src/sema/check_copies.cpp#L165)). Change `call_text`'s default ([src/backend/c_printer.cpp:695](src/backend/c_printer.cpp#L695)) and its comment. Check: `grep -n 'trait_function' src/backend/instances.cpp src/sema/check_copies.cpp` shows each call taking `called_by_bound`'s result.
5. **`compare_key` checks.** In `bound_method_call_type` ([src/sema/check_impl.cpp:621](src/sema/check_impl.cpp#L621)), the `three_way` flag, the message with `name`, and the ordered-form error. Check: the diagnostics test's `compare_key` lines give their errors.
6. **The key form parameter.** Add `TypeParam::key_trait` with its doc comment ([src/parse/ast.h:56](src/parse/ast.h#L56)); set it in `lower_trait_arguments` ([src/sema/check_type.cpp:223](src/sema/check_type.cpp#L223)). Check: `make` builds.
7. **The conversion.** In [src/sema/check_expr.cpp](src/sema/check_expr.cpp): `make_view` from `view_as_str`'s body; `view_as_key`; in `check_call_arguments` (line 661) the second case: when `declared->params[at]`, qualifiers aside, is a `Param` whose `param->key_trait` is set, `view_as_key(call->args[i], params[at], *param->key_trait, call->loc)`; the note text at line 515. Declare both functions in [src/sema/check_internal.h:540](src/sema/check_internal.h#L540). Update the note in `tests/diagnostics/str_arguments/expected.txt` and `tests/diagnostics/string_view_scope/expected.txt` with `sed -i "s/declared 'Str' (spec 7.7)/declared 'Str' or is a lookup's key form 'Str' (spec 7.7)/"`. Check: `grep -rn "declared 'Str' (spec 7.7)" tests/ src/` finds nothing.
8. **`String` and `Utf8`.** In [lib/std/string.cove](lib/std/string.cove): `_compare_words` in `impl String` beside `_bytes` (line 830), `ops::Ord for String::compare` (line 887) calling it, `impl ops::Key<Str> for String` after `impl AsStr for String` (line 919), and the `AsStr` doc comment (lines 80 to 100) pointing to `ops::Key` instead of `map::Map::get_str`. In [lib/std/text/utf8.cove](lib/std/text/utf8.cove): `import std::ops;` and `impl ops::Key<Str> for Utf8` after `impl AsStr for Utf8` (line 46). Check: `grep -n 'Key<Str>' lib/std/string.cove lib/std/text/utf8.cove` finds two impls.
9. **The collections.** In [lib/std/map.cove](lib/std/map.cove): `_same_form` replaces `_same_view` (line 138) and its doc comment; `_Table::insert` (line 297) takes `<K: hash::Hash + ops::Eq + ops::Key<L>, L: hash::Hash>` and asserts; `import std::libc::assert;`; the impl head (line 463); `get`, `get_mut` and `remove` (lines 520, 542, 622) take `L`, and their doc comments say `key` is the key's form; `insert` (line 569) calls `insert<K, L>`; delete the `AsStr` impl (lines 722 to 793); `import std::string { Str, AsStr };` drops what nothing uses. In [lib/std/set.cove](lib/std/set.cove): the import of line 29 (`_same_form` for `_same_view`), the head (line 45), `contains` and `remove` (lines 100, 137), `insert` (line 119) calling `insert<K, L>`, and delete lines 233 to 271. In [lib/std/ordered.cove](lib/std/ordered.cove): `_order_form` replaces `_order_view` (line 85); the heads (lines 949 and 1286); the nine lookups of the Public API take `L` and pass `_order_form<K, L>`; delete lines 1183 to 1275 and 1469 to 1537. Check: `grep -rnE '\b(get_str|get_str_mut|contains_str|remove_str|iter_from_str|iter_from_str_mut|_same_view|_order_view)\b' lib/` finds nothing.
10. **std's tests.** In `tests/std/source/{map,set,ordered}_test.cove`, run `sed -i -E 's/\b(get|contains|remove|iter_from)_str(_mut)?\(/\1\2(/g'`, then rename the tests and comments that still say `_str`, and merge a test whose two lookups became one call. Rework the benchmarks:
    - `map_test::looks_up_10000_identifiers_by_view` compares `get` on `Str` keys with `get(view)` on `String` keys;
    - `map_test::looks_up_10000_identifiers_by_string` compares `get(name)` on `String` keys with `get(name.as_str())` on them;
    - `ordered_test::gets_10000_string_keys` compares `get(name)` on `String` keys with `get` on `Str` keys.

    Check: `grep -rn '_str(' tests/std/source/{map,set,ordered}_test.cove` finds no lookup.
11. **Docs and records.** Everything in Documentation Impact, then `make PROFILE=release api-docs`. Check: `grep -rlnE '\b(get_str|contains_str|remove_str|iter_from_str)' docs/ README.md ROADMAP.md .agents/ssot/` finds nothing.
12. **Targeted checks and lint.** `make PROFILE=release`, then `make test ONLY='run/ops_key diagnostics/ops_key errors/lookup_by_key_form diagnostics/str_arguments diagnostics/string_view_scope diagnostics/generic_bounds run/bound_decided_impl_parameters diagnostics/bound_decided_impl_parameters std* project/test_impl_grid project/test_vscode project/test_query project/test_api_docs docs/std/ops.md:* docs/std/map.md:* docs/std/ordered.md:* docs/std/set.md:* docs/std/string.md:* docs/tour.md:* docs/spec/8-generics.md:* docs/spec/7-7-string-literals-as-str.md:*'` (a whole-file block's check is named `<document>:<line>`), `make docs`, and `make lint`. No full `make test`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `tests/run/ops_key/main.cove`, `tests/run/ops_key/expected.txt` |
| Create | `tests/diagnostics/ops_key/main.cove`, `tests/diagnostics/ops_key/expected.txt` |
| Create | `tests/errors/lookup_by_key_form/main.cove`, `tests/errors/lookup_by_key_form/expect` |
| Delete | `tests/errors/str_lookup_needs_a_string_key/` |
| Modify | `src/sema/impls.h`, `src/sema/impls.cpp` |
| Modify | `src/backend/instances.cpp`, `src/backend/c_printer.cpp` |
| Modify | `src/sema/check_copies.cpp`, `src/sema/check_impl.cpp`, `src/sema/check_type.cpp` |
| Modify | `src/sema/check_expr.cpp`, `src/sema/check_internal.h`, `src/parse/ast.h` |
| Modify | `lib/std/ops.cove`, `lib/std/string.cove`, `lib/std/text/utf8.cove` |
| Modify | `lib/std/map.cove`, `lib/std/set.cove`, `lib/std/ordered.cove` |
| Modify | `tests/std/source/map_test.cove`, `tests/std/source/set_test.cove`, `tests/std/source/ordered_test.cove` |
| Modify | `tests/diagnostics/str_arguments/expected.txt`, `tests/diagnostics/string_view_scope/expected.txt` |
| Modify | `docs/spec/8-generics.md`, `docs/spec/7-7-string-literals-as-str.md` |
| Modify | `docs/tour.md`, `docs/from-c.md`, `docs/conventions.md`, `README.md` |
| Modify | `docs/rationale/maps-and-sets.md`, `docs/rationale/generics.md` |
| Modify | `docs/std/ops.md`, `docs/std/map.md`, `docs/std/set.md`, `docs/std/ordered.md`, `docs/std/string.md` |
| Modify | `docs/api/` (written by `make api-docs`) |
| Modify | `ARCHITECTURE.md`, `ROADMAP.md` |
| Modify | `.agents/ssot/maps.md`, `.agents/ssot/ordered-maps.md`, `.agents/ssot/strings.md`, `.agents/ssot/hashing.md`, `.agents/ssot/bounds-and-operator-traits.md`, `.agents/ssot/generic-impls.md`, `.agents/ssot/agent-queries.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

### The grid, `tests/run/ops_key/main.cove`

One table-driven run test. Columns are the kinds of key, rows the ways a lookup reaches the form. Each map or set holds the keys "ada" → 1 and "bob" → 2, or for `int` 7 → 1 and 9 → 2, for `Color` `RED` → 1 and `BLUE` → 2, for `Point` `{1, 2}` → 1 and `{3, 4}` → 2. The program prints `R<n> C<m> <result>` per cell, and a found key prints its value, 1.

- C1 `String`; C2 `Str`; C3 `int`; C4 `Color`, an enum, in ordered containers only, since enums have no `hash::Hash`; C5 `Point`, a struct with `hash::Hash`, `ops::Eq` and `ops::Ord` impls and no `Key` impl, its own key; C6 `Name`, a struct holding a `Str text`, with `hash::Hash`, `ops::Eq` and `ops::Ord` by `text`, and `impl ops::Key<Str> for Name` returning `text` and comparing `text` with the form.

| Row: way | C1 `String` | C2 `Str` | C3 `int` | C4 `Color` | C5 `Point` | C6 `Name` |
| --- | --- | --- | --- | --- | --- | --- |
| R1 `m.get(k)`, `k` of the key type | 1, by `k.key()` | 1 | 1 | `o.get(RED)`: 1 | 1 | 1, by `k.key()` |
| R2 `m.get(v)`, `Str v` | 1 | as R1 | — | — | — | 1 |
| R3 `m.get("ada")` | 1 | 1 | — | — | — | 1 |
| R4 a value of another type with the form: `Utf8` for C1 and C6, `String` for C2 | 1 | 1, by `name.key()` | — | — | — | 1 |
| R5 an unbounded generic, `has<T: hash::Hash + ops::Eq>(const Map<T, int> *m, T k)`, or `T: ops::Ord` over `OrderedMap` for C4 | `has<String>`: 1, `String`'s own `==` | 1 | 1 | 1 | 1 | `has<Name>`: 1, `Name`'s own `==` |
| R6 a generic bounded by `Key`, `has_form<K: hash::Hash + ops::Eq + ops::Key<L>, L: hash::Hash + ops::Eq>(const Map<K, int> *m, L k)` | `has_form<String, Str>(&m, "ada")`: 1 | 1 | `<int, int>`: 1 | — | `<Point, Point>`: 1 | `<Name, Str>`: 1 |
| R7 `OrderedMap` `get`, `get_mut`, `remove`, then `iter_from` of "b", 8, `BLUE` or `{3, 4}` | 1, 1, removed, walk gives "bob" | same | same, walk gives 9 | same, `BLUE` | same, `{3, 4}` | same as C1 |
| R8 `Set` and `OrderedSet` `contains`, then `remove`, by the R2 or R1 form | 1, 1 | 1, 1 | 1, 1 | ordered only: 1, 1 | 1, 1 | 1, 1 |
| R9 `Map` `get_mut` then `remove` by the form | 1, removed | 1, removed | 1, removed | — | 1, removed | 1, removed |
| R10 `order_of<K: ops::Key<L>, L: ops::Ord>(const K *k, const L *f)` returning `k.compare_key(f)`'s sign, key "bob" against form "ada", 9 against 7, `BLUE` against `RED`, `{3, 4}` against `{1, 2}` | 1 | 1 | 1 | 1 | 1 | 1 |
| R11 the same with the key equal to the form, then less; for C1 also keys of 1, 3, 4, 7 and 8 bytes ("a", "abc", "abcd", "abcdefg", "abcdefgh") against the same form and against that form with its last byte dropped | 0, -1; then 0 and 1 for each length | 0, -1 | 0, -1 | 0, -1 | 0, -1 | 0, -1 |
| R12 `form_of<K: ops::Key<L>, L>(const K *k)` returning `k.key()` | a `Str` equal to "ada" | the same `Str` | 7 | `RED` | `{1, 2}` | a `Str` equal to "ada" |

A dash is a cell with no meaning: a value of that type does not convert to the key, and the diagnostics test pins the error where one is new. R10 and R11 cover the copies of `called_by_bound`: C1 and C6 call their impl's `compare_key`, C2 and C5 their `Ord`'s `compare`, C3 and C4 `three_way_text`. R12 covers `key()`'s: C1 and C6 call their impl, the rest print the value.

### `tests/diagnostics/ops_key/main.cove`

| Line | Expected |
| --- | --- |
| `m.put("ada", 1);`, `Map<String, int> m` | the conversion error of spec 7.1 at the literal, `cannot convert 'char *' to 'struct String': …`: a key stored is a `String`, made explicitly |
| `int bad<K: ops::Key<L>, L>(const K *k, const L *f) { return k.compare_key(f); }` | `'compare_key' on 'K' needs its key form 'L' to satisfy 'Ord' from std::ops (spec 8.8)` |
| `int sized<K: ops::Key<L>, L: ops::Ord>(K a, L b, char (*x)[sizeof(a.compare_key(&b))])` | `'compare_key' on 'K' reads both values into temporaries, so it is allowed only in a function body (spec 8.8)` |
| `has_form(&m, name);`, inferred, `String name` | `'struct String' does not satisfy the bound 'Key<struct String>' of type parameter 'K' of 'has_form': it implements 'Key<struct Str>' (spec 8.7)`: an inferred call decides `L` by the argument's own type (spec 8.3) |
| `int n = 7; n.key();` | the error of a member that does not exist, as today: the own key is a bound's, not a member of `int` |
| `Str v = name;` | the conversion error of 7.1, with the note `'struct String' gives its 'Str' view with 'as_str()'; it becomes a 'Str' by itself only as an argument whose parameter is declared 'Str' or is a lookup's key form 'Str' (spec 7.7)` |

### `tests/errors/lookup_by_key_form/`

```cove
import std::map { Map };
import std::string { String };

struct Point {
    int x;
    int y;
}

int main(void) {
    Map<String, int> m = {};
    Point p = { 1, 2 };
    const int *v = m.get(p);

    m.free();

    return v == nullptr ? 0 : 1;
}
```

`expect`: `main.cove:12:26: error: cannot convert 'struct Point' to 'struct Str': a structure or union converts only to and from a compatible structure or union (C23 6.5.17.2)`. Line 12 column 26 is `p` in `m.get(p)`.

### By hand

- A debug build stops on an insert whose key's hash differs from its form's: a struct `Bad` with `impl ops::Key<Str> for Bad` whose `hash` adds 1 to its `Str`'s, put into a `Map<Bad, int>`, aborts with `a key hashes as its form does (ops::Key)`. `cove run --release` on the same program does not check.
- `build/release/cove emit` on the run test: the copy of `_same_form` for `int` prints `(*(…)) == *key`, and the copy of `_order_form` for `String` calls `String`'s `compare_key` function.

---

## Verification

- Test first: step 1's tests fail before step 3 and pass after step 9.
- `make` and `make lint` pass.
- `grep -rnE '\b(get_str|get_str_mut|contains_str|remove_str|iter_from_str|iter_from_str_mut|_same_view|_order_view)\b' lib/ src/ tests/ docs/ README.md ROADMAP.md ARCHITECTURE.md .agents/ssot/` finds nothing.
- The targeted checks of step 12 pass.
- Speed, on the base commit and on the tip, each in `tests/std`: `../../build/release/cove test --release --bench --filter looks_up_10000` and `--filter gets_10000`, under the bench lock with `taskset -c 7`, three rounds, medians. The tip's `get(name)` on `String` keys in `gets_10000_string_keys` takes at most the base's `get(name)` (base about 74 ns, tip about 72 to 78); its `get` on `Str` keys at most the base's `get_str`. `map_test`'s lookups by view and by `name` take at most the base's `get_str`, and `gets_10000_keys` and `looks_up_10000_integers` stay within 1 ns of the base.
- Size, with `<base>` the commit the branch starts from:
    - added code: `git diff <base> -- src/ | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)'` prints at most 120;
    - removed code: `git diff <base> -- src/ | grep '^-[^-]' | grep -cvE '^-\s*($|//|/\*|\*)'`, subtracted from the added code, gives at most 100;
    - all lines: `git diff <base> -- src/ | grep -c '^+[^+]'` prints at most 180, and `git diff --shortstat <base> -- src/` shows at most 150 more insertions than deletions;
    - `lib/`: `git diff <base> -- lib/ | grep -c '^+[^+]'` prints at most 300, and `git diff --shortstat <base> -- lib/` shows at least 60 more deletions than insertions.

---

## Documentation Impact

- **Spec.** `docs/spec/8-generics.md`:
    - 8.7 **Satisfaction** (line 413): a bullet: a type with no impl of `ops::Key` satisfies `ops::Key<A>` when `A` is the type, qualifiers aside, and a type parameter with no `Key` bound satisfies `ops::Key<T>` with `T` itself.
    - 8.8: add `Key` to the trait block (line 469 on) and to "The compiler knows these traits" (line 494); a **Key forms.** paragraph after **Three-way compare** (line 500): the form, the own key, what a copy prints for `key()` and `compare_key()`, the ordered-form error, the body-only rule, the contract and its debug check, and a table of the R10 to R12 copies.
    - `docs/spec/7-7-string-literals-as-str.md`, lines 35 and 36: the key-form conversion beside the `Str` one, the example `m.get(s)` in place of `m.get_str(s)`, and that `names.push(s)` stays an error.
- **Tour.** `docs/tour.md:614`: `m.get(word)` in place of `m.get_str(word)`, and one sentence on key forms.
- **Rationale.** `docs/rationale/maps-and-sets.md`: what a key form is, `Map<String, V>` beside its generated C, why one trait over 14 functions, the cost (no copy, the same lookup as `Map<Str, V>`, the word compare), and under Not chosen the designs A, B, E and F of `research/lookup-form.md` and C1. Line 50's rejection of `Borrow` stays, with `get_str` replaced by `Key`. `docs/rationale/generics.md:55`: one sentence that `ops::Key` is a trait every type satisfies.
- **From C.** `docs/from-c.md:262`: the row's `m.get(key)` stays; add a row: a hand-written table looked up by a `char *` and length with keys stored as owned strings, against `Map<String, int>` with `m.get(view)`.
- **README.** `README.md:91`: the Generics bullet names `ops::Key`, "a map of `String` keys looked up by a `Str`, a literal or a `String`".
- **Conventions.** `docs/conventions.md`, after the `width(s)` bullet (line 546): look a `String`-keyed container up by what is in hand, `m.get(name)` or `m.get("ada")`, never `m.get(name.as_str())` or a copied `String`.
- **std guide.** `docs/std/ops.md`: a `## Key` section after `## Float`, with a whole-file example `// names.cove` (a `Name` with `Hash`, `Eq`, `Ord` and `impl ops::Key<Str>`, `ages.get("Ada")`), and a table row. `docs/std/map.md:151–184`, `docs/std/ordered.md:86, 102, 107–112`, `docs/std/set.md:70`, `docs/std/string.md:64–73`: the `_str` functions go; lookups take the form; the ordered numbers become the new ones.
- **API reference.** `make PROFILE=release api-docs`.
- **ARCHITECTURE.md**, item 4 (checker): the own key in `implemented_arguments`, `TypeParam::key_trait` and `view_as_key`; item 5 (backend): `called_by_bound` and `call_text`'s `key` default.
- **ROADMAP.md**, line 62: maps and sets are looked up by their key's form (plan `ops-key`); line 208: "through `ops::Key`" in place of "through it (plan `str-key-lookup`)".
- **ssot.**
    - `maps.md`: line 13's decision keeps, with "through `ops::Key`"; line 23's plan choices are replaced by this plan's (`_same_form`, `insert<K, L>`'s assert, the benchmarks).
    - `ordered-maps.md:28`: `_order_form` and `compare_key` in place of `_order_view`.
    - `strings.md`: `String` and `Utf8` implement `ops::Key<Str>`; `String`'s `compare_key` reads words; `Str::compare` keeps `memcmp` (user decision 8).
    - `hashing.md`: a key hashes as its form; debug builds check on insert.
    - `bounds-and-operator-traits.md`: `Key` is a compiler-known trait of `std::ops`; the own key; `compare_key` needs an ordered form; the user decisions of 2026-12-23 numbered 1 to 10 in the brief, and the plan choices of this plan as plan choices.
    - `generic-impls.md`: the collections' heads use bound-decided `L`.
    - `agent-queries.md:42`: the gap names the made `key()` calls beside `as_str()`.
    - `README.md`: the index lines of the areas above.

---

## Potential Challenges

- **`impls.h` gets `sema/types.h`.** Files that include `impls.h` compile `types.h` too; `make` shows any name clash at once.
- **A form with no `hash::Hash`.** A user type with `impl ops::Key<Tag>` where `Tag` lacks `hash::Hash` makes `Map`'s one impl not apply, and `m.get` reports the unmet bound. That message is today's for a bounded impl; the Key section of `docs/std/ops.md` says a form needs what the container needs.
- **Rewritten tests that now test nothing new.** Step 10's sed turns some `get_str(x)` beside `get(x)` into two identical calls; merge them by hand.
- **The 8-byte read behind a `String`.** `compare_key` reads 8 bytes of the stored key only; the form's read never passes its length. The run test's R11, with keys and forms of 0 to 8 bytes, catches a wrong mask.
- **The grid fixture copies `ops.cove`.** `tests/project/test_impl_grid.sh` copies `lib/std/ops.cove` into its own `lib/std`, and `gen_api.py` documents it: `Key`'s doc comment must link only the guide pages the module comment already links.

---

## Critical Files

- [src/sema/check_expr.cpp:2064](src/sema/check_expr.cpp#L2064) `view_as_str` and its call at line 661: the conversion's precedent.
- [src/sema/impls.cpp:417](src/sema/impls.cpp#L417) `is_float_trait`, `satisfies_intrinsically` (:436), `implemented_arguments` (:476), `satisfies` (:504).
- [src/backend/c_printer.cpp:650](src/backend/c_printer.cpp#L650) `three_way_text` and `call_text`.
- [src/backend/instances.cpp:329](src/backend/instances.cpp#L329) `bound_callee`; [src/sema/check_copies.cpp:165](src/sema/check_copies.cpp#L165) `copied_by`.
- [src/sema/check_impl.cpp:621](src/sema/check_impl.cpp#L621) `bound_method_call_type`.
- [src/sema/check_type.cpp:207](src/sema/check_type.cpp#L207) `lower_trait_arguments`.
- [lib/std/string.cove:887](lib/std/string.cove#L887) `ops::Ord for String`, the word compare `compare_key` shares.
- [lib/std/map.cove:722](lib/std/map.cove#L722), [lib/std/ordered.cove:1183](lib/std/ordered.cove#L1183): the impls this plan removes, whose doc comments' Cost sections move to the lookups.
- [research/lookup-form.md](research/lookup-form.md) section 4.3, and `plans/implemented/str-argument-conversion.md`.

---

## Non-Goals

- **No check of order agreement.** A debug build checks that a key hashes as its form; nothing checks that `compare_key` orders as `L`'s `compare` would. The contract in `Key`'s doc comment states it.
- **No `equals_key`.** A hash lookup compares `key()` with the form by `L`'s `==`, which for `String` is `get_str`'s cost today; a word compare there measured no gain worth a third function (the research's 5.62 to 5.78 ns equals `get_str`).
- **No rule about a form's own form.** The conversion takes one step, `implemented_arguments(value) == {form}`, so a form that has a form of its own changes nothing.
- **No do-while search.** It would remove the 2 to 4 ns left at keys of 3 to 8 bytes, but a root leaf can be empty after removes.[^residual]
- **A method's own type parameters are not marked.** `key_trait` is set only for a bound in the same list; a bound on a method's parameter naming its impl's parameter does not make it a form. std writes none.
- **No new `tests/project/test_impl_grid.sh` column.** `Key` adds no kind of impl; the bound-decided heads the collections use are columns C17 and C18 already, and the index reads the checker's types.
- **The agent-query gap.** Callers and callees miss the made `key()` calls, as they miss the made `as_str()` calls; recorded in `agent-queries.md`.
- **`m.get("x")` on a `Map<int, int>`** passes the C compiler's `-Wint-conversion` warning, not a Cove error, as today.

---

## Addendum: The Ordered Lookup Measurements

Setup: `OrderedMap<String, uint32_t>` of 10,000 identifier keys, all hits, `cove emit` of a scratch program over a copy of `lib/std` with the variants added, clang 20 `-O2 -DNDEBUG`, `taskset -c 7` under a lock, load average 0.3, Ryzen 9 7900 on WSL2; median of three rounds' medians, ns per lookup.

| Key bytes | today's `get(String)` | today's `get_str` | `_bytes()` view + `memcmp` | words, safe form read | `OrderedMap<Str>::get` |
| --- | --- | --- | --- | --- | --- |
| 3–8 | 73.9 | 84.9 | 89.0 | 77.7 | 86.9 |
| 9–15 | 73.6 | 84.8 | 88.2 | 72.0 | 92.2 |
| 17–22 | 74.1 | 85.2 | 88.8 | 73.3 | 88.7 |
| 3–14 | 74.8 | 83.5 | 87.3 | 75.8 | 90.6 |

- `perf` puts `__memcmp_evex_movbe` at 28% of the cycles of `get_str`. A lookup makes about 24 compares, each a `memcmp` call.
- Reading the stored key's bytes by masks (`_bytes()`) instead of `as_str()`'s branch did not help: the cost is the call, not the branch.
- The word compare, the stored `String` against the `Str` form, matched `get(String)` from 9 bytes and was 2 to 4 ns above it at 3 to 8 bytes. A compare rebuilds the form's first word each time, since the search loop's first compare is conditional and clang does not hoist the read.
- A do-while search, which hoists it, gave 76.7 against 74.7 ns at 3 to 8 bytes, and is unsafe while an empty root leaf exists.
- `OrderedMap<Str>::get` is today's cost, by `Str::compare`'s `memcmp`, and does not change.

---

## Notes

**Coordinator's note (2026-12-24):** the plan's two questions are decided as recommended, under the user's direction to move through the plans without waiting and bring the questions at the end. These choices were pending the user's review, and the user accepted them (2026-12-24):

- `ops::Key` gains `compare_key` beside `key()`, so ordered lookups by form cost what `get(String)` costs.
- The 2–4 ns left at 3–8-byte keys is accepted for now.

`Utf8`'s impl moves to `std::text::utf8`, which the orphan rule requires, and is shown to the user with them.

## Implementation Notes

- **`mark_key_form`.** The plan put the marking of a `Key` bound's form parameter inline in `lower_trait_arguments`; it is a static `Checker::mark_key_form(bound, params)` called there after `lower_trait_list`, so the lowering loop stays one call per step. Same lines, same place.
- **`String::compare_key` reads the stored key by `as_str()`, not `_bytes()`.** The plan named `_bytes()`, whose masks avoid a branch. Measured in `gets_10000_string_keys`, the masked read cost 89 ns per lookup against 77 ns for a branch on the inline flag: a lookup predicts the branch, and the loads start sooner. The form's read stays safe at any length (a `memcpy` of 8 at 8 bytes or more, two overlapping 4-byte reads at 4 to 7, three bytes below 4); an unsafe 8-byte read of the form gained only about 4 ns and was not kept. `[[inline]]` on the search calls of `_Tree::find` and `_Tree::seek` gave no clear gain and slowed `OrderedMap<Str>`, and was not kept.
- **Tests.** The run test's R11 checks more lengths than the grid names (12 bytes, and a form that is a prefix of a stored key), and its `iter_from` cases start at values between stored keys ("b", 8, `GREEN`, `{2, 0}`), so they test the seek rather than an exact hit. `map_test`'s `string_keys_are_found_by_a_view` lost its block of `Map<Str>` lookups by view, which repeated `get` on `Str` keys once `get_str` became `get`.
- **Speed (taskset -c 7, under the bench lock, medians of three, ns per lookup).** `map_test`: `get` hits 5.80 base, 5.65 tip; misses 3.17, 3.21; by view, `get_str` on `String` keys 6.22 base, `get(view)` 6.20 tip; by `name`, base `get(name)` 8.31 and `get_str(name)` 6.26, tip `get(name)` 6.28 and `get(name.as_str())` 6.30; integers 2.56/1.76 base, 2.62/1.77 tip; `gets_10000_keys` `Map` 2.38 base, 2.41 tip, `OrderedMap` 33.10 base, 29.17 tip. `gets_10000_string_keys`: base `get(name)` 75.74 and `get_str` 84.84; tip `get(name)` on `String` keys 81.49 and `get` on `OrderedMap<Str>` 93.82 (unchanged code, `Str::compare`'s `memcmp`). In a program of one lookup loop alone, tip `get(name)` and `get(Str)` on `String` keys take 77.3 and base `get(String)` 75.5 and `get_str` 84.7, so the tip is 1.8 ns over the base's `get(name)` there and about 6 ns in the test binary, where layout moves these numbers by up to 4 ns. The Verification's "at most the base's `get(name)`" is not met by that margin; every tip lookup is below the base's `get_str`. This is the residual the coordinator's note accepts pending the user's review, and `.agents/ssot/ordered-maps.md` records it as a known gap.
- **Audits: a key is its own form only where no impl of `Key` applies to it.** The plan's `called_by_bound` decided "own key" by type equality alone, while a direct call such as `p.key()` finds an impl; `impl ops::Key<P> for P`, or `impl<T> ops::Key<Cell<int>> for Cell<T>` at `Cell<int>`, bound two different functions, silently. Three attempts each kept their own copy of "an impl gives this type `Key<L>`" (a rejection of heads as written, an exact comparison of the entry's arguments, a `satisfies` call with the copy's qualifiers), and each round found another scenario: a generic instance, a `Key<const P>` form, a `const` type argument against an unqualified form, and an impl whose bounds fail, which `implemented_arguments` and `satisfies` treated as an impl while copies treated it as none (and which crashed `three_way_text` on the unchecked copy in one attempt). Root cause: the own key was defined as "no entry", where the language means "no impl that applies". The rule now has one source, `applying_entry` in `src/sema/impls.cpp`: a type's entry of a trait, but for `Key` none when its impl's bounds fail. `implemented_arguments` and `satisfies` read it, so such a type is its own key everywhere, `view_as_key` included, and `called_by_bound` reads it: where the copy's form is the receiver's type, qualifiers aside, the impl is called when its entry applies and gives that type, qualifiers aside, else the key is its own form. A `String` copy from an unbounded `T` (entry arguments `Str`) keeps `Ord`'s `compare`. Spec 8.7 and 8.8 say "no impl of `Key` applies". `tests/run/ops_key` C7 checks own-type heads, a generic instance, a `const` form through `OrderedMap`, `const` type arguments and impls whose bounds fail, one giving the type itself and one giving `Str`, which a `Map` of that key then looks up by the key itself, directly and through bounds; `tests/diagnostics/string_view_scope` pins the out-of-scope `key()` error.
- **The out-of-scope `key()` error spells the form by `describe_type`** (`'struct Str'`), as the conversion error beside it does, where the `as_str()` message writes `'Str'` literally; a form can be any type, so the general spelling is kept (my choice, accepted by the user (2026-12-24)).
- **Size.** `src/`: 113 added code lines (budget 120), 18 removed, net +95 (100); 151 added lines (180), shortstat +150 (150), the audit fixes having taken it to the limit, trimmed back by shortening comments. `lib/`: 265 added lines (300), 279 insertions against 398 deletions, net −119 (−60).

[^budget]: The planned `src/` lines, code only: `impls.h` 7 (`is_key_trait`, `BoundCall`, `called_by_bound`, the include); `impls.cpp` about 29 (`is_key_trait` 3, `implemented_arguments` 5, `satisfies` 3, `called_by_bound` 18); `instances.cpp` 5; `check_copies.cpp` 4; `c_printer.cpp` 4; `check_impl.cpp` 9 (the flag, the ordered-form error); `ast.h` 1; `check_type.cpp` 8; `check_expr.cpp` about 22 (`view_as_key` 12, `make_view`'s signature and `view_as_str`'s new tail 6, the call 4); `check_internal.h` 2. About 91 added; about 12 removed, mostly `view_as_str` lines moved into `make_view`. In `lib/`, the removed impls and helpers are about 314 lines, and `String::compare`'s body shrinks by about 20; `ops::Key` with its doc comments is about 60 lines, `String`'s impl and `_compare_words` about 90, `Utf8`'s about 25, and the changed heads, signatures, doc comments and call sites about 90.

[^compare-key]: The ordered gap is a `memcmp` call per compare: `get_str` compares the form with each stored key's view by `Str::compare`, about 24 calls per lookup, and `perf` puts `memcmp` at 28% of its cycles (Addendum). `Str::compare` and `Str`'s `ops::Ord` keep `memcmp` for sorts (user decision 8), so the speed must come from the stored key's type, which knows it has 8 readable bytes behind it. Only a function the key type provides can use that, so it belongs in the trait. Without `compare_key`, `OrderedMap<String, V>::get(name)` would cost what `get_str` does now, about 85 ns against `get(String)`'s 74, and the user's rule that a lookup costs no more than today's `get` or `get_str` would hold only by comparing with `get_str`.

[^default]: The brief proposed this default in `implemented_arguments` and `satisfies`; it is kept, since every reader of the satisfaction rule goes through those two functions. Impls of `Key` for every built-in in std were rejected by the research (section 4.3): 18 more impls, and enums could not be keys, since an enum takes no impl.

[^key-trait-field]: The brief proposed reading the form parameter through `decide_by_bounds`' `via`. A field set once at lowering is simpler: `check_call_arguments` reads one pointer of the declared parameter, as it reads `is_std_str` of it today, with no bound walk per argument. The field holds the trait symbol because `view_as_key` needs it for `implemented_arguments` and the impl's functions.

[^note-text]: The note is the only place that tells a developer where a `String` becomes a `Str` by itself; without the change it would say "only as an argument whose parameter is declared 'Str'", which a lookup now contradicts.

[^assert-place]: `_Table::insert` is the one place every insert of `Map` and `Set` hashes a key, so one line checks both. A check at the lookup would test the form against itself. `rehash` hashes stored keys by `K` again, which the check at insert already covered.

[^utf8-module]: The user's decision said both impls go "in std::string". `Utf8` is declared in `std::text::utf8`, and the orphan rule (spec 3.5) lets only `Utf8`'s module or `std::ops` hold its impl; `std::text::utf8` already holds `impl AsStr for Utf8`. `Utf8` has no `hash::Hash` or `ops::Eq`, so its impl serves the conversion of a `Utf8` argument, R4 of the grid.

[^sign]: `_order` returns the looked-up key against the slot's, and `_Head::search` relies on that sign. `compare_key` returns the receiver, the slot's key, against the form, as `compare` returns its receiver against its argument. `_order_form` therefore flips the sign, by `(order < 0) - (order > 0)`, which also avoids negating `INT_MIN`; for `String`'s -1, 0 or 1 the C compiler folds it.

[^residual]: The search loop `while (i < self.len && (order = compare(key, &s[i])) > 0) i++;` in `_Head::search` ([lib/std/ordered.cove:202](lib/std/ordered.cove#L202)) may run zero compares, so clang keeps the form's first-word read inside the loop. A loop that always runs once would let it hoist the read, but a root leaf can be left with no keys after removes. Freeing an empty root leaf would make that loop safe; it is question 2 of the report.
