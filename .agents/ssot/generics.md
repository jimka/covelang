# Generics

Monomorphization, explicit type arguments, bodies checked once, a static copy per module, instances in `cove_types.h`; inference, integer parameters, specialisation and defaults deferred.

## Decisions

Generics (spec 8, user decisions 2026-11-12 and 2026-11-21): monomorphization, one C copy per list of type arguments; type arguments always explicit, `f<int>(x)` and `Stack<int>`; bodies checked once with each type parameter opaque, so with no bounds a body only copies, assigns, addresses and sizes a `T`, and a conversion between a `T` and another type is an error; a `[[maybe_unused]] static` copy of a generic function in each module that uses it, `static inline` when the generic is written `inline` (user decision, 2026-11-22), and one instance struct per argument list in `cove_types.h`; typedefs are transparent in type arguments and qualifiers count; an array is never a type argument. A generic function and the functions of a generic impl may have a return type list, each copy returning `struct <copy name>__ret`, but no named variadic parameter (user decisions, 2026-11-22). Type inference, integer parameters, specialisation and default type arguments are deferred.

## Details

Decided 2026-11-12 and 2026-11-21.

- **The user's decisions:** monomorphization, one C copy per list of type arguments, never type erasure (2026-11-12); generic functions and structs with explicit type arguments, bounds in part 2, and type inference, integer parameters, specialisation and default type arguments deferred (2026-11-12); the call syntax `f<int>(x)`, so the parser knows which names are generic functions (2026-11-21); bodies checked once, as in Rust, so a part 1 body only copies, assigns, addresses and sizes a `T` (2026-11-21); impls on built-in types allowed, in part 2 (2026-11-21); a `static` copy in each module that uses it, so the C compiler can inline without LTO (2026-11-21).
- **Defaults the user accepted (2026-11-21):** generic impls move to part 2; typedefs are transparent in type arguments and qualifiers count; any conversion between a `T` and another type is an error in a generic body; generics are spec section 8 and open questions section 9; a new instance struct changes `cove_types.h`; an inline copy that calls a generic stayed an error until part 2A (item 6).
- **Copies are found while the C is printed** (spec 8.5): the backend's `Instances` registry substitutes the type arguments of the copy being printed, so there is no separate instantiation pass. A type argument may nest at most 32 levels, which ends a generic that instantiates itself with ever deeper arguments.
- **An array is never a type argument**, nor part of one, since semantic types do not keep array sizes; a pointer to the element is.
- **The `src/` budget** was set by the user to the size reached after simplifying and the audit fixes (2026-11-21): 1,428 inserted and 1,307 net lines. The macro gap (a using module's `#define`s apply to copies) stays a documented known gap, also by the user's decision.

## Known gaps

- Generics: a generic function cannot be named in a file-scope initializer, and a file-scope `(List<int>){…}` of a struct declared later or in another module is read as an expression (pass 1 knows neither); a copy does not see the macros its generic's `.cove` file defines, as `[[inline]]` copies do not, while the macros of the module it is printed in apply to it (a user's `#define count` breaks a copy that uses a member `count`); a conversion through a pointer (`T *p = &n;` with `int n`) or in a brace list is left to the C compiler; two instances or copies whose names clash (only through a type or module named like part of a mangled form, such as a C tag `int_ptr` or a struct `and_x`) are reported by the C compiler, two impl heads by Cove; a new instance struct changes `cove_types.h` and so compiles every module again; `[[inline]]` cannot force a call in a generic body that an instance's own function without type parameters replaces, an error found while printing the copy, and a header copy of a generic is guarded but `static`, so each translation unit that includes the header holds one.
