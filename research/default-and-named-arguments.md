# Default arguments and named arguments: prior art and a Cove form

Date: 2026-12-13. Scope: whether Cove should let a function give its trailing parameters default values, so that
`String::from("name")` needs no `nullptr` allocator, and whether a call should be able to name its arguments, as in
`f(1, .flags = READ)`. Section 1 shows what callers write today. Section 2 surveys other languages. Section 3 reports
what Cove does today with the candidate forms. Sections 4 and 5 go through the design of each feature, section 6 the
alternative of options structs, section 7 what std would change, section 8 the cost, and section 9 the questions for
the user. The probe files were in the session's scratchpad and were not kept; the code they ran is quoted.

## Summary

- **The friction is mostly the allocator.** 18 public functions of `lib/std` end in `const Allocator *alloc`, where
  null means the heap. Every container's `make`, `String::make`, `String::from`, `Builder::over` and `sort_stable`
  take one. `lib/`, `tests/` and the documents pass `nullptr` to `String::from` 15 times. `make(nullptr)` already has
  a short form, since a zero-initialized container uses the heap: `List<int> l = {};`. The functions that take more
  than an allocator have none.
- **Prior art splits.** C3, Odin, C++, C#, Kotlin, Swift, Python and Ada have default arguments; all but C++ have
  named arguments too. Zig rejected both, and uses an options struct with field defaults instead. Rust postponed both
  in 2014 and uses builders, `Default` and separate `new`/`new_in` constructors. C++ rejected named arguments (N4172,
  2014) because parameter names would become API. No WG14 paper proposes either for C.
- **Recommendation for defaults:** a trailing parameter of a Cove function may have a constant default, filled in by
  the checker at each call that leaves it out. The C function keeps every parameter, so calls through a pointer, a
  mock's fake and C callers pass them all. No defaults in traits or trait impls, none with `...`, and none whose
  parameter type names a type parameter.
- **Recommendation for named arguments:** `f(1, .flags = READ)` (spelling decided by the user, 2026-12-13). Positional
  arguments first, then named ones, in the order the parameters are declared, each at most once; a named argument may
  skip only parameters with defaults. Only for Cove functions called by name, never C functions or pointers.
- **Both forms are errors today**, by the parser, so neither changes the meaning of a valid program. The rejected
  spelling `f(1, y = 2)` is valid C, an assignment.
- **Versioning costs nothing here.** C# and Swift count a changed default as breaking because callers keep the old
  one until recompiled. Cove builds every program from source and recompiles each object whose generated C changed,
  so a new default reaches every caller in the next build.
- **Cost:** about 75 code lines in `src/` for defaults and about 90 for named arguments, plus about 40 lines of the
  VS Code extension for named arguments (rename, change signature, completion). For comparison, string literals as
  `Str` took 55 and slices 110 plus 45. No new keyword, so the grammar is unchanged.
- **Two plans:** defaults first, with std's allocator parameters defaulted; named arguments second, since skipping a
  defaulted parameter needs defaults.

## 1. What callers write today

```cove
String name, Error e = String::from("name", nullptr);
List<int> primes = List<int>::make(nullptr);              // or List<int> primes = {};
Error sorted = sort::sort_stable(data, n, nullptr);
Error by_name = sort::sort_stable_with(people, n, nullptr, compare_names);
```

The `nullptr` means "the heap", a decision of 2026-11-22 (ROADMAP, principle 5): a container keeps the caller's
`const Allocator *`, null meaning `mem::heap`, so a zero-initialized `String` or `List` works. The literal says nothing
a reader needs at most call sites, and a caller who wants an arena still passes one.

The 18 functions:

| Module | Functions |
|---|---|
| `std::string` | `String::make`, `String::from`, `Builder::make`, `Builder::over`, `Builder::over_slice` |
| `std::list` | `List::make`, `SmallList::make`, `SegmentedList::make` |
| `std::map`, `std::set`, `std::ordered` | `Map::make`, `Set::make`, `OrderedMap::make`, `OrderedSet::make` |
| `std::heap`, `std::deque`, `std::pool`, `std::bitset` | each type's `make` |
| `std::sort` | `sort_stable`, `Slice::sort_stable` |

`sort_stable_with` takes its allocator before the comparator, so it could gain a default only by reordering its
parameters, or through a named argument.

## 2. Prior art

| Language | Defaults | Named arguments | Notes |
|---|---|---|---|
| C3 | `int foo = 1` | `foo(times: 1)` | `.arg = value` deprecated in 0.6.3 for `arg: value` |
| Odin | `x := 0`, constants only (documented) | `f(title = "x")` | runtime uses `allocator := context.allocator` |
| Zig | rejected (#484) | rejected (#479) | options struct with field defaults, `.{ .flags = 0 }` |
| Rust | postponed (RFC #257, issue #323) | postponed | builders, `..Default::default()`, `Vec::new` / `new_in` |
| C++ | any expression, per call | rejected (N4172) | not in function types; virtual calls use the static type's |
| C# | constants only, copied into the caller | any order, evaluated as written | changing a default is a breaking change in .NET |
| Kotlin | any expression | any order; all after a skip named | adding a default breaks the JVM signature |
| Swift | any expression, emitted into the client | labels required, declared order | changing a label breaks the ABI |
| Python | evaluated once, at definition | keyword arguments; `/` and `*` | `/` exists because names became API |
| Ada | per call | `name => value` | positional first |
| C | none; no WG14 paper | none | a macro over a compound literal of an options struct |

The points that matter for Cove:

- **Where the default lives decides versioning.** Filled in by the caller (C++, C#, Swift's
  `@_alwaysEmitIntoClient`, D, and very likely C3), it costs nothing at run time, but a changed default reaches a
  caller only when the caller is recompiled. C# therefore requires constants
  ([named and optional arguments](https://learn.microsoft.com/en-us/dotnet/csharp/programming-guide/classes-and-structs/named-and-optional-arguments)),
  and .NET counts changing one as breaking
  ([breaking-change-rules.md](https://github.com/dotnet/runtime/blob/main/docs/coding-guidelines/breaking-change-rules.md)).
  Swift requires a public function's default to name only public declarations, "to make sure a default argument
  expression can always be written explicitly by a caller"
  ([LibraryEvolution.rst](https://github.com/swiftlang/swift/blob/main/docs/LibraryEvolution.rst)).
- **Defaults and function pointers mix badly.** C++ forbids defaults in pointer and typedef declarations
  ([cppreference](https://en.cppreference.com/w/cpp/language/default_arguments.html)), C# rejects
  `Action<string> a = M;` for `M(string, bool = false)`
  ([Lippert](https://learn.microsoft.com/en-us/archive/blogs/ericlippert/optional-argument-corner-cases-part-three)),
  D made pointer calls ignore them ([bug 8430](https://issues.dlang.org/bugs/8430/)), and Swift took labels out of
  function types ([SE-0111](https://github.com/swiftlang/swift-evolution/blob/main/proposals/0111-remove-arg-label-type-significance.md)).
  C3 alone lets a pointer alias carry its own defaults and names
  ([alias.md](https://github.com/c3lang/c3-web/blob/main/docs/language-common/alias.md)), so `f()` and a call through
  an alias of `f` can pass different values.
- **Defaults on overridable functions bind statically.** A C++ virtual call takes the default of the static type
  (cppreference); Google's style guide bans defaults on virtual functions
  ([Default Arguments](https://google.github.io/styleguide/cppguide.html#Default_Arguments)). Kotlin makes an
  override use its base's defaults and forbids restating them ([functions](https://kotlinlang.org/docs/functions.html)).
- **Named arguments make parameter names public.** This sank C++'s N4172: EWG cited "the additional maintenance
  burden on library authors caused by parameter name changes breaking code"
  ([trip report](https://botondballo.wordpress.com/2014/11/23/trip-report-c-standards-meeting-in-urbana-champaign-november-2014/)).
  Python added positional-only parameters for the same reason ([PEP 570](https://peps.python.org/pep-0570/)), and
  Rust's discussion suggested marking nameable parameters `pub` ([RFC #257](https://github.com/rust-lang/rfcs/pull/257)).
- **Positional first, then named, each once** is the common rule: C3, Odin, Ada, Python, Kotlin and N4172. Swift
  also requires declared order, after free reordering met "surprise or disgust"
  ([SE-0060](https://github.com/swiftlang/swift-evolution/blob/main/proposals/0060-defaulted-parameter-order.md)).
  C#, Kotlin and Python allow any order; C# evaluates arguments in written order.
- **C3 changed its spelling.** It had `foo(.arg = value)`, like a designated initializer, and deprecated it in 0.6.3
  for `foo(arg: value)`, which "feels more natural for function invocation"
  ([0.6.3 release post](https://c3-lang.org/blog/welcome-to-c3-version-063/)).
- **Allocators.** Zig passes them explicitly and has "no hidden memory allocations"
  ([overview](https://ziglang.org/learn/overview/)); since 0.15 its `ArrayList` takes one per call. Rust gives a
  second constructor, `Vec::new_in(alloc)` beside `Vec::new()` ([Vec](https://doc.rust-lang.org/std/vec/struct.Vec.html)).
  C3 and Odin default the parameter: `Allocator allocator = mem`
  ([refcount.c3](https://github.com/c3lang/c3c/blob/master/lib/std/core/refcount.c3)),
  `allocator := context.allocator`
  ([core_builtin.odin](https://github.com/odin-lang/Odin/blob/master/base/runtime/core_builtin.odin)).
- **The case against defaults** is Andrew Kelley's: leaving them out "makes all these considerations go away, keeps
  the language smaller", and wrapper functions do the same job
  ([#484](https://github.com/ziglang/zig/issues/484)). Cove has no overloading (spec 8.1), so a wrapper needs a second
  name, as Rust's `new_in` does.

## 3. Cove today

Probed with the release build of main (975b3215):

```cove
int f(int x, int y = 2) { return x + y; }
// a.cove:1:20: error: expected ')' to close the parameter list, found '='

int main() { return f(1, .y = 2); }
// b.cove:2:26: error: expected an expression, found '.'

int main() { int c = 1; return f(c ? 1 : 2, y: 2); }
// d.cove:2:46: error: expected ')' to close the argument list, found ':'

int main() { int y = 0; return f(1, y = 2); }
// compiles: C's assignment, passing 2 and setting y
```

The first three are errors, so either feature can take them without changing a valid program, the rule auto-deref
followed (spec 4). The last is valid C, which is why named arguments cannot be spelled `y = 2`: in a call
`f(1, y = 2)` whose second parameter is named `y`, C's reading and a named reading pass the same value, and only C's
assigns the caller's `y`, so a later read of `y` would silently differ.

The checker already has the place both features hang on. `check_call_arguments` (`src/sema/check_expr.cpp`) checks
every call's arguments against the callee's type and, for a call by name, the callee's declaration, which it uses to
find `[[exact]]` parameters (spec 7.13). A call through a pointer has no declaration. Defaults and parameter names
would come from the same declaration, and so be absent for the same calls.

## 4. Default arguments

### 4.1 Where a default may be

- On trailing parameters: once one parameter has a default, every later one has one, as in C++, C# and C3.
- On a Cove function, a static function or method of an impl, or a generic function, called by name.
- **Not with `...` or `...args`.** C3 lets a parameter after varargs be set only by name; nothing in std needs it.
- **Not in a trait or an impl of one.** A call through a bound in a generic body knows only the trait's function, and
  a call on a concrete type the impl's, so a default in each could differ: C++'s virtual-call trap in another form.
  Kotlin's rule, an impl using the trait's defaults, is the alternative if a need appears.
- **Not where the parameter's type names a type parameter.** A default `T zero = 0` would convert differently in each
  copy, and fail in some; a copy is checked once against its bounds (spec 8.4), and a default would be the one part
  not checked that way.

### 4.2 What a default may be

Options:

1. **A constant** (C#, Odin as documented, the field defaults of Zig and Rust).
2. **Any expression, evaluated at each call** (C++, Kotlin, Ada), with names bound where the function is declared.

Recommendation: **a constant.** The checker writes the default into the caller's C, and the caller's C file does not
see the callee module's statics or its C headers (each module's generated C holds its own C file only,
`.agents/ssot/c-headers.md`), so an expression naming them would need the rules Swift needs, and Cove would have to
print it in another module's terms. A constant whose value Cove knows needs none of that. A default is one of:

- a literal: an integer, floating, character, Boolean or string literal, where a string literal converts to `Str` for
  a `Str` parameter as anywhere else (spec 7.7);
- `nullptr`;
- `{}`, the zero value of the parameter's type, printed as a compound literal of it;
- an integer constant expression Cove evaluates: enumerators, `constexpr` objects, object-like macros and their
  arithmetic, the evaluation `[[exact]]` uses (`constant_value`, `src/sema/check_constant.cpp`), printed as its
  value.

The default is checked against the parameter's type where the function is declared, as an initializer is, including
an `[[exact]]` parameter's rule. A default that names a variable or a function is an error naming the rule. A
non-constant default, such as `#caller_location` or Odin's `context.allocator`, can be added later without changing
this rule's meaning.

### 4.3 Lowering

The checker appends the defaults of the parameters a call leaves out to its arguments, so the generated C is the call
C would have written:

```cove
String name, Error e = String::from("name");
```

```c
auto cove_r3_14__ = std__string__String__from__inline__((struct std__string__Str){ "name", sizeof("name") - 1 }, nullptr);
```

That is the line main's compiler prints today for `String::from("name", nullptr)` (an `inline` function's call goes
to its copy, spec 7.5); with the default, the same line comes from the shorter call.

The function's definition, its prototype and its type are unchanged. So:

- `auto fp = String::from;` has the function's full type, and `fp("name")` is an error, as in C++, C# and D.
- A mock's fake (spec 7.9) has the function's type; calls of a mocked function still get the defaults, since the
  hook is in the callee.
- A C caller of an `[[export]]` function passes every argument.
- The editor's hover shows the declaration as written, defaults included; the index's function types are unchanged.

An argument-count error becomes `'String::from' takes 1 to 2 arguments, but 3 were given`.

### 4.4 Versioning

Each Cove build checks every module of the program and writes its C anew; an object is recompiled when the digest of
its C file or a header it reads changed (`object_is_stale`, `src/backend/cc.cpp`). A changed default changes each
caller's C, so the next build passes the new value everywhere. The C# and Swift concern, callers that keep an old
default, does not arise while Cove libraries are distributed as source, as `lib/std` is.

## 5. Named arguments

### 5.1 Spelling

`f(1, .flags = READ)`, decided by the user on 2026-12-13. It reads like C's designators, `{ .flags = READ }`, which
C programmers know, and it is an error today. Rejected: `flags = READ`, which is C's assignment (section 3).

For the record, since it bears on the decision: C3 used this spelling and moved to `flags: READ` in 0.6.3. In Cove
`flags: READ` is an error today as well (section 3), so it would also be safe; it is one character shorter and
matches C3, Swift and Kotlin, and C# with `:`. The designator spelling matches what Cove's own brace lists already
write, and keeps `:` for `?:`, bit-fields, labels and `x[a:b]`.

### 5.2 Rules

- Positional arguments first, then named ones; each parameter is given at most once.
- **Named arguments in the order the parameters are declared** (Swift's rule, SE-0060). The C call is then the
  arguments as written with the skipped defaults filled in, and nothing is reordered. C leaves the order of
  evaluating arguments unspecified, so reordering would not break a guarantee, but a reader who knows C#, which
  evaluates in written order, could expect one. Any order can be allowed later without changing a valid program.
- A named argument may skip only parameters that have defaults; a skipped parameter without one is an error naming
  it: `'Builder::over' has no default for 'size'; pass it before 'alloc'`.
- A name that is no parameter is an error listing the parameters.
- `self` cannot be named.

### 5.3 Which calls

Calls by name of the same functions that may have defaults. **Not C functions**: their parameter names come from
whichever declaration libclang reads, they may differ between declarations, and glibc's are reserved names such as
`__restrict __format`; N4172 allowed names only when every declaration agreed. Not calls through pointers, and not
function-like macros.

For a trait's function, a named argument uses the trait's parameter names, also where the call resolves to an impl's
function on a concrete type, so a call means the same in a generic body and outside one. The alternative is to
require an impl's functions to keep the trait's names, as `check_impl.cpp` already requires them to keep its
`[[exact]]` marks; std's impls already use the trait's names (`other` in every `equals` and `compare`).

### 5.4 Names become API

Every parameter of a Cove function becomes nameable, as in C3, Odin, Kotlin and C#. std's doc comments already list
each parameter by name under `Parameters:` (docs/conventions.md), so the names are documented API already; renaming one
in std becomes a change that can break callers, and `docs/conventions.md` should say so. Python's `/`, which lets an
author keep names private, is not proposed; it could be added if a real need appears.

### 5.5 Editors

- The index records each named argument as a use of its parameter, so rename (F2) of a parameter edits the calls
  that name it. Rename already refuses when a check of the changed text finds a new error, so a missed call would be
  caught rather than broken silently.
- Change signature (`editors/vscode/signature.js`) matches parameters by name already; it rewrites named arguments
  by name, and a removed parameter with a default needs no argument removed where calls left it out.
- Completion after `.` at the start of an argument offers the callee's remaining parameter names.

## 6. The alternative: options structs

Zig, Rust, C++20 and a C macro idiom pass an options struct with field defaults: `.{ .flags = 0 }`,
`Options { flags: 0, ..Default::default() }`, `f({ .flags = 0 })`, or `#define f(...) f_((struct opts){ .x = 1,
__VA_ARGS__ })`
([Klemens, 21st Century C](https://oreilly.com/library/view/21st-century-c/9781449344382/ch10.html)). Cove can write
`f((Options){ .flags = READ })` today, with every field left out zero. What it lacks is field defaults, which would
change the meaning of every initialization of a C struct with them, a larger change than either feature here, and
still a type per function. Zig's reference warns of their trap: defaults that are valid alone and break an invariant
together ("Faulty Default Field Values", [langref](https://ziglang.org/documentation/master/)). Not recommended;
named arguments with defaults cover the same calls with no new type.

## 7. std

Recommendation: the 18 allocator parameters of section 1 get `= nullptr`, and `sort_stable_with` keeps its order,
callable as `sort_stable_with(people, n, .compare = compare_names)` once named arguments exist. Principle 5 of the
roadmap, explicit allocation, then reads: a module that allocates takes an allocator from the caller, null and left
out meaning the heap. The trade-off is Zig's: a reader of `String::from("name")` does not see the allocator at the
call. A `nullptr` there said only "the heap" too, and `List<int> l = {};` already hides the same choice, so little
is lost.

Another candidate, to be judged in the plan: the `base` of `std::fmt`'s `parse_int` and `parse_uint`, which would
default to 10.

## 8. Cost

Estimated from the checker's present shape, in code lines (no blank lines or comments):

| Part | Defaults | Named arguments |
|---|---|---|
| Parser and AST (`Param::default_value`, a name on an argument) | 10 | 15 |
| Checking the declaration (constant, trailing, trait, type parameter, `...`) | 30 | — |
| Checking a call (fill, match names, order, skips, errors, count message) | 25 | 45 |
| Printing (a constant's value, `{}`) | 10 | — |
| Index (named arguments as uses of parameters) | — | 15 |
| Function-like macro calls refused | — | 5 |
| **`src/` total** | **about 75** | **about 80–90** |
| VS Code extension (rename, change signature, completion) | — | about 40 |

Documents, per CLAUDE.md: a new spec section (7.15 and 7.16, or one section), a rationale page, the tour, the
C-patterns table of `docs/from-c.md`, the README's feature list, `docs/conventions.md` (when to give a default,
allocators last, names as API), `docs/std/` pages of the modules whose functions gain defaults, `make api-docs`, and
a new `.agents/ssot/` area file. No new keyword, so `KEYWORD_CLASSES` and the grammar stay.

## Decisions

The user's answers of 2026-12-13 to the questions of section 9, each as recommended:

1. A default is a constant (section 4.2), not an expression evaluated at each call.
2. Named arguments come in the order the parameters are declared (section 5.2).
3. Named arguments are spelled `.flags = READ`, kept after C3's move to `flags: READ` was known.
4. A named argument to a trait's function uses the trait's parameter names (section 5.3).
5. std's 18 allocator parameters default to `nullptr`, and the roadmap's principle 5 is reworded as section 7 says.
6. Two plans: defaults first, named arguments second.

## 9. Questions for the user

1. **Defaults: constants only** (recommended), or any expression evaluated at each call, as C++ and Kotlin do?
2. **Named arguments: declared order only** (recommended), or any order?
3. **Spelling:** keep `.flags = READ` (decided), knowing that C3 moved from it to `flags: READ`?
4. **Trait functions:** named arguments by the trait's names (recommended), or require impls to keep the trait's
   names?
5. **std:** default all 18 allocator parameters to `nullptr` in the defaults plan (recommended), and reword
   principle 5 as section 7 does?
6. **Plans:** defaults first, named arguments second (recommended), or one plan?
