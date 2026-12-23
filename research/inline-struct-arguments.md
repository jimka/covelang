# Struct parameters by address in inline copies

Date: 2026-12-23. Scope: option 3 of the `Map<String, V>::get(name)` slowdown. The question is whether Cove should pass a
struct parameter of an `inline` function by address in the C it emits, when the function never writes the parameter,
so that `m.get(name)` stops copying the 32-byte `String`. Option 2, lookups that take `const K *`, was rejected by the
user. The interim fix, docs that point to `get_str(name.as_str())`, is merged.

The prototypes and benchmark programs are in the session's scratchpad,
`/tmp/claude-1000/s/378497031865/scratchpad/inline-args/`, which a reboot clears. Their code and results are quoted
here.

## Summary

- **Two costs make up the gap, and one of them is most of it.**
    - The copy itself costs 1.5 to 2 ns per lookup on a short `String`.
    - A failed store-to-load forward costs 11 to 13 ns more. It happens when the hash reads 8 bytes that straddle the
      copy's two 16-byte stores. That is every inline length from 9 to 15 and from 17 to 22 bytes.
- **The copy costs only in a narrow case.** It needs a struct over 16 bytes whose address reaches code the C compiler
  does not inline, such as `bcmp` or `hash::_fold_long`. A 32-byte struct whose hash and `==` read its fields costs
  nothing: clang keeps it in registers. `Str`, `Slice` and `Error` fit two registers. In std, `String` is the type
  that pays.
- **Nothing in the build removes it.** `inline`, `[[inline]]`, LTO, `-O3` and `restrict` leave both costs.
  `-march=native` removes the stall, as the copy becomes one 32-byte store, but not the copy.
- **Passing by address removes both costs.** A hand-patched copy of `get` takes the short lookups over mixed lengths
  from 12.91 ns to 6.00 ns, 2.15 times as fast. On heap strings the gain is 1.05 times.
- **An exact rule is possible, but it is large.** By-value semantics survive only when nothing can write the argument
  while the call runs, and nothing can see its address. Cove would have to prove this per copy:
    - the copy and everything it calls write nothing but their own locals;
    - none of them compares a pointer with `==` or `!=`, or converts one to an integer;
    - every C function they call is on a list whose result the C standard defines from bytes alone.

  That is an interprocedural analysis over every expression kind, with a table of C functions. The estimate is 500 to
  700 lines of `src/`. It covers only functions that write nothing, so `put`, `insert`, `remove` and `push` keep
  their copies.
- **Most of the gain needs no compiler change.** `String`'s hash can read an inline string as the struct's aligned
  words and return the same value as its `Str`'s hash. The two words then lie inside one 16-byte store each, so the
  stall goes. That takes about 45 code lines in `lib/std`, and it fixes `put` and `insert` too, which option 3 cannot.
- **Other languages chose explicit borrowing or analysis, not a silent rule.**
    - Zig passed parameters by reference without that proof. It met aliasing bugs from 2020 on, and removed the
      optimization in the 0.16.0 cycle. Its replacement plan promotes the parameters of pure functions only.
    - Rust deduces `readonly` for parameters passed indirectly, so that LLVM may drop the caller's copy. Its own PR
      says that no large benefit should be expected.
    - Swift and Carbon borrow by default. Their exclusivity rules, which Cove does not have, make that safe.
- **Recommendation: do not add option 3 now.** Take the `String` hash change instead (section 4.5). Keep `get_str` in
  the docs for the last 1.5 to 2 ns. Revisit the by-address rule only if a profile of a real program shows the copy.
- **For the most common case:** `m.get(name)` with a short `String` of 3 to 14 bytes takes 12.91 ns today. It takes
  7.97 ns with the hash change and 6.00 ns with option 3. `m.get_str(name.as_str())` takes 5.69 ns.

### The measurements

Median ns per lookup or put, in a `Map<String, uint32_t>` of 10,000 inline keys, all hits. clang 20 at `-O2` as Cove's
release profile compiles, without LTO (LTO changes nothing, section 2.3). Each cell is the median of 3 interleaved
rounds, each the median of 15 runs (section 1).

| Key bytes | `get(String)` today | With the hash change (4.5) | With option 3 | Both | `get_str` | `put` today | `put` with the hash change |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 3 to 8 | 7.70 | 7.66 | 6.05 | 6.32 | 5.40 | 10.21 | 10.57 |
| 9 to 15 | 18.64 | 7.25 | 5.74 | 6.06 | 5.35 | 20.08 | 10.31 |
| 16 | 7.59 | 7.54 | 5.85 | 5.97 | 5.37 | 10.52 | 10.39 |
| 17 to 22 | 19.21 | 7.77 | 6.70 | 6.82 | 6.51 | 20.90 | 10.82 |
| 3 to 14, mixed | 12.91 | 7.97 | 6.00 | 6.44 | 5.69 | 14.94 | 10.84 |

Option 3 cannot apply to `put`, which writes the table (section 3.1); its column would equal today's.

## 1. Method

- **The program.** `lookup.cove` builds a `Map<String, uint32_t>` of 10,000 identifiers of a chosen length range,
  as letters then the index in base 36, so every key differs. It looks up 10,000 `String` copies of the keys, in the
  order `i * 7919 % 10000`, 200 times per run. The variants, each a `[[gnu::noinline]]` function, are:
    - `get(q[i])`;
    - `get_str(q[i].as_str())`;
    - the same two on keys of 29 to 40 bytes, which live on the heap;
    - `Map<Str, uint32_t>::get` on views of the same keys;
    - `put(q[i], r)` on keys already there;
    - `get(s)` and `get_str(s.as_str())` on a `String` just made by `String::from` (section 2.5).
- **The C.** `cove emit` of `build/debug_checked/cove`, built from `main` at 025860f3. A debug compiler emits the
  same C as a release one. `build.sh` compiles every `.c` with `/usr/lib/llvm-20/bin/clang`, `-std=c2x
  -D_DEFAULT_SOURCE -Wno-psabi -DNDEBUG -O2`, as the release profile does, without debug information.
- **The prototypes.** `mkvar.py` patches the emitted `lookup.c`. The `addr` variant changes the copy of
  `Map<String, uint32_t>::get` to take `const struct std__string__String *restrict key__p` and its callers to pass
  `&q[i]`. The `String` hash variants are a copy of `lib/std` under `COVE_HOME`, with `hash.cove` and `string.cove`
  changed (`hash-words.patch`).
- **Timing.** Only while holding `flock -x` on the session's `bench.lock`, pinned to CPU 7 with `taskset`. The machine
  is WSL2 on a Ryzen 9 7900 (Zen 4); `perf` is not available for this kernel. `run.py` runs every binary on every
  length range in turn, three rounds, and reports the median of the rounds' medians. The load average was 3.3 at the
  start of the main matrix and 1.4 at its end. Rounds of one cell agree within 0.2 to 1 ns. The same code differs by up
  to 1 ns between binaries with other variants beside it, so the report claims no difference under 1 ns.
- **Correctness.** The checksum of every variant agrees with today's. `get_str` hashes with `Str`'s hash and finds
  every key that `put` stored with `String`'s, so the prototype hash returns `Str`'s value at every length tested.

## 2. What the copy costs, and when

### 2.1 By key length

The table above splits the inline lengths where the reads of the hash change. Today's `get(String)` takes 7.6 to 7.7
ns at 3 to 8 bytes and at 16 bytes, and 18.6 to 19.2 ns at 9 to 15 and at 17 to 22 bytes. By address, every range
takes 5.7 to 6.7 ns. So there are two costs:

- **The copy:** about 1.6 to 1.9 ns, at every length, by the rows without a stall.
- **The stall:** a further 11 to 13 ns, at 9 to 15 and 17 to 22 bytes only.

Heap strings of 29 to 40 bytes take 12.85 ns by value, 12.20 ns by address and 11.12 ns through `get_str`. Their
bytes are in the heap block, not in the copy, so only the copy's own cost remains.

### 2.2 Why

The x86-64 System V ABI passes a struct over 16 bytes in memory. After inlining, clang still needs the parameter in
memory, because its address reaches calls it does not inline: `bcmp` from `Str::equals`, and `_fold_long` for keys
over 16 bytes. So it copies the argument into a stack slot with two 16-byte stores:

```text
movups xmm0, [rcx+rax]          ; q[i], bytes 0 to 15
movups xmm1, [rcx+rax+0x10]     ; bytes 16 to 31
movaps [rsp], xmm0
movaps [rsp+0x10], xmm1
...
lea    rdi, [rsp+0x8]           ; the inline bytes, p
mov    rdx, [rdi]               ; Str's hash: p[0..8), inside the first store
mov    rdi, [rdi+rcx-0x8]       ; p[len-8..len): spans both stores when len is 9 to 15
```

A load that takes bytes from two stores that have not reached the cache cannot be forwarded. It waits until both
stores have written the cache. The load is at the head of the lookup's dependent chain: hash, group, tag match,
compare. So the wait adds about 60 cycles to every lookup. For 17 to 22 bytes, `_fold_long` reads `p[len-16..len-8)`,
which spans the same boundary. At 16 bytes and at 8 or fewer, every read lies inside one store, and only the copy
costs.

The other reads do not stall measurably. `bcmp` reads the copy too, but later, when the stores have usually reached
the cache. Changing only the equality to aligned words left 16.83 ns of the 18.94 at 9 to 15 bytes, while changing only
the hash removed the stall (4.5).

### 2.3 What does not change it

9 to 15 bytes and mixed 3 to 14, in ns. The `-O2` and LTO rows and the `-march=native` by-value cells are medians of the matrix of section 1. The others are single runs of 15.

| Build | 9 to 15, by value | 9 to 15, by address | 3 to 14, by value | 3 to 14, by address |
| --- | --- | --- | --- | --- |
| `-O2` | 18.64 | 5.74 | 12.91 | 6.00 |
| `-O2 -flto=auto` (the release profile) | 18.93 | 5.85 | 13.17 | 6.02 |
| `-O3` | 19.08 | 5.59 | 13.84 | 5.41 |
| `-O2 -march=native` | 7.59 | 5.72 | 7.98 | 5.62 |

- **`inline` and `[[inline]]`:** `get` is already inlined into the loop; the disassembly has no call of it. Forcing it
  changes nothing.
- **LTO and `-O3`:** neither drops the copy. As far as this study found, LLVM's MemCpyOpt forwards a `memcpy`'s
  source only to a call argument marked `noalias readonly nocapture`, as Rust's PR 103172 relies on, and not to the
  loads of an inlined body.
- **`restrict`** on the by-address parameter: 5.75 ns with it, 5.91 without, within noise. Section 3 leaves it out.
- **`-march=native`:** with AVX the copy is one 32-byte store, which contains every 8-byte read, so the stall goes.
  The copy's 1.6 to 2 ns stays. Cove cannot assume AVX: its target is baseline x86-64.

### 2.4 Other std structs

- **`Str` and `Slice`, 16 bytes:** passed in two registers. In `get_str`, the address `&key` that `find` takes is
  never stored after inlining, and `bcmp` receives `key.data`. clang keeps the view in registers: `get_str` is the
  fastest row.
- **`Error`, 8 bytes:** one register.
- **`List<T>`, 32 bytes:** its methods take `self` by pointer. A function that takes a `List` by value and reads its
  fields gets no copy (next item).
- **A 32-byte struct read by its fields:** `key4.cove` keys a map by `struct Key4 { uint64_t a, b, c, d; }`, whose hash
  and `==` read the four fields. The loop of `Map<Key4, uint32_t>::get` has no store of the key: clang split the
  parameter into registers. By-value struct parameters are free wherever no pointer into them reaches an out-of-line
  call.
- **`List<T>::push(T x)`, `Map::put(K key, V value)`:** the copy is a whole-struct store into the slot, with 16-byte
  aligned loads that forward. `put` stalls only through the hash of `key`, as `get` does.

### 2.5 A `String` made just before the call

When the `String` is built by `String::from` in the loop, `get(s)` takes 31.65 ns today, 26.03 ns by address and
24.10 ns with the hash change, against 25.05 ns for `get_str` (3 to 14 bytes). `String::from` dominates these rows.
The hash change does not make this case worse, though it moves the pattern of reads.

## 3. The by-address lowering

### 3.1 What it would emit

The copy of `Map<String, uint32_t>::get` today and by address:

```c
// today
static inline const unsigned int *std__map__Map__get__std__string__String__unsigned_int(
    const struct std__map__Map__std__string__String__unsigned_int *self, struct std__string__String key) {
    size_t i = std__map___Table__find__…(&self->_table, &key, std__string__String__std__hash__Hash__hash__inline__(&key, 0), …);
    …
}
// call: std__map__Map__get__std__string__String__unsigned_int(m, q[i])

// by address
static inline const unsigned int *std__map__Map__get__std__string__String__unsigned_int(
    const struct std__map__Map__std__string__String__unsigned_int *self, const struct std__string__String *key__p) {
    size_t i = std__map___Table__find__…(&self->_table, key__p, std__string__String__std__hash__Hash__hash__inline__(key__p, 0), …);
    …
}
// call: std__map__Map__get__std__string__String__unsigned_int(m, &q[i])
```

Every use of `key` in the body prints as `(*key__p)`, and `&key` as `key__p`. An argument that is not an lvalue
qualified at most `const` is passed as `(const struct T[1]){ x }`, as a method's temporary receiver already is (spec
3.4). That is a copy, as today, so it gains nothing and loses nothing.

### 3.2 When it keeps the program's behaviour

A by-value parameter is an object of its own. Passing the caller's object instead keeps behaviour only when no
difference between the two can be observed while the call runs. Each way to observe it needs a condition.

1. **The callee writes the parameter.** `key = …`, `key.x++`, a method that is not `const` called on `key`, or a write
   through a pointer derived from `&key`. By value, the caller's object is unchanged.
2. **Something else writes the caller's object during the call.** This is the case that sank Zig's optimization.
   Examples in std:
    - `l.push(l[0])` grows the list, frees the old block, then stores `x` from it.
    - `m.put(*m.get(a), v)` in a `Map<String, String>`, whose key is a stored value: a rehash moves it before the key
      is copied into its slot.
    - A `Map<double, V>` looked up with a stored NaN key misses, so `insert` rehashes and the key moves.

   By value, each of these is correct. By address, each reads freed memory. C++ requires `vector::insert(pos, v[2])` to
   work for the same reason (LWG issue 526).
3. **The callee sees the address.** By value, `&key` differs from the address of every other live object. A callee
   that compares `&key`, or a pointer derived from it, with another pointer by `==` or `!=` could find them equal by
   address. So could one that converts the pointer to an integer.
4. **Another thread.** A callee that releases a lock or makes another release operation lets another thread write the
   original after the copy but before the reads. By value, that is no data race; by address, it is one.
5. **The order of arguments.** By value, C reads the argument while it evaluates the arguments. By address, the read
   comes after all of them. Another argument that writes the object, as in `f(k, k.append("x"))`, could then change
   what the callee reads.
6. **`volatile`, `atomic` and packed arguments.** A `volatile` object is read once by value and field by field by
   address. An `atomic` struct must be read whole. A member of a `[[gnu::packed]]` struct may be misaligned for
   `const T *`.
7. **The function's type.** `&f`, a C caller and an `[[export]]` name expect the by-value C signature.

Recursion changes nothing: a by-address parameter passed on to the same function is the same object, and conditions 1
and 2 cover writes.

### 3.3 How Cove could decide each condition exactly

Cove never guesses, so each condition must be decided from facts Cove has, failing towards the copy.

- **Conditions 1 to 4 together:** the copy is *read-only and address-blind*. In the copy and in every function it
  calls, with the copy's type arguments, all of these hold:
    - Every write is to a local of the function, or to a member or element of one, never through `*`, `->` or `[]`
      on a pointer. The parameter itself is not written. A method that is not `const`, called on the parameter, is a
      write.
    - No `==` or `!=` compares two pointers, unless one is a null constant. No pointer converts to an integer type.
    - No atomic operation, fence or `volatile` access.
    - Every call is a direct call of a Cove function with the same property, decided over the call graph's cycles
      together, or a call through an `inline` parameter that names one. It can also be a call of a C function on a
      fixed list whose result the C standard defines from the bytes: `memcmp`, `memchr`, `strlen`, `strcmp`,
      `strncmp`, and `memcpy` and `memset` into a local. A call through any other pointer, an unknown C function, a
      function-like macro, or a mocked function in a test build fails the test.

    This is stricter than C's `pure`, which allows a function to compare addresses. It is the "pure function" test that
    Zig's plan describes. For `Map<String, V>::get` it holds: `find`, `_same<String>`, `String::equals`,
    `Str::equals`, `memcmp`, `String::hash`, `Str::hash`, `_fold_long` and `_read64` read only and compare no
    pointers. For `Map<K, V>::get` with a `K` whose `==` logs through `fprintf`, it fails, and that copy keeps the
    by-value parameter.
- **Condition 5:** a copy unless every other argument and the receiver are free of assignments, `++`, `--` and calls
  that fail the test above.
- **Condition 6:** a copy when the argument's type is `volatile` or `atomic`, or when it is a member of a packed
  struct.
- **Condition 7:** only copies change. Spec 7.5 already keeps the original function, with its by-value signature, in
  the module's `.c` for `&f` and C callers. A generic function's shared copy is also what `&max<int>` names. So a
  module that takes the address of a generic copy keeps that copy by value, or Cove emits a by-value wrapper beside it.
  A mock's hook is cast to `typeof(<copy name>)` (`hook_prologue` in `src/backend/mocks.cpp`). It would need the
  declared by-value type, and the prologue would forward `*key__p`. The fake then gets a copy made at entry, which
  nothing can tell from one made at the call.

### 3.4 Which stages hold the facts

- **The checker** (stage 4) types every expression. It knows the writes: `written_operand` in `src/parse/ast.cpp`, and
  a receiver passed by address. It also knows pointer comparisons, conversions, the qualifiers of an argument and
  which functions are named as values.
- **The backend** (stage 5) knows which function each call reaches in each copy: `Instances::bound_callee` for bound
  methods and operators, and the inline-parameter copies (`__fn__`). The read-only test depends on the type arguments,
  so it runs per copy, here.
- **The C reader** (stage 6) knows each C callee's declaration. The list of byte-reading C functions would be a table
  in the compiler, as the builtins' hover text is.
- **The checker's mock records** (`Program::mocks`) say which functions a test build replaces.
- **The editor index** (stage 9) would show the decision. "Accurate information first" requires Cove to say why a
  parameter is copied, since a debug counter in some `K`'s `==` would silently bring the copy back.

### 3.5 Its cost in compiler code

An estimate, by part:

| Part | Lines of `src/` |
| --- | --- |
| The read-only and address-blind test per copy, over every expression kind, with the call graph's cycles | 250 to 350 |
| The table of C functions | 30 |
| Printing: the copy's head, the parameter's uses, the call's `&arg` or array copy | 60 to 100 |
| Generic copies whose address is taken, and the mock hook | 50 to 70 |
| The fact in the index and hover, with its reason | 60 to 100 |
| **Total** | **about 500 to 700** |

Spec 7.5, the rationale, `ARCHITECTURE.md`, an ssot area and tests for each condition come on top. Every later
feature that adds an expression kind must also teach the test. The formatter, at 787 lines, is the largest size the
user has accepted so far.

## 4. Alternatives without a new language rule

Measured with the same program.

### 4.1 The copy as 8-byte stores

A caller that copies through four 8-byte stores, which inline assembly keeps clang from merging, takes 19.19 ns at 9
to 15 bytes, against 18.54. A load that spans two 8-byte stores fails to forward as well. A `memcpy` emitted by Cove
compiles to the same two 16-byte stores. **No gain.**

### 4.2 `get` reading the key through its `Str` view

A `get` that keeps its by-value parameter and calls `get_str(self, key.as_str())` takes 18.92 ns at 9 to 15 bytes. The
view of an inline string points into the copy, so the hash reads the copy as before. **No gain.** The same holds for
any lookup that receives the key by value.

### 4.3 `[[inline]]` or `gnu::always_inline`

`get` is already inlined (2.3). **No gain.**

### 4.4 Another `String` layout

The copy's two stores meet at struct offset 16 in any layout. Today the inline bytes start at offset 8, so the hash's
last read crosses offset 16 at 9 to 15 bytes and at 17 to 22. With the inline bytes at offset 0 and the allocator
word last, it would cross only at 17 to 22. That changes the code of every `String` function and the layout the
[String performance](string-performance.md) report settled, and it was not measured. **Not pursued.**

### 4.5 `String`'s hash reading aligned words

`String`'s `hash::Hash` impl calls `self.as_str().hash(seed)` today. The prototype keeps that for a heap string. For an
inline one, it loads the inline bytes as the struct's words at offsets 8, 16 and 24. It rebuilds the reads of `Str`'s
hash from them with shifts:

- 8 to 16 bytes: `a` is the first word; `b`, the last 8 bytes, is `w0 >> 8(len-8) | w1 << 8(16-len)`.
- 4 to 7 bytes and 1 to 3 bytes: the same reads, from the first word.
- 17 to 22 bytes: the two lanes of `_fold_long`'s last step, from three words.

Each word lies inside one 16-byte store of a copy, so it forwards. The value is `Str`'s, bit for bit: `get_str` found
every key in every range. Results, from the main table:

- 9 to 15 bytes: `get(String)` from 18.64 to 7.25 ns, `put` from 20.08 to 10.31 ns.
- 17 to 22 bytes: `get` from 19.21 to 7.77 ns, `put` from 20.90 to 10.82 ns.
- 3 to 8 and 16 bytes: unchanged within noise, 7.70 and 7.66 ns, and 7.59 and 7.54 ns.
- `get_str` and `Map<Str, V>` do not use it and are unchanged.

It helps every function that takes a `String` by value and hashes it: `get`, `get_mut`, `insert`, `put`, `remove`,
`Set::contains` and `Set::insert`, and a user's own. It leaves the copy's 1.6 to 2 ns. It costs about 45 code lines in
`hash.cove` and `string.cove` (`hash-words.patch`), and assumes a little-endian target, as `String::compare` already
does. A finished version needs a test that a `String`'s hash equals its view's at every length from 0 to 40, with
several seeds.

### 4.6 `String`'s `==` by aligned words

Equality by masked words for two inline strings, `we` in the scratchpad, does not remove the stall (16.83 ns at 9 to
15 bytes). Without the stall it is 1.4 ns slower than `memcmp`: 7.53 against 6.12 ns at 3 to 8 bytes, by address.
**Not worth it.**

### 4.7 Wider instructions

A build for x86-64-v3 or native copies the `String` with one AVX store, and the stall goes (2.3). That is the user's
choice of `cflags`, not Cove's.

## 5. Other languages

- **C++** passes by `const T&` where the author writes it. Aliasing is the author's problem: a callee whose object
  changes through another path sees the change. The standard library must still work when the argument aliases the
  container, as for `v.insert(v.begin(), v[2])`. LWG issue 526 closed as not a defect on the grounds that the standard
  "doesn't give permission for it not to work".
- **Rust** passes a by-value argument larger than two registers indirectly: the caller makes a copy and passes its
  address. For a move of a local, the original can be passed instead, which ownership makes safe. Since PR 103172, `rustc` deduces
  `readonly` for an indirect parameter that the body never mutates. LLVM's MemCpyOpt could then drop the caller's
  copy, if it knew the pointer is `readonly nocapture noalias`. The PR itself says "No large benefits should be
  expected from this optimization *now*". LLVM's `byval` attribute implies "a hidden copy of the pointee is made
  between the caller and the callee". Its `noalias` holds "only for memory locations that are *modified*".
- **Zig** had the parameter reference optimization: the compiler could pass any parameter by reference, because
  parameters are immutable. Issue 5973 (2020) showed `inner(&state, state.thing)` reading a changed value after a
  write through the pointer. Later reports added `g(s, &s)` and aliasing through a global. In September 2024 the core
  team decided that "PRO in its current form will cease to exist". The optimizer would instead notice pure functions
  and promote their parameters. In April 2026 the issue closed with: "The pass-by-reference footguns no longer exist
  since PRO was removed in the 0.16.0 release cycle". Writers then expected more explicit `*const T` parameters where
  `T` used to be enough.
- **Swift** borrows parameters by default (SE-0377). The law of exclusivity (SE-0176) forbids a write that overlaps a
  read access. Even so, the compiler "defaults to copying when it is theoretically possible to borrow", to stay within
  that law. It adds a defensive copy when the caller cannot tell whether the callee reaches a global.
- **Carbon** binds input parameters as values. The type chooses their representation: a copy, or a pointer much like
  C++'s `const &`. "any mutation to the object or its storage ends the lifetime of the value binding, and makes any
  use of the value expression an error" — erroneous, not undefined. The design marks this rule experimental.

Every language that passes by reference silently either has a type system that rules out the aliasing write (Rust,
Swift) or makes the write an error (Carbon). Zig had neither, and dropped the optimization. Cove has neither, so it
would need the full proof of section 3.3.

## 6. Recommendation

1. **Change `String`'s hash to read an inline string by aligned words** (4.5), with a test that it equals its view's
   hash at every length. No language rule, no compiler change. The developer sees only a faster `get(name)`, `put` and
   `insert`. The `String` impl's **Cost:** paragraph in `hash.cove` gains the inline path. `docs/std/map.md` replaces
   "made a lookup take 14.6 ns against 7.6" with the remaining copy cost, and keeps pointing to `get_str`.
2. **Do not add the by-address rule now.** After step 1 it would gain 1.2 to 1.35 times on short `String` lookups,
   from 7.25 to 7.97 ns down to 5.74 to 6.70 ns, and 1.05 times on heap strings. That is too little for 500 to 700
   lines and a test that every new expression must keep exact. It would not reach `put`, `insert`, `remove` or `push`,
   which write.
3. **If it is wanted later,** this is its rule, for spec 7.5:

    > **Struct parameters of copies.** In an inline, always-inline or generic copy, a parameter of struct or union type
    > is passed as `const T *` when the copy is read-only and address-blind (section 3.3). Each call passes the address
    > of an argument that is an lvalue qualified at most `const`, not `volatile`, not `atomic` and not a member of a
    > packed struct, and whose call's other arguments and receiver write nothing. Any other argument is passed as
    > `(const T[1]){ x }`. The original function, `&f` and C callers keep the parameter by value. The program behaves
    > as if every parameter were a copy. `cove check --index` and hover say, for each such parameter, whether it is
    > passed by address, and which call or write keeps it a copy.

    Its effect on `m.get(name)` with a short `String`: 5.7 to 6.7 ns, against 7.25 to 7.97 ns with step 1 alone and
    12.91 ns today.

## 7. Questions for the user

1. Take the `String` hash change (4.5) as a small plan, with no compiler change?
2. Park option 3, or keep it as a known gap for the compiler port, to be measured on a real program first? The port is
   deferred until tiers 2 and 3 are complete.
3. If option 3 is taken one day, should the index and hover report each parameter's passing (3.4), or only a warning
   where a parameter the developer expects by address is copied? The second needs a way to say what the developer
   expects, which is syntax.

## 8. Not measured

- CPUs other than this Zen 4. A load that spans two stores fails to forward on every recent x86 core, but the penalty
  differs, and Arm cores were not tried.
- gcc, which Cove no longer uses.
- A real program. Every row is a loop around lookups with nothing else in it.
- Ordered maps keyed by `String`. `String::compare` converts pointers to `uintptr_t`, so it would fail the
  address-blind test of 3.3 as written, and its 8-byte reads of the copy may stall as the hash's do.
- `Set<String>` and `remove` by value: they hash the same way as `get` and `put`, so the same costs are expected.
- The finished hash change with its test and doc comments, and its line count beyond the prototype's.

## Sources

- [ziglang/zig#5973, "eliminate hidden pass-by-reference footguns"](https://github.com/ziglang/zig/issues/5973)
- [Ziggit: plan to address the parameter reference optimization aliasing issue](https://ziggit.dev/t/plan-to-address-attack-of-the-killer-features-parameter-reference-optimization-aliasing-issue-just-dropped/6199)
- [rust-lang/rust#103172, deduce `readonly` for indirect parameters](https://github.com/rust-lang/rust/pull/103172)
- [rustc `deduce_param_attrs.rs`](https://doc.rust-lang.org/nightly/nightly-rustc/src/rustc_mir_transform/deduce_param_attrs.rs.html)
- [LLVM Language Reference: parameter attributes](https://llvm.org/docs/LangRef.html#parameter-attributes)
- [LWG issue 526](https://cplusplus.github.io/LWG/issue526)
- [SE-0377, parameter ownership modifiers](https://github.com/apple/swift-evolution/blob/main/proposals/0377-parameter-ownership-modifiers.md)
- [SE-0176, enforce exclusive access to memory](https://github.com/apple/swift-evolution/blob/main/proposals/0176-enforce-exclusive-access-to-memory.md)
- [Carbon: values, variables, and pointers](https://docs.carbon-lang.dev/docs/design/values.html)
- [Carbon proposal 2006, values, variables, pointers, and references](https://docs.carbon-lang.dev/proposals/p2006.html)
