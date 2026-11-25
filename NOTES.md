# Notes

Working notes on where the Cove compiler stands, what was decided along the way, and what is left. The authoritative documents are [docs/spec.md](docs/spec.md) (the language) and [CLAUDE.md](CLAUDE.md) (architecture and conventions); the full reasoning for each feature is in its plan under [plans/implemented/](plans/implemented/). This file collects the decisions and lessons that are otherwise spread across them.

## Status

Every feature the spec defines works end to end: modules with cyclic imports, the C23 core, impl blocks and traits, auto-deref on `.`, struct composition with member promotion, must-use return values, multiple return values and generic functions, structs and impls, with trait bounds and the operator traits of `std::ops`, impls on built-in and pointer types, and const methods, whose `self` is a pointer to `const`. Each lowers to plain C23 that is handed to a C compiler. The test suite has 342 cases (`make test`), and the tour's programs, including the section 9 program, compile and run as tests, and every whole-file example in the user documents compiles, and `make docs` builds the documents into a website, and CI builds and tests the container images on pull requests and pushes to main and publishes them for a version tag (`.github/workflows/ci.yml`). The standard library (`lib/std/`, [README](docs/std/README.md)) has `std::libc` with the fourteen common C headers, a `std::libc::<topic>` module per header group, and `std::io`, a readable API of its own over `stdio.h`: `io::File` with fifteen methods, `io::open_file` with an enum for the mode, and shortcuts to the standard output, returning `std::error`'s `Error` after their values and passing on only `FILE`, `stdin`, `stdout`, `stderr`, `EOF` and `size_t` of `stdio.h`, and `io::Error`; and `std::ops`, the operator traits `Eq`, `Ord`, `Add`, `Sub`, `Mul` and `Div`. `std::string` has the view `Str` and the owning, null-terminated `String`, which allocates from a `std::mem` allocator and reports `OUT_OF_MEMORY` through `std::error`, and `std::text` has `utf8` and `ascii` over them. `std::error` has `Error`, a code and a domain, the error convention std modules follow. `std::mem` has the `Allocator` interface and `mem::heap`, and `std::mem::arena` a bump allocator with a vector builder. `std::vec` has the containers `Vec<T>` and `SmallVec<T, C>`. `std::pool` has 32-bit typed handles and slot pools. A string literal converts to `std::string::Str` where one is wanted (spec 7.7). `cove test` builds a project's `[[test]]` functions, in `*_test.cove` files beside the code, into one program and runs each in a process of its own (spec 7.8), and `std::test` has the checks, which the compiler reports with their file, line and text, and `test::mock` and `test::unmock`, which replace a function through compiler-generated hooks in debug test builds, while a test file reaches every module's statics (spec 7.9); std's behaviour tests live in `tests/std`, which `make test` runs with `cove test` in debug, in release and in release with asserts, while `tests/run` keeps the compiler's own tests.

| Feature | Plan | Merged |
| --- | --- | --- |
| Scaffold: import pre-pass, lexer, two-pass parser, C backend | (none) | initial commits |
| Type checker: semantic types, auto-deref, must-use | [type-checker.md](plans/implemented/type-checker.md) | `feature/type-checker` |
| Impl blocks and traits | [impl-blocks-and-traits.md](plans/implemented/impl-blocks-and-traits.md) | `feature/impl-blocks-and-traits` |
| Struct composition | [compose.md](plans/implemented/compose.md) | `feature/compose` |
| `std::libc` by topic (`std::libc::io`, `std::libc::string`, …) | [libc-submodules.md](plans/implemented/libc-submodules.md) | `feature/libc-submodules` |
| Re-exports: `export import a::b;` | [reexports.md](plans/implemented/reexports.md) | `feature/reexports` |
| Selective re-exports: `export import a::b { n };` | [selective-reexports.md](plans/implemented/selective-reexports.md) | `feature/selective-reexports` |
| `std::io`: `stdio.h` with methods on `FILE` | [std-io.md](plans/implemented/std-io.md) | `feature/std-io` |
| Inlining: `inline` and `[[inline]]` | [inlining.md](plans/implemented/inlining.md) | `feature/inlining` |
| Named variadic parameters: `...args` and forwarding | [named-varargs.md](plans/implemented/named-varargs.md) | `feature/named-varargs` |
| No C file for a module with nothing to compile | [skip-empty-modules.md](plans/implemented/skip-empty-modules.md) | `feature/skip-empty-modules` |
| A lasting header cache for `cove run`, fewer macro probes | [cold-header-reads.md](plans/implemented/cold-header-reads.md) | `feature/cold-header-reads` |
| `std::io` API of its own: `io::File`, `io::open_file`, a listed re-export | [std-io-api.md](plans/implemented/std-io-api.md) | `feature/std-io-api` |
| Pruning stale build files | [prune-stale-objects.md](plans/implemented/prune-stale-objects.md) | `feature/prune-stale-objects` |
| Generics, part 1: generic functions and structs, explicit type arguments | [generics.md](plans/implemented/generics.md) | `feature/generics` |
| Generics, part 2A: generic impls, impls on one instance, type parameters on impl functions | [generic-impls.md](plans/implemented/generic-impls.md) | `feature/generic-impls` |
| Generics, part 2B: bounds, operator traits, trait impls for every instance, type parameters on trait functions | [generic-bounds.md](plans/implemented/generic-bounds.md) | `feature/generic-bounds` |
| Generics, part 2C: impls on built-in and pointer types, trait impls for C structs in any module | [builtin-impls.md](plans/implemented/builtin-impls.md) | `feature/builtin-impls` |
| Null-safe access: `??` and `?.` | [null-safe-access.md](plans/implemented/null-safe-access.md) | `feature/null-safe-access` |
| Const methods: `int len() const` | [const-self.md](plans/implemented/const-self.md) | `feature/const-self` |
| `std::error`: `Error`, a code and a domain, and the error convention | [std-error.md](plans/implemented/std-error.md) | `feature/std-error` |
| `std::io` errors as values: `io::Error` after each result, `read_exact` | [std-io-errors.md](plans/implemented/std-io-errors.md) | `feature/std-io-errors` |
| `std::mem`: the `Allocator` interface, `mem::heap`, `std::mem::arena`'s `Arena` and `Builder<T>` | [std-mem.md](plans/implemented/std-mem.md) | `feature/std-mem` |
| `std::vec`: `Vec<T>` and `SmallVec<T, C>`, growing through one `grow()` | [std-vec.md](plans/implemented/std-vec.md) | `feature/std-vec` |
| `std::pool`: 32-bit typed `Handle<T>` and the slot pool `Pool<T>` | [std-pool.md](plans/implemented/std-pool.md) | `feature/std-pool` |
| `std::string` on std's allocators and errors | [string-update.md](plans/implemented/string-update.md) | `feature/string-update` |
| `[[inline]]` on generic calls: an always-inline copy | [generic-inline.md](plans/implemented/generic-inline.md) | `feature/generic-inline` |
| `std::string`'s faster `append` and `append_byte`, growth rounded to `malloc`'s chunks | [string-append.md](plans/implemented/string-append.md) | `feature/string-append` |
| `cove test`: `[[test]]` functions in `*_test.cove` files, `std::test`, std's tests in `tests/std` | [cove-test.md](plans/implemented/cove-test.md) | `feature/cove-test` |
| Mocks and white-box tests: `test::mock`, `test::unmock`, statics reached from test files, the module with `main` | [test-mocks.md](plans/implemented/test-mocks.md) | `feature/test-mocks` |

## What is left

1. **C headers through libclang**: phases 1 to 5 done ([c-header-import.md](plans/implemented/c-header-import.md), [c-header-visibility.md](plans/implemented/c-header-visibility.md), [c-header-macros.md](plans/implemented/c-header-macros.md), [c-struct-features.md](plans/implemented/c-struct-features.md), [c-header-cache.md](plans/implemented/c-header-cache.md)). The frontend now reads the headers' typedefs, functions, variables and struct members; phase 2 added visibility (spec 2.2, 2.4), must-use (spec 6.1) and `m::name` for C names; phase 3 typed object-like macros; phase 4 lets impls and `compose` take C structs; phase 5 keeps what was read in a cache. What remains:
   - strict visibility's private files are a naming convention: glibc's `errno.h` defines most `E…` constants in `linux/` and `asm-generic/` headers, which are not private, so a strict module's `m::ENOENT` does not resolve (a bare `ENOENT` still works as a macro);
   - the header cache (`<c dir>/cove-c-headers.cache`) is all or nothing: editing any header, or changing a module's header list, reads every context again, and a header that appears earlier on the search path is not noticed;
   - trait signatures match leniently wherever a type the frontend cannot see is involved;
2. **Preprocessor gaps.** Preprocessor lines pass through without being interpreted. A type definition that uses a macro the `.cove` file defines (an array size, say) fails to compile from the shared `cove_types.h`, and `#if` around declarations is ignored by the frontend. A header's macro works there, since `cove_types.h` follows every `import c` header. File-scope `#include`s in a `.cove` file are not read yet (c-header-import.md question 4); that needs a plan of its own, because the headers are read before parsing and the import pre-pass does not see those lines.
3. **Spec section 9 open questions.** These are language-design decisions and stay open until decided explicitly:
   - private impl members: today every impl function gets a prototype in its module's header;
   - trait extensions: default method bodies, trait objects;
   - implicit upcasting (`Circle *` to `Shape *`) and an explicit container-of for downcasting;
   - pointer composition (`compose T *p;`), which is a parse error today;
   - `??=`, null-coalescing assignment, which is a parse error today.
4. A `[build] path` key for project-local module directories.
5. **A later LLVM IR backend** could replace the C backend with identical semantics. Nothing is planned for it.
6. **A clash with a `std::io` method is reported at `std::io`'s line:** a user's `impl FILE` that defines `write` gets "'struct _IO_FILE' already has a function named 'write' (spec 3.2)" at `lib/std/io.cove`, not at the user's own impl.
7. **Literals as `Utf8`** (future item, user decision 2026-11-21). With [plans/implemented/std-strings.md](plans/implemented/std-strings.md) and [plans/implemented/str-literals.md](plans/implemented/str-literals.md) implemented, a string literal converts to `std::string::Str` where one is wanted, but not to `std::text::utf8::Utf8`, since that would skip `utf8::validate`; `utf8::validate("…")` is the way. A later change could convert a literal to `Utf8` after checking its bytes at compile time. That needs Cove to decode the literal's escapes, and a literal with a string macro piece (`"%" PRId64`) still could not be checked, so it would keep needing `validate`.
8. **Types that cannot be copied** (future item, user decision 2026-11-22). A self-relative reference, `struct Rel32<T> { int32_t off; }` holding an offset from its own address as Goose's `T&<u32>` does, halves the memory of pointer-heavy structures and compiles to a load and an add, but Cove cannot keep it valid: copying the struct (`N copy = pair[0];`) or calling `get()` on a temporary (copied into `(struct T[1]){ x }`, spec 3.4 step 6) silently gives a wrong pointer. Std offers pool-relative handles instead (`std::pool`'s `Handle<T>`, used as `pool.at(h)`), which copy freely. Language support would be a type that can be built only in place and never copied (no assignment, by-value passing or return, and no temporary receiver copy), which would also serve intrusive lists and other values that point into themselves. Revisit when more than one use appears.
9. **Integer generic parameters stay deferred** (user decision 2026-11-22, confirming 2026-11-12). They would give one `SmallVec<T, N>` for every capacity; a vector with 8 elements inline measured 3.5x faster than a heap vector on many small lists, but only 1.76x with 4, so std cannot pick one capacity for everyone. Until they come, as a plan's choice open to change, std carries the capacity in a type argument and reads it with `sizeof`: `struct Cap8 { char n[8]; }` and `struct Small<T, C> { uint32_t len; uint32_t cap; union { T small[sizeof(C)]; T *heap; }; }`, which works today. Adding them needs a frontend constant evaluator, instances identified by value (`Small<int, 8>` is `Small<int, 4+4>`), parentheses around a `>` in an argument, and a choice of syntax (`<T, size_t N>` or `<T, const N: size_t>`); estimated at 500–900 lines of `src/`.
10. **gcc warns on correct `SmallVec` code** (known gap, user decision 2026-11-22). With optimization, gcc 13's `-Warray-bounds` can report an index past the inline capacity of a `SmallVec` that is on the heap, so `-Werror` stops that build unless `-Wno-array-bounds` is given. clang 18 does not warn, and `tests/std`'s release runs, which are `-O2`, hit it in none of their tests.

## Decisions

### Settled

These are recorded in CLAUDE.md under "Decisions already made".

- Symbols are mangled with `__` separators (`net__http__Request__new`), and a name declared in Cove may not contain `__`, while a name from C may (`__builtin_expect`). `main` is never mangled.
- Methods take an implicit `self` of type `T *`, or `const T *` in a const method (`int len() const`); `static` inside impls means "no self", not private.
- Trait impls follow an orphan rule; inherent impls may live in any module (extension methods).
- `compose` follows Go's embedding rules: the shallowest depth wins and same-depth clashes are errors on use. There is no overriding and no implicit upcasting in v0.
- Struct, union, enum, impl and trait definitions end at `}`, and declarators after a named struct body are rejected.
- Auto-deref on `.` applies at any pointer depth. This closed what used to be a spec open question (now section 9).
- Arrays do not decay for `.`: `arr.x` is an error, because a future `arr.m()` should mean a method on the array, not on its first element.
- Object-like macros are typed (spec 2.4, user decision 2026-11-17): one whose expansion is an expression has the C type of that expansion (`stdout` is `FILE *`, `NULL` is `void *`), so `.` auto-derefs it (`stdout.x` → `stdout->x`); function-like macros are C, not Cove: `.` on their result is plain C.
- A method call on a receiver that is not an lvalue copies it into a one-element array compound literal, `(struct T[1]){ x }`. A compound literal lives until the end of its block, which covers the full expression. Chains like `v.scale(2).scale(0.25f)` need nothing extra because the inner call returns a pointer.
- Source files use LF line endings; a file containing a carriage return is rejected when loaded (spec 7.1), and the lexer has no `\r` handling.
- Module names have a namespace of their own and are looked up only before `::`, where a module wins over a type or trait of the same name; a bare name never refers to a module, and one that only a module has is left to the C compiler (spec 2.5). A module name and a selectively imported name may match (`import a::b { b };`), but selectively imported names still clash with the module's own declarations.
- Renaming an imported name uses the brace list: `import a::b { n as z };` binds `b::n` unqualified as `z` only, and `z` stands for it wherever the listed name could (spec 2.5). There is no `from … import` form.
- C header visibility (spec 2.2, 2.4, 2.5): what a module can use is separate from what it exposes. Its own `import c` headers are read after the headers of every module it imports, directly or not, so they may rely on them (`jpeglib.h` on `stdio.h`); it exposes only what its own headers bring beyond those, and sees its own and its direct imports' exposed names. `m::name` reaches a C name or macro m exposes, when m declares no `name`; names starting with `__` are not made visible, and pass through to C when used; `import c "h" { __foo };` makes a listed `__` name visible like the header's others, and only `__` names may be listed, with no `as`. In a module of the source root, a header makes visible only its own declarations and those of the private files it reaches through private files (a `bits` directory, a leading `_`, the header's own name), so `stdio.h` does not bring `size_t`; `[build] c_visibility = "transitive"` or `--c-visibility transitive` (the command line wins) restores C's meaning. Modules from `COVE_PATH` and the system directory always use C's meaning, so `std::libc` still exports everything its headers bring (user decision, 2026-11-14).
- pkg-config packages (spec 2.4, [pkg-config.md](plans/implemented/pkg-config.md)): `import c "png.h" pkg "libpng";` is its own clause after `link`, and a package takes the place a `link` library would have in the link order. Its flags come from a `[pkg.<name>]` table in `cove.project` (keys `cflags` and `ldflags`), which replaces pkg-config for that package, else from pkg-config, run once with `--cflags` and once with `--libs` per package per run; `$PKG_CONFIG` picks the tool.
- Const methods (spec 3.1, user decisions 2026-11-22): `const` after a method's parameter list, as in C++, makes `self` a `const Self *`, in impls and traits; a method that is not const called on a `const` receiver is a Cove error with a hint, while a copy of a receiver that is not an lvalue takes any method; an impl's method has the trait's constness exactly; `const` on a static function is an error; the `std::ops` traits' functions are const, so an operator passes each operand by address when it is an lvalue qualified at most `const`. `volatile` and `_Atomic` receivers, and a bound's method that is not const on a `T` whose type argument brings `const`, stay with the C compiler (spec 9, Decided: const self).
- Const by default was considered and deferred (spec section 9).

### Generics (decided 2026-11-12 and 2026-11-21)

1. **The user's decisions:** monomorphization, one C copy per list of type arguments, never type erasure (2026-11-12); generic functions and structs with explicit type arguments, bounds in part 2, and type inference, integer parameters, specialisation and default type arguments deferred (2026-11-12); the call syntax `f<int>(x)`, so the parser knows which names are generic functions (2026-11-21); bodies checked once, as in Rust, so a part 1 body only copies, assigns, addresses and sizes a `T` (2026-11-21); impls on built-in types allowed, in part 2 (2026-11-21); a `static` copy in each module that uses it, so the C compiler can inline without LTO (2026-11-21).
2. **Defaults the user accepted (2026-11-21):** generic impls move to part 2; typedefs are transparent in type arguments and qualifiers count; any conversion between a `T` and another type is an error in a generic body; generics are spec section 8 and open questions section 9; a new instance struct changes `cove_types.h`; an inline copy that calls a generic stayed an error until part 2A (item 6).
3. **Copies are found while the C is printed** (spec 8.5): the backend's `Instances` registry substitutes the type arguments of the copy being printed, so there is no separate instantiation pass. A type argument may nest at most 32 levels, which ends a generic that instantiates itself with ever deeper arguments.
4. **An array is never a type argument**, nor part of one, since semantic types do not keep array sizes; a pointer to the element is.
5. **The `src/` budget** was set by the user to the size reached after simplifying and the audit fixes (2026-11-21): 1,428 inserted and 1,307 net lines. The macro gap (a using module's `#define`s apply to copies) stays a documented known gap, also by the user's decision.
6. **Generic impls (2026-11-21):** impls on one instance are included, and the instance's function hides the generic impl's of its name, program-wide and inside copies, with the generic one's signature; type parameters on impl functions are included; an inline copy may call a generic, its header holding guarded copies. The `src/` budget became the size after behaviour-preserving cuts, by the user's decision (cut, then raise); the final numbers are in the plan's Implementation Notes.
7. **Bounds and operator traits (2026-11-21):** bodies are checked once against bounds, as in Rust; the six operator traits live in `std::ops` and are recognised by module and name; built-in types satisfy them as C defines its operators and keep C's operator in their copies; a struct satisfies one by an impl found anywhere in the program, and its operators lower to direct calls of the impl's function in generic and ordinary code alike; the left operand is passed by address when it is a modifiable lvalue, else copied (since const methods, 2026-11-22, both operands go by address when they are lvalues qualified at most `const`); a bound on a struct is repeated by whatever names it with a type parameter; trait impls for every instance, with an instance's own impl winning; type parameters on trait functions, matched by number and bounds. The `src/` budget was again raised to the size after behaviour-preserving cuts (user decision); the numbers are in the plan's Implementation Notes.
8. **Impls on built-in and pointer types (2026-11-21):** an impl may attach to an unqualified built-in arithmetic type or an unqualified pointer type (spec 3.8), named as a type name or by a typedef, and gets plan A's type symbol, so impl lookup, trait conformance and bounds work unchanged; an impl on a pointer level wins over auto-deref, outermost first, for calls only; any module may implement a trait for such a type or a C struct, once per trait and type program-wide, and `std::ops` traits only for C structs. The `src/` budget was raised to the measured size, keeping the static-function hint and the strict check of allowed pointees (user decision); the numbers are in the plan's Implementation Notes.

### Impl blocks and traits (decided 2026-11-07)

1. **Impl targets:** structs declared in a Cove module, named by tag or by a typedef that denotes exactly that struct (`typedef struct Vec2 V; impl V`, `V::new()`). Unions and typedefs of other types are rejected. C structs became impl targets in phase 4 (spec 3.7), and built-in and pointer types, named directly or by a typedef, in part 2C (spec 3.8).
2. **`p->m()`** is an error that suggests `.`, because `->` keeps its C meaning.
3. **`[[discardable]]` on a trait's function declaration** has no effect and draws a warning; the impl's own function decides must-use.
4. **`Tr::m(p, args)`** requires `p` of type `T *` exactly, with no auto-deref and no implicit `&`. This is strict on purpose and easy to relax later.
5. **Scope:** an impl's functions can be called only where its module is the current module, directly imported, or re-exported by a directly imported module. Spec 3.5 was reworded so it no longer claims they are "available wherever the type is".
6. **Qualified paths** may be module-qualified on both sides (`geo::Vec2::geo::Default::zero()`). `T::f` and `x.m()` need only the impl's module imported, not the trait's.
7. **`_Generic` receivers:** a method call on a struct-typed `_Generic` selection is an error, because silently mutating a copy is a trap. It can be relaxed later.
8. **Lookup by kind:** `x.m()` considers only methods and `T::f` only static functions, as spec 3.4 says. A function of the other kind neither hides one of the right kind nor counts toward ambiguity.

### Composition (accepted 2026-11-10, provisional)

These defaults were accepted as they stand, to be revisited once there is more experience with how Cove behaves. CLAUDE.md lists them as scaffold choices, not settled design.

1. `p->x` on a promoted field is an error that suggests `.` or the full path, consistent with `p->m()`.
2. Each designator is looked up like `.` in the type the previous one reached, so `.pos.x = 1` and promoted fields at any depth work in initializers.
3. A union cannot compose, and a union cannot be composed.
4. The fields of C11 anonymous members count as depth 0, as in C, and a `compose` inside an anonymous member promotes into the enclosing struct.
5. `compose V base;` is accepted when `V` denotes an unqualified Cove struct, including a typedef of an anonymous struct. That is looser than impl targets, which need a named struct.
6. A field and a method with the same name at different depths: the shallower one hides the deeper, with no error. Spec 3.4's same-name error applies only to a struct's own fields.
7. `offsetof` and other macros see the C layout: `offsetof(Circle, base.x)` works and `offsetof(Circle, x)` does not.
8. A C struct with a definition can be composed (phase 4); an opaque one cannot.
9. `compose` is allowed in a block-scope struct, but that struct cannot have impls.
10. A promoted method from a module that isn't imported is not a candidate, so the search continues. This means adding an import can change what `c.m()` calls, as with extension methods. The alternative is to let an out-of-scope method block the name at its depth.
11. A positional value after a promoted designator (`{ .x = 1, 2 }`) is an error, because C would silently put `2` into `base.y`.
12. A designator that names a method, or a member a Cove struct doesn't have, is a Cove error.
13. A temporary receiver copies only the composed field: `(struct Shape[1]){ make().base }`.
14. The syntax is strictly `compose <type> <name>;`, with no qualifiers, attributes, several fields, bit-fields, arrays or initializers.
15. Mixing rule: whole-initializing any composed field on a promoted name's path conflicts with that promoted name. An explicit path (`.base = {…}, .base.x = 1`) keeps C's override meaning.

### C structs in impls and compose (decided 2026-11-13 and 2026-11-17)

1. **The user's decisions:** an impl block may attach to a C struct, and `compose` may take one (2026-11-13); the orphan rule, the symbol names and Cove typedefs of C structs as targets (2026-11-17); any module may implement a trait for a C struct (2026-11-21). Spec 3.7 describes them.
2. **Orphan rule:** a C struct belongs to no module. The rule of 2026-11-17 put `impl Tr for T` with a C struct `T` in `Tr`'s module, which kept a C struct from implementing `std::ops`'s traits. Since 2026-11-21 any module may hold it, `std::ops` traits included, and a whole-program check allows one impl per trait and struct, so two libraries that implement one trait for `struct tm` are reported when linked into one program.
3. **Symbol names:** `<impl module>__<T>__m`, `T` as the impl writes it without `struct` or a module (`io__ext__FILE__line`). The impl's module is the only namespace Cove owns for a C struct, so the names never clash with the C library's symbols or start with a reserved identifier.
4. **Targets:** a C typedef the module sees, possibly `m::name`, that denotes an unqualified struct; `struct X` for a tag a header declares; or a Cove typedef whose chain of plain typedefs ends at either. The struct may be opaque, since methods take a pointer.
5. **`Self`** prints as the first impl collected spells the struct, in every impl of it: all impls of one struct share one symbol, and every header is in `cove_types.h`, so the spelling is valid C everywhere.
6. **Calls** need only the impl's module in scope (spec 3.5); there is no rule that the C struct be visible where the call is.
7. **Macro members** (POSIX `sa_handler`) are not promoted through a composed C struct; the lookup reports no member, and the full path works.
8. **Brace lists of C structs** are not followed: a C struct holds only C types, so no promoted designator can appear in its list.

### Scaffold choices outside the spec

- Importing the same module twice in one file is an error.
- Preprocessor lines inside impl and trait bodies pass through in place.
- The rule against mixing promoted and whole-field designators stops at an array index that is not an integer literal, such as a macro.

## Lessons and fixes worth remembering

- **gcc 13 in `-std=c2x` mode reports `__STDC_VERSION__` as `202000L`,** below C23's `202311L`, even though it supports `nullptr`. Keying the prelude on `__STDC_VERSION__` made it override the real `nullptr`. The prelude now uses `COVE_PRE_C23`, which is keyed on the compiler version. The C23 enum test was removed while the toolchain was gcc 11 and restored after the upgrade to gcc 13.3.
- **A struct definition with no trailing `;`:** after `struct X { … }`, the specifier loop used to swallow the next declaration. It now stops after a named tag definition, which is what lets definitions end at `}`.
- **Non-fatal lexer errors** used to let a build succeed. The driver now checks the error count after loading the program and after the frontend.
- **Type ordering counted pointer members as by-value uses** (fixed in the compose branch). Two structs that only pointed at each other were reported as containing each other, and every by-value cycle error printed twice. A member's type now counts as by-value only where its declarator uses it by value, and a struct that contains itself (`struct S { S me; }`) is a Cove error.
- **Name-only impl lookup contradicted spec 3.4** (fixed in the impls branch). An inherent static function hid a trait method from `x.m()`, and the reverse happened for `T::f`. The plan had not flagged this; the audit caught it.
- **Designated initializers with array indexes** bypassed the composition mixing rule until the second audit round of the compose branch.
- **The audit loop has to re-audit after fixes** until a round comes back clean, capped at three rounds. In the compose branch the worker stopped after fixing round 1, and the next round found four more blocking issues.
- **Vim swap files** got committed by accident once (`tests/run/traits/.main.cove.swp`) and were removed from that branch's history. Stage files by name, never with `git add -A`.
- **A tag that was only named became a type name** (fixed in the tag-namespace branch). The parser made every `struct X` a type name, so after `struct stat st;` the call `stat(…)` no longer parsed. The resolver let a local or parameter named `Point` capture `struct Point`, which then printed unmangled. Now only a definition or `struct X;` makes a type name, and the resolver keeps block-scope tags in a map of their own, as C keeps tags apart.
- **Modification times are not monotonic under WSL2.** Hyper-V time sync steps the wall clock back by about 0.65 s roughly every 32 s, so a file written just after a step looks older than one written just before. The timestamp rule of incremental builds missed edits that way, and `test_incremental.sh` failed about once in 25 runs. Objects are now kept or compiled by a digest of their inputs' contents (`obj/<module>.sum`), and the test compares times only for equality.
- **libclang's saved ASTs are no cache.** Loading a saved translation unit takes under 6 ms, but visiting it deserializes declarations lazily and costs about 80 % of parsing the headers again (std::libc 11 ms against 13 ms, GTK 3 115 ms against 155 ms), so the header cache stores the reader's own results instead (c-header-cache.md).
- **An empty C file is not free:** each one includes `cove_types.h` and so every C header of the program, about 16 ms per file. Twelve `std::libc::<topic>` imports cost 0.2 s until modules with nothing to compile stopped getting a `.c`: a warm single-file build of them went from 0.256 s to 0.070 s, against 0.073 s to 0.067 s for `import std::libc;`, and `cove run` from 0.355 s to 0.180 s (skip-empty-modules.md).
- **Cold header reads are not shared across modules.** Parsing the twelve `std::libc::<topic>` contexts in twelve threads took 120–126 ms against 83–85 ms one after the other, and reparsing a context with a precompiled preamble saved 1–2 ms of 11 ms, so each context is still parsed on its own (cold-header-reads.md). One translation unit for every module would change what a header declares and which header brings a file, so it was not tried.

## Known bugs

Found on 2026-11-22 while planning `cove test` and mocks, unless an entry gives another date; none is fixed, and no plan covers any of them.

- **An exported `constexpr` object does not build.** `constexpr int CAP = 4;` in `lib.cove` puts `extern const int lib__CAP;` in `lib.cove.h` and `constexpr int lib__CAP = 4;` in `lib.c`. gcc 13 rejects the pair ("underspecified declaration of 'lib__CAP', which is already declared", "static declaration follows non-static declaration"), since `constexpr` gives internal linkage (C23 6.2.2). clang 18 has no `constexpr` at all ("unknown type name 'constexpr'"), so there the fix may be a documented compiler requirement instead.
- **`CC=clang make test` fails `std_libc` and `std_libc_topics`** on `feature/string-update` at `46c1edd`, through `-Wformat-nonliteral`; gcc passes them.
- **A literal converted to `Str` breaks a function-like macro's argument.** With `#define SET(e) ((void)(e))`, `SET(s = "ab");` for a `Str s` prints the compound literal `(struct std__string__Str){ "ab", sizeof("ab") - 1 }` unparenthesized, so the preprocessor reads its comma as a second argument ("macro "SET" passed 2 arguments, but takes just 1"). Parenthesizing the compound literal should fix it (not tried).
- **The ambiguous-trait-method hint is unusable for two traits of one name.** Two traits named `Show`, from two modules, both implemented for `int`, report "(Show, Show); call it as 'Show::show(p)' or 'Show::show(p)'": the names are not qualified, and `Tr::m(p)` cannot be called on a built-in (a known gap the hint still recommends).
- **An exported array of unknown size is never declared in its module's header.** `const int table[] = {1, 2, 3};` in `lib.cove` gets no declaration in `lib.cove.h` (`emit_declarations` in `src/backend/emit_c.cpp` skips it), so a module that uses `lib::table` fails in C with "'lib__table' undeclared" (found 2026-11-24 by test-mocks' audit, reproduced on main at `e09aa22`). test-mocks declares one as `extern T name[];`, but only for a static a test file reaches; the same line for every exported one should fix it.

## Working conventions

- Each feature goes through `/plan` and then `/implement`. A plan is committed to main before its worktree is created, implementation happens on `feature/<slug>` in `.worktrees/<slug>`, and the plan moves through `plans/in-progress/` to `plans/implemented/`.
- Questions the spec doesn't answer are put to the user with a default and a recommendation, and the answers are recorded in the plan's Decisions section before implementation starts.
- Spec section 9's open questions are never resolved silently.
- Branches are merged by the user, never pushed or merged by Claude, and only the user pushes a version tag, which publishes the images.
- Commit messages follow the commit skill: a title of at most 80 characters, a prose body, and no prefixes or trailers.
