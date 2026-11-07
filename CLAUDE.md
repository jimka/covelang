# Cove (covelang)

Cove is a C dialect: C23 plus modules, impl blocks and traits, auto-deref on `.`, struct composition with member promotion, and must-use return values. Every feature is compile-time sugar that lowers to plain C with no runtime.

- `docs/spec.md` is the authoritative language specification. Read the relevant section before implementing or changing a feature, and update the spec in the same change when behaviour changes.
- `docs/tour.md` is the user guide. Keep its examples compiling as features land.

## Building and testing

- `make` builds `build/debug_checked/cove` (clang++ C++20, clang-tidy as an error gate, ASan/UBSan). `make PROFILE=release` builds optimized. The Makefile is a copy of `~/cpp/_helper/Makefile`, kept in-repo so the repo builds on its own.
- `make test` runs `tests/run.sh`: each `tests/run/<name>/main.cove` must print its `expected.txt`; each `tests/errors/<name>/main.cove` must fail with the text in `expect`; each `tests/diagnostics/<name>/main.cove`, run through `cove emit` with the options in an optional `flags` file, must print exactly the diagnostic lines in `expected.txt` (paths relative to the test directory) and fail only if one of them is an error; `tests/deps/*.expected` checks `cove deps`.
- CLI: `cove deps|emit|build|run [-Werror] <file.cove>`, see `cove help`.

## Architecture

1. **Import pre-pass** (`src/modules/`): scan only the import section of each file to build the module graph and build order (Tarjan SCCs, so cycles are allowed).
2. **Parser** (`src/lex/`, `src/parse/`): hand-written recursive descent (chibicc style) for C23 plus Cove syntax, producing an AST. It runs in two passes, because C cannot be parsed without knowing which names are types: pass 1 parses top-level declarations and records function bodies as token ranges; pass 2 parses the bodies once every module's type names are collected. Impl and trait blocks are top-level groups (`GroupKind::Impl`, `GroupKind::Trait`). Pass 1 gives each method a generated first parameter `self` of type `Self *`; pass 2 parses impl function bodies like other bodies.
3. **Declaration collection** (`src/sema/collect.cpp`): gather all top-level declarations across all modules first, so cycles and use-before-declaration work. Also binds imports, collects traits and impl blocks into `Program::impls` (`src/sema/collect_impls.cpp`, spec 3.2, 3.3, 3.5), and assigns mangled names, impl functions included. **Name resolution** (`src/sema/resolve.cpp`) then gives every name its C spelling; unresolved unqualified names are assumed to come from C. Block-scope names record their declaration in `NamePath::local`. `Self` resolves to the impl's struct (in a trait, to the trait), and `T::f` and `T::Tr::f` resolve to impl functions; `Tr::m` is left to the type checker.
4. **Type checker** (`src/sema/check*.cpp`, semantic types in `src/sema/types.h`): gives every expression a semantic type (`Expr::sem`, owned by `Program::types`), records auto-deref on `.` in `Expr::auto_derefs` for the emitter (spec 4.1), and warns about ignored results (spec 6; `-Werror` makes them errors). Method calls resolve in `Checker::lookup_member` (field, then inherent impl, then trait impl, spec 3.4) and are recorded in `Expr::method` and `Expr::receiver`; trait conformance and method/field clashes are checked before function bodies. Composition promotion will extend `lookup_member` (spec 5.2). Neither method resolution nor promotion happens in the parser.
5. **Backend v0** (`src/backend/`): emit C23, one `.c` plus a generated header per module, with `#line` directives, then invoke a C compiler. All modules' type definitions go in one shared `cove_types.h`, sorted by by-value dependency, so cycles work. Impl functions get prototypes in their impl module's header and definitions in its `.c`. An LLVM IR backend may replace this later with identical semantics.
6. **C headers** (not started): `import c "h"` will read declarations through libclang. For now it becomes `#include "h"`, and `src/parse/c_type_names.cpp` lists common C typedef names as a stopgap.

Known gaps in the scaffold: `compose` is rejected as not implemented. The frontend cannot see the types of names from C headers or macros, so their type is unknown: `.` on an operand of unknown type is emitted as written (a pointer then needs `->`, and the C compiler reports the mistake), auto-deref stops at a pointer to an unknown type, and calls to C functions are never must-use. Preprocessor lines are passed through to the module's `.c` without being interpreted, so a type definition that uses a macro (an array size, say) fails to compile from `cove_types.h`, and `#if` around declarations is ignored by the frontend. Importing the same module twice in one file is an error, a scaffold choice the spec does not cover. Impl blocks attach only to structs declared in Cove modules (named by tag or by a typedef that denotes exactly that struct), `->` cannot call methods, `[[discardable]]` on a trait declaration has no effect and is warned about, `Tr::m(p)` needs `p` of type `T *` exactly, a method call on a struct-typed `_Generic` selection is an error, and preprocessor lines inside impl and trait bodies pass through in place: scaffold choices the spec does not cover. Trait signatures match leniently where a type the frontend cannot see is involved.

## Decisions already made

- Symbols are mangled with `__` separators (`net__http__Request__new`); Cove identifiers may not contain `__`. `main` is never mangled.
- Methods take an implicit `self` of type `T *`; `static` inside impls means "no self", not private.
- Trait impls follow an orphan rule; inherent impls may live in any module (extension methods).
- `compose` follows Go's embedding rules: shallowest depth wins, same-depth clashes error on use. No overriding, no implicit upcasting in v0.
- Struct/union/enum/impl/trait definitions end at `}`; declarators after a named struct body are rejected. Statements still need `;`.
- Auto-deref on `.` applies at any pointer depth, and arrays do not decay for `.` (spec 4.1). Macros are C, not Cove: `.` on a macro result is plain C.
- A method call on a receiver that is not an lvalue copies it into a one-element array compound literal, `(struct T[1]){ x }` (spec 3.4 step 6, 7.3).
- Const-by-default was considered and deferred (spec section 8).

Open questions are listed in spec section 8; don't resolve them silently, ask first.
