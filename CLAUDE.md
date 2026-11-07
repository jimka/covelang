# Cove (covelang)

Cove is a C dialect: C23 plus modules, impl blocks and traits, auto-deref on `.`, struct composition with member promotion, and must-use return values. Every feature is compile-time sugar that lowers to plain C with no runtime.

- `docs/spec.md` is the authoritative language specification. Read the relevant section before implementing or changing a feature, and update the spec in the same change when behaviour changes.
- `docs/tour.md` is the user guide. Keep its examples compiling as features land.

## Architecture (planned)

1. **Import pre-pass:** scan only the import section of each file to build the module graph and build order.
2. **Parser:** hand-written recursive descent (chibicc style) for C23 plus Cove syntax, producing an AST.
3. **Declaration collection:** gather all top-level declarations across all modules first, so cycles and use-before-declaration work.
4. **Type checker:** produces a typed AST. Member access, auto-deref, method resolution and composition promotion all happen here, never in the parser (spec 3.4, 4.1, 5.2).
5. **Backend v0:** emit C23, one `.c` plus a generated header per module, with `#line` directives, then invoke a C compiler. An LLVM IR backend may replace this later with identical semantics.
6. **C headers:** `import c "h"` reads declarations through libclang.

## Decisions already made

- Symbols are mangled with `__` separators (`net__http__Request__new`); Cove identifiers may not contain `__`. `main` is never mangled.
- Methods take an implicit `self` of type `T *`; `static` inside impls means "no self", not private.
- Trait impls follow an orphan rule; inherent impls may live in any module (extension methods).
- `compose` follows Go's embedding rules: shallowest depth wins, same-depth clashes error on use. No overriding, no implicit upcasting in v0.
- Struct/union/enum/impl/trait definitions end at `}`; declarators after a named struct body are rejected. Statements still need `;`.
- Const-by-default was considered and deferred (spec section 8).

Open questions are listed in spec section 8; don't resolve them silently, ask first.
