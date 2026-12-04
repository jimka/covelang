# Function pointer syntax: prior art and a Cove form

Date: 2026-11-28. Scope: research on whether and how Cove could improve on C's syntax for function pointer types. Section
1 states what is wrong with C's form. Section 2 surveys how ten languages spell the type. Section 3 reports what Cove
accepts today, probed with the debug compiler. Section 4 compares three candidate forms on the cases that make C's
form hard to read. Section 5 sets out the recommended form, how it fits the parser, and what it costs. Section 6
lists the questions a plan would need the user to decide. The probe files were in the session's scratchpad and were
not kept; the code they ran is quoted.

## Summary

- **The problem is the declarator, not the type.** C puts the name inside the type, `int (*fp)(int)`, and reads
  inside out, so arrays of callbacks, out-parameters and functions that return function pointers need the
  spiral rule. C23's `typeof(int (int)) *fp` and function typedefs already work in Cove today (section 3), but both
  are detours.
- **One pattern in the prior art.** Languages that keep C's *type before name* order put the return type first and
  mark the type with a keyword: C3 `fn int(int)`, D `int function(int)`, C2 `func`. Languages that put the type
  after the name put the return type last: Rust `fn(i32) -> i32`, Go `func(int) int`, Zig `*const fn(i32) i32`,
  Odin `proc(int) -> int`, Hare `*fn(x: int) int`. The pattern has a reason. In a C declaration a declarator follows
  the type, and a trailing return type runs into it: in `fn(int) -> int *p`, nothing tells whether `*` belongs to
  the return type or to `p`.
- **Recommendation: `fn R(P)` as a type specifier that names the pointer**, C3's spelling, with `fn` a contextual
  keyword as `export` is. The parameter list closes the type, so every C declarator rule applies after it unchanged:
  `fn void(int) handlers[4];`, `fn int(int) *out`, `fn void(int) signal(int sig, fn void(int) func);`.
- **Cost.** Parser only. The form builds the same `Pointer → Function` tree that `int (*)(int)` builds today, so the
  checker, the backend, mangling (`fn_int_to_int_end_ptr`), libclang's types and the index need no change. A
  rough estimate is 40 to 60 lines in `src/parse/parse_decl.cpp`, plus documentation, the grammar and tests.
- **What syntax cannot fix.** A pointer to a function with a return type list (spec 9's open question) has no C
  type to lower to, because each such function returns a struct of its own (spec 6.2). The probe found that Cove
  does not report `fp = parse2;` for two such functions, and the C compiler warns about incompatible pointers
  instead (section 3).

## 1. What is wrong with C's form

A C declaration is a type specifier followed by a declarator that shows how the name is used: `int (*fp)(int)` says
that `(*fp)(x)` is an `int`. The name sits inside the type, and a reader has to start from the name and spiral
outwards. Go's blog calls this "an unusual and clever approach" and shows how quickly it stops being readable.
Four cases are hard:

```c
void (*handlers[4])(int);                          // an array of four callbacks
int (**out)(int);                                  // an out-parameter that receives a callback
void (*signal(int sig, void (*func)(int)))(int);   // a function that returns a callback
char *(*make)(int);                                // a callback returning a pointer
```

Casts and type arguments use the abstract form, with the name left out: `(int (*)(int))p`, `Stack<int (*)(int)>`.
Cove's own code already writes these forms. `lib/std/mem.cove` declares three callbacks in `AllocatorFunctions`,
for example `void *(*allocate)(void *context, size_t size, size_t align);`, and the tests and tour write
`bool (*less)(T, T)`, `U (*f)(T)` and `Stack<int (*)(int)>`. Of the 54 uses in `lib/`, `tests/` and `docs/`,
none goes through a typedef.

C's own remedies are the typedef of a function type (`typedef int Unary(int); Unary *f;`) and, since C23, `typeof`
on a type name (`typeof(int (int)) *f;`). Neither helps a one-off parameter type, and the second is longer than
what it replaces. No WG14 paper found proposes a new declarator syntax. The recent papers that touch function
pointers work within typedefs and `typeof`: N3422 (`_Optional`, a nullability qualifier) discusses qualifying the
pointer through them, and N3510 (enhanced type variance) relaxes which function pointer types convert.

## 2. Prior art

From primary documentation, except where marked.

| Language | Pointer type | Names come | Return type | Nullable | Notes |
|---|---|---|---|---|---|
| C | `int (*)(int)` | after the type | first, around the name | yes | declarator reads inside out |
| C3 | `fn int(int)` | after the type | first | yes | must go through an alias: `alias Callback = fn void(int a, bool b);` |
| D | `int function(int)` | after the type | first | yes | `int delegate(int)` for closures; `alias Fun = void(int);` is a function type |
| C2 | `func` + return type (unverified) | after the type | first | — | C3's blog says C3 inherited the form from C2, "which at the time used `func`" |
| Cforall | `* [ int ] ( int )` | after the type | first, in brackets | yes | a whole left-to-right declaration syntax beside C's |
| Rust | `fn(i32) -> i32` | before the type | last | no; `Option<fn…>` | `unsafe` and `extern "C"` qualifiers |
| Go | `func(int) int` | before the type | last | yes (`nil`) | |
| Zig | `*const fn(i32) i32` | before the type | last | with `?` | `fn(i32) i32` alone is a compile-time function body type |
| Odin | `proc(x: int) -> bool` | before the type | last | yes (`nil`) | calling convention as a string: `proc "c" (…)` |
| Hare | `*fn(_: int, _: int) int` | before the type | last | — | the function type and its pointer are separate |

Notes:

- **C3** gives its rationale for the keyword: `fn` "gives a simple and readable look for defining function types
  and lambdas", and "because `fn` starts a declaration, it's easy to search for it using regex". It takes an
  address with `&`, `Callback cb = &my_callback;`. Requiring an alias is C3's choice, not something the syntax
  needs.
- **D** writes the keyword between the return type and the parameters: `void function(int) fp; // fp is a
  function pointer`. The grammar is `[Type] function [Parameters]`.
- **Cforall** keeps C and adds "left-to-right declaration syntax, except bit fields". Its example is
  `* [ int ] ( int ) fp;`, a pointer to a function returning `int`, beside C's `int (* fp)( int )`.
- **Zig** separates the function type from the pointer type because function bodies exist only at compile time.
  The compiler's error message suggests the pointer form: "use '*const fn () anyerror!void' for a function pointer
  type".
- **C++**, from general knowledge: trailing return types (`auto f(int) -> int`) and `using F = int(int);` with
  `F *`, both inside C's declarator grammar.

The two families split on one thing. Where the name comes before its type (`x: T`), nothing follows the type in a
declaration, so the return type can trail. Where the type comes before the name, as in C, a declarator follows the
type, and the languages that kept that order (C3, D, C2, Cforall) all put the return type first, so the parameter
list is the last token of the type.

## 3. Cove today

Probed with `build/debug_checked/cove run`.

Every C form and both C23 detours compile and run:

```cove
typedef int Unary(int);              // a function type
typedef int (*UnaryPtr)(int);        // a pointer type

Unary *a = twice;
UnaryPtr b = twice;
typeof(int (int)) *c = twice;        // C23
typeof(twice) *d = twice;            // C23
int (*e)(int) = twice;
int (*table[2])(int) = { twice, twice };
auto f = twice;
```

Related behaviour:

- `??` takes a function pointer: `int (*use)(int) = maybe ?? twice;` calls `twice` when `maybe` is null.
- A static impl function converts to a pointer: `Num (*make)(int) = Num::make;`.
- A method does not. `int (*get)(const Num *) = Num::get;`, and the same with `&`, is rejected: "'get' is a method
  of 'Num', not a static function; call it on a value, as in 'x.get()' (spec 3.4)". The method's C function takes
  `const Num *self`, so the pointer would be well defined. This is a gap separate from syntax.
- A pointer to a multi-value function works through `auto fp = parse;`, and `int n, Error e = fp("7");` follows
  spec 6.4. Each such function returns its own struct (`struct main__parse__ret`), though, so a pointer to one
  cannot hold another. With two functions both returning `(int, Error)`, `fp = parse2;` passes Cove and the C
  compiler warns: "assignment to 'struct multi2__parse__ret (*)(const char *)' from incompatible pointer type
  'struct multi2__parse2__ret (*)(const char *)' [-Wincompatible-pointer-types]". Cove should probably report this
  itself, whatever is decided about syntax.

How the compiler handles the type:

- **Parser.** `Parser::parse_declarator` reads `*`s, then a name or a nested declarator, then suffixes, using
  chibicc's technique of parsing the suffix first and re-reading the inner declarator around it
  (`parse_nested_declarator`). The result is a `Type` tree: `Pointer` whose `base` is `Function` whose `base` is
  the return type.
- **Backend.** `declarator_text` in `src/backend/c_printer.cpp` prints any such tree back into C, adding
  parentheses where a pointer's base is an array or a function. Any surface syntax that builds the same tree
  prints the same C.
- **Mangling** (spec 8.5) already spells function types with an `fn_` prefix: `Stack<int (*)(int)>` is
  `struct box__Stack__fn_int_to_int_end_ptr`.

## 4. Three candidate forms

The forms below are compared on C's hard cases, plus the cases Cove's code writes most.

- **A: `fn R(P)`** (C3). The return type first, the parameter list last.
- **B: `fn(P) -> R`** (Rust, Odin). The return type last, after `->`.
- **C: `fn(P) R`** (Go, Zig, Hare). The return type last, with no separator.

| Case | C | A: `fn R(P)` | B: `fn(P) -> R` |
|---|---|---|---|
| parameter | `bool (*less)(T, T)` | `fn bool(T, T) less` | `fn(T, T) -> bool less` |
| struct member | `void *(*allocate)(void *, size_t)` | `fn void *(void *, size_t) allocate` | `fn(void *, size_t) -> void *allocate` |
| array of callbacks | `void (*handlers[4])(int)` | `fn void(int) handlers[4]` | `fn(int) -> void handlers[4]` |
| out-parameter | `int (**out)(int)` | `fn int(int) *out` | ambiguous, see below |
| `const` pointer | `int (*const cb)(int)` | `const fn int(int) cb` | `const fn(int) -> int cb` |
| returning a callback | `void (*signal(int, void (*)(int)))(int)` | `fn void(int) signal(int sig, fn void(int) func)` | `fn(int) -> void signal(int sig, fn(int) -> void func)` |
| cast | `(int (*)(int))p` | `(fn int(int))p` | `(fn(int) -> int)p` |
| type argument | `Stack<int (*)(int)>` | `Stack<fn int(int)>` | `Stack<fn(int) -> int>` |
| callback returning a callback | `int (*(*g)(char))(int)` | `fn fn int(int)(char) g` | `fn(char) -> fn(int) -> int g` |

Form B fails on one case. In `fn(int) -> int *out`, the `*` can belong to the return type, making a callback that
returns `int *`, or to the declarator, making a pointer to a callback. C's grammar takes `*` into the declarator.
A greedy rule that gives it to the return type silently changes what a C reader expects, so the pointer to a
callback would need parentheses or a typedef. Form C has the same problem with no `->` to mark where the return
type starts, and `fn(int) int x` reads worse still. Both forms also make `-> void signal(` read as though `void`
applied to `signal`.

Form A has none of these problems. The closing `)` of the parameter list ends the type, so whatever follows is an
ordinary C declarator with C's meaning, including the one-declarator rule (spec 7.3). The return type sits where
C programmers already look for it, and a C prototype becomes form A by putting `fn` where the function's name was
moved from: `int add(int, int)` becomes `fn int(int, int)`. Its one weak case, the callback that returns a
callback, `fn fn int(int)(char)`, still reads left to right as "a function taking `char` that returns a
`fn int(int)`".

Three other forms were considered and not compared in full:

- **A bare `R(P)`, with no keyword** (raised by the user): `bool(T, T) less`, `void(int) handlers[4]`,
  `int(int) *out`, `Stack<int(int)>`. Probed: `int(int) cb;`, `typedef int(int) Fn;` and
  `int apply(int(int) f, int x)` are parse errors today and mean nothing in C, so a declaration with a name after
  `R(P)` is free to take. In a parameter it even agrees with C, which adjusts a function type to a pointer:
  `int apply(int(int), int x);` already compiles. It has three problems:
    - **A clash with C23 in type names.** Where no name follows, `int(int)` already means the function type:
      `typeof(int(int)) *cb = twice;` compiles today, and `_Generic` and `alignof` read it the same way. Either
      `int(int)` means a function there and a pointer elsewhere, or Cove changes what valid C23 means. In both
      cases `typeof(int(int))` and `typeof(twice)` would differ.
    - **`const` at the front.** In `const int(int) cb`, the specifiers before `(` are the return type, so `const`
      qualifies the result, which C ignores, and the const pointer is `int(int) const cb`. With the keyword the
      split is visible: `const fn int(int)` against `fn const int(int)`.
    - **Errors and search.** Telling the form apart rests on whether the token after `(` starts a type, so a
      misspelt type in `Foo(int) cb;` reads as a call followed by junk, not as an unknown type, and nothing marks
      the form for a regex search, which is one of C3's reasons for `fn`.

    The cleanest rule for it would make `R(P)` a pointer wherever a name follows or a type argument is expected,
    with `typeof`, `_Generic` and `alignof` keeping C's function type, listed among spec 7.1's differences from
    C23. The keyword costs three characters and avoids all three problems.
- **D's `int function(int) fp`.** The return type stays a full specifier before the keyword, but a pointer return
  type puts `*` before `function`, where C's grammar reads it as a declarator. `function` is also an identifier in
  thousands of header lines.
- **Cforall's left-to-right declarations.** This is a second declaration grammar for every type, not just
  function pointers, and it fits badly beside C23, which Cove keeps whole.

## 5. The recommended form

### 5.1 Meaning

`fn R(P)` is a type specifier. It denotes a **pointer** to a function returning `R` and taking `P`, the type C
spells `R (*)(P)`:

```cove
fn bool(const void *a, const void *b) compare;   // a comparator; parameter names are allowed
fn void(int) handlers[4];                        // an array of four callbacks
fn int(int) *out;                                // a pointer to a callback
const fn int(int) cb = twice;                    // a const pointer, as `const int x` is a const int
fn void(int) signal(int sig, fn void(int) func); // a function returning a callback
typedef fn int(int) Unary;                       // a typedef, optional, unlike C3
Stack<fn int(int)> fns = {};
```

- **A pointer, not a function type.** No object can have a function type, so every place that holds one
  (variables, members, parameters, casts, type arguments) wants the pointer. Rust, Go, D, C3 and Odin do the same.
  Function types stay reachable through C's syntax and `typeof(f)`.
- **Qualifiers** in the specifiers apply to the pointer, by C's rule that specifier qualifiers qualify the declared
  object: `const fn int(int) cb` is C's `int (*const cb)(int)`. A qualifier on the pointed-to function type (the
  subject of N3422) is not expressible, as it is not in C without a typedef.
- **The return type** is specifiers followed by `*`s with their qualifiers, never a suffix, since C returns no
  arrays or functions: `fn const char *(int)`. A return type that is itself a callback is another `fn`:
  `fn fn int(int)(char)`.
- **Parameters** are a C parameter list, names allowed, `...` allowed, `void` or empty for none. A named variadic
  parameter (`...args`, spec 7.6) is an error: it describes a definition, not a type.
- **Nullable**, as every C pointer is: `nullptr`, `if (cb)`, `cb ?? fallback` all work as they do today.
- **The same type as C's.** `fn int(int)` and a header's `int (*)(int)` are one semantic type, so the two spellings
  mix freely and pasted C keeps compiling. C's syntax stays.

### 5.2 `fn` as a contextual keyword

`fn` is a common identifier in C code that uses callbacks: 244 uses in 78 headers under `/usr/include`, most of
them parameter names such as `int (*fn)(const sepol_port_t *port, …)`, and none of them a typedef. A reserved
keyword would break such code wherever Cove parses it (pasted C, block-scope declarations). Cove already has a
contextual keyword: `export` is one only before `import`. `fn` can be one only before a token that starts a type
name:

- In C, an identifier followed by a type keyword or a type name is a declaration only when the identifier is
  itself a typedef name. Otherwise it is a syntax error. So `fn int(…)` and `fn size_t(…)` never mean anything
  else, unless the program has a typedef named `fn`, which then wins (no header under `/usr/include` has one).
- `fn(x)`, `fn = g` and `int (*fn)(int)` keep their meaning, since `(`, `=` and `)` do not start a type name.

Other spellings: `func` (Go, C2) appears in 1,019 header lines, `proc` (Odin) in 404 and `function` (D) in
thousands. As a contextual keyword any of them would work. `fn` is the shortest and the most common in the newer
languages (C3, Rust, Zig, Hare).

### 5.3 Fit in the compiler

- **Parser.** A branch in `Parser::parse_explicit_type_specifier` for `fn` followed by a type-name start. It parses
  the return type (specifiers and `*`s), then the parameter list through the existing `parse_function_suffix`, and
  returns `Pointer(Function(R))` as the specifier's type. `parse_declarator` then builds on it as on any base.
  The places that decide whether a statement starts a declaration need to recognise `fn` the same way.
- **Nothing else** depends on the spelling. The checker, the backend's `declarator_text`, mangling, generics, the
  header cache and the index all see the tree they see for `int (*)(int)`. One open detail is to check that the
  specifier's qualifiers land on the `Pointer` node (`Type::quals`), so `const fn …` prints `*const`.
- **Editor.** The index's hover text (`describe_type`) could print function pointers in the new form, a choice
  for the plan. The TextMate grammar is generated from `KEYWORDS`, which a contextual keyword is not in, so `fn`
  needs a hand-written pattern for `fn` before a type.
- **Documents.** Under CLAUDE.md's feature rule: spec 7.1 or a new subsection, the tour, a rationale section, the
  C-patterns table of `docs/from-c.md` (the `qsort` row already mentions `int (*)(const void *, const void *)`),
  and the README's feature list. std could switch `AllocatorFunctions` and `test::Case` over in the same change.
- **Budget.** A rough estimate is 40 to 60 lines in `src/` for the parser and statement detection, and a few for
  hover. It was not measured.

## 6. Questions for a plan

1. **Adopt a new form at all?** The alternative costs nothing: document `typedef int Unary(int); Unary *f;` and
   `typeof(int (int)) *` in the tour and `docs/from-c.md`. Recommendation: adopt form A. The typedef helps only
   named callback types, while parameters such as `bool (*less)(T, T)` are where Cove's code writes most.
2. **Which spelling?** Recommendation: `fn R(P)` (form A) over `fn(P) -> R` (form B), for the declarator collision
   in section 4. **User decision, 2026-11-28: the `fn` prefix, form A, for now,** over form B and the bare
   `R(P)`.
3. **Keyword: contextual or reserved, and which word?** Recommendation: contextual `fn`, as section 5.2 argues.
4. **Should Cove's own code and documents prefer the new form?** Recommendation: yes in std, the tour and examples;
   C's form stays valid and is never warned about.
5. **Pointers to multi-value functions** (spec 9). Form A could spell one, `fn (int, Error)(const char *)`, but
   there is no C type for it: functions with the same list return different structs (spec 6.2, a user decision
   that rejected a shared struct per list of types). It needs a shared struct per list for pointers, plus an
   adapter for each function whose address is taken, or it stays an error. Recommendation: keep it open and out of
   this plan, so that `fn (` is never a type. Separately, Cove should report `fp = parse2;` itself rather than
   leave it to a C warning (section 3).
6. **Method pointers.** `&Num::get` is rejected today, though its C function has the plain type
   `int (*)(const Num *)`. Allowing it is a small, independent change that makes callbacks from methods possible.
   Recommendation: a separate plan, or a step of this one if the user wants callbacks covered together.
7. **Out of scope:** closures. A function literal that captures nothing would lower to a `static` function and need
   no runtime, but it is a separate feature with its own questions (syntax, capture rules, generics).

## Sources

- C3: [Alias](https://c3-lang.org/language-common/alias/), [Functions](https://c3-lang.org/language-fundamentals/functions/),
  [Why does C3 use 'fn'?](https://c3-lang.org/blog/why-does-c3-use-fn/)
- D: [Types: function pointers and delegates](https://dlang.org/spec/type.html)
- Cforall: [Features](https://cforall.uwaterloo.ca/features)
- Rust: [Function pointer types](https://doc.rust-lang.org/reference/types/function-pointer.html)
- Go: [Go's Declaration Syntax](https://go.dev/blog/declaration-syntax)
- Zig: [Function body type is unintuitive](https://ziggit.dev/t/function-body-type-is-unintuitive/3441),
  [Function pointer loses const in for loop](https://ziggit.dev/t/function-pointer-loses-const-in-for-loop/4508)
- Odin: [Overview](https://odin-lang.org/docs/overview/)
- Hare: [An introduction to the Hare programming language](https://harelang.org/tutorials/introduction/)
- WG14: [N3422, `_Optional` (v2)](https://www.open-std.org/jtc1/sc22/wg14/www/docs/n3422.pdf),
  [N3510, Enhanced type variance (v2)](https://www.open-std.org/jtc1/sc22/wg14/www/docs/n3510.pdf)
