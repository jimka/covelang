# Impls and traits

Orphan rule for trait impls, inherent impls in any module; impls and `compose` take C structs; trait impls for C structs, built-in and pointer types in any module, one per trait and type; `std::ops` only for C structs.

## Decisions

Trait impls follow an orphan rule; inherent impls may live in any module (extension methods). Impls may attach to C structs and `compose` may take one (user decision, 2026-11-13); any module may implement a trait for a C struct, a built-in type or a pointer type, with at most one impl per trait and type program-wide, and `std::ops` traits only for C structs, since C defines the operators of arithmetic and pointer types (user decisions, 2026-11-21, replacing 2026-11-17's trait-module rule); the functions are named `<impl module>__<T>__m`, `T` as the impl writes it for a C struct (spec 3.7, 3.8).

## Details

From the impl-blocks plan (decided 2026-11-07) and the C-struct phase (decided 2026-11-13 and 2026-11-17).

- **Impl targets:** structs declared in a Cove module, named by tag or by a typedef that denotes exactly that struct (`typedef struct Vec2 V; impl V`, `V::new()`). Unions and typedefs of other types are rejected. C structs became impl targets in phase 4 (spec 3.7), and built-in and pointer types, named directly or by a typedef, in part 2C (spec 3.8).
- **`p->m()`** is an error that suggests `.`, because `->` keeps its C meaning.
- **`[[discardable]]` on a trait's function declaration** has no effect and draws a warning; the impl's own function decides must-use.
- **`Tr::m(p, args)`** requires `p` of type `T *` exactly, with no auto-deref and no implicit `&`. This is strict on purpose and easy to relax later.
- **Scope:** an impl's functions can be called only where its module is the current module, directly imported, or re-exported by a directly imported module. Spec 3.5 was reworded so it no longer claims they are "available wherever the type is".
- **Qualified paths** may be module-qualified on both sides (`geo::Vec2::geo::Default::zero()`). `T::f` and `x.m()` need only the impl's module imported, not the trait's.
- **Lookup by kind:** `x.m()` considers only methods and `T::f` only static functions, as spec 3.4 says. A function of the other kind neither hides one of the right kind nor counts toward ambiguity.
- **One table of a type's functions (plan choices of `impl-resolution-one-source`, 2026-12-21):** `TypeFunctions` in `src/sema/impls.h`, filled once after collection, answers which function a type uses for a name, inherent or of a trait, for the checker, the backend, the editor index and the API reference alike (`functions_of`); a type's own impls come first, then its shared symbol's (an instance's generic, a C tag's declaration in another C file), hidden by name and kind for inherent functions and whole per trait; a shared symbol gives all its functions, so a C tag declaration's static functions reach its definitions through `T::f` (user decision 2026-12-21).
- **The user's decisions:** an impl block may attach to a C struct, and `compose` may take one (2026-11-13); the orphan rule, the symbol names and Cove typedefs of C structs as targets (2026-11-17); any module may implement a trait for a C struct (2026-11-21). Spec 3.7 describes them.
- **Orphan rule:** a C struct belongs to no module. The rule of 2026-11-17 put `impl Tr for T` with a C struct `T` in `Tr`'s module, which kept a C struct from implementing `std::ops`'s traits. Since 2026-11-21 any module may hold it, `std::ops` traits included, and a whole-program check allows one impl per trait and struct, so two libraries that implement one trait for `struct tm` are reported when linked into one program.
- **Symbol names:** `<impl module>__<T>__m`, `T` as the impl writes it without `struct` or a module (`io__ext__FILE__line`). The impl's module is the only namespace Cove owns for a C struct, so the names never clash with the C library's symbols or start with a reserved identifier.
- **Targets:** a C typedef the module sees, possibly `m::name`, that denotes an unqualified struct; `struct X` for a tag a header declares; or a Cove typedef whose chain of plain typedefs ends at either. The struct may be opaque, since methods take a pointer.
- **`Self`** prints as the struct's header names it (`TagInfo::name`: `struct tm`, or `div_t` for a struct named only by a typedef), in every impl of it: all impls of one struct share one symbol, and a module may name a C struct only where its C file declares it, so that spelling is valid in every module's C (module-c-visibility, 2026-11-30; it was the first impl's spelling while every header was in `cove_types.h`).
- **Calls** need only the impl's module in scope (spec 3.5); there is no rule that the C struct be visible where the call is.
- **`Tr::m(p)`** takes a pointer to any impl target; a pointer to a type parameter is an error that points to `p.m()` (plan choice of checker-c-rules, 2026-12-02).

## Known gaps

- Impl blocks attach to structs declared in Cove modules (named by tag or by a typedef that denotes exactly that struct) and to C structs named by a C typedef, a Cove typedef of one, or `struct tag` (a struct named only by its tag has no `T::f` form outside its impls) and to built-in and pointer types (spec 3.8; their static functions are called as `Self::f()` or through a typedef), `->` cannot call methods, `[[discardable]]` on a trait declaration has no effect and is warned about, `Tr::m(p)` needs `p` of type `T *` exactly, a method call on a struct-typed `_Generic` selection is an error, and preprocessor lines inside impl and trait bodies pass through in place: scaffold choices the spec does not cover.
- Trait signatures match leniently where a type the frontend cannot see is involved.
