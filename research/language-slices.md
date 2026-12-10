# Language-level slices: prior art and a Cove form

Date: 2026-12-09. Scope: whether Cove should give slices language support beyond the library type `Slice<T>` of
`std::slice` (plan `std-slices`, built on `feature/std-slices`, not merged), and in what form. Section 1 states what
the library type gives and where it is clumsy. Section 2 surveys how other languages and C proposals do slices.
Section 3 reports what Cove and clang 20 do today with the candidate forms, probed with the branch's debug compiler.
Section 4 measures what a bounds check costs. Section 5 goes through the design questions one by one. Section 6 sets
out the recommended form and its lowering, section 7 its cost, section 8 what it cannot fix, and section 9 the
questions for the user. The probe files were in the session's scratchpad and were not kept; the code they ran is
quoted.

## Summary

- **The library type is sound; three things around it are clumsy.** `Slice<T>` is a pointer and a length in two
  registers, and nothing in this report changes its layout or its methods. The clumsy parts are making one from an
  array (`(Slice<const int>){ primes, sizeof primes / sizeof primes[0] }`), reading an element (`*s.at(i)`, or the
  unchecked `s.data[i]`) and passing a writable slice where a read-only one is wanted (`s.as_const()`). The branch's
  tests and documents build 12 slices by brace list, call `as_const()` 8 times and write `*….at(i)` 26 times,
  `List`'s `at` included.
- **Prior art agrees on three points.** Every language with built-in slices (Go, Rust, Zig, D, Odin, C3) turns an
  array into a slice without spelling its length, reads an element with `[]`, and checks the index at least in debug
  builds. They disagree on the type's spelling and on `:` against `..` for sub-slices.
- **Recommendation: keep `Slice<T>` as the type, and make it a language item, as `Str` is for string literals
  (spec 7.7).** Add three rules: an array converts to a `Slice<T>` or `Slice<const T>` where a slice is the target,
  in the places 7.7 lists; a `Slice<T>` converts to a `Slice<const T>` there too; and `s[i]` on a slice is its
  element `i`, checked under the `asserts` profile key, as `at` is. Optionally, a fourth: `x[a:b]` and `x[:]` make a
  slice from an array or a slice.
- **No new type syntax.** `T[]` already means something in C (an incomplete array, and a pointer in a parameter).
  `[]T` breaks C's type-then-declarator reading. Bright's `T a[..]` reads well in a parameter but cannot be a
  function's result. `Slice<T>` already works everywhere a type does.
- **Every proposed form is an error today**, by Cove or by the C compiler, so none changes the meaning of a valid
  program. That is the rule auto-deref follows (spec 4).
- **Bounds checks cost nothing in loops up to `s.len`**, which clang removes or hoists, about 4% in a binary search,
  and about 55% in a data-dependent gather into a large table (section 4). Tying them to `asserts`, on in debug and
  off in release, matches `List::at` and `Slice::at` and costs nothing in release.
- **Cost:** checker and printer work, about 110 code lines in `src/` for the three rules and about 45 more for
  `x[a:b]`, measured against the 55 code lines that literals as `Str` took. No new keyword, so the VS Code grammar is
  unchanged. Documents: a spec section, a rationale section, the tour, `docs/from-c.md`'s C-patterns table and
  `docs/std/slice.md`.

## 1. What `Slice<T>` gives and where it is clumsy

`std::slice` on the branch is one generic struct and three inline methods:

```cove
struct Slice<T> {
    T *data;       // the first element; may be null when len is 0
    size_t len;    // the number of elements at `data`
}

impl<T> Slice<T> {
    inline T *at(size_t i) const;                       // debug assert i < len
    inline Slice<T> slice(size_t start, size_t end) const;
    inline Slice<const T> as_const() const;
}
```

The plan's assembly check showed that a function taking a `Slice<const int>` compiles to the same instructions as
one taking `const int *` and `size_t`. Nothing at run time needs fixing. The friction is in the source:

```cove
long total(Slice<const int> s) {
    long t = 0;

    for (size_t i = 0; i < s.len; i++) {
        t += *s.at(i);                          // or s.data[i], unchecked
    }

    return t;
}

static int primes[] = { 2, 3, 5, 7 };

long a = total((Slice<const int>){ primes, sizeof primes / sizeof primes[0] });
long b = total(squares.as_slice().as_const());  // squares a List<int>
```

- **From an array:** the length is spelled by hand, the way C spells it, which is the mistake slices exist to
  prevent. The plan's footnote on `sort` gives this as the reason `sort::sort` kept its pointer and length: a slice
  parameter would make every caller with a C array write the brace list.
- **Element access:** `*s.at(i)` is the checked form and `s.data[i]` the unchecked one. The checked form is the
  longer one, so the unchecked one gets written.
- **Read-only:** `as_const()` is a two-word copy that the C compiler removes, but it appears at every call that
  passes a writable slice to a reading function. The plan's footnote `no-implicit` notes that an implicit conversion
  needs `Slice` to be a language item, and leaves that to evidence from the compiler port.

std has 57 pointer-and-length parameter pairs in 12 files (`sort`, `mem`, `hash`, `io`, `list`, `map`, `test`, the
CRC-32 files, `simdutf`, `arena`). Those are the APIs that would take a slice if passing one cost nothing to write.

## 2. Prior art

### 2.1 Languages with built-in slices

| Language | Slice type | From an array | Sub-slice | Index check |
| --- | --- | --- | --- | --- |
| Go | `[]T` (pointer, length, capacity) | `a[:]`, explicit | `s[lo:hi]`, `s[lo:hi:max]` | always; provable checks removed; `-gcflags=-B` turns them off |
| Rust | `&[T]`, `&mut [T]` | implicit coercion from `&[T; N]` | `&s[lo..hi]`, `..=` inclusive | always (a panic); `get_unchecked` in `unsafe` |
| Zig | `[]T`, `[]const T`, sentinel `[:0]T` | `&a` (a `*[N]T`) coerces | `s[lo..hi]`; constant bounds on an array give a `*[N]T` | in Debug and ReleaseSafe; off in ReleaseFast and ReleaseSmall; `@setRuntimeSafety` |
| D | `T[]` | implicit from a static array | `a[lo..hi]`, `$` for the length, `a[]` | on by default; `-boundscheck=off` |
| Odin | `[]T` | `a[:]` | `s[lo:hi]` | on by default; `#no_bounds_check`, `-no-bounds-check` |
| C3 | `T[]` | implicit from a fixed array | `a[lo..hi]` with the end **inclusive**; `a[lo:len]` start and length | when its safety checks are on |

Patterns:

- **The type comes with its own syntax** in all six, and in all but D and C3 that syntax puts `[]` before the
  element type. D and C3 write `T[]`, which both could do because neither keeps C's meaning of `int a[]` in a
  parameter.
- **Arrays convert without a length.** Rust, Zig, D and C3 convert implicitly, Go and Odin by `a[:]`.
- **The end of a range is exclusive** everywhere but C3, whose `..` includes its end, unlike Rust's, Zig's and D's
  `..`. Go and Odin spell ranges with `:`, Rust, Zig and D with `..`.
- **Checks follow the build mode** in the C-like languages (Zig, Odin, C3, D's `-release` in `@system` code) and are
  always on in Go and Rust, which remove the ones they can prove.

### 2.2 Library slices

C++20's `std::span<T>` (dynamic extent) is a pointer and a length in a class, with implicit constructors from
arrays and containers, `subspan(offset, count)`, `first(n)` and `last(n)`. Its `operator[]` is unchecked. C++26 adds
`at()`, which throws, and lets a hardened library check `operator[]`. It is the closest model to Cove's
`Slice<T>`: a library type that the language makes convenient through conversions. C++ gets those conversions from
constructor overloading, which Cove does not have (spec 8.1), so in Cove they would be language rules.

### 2.3 C

- **Walter Bright, "C's Biggest Mistake"** (2009) proposes fat pointers for C with `[..]` in a declarator:
  `void foo(char a[..])` takes a pointer and a length, an array converts to it, and `a[i]` checks the index. It
  keeps C's declarator syntax, but a function cannot return one without C's nested declarators, since a C function
  cannot return an array type. D's `T[]` grew out of the same idea.
- **C2y's `_Countof`** (WG14 N3369, renamed by N3469) gives an array's element count as a constant expression.
  clang 21 has it; clang 20, the only C compiler Cove uses, does not (section 3.2).
- **Checked C** (Microsoft Research) wrote bounds as declarations, `_Array_ptr<int> p : count(n)`, checked at run
  time where the compiler cannot prove them.
- **clang's `-fbounds-safety`** (Apple, being upstreamed) and the `counted_by` attribute name a struct field that
  holds a pointer's or a flexible array member's count. The Linux kernel uses `__counted_by` on flexible array
  members. On clang 20 the attribute does nothing for a pointer field (section 3.2).

None of the C proposals has been adopted for pointers. They agree with section 2.1 that the length should travel
with the pointer and that `a[i]` should be checkable.

## 3. Probes

### 3.1 Cove today

The branch's debug compiler (`.worktrees/std-slices/build/debug_checked/cove`), `cove emit`, then `cove build` where
emit succeeded:

| Source | Result |
| --- | --- |
| `int f(Slice<int> s) { return s[1]; }` | Cove accepts it; clang: `subscripted value is not an array, pointer, or vector` |
| `int g(Slice<const int> s);` … `g(a)` with `static int a[3]` | Cove accepts it; clang: `passing 'int[3]' to parameter of incompatible type 'struct std__slice__Slice__const_int'` |
| `return a[1:3];` | Cove: `expected ']' to close the subscript, found ':'` |
| `return a[1..3];` | Cove: `'1..3' is not a floating constant Cove reads: …` |
| `g((Slice<const int>){ a, sizeof a / sizeof a[0] })` | builds |
| `Slice<int[4]> rows;` | Cove: `'int[]' cannot be a type argument: an array type cannot be copied (spec 8.3)` |
| `int g(int a[4]) { return (int)sizeof a; }` | builds: `a` is a pointer, as C adjusts it |

Every form the recommendation gives a meaning to is an error now, so no valid program changes meaning. Today the
first two errors come from the C compiler and name the generated C (`pass_m__g`, `struct std__slice__Slice__const_int`).
Under the recommendation they become valid code, or Cove's own errors where the conversion does not apply.

Two side findings. The type-argument error prints `'int[]'` for `int[4]`, which is a small inaccuracy in a
diagnostic, independent of slices. And `1..3` lexes as one malformed floating constant, as C's preprocessing-number
grammar reads it, so `..` between integer constants would need the lexer to split the number. `:` needs no lexer
change.

### 3.2 clang 20

```c
int a[7];
int n1 = _Countof(a);                // clang 20.1.2, -std=c2y: use of undeclared identifier '_Countof'

struct S { size_t len; int *__attribute__((counted_by(len))) data; };
size_t bos(struct S *s) { return __builtin_dynamic_object_size(s->data, 0); }   // compiles to: return -1
int get(struct S *s, size_t i) { return s->data[i]; }  // -fsanitize=array-bounds adds no check
```

`counted_by` on a pointer field also requires the count to be declared first, so `struct { T *data; size_t len; }`
gets `use of undeclared identifier 'len'`. Changing the field order to satisfy it would change `Slice`'s layout from
the one `Str`, `std::span`, `&[T]` and Zig's slices share, and buy nothing on clang 20. So the lowering counts
elements with `sizeof a / sizeof a[0]` and checks indices itself. It can move to `_Countof` when Cove moves to a later
LLVM.

## 4. What a bounds check costs

A C prototype of the lowering: `Slice` as `struct { const int *data; size_t len; }`, and a checked element read as
`i < s.len ? &s.data[i] : fail(…)`, `fail` being a `[[noreturn, gnu::cold]]` function in another file, as
`cove_assert__` is. clang 20.1.2 at `-O2`, AMD Ryzen 9 7900 under WSL2, three runs each, every function
`noinline`:

| Function | Unchecked | Checked | Assembly |
| --- | --- | --- | --- |
| `sum`: `for (i < s.len) t += s[i]`, 65,536 ints | 7.1–7.3 µs | 7.0–7.3 µs | identical, 38 instructions, vectorized |
| `sum_n`: the same up to a separate `n` | 7.2–7.7 µs | 7.0–7.7 µs | check hoisted out of the loop, still vectorized |
| `dot`: `a[i] * b[i]` up to `a.len` | 21.1–24.6 µs | 21.1–24.5 µs | 8 more instructions, within noise |
| `search`: binary search over 2^20 ints, 65,536 keys | 7.5–8.4 ms | 7.9–8.8 ms | +4–5% |
| `gather`: `t[idx[i]]`, 65,536 random indices into 4 MiB | 3.1–3.4 µs | 4.8–5.4 µs | +52–59%; the check stops clang unrolling |

The check costs nothing where the index is the loop counter, which is how std and most code walk a slice. It costs
something where the index comes from data. That matches Go's and Rust's experience, where checks stay on because the
common loops pay nothing. Cove's precedent is the other one: `List::at` and `Slice::at` check under `asserts`, on in
the debug profile and off in release (`docs/build.md`'s profile keys, `.agents/ssot/asserts.md`). Tying `s[i]` to the same
key keeps release builds at the unchecked figures and debug builds as safe as `*s.at(i)` is today.

At `-O0` the checked read is a call, since `static inline` copies are not inlined there. That is true of `*s.at(i)`
today, so the language form changes nothing in debug builds.

## 5. Design questions

### 5.1 How the type is spelled

| Spelling | Problem |
| --- | --- |
| `int[]`, as D and C3 | already C: an incomplete array type, and in a parameter `int a[]` means `int *a`; pasted C would change meaning |
| `[]int`, as Go, Zig and Odin | puts a declarator piece before the type; `[]const int *p` reads neither as C nor as Go; `[[` starts an attribute |
| `int s[..]`, as Bright | fits a parameter or a variable, but a function returning one needs C's nested declarators, `int (f(void))[..]`, and `Stack<int[..]>` mixes two styles |
| `Slice<int>` | none: it is a type name like any instance, works as a result, a type argument and in a cast, and exists today |

**Recommendation: `Slice<T>`.** What section 1 finds clumsy is the expressions around a slice, not the type's
spelling. Keeping the library type also keeps the plan's methods, `Slice<const T>` as the read-only form, and the
branch's tests and documents.

### 5.2 Making a slice from an array

The choices are an implicit conversion where a slice is the target (Rust, D, C3), an explicit `a[:]` (Go, Odin), or
both. Cove has the model for the first: a string literal converts to `Str` "where its value is converted to a `Str`
as if by assignment" (spec 7.7). That means an initializer, an argument to a `Str` parameter, a `return` value, the
right operand of `=`, and a `?:` branch in one of those places. The same places work for arrays, and the same
checker hooks find them (`convert_literal_to_str` and its callers in `src/sema/check_expr.cpp`).

The conversion needs a target, and two common places have none. A method receiver has no target (`primes.sort()`:
`.` on an array is an error, spec 4.1). Neither has an `auto` declaration. Cove has no type inference, so a generic
call's parameter is a target only once its type arguments are written. `a[:]` fills those places. **Recommendation:
the implicit conversion, plus `a[:]` if sub-slicing syntax is adopted (5.5).**

Which arrays convert:

- **An array whose length is known**, of any storage duration: a variable, a member (`self.items`), an element of an
  array of arrays (`grid[1]`), or a compound literal (`(int[]){ 1, 2, 3 }`, which lives until its block ends). The
  length is `sizeof a / sizeof a[0]`, a constant since Cove has no variable-length arrays (spec 7.1). `sizeof` does not
  evaluate its operand, so the array expression is evaluated once.
- **The element type must match, qualifiers aside:** `int[4]` to `Slice<int>` or `Slice<const int>`,
  `const int[4]` only to `Slice<const int>`. That is C's rule for `int *` to `const int *`. `int[4]` to `Slice<long>`
  is an error, since C converts no array element by element.
- **Not a pointer.** A pointer has no length. Cove reports it and shows the brace list:
  `'p' is a pointer, which has no length; write '(Slice<int>){ p, n }'`.
- **Not a parameter declared as an array.** `int a[4]` in a parameter list is a pointer (C23 6.7.7.4). Cove reports
  that C adjusted it, and suggests taking a `Slice<const int>` parameter. This catches the case where C programmers
  most often mistake an array for a pointer.
- **Not a string literal.** A literal's array counts the terminating null character, so `"ab"` would become a
  slice of 3. Text has `Str`, and a literal converts to `Str` only. A `char buf[] = "ab";` array converts like any
  array, with length 3, as C counts it.
- **Not an array that dies first.** `return buf;` with `buf` an automatic array in a function returning a slice is
  the slice form of returning `&local`, and Cove reports it. The array member of a function's result (`f().items`)
  lives until the end of the full expression (C23 6.2.4). That is long enough for an argument, so it converts there
  and is an error in an initializer, an assignment or a `return`.

### 5.3 `Slice<T>` to `Slice<const T>`

Once `Slice` is a language item, the conversion C makes from `T *` to `const T *` has a direct slice form: a
`Slice<T>` converts to a `Slice<const T>` in the same places. It lowers to a call of the existing `as_const()` copy,
which evaluates the slice once, so no new lowering is needed. **Recommendation: adopt it.** It removes `as_const()`
from calls without adding a conversion C lacks.

No other conversion is proposed. `List<T>` and `String` do not convert to slices: that would be a user-defined
conversion, which Cove has no mechanism for, and `as_slice()` says what happens.

### 5.4 Indexing

`s[i]` on a value whose type is a `Slice` instance is element `i`, an lvalue of type `T`. It lowers to
`*at(&s, i)`, the existing method's copy, so the check is `at`'s debug `assert` and the index and the slice are each
evaluated once. A receiver that is not an lvalue is copied into `(struct …[1]){ x }`, as any method receiver is
(spec 3.4). On a `Slice<const int>`, `s[i] = 1` is a write to a `const int` and the same error.

Two limits keep it exact:

- **No auto-deref for `[]`.** `p[i]` with `p` a `Slice<int> *` keeps its C meaning: element `i` of an array of
  slices. `.` auto-derefs because `.` on a pointer is always an error in C (spec 4). `[]` on a pointer is valid C, so
  it cannot.
- **`s.data[i]` stays the unchecked form**, for code that has proved its index and does not want a debug check.

A general `ops::Index` trait, which would give `List`, `SmallList` and `String` the same `[]`, is the more holistic
design. It cannot be written yet: the trait would have to name the element type, which needs traits with type
parameters or associated types, and Cove has neither (spec 3.3, 8.7). If such a trait arrives, `Slice`'s indexing can
move onto it with no change of meaning. Until then the rule is `Slice`'s alone.

### 5.5 Sub-slicing syntax

`s.slice(2, 5)` reads well already: `.slice(` appears 34 times in the branch's tests, documents and std, `Str`'s
included. Syntax would add
little there. What it would add is `a[:]` for the places with no target (5.2) and compile-time checks: with constant
bounds on an array of known length, `a[2:9]` on an `int a[4]` is an error at the line, since Cove already evaluates
integer constant expressions (spec 7.13).

| Choice | For | Against |
| --- | --- | --- |
| `x[a:b]`, as Go and Odin | no lexer change: `:` after a complete expression inside `[ ]` is unambiguous, since `?:` takes its own `:` | reads as Python to some |
| `x[a..b]`, as Rust, Zig and D | the most common spelling | `1..3` is one preprocessing number in C; the lexer must split it (3.1) |
| `x[a..b]` inclusive, as C3 | `a[0..n-1]` names the last element | the same spelling means something else in Rust, Zig and D |
| methods only | nothing to build | no `a[:]`, so receivers and `auto` still need the brace list |

**Recommendation: `x[a:b]` with an exclusive end, with either bound optional (`x[:b]`, `x[a:]`, `x[:]`), on arrays
and slices.** `x[a:]` needs the length after evaluating `x` once, so it lowers to a small inline `std::slice` method
(`slice_from(start)`, say) rather than to `slice(start, x.len)`. If the user prefers to wait, this part can follow the
compiler port the way the `for` statement over a walk does (NOTES.md item 11). The conversion and indexing do not
depend on it.

### 5.6 What stays as it is

- **No capacity.** Go's third word exists so `append` can grow in place. Cove's growable arrays own their memory
  (`List`, `SmallList`), and a view that can grow would blur that.
- **`Str` stays its own type.** It has the same layout as a `Slice<const char>` but carries text methods and the
  literal conversion. No conversion between them is proposed. A byte view of a `Str` can be a method if the port
  asks for one.
- **Calls into C keep `s.data, s.len`.** There is no splat form. C functions take the two values, and naming them is
  short.
- **`for` over a slice** is NOTES.md item 11's question, separate from this one.

## 6. The recommended form

In module `m`, with `static int primes[4]`, `long total(Slice<const int> s)` and `Slice<int> w`:

| Cove | Generated C |
| --- | --- |
| `total(primes)` | `m__total((struct std__slice__Slice__const_int){ m__primes, sizeof m__primes / sizeof m__primes[0] })` |
| `Slice<int> s = primes;` | `struct std__slice__Slice__int s = { m__primes, sizeof m__primes / sizeof m__primes[0] };` |
| `static Slice<const int> all = primes;` | `static struct std__slice__Slice__const_int m__all = { m__primes, sizeof m__primes / sizeof m__primes[0] };` |
| `total(w)` | `m__total(std__slice__Slice__as_const__int(&w))` |
| `t += s[i];` | `t += *std__slice__Slice__at__const_int(&s, i);` |
| `primes[1:3]` (optional part) | `std__slice__Slice__slice__int((struct std__slice__Slice__int[1]){{ m__primes, sizeof m__primes / sizeof m__primes[0] }}, 1, 3)` |

Each lowering has the C23 meaning of what it replaces. The array converts to a pointer to its first element
(C23 6.3.2.1), and `sizeof` of an array that is not variably modified is an integer constant expression whose operand
is not evaluated (6.5.3.4). So the brace list is a valid initializer at file scope as well, as `Str`'s is (spec 7.7).
The compound literal of the receiver lives until its block ends, as for any temporary receiver.

The common case of section 1 becomes:

```cove
long total(Slice<const int> s) {
    long t = 0;

    for (size_t i = 0; i < s.len; i++) {
        t += s[i];                       // checked in debug, as *s.at(i) is
    }

    return t;
}

long a = total(primes);                  // length from the array
long b = total(squares.as_slice());      // Slice<int> to Slice<const int>
```

The type, the layout, the methods, the generated struct and the release-build instructions are what the branch has
now. Code written against the library type keeps compiling: the brace list, `at`, `slice` and `as_const` stay.

What it changes for std: `sort::sort` and the 57 pointer-and-length parameters could take slices without making
callers with C arrays write lengths, which removes the plan's reason for keeping `sort`'s pointer form. Whether to
change them is a decision for each module's own plan, not part of this one. Plan `std-list-operations`'s
`extend(Slice<const T>)` would accept an array, a list's slice and a slice without further change.

## 7. Cost

The reference point is literals as `Str` (plans/implemented/str-literals.md): 84 inserted lines in `src/`, 55 of
them code, in `check_expr.cpp`, `check_results.cpp`, `check.cpp`, `check_internal.h`, `ast.h` and `c_printer.cpp`.

| Part | Stages | Estimated code lines in `src/` |
| --- | --- | --- |
| `Slice` as a language item: is this type an instance of `std::slice::Slice`, and its element type | checker | 6 |
| array to slice, in 7.7's places, with the five refusals of 5.2 | checker, printer | 65 to 80 |
| `Slice<T>` to `Slice<const T>` | checker, printer | 10 |
| `s[i]` | checker, printer | 20 to 30 |
| **without sub-slicing** | | **about 110** |
| `x[a:b]`, `x[:b]`, `x[a:]`, `x[:]`, constant bounds checked | parser, checker, printer | 40 to 50 |

These are estimates by analogy, not a prototype. The refusals are where the extra lines over `Str` go, and each
replaces a C compiler error that names generated C with a Cove error that names the source.

Outside `src/`:

- **Spec:** a section "Arrays as slices" beside 7.7, and `[]` in 4.1's neighbourhood for the no-auto-deref rule.
- **Documents:** the rationale's section (what, Cove beside its C, why, cost, not chosen), the tour, the C-patterns
  table of `docs/from-c.md` (pointer and length → `Slice`), the README's feature list and `docs/std/slice.md`.
- **std:** `slice_from` if `x[a:]` is adopted, and nothing else.
- **Editor:** no new keyword, so `KEYWORD_CLASSES` and the grammar are unchanged. The index should record `s[i]` as a
  call of `Slice::at`, so `cove_callers` and Find References stay exact; how it records an operator of `std::ops`
  today, the nearest case, is for the plan to check.
- **Debugger:** `editors/vscode/debugger/` has printers for `Str`, `String`, `List`, `SmallList` and `Error`, and none
  for `Slice` yet. The
  branch does not add one, and it would be worth adding whichever way this goes.
- **Tests:** `tests/run/` for each lowering, `tests/errors/` for each refusal, `tests/diagnostics/` for the messages.

## 8. What it cannot fix

- **Dangling slices.** A slice of a `List` that grows, or of memory that is freed, points at garbage. Rust rules this
  out with borrows, and Zig, Odin, C3 and Go's unsafe paths do not. Cove's debug checks catch indices, not lifetimes.
  The `return buf;` refusal of 5.2 catches only the case visible within one function.
- **Arrays of arrays as elements.** A type argument cannot be an array type (spec 8.3), so `int grid[3][4]` has no
  `Slice<int[4]>`. Each row converts (`grid[1]` is a `Slice<int>`), and a struct around the row type works. This
  waits on integer generic parameters or array type arguments.
- **Type inference.** `sort::sort<int>(primes)` would still name `int` if `sort` took a slice. That is spec 8's
  deferred inference, not a slice question.
- **C APIs.** A C function that takes a pointer and a length still gets `s.data, s.len`, and a C function that returns
  a pointer and writes a length gives two values that need a brace list.

## 9. Questions for the user

1. **Whether and when.** Should Cove add the language rules at all, and if so before the compiler port, so the port
   writes `s[i]` and passes arrays directly, or after it, with the port's counts as evidence (as for NOTES.md
   item 11)? Recommended: the conversions and indexing before the port, since they decide how the port's code reads,
   and sub-slicing syntax left to the port's evidence. For the common case, that means `total(primes)` and `s[i]` from
   the port's first line.
2. **Bounds checks for `s[i]`.** Under `asserts`, as `at` (recommended: release code pays nothing, and the gather in
   section 4 would cost about 55% always-on), or always on, as Go and Rust do?
3. **`Slice<T>` to `Slice<const T>` implicitly** (recommended), or keep `as_const()`?
4. **Sub-slicing syntax:** `x[a:b]` with an exclusive end and optional bounds (recommended), `x[a..b]`, or methods
   only?
5. **String literals and `Slice<const char>`:** refuse, pointing at `Str` (recommended), or convert with the
   terminator counted, as an array of the literal would be?

## Sources

- [Walter Bright, "C's Biggest Mistake"](https://digitalmars.com/articles/C-biggest-mistake.html), Dr. Dobb's, 2009.
- [C3: arrays and slices](https://c3-lang.org/language-common/arrays/).
- [clang: implement WG14 N3369 and N3469 (`_Countof`)](https://lists.llvm.org/pipermail/cfe-commits/Week-of-Mon-20250324/689881.html),
  in clang 21.
- [Go tour: slices](https://golang.google.cn/tour/moretypes/7); [D: slices](https://dlang.org/book/slices.html);
  [Rust RFC 198, slice notation](https://rust-lang.github.io/rfcs/0198-slice-notation.html).
- Dennis Ritchie, *The Development of the C Language* (1993), on why arrays decay.
- Cove: `docs/spec.md` 4, 7.1, 7.7, 7.13, 8.3, 8.8; `plans/std-slices.md` and its footnotes;
  `.agents/ssot/string-literals-as-str.md`, `.agents/ssot/asserts.md`; `NOTES.md` items 10 and 11;
  `research/tier1-performance.md` section 5.
