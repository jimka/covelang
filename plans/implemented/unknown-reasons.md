---
depends-on: [c-declaration-records, macro-definitions, enum-integer-model, ast-structure]
---

# Unknown Reasons — Implementation Plan

## Overview

The checker gives an expression the one unknown type both when an earlier error left it untyped and when Cove cannot tell its type. Only a function-like macro call keeps the cause, in `Program::untyped_calls` ([src/program.h:305](src/program.h#L305)), so only uses of such a call warn ([src/sema/check_macros.cpp:317](src/sema/check_macros.cpp#L317), `note_untyped_call`). Everything else is silent, and some types Cove calls unknown are ones it could compute. Checked at the stack tip with `cove emit`:

- `half_get() ?? 1` for a header's `_Float16 half_get(void)` and `s.h.x` for a `_Float16` member pass with no word.
- `_Generic(1, int: 5, default: p) ?? 0` passes, although `??` on an `int` is a Cove error: `_Generic` is typed as the common type of its associations, else unknown ([src/sema/check_expr.cpp:1285](src/sema/check_expr.cpp#L1285)). So `_Generic(k, int: ps, default: pt).a` gets no auto-deref, and a method call on a selection is refused outright ([src/sema/check_impl.cpp:409](src/sema/check_impl.cpp#L409)).
- `(c ? p : vp).x` prints `->x` on a `void *`, and `(c ? p : 5).x` passes: any `void *` branch counts as `NULL` and any integer as a null pointer ([src/sema/check_expr.cpp:620](src/sema/check_expr.cpp#L620)).
- `#define HERE here` beside a local `P *here` prints `HERE.y` with no auto-deref, and `#define TWICE (PAGE * 2)` gives `[[exact]]` a bare "cannot tell".

This plan makes every producer of the unknown type either compute the real type or attach the reason it cannot. The reason lives in the type, extending the per-spelling unknown that `c-declaration-records` adds (`SemType::spelling`). Each use that needs a type says that Cove cannot tell it and why, once; an unknown an earlier error left stays silent. It computes `_Generic` selection by C type compatibility, null pointer constants and `?:`'s pointer type as C23 decides them, object-like macros whose expansion names a local, a called function-like member macro (`p.foo(x)`), prefixed character constants (`u'x'`) and `_BitInt` literals. It touches the checker, the header reader's macro probes and value questions, the resolver, the order of the C-name probe in `generate_c`, and the enum plan's "cannot tell" cases.

**Size budget (hard):** `src/` grows by at most **230 code lines** net, about **370** with comments and blank lines, by `## Verification`'s formula. The estimate is about 330 added and 150 removed.[^budget] It deletes `Program::untyped_calls`, `note_untyped_call`, `pointer_branch_type`, `generic_root` and its error. Tests and documents are not counted.

---

## Architecture Decisions

### One unknown type, with a reason

`SemType` gets `std::string reason`, part of the interning key beside `c-declaration-records`' `spelling`. It is a clause that completes "Cove cannot tell …: ", or empty.[^precedent]

- `TypeTable::unknown()` is the silent unknown: what an error that Cove reports, or C code the C compiler rejects, leaves untyped. Nothing reports it again.
- `TypeTable::unknown(spelling)`, `c-declaration-records`' C type Cove does not model, gets the reason `the C type '<spelling>' is one Cove does not model`.
- `TypeTable::untold(reason)` makes any other unknown with a reason.

The caches need nothing new for types: a spelled unknown's reason follows from its spelling, and the other reasons are made in the checker or the resolver from facts the caches already keep, such as `MacroAnswer::problem`.

### Every producer that cannot tell gives its reason

These producers return `untold` (or the spelled unknown); every other `_types.unknown()` in `src/sema` is one an error or the C compiler reports, and stays silent.

| Producer | Reason (the clause after "Cove cannot tell …: ") |
|---|---|
| A C declaration of a type Cove does not model (`_Float16 half_get(void)`) | `the C type '_Float16' is one Cove does not model` |
| A macro call C cannot type with stand-ins (`CAT(a, b)`) | `C reports "use of undeclared identifier 'ab'" for this call of 'CAT' with stand-ins for its arguments` |
| A macro call with an argument of a type parameter's type | `an argument of this call of 'MAX' has a type that depends on 'T'` |
| A macro call with an argument of unknown type (`FIRST(CAT(a, b))`) | the argument's own unknown, passed through: CAT's reason |
| An object-like macro C reads as neither an expression nor a type (`#define TWICE (PAGE * 2)`, `PAGE` a Cove constant) | `C reads the expansion of 'TWICE' as neither an expression nor a type after this module's C file` |
| An object-like macro typed at its use with the locals it names, which C rejects | `C reports "<problem>" for the expansion of 'HERE' with the locals it names` |
| A name only the C compiler knows (`__builtin_expect`), by the name probe's answer `Known` | `only the C compiler knows '__builtin_expect', which Cove passes to it as written` |
| A name the probe cannot ask about (`CannotTell`) | `Cove cannot tell whether 'x' is declared: <the probe's problem>` |
| A name no probe asks about: `__off_t` (spec 2.4 rule 4) | `'__off_t' starts with '__', a name C reserves, which Cove leaves to the C compiler (C23 7.1.3)`; any other: `'x' is a name Cove leaves to the C compiler` |
| A name a macro statement declares, which libclang finds invalid (`macro-definitions`' moved item) | `libclang finds the declaration of 'n' in 'DECLARE_LIKE(n, cursor)' invalid: "<problem>"` |
| An enum whose underlying type Cove cannot tell (the enum plan's null type) | one of the four texts of the enum decision below |
| A string literal with an uncertain piece (`ast-structure`) | the piece's own unknown; for a piece an `#undef` removes, `libclang reads this module's C file past the '#undef' of 'X'` |
| A member macro of a C struct that C cannot type (`macro-definitions`' member question) | `C reports "<problem>" for the member macro 'st_x' of 'struct stat'` |
| A decimal integer literal that no standard signed type holds | `the implementation chooses the type of '9223372036854775808', which no standard signed type holds (C23 6.4.4.1)` |
| A decimal floating literal (`1.0df`) | `decimal floating types are C types Cove does not model` |

A name the probe answers `Unknown` gets the silent unknown, as `report_names` reports it as not declared.[^probe-order]

### What an operand's unknown derives stays that unknown, until a use reports it

An operator whose result type Cove cannot compute because an operand's type is unknown returns that operand's type, reason included. A use that reports the unknown returns the silent unknown, so one cause gets one diagnostic.

| Expression | Type |
|---|---|
| `HALF(1) + 1`, `-HALF(1)`, `HALF(1) << 2` | HALF(1)'s unknown, with its reason |
| `*u`, `u[i]`, `u(1)` for `u` of unknown type | `u`'s unknown |
| `c ? u : 1` | `u`'s unknown |
| `u.a.b` | `.a` warns with `u`'s reason; `u.a` is the silent unknown, so `.b` says nothing |

`TypeTable::promoted` and `common_arithmetic` return an unknown operand unchanged, which covers the arithmetic, unary and shift operators. `unary_type`'s `*`, `index_type` and `function_result` return the unknown operand where they return `unknown()` today.

### The uses that need a type, and what each says

One function, `Checker::note_unknown(type, use, loc)`, reports every use: nothing for the silent unknown, else the warning `Cove cannot tell the type of this operand, so <use>: <reason> (spec 2.4)`. It replaces `note_untyped_call`.

| Use | `use` text, or the diagnostic | Today |
|---|---|---|
| `u.m`, called or not, `u` or the type it points to unknown | `'.m' is printed as written` | macro calls only |
| `u?.m` | `'?.m' takes it for a pointer` | macro calls only |
| `u ?? b` | `'??' takes it for a pointer` | macro calls only |
| `p?.u ?? b`, a chain whose value is unknown | `'??' tests only the chain, not its value` | silent |
| a chain value of unknown type where only a pointer may stand, `int *n = p?.u;` | `the chain's value stands where only a pointer may` | silent |
| a string literal of unknown type where a `Str` is expected | `it is not converted to 'Str'` | silent |
| a member of an unknown type that a header macro replaces | the existing member-macro warning, its tail `the type it is a member of is unknown` replaced by the reason, in place of the `.` warning | two warnings |
| the same, called: `u.own_twice(4)` beside the file's `#define own_twice(x)` | the error the uncalled form gets, in its called wording | not reported |
| an `[[exact]]` argument or parameter | the existing error, its parenthesis holding the reason | reason for macro calls only |
| a type argument | `'_Float16' cannot be a type argument: Cove cannot tell it: <reason> (spec 8.3)` | "Cove cannot see its type" |

The warnings stay warnings because C judges what Cove prints: a wrong `.` or `?.` is a C error, and `??` on a non-pointer is C's `?:`. An `[[exact]]` argument stays an error, as its contract is a guarantee. For a silent unknown, the `[[exact]]` error, the member-macro diagnostics and the `.` warning are dropped, since an error is already reported.[^warn-or-error]

### `_Generic` is the association C selects

`generic_type` picks the association C23 6.5.1.1 picks, and the selection has that association's type and value. The controlling type is taken after lvalue conversion: top-level qualifiers dropped, an array or function decayed. It must be compatible with the association's type, by `TypeTable::compatible`:

- the same type, qualifiers included at every level;
- or an enum and its underlying type, at any pointer level;
- arrays and pointers by their element types; functions by their result, parameter types and `...`;
- `Unknown` when either side is an unknown without a spelling, or an enum whose underlying type Cove cannot tell; two spelled unknowns are compatible exactly when they are one type.

| Selection | Result |
|---|---|
| `_Generic(1, int: 5, default: p)` | `int`, so `?? 0` is the existing "'??' needs a pointer" error |
| `_Generic(k, int: ps, default: pt).a`, `int k` | `ps`'s type: `.a` prints `->a` |
| `_Generic(ci, int: 1.0, const int: 2)`, `const int ci` | `double`: lvalue conversion drops `const` |
| `_Generic(red, unsigned int: 1.0, default: 2)`, `enum Color { RED }` | `double`: the enum's underlying type is `unsigned int` (enum plan) |
| `_Generic(1.5, int: 1)` | error: `no association of this '_Generic' has a type compatible with its controlling type 'double', and it has no 'default' (C23 6.5.1.1)` |
| `_Generic(HALF(1), int: 1, default: 2)` | HALF(1)'s unknown, passed through |

`Expr::selected` records the chosen association's expression. `is_lvalue` reads it, so `_Generic(0, int: a, default: b).set(5)` passes `&` of the selection, as for any lvalue receiver. `generic_root` and its "cannot call method on a '_Generic' selection" error go.[^generic-receiver]

### `?:` with pointers follows C23 6.5.15, null pointer constants decided exactly

`branches_type` takes the two branch expressions, so it can tell a null pointer constant from another value. `null_pointer_constant(expr)` holds, parentheses aside, for:

1. a value of type `nullptr_t`;
2. a macro, or a call of one, that the C compiler reads as one: a probe asks it (below);
3. an integer constant expression of value 0 that Cove evaluates (`constant_value`), the macros aside;
4. such an expression cast to unqualified `void *`.

The type of `?:` (and of `a ?? b`, as `a ? a : b`), after decay, in order:

| Branches | Type |
|---|---|
| either unknown | that unknown |
| both arithmetic | the usual arithmetic conversions |
| a pointer and a null pointer constant | the pointer's type |
| two pointers, one to `void` | `void *`, with both pointees' qualifiers |
| two pointers to compatible types | the first, with both pointees' qualifiers |
| two pointers to incompatible types | error: `the branches of this '?:' point to the incompatible types 'int' and 'float' (C23 6.5.15)` |
| a pointer and anything else | error: `a branch of this '?:' is the pointer 'struct T *' and the other has type 'int', which is no null pointer constant (C23 6.5.15)` |
| the same type otherwise | that type |

For `??` the messages say `'??'`. So `(c ? p : vp).x` is the existing "'.x' needs a struct or union, but the operand has type 'void *'" error, `(c ? p : NULL).x` prints `->x`, and `c ? p : 5` is an error.[^null-probe]

The C compiler decides a macro: the macro probes gain `typedef int __cove_null_<p>_X[_Generic(1 ? (int *)0 : (X), int *: 1, default: -1)];` per object-like macro, valid exactly when `X` is a null pointer constant, kept as `CName::null_pointer`. `value_snippet` gains the same line for its text, `__cove_null__`, read into `MacroAnswer::null_pointer`, which `macro_call_type` and `expansion_type` copy to `Expr::null_pointer`.

### An object-like macro whose expansion names a local is typed at its use

The probe types a macro after the module's C file, where no local exists. The resolver records, on the `NamePath` of each use of an object-like macro, the locals and parameters its expansion names there: each identifier of `CName::uses`, through the macros of the module's C file it reaches, that `find_local` finds. A local named like a macro is an error (spec 2.4), so a name the walk meets is either a local or a macro, never both.

When the list is not empty, `Checker::expansion_type` asks libclang for `__typeof__((HERE))` in a function whose body first declares a stand-in per local, by its spelling and Cove type (`c_declaration(type, name)`, with `typedef` for a local typedef, Cove tags through `add_cove_tags`). The answer is the use's type.

| Use | Type |
|---|---|
| `HERE.y`, `#define HERE here`, local `P *here` | `P *`: prints `HERE->y` |
| `CUR.x`, header `#define CUR cursor` and `extern long cursor;`, local `int *cursor` | `int *`, the local's; today `long` |
| `HERE.y` where no local `here` exists | the probe's type, or its reason |
| a local the expansion names that is a block-scope enumerator or tag, or whose type is unknown or a type parameter's | its unknown, or `the expansion of 'HERE' names 'red', a block-scope enumerator Cove does not declare to libclang` / `… a type that depends on 'T'` |

A macro argument that names such a macro gets the stand-in of its type, not its text (`question_argument`).[^own-macro]

### A called function-like member macro is typed by C

`macro-definitions` types a member that an object-like macro replaces by a question, and leaves a called function-like one `Incomplete`. Its `lookup_unpromoted` sets `MemberLookup::macro` for that case. `member_call_type` then asks for `__typeof__(((*(struct P *)0).foo(<stand-ins>)))`, each argument a stand-in of its Cove type. A typed answer is the call's type; otherwise the call's type is `untold` with the answer's problem, `C reports "<problem>" for '.foo(…)' on 'struct P' with stand-ins for its arguments`.

### Prefixed character constants and `_BitInt` literals are typed

- `u8'a'`, `u'a'`, `U'a'` and `L'a'` have the type libclang gives `<prefix>'\0'` in the module's C file, one question per prefix and module: `unsigned char`, `char16_t`, `char32_t`, `wchar_t`. `ast-structure` leaves them untyped and the enum plan does not take them.[^prefixed]
- Their value (`constant_value`) is the code point of their one character, an escape (simple, octal, hexadecimal, `\u` or `\U`) or one UTF-8 sequence, when the type holds it; `u8` without an escape also needs a code point up to 127. More than one character is `Implementation` for `L`, and no value for the others, which C23 rejects.
- `5wb` is `_BitInt(N)` with the smallest `N` of at least 2 that holds the value, `5uwb` `unsigned _BitInt(N)` with `N` at least 1 (C23 6.4.4.1): `5wb` is `_BitInt(4)`, `0wb` `_BitInt(2)`, `5uwb` `unsigned _BitInt(3)`. A literal beyond 64 bits gets `untold("Cove does not evaluate '<text>', a _BitInt literal beyond 64 bits")`.

### An enum Cove cannot tell has an unknown with a reason, not null

`enum-integer-model` leaves `TagInfo::underlying` null where Cove cannot tell, and `promoted` then returns `unknown()`. This plan sets `underlying` to `untold(reason)` in those cases, and an asked constant's unknown type to the same type, so both reach their uses through the pass-through above:

| Case (enum plan) | Reason |
|---|---|
| a header enum with no name | `an enum without a name, which no C text can name to ask the C compiler its underlying type` |
| a Cove enum with a value Cove does not evaluate, after the rounds | `Cove does not evaluate the value of 'WORD', so it cannot ask the C compiler the underlying type of 'enum Sized'` |
| the question gives no single candidate | `the C compiler gives 'enum X' none of the integer types` |
| the compiler cannot be asked | `the C compiler cannot be asked: <reason>` |

After `decide_enum_types`, no enum's `underlying` is null. Every test the enum plan writes against null becomes a test of `is_integer`.

---

## Public API

```cpp
// src/sema/types.h
struct SemType {
    // ... with c-declaration-records' spelling
    /** Unknown: why Cove cannot tell the type, a clause after "Cove cannot tell …: "; empty after an error (spec 2.4). */
    std::string reason;
};

/** How two types compare under C's compatibility (C23 6.2.7), Unknown when Cove cannot tell. Ordered: the least wins. */
enum class Compatibility : uint8_t { No, Unknown, Yes };

class TypeTable {
public:
    const SemType *unknown();                         // silent: an error or the C compiler reports the cause
    const SemType *unknown(std::string spelling);     // c-declaration-records; now also gives the reason
    /** An unknown type Cove cannot tell, for `reason` (spec 2.4). */
    const SemType *untold(std::string reason);
    /** Whether `a` and `b` are compatible, as `_Generic` and `?:` compare them (C23 6.2.7, 6.5.1.1, 6.5.15). */
    Compatibility compatible(const SemType *a, const SemType *b);
};

// src/sema/c_headers.h
struct CName { /* ... */ bool null_pointer = false; };       // a macro the C compiler reads as a null pointer constant
struct MacroAnswer { /* ... */ bool null_pointer = false; }; // `__cove_null__` is valid

// src/parse/ast.h
struct NamePath { /* ... */ std::vector<std::pair<std::string, LocalRef>> expansion_locals; };  // object-like macro use
struct Expr {
    // ...
    const Expr *selected = nullptr;  // _Generic: the association C selects, null when Cove cannot tell
    bool null_pointer = false;       // a macro call or macro use C reads as a null pointer constant
};

// src/program.h
struct Program {
    // untyped_calls is deleted
    std::vector<std::unordered_map<std::string, CAnswer>> c_name_answers;  // the name probe's, per module (spec 2.4)
    std::string c_names_problem;                                          // why the probe could not answer
};

// src/sema/names.h
void report_names(const Program &program);  // reads Program::c_name_answers

// src/sema/check_internal.h
struct MemberLookup { /* ... */ const CName *macro = nullptr; };  // a function-like macro replacing a called C member

class Checker {
    void note_unknown(const SemType *type, const std::string &use, const Loc &loc);  // replaces note_untyped_call
    bool check_written_member(const Ident &member, const TagInfo *owner, bool called, const SemType *unknown = nullptr);
    const SemType *branches_type(const Expr *a, const Expr *b, const Loc &loc, const std::string &op);
    bool null_pointer_constant(const Expr *expr);
    const SemType *c_name_type(const NamePath &path);       // a C name's type, or why Cove cannot tell it
    const SemType *expansion_type(const NamePath &path);    // an object-like macro typed with the locals it names
    const SemType *member_macro_call_type(Expr *call, const SemType *record, const CName &macro);
    const SemType *prefixed_character_type(const Expr *literal);
};

// src/sema/check_internal.h (free)
/** The code point of the one character of a prefixed character constant, and whether an escape wrote it; else nullopt. */
std::optional<std::pair<uint32_t, bool>> prefixed_character(const std::string &text);
```

`value_snippet(text)` (`ast-structure`) becomes `value_snippet(text, locals = "")`: `locals` are stand-in declarations written first in the function body, and the snippet ends with the `__cove_null__` line.

---

## Internal Structure

`note_unknown`, in `check_macros.cpp` where `note_untyped_call` was:

```cpp
void Checker::note_unknown(const SemType *type, const std::string &use, const Loc &loc) {
    if (is_unknown(type) && type != nullptr && !type->reason.empty()) {
        warning(loc, "Cove cannot tell the type of this operand, so " + use + ": " + type->reason + " (spec 2.4)");
    }
}
```

The unknown part of `find_member` (today [src/sema/check_expr.cpp:976-991](src/sema/check_expr.cpp#L976)):

```cpp
const SemType *blind = is_unknown(object) ? object : target;   // `.`/`->` on an unknown, or through a pointer to one

if (is_unknown(target)) {
    // An own `#define` is an error and a header macro a warning, both with the reason (check_written_member); else
    // `.` and `?.` depend on the type Cove cannot tell.
    if (!check_written_member(member->member, nullptr, called, blind) && member->op == ".") {
        note_unknown(blind, member->null_safe ? "'?." + name + "' takes it for a pointer"
                                              : "'." + name + "' is printed as written", member->member.loc);
    }

    return incomplete;
}
```

`check_written_member` returns true when it reported. For `owner == nullptr` it reports nothing when `unknown` is null or has no reason, and its warning ends with `unknown->reason`.

`branches_type`:

```cpp
const SemType *a = _types.decayed(a_expr->sem), *b = _types.decayed(b_expr->sem);
check_type_parameter_conversion(a, b, loc);
// unknown → pass through; both arithmetic → common_arithmetic;
// a pointer beside null_pointer_constant(other) → the pointer;
// two pointers → void (either void) or a's pointee, with_quals(pointee, a->base->quals | b->base->quals), when
//   compatible(without_quals(a->base), without_quals(b->base)) is not No; else the incompatible-pointers error;
// a pointer beside anything else → the null-pointer-constant error;
// same_type(a, b) → a; else unknown()
```

`generic_type` after its existing checks of the associations:

```cpp
const SemType *control = _types.decayed(_types.without_quals(expr->lhs->sem));  // lvalue conversion
if (is_unknown(control)) return control;
GenericAssoc *chosen = nullptr, *fallback = nullptr;
for (GenericAssoc &assoc : expr->assocs) {
    // default → fallback; compatible(control, lower_type(assoc.type)): Yes → chosen; Unknown → return
    // untold("whether '<control>' and '<assoc type>' are compatible decides this '_Generic' selection, and Cove cannot tell it")
}
// none and no default → the C23 6.5.1.1 error, unknown(); else expr->selected = chosen->expr, return its sem
```

The resolver's walk, after `bind_c_name` in `resolve_value_name` ([src/sema/resolve.cpp:944](src/sema/resolve.cpp#L944)), for `path.c_decl` an object-like macro:

```cpp
std::vector<const CName *> pending{path.c_decl};
std::set<std::string> seen;
// pop a macro; for each name of its `uses` not seen: find_local → push {name, *local} onto expansion_locals;
// else macro_at(…, MacroScope::Code, line) (macro-definitions) gives another macro → pending
```

---

## Ordered Implementation Steps

1. **Types** ([src/sema/types.h:31](src/sema/types.h#L31), [src/sema/types.cpp:388](src/sema/types.cpp#L388)).
    - Add `SemType::reason`, to `make`'s key after `spelling`. `unknown(spelling)` sets the reason of `## Architecture Decisions`; add `untold`.
    - `describe_type` prints an unknown's spelling when it has one, else `<unknown>`.
    - `promoted` and `common_arithmetic` return an unknown argument unchanged, first thing.
    - Add `Compatibility` and `compatible` beside `same_type`: `a == b` is Yes; the unknown and enum rules of the decision; then kinds, quals, and by kind (Tag by `same_type`, Pointer and Array by base, Function by result, `variadic` and each parameter without its top-level qualifiers); combine with `std::min`.
    - Check: `grep -n 'reason' src/sema/types.cpp` shows the key and `untold`.
2. **`note_unknown` replaces `note_untyped_call` and `Program::untyped_calls`.**
    - `check_macros.cpp`: `note_unknown` as in `## Internal Structure`; delete `note_untyped_call` and its declaration ([src/sema/check_internal.h:256](src/sema/check_internal.h#L256)); delete `untyped_calls` ([src/program.h:305](src/program.h#L305)).
    - `macro_call_type` ([check_macros.cpp:96](src/sema/check_macros.cpp#L96)) and `question_argument` (line 63): `why` becomes `const SemType *untold`. An unknown argument passes its type through; a type parameter's gives the `depends on` reason; a null answer value gives the stand-ins reason; an unknown answer value is returned as it is. Copy `answer->null_pointer` to `call->null_pointer`.
    - `question_argument`'s `c_name` also needs `name->expansion_locals.empty()`.
    - `index.cpp:1050`: the `untyped` line reads `call.sem->reason`.
    - Check: `grep -rn 'untyped_calls\|note_untyped_call' src/` finds nothing.
3. **The C-name probe before type checking** ([src/main.cpp:562-576](src/main.cpp#L562)).
    - Move `unknown_names` and `probe_c_names` above `check_types`, storing into `program.c_name_answers` and `program.c_names_problem`; call `report_names(program)` where it is called today. `report_names` reads the two fields ([src/sema/names.cpp:258](src/sema/names.cpp#L258)).
    - The comment says: the compiler's answers come before type checking, which gives a name only the compiler knows its reason; findings that type checking drops, as a discarded `_`, are asked too and never reported.
4. **Producers.**
    - `name_type` ([check_expr.cpp:383](src/sema/check_expr.cpp#L383)) calls `c_name_type(path)`: with `expansion_locals`, `expansion_type`; a C name of unknown type that is an object-like macro, the "neither an expression nor a type" reason; a C name with a type, that type; no `c_decl`, the probe answer for `c_query(*_module, path)` in `c_name_answers`, or the not-asked reasons.
    - `lower_named` ([check_type.cpp:163](src/sema/check_type.cpp#L163)): a C type name with no `c_decl` gets the same not-asked or probe reasons.
    - The resolver's macro statement ([resolve.cpp:1565](src/sema/resolve.cpp#L1565)): a `Declared` of unknown type gets the `libclang finds the declaration … invalid` reason, with `stmt->macro_answer->problem` and the call's text.
    - `integer_literal_type` (line 410): a `wb` literal its `_BitInt` type, from `integer_literal_value`; beyond 64 bits and the decimal case, the reasons. `float_literal_type` (line 449): the decimal floating reason.
    - `compute_type`'s `CharLiteral` (line 132): `prefixed_character_type` for a prefix. It asks `value_snippet(prefix + "'\\0'")` once per prefix and module, keyed in a `Checker` map.
    - `ast-structure`'s `string_literal_type`: `uncertain` becomes the uncertain piece's type, or the `#undef` reason; return it in place of `unknown()`.
    - `macro-definitions`' member question: an untyped answer gives a `Field` whose type is the member-macro reason, not `Incomplete`.
    - `enum-integer-model`: the four reasons, set in `probe_enum_types` and after `decide_enum_types`' rounds; the null tests become `is_integer`.
    - Check: `grep -n '_types.unknown()' src/sema/check_expr.cpp` lists only error paths, each with a reported error or C code the compiler rejects.
5. **Pass-through.** `unary_type`'s `*` (line 486), the shift operators (line 579), `index_type` (line 909) and `function_result` (line 825) return the unknown operand.
6. **Uses.**
    - `find_member` and `check_written_member` as in `## Internal Structure`; `designated_type` ([check_compose.cpp:315](src/sema/check_compose.cpp#L315)) passes `current`.
    - `coalesce_type` ([check_expr.cpp:741](src/sema/check_expr.cpp#L741)): `note_unknown(left, chain ? "'\?\?' tests only the chain, not its value" : "'\?\?' takes it for a pointer", expr->loc)`; `branches_type(expr->lhs, expr->rhs, expr->loc, "'\?\?'")`.
    - `chain_type` (line 724): an unknown value where `any_chain_value` is false gets `note_unknown(…, "the chain's value stands where only a pointer may", …)`.
    - `convert_literal_to_str` (line 862): a string literal of unknown type gets `note_unknown(…, "it is not converted to 'Str'", …)`.
    - `check_exact_argument` ([check_exact.cpp:115](src/sema/check_exact.cpp#L115)): no error for a silent unknown; the parenthesis holds the reason.
    - `unusable_type_argument` ([check_type.cpp:301](src/sema/check_type.cpp#L301)): with a reason, `Cove cannot tell it: <reason>`.
7. **`_Generic`.** Rewrite `generic_type` as in `## Internal Structure`; add `Expr::selected`; `is_lvalue` ([check_impl.cpp:37](src/sema/check_impl.cpp#L37)) reads `is_lvalue(expr->selected)` for a `Generic`, false when null. Delete `generic_root` (line 100) and its error (line 409). Check: `grep -rn 'generic_root' src/` finds nothing.
8. **Null pointer constants.**
    - `c_headers`: `CName::null_pointer`; the `__cove_null_` probe in `macro-definitions`' `read_macros` batches, its prefix in `visit_probe`, a valid one setting the flag; the header cache's entry line gains it after `addressable`.
    - `MacroAnswer::null_pointer`: `read_answer` sets it for a valid `__cove_null__` typedef; `encoded`/`decoded` add it to the `result` line.
    - `value_snippet` gains the `__cove_null__` line after the value line, so a value's own error stays the answer's `problem`.
    - `null_pointer_constant` and the new `branches_type` in `check_expr.cpp`; delete `pointer_branch_type` (line 620). `conditional_type` calls `branches_type(expr->lhs, expr->rhs, expr->loc, "'?:'")`.
    - `null_pointer_constant` reads `Expr::null_pointer`, then a macro name's `CName::null_pointer` (without `expansion_locals`), and stops there for a macro.
9. **Expansion locals.** Add `NamePath::expansion_locals`; the resolver's walk; `expansion_type` in `check_macros.cpp`, asking `value_snippet(name, locals)` with `question.declarations + question.definitions` before it, copying `null_pointer`.
10. **Member macro calls.** `MemberLookup::macro`, set in `lookup_unpromoted` for a function-like macro replacing a called member; `member_call_type` ([check_impl.cpp:350](src/sema/check_impl.cpp#L350)) calls `member_macro_call_type` for an `Incomplete` outcome with `macro` set, asking at `call->loc.line`.
11. **Prefixed values.** In `check_constant.cpp`, move `single_character`'s escape decoding into a helper both use; add `prefixed_character`; `constant_value`'s `CharLiteral` branch gives a prefixed constant its value, `Implementation` or none, as decided.
12. **Tests** (`## Expected Behaviour`), then the documents of `## Documentation Impact`, ARCHITECTURE.md and `.agents/ssot`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/types.h`, `src/sema/types.cpp` |
| Modify | `src/sema/check_internal.h`, `src/sema/check_expr.cpp`, `src/sema/check_macros.cpp`, `src/sema/check_impl.cpp`, `src/sema/check_exact.cpp`, `src/sema/check_type.cpp`, `src/sema/check_compose.cpp`, `src/sema/check_constant.cpp` |
| Modify | `src/sema/c_headers.h`, `src/sema/c_headers.cpp` |
| Modify | `src/sema/resolve.cpp`, `src/sema/names.h`, `src/sema/names.cpp`, `src/sema/index.cpp` |
| Modify | `src/backend/c_probe.cpp` (the enum reasons) |
| Modify | `src/parse/ast.h`, `src/program.h`, `src/main.cpp` |
| Create | `tests/diagnostics/unknown_reasons/` (`main.cove`, `half.h`, `expected.txt`) |
| Create | `tests/run/c_expression_types/` (`main.cove`, `members.h`, `expected.txt`) |
| Delete | `tests/errors/generic_receiver/` |
| Modify | `tests/diagnostics/macro_calls/expected.txt`, `tests/diagnostics/macro_collisions/expected.txt`, `tests/diagnostics/exact_parameters/` (`main.cove`, `expected.txt`), `tests/diagnostics/expression_types/` (`main.cove`, `expected.txt`) |
| Modify | `tests/project/test_c_header_cache.sh` |
| Modify | `docs/spec.md`, `docs/rationale.md`, `ARCHITECTURE.md` |
| Modify | `.agents/ssot/c-headers.md`, `.agents/ssot/macro-calls.md`, `.agents/ssot/auto-deref.md`, `.agents/ssot/impls-and-traits.md` |

---

## Expected Behaviour

`tests/diagnostics/unknown_reasons`, with `half.h` holding `_Float16 half_get(void);`, `struct hs { _Float16 h; };`, `typedef _Float16 half;` and `#define DECLARE_LIKE(name, like) typeof(like) name`:

| # | Code | Result |
|---|---|---|
| 1 | `(void)(half_get() ?? 0);` | warning: `Cove cannot tell the type of this operand, so '??' takes it for a pointer: the C type '_Float16' is one Cove does not model (spec 2.4)` |
| 2 | `struct hs s = {}; (void)s.h.x;` | the same warning with `'.x' is printed as written` |
| 3 | `(void)(half_get() + 1).x;` | the same, through `+` |
| 4 | `(void)s.h.x.y;` | only 2's warning, once |
| 5 | `(void)_Generic(1, int: 5, default: p) ?? 0;` | error: `'??' needs a pointer on its left, …, but the left operand has type 'int' (spec 4.4)` |
| 6 | `(void)(c ? p : vp).x;` | error: `'.x' needs a struct or union, but the operand has type 'void *' (spec 4.1)` |
| 7 | `(void)(c ? p : 5);` | error: `a branch of this '?:' is the pointer 'struct T *' and the other has type 'int', which is no null pointer constant (C23 6.5.15)` |
| 8 | `(void)(c ? ip : fp);`, `int *ip`, `float *fp` | error: `the branches of this '?:' point to the incompatible types 'int' and 'float' (C23 6.5.15)` |
| 9 | `(void)(c ? ip : cip).x;`, `const int *cip` | error naming `'const int *'` |
| 10 | `(void)_Generic(1.5, int: 1);` | the C23 6.5.1.1 error |
| 11 | `(void)_Generic(ci, int: 1.0, const int: 2).x;` | error naming `'double'` |
| 12 | `DECLARE_LIKE(n, local_struct); (void)n.x;` with `local_struct` a block-scope struct object | warning: `… so '.x' is printed as written: libclang finds the declaration of 'n' in 'DECLARE_LIKE(n, local_struct)' invalid: "…"`, libclang's text |
| 13 | `(void)__builtin_bswap32(1u).x;` | warning: `… so '.x' is printed as written: only the C compiler knows '__builtin_bswap32', which Cove passes to it as written` |
| 14 | `(void)lenght.x;` | only the error `'lenght' is not declared` |
| 15 | `Box<half> b;` | error: `'_Float16' cannot be a type argument: Cove cannot tell it: the C type '_Float16' is one Cove does not model (spec 8.3)` |
| 16 | `(void)(5wb).x; (void)(5uwb).x; (void)(0wb).x;` | errors naming `'_BitInt(4)'`, `'unsigned _BitInt(3)'`, `'_BitInt(2)'` |
| 17 | `(void)(u'a' + 0).x; (void)(U'a' + 0).x;` | errors naming `'int'` and `'unsigned int'` |
| 18 | `int *q = hp?.h;` with `struct hs *hp` | warning `… so the chain's value stands where only a pointer may: the C type '_Float16' is one Cove does not model` |
| 19 | `(void)(hp?.h ?? 0);` | warning with `'??' tests only the chain, not its value` |
| 20 | `(void)(sz + 0).x;`, `enum Sized { WORD = sizeof(int) }` | warning with `Cove does not evaluate the value of 'WORD', so it cannot ask the C compiler the underlying type of 'enum Sized'` |

`tests/run/c_expression_types` prints each value:

| # | Code | Result |
|---|---|---|
| 21 | `P a = {1}, b = {2}; _Generic(0, int: a, default: b).set(5); print a.x` | `5`: the method gets `&` of the selection |
| 22 | `_Generic(k, int: pa, default: pb).x`, `int k`, `P *pa`, `Q *pb` | prints `pa->x` |
| 23 | `(c ? p : NULL).x` | prints `p->x` |
| 24 | `#define HERE here`, local `P *here`, `HERE.x` | `HERE->x` |
| 25 | header `#define CUR cursor`, `extern long cursor;`; local `P *cursor`; `CUR.x` | `CUR->x`, the local's |
| 26 | header `struct pt { int v[2]; };` and `#define at(i) v[i]`; `struct pt q = {{3, 4}}; q.at(1)` passed to `[[exact]] int` | passes; prints `4` |
| 27 | `take_wchar(L'a'); take_c16(u'é'); take_uchar(u8'a');`, each parameter `[[exact]]` of `wchar_t`, `char16_t`, `unsigned char` | passes; prints `97 233 97` |

Changed expectations:

| # | Test | Result |
|---|---|---|
| 28 | `tests/diagnostics/macro_calls`, line 21 `MAX(x, y).v` | `… so '.v' is printed as written: an argument of this call of 'MAX' has a type that depends on 'T' (spec 2.4)` |
| 29 | same, lines 40-44 (`CAT(a, b)`) | `Cove cannot tell the type of this operand, so <use>: C reports "use of undeclared identifier 'ab'" for this call of 'CAT' with stand-ins for its arguments (spec 2.4)` |
| 30 | same, line 45 `FIRST(CAT(a, b)).v` | CAT's reason, passed through |
| 31 | same, line 46 `HALF(1).v` | `… the C type '_Float16' is one Cove does not model` |
| 32 | `tests/diagnostics/macro_collisions` line 39 `REF(box).slot` | one warning, `Cove cannot tell whether 'slot' is the member that 'names.h' defines …: C reports "use of undeclared identifier 'ref_box'" for this call of 'REF' with stand-ins for its arguments (spec 2.4)`; the `.slot` warning goes |
| 33 | `macro_collisions`, new row: `(void)REF(box).own_twice(4);` beside `#define own_twice(x) (x)` in main.cove | the uncalled form's error, called wording |
| 34 | `tests/diagnostics/exact_parameters` line 226 `take_int(HALF(i))` | the parenthesis reads `(the C type '_Float16' is one Cove does not model)` |
| 35 | `exact_parameters`, new rows after the last: `take_int(TWICE_PAGE)` with `#define TWICE_PAGE (PAGE * 2)` and `constexpr int PAGE = 4` | the cannot-tell error, `(C reads the expansion of 'TWICE_PAGE' as neither an expression nor a type after this module's C file)` |
| 36 | `exact_parameters`: `take_int(L'ab')` | the implementation-defined error |
| 37 | `tests/errors/generic_receiver` | deleted: row 21 covers the case |
| 38 | `test_c_header_cache.sh`: row 23 and row 1 again from both caches | same output |

Every row is testable through `make test`.

---

## Verification

- `make` builds with clang-tidy as the gate; `make test` through the guarded wrapper passes with the rows above.
- `grep -rn 'untyped_calls\|note_untyped_call\|generic_root\|pointer_branch_type' src/` finds nothing.
- `grep -n '4.4' docs/spec.md` shows no item 6 under "The `?.` operator".
- `cove emit` of row 23 shows `->x` in `cove-out/main.c`.
- Size: with `BASE` the commit this plan's branch starts from, `git diff -U0 "$BASE" -- src/ | grep -E '^[+-]' | grep -vE '^(\+\+\+|---)' | grep -vE '^[+-]\s*($|//|/\*|\*)'` lists the counted lines. Added minus removed must stay at or below 230, and all lines, comments and blank lines included, near 370.

---

## Documentation Impact

- `docs/spec.md`:
    - 2.4, the macro-call bullet's last sub-bullet ("A call whose type C cannot give …") becomes a bullet of its own after the macro bullets, **Types Cove cannot tell**: an expression has no Cove type when Cove cannot tell it: a C type it does not model, a macro call C cannot type with stand-ins, an object-like macro C reads as neither an expression nor a type, a name only the C compiler knows, a name a macro statement declares that libclang finds invalid, an enum whose underlying type Cove cannot tell (7.4), and what is computed from one of these. Where `.`, `?.`, a method call, `??`, a chain's value, a `Str` conversion or an `[[exact]]` parameter needs the type, Cove says that it cannot tell it and why, once: `.` and a method call print as written, `?.` and `??` take the operand for a pointer, `??` after a chain tests only the chain, a string literal is not converted, and the C compiler checks the result; an `[[exact]]` argument is an error (7.13). The `CAT` example with the new text. An expression whose type an earlier error left unknown gets none.
    - 2.4, the object-like macro sentence: a macro whose expansion names a local or a parameter where it is used is typed there, with that local, as C reads it.
    - 2.4, the member sentence (line 129): a member of a type Cove cannot tell, called or not.
    - 2.4, rule 5: the compiler's answer gives a name it knows its reason where a type is needed.
    - 4.1, a new rule 5: `?:` and `_Generic` have C's types, with the null pointer constants, the two `?:` errors, the selection by compatibility after lvalue conversion, its lvalue, and its error.
    - 4.4: **delete item 6** (the user's decision of 2026-12-01).
    - 7.13: the cannot-tell sentence gives the reason and drops the silent unknown and `_BitInt` literals; the constants list gains prefixed character constants of one character, with the types C gives them, and `_BitInt` literals within 64 bits.
- `docs/rationale.md`:
    - "Dot through pointers", Why: the type `.` reads is C's, so `?:` and `_Generic` are typed as C types them. Not chosen: counting any `void *` branch as `NULL`; refusing method calls on a `_Generic` selection.
    - "Macro calls", the last Why sentence: a warning says that Cove cannot tell, with the cause, wherever a decision needs a type it cannot tell, for every such type, rather than printing a guess.
- `ARCHITECTURE.md`:
    - Item 3: the expansion locals the resolver records.
    - Item 4: `SemType::reason`, `untold`, the pass-through, `note_unknown` in place of `note_untyped_call` and `untyped_calls`, `compatible`, `generic_type` and `Expr::selected`, `branches_type` and `null_pointer_constant`, `expansion_type`, `member_macro_call_type`, the prefixed constants.
    - Item 6: the `__cove_null_` probe, `CName::null_pointer`, `MacroAnswer::null_pointer`, `value_snippet`'s two additions.
    - `generate_c`'s stage list (item 7): the name probe before type checking.
- `.agents/ssot/c-headers.md`: rewrite the unknown-types gap (line 40) as plan choices (the reasons, warnings where C judges the printed code, the error for `[[exact]]`); delete the "plan G" part of line 28 and the local-shadowing gap (line 36).
- `.agents/ssot/macro-calls.md`: delete the invalid-declaration gap (line 37); line 35 says the warning carries the cause wherever a type is needed.
- `.agents/ssot/auto-deref.md`: delete the `void *` branch gap (line 11); add the plan choice: `?:` and `_Generic` typed by C23, with the two `?:` errors.
- `.agents/ssot/impls-and-traits.md`: delete the `_Generic` receivers detail (line 19).

---

## Potential Challenges

- **Plan order.** Steps 4, 8, 9 and 10 edit code that `ast-structure`, `macro-definitions` and `enum-integer-model` add; implement this plan after all four of its dependencies.
- **Plans in the same wave.** `exact-bindings` (B) rewrites `bind_c_name` and binds `[[export]]` names, and `driver-process-facts` (M) touches `generate_c`; whichever lands second rebases step 3 and the resolver walk.
- **Value questions change their text.** The `__cove_null__` line changes every value question's digest, so the first check after this plan asks each again once.
- **`checker-c-rules` (K) edits `pointer_branch_type`** for the pointees' qualifiers, which this plan's `branches_type` also unites, and leaves two pointers to incompatible types to the C compiler, where this plan reports them.[^incompatible] Whichever lands second keeps one `branches_type` with both rules and this plan's error. K's `SemType::length` makes arrays of two known lengths incompatible in `compatible` too. K's `tests/diagnostics/brace_list_places` may need no G line, as a brace item needs no type this plan reports; regenerate its expected file and compare.
- **The name probe asks discarded `_` names.** Each takes a probe slot; they are few.
- **`compatible` and the enum plan.** `integer_type_of` is the enum plan's; before it lands, an enum is compatible with nothing but itself.

---

## Critical Files

- [plans/c-declaration-records.md](c-declaration-records.md): `SemType::spelling` and `unknown(spelling)`, which this plan extends.
- [plans/macro-definitions.md](macro-definitions.md): `read_macros`, `macro_at`, `lookup_unpromoted` and the member question.
- [plans/enum-integer-model.md](enum-integer-model.md): `TagInfo::underlying`, `probe_enum_types`, `decide_enum_types`.
- [plans/ast-structure.md](ast-structure.md): `value_snippet` and `string_literal_type`.
- [src/sema/check_macros.cpp](src/sema/check_macros.cpp): `macro_call_type`, `question_argument`, `check_written_member`, `note_untyped_call` (the precedent).
- [src/sema/check_expr.cpp](src/sema/check_expr.cpp): `name_type`, `branches_type`, `coalesce_type`, `find_member`, `generic_type`.
- [src/sema/check_impl.cpp](src/sema/check_impl.cpp): `is_lvalue`, `member_call_type`, `generic_root`.
- [src/sema/names.cpp](src/sema/names.cpp): `unknown_names`, `report_names`, `c_query`.

---

## Non-Goals

- **An own macro that names a module-level Cove declaration.** `#define TWICE (PAGE * 2)` with a Cove `PAGE` prints `PAGE`, which the generated C calls `main__PAGE`, so the C compiler fails and `cove check` says nothing where the type is not needed. This is a C-side clash Cove could detect (plan `c-side-clashes`), reported in this plan's report; here such a macro gets its reason where a type is needed.
- **Brace lists for an object of a type Cove cannot tell** print as written, and the C compiler checks them.
- **A block-scope tag a macro's expansion names** (`sizeof(struct node)` with a local `struct node`) is not declared to libclang; the tag namespace is not walked.
- **Messages of the enum plan's `warning_general`** stay as that plan writes them.

---

## Notes

[^budget]: Estimate by step, code lines added (removed): types and `compatible` 41 (2); `note_unknown` 10 (14); producers 80 (31), of which the prefixed constants' type and value 33 (10), the C-name reasons 14, `_BitInt` 6, the enum reasons 8 (4); the probe order 14 (7); pass-through 4 (2); uses 36 (37); `_Generic` 26 (26); null pointer constants 56 (30), of which the probe and the answer 16; expansion locals 42; member macro calls 18. About 327 added and 149 removed, 178 net, with 230 as the hard limit for what the estimate misses.

[^precedent]: Precedent: `Program::untyped_calls` already kept a reason per macro call, and `c-declaration-records` interns one unknown per C spelling and keeps it in both caches. Keeping the reason in the type, through the same interning, lets it travel through declarations, members and arithmetic, which an Expr-keyed map cannot: `auto h = half_get(); h ?? 1` needs `h`'s type to carry it. Rejected: a second map from Expr to reason beside the spelling.

[^probe-order]: The name probe ran after type checking only so that it could skip the `_` names a destructuring discards (checked-names-and-calls, note 2). Asking them too costs a slot each, and `report_names` still runs after type checking, so type errors still print first. With the answers in hand, a typo such as `lenght.x` gets only its "not declared" error, and a name the compiler knows gets the reason; without them, the checker would warn on every use of a typo before the error. Rejected: holding the warnings until the probe answers, which needs a second channel for diagnostics.

[^warn-or-error]: The line between the two follows what decides the outcome. Where C judges the code Cove prints, a wrong guess is a C error at that line, so a warning that says why is exact; this matches the user's decision for macro calls (macro-calls.md, 2026-11-30). `[[exact]]` promises that no conversion happens, which C does not check. The chain-value case (`p?.u ?? b`) is the one where C accepts both lowerings; the warning says which one Cove chose. This is a plan choice, listed in the report.

[^generic-receiver]: The error existed because the frontend could not tell whether the selected association is an lvalue (impls-and-traits.md, a plan choice). With the selection known, a selected lvalue gets its address and a selected rvalue is copied like any temporary receiver (temporary-receivers.md), so the trap the error guarded against is gone.

[^null-probe]: C23 6.3.2.3 makes a null pointer constant an integer constant expression of value 0, such an expression cast to `void *`, or `nullptr`. `constant_value` evaluates only integer constant expressions, so its Known 0 is one. A macro's value comes from libclang's evaluation, which also folds arithmetic constant expressions that are no integer constant expression, so the probe asks the C compiler's own rule: the `?:` with `(int *)0` has type `int *` exactly when the other operand is a null pointer constant, and the negative array size makes any other answer an invalid declaration. Checked by reading C23 6.5.15; libclang treats a pointer mismatch in `?:` as a warning with type `void *`, which the probe's `default` also rejects.

[^own-macro]: The report offered two routes, typing from the macro's tokens as Cove, or stand-in declarations as `question_argument` writes. Parsing a C replacement list as Cove would type `.` and calls by Cove's rules, which C does not apply to the expansion. The stand-ins ask C, as every other macro question does, and also close c-headers.md's gap of a local that shadows a name a header macro uses.

[^prefixed]: `ast-structure` defers them to the integer model, and `enum-integer-model` does not take them; they are a producer of the unknown type, so this plan types them. `wchar_t` is `int` on x86-64 and `unsigned int` on aarch64 Linux, so the type is libclang's answer for the build's target rather than a table; the prefix alone decides it, so one question per prefix suffices.

[^incompatible]: gcc gives two pointers to incompatible types in `?:` only a warning, "pointer type mismatch in conditional expression", and the type `void *`; clang does the same. So without `-Werror` the program compiles, and any type Cove chose for the `?:` could differ from C's. Reporting it is the exact answer; C23 6.5.15p3 makes it a constraint violation, so no valid program is refused. The same holds for a pointer beside an integer that is no null pointer constant.

## Implementation Notes

- **Start point.** The branch starts at `feature/checker-c-rules` with its two `fixup!` commits (d8921183), which the budget is counted against.
- **The null pointer probe.** The plan's probe, `typedef int __cove_null_<p>_X[_Generic(1 ? (int *)0 : (X), int *: 1, default: -1)];`, does not tell an integer that is no null pointer constant: clang 18 gives `1 ? (int *)0 : 5` and `1 ? (int *)0 : v` only the warning `pointer/integer type mismatch in conditional expression` and the type `int *`, so `5` and a variable `v` would count as `NULL` (checked with clang 18 on the command line). The line is instead `__typeof__(nullptr) __cove_null__ = (X);`, which C23 6.5.16.1 allows exactly for a null pointer constant (or a `nullptr_t` value): clang 18 accepts `0`, `(1 - 1)`, `nullptr`, `NULL`, `((void *)0)` and `((void *)(1 - 1))` and rejects `5`, `((void *)1)`, `0.0`, `((const void *)0)` and a variable. It is a line of the value question (`value_snippet`), read by `read_answer`'s error lines, not a probe of the header batches as the plan had it: an error in a static's initializer leaves libclang's declaration valid, so a batch probe needs the parse's diagnostics, and reading them for every batch made a cold read of `std::libc`'s headers twenty times slower (56 s against 2.3 s for `test_cove_test.sh`'s project under the debug build). A macro beside a pointer is asked where it is used (`Checker::macro_value`), cached like every question, so `CName::null_pointer` and its cache field are gone.
- **`?:` where compatibility cannot be told.** The plan's snippet takes the first pointer's pointee whenever `compatible` is not No. Where it is Unknown, because a pointee is an unknown type, the result points to that pointee, which keeps its reason; for an enum whose underlying type Cove cannot tell beside an integer type, the type is one Cove cannot tell, with the reason `whether 'A' and 'B' are compatible decides the type of this '?:', and Cove cannot tell it`, as `_Generic` has. My choice pending the user's review: the alternative, the plan's first pointer, is a guess where the two differ.
- **`??` after its own error.** `n || p ?? p` reported both `'??' needs a pointer on its left` and the new `?:` error for the same cause; `coalesce_type` gives the silent unknown after its own error.
- **Names left to the C compiler unasked.** The plan's `c_name_type` gives a name no probe asks about the reserved-name reason or `'x' is a name Cove leaves to the C compiler`. The checker cannot tell such a name from one an error left unbound (an ambiguous import, a qualified name), so the resolver records the case where it leaves a name to C (`NamePath::left_to_c`, set by `check_bound`: a reserved name the C file declares without making it visible, or an `[[export]]` name), whose reasons are the reserved one and `'x' is the C name of an '[[export]]' declaration, which Cove leaves to the C compiler`; any other unbound name is the silent unknown, unless the probe answered for it. `tests/diagnostics/c_header_name_list` and `c_header_visibility` now warn at their reserved names' uses, as the plan's `__off_t` row says.
- **The reason of a macro without a type.** An object-like macro is typed per place (macro-definitions); where its batch probe gave it no type, the use asks libclang about it there (`Checker::macro_value`), which types it when the question can, and else gives libclang's error, as `tests/diagnostics/macro_places` shows above an own `#define` kept in place (audit rounds 1 and 2).
- **Enums.** `TypeTable::make_tag` starts an enum's `underlying` at the silent unknown (the coordinator's item from enum-integer-model), and every answer without a type carries its reason (`untold_answer`, `verdict_answer`); a question the compiler rejects gets its own verdict kind, `REJECTED`, and reason, since "none of the integer types" would misname it; a header enum no module's C file reads gets `no module's C file reads the header that declares 'enum X', after which the C compiler is asked`, a case the plan's table did not list. A Cove enum still open after the rounds names its first value without one and why: Cove does not evaluate it, C leaves it undefined, or the implementation chooses it.
- **An enum without a name** (the coordinator's item 1): named through a member of its type in a named struct or union its header defines (`member_spelling`), so `struct c_box { enum { C_SMALL } kind; }`'s enum is asked and `cb.kind + 0` is the compiler's `unsigned int` (`tests/diagnostics/exact_parameters` line 229, `unknown_reasons`); one with no such member keeps its reason.
- **Scalar unknown types** (the coordinator's item 2): `SemType::scalar`, set for a builtin kind libclang has and Cove does not model, a GNU complex integer and a malformed `_BitInt`, written on the header cache's `type` lines before the spelling; `start_cursor` and `place_value` go past such a type as a scalar. `tests/diagnostics/brace_list_places` keeps its "cannot see" rows with `wide`, a 128-byte vector, wider than Cove's vectors, and its `H` row now converts `"kept"`.
- **Designators after an unknown member.** `designated_type` stopped at the first designator into a type Cove cannot tell; with `check_written_member` silent for the silent unknown, `.v.OWN_LEN` of `tests/diagnostics/module_c_visibility` lost its error, so the type the walk went into is kept for the designators after it.
- **Called members of an unknown type** are reported now (`own_ref(q)->own_twice(4)` in `module_c_visibility`, `REF(box).own_twice(4)` in `macro_collisions`), as the plan's row 33 says; the c-headers.md gap is removed.
- **Expansion locals.** The resolver's walk skips a name it has seen, so macros that reach each other end. The checker types such a use in `compute_type`, not `name_type`, as the use's `Expr` keeps the answer's `addressable` and `null_pointer`, which `is_lvalue` and `null_pointer_constant` read for a macro with expansion locals. A local array's stand-in keeps its length: `spelled`, which every question's stand-ins and Cove struct definitions use, wrote one element for every array, so a macro naming a local `int arr[5]` would have been `int[1]`; it now writes the length where Cove computes it, which also closes macro-calls.md's gap for an array argument of known length.
- **Member macro calls.** Each argument is a stand-in of its Cove type, also a literal, as a member call's arguments are not split by the preprocessor and keep no text of their own; an argument whose type Cove cannot tell passes it on (`blocked_call_type`, shared with `macro_call_type`).
- **Prefixed character constants** (the coordinator's item 3). The value decoding of `single_character` became `next_character`, which both it and `prefixed_character` use; a multi-character `L` constant is Implementation, and the `[[exact]]` error for an Implementation value names "a character constant of several characters" too.
- **Tests.** The plan's rows for `tests/diagnostics/expression_types` are in `tests/diagnostics/unknown_reasons`, with the other `?:` and `_Generic` rows, so `expression_types` is unchanged. `unknown_reasons` also pins a member macro C cannot type, an enum without a name with and without a member, a decimal literal beyond `long`, a reserved name left to C, a macro beside a pointer that is no null pointer constant, the expansion reasons (a block-scope enumerator, a local of a type Cove cannot tell, a type parameter) and a member macro call C cannot type. `test_c_header_cache.sh` reads `tests/run/c_expression_types` and `tests/diagnostics/unknown_reasons` from both caches (row 38).
- **Commits.** The plan is one design; the code is four commits, one per functionality it ships: the reasons (with the probe order, the enum reasons and the scalar unknown types), C's types for `?:` and `_Generic`, macros typed at their use, and prefixed constants with `_BitInt` literals, each with its documentation and its record.
- **Finishing round, 2026-12-03: `?:` never unknown without a reason.** Two branches that are no pointers and of no compatible types gave the silent unknown with no diagnostic, which switched off checks such as `[[exact]]`: they are now the error of C23 6.5.15 (a type parameter's being spec 8.4's conversion error already), and compatible ones have the unqualified type, Cove's `compatible` deciding and saying where it cannot tell. A string literal beside a `Str` in `?:` gets a reported unknown that a `Str` target types again (`convert_literal_to_str`); with none it is an error at the module's end (`report_literals_beside_str`, as `_inline_calls` reports after the bodies), and in `??`, which never converts, an error at once. Test: `tests/diagnostics/conditional_branch_types`. 39 counted `src/` lines added, 2 removed.
- **Size.** By `## Verification`'s formula, `src/` grows by 702 − 221 = 481 counted lines, 251 over the budget of 230, and 1076 − 301 = 775 lines in all, against about 370 (at the first audit round, 430 and 680). The plan's estimate of 327 added left out what the steps need once written: `compatible` with its qualifier rule (about 35), `c_name_type`'s sources and `NamePath::left_to_c` (about 35), the enum reasons in the probe and after the rounds, with `member_spelling` (about 45), the scalar flag (about 10), `pointer_branches_type`, the three-valued null pointer constants with `runtime_operand` and `NullAnswer`, and the error texts (about 70), `expansion_local_type` and `member_macro_call_type` (about 60), the reported unknown (about 15), and the escape and UTF-8 decoding of `next_character` (about 45). Every line serves a row of the plan, a coordinator's item or an audit finding; my choice pending the user's review.
- **Audit round 1.**
    - *B1, a spelled unknown type beside a type Cove models.* `compatible` gave Unknown whenever one side was unknown without the other spelled, so `c ? hp : ip` (`_Float16 *`, `int *`) passed as `_Float16 *` and `_Generic(i, half: 1, int: 2)` could not tell. Invariant restored: a spelled unknown type is a canonical C type Cove does not model, so it is compatible only with itself; only the silent unknown is Unknown. Readers: `generic_type`, `pointer_branches_type`; `unknown_reasons` pins both.
    - *B2, a null pointer constant Cove does not evaluate.* `null_pointer_constant` is three-valued: true, false, or nullopt for an integer expression Cove gives no value (Unevaluated, Implementation, or None without an operand that rules out an integer constant expression: a call, an assignment, `++`, `--`, a comma or an object that is no `constexpr` one, outside `sizeof` and `alignof`, `runtime_operand`, C23 6.6). Beside a pointer, nullopt gives the reason `whether a branch of this '?:' is a null pointer constant decides its type, and Cove does not evaluate that branch (C23 6.6)` in place of the error; only a branch Cove knows is none gets the error. Reader: `branches_type` only; `unknown_reasons` pins `sizeof(int) - 4` and an unevaluated enumerator.
    - *B3, a macro typed at its use and its value.* `named_constant` took the file-scope `CName::constant` for a macro whose expansion names locals; such a use now has no value Cove evaluates and is judged by its type, which `expansion_type` gives with the locals. Readers: every `constant_value` caller.
    - *B4, `??` after its warning.* `coalesce_type` gives the silent unknown after it warned that it cannot tell the left operand, so `(half_get() ?? p).x` warns once.
    - *B5, the cause of an untyped macro.* The reason named "neither an expression nor a type" for any macro whose value probe was invalid, most of them expressions C rejects. Where such a macro's type is needed, the value question asks libclang about it where it is used (`macro_value`, cached), and the reason is `C reports "<problem>" for the expansion of 'X' here`, or `libclang gives no type for the expansion of 'X' here` when libclang cannot be asked. A first version kept the batch probe's error on `CName`, which needed the parse's diagnostics; see the null pointer probe's note for their cost.
    - *An open enum's enumerator* had the silent unknown, so `WORD - 4` beside a pointer said nothing; `enumerator_type` gives it its enum's reason while Cove cannot tell the enum's type.
    - *A string literal beside a `Str`* in `?:`, the spec's `labels.cove`, became the new pointer error before its target converted it; such a `?:` is left to its conversion (`convert_literal_to_str` types it again), as before this branch, and where no `Str` is its target the C compiler reports the pair.
    - *`test_enum_types.sh`* expects the reason in the cannot-tell error.
    - *B6, coverage.* `unknown_reasons` pins the decimal floating and wide `_BitInt` reasons, both cannot-tell-compatibility reasons, the `[[export]]` name, a macro naming a local C rejects, and the rows above; `probe_unavailable` the name and enum reasons when the compiler cannot be asked; `exact_parameters` that a name already reported gets no `[[exact]]` error. Not pinned: a string literal of a type Cove cannot tell where a `Str` is expected, as no literal reaches it whose piece libclang does not type, and the enum reasons for a rejected question and a header no module's C file reads, which need a C file the probe cannot read.
    - *A1* is fixed with B2, as it is the same rule: a member macro call copies the answer's `null_pointer`, as `macro_call_type` does.
- **Audit round 2.**
    - *N1, one warning and the `[[exact]]` error.* Round 1's fix for B4 gave `??` the silent unknown after its warning, which also silenced an `[[exact]]` argument, and a member of a type Cove cannot tell had the silent unknown already (`take_int(u.a)` passed). Invariant: an unknown with a reason keeps it wherever it goes; one a warning already gave is marked (`SemType::reported`, `TypeTable::reported`), which `note_unknown` skips and `check_exact_argument` still reports with the reason. Readers: `note_unknown`, `check_exact_argument`; writers: `coalesce_type` after its warning, `find_member` (`MemberLookup::untold`, the member's type, marked where `.` warned or a macro was reported), `member_type`, `member_call_type`, and `c_name_type` for a name of which the compiler cannot tell, which `report_names` warns about, so `twise(4).x` of `probe_unavailable` warns once.
    - *B2's residue, stand-ins.* A macro call's question writes stand-ins, never constants, for its values, so its no is no answer: `Expr::null_pointer` is a `NullAnswer` (NotAsked, Yes, No, CannotTell), `MacroQuestion::stand_ins` marks a question that wrote one (any value argument, any argument of a member macro call, a `constexpr` local of an expansion), and `null_answer` turns its no into CannotTell; a macro named as written is asked as written, which is exact. The reason no longer says Cove does not evaluate the branch, which is false for a value C leaves to the implementation: `whether a branch of this '?:' is a null pointer constant decides its type, and Cove cannot tell whether that branch is an integer constant expression of value 0`.
    - *N2, the macro reason.* A macro whose batch probe failed is typed where it is used when the question there gives it a type (`#define NOP ((void)0)` is a `void`, which `static __auto_type` cannot hold); otherwise the reason gives libclang's error and says that the module's C file holds no Cove declaration, as a Cove `[[export]]` name the expansion uses is declared only in the generated C: `libclang reports "…" for the expansion of 'X' here, in this module's C file, which holds no Cove declaration`.
    - *N3*: `unknown_reasons` pins B3 (a local `width` beside a header's constant, for `[[exact]] unsigned char`), branches that are no null pointer constant (a variable, a call), one cast to `void *` and a macro call with a `constexpr` argument that Cove cannot tell, `??` and a member of an unknown type as `[[exact]]` arguments, and `NOP`. *N4*: auto-deref.md's line is rewritten.
    - *Left as found (FOUND LATER F1, base)*: two branches that are no pointers and differ, or a literal beside a `Str` with no `Str` target, have the silent unknown and leave the error to the C compiler, as before this branch; a fix would report the C23 6.5.15 constraint there, and for the literal needs the target before the `?:` is typed. The user decides.
- **Audit round 3, at the cap, fixed without a review of its own.**
    - *A stand-in that rules out a constant.* `MacroQuestion::stand_ins` counted every value argument, so `c ? p : ID(n)` for a parameter `n` could not tell where C23 6.6 says no. Invariant: a stand-in makes a no CannotTell only where it took the place of an operand that may be a constant, which `runtime_operand` rules out for a call, an assignment or an object that is no `constexpr` one; that holds for a macro call's value arguments, a member macro call's arguments and its object, and an expansion's `constexpr` locals. Reader: `MacroQuestion::null_answer` only.
    - *The cause in a reason.* Every reason from a libclang question says `libclang reports "…"`, not `C reports`, as the question reads the module's C file without the Cove declarations the generated C has: a macro call, a member macro, a member macro call, an expansion with locals, a prefixed character constant and an object-like macro.
    - *A member of a spelled unknown* had the spelled type itself; it now has an unknown type with the same reason and no spelling, as Cove cannot tell the member's type.
    - *Coverage*: `unknown_reasons` pins each `NullAnswer`: a macro call libclang reads as a null pointer constant (`ID(0)`, the pointer's type), one it reads as none (`ID(5)`, and `ID(n)` with a parameter, errors), an expansion naming a plain local (an error) and a `constexpr` local (cannot tell). A member macro call that is a null pointer constant is not pinned, as no member macro expands to one: its expansion follows a member access.
    - *Left open for the user*: FOUND LATER F1 (above); the enum reasons for a question the compiler rejects and for a header no module's C file reads have no test, the first reachable only with a compiler that fails the question's typedef line, which needs a stub compiler script in `test_enum_types.sh`; the `Str` use of `convert_literal_to_str` has no test, as no string literal reaches it with a type Cove cannot tell, which leaves the line for a literal libclang cannot type.
