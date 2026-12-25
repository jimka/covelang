# One lowering of types

Date: 2026-12-25. Scope: whether one lowering of types can serve impl heads, type-parameter defaults, `T::f` and the
checker, and whether it is worth building. It covers `src/` at 973a9e41, and follows section 3.5 of
[compiler-simplification.md](compiler-simplification.md). No source file was changed and no design was tried. The
probes ran on the release build. Line counts are estimates from reading.

## Summary

- **The disagreement is worse than recorded.** Four small programs compile without a message and call the wrong
  function (section 3). They need no `typeof`.
- **The common case fails too.** With `typedef list::List<int (*)(int)> Hooks;`, `Hooks::make()` is an error, while
  `list::List<int (*)(int)>::make()` works.
- **Most of this is an ordering mistake inside name resolution.** `T::f` reads its types before, or after, their names
  are bound. No checker is needed to fix that.
- **One lowering for everything is possible.** It would remove about 270 lines and add about 175, not the 350 and 125
  that section 3.5 estimated. Much of `lookup.cpp` is messages, which must stay.
- **Recommendation: design B.** Fix `T::f` in name resolution, and merge the two ways `lookup.cpp` itself follows a
  typedef. Leave the checker's lowering alone.

## 1. Who calls the early lowering

The stages run in this order (`src/main.cpp:737-790`):

1. collection, which ends with defaults and then impls (`src/sema/collect.cpp:836-862`);
2. file-scope expressions, which are parsed here, as pass 1 skips them (`parse_or_defer`, `src/parse/parser.cpp:507`);
3. function bodies;
4. name resolution;
5. a question to libclang about unknown names;
6. the checker.

| Caller | Stage | Needs | Why it cannot wait |
| --- | --- | --- | --- |
| `lower_type_defaults`, `collect.cpp:790` | Collection | Each default's type | An impl head may take a default |
| `resolve_impl_struct` and `generic_impl_type`, `collect_impls.cpp:146-326` | Collection | The head's type: its symbol, and its C name | The impl table is keyed by it, and resolution of `T::f` and `Self` reads that table |
| `qualifier_type`, `resolve.cpp:1180` | Resolution | The type of the typedef before `::` | Resolution binds `T::f` to a function |
| `instance_type`, `resolve.cpp:1225` | Resolution | The arguments in `Box<int>::f` | The same |
| `struct_behind`, `resolve.cpp:233`, `:700`, `:1127`, `:1189` | Resolution | The struct a typedef names | The same |
| `is_callable_variable`, `lookup.cpp:548`; `fill_type_defaults`, `check_type.cpp:200`; the index, `index.cpp:1382` | Later | A callable type, defaults already read, a typedef's type | They could use the checker's |

Two facts follow:

- **`lookup.cpp` holds two readings of a typedef.** `chain_end` (`:71`) follows plain names to a struct. `head_type`
  (`:212`) builds a type. `resolve_impl_struct` uses both on one head (`collect_impls.cpp:262`, `:273`, `:298`, `:308`).
- **At collection, a `typeof` is empty.** Its operand is parsed in stage 2 (`parse_decl.cpp:1484`). No lowering could
  read `impl Q` with `typedef typeof(P) Q;` in the present order.

## 2. An order in which one lowering serves

1. Collect names and bind imports, in every module.
2. Parse the file-scope expressions.
3. Bind the names in typedefs, struct bodies, defaults and impl heads, in every module.
4. Lower defaults, then impl heads. Collect the impls.
5. Parse the function bodies.
6. Resolve the rest, skipping what step 3 bound. Check.

Step 4 must come before step 5. The parser asks whether a C name is declared, and an impl function's `[[export]]` name
counts (`exported_c_symbol`, `lookup.cpp:475`). The same question asked in step 2 would lose those names.

| Case | Does the order work? |
| --- | --- |
| Import cycles | Yes. Step 3 needs only names, which step 1 completes for every module. Lowering then follows symbols on demand. A cycle of types is found by the set of typedefs and defaults being read, as today |
| Generic impls, `impl<T> S<T>` | Yes. The head is matched by its names, not lowered (`collect_impls.cpp:152-158`) |
| Families, `impl<T: ops::Float> T<3>` | Yes. `family_head` reads the syntax before any lowering (`:79`) |
| Built-in, pointer and vector types | Yes. Both lowerings share `vector_type` and `matrix_type` |
| C types | Yes, if the lowering reads what binding found (`NamePath::c_decl`). It must still refuse an undeclared tag, where the checker's `lower_tag` makes one (`check_type.cpp:487`) |
| Wildcard imports | Yes. `bind_imports` settles them, ambiguous names included, in step 1 |
| Target files | Nothing to do. A target file is the whole module (spec 2.7) |
| `typeof(type)` | Yes, after step 2 |
| `typeof(expression)` | Partly, below |

**`typeof(expression)`.** `typeof(((P *)0)->y)` needs the fields of `P`, so step 3 must bind struct bodies.
`typeof(N)` needs the type of the constant `N`. An operator on a struct needs the impl table, which is not yet filled.
That last case is an error already: a type definition cannot name a function (`src/backend/emit_c.cpp:556`), but the
message would change. A head or default through `typeof(expression)` would run the checker before most names are bound.

**Binding twice is not harmless.** `bind_c_name` (`resolve.cpp:741`) removes `m::` from the path, warns and records
findings. Each path must be bound exactly once. Errors print in the order they are found, so expected outputs may move.

## 3. Where the two disagree today

### Silent wrong results

Each program passes `cove check`. Declarations of `Box` and of the trait are left out.

**A block's typedef in type arguments.** This prints `3 1`. The object has 1 byte, but the function is that of
`Box<long>`:

```cove
typedef long L;
impl Box<long> { static int only() { return 3; } }
impl Box<char> { static int only() { return 5; } }
int main() { typedef char L; Box<L> b = { .v = 1 }; io::printf("%d %zu\n", Box<L>::only(), sizeof(b)); return 0; }
```

**A type parameter in type arguments.** `h<int>()` returns 2, the answer for the struct, not 1:

```cove
struct T { int x; }
impl Tag for Box<int> { static int tag() { return 1; } }
impl Tag for Box<struct T> { static int tag() { return 2; } }
int h<T>() { return Box<T>::tag(); }
```

In both, `resolve_impl_path` reads the arguments before `resolve_type_args` binds them (`resolve.cpp:1047`, `:1664`),
so a name means the file's.

**A block's typedef before `::`.** This returns 1, the function of `long`. `resolve_impl_path` never looks among the
locals (`:1109`):

```cove
typedef long B;
impl long { static int f() { return 1; } }
impl char { static int f() { return 2; } }
int main() { typedef char B; B b = 1; return B::f() + 0 * b; }
```

**A C typedef through a module.** Module `m` exports a header with `typedef int cnum;`. This returns 42: `x` has the 4
bytes of an `int`, but `X::f()` is that of `long`:

```cove
import m;
typedef long cnum;
typedef m::cnum X;
impl int { static int f() { return 1; } }
impl long { static int f() { return 2; } }
int main() { X x = 1; return X::f() + 10 * (int)sizeof(x); }
```

With the typedef moved below `main`, it returns 41, which is right. Binding `X` removed `m::`, and the early lowering
then reads `cnum` as the file's own name. `typedef Box<m::cnum> X;` goes wrong in the same way.

### Errors on valid code

In all but the last two rows, using a value of the type works and only `::` fails. `Box` has the impls the row needs.

| Written | Result |
| --- | --- |
| `typedef Box<int (*)(int)> BF;` then `BF::any()` | `'BF' has no static function named 'any'`; `Box<int (*)(int)>::any()` works |
| The same with `typedef int (*Cb)(int); typedef Box<Cb> …`, or `Box<bitint(24)>` | The same |
| `typedef typeof(P) Q;` then `Q::make()` | `'Q' has no static function named 'make'` |
| `typedef typeof(((P *)0)->y) Y;` then `Y::f()` | The same error |
| `typedef atomic(int) A;` then `A::f()` | The same error; `typedef atomic int A;` works |
| `#define MYINT int` in a header, `typedef MYINT M;` then `M::f()` | The same error |
| `Box<typeof(int)>::only()`, `Box<MYINT>::only()` | `'Box' has no static function named 'only'`, for an impl on `Box<int>` |
| `typedef int L;` in a block, then `Box<L>::only()` | The same error |
| `typedef Box<int> B;` in a block, then `B::only()` | `'B' in 'B::only' is not a struct, trait or module` |
| `typedef typeof(P) Q; impl Q { … }` | `'Q' is not a struct; impl blocks attach functions to structs (spec 3)` |
| `impl MYINT { … }` | `unknown struct 'MYINT' in impl` |

Two more follow from these. `cove query impls Q` answers `(none)`, where a plain typedef lists the impls. And
`typedef Box<Pt> B; B::any()`, with `Pt` a struct without a tag, says that `any` is missing. The true error is that
`Pt` cannot be a type argument (spec 8.3).

### Differences the spec asks for

A default or a head on one instance refuses `typeof`, function pointers, `bitint` and undeclared tags (spec 8.2, 8.6).
These have exact messages and are not bugs.

### Which of these people will write

- **Likely:** a typedef of an instance over a function pointer, as a list of callbacks.
- **Plausible:** a block's typedef as a type argument, and a macro from a C header as a type name.
- **Rare:** the silent cases. Each needs one name with two meanings. They matter because nothing reports them.
- **Rare:** `typeof` in a typedef. `lib/` and `tests/run` have none.

## 4. Designs

### A. Remove the disagreements

All in resolution and `lookup.cpp`:

1. `resolve_names` first binds the file-scope typedefs of every module, and later skips them.
2. `resolve_impl_path` and `record_unfinished_head` bind the arguments before `::` before they read them.
3. The early lowering uses what binding found: a C name, a block's typedef, a type parameter.
4. The name before `::` may be a block's typedef. A module still wins (spec 2.5).
5. For `T::f` only, `head_type` also reads `typeof(type)`, `atomic(T)`, function pointers, `bitint` and macros. Heads
   and defaults keep refusing what the spec refuses.
6. `typeof(expression)` before `::`, directly or in a typedef, gets an error that names this cause. So does any `typeof`
   in an impl head.

- **Lines:** −15, +95.
- **Risk:** low. Some errors in typedefs print earlier.
- **Left over:** `Y::f()` stays an error, now an exact one. `impl Q` and `impl MYINT` stay errors.

### B. A, and one reading of a typedef in `lookup.cpp`

`struct_behind` and `c_struct_behind` ask `head_type` for the type and look at its tag. `plain_base`,
`typedef_target`, `chain_end` and three branches of `resolve_impl_struct` go.

- **Lines:** −105, +125, both with A's.
- **Risk:** low to medium. `impl C` with `typedef const P C;` must stay an error. `struct_behind` of an instance's
  typedef gives the generic today, and callers must be read for that.
- **Left over:** as A. The checker keeps its own lowering.

### C. One lowering for all stages

The order of section 2. The checker is made before impls are collected, and its `lower_type` reads defaults, heads and
typedefs before `::`. The early lowering goes.

- **Lines:** −270, +175. About 150 of the lines in `lookup.cpp:139-331` track cycles and word causes, and most stay.
- **Gains over B:** `Y::f()` and `impl Q` work. Heads and defaults could take every usable type argument, if the spec
  is changed to say so.
- **Risk:** high. Resolution splits in two. The checker runs while most names are unbound. A name that nothing declares
  must be judged before libclang is asked about it (`lower_named`, `check_type.cpp:189`).

### Messages that must stay

The user decisions of 2026-12-18 are in `.agents/ssot/generics.md`, lines 15 and 17. Every design keeps these:

- an undeclared name, by name;
- a default that failed, named by the default that takes it;
- a cycle through defaults and typedefs, reported at each default on it, with the others named;
- `Self` in a default;
- an undeclared tag in a default or a head, which is an error there but allowed in a type argument at a use.

A and B do not touch the code for them. C must rebuild the first and last in the checker, whose lowering returns
"unknown" without a cause. `tests/diagnostics/type_parameter_defaults_lowering` and `generic_impls` cover them.

### Gap entries

No design closes an entry in `.agents/ssot/`: none of these disagreements is recorded there. A and B would need one new
entry, for `typeof(expression)` before `::` and `typeof` in heads. C would need one for heads whose type depends on an
impl.

### The checker's context (section 3.1 there)

- **A and B** do not need it and do not conflict with it.
- **C** needs it for `typeof(expression)`, which must be typed in the typedef's own context. For types without
  expressions only `_module` matters, so there it only helps.
- Asking libclang about a name when it is needed (section 3.4 there) would also help C.

## 5. Against doing anything

- The silent cases need a name that hides another. No real program is known to have met one.
- The callback case has a workaround: write the type out.
- Two lowerings are partly right: heads and defaults take fewer types than other places, by decision.
- B adds about as many lines as it removes. The code becomes more correct, not smaller.

This is a fair case against C. It fails against A: a call must not silently reach another type's function, and spec 3.4
as written accepts `BF::any()`.

## 6. Recommendation

Build B, as two commits: A first, since it fixes the wrong results, then the merge inside `lookup.cpp`. It can start
now, before the checker's context is restructured. Do not build C. Its only gains over B are `typeof(expression)`
before `::` and `typeof` in heads, both rare, and it carries the highest risk of the work planned. Take C up again only
if heads and defaults are to accept every type.

Questions for the user:

1. Should a block-scope typedef work before `::`, as `B::only()`? Spec 3.4 says "a typedef" without a limit. The study
   assumes yes; the alternative is an error that says so.
2. May `typeof` in an impl head, and `typeof(expression)` before `::`, stay errors with an exact message?
3. Should `impl MYINT`, with a header's macro that names a type, work? It would take about 10 more lines. A message
   that says it is a macro costs about the same.
