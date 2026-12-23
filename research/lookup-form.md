# A type-agnostic lookup form for maps and sets

Date: 2026-12-23. Scope: `Map<K, V>`, `Set<K>`, `OrderedMap<K, V>` and `OrderedSet<K>` are generic, yet each carries
a second impl bounded by `string::AsStr` with `get_str`, `contains_str`, `remove_str` and their siblings. The user:
"Having a get_str method just seems like a type special case on a type agnostic collection." This report looks for a
design in which a key type names the form it is looked up by. A `String` would be looked up by its `Str` view, and an
`int` by itself. The collections would then hold no string code. On a `Map<String, V>`, `m.get(name)`, `m.get("abc")`
and `m.get(view)` would all work, and so would `m.get(5)` on a `Map<int, V>`.

The prototypes and benchmark are in the session's scratchpad, `/tmp/claude-1000/s/378497031865/scratchpad/lookup-form/`,
which a reboot clears. The code they ran is quoted here. The compiler probes ran on `build/debug_checked/cove`, built on
2026-12-22.

## Summary

| Design | What the developer writes on a `Map<String, V>` | Spec change | `src/` lines | `m.get(name)`, short `String` | Exact by | Collections hold string code |
| --- | --- | --- | --- | --- | --- | --- |
| A. Keep `get_str` and siblings, with the `String` hash fix | `m.get_str(name)`, `m.get_str("abc")`, `m.get(name)` | none | 0 | 7.97 ns through `get`, 5.69 through `get_str` | `AsStr`'s contract, unchecked | yes: 14 functions, about 280 lines |
| B. A bounded impl hides `get(K)` with `get(Str)` | `m.get(name)`, `m.get("abc")` | hiding across signatures and in bounded generic impls | not estimated: it breaks spec 8.4 | 5.69 ns | `AsStr`'s contract | yes |
| **C. A key-form trait, `ops::Key<L>`** | `m.get(name)`, `m.get("abc")`, `m.get(view)`; `m.get(5)` on a `Map<int, V>` | a compiler-known trait every type satisfies; impl heads that list bound-decided parameters; a conversion at a parameter declared as the form | about 150 to 250 | **5.62 to 5.78 ns, measured** | construction (C1) or a contract checked in debug builds (C2) | **no** |
| D. Associated types, `K::Form` | as C | typedefs in traits, `K::Form` as a type; reverses the decision of 2026-12-20 | about 250 to 400 | as C | as C | no |
| E. A generic query type, `get<Q: Equivalent<K>>(Q key)` | `m.get(view)`; `m.get(name)` copies; `m.get("abc")` fails | several impls of one trait per type; reverses the decision of 2026-12-20 | not estimated | 7.97 to 12.91 ns: `Q` is `String` | a contract | no |
| F. Lookup by hash and matcher (hashbrown's raw entries, Zig's `getAdapted`) | `m.find(view.hash(0), view, map::by_view)` or similar | none | 0 | about 5.7 ns | the caller | no, but the caller holds it |

- **Cove's one-impl rule turns a trait argument into a function of the type.** A type implements a trait at most once,
  whatever its arguments (user decision, 2026-12-20). So `impl ops::Key<Str> for String` makes `Str` *the* lookup
  form of `String`, as an associated type would. Rust needs `Borrow<Q>`'s many impls per type and inference from the
  argument. Cove can read the form from the key type instead.
- **Three small language rules make design C work.**
    1. `ops::Key<L>` is known to the compiler. A type with no impl of it is its own key, as built-in types satisfy the
       operator traits with no impl (spec 8.8). This covers enums, which take no impl (spec 3.8).
    2. A generic impl's head may list, after the struct's parameters, a parameter that a bound of them decides:
       `impl<K: ops::Key<L>, V, L: hash::Hash + ops::Eq> Map<K, V>`. Spec 8.6 forbids it today. Rust allows the same
       shape for a parameter "bound as an associated type" (error E0207).
    3. At a parameter declared as such a form, `L key`, an argument whose key form is `L` becomes `x.key()`. It is the
       approved Str-argument plan's helper, given the trait instead of `AsStr`, and it stays declared-only.
- **The common case gets the `get_str` speed.** A prototype lookup through the trait compiles to the same C as
  `get_str`, character for character apart from names. It took 5.62 to 5.78 ns on short keys of mixed length, against
  13.49 ns for `get(String)` in the same run. `Map<uint64_t, V>` through the trait took the time of `get`.
- **Ordered maps need a faster `Str` compare first.** Today `OrderedMap<String, V>::get_str` takes 88.7 to 91.9 ns
  against 79.8 to 81.5 ns for `get(String)`. `String`'s compare reads 8-byte words; `Str`'s calls `memcmp`. With `Str`'s
  compare changed to read words, the lookup by view took 64.7 to 77.7 ns and beat `get(String)` at every length.
  Without that change, design C would make the ordered case about 9% slower.
- **Exactness has two variants, and the choice costs 4.1 ns per `put`.**
    - C1 hashes, compares and orders only the form, for inserts too. A lookup can never disagree with an insert. A
      `put` of a short `String` then keeps today's 14.94 ns.
    - C2 keeps `K`'s own hash for inserts, which the `String` hash fix makes 10.84 ns. The form's hash must agree with
      `K`'s, as `AsStr`'s contract says today. A debug-build `assert` in the table checks it at each insert.
- **Other languages rely on a contract.** Rust's `Borrow`, hashbrown's `Equivalent`, C++20's transparent hashing,
  Zig's adapted contexts and .NET 9's alternate comparers all leave agreement to the implementer. Go and Swift have no
  heterogeneous lookup: Go special-cases `m[string(b)]` in its compiler, and Swift copies a `Substring`.
- **Recommendation: design C, variant C2,** in three plans after the Str-argument plan merges:
    1. std only: the `String` hash fix and `Str::compare` by words;
    2. impl heads with bound-decided parameters;
    3. `ops::Key`, its conversion, and the move of the four collections onto it, removing the 14 `_str` functions.
- **For the most common case:** `m.get(name)` with a short `String` takes 12.91 ns today. With design C it takes what
  `get_str` takes, 5.6 to 5.8 ns. A `put` takes 10.84 ns instead of 14.94 under C2, and stays at 14.94 under C1.

## 1. Method

- **The program.** `lookup.cove` builds three containers of 10,000 keys each, all looked up as hits in the order
  `i * 7919 % 10000`:
    - a `Map<String, uint32_t>` of identifiers of a chosen length range, as letters then the index in base 36;
    - a `Map<uint64_t, uint32_t>` of random words;
    - an `OrderedMap<String, uint32_t>` of the same identifiers.

  Each variant is a `[[gnu::noinline]]` loop: 200 passes for the hash maps and 20 for the ordered map.
- **The prototype.** `home/std` is a copy of `lib/std` from `main` at 1c0f7f2a. `map.cove` gains a trait, three
  impls and a free generic function. A method cannot name `L` today (section 3.2), so the prototype uses a free function,
  and the caller writes `.key()` itself:

    ```cove
    trait Key<L> {
        L key() const;
    }

    impl Key<Str> for String {
        inline Str key() const {
            return self.as_str();
        }
    }

    impl Key<uint64_t> for uint64_t {
        inline uint64_t key() const {
            return *self;
        }
    }

    inline bool _same_form<K: Key<L>, L: ops::Eq>(const L *key, const void *slot) {
        return ((const K *)slot).key() == *key;
    }

    inline const V *lookup<K: hash::Hash + ops::Eq + Key<L>, V, L: hash::Hash + ops::Eq>(const Map<K, V> *m, L key) {
        [[inline]] size_t i = m._table.find<L>(&key, key.hash(0), sizeof(Entry<K, V>), _same_form<K, L>);

        if (i == _NOT_FOUND) {
            return nullptr;
        }

        return &((const Entry<K, V> *)(const void *)m._table.slots)[i].value;
    }
    ```

    `ordered.cove` gains the same `lookup` over `_tree.find` with `_order_form<K, L>`. The call is
    `map::lookup(m, q[i].key())`.
- **A second copy, `home_w/std`,** changes only `Str::compare` (section 4.3).
- **The C.** `cove emit` with `COVE_HOME` set to the copy. `build.sh` compiles every `.c` with
  `/usr/lib/llvm-20/bin/clang -std=c2x -D_DEFAULT_SOURCE -Wno-psabi -DNDEBUG -O2`, as the release profile does, without
  debug information or LTO. The earlier report found that LTO changes nothing here.
- **Timing.** Only while holding `flock -x` on the session's `bench.lock`, pinned to CPU 7 with `taskset`. The machine
  is WSL2 on a Ryzen 9 7900 (Zen 4). `run.py` runs both binaries on each length range in turn, three rounds, and
  reports the median of the rounds' medians of 15 runs. The load average rose from 4.6 to 5.9 during the matrix, higher
  than in the earlier report, so differences under 1 ns are not claimed for the hash maps or under 3 ns for the
  ordered map.
- **Correctness.** Each variant's checksum matches the others' at every length: every lookup found its key, through
  `String`'s hash and `Str`'s alike, and through both compares.

## 2. The numbers

### 2.1 Hash maps

Median ns per lookup, all hits. The `Map<uint64_t>` columns use random 64-bit keys.

| Key bytes | `get(String)` | `get_str(as_str)` | Through the trait | `Map<uint64_t>::get` | `Map<uint64_t>` through the trait |
| --- | --- | --- | --- | --- | --- |
| 3 to 8 | 7.85 | 5.54 | 5.57 | 1.73 | 1.71 |
| 9 to 15 | 20.05 | 5.50 | 5.57 | 1.69 | 1.68 |
| 17 to 22 | 20.59 | 6.87 | 6.90 | 1.67 | 1.57 |
| 3 to 14, mixed | 13.49 | 5.75 | 5.78 | 1.74 | 1.70 |

The `get(String)` and `get_str` columns repeat the earlier report's within 0.6 ns. The lookup through the trait equals
`get_str` because it is the same C. The copy for `String` reads:

```c
static inline bool std__map___same_form__std__string__String__std__string__Str(const struct std__string__Str *key, const void *slot) {
    return std__string__Str__std__ops__Eq__equals__inline__((struct std__string__Str[1]){ std__string__String__std__map__Key__key__inline__(((const struct std__string__String *)slot)) }, &*key);
}
```

`_same_view<String>`'s copy is the same line with `AsStr__as_str` in place of `Key__key`. For `uint64_t`, `key()`
returns `*self`, and the copy of `_same_form` is `key(slot) == *key`, which clang reduces to `_same`'s compare.

The earlier report measured the rest: `put(String)` takes 14.94 ns today and 10.84 ns with the `String` hash fix, on
mixed 3 to 14 bytes.

### 2.2 Ordered maps

Median ns per lookup, all hits, in an `OrderedMap<String, uint32_t>` of 10,000 keys.

| Key bytes | `get(String)` | `get_str` | Through the trait | With `Str::compare` by words: `get(String)` | `get_str` | Through the trait |
| --- | --- | --- | --- | --- | --- | --- |
| 3 to 8 | 81.04 | 91.87 | 91.34 | 79.60 | 77.65 | 77.09 |
| 9 to 15 | 80.01 | 88.68 | 88.56 | 78.67 | 67.99 | 69.34 |
| 17 to 22 | 79.77 | 89.26 | 87.91 | 76.96 | 64.69 | 67.90 |
| 3 to 14, mixed | 81.52 | 89.30 | 88.89 | 79.23 | 75.66 | 75.64 |

- **Today the lookup by view is the slower one.** `String`'s `ops::Ord` reads 8-byte words, the first even of a shorter
  string, since every `String` keeps 8 bytes of storage behind its bytes. `Str`'s `compare` cannot assume that, so it
  calls `memcmp`. A lookup makes about two dozen compares down the B-tree, each a call.
- **A word-reading `Str::compare` reverses it.** The prototype reads 8-byte words while 8 bytes remain, an overlapping
  last word, and under 8 bytes two overlapping 4-byte reads or three byte reads (section 4.3). The lookup by view then
  beats `get(String)` by 2 to 12 ns. `get(String)` itself changes little, as it compares `String`s.
- **This affects `get_str` today.** The doc comment of `OrderedMap::get_str` calls it as cheap as an
  `OrderedMap<Str, V>` lookup, which is true. But `docs/std/ordered.md` tells the reader to pass a `String` query as
  `s.as_str()` "for the same reason as a hash map's". On an ordered map, that advice costs about 8 ns per lookup today.

## 3. Cove today

### 3.1 What the collections hold

Each collection has a generic impl bounded by its key traits, and a second one that adds `string::AsStr`:

| Collection | Second impl's functions | Lines |
| --- | --- | --- |
| `Map` | `get_str`, `get_str_mut`, `remove_str`, and `_same_view` | 73 + 17 |
| `Set` | `contains_str`, `remove_str` | 40 |
| `OrderedMap` | `get_str`, `get_str_mut`, `remove_str`, `iter_from_str`, `iter_from_str_mut`, and `_order_view` | 100 + 17 |
| `OrderedSet` | `contains_str`, `remove_str`, `iter_from_str`, `iter_from_str_mut` | 70 |

Their callers are `tests/std` (41 calls), one test in `tests/errors`, the tour and `docs/std/map.md`.

### 3.2 Probes

| Probe | Result |
| --- | --- |
| `impl<K: Key<L>, V, L> Box<K, V>` | `an impl of generic struct 'Box' is written 'impl<K, V> Box<K, V>', with the struct's type parameters in order, or names one instance … (spec 8.6)` |
| `bool has<K: Key<L>, V, L: ops::Eq>(const Box<K, V> *b, L key)`, called `has(&s, view)` and `has(&s, "abc")` on a `Box<String, int>`, and `has(&n, 5)` on a `Box<int, int>` | all compile and run: the bound decides `L`, and the literal converts to `Str` |
| the same, `has(&s, name)` with a `String name` | `'struct String' does not satisfy the bound 'Key<struct String>' of type parameter 'K' of 'has': it implements 'Key<struct Str>' (spec 8.7)`: the argument decided `L` first |
| `impl Key<Color> for Color`, `Color` an enum | `'Color' is not a struct; impl blocks attach functions to structs (spec 3)` |
| `impl<K, V> Box<K, V> { int get(K key) }` beside `impl<K: AsStr, V> Box<K, V> { int get(Str key) }` | `'Box' already has a function named 'get' (spec 3.2)` |
| `impl Box<String, int> { int get(Str key) }` beside the generic `get(K)` | `'get' for 'struct Box<struct String, int>' must have the signature of the generic impl's 'get' … (spec 8.6)` |
| `Str s = id("abc");` with `T id<T>(T x)` | `cannot convert 'char *' to 'struct Str'`: a literal alone infers `char *` |

So trait type parameters already carry a key form, and a free function can read it from a bound. What is missing is
a method that reads it from its receiver, a conversion for the `String` argument, and a form for types with no impl.

## 4. The designs

### 4.1 A. Keep `get_str` and its siblings, with the `String` hash fix

- **Writes.** After the approved Str-argument plan, `get_str(Str key)` declares `Str`, so `m.get_str(name)` converts by
  itself, with no `as_str()`. `m.get(name)` still copies. `m.get("abc")` on a `Map<String, V>` is an error, since a
  literal does not become a `String`.
- **Spec.** No change.
- **Compiler.** None.
- **std.** The hash fix, about 45 code lines in `hash.cove` and `string.cove`.
- **Common case.** `m.get(name)` 7.97 ns with the fix; `m.get_str(name)` 5.69 ns.
- **Exactness.** `AsStr`'s contract: a string type hashes, compares and orders as its view. Nothing checks it.
- **Errors and editor.** Two names per operation in completion and in the API reference. The doc comments must point
  from `get` to `get_str`.
- **Serves.** Nothing else.

It is today's design, and the user's objection stands: the collections name `AsStr`.

### 4.2 B. Hiding with a different signature

A bounded impl, `impl<K: hash::Hash + ops::Eq + AsStr, V> Map<K, V>`, would hide `get(K)` with `get(Str)`.

- **Spec.** Two rules would change. Hiding exists only for an impl on one instance or family member (spec 8.6), and
  the hiding function must have the hidden one's signature. Both exist for one reason: a generic body is checked once
  against the generic signature (spec 8.4). A generic function that calls `m.get(k)` with `k` a `K` was checked
  against `get(K)`. Its copy for `String` would call `get(Str)` with a `String`, which needs a conversion that only
  that copy has. Cove would have to check bodies per copy.
- **Compiler.** Per-copy checking, or per-copy conversions in the backend. Not estimated.
- **std.** The `AsStr` impls stay; only the names go.
- **Common case.** 5.69 ns.
- **Exactness.** `AsStr`'s contract.

It fails the goal: the collections still hold a string impl, and it breaks a rule that every other feature relies on.

### 4.3 C. A key-form trait

#### What the developer writes

```cove
// std::ops
trait Key<L> {
    L key() const;
}

// std::string
impl ops::Key<Str> for String {
    inline Str key() const {
        return self.as_str();
    }
}

// std::map
impl<K: hash::Hash + ops::Eq + ops::Key<L>, V, L: hash::Hash + ops::Eq> Map<K, V> {
    inline const V *get(L key) const { … }
    inline V *get_mut(L key) { … }
    inline (V *, bool, Error) insert(K key) { … }
    inline Error put(K key, V value) { … }
    [[discardable]] (Entry<K, V>, bool) remove(L key) { … }
    …
}
```

A program writes what the user asked for:

| Call | `L` | What happens |
| --- | --- | --- |
| `m.get(name)`, `Map<String, int> m`, `String name` | `Str`, from `String`'s impl | `name` becomes `name.key()`, the view: no copy |
| `m.get("abc")` | `Str` | the literal converts to `Str` (spec 7.7) |
| `m.get(view)`, `Str view` | `Str` | as written |
| `m.get(text)`, `Utf8 text` | `Str` | `text.key()`, from `Utf8`'s impl |
| `w.get(name)`, `Map<Str, int> w` | `Str`, since `Str` has no impl | `name.key()`: a `Map<Str, V>` is looked up by a `String` too |
| `n.get(5)`, `Map<int, int> n` | `int` | as written |
| `c.get(RED)`, `OrderedMap<Color, int> c`, `Color` an enum | `Color` | as written |
| `m.insert("abc")` | parameter `K` is `String` | the conversion error, as today: storing a key makes a `String` explicitly |
| `has(&m, k)` in `bool has<K: … + ops::Key<L>, V, L: …>(const Map<K, V> *m, K k)` | `L` | `k.key()`, checked once in the generic body |

The developer of a key type writes nothing new unless the type has another form. `Point` keys keep their
`hash::Hash` and `ops::Eq` impls and are their own key. A user string type that wants lookups by `Str` writes one impl.

#### The spec rules

1. **Key forms** (a new paragraph in 8.8, beside the operator traits). `std::ops`'s `Key<L>` names the form a value is
   looked up by. A type with no impl of `Key` satisfies `Key<T>` with `T` itself, qualifiers aside, and `x.key()` in a
   copy for it is the value of `x`. A type with an impl takes that impl's argument. A form has no form of its own:
   `impl ops::Key<Str> for Name` needs `Str` to have no impl of `Key`, so one conversion always reaches the form.
2. **Bound-decided impl parameters** (8.6). After the struct's parameters, a generic impl's head may list parameters
   that a bound of the struct's parameters names in its arguments: `impl<K: ops::Key<L>, V, L> Map<K, V>`. A type
   implements a trait once, so the struct's arguments decide them. A call reads them from the receiver's arguments, as
   8.3's **Bounds** step reads a function's. Any other extra parameter is an error: `type parameter 'L' of the impl is
   neither a parameter of 'Map' nor named by a bound of one (spec 8.6)`.
3. **The conversion** (7.7, beside the Str-argument plan's rule). An argument converts to `x.key()` where its
   parameter is declared as a type parameter that a `Key` bound decides, and the argument's type is not that form
   but has it as its key form. Like the plan's rule, it reads the declared parameter: `push(T value)` on a
   `List<Str>` does not convert, since its `T` is the instance's argument, not a key form.

Rule 3 keeps the plan's principle: the declaration says that the function reads a view. A parameter declared `L`
says "this key's form", as a parameter declared `Str` says "a view". If the user later adds an explicit keyword for
converting parameters, it would mark both.

#### How a type with no impl is looked up by itself

| Way | Effect |
| --- | --- |
| **A default in the compiler (recommended):** a type with no impl is its own key, as built-in types satisfy `ops::Eq` with no impl | every key type works unchanged, enums and pointers included |
| Impls on every built-in in std, and one impl per user key type | 18 more impls in std; every struct key gets a third impl; enums cannot be keys at all, since an enum takes no impl (probe in 3.2); unions and function pointers neither |
| A blanket impl, `impl<T> ops::Key<T> for T`, that an own impl hides | blanket impls over every type are a new feature; and hiding requires an own impl to give the generic impl's arguments (spec 8.6), which `Key<Str>` for `String` does not |

The default is not a string rule: it treats every type alike. Its precedent is spec 8.8, where built-in types satisfy
the operator traits as C defines them, and a copy for `int` keeps C's operator.

#### How exactness is kept

The table hashes and compares the form in lookups. Two variants differ in what inserts use.

- **C1: the form everywhere.** `insert(K key)` hashes `key.key()` and compares stored keys by `slot.key()`. `K` needs no
  `hash::Hash` or `ops::Eq` of its own, only its form does. A lookup can never disagree with an insert, since both run
  the form's functions. The struct bounds become impl bounds, `struct Map<K, V>` with
  `impl<K: ops::Key<L>, V, L: hash::Hash + ops::Eq> Map<K, V>`, so `Map<Vec2, int> m;` is reported at the first call,
  not at the declaration. A `put` of a short inline `String` keeps today's 14.94 ns, because it hashes the view of its
  by-value copy, which stalls as `get(String)` does.
- **C2: `K`'s own functions for inserts.** `insert` hashes and compares by `K`'s `hash::Hash` and `ops::Eq`, as today.
  The struct bounds stay. A type with a form of its own must hash, compare and order as its form, as `AsStr`'s contract
  says today; the contract moves to `ops::Key`'s doc comment. With the `String` hash fix, a `put` takes 10.84 ns.
  `_Table::insert` checks the hash in debug builds:

    ```cove
    assert(hash == key.key().hash(0) && "a key hashes as its form does (ops::Key)");
    ```

    For a type that is its own key, the two hashes are one call, so the check costs nothing in release builds and one
    more hash per insert in debug builds. It catches the dangerous case, such as `docs/std/hash.md`'s `Name`, whose
    `hash` calls SipHash, given an `ops::Key<Str>` impl. The equality contract is not checked.

#### Compiler work

By stage, per ARCHITECTURE.md:

| Stage | Work | Lines of `src/` |
| --- | --- | --- |
| 3, collection (`collect_impls.cpp`) | accept the extra head parameters, check that a bound names each | 20 to 40 |
| 4, checker | read the extra parameters from a receiver's arguments, through the existing bound step | 30 to 60 |
| 4, checker | `ops::Key` as a language item: satisfaction and `implemented_arguments` give `T` itself for a type with no impl; the error for a form with a form | 25 to 45 |
| 4, checker | the conversion: the plan's `view_as_str`, given the trait and the form, called for a parameter declared as a bound-decided parameter | 15 to 30 |
| 5, backend | `x.key()` in a copy for a type with no impl prints the value, as a built-in `compare` prints C's operators | 15 to 30 |
| 9, index and hover | the extra parameter in the signature shown, `get(Str key)` on a `Map<String, int>` | 10 to 30 |
| **Total** | | **about 150 to 250** |

Spec 3.3, 7.7, 8.3, 8.6, 8.7 and 8.8, the rationale's generics and maps pages, `ARCHITECTURE.md` items 3 to 5 and the
ssot files `maps.md`, `ordered-maps.md`, `strings.md`, `generic-impls.md` and `bounds-and-operator-traits.md` come on
top.

#### std changes

- Remove the 14 `_str` functions, `_same_view` and `_order_view`: about 300 lines.
- `get`, `get_mut`, `remove`, `contains`, `iter_from` and `iter_from_mut` take `L`; `insert` and `put` keep `K`.
  `_same` and `_order` become `_same_form` and `_order_form` for lookups, and stay for inserts under C2.
- `impl ops::Key<Str>` for `String` and for `Utf8`: about 20 lines with doc comments.
- `Str::compare` by words (2.2): about 35 code lines, with a test of every length pair from 0 to 24 against `memcmp`'s
  order. Without it, ordered lookups of `String` keys lose about 8 ns.
- The `String` hash fix under C2: about 45 code lines, with the test the earlier report describes.
- Tests: the 41 `_str` calls in `tests/std` become `get`, `contains` and `remove`. `tests/errors/str_lookup_needs_a_string_key`
  becomes a test of the form's conversion error.

#### Errors

```text
main.cove:12:19: error: cannot convert 'struct Point' to 'struct Str': a structure or union converts only to and from a compatible structure or union (C23 6.5.17.2)
main.cove:12:19: note: 'get' takes the key form of 'struct String', 'struct Str'; 'struct Point' has the form 'struct Point' (spec 8.8)
```

```text
names.cove:4:6: error: 'struct Str', the key form of 'struct Name', has a key form of its own, 'struct Text'; a form must be its own (spec 8.8)
```

#### Editor and index

- Hover and the index show `const int *get(Str key) const` for `m.get` on a `Map<String, int>`, with `L` read from
  `String`'s impl. Completion offers one `get`.
- The API reference lists one `get` per collection; `ops::Key`'s page lists its impls.
- The implicit `key()` call is missing from `callers` and `callees`, as the Str-argument plan records for `as_str()`.
  Its planned index lines for implicit calls would cover both.

#### What else it serves

- **Element types of walks and adapters.** Bound-decided impl parameters let an impl name a type parameter's element
  type: `impl<I: Walk<E>, E> Filter<I> { E *next() { … } }`. The `for` statement over walks, which `iteration.md`
  says comes later, needs that.
- **Indexing.** `research/language-slices.md` section 5.4 waits for an `ops::Index` trait that names the element type.
  Trait type parameters give the trait; bound-decided impl parameters let a generic wrapper's impl name its result.
- **Searches by form.** `Slice<String>::search(name)` and a list's `contains` could take the form, so a sorted list of
  `String`s is searched by a literal without making a `String`.
- **Every collection to come.** A new keyed container takes `L` in its lookups and needs no string code.

### 4.4 D. Associated types

`trait Key { typedef Form = Self; Form key() const; }`, and `get(K::Form key)`.

- **Writes.** As C. The signature reads `K::Form`, which some find clearer than an extra head parameter.
- **Spec.** Typedefs in traits with defaults, `K::Form` as a type, its resolution and its conformance. The user chose
  trait type parameters over associated typedefs on 2026-12-20; Cove's one-impl rule already makes a trait argument
  act like one.
- **The default.** A default typedef `= Self` still needs every type without an impl to implement `Key`, so D needs C's
  default rule as well.
- **Compiler.** About 250 to 400 lines: parsing and checking typedef members, a new type form in resolution, defaults,
  printing in copies. The lane-type probe of 2026-12-20 shows that typedefs in traits are rejected today.
- **Common case, exactness, errors.** As C.

D costs more than C for the same result, and reverses a decision. It is listed only to compare.

### 4.5 E. A generic query type

`get<Q: hash::Hash + Equivalent<K>>(Q key)`, as hashbrown and C++20 do.

- **One impl per type forbids it.** `Str` would implement `Equivalent<String>`, `Equivalent<Utf8>` and
  `Equivalent<Str>`. That is three impls of one trait, the case the user ruled out on 2026-12-20. Turned around, as
  `K: Lookup<Q>`, `K` has one `Q`, which is design C.
- **The argument decides `Q`.** `m.get(name)` infers `Q = String` and copies the `String`: 7.97 ns with the hash fix,
  12.91 ns without. `m.get("abc")` infers `char *` (probe in 3.2), which hashes no text.
- **Exactness.** A contract, as in Rust and C++.

### 4.6 F. Lookup by hash and matcher

The table is looked up by a precomputed hash and a comparison, as hashbrown's raw entries, Zig's `getAdapted` and the
user's earlier "pass the hash" suggest: `m.find(view.hash(0), &view, map::by_view)`.

- It needs no language change, and `_Table::find<Q>` already has this shape.
- The caller must hash exactly as the map hashed its keys, and pick the matching comparison. Exactness is the caller's.
- It moves the string code from the collection into every call, which is the opposite of what the user asked for.

It fits as a low-level escape hatch, not as the lookup API.

## 5. Other languages

- **Rust.** `HashMap::get<Q>(&self, k: &Q) where K: Borrow<Q>, Q: Hash + Eq + ?Sized`. The docs say: "The key may be
  any borrowed form of the map's key type". They add that `Hash` and `Eq` on the borrowed form "*must* match those
  for the key type". A violation is a logic error whose behaviour "is not specified, but will be encapsulated to the `HashMap`". A
  type has several `Borrow` impls (`String: Borrow<str>` and the blanket `Borrow<String>`), so the argument picks `Q`.
  An impl's parameter must appear in the implementing type, the trait, or be "bound as an associated type" (E0207),
  which is rule 2 of design C in Rust's terms.
- **hashbrown.** `trait Equivalent<K> { fn equivalent(&self, key: &K) -> bool; }`: "The implementor **must** hash like
  `K`, if it is hashable." A blanket impl covers every `Q` that `K` borrows as.
- **C++20.** `template<class K> iterator find(const K& x)` on unordered containers "participates in overload
  resolution only if `Hash::is_transparent` and `KeyEqual::is_transparent` are valid and each denotes a type"
  (`__cpp_lib_generic_unordered_lookup`). The map's hasher must give a `std::string`, a `std::string_view` and a
  `const char *` the same hash. Nothing checks it.
- **Zig.** `HashMap` takes a context with `hash` and `eql`; `StringContext` hashes `[]const u8`. `getAdapted(key:
  anytype, ctx: anytype)` takes another context for another key type. Zig's own comments only say that a compile error
  there means "your generic hash function is invalid for these parameters". Agreement is the adapter author's.
- **.NET 9.** `Dictionary<TKey, TValue>.GetAlternateLookup<TAlternateKey>()` needs the dictionary's comparer to
  implement `IAlternateEqualityComparer<TAlternate, T>`, with `Equals(TAlternate, T)`, `GetHashCode(TAlternate)` and
  `Create(TAlternate)`. Every `StringComparer` implements it for `ReadOnlySpan<char>`. One object computes both hashes,
  which makes agreement likely, though not checked.
- **Go.** Maps have no heterogeneous lookup. The compiler instead special-cases `m[string(b)]` with a byte slice `b`
  so that it does not allocate, only in that exact form and only for lookups. Wrapped in a helper, the optimization is
  lost (issue 71132).
- **Swift.** `Dictionary` has no lookup by another key type. A `Substring` is converted to a `String` first (SR-6951);
  forum answers wrap both in an enum with its own `hash(into:)`.
- **Odin and Zig strings.** Their `string` is already a view, so an owning string key does not arise in the language.

No language checks agreement. Rust, C++, Zig and .NET state it as a contract, and Rust contains a violation in the
map. Design C1 would make disagreement impossible; C2 matches the others and adds a debug check of the hash.

## 6. Recommendation

1. **Adopt design C, variant C2.** One `get`, `get_mut`, `remove`, `contains` and `iter_from` per collection, taking
   the key's form; no string code in the collections; `ops::Key<L>` known to the compiler, every type without an impl
   its own key.
2. **Three plans, after the Str-argument plan merges:**
    1. std only: the `String` hash fix and `Str::compare` by words, each with its exhaustive test. This is worth doing
       on its own: it speeds up `put` of short `String`s and today's `OrderedMap::get_str`.
    2. Bound-decided impl parameters (spec 8.6), with their tests. About 50 to 100 lines.
    3. `ops::Key`, its conversion, and the move of `Map`, `Set`, `OrderedMap` and `OrderedSet` onto it. About 100 to
       150 lines in `src/`, about 300 fewer in `lib/`.
3. **Effect on the most common case:** `m.get(name)` with a short `String` goes from 12.91 ns to the `get_str` time,
   5.6 to 5.8 ns, with no `as_str()` and no second name. `m.put(name, v)` goes from 14.94 to 10.84 ns.
   `OrderedMap<String, V>::get(name)` goes from about 81 to about 76 ns on mixed short keys.

## 7. Questions for the user

1. Adopt design C: a key-form trait read from the key type, replacing the `_str` functions?
2. C2 or C1?
    - C2: inserts use `K`'s own hash, and a debug `assert` checks that it agrees with the form's. `put` takes 10.84 ns.
    - C1: the form everywhere, so agreement cannot break. `put` of a short `String` stays at 14.94 ns, and
      `Map<Vec2, int>` is reported at the first call rather than at the declaration.
3. The default: is a type with no impl of the trait its own key, as built-in types satisfy the operator traits? The
   alternative, an impl on every key type, rules out enum keys, since an enum takes no impl.
4. The trait's name and home: `ops::Key<L>` with `key()`, or `ops::Lookup<L>` with `lookup()`, or `ops::View<L>`?
5. Should `String`'s and `Utf8`'s key form be written as impls in `std::string` (recommended), or follow from `AsStr`
   by a compiler rule? The second is a string rule in the compiler.
6. Take the std-only plan first (the `String` hash fix and `Str::compare` by words), since without the compare change
   design C makes ordered lookups of `String` keys about 9% slower?

## 8. Not measured

- The full design: no compiler was changed. The prototype is a free function called with `.key()` written out; its C
  equals the method's that design C would print, apart from names.
- `put`, `insert` and `remove` under C1 and C2: their times come from the earlier report, since C1's insert hashes as
  today's `String` hash does and C2's as the hash fix does.
- `Set`, `OrderedSet` and `iter_from`: they share the same probe and search code as the maps measured.
- `Str::compare` by words in `sort<Str>`, `Slice<Str>::search` and `==` with `<`; only the B-tree lookup was timed. The
  prototype's order was checked only by every key being found.
- CPUs other than this Zen 4, and Arm.

## Sources

- [Rust `HashMap`](https://doc.rust-lang.org/std/collections/struct.HashMap.html)
- [Rust error E0207](https://doc.rust-lang.org/error_codes/E0207.html)
- [hashbrown `Equivalent`](https://docs.rs/hashbrown/latest/hashbrown/trait.Equivalent.html)
- [cppreference: `std::unordered_map::find`](https://en.cppreference.com/w/cpp/container/unordered_map/find)
- [Zig `std/hash_map.zig`](https://github.com/ziglang/zig/blob/master/lib/std/hash_map.zig)
- [.NET `Dictionary.GetAlternateLookup`](https://learn.microsoft.com/en-us/dotnet/api/system.collections.generic.dictionary-2.getalternatelookup)
- [.NET `IAlternateEqualityComparer<TAlternate, T>`](https://learn.microsoft.com/en-us/dotnet/api/system.collections.generic.ialternateequalitycomparer-2)
- [Go wiki: compiler and runtime optimizations](https://go.dev/wiki/CompilerOptimizations)
- [golang/go#71132, the `m[string(b)]` optimization lost behind a method](https://golang.org/issue/71132)
- [Swift SR-6951, Dictionary subscripting and Substring](https://bugs.swift.org/browse/SR-6951)
- [Swift forums: checking set membership without allocating](https://forums.swift.org/t/checking-element-existence-in-set-without-allocating-it/29736)
- [research/inline-struct-arguments.md](inline-struct-arguments.md), for the `get(String)`, `get_str` and `put` figures
- [research/lane-type-generics.md](lane-type-generics.md), for trait type parameters and the probes of typedefs in traits
