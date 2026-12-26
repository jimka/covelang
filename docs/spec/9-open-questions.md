# 9. Open questions

These defaults were chosen for v0 and are the most likely to change.

- [ ] **Trait extensions:** default method bodies and trait objects (`dyn Tr`).
- [ ] **Private impl members:** a way to keep individual impl functions module-private, since `static` is taken inside impls.
- [ ] **Implicit upcasting:** let `Circle *` convert to `Shape *` by computing `&p->base`, preserving null pointers. It would never apply by value, to arrays, or to `T **`.
- [ ] **Downcasting:** an explicit container-of built-in to get from a `Shape *` back to the `Circle` containing it.
- [ ] **Pointer composition:** `compose T *name;`, promoting members through a pointer via auto-deref.
- [ ] **Pointers to multi-value functions:** declarators and typedefs for pointers to functions with a return type list (6.2), such as `(int, Error) (*fp)(const char *)`. A pointer obtained without a declarator, `auto fp = parse;`, already works, and calls through it follow 6.4.
- [ ] **Block-scope declarations of multi-value functions:** `(int, Error) parse(const char *s);` inside a function body. At block scope `(int, …` starts a cast, so telling the two apart needs more lookahead.
- [ ] **Inlining forwarding calls:** a forwarding call (7.6) calls a function that takes a `va_list`, which C compilers can inline. `inline` and `[[inline]]` could give such calls a copy of the va_list variant (7.5).
- [ ] **Literals as Utf8:** a string literal where a `std::text::utf8::Utf8` is wanted does not convert (7.7), since that would skip `utf8::validate`. The compiler could check the literal's bytes at compile time and convert it.
- [ ] **Null-coalescing assignment:** `p ??= q;`, assigning `q` only when `p` is null, as C# has.
- [ ] **Error-only defer:** `errdefer`, a deferred statement that runs only when the function returns an error, as in Zig. It needs a rule for what counts as an error return, such as a failed `std::error` `Error` among the values.

**Decided: const self.** A method is const when it says so, `int len() const`, as in C++ (3.1), rather than by default, which stays deferred below; calling a method that is not const on a `const` receiver is an error. No method can be declared for a `volatile` or `atomic` receiver: calling one on such a receiver passes a qualified pointer as `self`, which the C compiler reports. A bound's method that is not const, called on a `T` lvalue whose type argument is qualified (`x.show()` in the copy for `const geo::Point`, 8.7), is an error at the use that makes the copy (8.4), and so is a const one where that argument is `volatile` or `atomic`; a copy of a receiver that is not an lvalue is unqualified and takes it.

**Decided: inline hint or force.** `inline` on a function stays a hint: it makes the body visible to callers and leaves the decision to the C compiler. Forcing belongs to the call site: `[[inline]]` before a statement always inlines its Cove calls (7.5).

**Decided: auto-deref depth.** Auto-deref applies through any number of pointer levels (4.1), rather than one level to keep indirection visible.

**Decided: a chain of a value that is not a pointer.** `int n = p?.count;` is an error rather than giving `&p->count` implicitly; `&p?.count` asks for the address and `p?.count ?? 0` for a default (4.4).

**Decided: no macro definitions in Cove files.** `#define`, `#undef` and `#pragma push_macro` and `pop_macro` are errors in a `.cove` file (2.4), rather than macros local to their file, which needed rules for where each takes effect against the order in which Cove prints the C; Cove has a form for what such a macro does, and a macro that has to stay a macro goes in a C header brought in with `import c`.

**Considered and deferred: const by default.** Declarations would be immutable unless marked `mut`, with methods taking `const T *self` unless marked `mut`. It was set aside for v0 because it needs a per-pointer-level `mut` placement rule, adds friction at every C API that writes through a pointer, and stops most pasted C code from compiling. Struct fields would stay mutable, with mutability coming from the binding, if it is revisited.
