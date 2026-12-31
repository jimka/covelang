# 7.5 Inlining

Cove inlines nothing itself. It places copies of function bodies where the C compiler of another module can see them.

- **`inline` on a function**, impl functions included, is a hint, while `[[inline]]` at a call forces inlining (decided, section 9). An exported `inline` function gets a copy of its body in its module's header, and every call of the function, in any module, calls that copy, which the C compiler may inline. The original stays in the module's `.c` file, so `&f` and C callers still reach one function. A `static inline` function needs no copy, since only its module can call it. The header of an exported `inline` function marked `[[cpu]]` holds a copy of its chooser and of each of its copies (7.18).
- **`[[inline]]` before a statement** inlines every call of a Cove function in that statement, nested calls included: method calls, promoted methods, `T::f()`, `T::Tr::f()`, `Tr::m(p)` and operators on a struct, which call its impl's function (8.8), and the `as_str` that makes an argument a text (7.6, 7.7). The callee need not be `inline`, and may be generic (8.1, 8.6). In a copy of a generic, it is what the copy calls: a bound's method (8.7) and an operator on a type parameter (8.8) inline the impl's function for the type argument, and a call of a generic impl's function the function of an impl on one instance that replaces it (8.6). An operator that is C's own there calls nothing. Calls of C functions, macros and function pointers are left alone.
- `[[inline]]` may mark an expression statement, a `return`, a block-scope declaration or a destructuring declaration (6.3). It is an error on any other statement, on a statement that calls no Cove function it can inline, and on a file-scope declaration or an impl function, which are marked `inline` instead, as is a parameter: `inline` on a parameter of a generic function gives each function it receives a copy of its own (8.1), and `[[inline]]` before a parameter is an error that says so. In a generic function, a statement with a format that has an argument of a type parameter's type (7.6) is judged in its copies, so one that nothing copies is no error.
- A call that cannot be inlined is an error: the callee has no body Cove sees, or takes a variable number of arguments; or the `[[inline]]` calls that are not refused lead from the callee back to the function the call is in, the callee itself included, whatever their type arguments, as each copy would hold the next for ever. A call of the function it is in gets `a function cannot inline a call to itself`; with `ping` forcing a call of `pong` and `pong` one of `ping`, both calls are errors, `cannot inline 'pong()': its '[[inline]]' calls lead back to 'ping', so the inlining would never end`. Where a copy's type arguments decide what a call in it calls, the call is judged for each copy, with a note that names the copy, and there the calls that lead back are those of copies: `Box<Box<int>>` may inline a function of `Box<int>`.
- **A forced generic call** calls an always-inline copy for its type arguments, `<copy name>__always_inline__`, beside the ordinary copy that unmarked calls keep (8.5). Forcing a call forces nothing inside the callee's body: an unmarked call there stays as written, and a marked one is forced in each copy for that copy's types.
- A copy of a body is a second function in another translation unit, so the body may not define a `static` local that is not `const`. The body of an exported function may not use a `static` function or variable of its module either, other than a file-scope `constexpr` object its types header defines (7.4), even when every `[[inline]]` call is in that module, because its copy is in the header. A `static` function's copy is in its own `.c` file and may use them. An exported `inline` function must follow both rules too. A copy may call generic functions; the header then also holds their copies (8.5), guarded so each translation unit defines one.

```cove
// calc.cove
inline int twice(int x) {
    return 2 * x;
}

int add(int a, int b) {
    return a + b;
}

// in main: [[inline]] n = calc::add(1, 2);   int m = calc::twice(3);
```

lowers to the header

```c
int calc__twice(int x);
[[maybe_unused]] static inline int calc__twice__inline__(int x);
int calc__add(int a, int b);
[[gnu::always_inline, maybe_unused]] static inline int calc__add__always_inline__(int a, int b);

[[maybe_unused]] static inline int calc__twice__inline__(int x) { return 2 * x; }
[[gnu::always_inline, maybe_unused]] static inline int calc__add__always_inline__(int a, int b) { return a + b; }
```

and, in `main.c`, `n = calc__add__always_inline__(1, 2);` and `int m = calc__twice__inline__(3);`. The copies are `static inline`, so no inline function with external linkage appears in the generated C, and C23's rules for those (6.7.5) never apply. Copies made for `[[inline]]` carry `gnu::always_inline`, which clang honors at every optimization level. Copy names end in two underscores as generated names do (7.4). A header that holds copies includes the headers of its module's imports after its prototypes, so a body may call them and import cycles still work. So does a header whose declarations name another module's function or variable, as a constant defined in place because a test file names it (7.9) may, or an exported `int copy[sizeof other::table];`: such a declaration, and those whose type names it, come after those includes.
